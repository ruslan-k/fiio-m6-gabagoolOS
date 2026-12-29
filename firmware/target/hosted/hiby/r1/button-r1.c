/***************************************************************************
 *             __________               __   ___
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2017 Marcin Bukat
 * Copyright (C) 2025 by Melissa Autumn/Marc Aarts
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
#include <linux/input.h>

#include "button.h"
#include "button-target.h"
#include "touchscreen.h"
#ifdef HAVE_BACKLIGHT
#include "backlight.h"
#endif /* HAVE_BACKLIGHT */

/*
 *   /dev/input/event0: md-gpio-keys (power/next)
 *   /dev/input/event1: hyn_ts (touchscreen)
 *   /dev/input/event2: jz adc keyboard (play/volume+/volume-)
 *   /dev/input/event3: earpods_adc
 *   /dev/input/event4: dynamic input devices start at 4 and increment (Bluetooth AVRCP remote control)
 */

int hw_button_map(int keycode)
{
    switch(keycode)
    {
    case KEY_VOLUMEDOWN:
        return BUTTON_DOWN;
    case KEY_VOLUMEUP:
        return BUTTON_UP;
    case KEY_PLAYPAUSE:
        return BUTTON_LEFT;
    case KEY_NEXTSONG:
        return BUTTON_RIGHT;
    case KEY_POWER:
        return BUTTON_POWER;
    case BTN_TOUCH:
        {
#ifdef HAVE_BACKLIGHT
            if (is_backlight_on(true)) {
                return BUTTON_TOUCH;
            }
            // Ignore
            return 0;
#else
            return BUTTON_TOUCH;
#endif
        }
    default:
        return 0;
    }
}

int button_map_with_id(int keycode, int id)
{
    /* GabagoolOS: the wired in-line remote (earpods_adc, input 3): one
     * click plays or pauses, two skip on, three go back, a hold seeks; its
     * clicks get a delayed release, or the press would never be seen */
    if (id == 3)
    {
        switch (keycode)
        {
            case KEY_PLAYPAUSE:    return BUTTON_PLAY | BUTTON_DELAY_RELEASE;
            case KEY_NEXTSONG:     return BUTTON_NEXT | BUTTON_DELAY_RELEASE;
            case KEY_PREVIOUSSONG: return BUTTON_PREV | BUTTON_DELAY_RELEASE;
            case KEY_FASTFORWARD:  return BUTTON_NEXT;
            case KEY_REWIND:       return BUTTON_PREV;
            case KEY_VOLUMEUP:     return BUTTON_UP;
            case KEY_VOLUMEDOWN:   return BUTTON_DOWN;
            default:               break;
        }
    }
    if (id < 4)
        return hw_button_map(keycode);
    
    /* all with a delayed release: USB-C earphones let go of a key 2 ms after
     * it goes down, between two looks, and four presses in five were lost */
    switch(keycode)
    {
        //Map bluetooth buttons:
        case KEY_PLAY:
        case KEY_PLAYCD:
        case KEY_PAUSECD:
        /* GabagoolOS: most headphones send these two for their middle
           button, and they were dropped (u/tdagari-me) */
        case KEY_PLAYPAUSE:
        case KEY_PAUSE:
            return BUTTON_PLAY | BUTTON_DELAY_RELEASE;
        /* a remote's own volume keys, as the player's */
        case KEY_VOLUMEUP:
            return BUTTON_UP | BUTTON_DELAY_RELEASE;
        case KEY_VOLUMEDOWN:
            return BUTTON_DOWN | BUTTON_DELAY_RELEASE;
        case KEY_REWIND:
        case KEY_PREVIOUSSONG:
            return BUTTON_PREV | BUTTON_DELAY_RELEASE;
        case KEY_FASTFORWARD:
        case KEY_NEXTSONG:
            return BUTTON_NEXT | BUTTON_DELAY_RELEASE;

        default:
            return 0;
    }
}
