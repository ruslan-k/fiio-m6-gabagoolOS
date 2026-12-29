/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 by the GabagoolOS contributors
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

/* Sound out over USB-C: earphones, dongles and DACs on the R1's port.
 *
 * HiBy's kernel has it all: the port chip powers the cable when it takes
 * the source side, and snd-usb-audio makes the device a second ALSA card.
 * But nothing tells the controller which side the chip took (its ID line
 * says "device" with earphones in), so it is made the host here. What else
 * was missing is the port's role (usb-out-port.h) and playing to that card. Everything here runs on the
 * UI thread; other threads only read the answers. */

#include <alsa/asoundlib.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "kernel.h"
#include "pcm_sampr.h"
#include "sysfs.h"
#include "usb-hiby-gadget.h"
#include "usb-out-hiby.h"
#include "usb-out-port.h"

#ifndef USB_OUT_ROOT
#define USB_OUT_ROOT ""                  /* the tests read a made-up /sys and /dev */
#endif
#define PORT_ROLE    USB_OUT_ROOT "/sys/devices/platform/tcs1421/tcs1421_cfg"
#define PORT_SIDE    USB_OUT_ROOT "/sys/devices/platform/apb/10000000.otg_new_phy/sw_switch_hsotg"   /* written only */
#define POWER_IN     USB_OUT_ROOT "/sys/class/power_supply/usb/online"
#define USB_DEVICES  USB_OUT_ROOT "/sys/bus/usb/devices"
#define SOUND_CARDS  USB_OUT_ROOT "/sys/class/sound"
#define SOUND_NODES  USB_OUT_ROOT "/dev/snd"

#define LOOK_EVERY   (HZ / 4)
#define OPEN_TRIES   20                  /* x LOOK_EVERY: a card just made may not open at once */

void hiby_debug_log(const char *format, ...);

static struct usb_out_port port = { .state = USB_OUT_REST };
static bool port_ours;                   /* the switch is on and the port has a role to set */
static int hosting = -1;                 /* the controller made the host here; -1: not known yet */

/* the DAC in use. The strings stay where they are: the ALSA backend keeps
 * the device's name by its address */
static volatile bool dac_ready;
static char dac_device[24], dac_name[64], dac_key[20], dac_node[64];
static unsigned dac_rates;               /* a bit for each of hw_freq_sampr */
static int dac_bits;
static int dac_tries;
static int dac_number;                  /* the bus gives every device plugged in a new one */

static bool read_line(const char *dir, const char *file, char *b, int n)
{
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    return sysfs_get_string(path, b, n) && b[0];
}

/* What is on the host side. The root hub ("usb1", "1-0:1.0") is always
 * there and is no device; a hub is one that never settles, for whatever is
 * plugged into it comes later. Returns the number of the last one. */
static int look_at_bus(struct usb_out_seen *seen)
{
    int listed = 0, promised = 0, number = 0;
    struct dirent *e;
    DIR *d = opendir(USB_DEVICES);
    if (!d)
        return 0;
    while ((e = readdir(d)))
    {
        char dir[PATH_MAX], v[16];
        const char *dash = strchr(e->d_name, '-');
        if (!dash || !strncmp(dash, "-0:", 3))
            continue;
        snprintf(dir, sizeof dir, USB_DEVICES "/%s", e->d_name);
        if (strchr(dash, ':'))
        {
            if (!read_line(dir, "bInterfaceClass", v, sizeof v) || !strcmp(v, "09"))
                continue;
            listed++;
            if (!strcmp(v, "01"))
                seen->audio = true;
        }
        else
        {
            seen->device = true;
            if (read_line(dir, "devnum", v, sizeof v) && atoi(v) > number)
                number = atoi(v);
            if (read_line(dir, "bDeviceClass", v, sizeof v) && strcmp(v, "09") &&
                read_line(dir, "bNumInterfaces", v, sizeof v))
                promised += atoi(v);
        }
    }
    closedir(d);
    seen->settled = promised > 0 && listed >= promised;
    return number;
}

