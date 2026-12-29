/***************************************************************************
 *             __________               __   ___
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2017 Marcin Bukat
 * Copyright (C) 2019 by Roman Stolyarov
 * Copyright (C) 2025 by Melissa Autumn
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
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdbool.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "config.h"
#include "backlight-target.h"
#include "sysfs.h"
#include "panic.h"
#include "lcd.h"

#if defined(BACKLIGHT_RG_NANO)
static const char * const sysfs_bl_brightness =
    "/sys/class/backlight/backlight/brightness";

static const char * const sysfs_bl_power =
    "/sys/class/backlight/backlight/bl_power";
#elif defined(BACKLIGHT_FIIO_M6)
static const char * const sysfs_bl_brightness =
    "/sys/class/backlight/pwm_backlight/brightness";
static const char * const sysfs_bl_power =
    "/sys/class/backlight/pwm_backlight/bl_power";
#elif defined(BACKLIGHT_HIBY)
static const char * const sysfs_bl_brightness =
    "/sys/class/backlight/backlight_pwm0/brightness";

static const char * const sysfs_bl_power =
#ifdef HAVE_TOUCHSCREEN
    /* Framebuffer powers off both touch and screen */
    "/sys/class/graphics/fb0/blank";
#else
    "/sys/class/backlight/backlight_pwm0/bl_power";
#endif

#else
static const char * const sysfs_bl_brightness =
    "/sys/class/backlight/pwm-backlight.0/brightness";

static const char * const sysfs_bl_power =
    "/sys/class/backlight/pwm-backlight.0/bl_power";
#endif

#ifdef BACKLIGHT_FIIO_M6
static bool backlight_set_int(const char *path, int value)
{
    int fd = strcmp(path, sysfs_bl_power) == 0 ? 71 : 70;
    char buf[16];
    int len = snprintf(buf, sizeof buf, "%d", value);
    if (len < 0 || len >= (int)sizeof buf || lseek(fd, 0, SEEK_SET) < 0 ||
        write(fd, buf, len) != len) {
        perror("M6 backlight fd");
        return false;
    }
    return true;
}
#else
#define backlight_set_int sysfs_set_int
#endif

#if defined(BACKLIGHT_HIBY) && defined(HAVE_TOUCHSCREEN)
/* A start nobody is to see (SLOPPY_QUIET_START: the player moving itself
 * into its flash copy while the screen is dark, apps/sloppy/sloppy.c): the
 * light stays off until the interface lets it on. */
#define BL_QUIET
static bool bl_quiet;
void backlight_quiet_end(void) { bl_quiet = false; }
#endif

#ifdef HIBY_R1
/* The start left the light on at the person's own level, over a picture
 * already up (start-picture.h). Kept as it is: written again at our default,
 * it went bright and back on the way to the home screen, and switching on a
 * screen that is on can blink. GabagoolOS is the last to be handed it. */
#include "hiby/start-picture.h"
static int last_bl, bl_raw;
static bool light_kept(void)
{
    int now = 0, level = sp_light_held();
#ifndef BOOTLOADER
    sp_light_done();
#endif
    if (!level || !sysfs_get_int(sysfs_bl_brightness, &now) || now != level)
        return false;
    last_bl = 0;                         /* BACKLIGHT_POWER_ON */
    bl_raw = level;
    return true;
}
#endif

bool backlight_hw_init(void)
{
#ifdef BL_QUIET
    bl_quiet = getenv("SLOPPY_QUIET_START") != NULL;
    if (bl_quiet)
    {
        backlight_hw_off();
        backlight_hw_brightness(DEFAULT_BRIGHTNESS_SETTING);   /* kept for the first unblank */
        return true;
    }
#endif
#ifdef HIBY_R1
    if (!light_kept())
#endif
    {
        backlight_hw_on();
        backlight_hw_brightness(DEFAULT_BRIGHTNESS_SETTING);
    }
#ifdef HAVE_BUTTON_LIGHT
    buttonlight_hw_on();
#ifdef HAVE_BUTTONLIGHT_BRIGHTNESS
    buttonlight_hw_brightness(DEFAULT_BRIGHTNESS_SETTING);
#endif
#endif
    return true;
}

static int last_bl = -1;

#if defined(BACKLIGHT_HIBY) && defined(HAVE_TOUCHSCREEN) && defined(HAVE_BACKLIGHT_FINE_BRIGHTNESS)
/* Blanking fb0 turns the panel off under a lit backlight, so the picture
 * fades out slowly (about a second) instead of going black. The PWM goes
 * to 0 first, which is black at once; the level comes back on unblank. */
#define BL_DARK_FIRST
static int bl_raw = -1;                  /* the level last asked for, raw */
#endif

