/***************************************************************************
 * HiBy-specific hooks for the shared hosted ALSA backend.
 *
 * This header is included directly by pcm-alsa.c so the poll-thread
 * scheduler can reuse the shared pump logic without forking the backend.
 ****************************************************************************/

#ifndef PCM_ALSA_HIBY_HOOKS_H
#define PCM_ALSA_HIBY_HOOKS_H

#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "pcm-alsa-hiby.h"

static void open_hwdev(const char *device, snd_pcm_stream_t mode);
static void close_hwdev(void);
static void pcm_dma_apply_settings_nolock(void);
static void pcm_pump_locked(snd_pcm_t *handle);
static void hiby_pcm_poll_kick(void);
static bool hiby_pcm_keep_hwdev(const char *device, snd_pcm_stream_t mode);
static bool hiby_pcm_streaming(snd_pcm_state_t state);

static pthread_t hiby_pcm_poll_thread;
static volatile bool hiby_pcm_poll_thread_stop = false;
static volatile bool hiby_pcm_poll_thread_running = false;
static pthread_once_t hiby_pcm_mutex_once = PTHREAD_ONCE_INIT;
static unsigned int hiby_pcm_poll_interval_us = 10000;
/* With no stream running there is nothing to pump. The thread then waits
 * here for a start instead of waking every period, which kept the CPU
 * leaving idle 40-100 times a second whenever the player was paused. */
static pthread_mutex_t hiby_pcm_idle_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hiby_pcm_idle_cond = PTHREAD_COND_INITIALIZER;
static bool hiby_pcm_kicked;
#define HIBY_PCM_IDLE_WAIT_MS 500

static void hiby_pcm_mutex_init(void)
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&pcm_mtx, &attr);
    pthread_mutexattr_destroy(&attr);
}

static void hiby_pcm_mutex_init_once(void)
{
    pthread_once(&hiby_pcm_mutex_once, hiby_pcm_mutex_init);
}

static bool hiby_pcm_bt_active(void)
{
    const char *device = current_alsa_device ? current_alsa_device : playback_dev;
    return hiby_pcm_is_bluealsa_device(device);
}

/* ---------------------------------------------- sound out over USB-C */
/* The CS43131 sets the jack's volume itself. A USB card may have no volume
 * at all, so there it is set here, on samples widened to 32 bits: nothing of
 * a 16-bit song is lost however low it is turned, and at 0 dB every sample
 * goes out as it was. */
#define HIBY_USB_UNITY (1 << 30)
#define HIBY_USB_RAMP  7                 /* a change glides in over some 128 frames: no zip, no click */
static int32_t *usb_wide;                /* a period of what goes out */
static uint16_t *frames_low;             /* beside frames: the bits under its 16 (pcm_low.h) */
static int usb_bits = 32;
static volatile int32_t usb_gain[2];     /* the level asked for, HIBY_USB_UNITY for 0 dB */
static int32_t usb_gain_now[2];
static uint32_t usb_dither;

static bool hiby_pcm_usb_active(void)
{
    return hiby_pcm_is_usb_device(current_alsa_device);
}

/* The player as a computer's DAC (usb-dac-hiby.c) has the jack take more than
 * 16 bits too, when its card says it can. The CS43131 sets the level. */
static volatile bool jack_wide;
static int jack_bits;                    /* 0: not asked yet */

static bool hiby_pcm_jack_wide(void)
{
    return jack_wide && jack_bits > 16 && !hiby_pcm_usb_active() && !hiby_pcm_bt_active();
}

/* samples go out in 32 bits, from usb_wide */
static bool hiby_pcm_wide(void)
{
    return hiby_pcm_usb_active() || hiby_pcm_jack_wide();
}

/* sound goes, or once opened will go, to a USB card */
bool hiby_pcm_on_usb(void)
{
    return hiby_pcm_is_usb_device(handle ? current_alsa_device : playback_dev);
}

static int32_t hiby_usb_gain_of(int vol)
{
    int64_t g = HIBY_USB_UNITY;
    if (vol >= 0)
        return HIBY_USB_UNITY;
    if (vol <= -1200)
        return 0;
    for (; vol <= -10; vol += 10)
        g = (g * 956973408 + (1 << 29)) >> 30;    /* -1 dB */
    for (; vol < 0; vol++)
        g = (g * 1061450803 + (1 << 29)) >> 30;   /* -0.1 dB */
    return (int32_t)g;
}

