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
#ifndef USB_OUT_HIBY_H
#define USB_OUT_HIBY_H

#include <stdbool.h>

/* Sound out over USB-C: earphones, dongles and DACs on the R1's port. */

/* From the UI thread's loop. on: the switch; awake: lit or playing. Returns
 * true when a DAC has come or gone since the last call. */
bool usb_out_tick(bool on, bool awake);

const char *usb_out_device(void);        /* its ALSA name, NULL with none */
const char *usb_out_name(void);          /* as the DAC calls itself */
const char *usb_out_key(void);           /* its USB ids, "usb-05ac:110a" */
int usb_out_bits(void);                  /* the widest samples it takes: 16, 24 or 32 */
bool usb_out_has_rate(unsigned rate);
unsigned usb_out_rate(unsigned track_rate);  /* the rate to play a track at */
bool usb_out_hosting(void);              /* the R1 is the host: the power on the cable is its own */
bool usb_out_owns_port(void);            /* the port's role is decided here */
bool usb_out_gone(void);                 /* the one in use has no card any more; any thread */
void usb_out_refused(void);              /* it would not play: left alone until it is plugged in again */
void usb_out_sleep(void);                /* the system is about to sleep */

#endif /* USB_OUT_HIBY_H */
