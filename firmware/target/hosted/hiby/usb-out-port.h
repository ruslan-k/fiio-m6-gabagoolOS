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

/* Which side of the USB-C cable the R1 takes, so that USB-C earphones, a
 * dongle or a DAC is powered and seen, and a computer still finds a disk.
 *
 * The port chip (TCS1421) has no state to read, only the role asked of it.
 * As a Sink the R1 never powers anything, and earphones (a sink as well)
 * are not even noticed. As a dual role port (NormalDRP) it takes whichever
 * side the other end leaves: the host for earphones, the device for most
 * computers. The controller is not told which, so it is made the host as
 * long as the port is dual role, and power coming in ends that: a computer
 * or a charger. Two dual role ports can settle the wrong way round, the R1 the
 * host and the computer its device: seen as a device with no sound in it,
 * the port is made a Sink, and the computer takes the other side.
 *
 * A computer whose own port is dual role, over a USB-C to USB-C cable, may not
 * settle at all: a Mac gave a test R1 power only once it was a Sink. So with
 * nothing plugged in the port takes turns, mostly dual role, a Sink in between.
 *
 * Only decisions are here, from what was read; usb-out-hiby.c reads and
 * writes. */
#ifndef USB_OUT_PORT_H
#define USB_OUT_PORT_H

#include <stdbool.h>

enum usb_out_state
{
    USB_OUT_IDLE,        /* nothing there: dual role and Sink in turns */
    USB_OUT_LOOK,        /* a device is there: is it one that plays? */
    USB_OUT_DAC,         /* it is */
    USB_OUT_AWAY,        /* a Sink: a computer, or something with no sound */
    USB_OUT_REST,        /* a Sink: off, or the player dark and silent */
};

struct usb_out_port
{
    int state;
    long since;          /* ms, when this state began */
    long off_since;      /* AWAY: no power coming in since */
    bool powered;        /* AWAY: power has come in */
    int refused;         /* devices with no sound in a row, no computer behind them */
};

struct usb_out_seen
{
    bool wanted;         /* the switch is on, and the player lit or playing */
    bool device;         /* a device there */
    bool settled;        /* its interfaces are listed */
    bool audio;          /* one of them is sound */
    bool power;          /* power comes in from the cable */
};

#define USB_OUT_DUAL_MS  2500    /* nothing plugged in: long enough for earphones to be listed */
#define USB_OUT_SINK_MS  1500    /* and for a computer to give power: a Mac took 0.8 s */
#define USB_OUT_LOOK_MS  5000    /* a device that lists no interfaces */
#define USB_OUT_AWAY_MS  4000    /* no power as a Sink: not a computer, look again */
#define USB_OUT_GONE_MS  1000    /* the computer's power out this long: unplugged */

/* IDLE: is this the Sink's turn? */
static inline bool usb_out_port_sink_turn(const struct usb_out_port *p, long now)
{
    return p->state == USB_OUT_IDLE &&
           (now - p->since) % (USB_OUT_DUAL_MS + USB_OUT_SINK_MS) >= USB_OUT_DUAL_MS;
}

/* One look, a few times a second. True while the port should be dual role
 * with the controller as the host, false for a Sink. */
static inline bool usb_out_port_step(struct usb_out_port *p, const struct usb_out_seen *s, long now)
{
    int was = p->state;

    switch (p->state)
    {
    case USB_OUT_IDLE:
        if (s->device)
            p->state = USB_OUT_LOOK;
        else if (s->power)                  /* a computer or a charger: it needs the other side */
            p->state = USB_OUT_AWAY;
        else if (!s->wanted)
            p->state = USB_OUT_REST;
        break;
    case USB_OUT_LOOK:
        if (!s->device)
            p->state = USB_OUT_IDLE;
        else if (s->audio)
        {
            p->state = USB_OUT_DAC;
            p->refused = 0;
        }
        else if (s->settled || now - p->since >= USB_OUT_LOOK_MS)
            p->state = USB_OUT_AWAY;
        break;
    case USB_OUT_DAC:
        /* kept through a dark, silent stretch: usb_out_sleep() lets go of
         * it when the system really sleeps */
        if (!s->device || (s->settled && !s->audio))
            p->state = USB_OUT_IDLE;
        break;
    case USB_OUT_AWAY:
        if (s->power)
        {
            p->powered = true;
            p->refused = 0;
            p->off_since = now;
        }
        else if (p->powered ? now - p->off_since >= USB_OUT_GONE_MS :
                 now - p->since >= (long)USB_OUT_AWAY_MS << (p->refused < 5 ? p->refused : 5))
        {
            /* unplugged, or nothing that gives power: a keyboard, say. Each
             * time the same one comes back it is left alone twice as long */
            if (!p->powered)
                p->refused++;
            p->state = s->wanted ? USB_OUT_IDLE : USB_OUT_REST;
        }
        break;
    default:
        /* power coming in under a Sink is a computer or a charger: the port
         * is left as it is until that is out */
        if (s->wanted)
            p->state = s->power ? USB_OUT_AWAY : USB_OUT_IDLE;
        break;
    }
    if (p->state != was)
    {
        p->since = p->off_since = now;
        p->powered = p->state == USB_OUT_AWAY && s->power && !s->device;
    }
    return p->state <= USB_OUT_DAC && !usb_out_port_sink_turn(p, now);
}

#endif /* USB_OUT_PORT_H */