void pcm_alsa_usb_width(int bits)
{
    usb_bits = bits;
    usb_gain[0] = usb_gain[1] = 0;
    usb_gain_now[0] = usb_gain_now[1] = 0;
}

void pcm_alsa_usb_volume(int vol_l, int vol_r)
{
    usb_gain[0] = hiby_usb_gain_of(vol_l);
    usb_gain[1] = hiby_usb_gain_of(vol_r);
}

/* n frames for a USB card, in usb_wide. A card of 16 bits gets the low
 * ones as dither once the level has made any: ALSA cuts them off after. */
static void hiby_usb_widen(const sample_t *in, const uint16_t *low, long n)
{
    for (int c = 0; c < 2; c++)
    {
        const int32_t want = usb_gain[c];
        int32_t g = usb_gain_now[c];
        for (long i = 0; i < n; i++)
        {
            int64_t s = (int64_t)in[2 * i + c] * 65536 + (low ? low[2 * i + c] : 0);
            if (g != want)
            {
                int32_t step = (want - g) / (1 << HIBY_USB_RAMP);
                g = step ? g + step : want;
            }
            if (g != HIBY_USB_UNITY)
            {
                s = (s * g) >> 30;
                if (usb_bits <= 16 && g)
                {
                    uint32_t was = usb_dither;
                    usb_dither = usb_dither * 1664525u + 1013904223u;
                    s += (int32_t)((usb_dither >> 16) - (was >> 16)) + 32768;
                    s = s > INT32_MAX ? INT32_MAX : s < INT32_MIN ? INT32_MIN : s;
                }
            }
            usb_wide[2 * i + c] = (int32_t)s;
        }
        usb_gain_now[c] = g;
    }
}

#ifdef HAVE_PCM_LOW_BITS
#include "pcm_low.h"
void dsp_sample_output_low(bool on);

/* Under pcm_mtx, as an output is set up: more than 16 bits, from the DSP on,
 * for a card that takes them. Without the memory it plays 16. */
static void hiby_pcm_low_setup(void)
{
    bool on = hiby_pcm_wide() && (usb_bits > 16 || !hiby_pcm_usb_active());
    free(frames_low);
    frames_low = on ? calloc(period_size * channels, sizeof *frames_low) : NULL;
    on = frames_low != NULL;
    if (on == pcm_low_on)
        return;
    pcm_low_set(on);
    dsp_sample_output_low(on);
}

/* n frames have been taken from pcm_data to frame at */
static void hiby_pcm_low_copy(const void *from, long at, long n)
{
    if (!frames_low)
        return;
    const uint16_t *low = pcm_low_of(from);
    if (low)
        memcpy(frames_low + at * channels, low, n * channels * sizeof *low);
    else
        memset(frames_low + at * channels, 0, n * channels * sizeof *low);
}
#endif

/* snd_pcm_writei for whichever output is open */
static snd_pcm_sframes_t hiby_pcm_writei(snd_pcm_t *pcm, const sample_t *from, long n)
{
    const uint16_t *low = frames_low ? frames_low + (from - frames) : NULL;
    if (!hiby_pcm_wide())
        return snd_pcm_writei(pcm, from, n);
    if (hiby_pcm_usb_active())
        hiby_usb_widen(from, low, n);
    else
        for (long i = 0; i < 2 * n; i++)
            usb_wide[i] = from[i] * 65536 + (low ? low[i] : 0);
    return snd_pcm_writei(pcm, usb_wide, n);
}

static bool hiby_pcm_params_ready(void)
{
    return period_size > 0 && buffer_size > 0 && frames != NULL;
}

void hiby_debug_log(const char *format, ...);

/* A Bluetooth PCM whose device has gone answers -ENODEV (or -EIO) and
 * takes no more samples, so playback would sit "playing" at a frozen time
 * into nothing. Note it once; the button tick takes the route back. */