/* Its rates and sample width, asked of the card itself; false while it
 * will not open. */
static bool ask_card(int card, int dev)
{
    static const struct { snd_pcm_format_t f; int bits; } widths[] = {
        { SND_PCM_FORMAT_S32_LE, 32 }, { SND_PCM_FORMAT_S24_3LE, 24 },
        { SND_PCM_FORMAT_S24_LE, 24 }, { SND_PCM_FORMAT_S16_LE, 16 },
    };
    char hw[24];
    snd_pcm_t *pcm;
    snd_pcm_hw_params_t *params;
    snprintf(hw, sizeof hw, "hw:%d,%d", card, dev);
    int err = snd_pcm_open(&pcm, hw, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
    if (err < 0)
    {
        if (!dac_tries)
            hiby_debug_log("usb-c out: %s does not open yet: %s", hw, snd_strerror(err));
        return false;
    }
    dac_rates = 0;
    dac_bits = 0;
    snd_pcm_hw_params_malloc(&params);
    if (snd_pcm_hw_params_any(pcm, params) >= 0)
    {
        for (int i = 0; i < HW_NUM_FREQ; i++)
            if (snd_pcm_hw_params_test_rate(pcm, params, hw_freq_sampr[i], 0) == 0)
                dac_rates |= 1u << i;
        for (unsigned i = 0; i < sizeof widths / sizeof widths[0]; i++)
            if (snd_pcm_hw_params_test_format(pcm, params, widths[i].f) == 0 && widths[i].bits > dac_bits)
                dac_bits = widths[i].bits;
    }
    snd_pcm_hw_params_free(params);
    snd_pcm_close(pcm);
    return true;
}

/* A device keeps a level of its own, often a low one, and the volume here
 * is set on the samples: its own goes to 0 dB, once, before any sound. What
 * it plays back of its microphone is left alone. */
static void open_up_mixer(int card)
{
    char name[16];
    snd_ctl_t *ctl;
    snd_ctl_elem_list_t *list;
    snd_ctl_elem_id_t *id;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_value_t *value;

    snprintf(name, sizeof name, "hw:%d", card);
    if (snd_ctl_open(&ctl, name, 0) < 0)
        return;
    snd_ctl_elem_list_malloc(&list);
    snd_ctl_elem_id_malloc(&id);
    snd_ctl_elem_info_malloc(&info);
    snd_ctl_elem_value_malloc(&value);
    unsigned count = snd_ctl_elem_list(ctl, list) < 0 ? 0 : snd_ctl_elem_list_get_count(list);
    if (count && (snd_ctl_elem_list_alloc_space(list, count) < 0 || snd_ctl_elem_list(ctl, list) < 0))
        count = 0;
    for (unsigned i = 0; i < count; i++)
    {
        const char *what = snd_ctl_elem_list_get_name(list, i);
        bool level = strstr(what, "Playback Volume") != NULL;
        if ((!level && !strstr(what, "Playback Switch")) || strstr(what, "Mic") || strstr(what, "Sidetone"))
            continue;
        snd_ctl_elem_list_get_id(list, i, id);
        snd_ctl_elem_info_set_id(info, id);
        if (snd_ctl_elem_info(ctl, info) < 0 || !snd_ctl_elem_info_is_writable(info))
            continue;
        long to = 1;
        if (level)
        {
            if (snd_ctl_elem_info_get_type(info) != SND_CTL_ELEM_TYPE_INTEGER)
                continue;
            long max = snd_ctl_elem_info_get_max(info);
            if (snd_ctl_convert_from_dB(ctl, id, 0, &to, 0) < 0)
                continue;                /* no scale: its top may be any loudness, so it stays as it is */
            if (to > max || to < snd_ctl_elem_info_get_min(info))
                to = max;
        }
        else if (snd_ctl_elem_info_get_type(info) != SND_CTL_ELEM_TYPE_BOOLEAN)
            continue;
        snd_ctl_elem_value_set_id(value, id);
        for (unsigned c = 0; c < snd_ctl_elem_info_get_count(info); c++)
        {
            if (level)
                snd_ctl_elem_value_set_integer(value, c, to);
            else
                snd_ctl_elem_value_set_boolean(value, c, to);
        }
        int err = snd_ctl_elem_write(ctl, value);
        hiby_debug_log("usb-c out: its \"%s\" to %ld%s%s", what, to, err < 0 ? ": " : "", err < 0 ? snd_strerror(err) : "");
    }
    snd_ctl_elem_list_free_space(list);
    snd_ctl_elem_value_free(value);
    snd_ctl_elem_info_free(info);
    snd_ctl_elem_id_free(id);
    snd_ctl_elem_list_free(list);
    snd_ctl_close(ctl);
}

/* The card the device became: never card 0, the player's own, and only one
 * whose place in /sys is on the USB bus. */
static bool find_card(void)
{
    for (int card = 1; card < 8; card++)
    {
        char link[64], at[PATH_MAX], node[64];
        snprintf(link, sizeof link, SOUND_CARDS "/card%d", card);
        if (!realpath(link, at) || !strstr(at, "/usb"))
            continue;
        for (int dev = 0; dev < 4; dev++)
        {
            snprintf(node, sizeof node, SOUND_NODES "/pcmC%dD%dp", card, dev);
            if (access(node, F_OK) || !ask_card(card, dev))
                continue;
            /* .../1-1/1-1:1.0/sound/card1: the device is two up from "sound" */
            char vendor[8] = "", product[8] = "", *cut = strstr(at, "/sound/");
            dac_name[0] = '\0';
            if (cut)
                *cut = '\0';
            if (cut && (cut = strrchr(at, '/')))
            {
                *cut = '\0';
                read_line(at, "product", dac_name, sizeof dac_name);
                read_line(at, "idVendor", vendor, sizeof vendor);
                read_line(at, "idProduct", product, sizeof product);
            }
            snprintf(dac_key, sizeof dac_key, "usb-%s:%s", vendor, product);
            snprintf(dac_device, sizeof dac_device, "plughw:%d,%d", card, dev);
            hiby_debug_log("usb-c out: %s \"%s\" (%s), %d-bit, rates %x", dac_device, dac_name, dac_key, dac_bits, dac_rates);
            strcpy(dac_node, node);
            open_up_mixer(card);
            return true;
        }
    }
    return false;
}

bool usb_out_hosting(void)
{
    /* the bus as it is now: in a game nobody has looked at the port since */
    struct usb_out_seen now = { .device = false };
    if (!port_ours)
        return false;
    look_at_bus(&now);
    return now.device;
}

bool usb_out_owns_port(void) { return port_ours; }
const char *usb_out_device(void) { return dac_ready ? dac_device : NULL; }
const char *usb_out_name(void) { return dac_name; }
const char *usb_out_key(void) { return dac_key; }
int usb_out_bits(void) { return dac_bits; }
bool usb_out_gone(void) { return dac_node[0] && access(dac_node, F_OK); }

void usb_out_refused(void)
{
    hiby_debug_log("usb-c out: %s would not play", dac_device);
    dac_ready = false;
    dac_tries = OPEN_TRIES;
}

/* The role asked for, and the controller's side with it. A dual role is
 * never asked for with a computer's power in: the change would drop the
 * cable. The host side is let go of before the role: letting go moves the
 * cable's power switch, which may be a pin of the role's own, so the role
 * is written again after it even when it reads the same. With no why, one of
 * the turns of a port with nothing in it: not written down. */
static void set_role(bool dual, bool power, const char *why)
{
    char now[24] = "", role[12];
    if (dual && power)
        return;
    bool turn = hosting != dual;
    if (turn && !dual)
        sysfs_set_string(PORT_SIDE, "none");
    strcpy(role, dual ? "NormalDRP" : "Sink");
    if (!sysfs_get_string(PORT_ROLE, now, sizeof now))
        return;
    bool same = !strcmp(now, role);
    if (turn || !same)
        sysfs_set_string(PORT_ROLE, role);
    if (turn && dual)
        sysfs_set_string(PORT_SIDE, "host");
    hosting = dual;
    if (same || !why)
        return;
    char is[24] = "";
    sysfs_get_string(PORT_ROLE, is, sizeof is);
    usb_trace("usb-c out: the port was %s, now %s (%s): %s", now, role, why, !strcmp(is, role) ? "done" : "refused");
}

bool usb_out_tick(bool on, bool awake)
{
    static const char *const names[] = { "looking for earphones", "a device", "it plays", "no sound in it, or a computer", "resting" };
    static long next;
    if (TIME_BEFORE(current_tick, next))
        return false;
    next = current_tick + LOOK_EVERY;

    if (on && !port_ours)
        port_ours = access(PORT_ROLE, W_OK) == 0 && access(PORT_SIDE, W_OK) == 0;
    if (!port_ours)
        return false;

    struct usb_out_seen seen = { .wanted = on && awake };
    int number = look_at_bus(&seen);
    /* read here, not from power_input_status(): that answers from memory for
     * up to 5 s, too late to tell a computer in time */
    char in[4];
    seen.power = !seen.device && sysfs_get_string(POWER_IN, in, sizeof in) && in[0] == '1';
    if (!on || (dac_ready && number != dac_number))
        seen.device = false;             /* switched off, or out and in again between two looks */

    int was = port.state;
    bool dual = usb_out_port_step(&port, &seen, current_tick * (1000 / HZ));
    if (port.state != was)
        usb_trace("usb-c out: %s", names[port.state]);
    set_role(dual && on, seen.power, port.state == was && was == USB_OUT_IDLE ? NULL : names[port.state]);
    if (!on && port.state >= USB_OUT_AWAY)
        port_ours = false;

    bool had = dac_ready;
    if (port.state != USB_OUT_DAC)
    {
        dac_ready = false;
        dac_tries = 0;
    }
    else if (!dac_ready && dac_tries < OPEN_TRIES)
    {
        dac_ready = find_card();
        dac_number = number;
        if (!dac_ready && ++dac_tries == OPEN_TRIES)
            hiby_debug_log("usb-c out: a sound device, but no card of it to play to");
    }
    return dac_ready != had;
}

/* Asleep the port is a Sink, so that a cable wakes the player and charges
 * it, and earphones draw nothing. Awake again, they are found afresh. */
void usb_out_sleep(void)
{
    if (!port_ours)
        return;
    set_role(false, false, "sleep");
    port.state = USB_OUT_REST;
}

static int rate_index(unsigned rate)
{
    for (int i = 0; i < HW_NUM_FREQ; i++)
        if (hw_freq_sampr[i] == rate)
            return i;
    return -1;
}

bool usb_out_has_rate(unsigned rate)
{
    int i = rate_index(rate);
    return i >= 0 && (dac_rates >> i & 1);
}

/* A track at a rate the DAC lacks plays at a multiple of it, else at the
 * nearest one above, else at the DAC's highest: converted once, by the
 * player, never again by ALSA's own coarse converter. */
unsigned usb_out_rate(unsigned track_rate)
{
    unsigned above = 0, top = 0;
    if (!dac_rates || usb_out_has_rate(track_rate))
        return track_rate;
    for (unsigned m = 2; m <= 4; m *= 2)
        if (usb_out_has_rate(track_rate * m))
            return track_rate * m;
    for (int i = 0; i < HW_NUM_FREQ; i++)
    {
        unsigned r = hw_freq_sampr[i];
        if (!(dac_rates >> i & 1))
            continue;
        if (r > top)
            top = r;
        if (r > track_rate && (!above || r < above))
            above = r;
    }
    return above ? above : top;
}