/* Ref: https://www.kernel.org/doc/html/latest/gpu/backlight.html#c.backlight_properties */
#define BACKLIGHT_POWER_ON 0
#define BACKLIGHT_POWER_REDUCED 1
#define BACKLIGHT_POWER_OFF 4

void backlight_hw_on(void)
{
#ifdef BL_QUIET
    if (bl_quiet)
        return;
#endif
    if (last_bl != BACKLIGHT_POWER_ON) {
#ifdef HAVE_LCD_ENABLE
        lcd_enable(true);
#endif
        last_bl = BACKLIGHT_POWER_ON;
#ifdef BACKLIGHT_FIIO_M6
        {
            /* While DECON is still powering up on its async worker, let the
             * worker turn PWM bl_power on right after presenting the woken
             * frame so the old picture never flashes first. */
            extern bool m6_lcd_unblanking(void);
            if (!m6_lcd_unblanking())
                backlight_set_int(sysfs_bl_power, last_bl);
        }
#else
        backlight_set_int(sysfs_bl_power, last_bl);
#endif
#ifdef BL_DARK_FIRST
        if (bl_raw > 0)
            backlight_set_int(sysfs_bl_brightness, bl_raw);
#endif
    }
}

void backlight_hw_off(void)
{
#ifdef BACKLIGHT_FIIO_M6
    const int off = BACKLIGHT_POWER_OFF;
#else
    const int off = BACKLIGHT_POWER_REDUCED;
#endif
    if (last_bl != off) {
#ifdef BL_DARK_FIRST
        backlight_set_int(sysfs_bl_brightness, 0);
#endif
        last_bl = off;
        backlight_set_int(sysfs_bl_power, last_bl);
#ifdef HAVE_LCD_ENABLE
        lcd_enable(false);
#endif
    }
}

#ifdef HAVE_BACKLIGHT_FINE_BRIGHTNESS
/* The driver's own range. The setting has always been written straight
 * through as 1..100, which is only right if the driver's range is 100;
 * scaling through max_brightness keeps that exactly when it is, and is
 * where resolution below 1 % comes from when it is larger. */
static int hw_max_brightness(void)
{
    static int hw_max = -1;
    if (hw_max < 0)
    {
        char path[64];
        const char *slash = strrchr(sysfs_bl_brightness, '/');
        size_t dir = slash ? (size_t)(slash - sysfs_bl_brightness) : 0;
        snprintf(path, sizeof(path), "%.*s/max_brightness",
                 (int)dir, sysfs_bl_brightness);
        if (!sysfs_get_int(path, &hw_max) || hw_max <= 0)
            hw_max = MAX_BRIGHTNESS_SETTING;
    }
    return hw_max;
}

static int hw_raw(int permille)
{
    int max = hw_max_brightness();
    int raw;

    if (permille > 1000)
        permille = 1000;
    raw = (permille * max + 500) / 1000;
    /* The R1's PWM backlight goes dark (and flickers) at a full duty
     * cycle: the top of the range stays a few percent short of it. */
    if (max > 1 && raw > max * 97 / 100)
        raw = max * 97 / 100;
    return raw < 1 ? 1 : raw;
}
/* what a brightness setting is to the driver */
int backlight_hw_raw(int brightness)
{
    return hw_raw(brightness * 1000 / MAX_BRIGHTNESS_SETTING);
}

void backlight_hw_brightness_fine(int permille)
{
    int raw = hw_raw(permille);
#ifdef BL_DARK_FIRST
    bl_raw = raw;
    if (last_bl != BACKLIGHT_POWER_ON && last_bl != -1)
        return;                          /* dark: set on unblank */
#endif
    backlight_set_int(sysfs_bl_brightness, raw);
}
#endif

void backlight_hw_brightness(int brightness)
{
    /* cap range, just in case */
    if (brightness > MAX_BRIGHTNESS_SETTING)
        brightness = MAX_BRIGHTNESS_SETTING;
    if (brightness < MIN_BRIGHTNESS_SETTING)
        brightness = MIN_BRIGHTNESS_SETTING;

#ifdef HAVE_BACKLIGHT_FINE_BRIGHTNESS
    backlight_hw_brightness_fine(brightness * 1000 / MAX_BRIGHTNESS_SETTING);
#else
    backlight_set_int(sysfs_bl_brightness, brightness);
#endif
}

#ifdef HAVE_LCD_SLEEP
void lcd_awake(void)
{
    /* Nothing to do */
}

void lcd_sleep(void)
{
    if (last_bl != BACKLIGHT_POWER_OFF) {
        last_bl = BACKLIGHT_POWER_OFF;
        backlight_set_int(sysfs_bl_power, last_bl);
#ifdef HAVE_LCD_ENABLE
        lcd_enable(false);
#endif
    }
}
#endif