static void hiby_pcm_note_error(snd_pcm_t *pcm, long err)
{
    if (!hiby_pcm_bt_active() || hiby_pcm_bt_output_lost())
        return;
    if (err == -ENODEV || err == -EIO || err == -ENOTCONN ||
        snd_pcm_state(pcm) == SND_PCM_STATE_DISCONNECTED)
    {
        hiby_pcm_set_bt_output_lost(true);
        hiby_debug_log("pcm: Bluetooth output gone (%s), %u underruns so far",
                       err < 0 ? snd_strerror((int)err) : "disconnected", xruns);
    }
}

/* Stopping waits for the queued samples to play. A Bluetooth PCM that has
 * lost its device may never play them, and the wait holds the PCM lock
 * every Rockbox thread needs: drop them instead. */
static void hiby_pcm_finish(snd_pcm_t *pcm)
{
    /* Bluetooth is never drained: headphones that have gone without the
     * PCM noticing yet (after USB mode, out of range) never play the queue
     * out, and the wait froze the UI for 35 s and more (the R1's log,
     * 2026-10-13). Dropping loses a fraction of a second at a stop. */
    if (hiby_pcm_bt_active() || hiby_pcm_bt_output_lost() ||
        snd_pcm_state(pcm) == SND_PCM_STATE_DISCONNECTED)
        snd_pcm_drop(pcm);
    else
        snd_pcm_drain(pcm);
}

/* Closing a Bluetooth PCM asks BlueALSA, and with the headphones just gone
 * the plugin can wait on them for good: a test R1 froze for 40 s and more
 * in close_hwdev's snd_pcm_close as the route went back to the speaker
 * (2026-11-10). Every Rockbox thread is this one OS thread, so the whole
 * player stopped. A Bluetooth PCM is dropped and closed on its own thread;
 * should that never return, one PCM is lost and the player plays on. */
static void *hiby_pcm_close_thread(void *pcm)
{
    snd_pcm_drop(pcm);
    snd_pcm_close(pcm);
    return NULL;
}
static bool hiby_pcm_close_bt_async(snd_pcm_t *pcm)
{
    if (!pcm || !hiby_pcm_bt_active())
        return false;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 64 * 1024);
    int rc = pthread_create(&t, &a, hiby_pcm_close_thread, pcm);
    pthread_attr_destroy(&a);
    if (rc)
        hiby_debug_log("pcm: no thread to close the Bluetooth output (%d): closing here", rc);
    return rc == 0;
}

/* ---------------------------------------- Bluetooth: never block, drop */
/* A blocking write or start on a Bluetooth PCM waits on BlueALSA. The
 * start also runs on Rockbox threads (mixer_start_pcm from the codec), and
 * those all share one OS thread: a second test R1 logged the codec thread "stuck"
 * in a library for 3-6 s with the whole UI frozen (2026-10-23). Bluetooth
 * PCMs are non-blocking; a full output is simply tried again later. */
static void hiby_pcm_nonblock_if_bt(snd_pcm_t *pcm)
{
    if (pcm && hiby_pcm_bt_active())
        snd_pcm_nonblock(pcm, 1);
}

static int hiby_pcm_frame_bytes(void)
{
    return (int)(channels * sizeof(sample_t));
}

/* After frames went out: keep them for a pause's replay, and note how
 * far behind the ears are (at most four times a second: the delay call
 * asks the Bluetooth plugin). Under pcm_mtx. */
