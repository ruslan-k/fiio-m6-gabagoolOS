/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 by Michael McAllister
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/

/* Host-PCM pump for the HiBy USB DAC gadget mode.
 *
 * The vendor kernel's UAC gadget function "uac_sa" exposes the char device
 * /dev/uac_sa, which delivers the host's PCM: the isochronous OUT frames are
 * converted to left-justified S32 stereo, whichever of its 16, 24 and
 * 32-bit settings the host has picked, and queued in a kernel ring,
 * drained with read(). read() is non-blocking and returns -1 until at least
 * the requested count (which must be <= the kernel ring/2) is buffered.
 *
 * A pump thread drains it into a small single-producer/single-consumer
 * ring, the mixer's get_more callback hands that PCM to the CS43131 through
 * the normal ALSA output path, the same way firmware/usbstack/usb_audio.c
 * drives its host-PCM playback.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "config.h"
#include "kernel.h"
#include "pcm.h"
#include "pcm_mixer.h"
#include "pcm_sampr.h"
#include "system.h"
#include "thread.h"
#include "usb.h"
#include "usb-dac-hiby.h"
#ifdef HAVE_PCM_LOW_BITS
#include "pcm_low.h"
#include "pcm-alsa-hiby.h"
#endif

/*#define LOGF_ENABLE*/
#include "logf.h"

#ifndef UAC_SA_DEV
#define UAC_SA_DEV        "/dev/uac_sa"
#endif
/* ioctl: fills int[3] = { fmt, rate_hz, bits }; bits is always 32 */
#define UAC_SA_GET_STATUS 1
/* uac_sa delivers S32 stereo: 8 bytes per frame */
#define UAC_SA_FRAME_SIZE 8

/* Ring of stereo frames, the upper 16 bits and the lower apart (pcm_low.h).
 * A power of two so head/tail wrap cleanly. */
#define DAC_RING_FRAMES   8192  /* ~186 ms at 44.1 kHz */
#define DAC_CHUNK_FRAMES  512   /* mixer buffer granularity */
/* one read()'s worth. Must stay <= the kernel ring/2 */
#define DAC_READ_BYTES    (DAC_CHUNK_FRAMES * UAC_SA_FRAME_SIZE)

static int16_t dac_ring[DAC_RING_FRAMES * 2];
#ifdef HAVE_PCM_LOW_BITS
static uint16_t dac_ring_low[DAC_RING_FRAMES * 2];
#endif
static volatile unsigned int dac_head;  /* frames produced; pump only */
static volatile unsigned int dac_tail;  /* frames consumed; mixer only */
static pthread_t dac_thread;
static volatile bool dac_running;
const int USB_DAC_SAMPLE_RATE = SAMPR_48;
static int dac_fd = -1;
/* The gadget offers the host every rate, whatever c_srate says, and the
 * host picks one (macOS: 44.1 kHz) with a clock request the driver keeps;
 * its status ioctl reports it. The pump reads that now and then, and the
 * UI thread moves the mixer to it (GitHub #10: 44.1 kHz from a Mac played
 * at 48 kHz broke up). */
static volatile int dac_host_rate;      /* 0 = not known; pump writes */
static int dac_rate;                    /* the mixer's rate; UI thread */

/* The gadget offers 352.8 and 384 kHz too: every second frame of them is
 * played, behind a half-band filter (15 taps, 0.03 dB down at 40 kHz; what
 * would fold back to 20 kHz is 95 dB down, to 24 kHz 83) */
static bool dac_halve;                  /* pump only, once it runs */

/* The host's rate, when the output can play it; else 0 */
static int dac_read_rate(void)
{
    int st[3] = { 0, 0, 0 };
    if (dac_fd < 0 || ioctl(dac_fd, UAC_SA_GET_STATUS, st) < 0)
        return 0;
    for (int i = 0; i < HW_NUM_FREQ; i++)
        if ((unsigned long)st[1] == hw_freq_sampr[i])
        {
            dac_halve = false;
            return st[1];
        }
    if (st[1] == 2 * SAMPR_176 || st[1] == 2 * SAMPR_192)
    {
        dac_halve = true;
        return st[1] / 2;
    }
    return 0;
}