static void hiby_pcm_wrote(snd_pcm_t *pcm, const void *buf, long n)
{
    static struct timespec last;
    if (n > 0 && hiby_pcm_bt_active())
        hiby_out_hist_note(buf, n, hiby_pcm_frame_bytes());
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long ms = (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000;
    if (ms < 250 && ms >= 0)
        return;
    last = now;
    snd_pcm_sframes_t d = 0;
    if (!hiby_pcm_bt_active() || snd_pcm_delay(pcm, &d) < 0 || d < 0)
        d = 0;
    hiby_out_set_delay(d + (long)(pcm_size / 4), real_sample_rate);
}

/* The frames a pause dropped, first, as far as the output takes them now.
 * Under pcm_mtx. Returns false while some are still to go. */
static bool hiby_pcm_write_replay(snd_pcm_t *pcm)
{
    for (int guard = 0; hiby_out_replay_ready() && guard < 64; guard++)
    {
        snd_pcm_sframes_t avail = snd_pcm_avail_update(pcm);
        if (avail <= 0)
            return false;
        long want = avail < period_size ? (long)avail : (long)period_size;
        long n = hiby_out_replay_take(frames, want, hiby_pcm_frame_bytes());
        if (n <= 0)
            break;
        snd_pcm_sframes_t err = snd_pcm_writei(pcm, frames, n);
        if (err == -EPIPE)
        {
            xruns++;
            snd_pcm_recover(pcm, -EPIPE, 1);
            err = snd_pcm_writei(pcm, frames, n);
        }
        if (err < 0)
        {
            hiby_pcm_note_error(pcm, err);
            hiby_out_replay_clear();
            return true;
        }
        hiby_pcm_wrote(pcm, frames, err);
    }
    return !hiby_out_replay_ready();
}

/* Pause: the queue is dropped (BlueALSA's FIFO with it) so the music
 * stops now, not seconds later; the dropped frames are kept for resume,
 * with the rest of the buffer the mixer had handed over. Resume: what
 * was queued meanwhile (silence) goes, the kept frames play first. */
void pcm_alsa_output_pause(bool pause)
{
    hiby_pcm_mutex_init_once();
    pthread_mutex_lock(&pcm_mtx);
    if (handle && hiby_pcm_bt_active() && hiby_pcm_params_ready())
    {
        snd_pcm_state_t state = snd_pcm_state(handle);
        if (pause && hiby_out_replay_held())
        {
            /* paused already: only silence is queued */
            if (hiby_pcm_streaming(state))
            {
                snd_pcm_drop(handle);
                snd_pcm_prepare(handle);
            }
        }
        else if (pause)
        {
            snd_pcm_sframes_t d = 0;
            if (!hiby_pcm_streaming(state) || snd_pcm_delay(handle, &d) < 0 || d < 0)
                d = 0;
            /* still playing an earlier pause's frames again: those not
             * played yet come after the queue; else the mixer's buffer
             * we had not written yet does */
            long rest = hiby_out_replay_requeue();
            if (!rest && pcm_size >= 4 && pcm_data && hiby_pcm_streaming(state))
            {
                rest = (long)(pcm_size / 4);
                hiby_out_hist_note(pcm_data, rest, hiby_pcm_frame_bytes());
            }
            pcm_size = 0;
            long kept = hiby_out_replay_arm(d + rest);
            if (hiby_pcm_streaming(state))
            {
                snd_pcm_drop(handle);
                snd_pcm_prepare(handle);
            }
            /* the delay stays as it was: the ears are that far behind
             * Rockbox's position until the replay has played */
            hiby_debug_log("pcm: pause dropped %ld queued frames, %ld kept for resume", (long)d + rest, kept);
        }
        else if (hiby_out_replay_left() > 0)
        {
            hiby_out_replay_release();
            if (hiby_pcm_streaming(state))
            {
                snd_pcm_drop(handle);   /* only the silence since the pause */
                snd_pcm_prepare(handle);
            }
            pcm_size = 0;
        }
    }
    pthread_mutex_unlock(&pcm_mtx);
}

/* Stop, seek, skip: the old audio is not wanted at all. */
void pcm_alsa_output_flush(void)
{
    hiby_pcm_mutex_init_once();
    pthread_mutex_lock(&pcm_mtx);
    hiby_out_replay_clear();
    hiby_out_hist_clear();
    if (handle && hiby_pcm_bt_active() && hiby_pcm_params_ready())
    {
        if (hiby_pcm_streaming(snd_pcm_state(handle)))
        {
            snd_pcm_drop(handle);
            snd_pcm_prepare(handle);
        }
        pcm_size = 0;
        hiby_out_set_delay(0, real_sample_rate);
    }
    pthread_mutex_unlock(&pcm_mtx);
}

int pcm_alsa_switch_playback_device(const char *device)
{
    int rc;

    if (!device || !*device)
        return -1;

    playback_dev = device;
    if (!handle)
        return 0;

    hiby_pcm_mutex_init_once();
    pthread_mutex_lock(&pcm_mtx);
    /* Leaving an output: what is still queued for it is not wanted there,
     * and draining a Bluetooth PCM blocks for its whole buffer. A Bluetooth
     * one is dropped on its closing thread instead (close_hwdev). */
    if (!hiby_pcm_keep_hwdev(playback_dev, SND_PCM_STREAM_PLAYBACK) && !hiby_pcm_bt_active())
        snd_pcm_drop(handle);
    open_hwdev(playback_dev, SND_PCM_STREAM_PLAYBACK);
    hiby_pcm_set_bt_output_lost(false);
    hiby_out_replay_clear();            /* a new output: nothing to replay there */
    hiby_out_hist_clear();
    hiby_out_set_delay(0, real_sample_rate);
    pcm_dma_apply_settings_nolock();
    rc = (current_alsa_device == playback_dev) ? 0 : -1;
    /* parameters the device refused leave it unable to play anything */
    if (rc == 0 && snd_pcm_state(handle) == SND_PCM_STATE_OPEN)
    {
        hiby_debug_log("pcm: %s refused %lu Hz", playback_dev, (unsigned long)pcm_sampr);
        rc = -1;
    }
    pthread_mutex_unlock(&pcm_mtx);
    hiby_pcm_poll_kick();
    return rc;
}

/* What the jack's card takes itself: its plughw name takes anything, and
 * cuts it to that. Only while the card is closed. */
static int hiby_pcm_ask_jack_bits(void)
{
    static const struct { snd_pcm_format_t f; int bits; } widths[] = {
        { SND_PCM_FORMAT_S32_LE, 32 }, { SND_PCM_FORMAT_S24_LE, 24 }, { SND_PCM_FORMAT_S24_3LE, 24 },
    };
    snd_pcm_t *pcm;
    snd_pcm_hw_params_t *params;
    int bits = 16;
    if (snd_pcm_open(&pcm, &DEFAULT_PLAYBACK_DEVICE[sizeof "plug" - 1], SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0)
        return 0;
    snd_pcm_hw_params_malloc(&params);
    if (snd_pcm_hw_params_any(pcm, params) >= 0)
        for (unsigned i = 0; i < sizeof widths / sizeof widths[0]; i++)
            if (snd_pcm_hw_params_test_format(pcm, params, widths[i].f) == 0 && widths[i].bits > bits)
                bits = widths[i].bits;
    snd_pcm_hw_params_free(params);
    snd_pcm_close(pcm);
    hiby_debug_log("pcm: the jack's card takes %d bits", bits);
    return bits;
}

/* More than 16 bits to the jack, or no more of it. True: it plays them */
bool pcm_alsa_jack_wide(bool on)
{
    bool wide;
    hiby_pcm_mutex_init_once();
    pthread_mutex_lock(&pcm_mtx);
    jack_wide = on;
    if (handle && !hiby_pcm_usb_active() && !hiby_pcm_bt_active())
    {
        snd_pcm_drop(handle);
        if (on && !jack_bits)
        {
            close_hwdev();
            jack_bits = hiby_pcm_ask_jack_bits();
            open_hwdev(playback_dev, SND_PCM_STREAM_PLAYBACK);
        }
        last_sample_rate = 0;            /* set up afresh, at the new width */
        pcm_dma_apply_settings_nolock();
        if (on && snd_pcm_state(handle) == SND_PCM_STATE_OPEN && jack_bits > 16)
        {
            hiby_debug_log("pcm: the jack refused %d bits, 16 again", jack_bits);
            jack_bits = 16;
            last_sample_rate = 0;
            pcm_dma_apply_settings_nolock();
        }
    }
    wide = handle && hiby_pcm_jack_wide();
    pthread_mutex_unlock(&pcm_mtx);
    hiby_pcm_poll_kick();
    return wide;
}

void pcm_alsa_close_device(const char *device)
{
    if (playback_dev == device)
        close_hwdev();
}

/* Sleep when dark: the device closed while the system
 * sleeps, so the DAC and its headphone amplifier may power down, and
 * opened again on waking. Only the player's own output, and only with
 * nothing queued. True when it closed (sleeping) or opened (waking). */
static bool hiby_pcm_slept;
bool pcm_alsa_sleep(bool sleeping)
{
    bool done = false;
    hiby_pcm_mutex_init_once();
    pthread_mutex_lock(&pcm_mtx);
    if (sleeping)
    {
        if (handle && !hiby_pcm_bt_active() && !hiby_pcm_streaming(snd_pcm_state(handle)))
        {
            close_hwdev();
            hiby_pcm_slept = done = true;
        }
    }
    else if (hiby_pcm_slept)
    {
        hiby_pcm_slept = false;
        if (!handle)
        {
            open_hwdev(playback_dev, SND_PCM_STREAM_PLAYBACK);
            done = true;
        }
    }
    pthread_mutex_unlock(&pcm_mtx);
    if (done && !sleeping)
        hiby_pcm_poll_kick();
    return done;
}

static bool hiby_pcm_keep_hwdev(const char *device, snd_pcm_stream_t mode)
{
    if (!(handle && device == current_alsa_device
#ifdef HAVE_RECORDING
          && current_alsa_mode == mode
#endif
         ))
    {
        return false;
    }

    return snd_pcm_state(handle) != SND_PCM_STATE_DISCONNECTED;
}

static void hiby_pcm_stop_poll_thread(void)
{
    if (!hiby_pcm_poll_thread_running)
        return;

    hiby_pcm_poll_thread_stop = true;
    hiby_pcm_poll_kick();
    pthread_join(hiby_pcm_poll_thread, NULL);
    hiby_pcm_poll_thread_running = false;
    hiby_pcm_poll_thread_stop = false;
}

/* Wake the poll thread now: a stream is starting. */
static void hiby_pcm_poll_kick(void)
{
    pthread_mutex_lock(&hiby_pcm_idle_mtx);
    hiby_pcm_kicked = true;
    pthread_cond_signal(&hiby_pcm_idle_cond);
    pthread_mutex_unlock(&hiby_pcm_idle_mtx);
}

static bool hiby_pcm_streaming(snd_pcm_state_t state)
{
    return state == SND_PCM_STATE_RUNNING || state == SND_PCM_STATE_PREPARED ||
           state == SND_PCM_STATE_XRUN || state == SND_PCM_STATE_DRAINING;
}

static void hiby_pcm_idle_wait(void)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += HIBY_PCM_IDLE_WAIT_MS / 1000;
    until.tv_nsec += (HIBY_PCM_IDLE_WAIT_MS % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L)
    {
        until.tv_sec++;
        until.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&hiby_pcm_idle_mtx);
    while (!hiby_pcm_kicked && !hiby_pcm_poll_thread_stop)
        if (pthread_cond_timedwait(&hiby_pcm_idle_cond, &hiby_pcm_idle_mtx, &until) == ETIMEDOUT)
            break;
    hiby_pcm_kicked = false;
    pthread_mutex_unlock(&hiby_pcm_idle_mtx);
}

static void *hiby_pcm_poll_thread_fn(void *arg)
{
    (void)arg;

    while (!hiby_pcm_poll_thread_stop)
    {
        /* Busy lock or unknown state: keep the normal cadence. */
        bool streaming = true;
        if (pthread_mutex_trylock(&pcm_mtx) == 0)
        {
            if (handle)
            {
                pcm_pump_locked(handle);
                streaming = hiby_pcm_streaming(snd_pcm_state(handle));
            }
            else
                streaming = false;
            pthread_mutex_unlock(&pcm_mtx);
        }
        if (streaming)
            usleep(hiby_pcm_poll_interval_us);
        else
            hiby_pcm_idle_wait();
    }
    return NULL;
}

static void hiby_pcm_start_poll_thread(void)
{
    int err;

    hiby_pcm_mutex_init_once();
    if (hiby_pcm_poll_thread_running)
        return;

    err = pthread_create(&hiby_pcm_poll_thread, NULL, hiby_pcm_poll_thread_fn, NULL);
    if (err == 0)
        hiby_pcm_poll_thread_running = true;
    else
        panicf("Unable to start ALSA poll thread: %s", strerror(err));
}

#endif /* PCM_ALSA_HIBY_HOOKS_H */