/* frames of buf halved in place; how many are left */
static int dac_halve_frames(int32_t *buf, int frames)
{
    static int32_t last[2][16];         /* the newest frames, a ring */
    static unsigned at;
    int out = 0;

    for (int i = 0; i < frames; i++, at++)
    {
        for (int c = 0; c < 2; c++)
            last[c][at & 15] = buf[2 * i + c];
        if (!(at & 1))
            continue;
        for (int c = 0; c < 2; c++)
        {
#define PAIR(n) ((int64_t)last[c][(at - 7 + (n)) & 15] + last[c][(at - 7 - (n)) & 15])
            int64_t s = (2048 * (int64_t)last[c][(at - 7) & 15] + 1225 * PAIR(1) -
                         245 * PAIR(3) + 49 * PAIR(5) - 5 * PAIR(7) + 2048) >> 12;
#undef PAIR
            buf[2 * out + c] = s > INT32_MAX ? INT32_MAX : s < INT32_MIN ? INT32_MIN : s;
        }
        out++;
    }
    return out;
}

/* Mixer callback (PCM feed context). Returns the next chunk from the ring,
 * zero-padded with silence on underrun so the stream never stalls. Double
 * buffered so the returned pointer stays valid until the following call. */
static void dac_get_more(const void **start, size_t *size)
{
    static int16_t out[2][DAC_CHUNK_FRAMES * 2];
#ifdef HAVE_PCM_LOW_BITS
    static uint16_t out_low[2][DAC_CHUNK_FRAMES * 2];
    pcm_low_planes[PCM_LOW_USB_DAC] = (struct pcm_low_plane){ (const char *)out, sizeof out, out_low[0] };
#endif
    static int which;
    int16_t *buf;

    which ^= 1;
    buf = out[which];

    unsigned int tail = dac_tail;
    unsigned int avail = dac_head - tail;         /* wrap-safe */
    avail = MIN(avail, DAC_CHUNK_FRAMES);

    for (unsigned int i = 0; i < avail; i++)
    {
        unsigned int idx = (tail + i) & (DAC_RING_FRAMES - 1);
        buf[2 * i]     = dac_ring[2 * idx];
        buf[2 * i + 1] = dac_ring[2 * idx + 1];
#ifdef HAVE_PCM_LOW_BITS
        out_low[which][2 * i]     = dac_ring_low[2 * idx];
        out_low[which][2 * i + 1] = dac_ring_low[2 * idx + 1];
#endif
    }
    memset(&buf[2 * avail], 0,
           (DAC_CHUNK_FRAMES - avail) * 2 * sizeof(int16_t));
#ifdef HAVE_PCM_LOW_BITS
    memset(&out_low[which][2 * avail], 0,
           (DAC_CHUNK_FRAMES - avail) * 2 * sizeof(uint16_t));
#endif
    dac_tail = tail + avail;

    *start = buf;
    *size = DAC_CHUNK_FRAMES * 2 * sizeof(int16_t);
}

/* Drain /dev/uac_sa into the ring. The driver's only file
 * operations are open/read/ioctl (there is no poll()), so retry with a
 * short sleep when the host has not queued a full chunk yet.
 *
 * This is a raw pthread, not a Rockbox thread, so it must use usleep()
 * rather than the cooperative sleep() (which only the scheduler's own
 * threads may call). */
static void *dac_pump_thread(void *arg)
{
    int32_t rbuf[DAC_READ_BYTES / sizeof(int32_t)];
    unsigned int polls = 0;
    (void)arg;

    while (dac_running)
    {
        unsigned int head = dac_head;

        /* about every quarter second (each pass sleeps or reads ~1 ms+) */
        if ((polls++ & 255) == 0)
        {
            int r = dac_read_rate();
            if (r)
                dac_host_rate = r;
        }

        /* Leave room for a full read; else wait for the mixer to drain */
        if (head - dac_tail > DAC_RING_FRAMES - DAC_CHUNK_FRAMES)
        {
            usleep(1000);
            continue;
        }

        ssize_t n = read(dac_fd, rbuf, DAC_READ_BYTES);
        if (n <= 0)
        {
            usleep(1000);       /* no host data queued yet */
            continue;
        }

        int frames = n / UAC_SA_FRAME_SIZE;
        if (dac_halve)
            frames = dac_halve_frames(rbuf, frames);
        for (int i = 0; i < frames; i++)
        {
            unsigned int idx = (head + i) & (DAC_RING_FRAMES - 1);
            dac_ring[2 * idx]     = (int16_t)(rbuf[2 * i]     >> 16);
            dac_ring[2 * idx + 1] = (int16_t)(rbuf[2 * i + 1] >> 16);
#ifdef HAVE_PCM_LOW_BITS
            dac_ring_low[2 * idx]     = (uint16_t)rbuf[2 * i];
            dac_ring_low[2 * idx + 1] = (uint16_t)rbuf[2 * i + 1];
#endif
        }
        dac_head = head + frames;
    }

    return NULL;
}

bool usb_dac_start(void)
{
    //static const struct mixer_play_cbs cbs = { .get_more = dac_get_more };

    /* The node is created asynchronously when the UDC binds; during boot
     * the hotplug helper can lag behind, so wait briefly for it. This runs
     * on a Rockbox thread, so sleep() yields to the cooperative scheduler
     * instead of stalling every other thread the way usleep() would. */
    for (int tries = 50; tries > 0; tries--)
    {
        dac_fd = open(UAC_SA_DEV, O_RDWR);
        if (dac_fd >= 0)
            break;
        sleep(HZ / 50);     /* 20 ms */
    }
    if (dac_fd < 0)
    {
        logf("uac_sa open failed (%d)", errno);
        return false;
    }

    int rate = dac_read_rate();
    if (!rate)
        rate = USB_DAC_SAMPLE_RATE;
    dac_host_rate = rate;
    dac_rate = rate;
    mixer_set_frequency(rate);
#ifdef HAVE_PCM_LOW_BITS
    pcm_alsa_jack_wide(true);
#endif

    dac_head = dac_tail = 0;
    dac_running = true;
    if (pthread_create(&dac_thread, NULL, dac_pump_thread, NULL) != 0)
    {
        logf("uac_sa pump thread failed");
#ifdef HAVE_PCM_LOW_BITS
        pcm_alsa_jack_wide(false);
#endif
        dac_running = false;
        close(dac_fd);
        dac_fd = -1;
        return false;
    }

    mixer_channel_set_amplitude(PCM_MIXER_CHAN_USBAUDIO, MIX_AMP_UNITY);
    mixer_channel_play_data(PCM_MIXER_CHAN_USBAUDIO, dac_get_more, NULL, 0);
    return true;
}

void usb_dac_stop(void)
{
    if (!dac_running)
        return;

    dac_running = false;
    pthread_join(dac_thread, NULL);
    mixer_channel_stop(PCM_MIXER_CHAN_USBAUDIO);
#ifdef HAVE_PCM_LOW_BITS
    pcm_alsa_jack_wide(false);
#endif

    if (dac_fd >= 0)
    {
        close(dac_fd);
        dac_fd = -1;
    }
}

bool usb_audio_get_active(void)
{
    return dac_running;
}

/* Called from the UI thread's loop: when the host has picked another rate,
 * play at that rate. Returns the new rate when it changed, else 0. */
int usb_dac_follow_rate(void)
{
    int r = dac_host_rate;
    if (!dac_running || !r || r == dac_rate)
        return 0;
    mixer_channel_stop(PCM_MIXER_CHAN_USBAUDIO);
    mixer_set_frequency(r);
    dac_rate = r;
    dac_tail = dac_head;                /* what came at the old rate */
    mixer_channel_set_amplitude(PCM_MIXER_CHAN_USBAUDIO, MIX_AMP_UNITY);
    mixer_channel_play_data(PCM_MIXER_CHAN_USBAUDIO, dac_get_more, NULL, 0);
    return r;
}
