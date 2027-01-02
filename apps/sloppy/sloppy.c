/***************************************************************************
 * GabagoolOS - touch-first interface for the FiiO M6, built on Rockbox.
 *
 * Rockbox keeps doing what it is good at (decoding, gapless playback,
 * the tag database, Bluetooth, power). Everything the user sees and touches
 * is drawn by LVGL into the Rockbox framebuffer.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 ****************************************************************************/
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* tm_gmtoff is a GNU/BSD extension used by sloppy_wifi.inc */
#endif
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "string-extra.h"
#include <time.h>
#include <math.h>
#include <pthread.h>                    /* sl_log's lock: worker threads log too, in the harness as on the R1 */
#include <sys/resource.h>               /* bl_extra() calls getrusage() in simulator builds too */
#include <unistd.h>
#include <errno.h>                      /* the card's errors (sloppy_card_error) */
#if defined(HIBY_R1) && !defined(SIMULATOR)
#include <sys/mman.h>                   /* mincore: the music buffer still to fill */
#endif
#if (defined(HIBY_LINUX) || defined(FIIO_M6_LINUX)) && !defined(SIMULATOR)
#include <sys/syscall.h>
#include <sys/mman.h>                   /* sl_give_back */
#include <sys/stat.h>                   /* the stuck song's size and time; fm_entry_size */
#include <unistd.h>
#endif
#include "system.h"
#include "kernel.h"
#include "lcd.h"
#include "button.h"
#include "touchscreen.h"
#include "backlight.h"
#include "powermgmt.h"
#include "power.h"
#include "power.h"
#include "audio.h"
#include "playback.h"
#include "audio_thread.h"
#include "playlist.h"
#include "buffering.h"
#include "settings.h"
#include "abrepeat.h"
#include "sound.h"
#include "eq.h"
#include "channel_mode.h"
#include "crossfeed.h"
#include "sloppy_ir.h"
#include "tdspeed.h"
#include "pcmbuf.h"
#include "usb.h"
#ifdef HAVE_GENERAL_PURPOSE_LED
#include "led-general-purpose.h"
#endif
#include "hiby_bluetooth.h"
#include "misc.h"
#include "tagcache.h"
#include "viewport.h"
#include "timefuncs.h"
#include "metadata.h"
#include "crc32.h"
#include "pathfuncs.h"
#include "file.h"
#include "dir.h"
#include "rbpaths.h"
#include <stdarg.h>
#include "lvgl.h"
#include "sloppy.h"
#include "sloppy_int.h"
#include "sloppy_net.h"
#include "sloppy_ota.h"
#include "sloppy_share.h"
#include "sloppy_libjob.h"
#include "sloppy_podcast.h"
#include "sloppy_subsonic.h"
#include "sloppy_abs.h"
#include "sloppy_bad_track.h"
#include "sloppy_epub.h"
#include "sloppy_png.h"
#if defined(HIBY_R1) && !defined(SIMULATOR)
#include "usb-hiby-gadget.h"            /* usb_card_handover_error() */
#include "pcm-alsa-hiby.h"
#include "usb-out-hiby.h"               /* sound out over USB-C */
#endif

/* look */
#define W LCD_WIDTH
#define H LCD_HEIGHT
#define SB_H 40                       /* status bar */
/* Zune (theme 3) is True dark underneath: every black-surface branch
 * (sl_theme() == 2) holds for it. sl_zune() adds its own type and shapes. */
/* The corner sets, by sl_radii's names: mini, badge, small, row, card, pill, sheet */
static const uint8_t sl_radii_sets[][SL_RK_N] = {
    { 0, 0, 0, 0, 0, 0, 0 },            /* Square */
    { 3, 6, 10, 14, 20, 28, 26 },       /* Soft */
    { 4, 8, 14, 20, 28, 28, 36 },      /* Round */
};
const uint8_t *sl_radii = sl_radii_sets[1];
static bool sl_zune(void);
static void sl_shape_apply(void)
{
    int k = sl_zune() ? 1 : global_settings.sloppy_corner_shape;   /* Zule draws its own square ones */
    sl_radii = sl_radii_sets[k >= 0 && k < (int)ARRAYLEN(sl_radii_sets) ? k : 1];
}
static bool sl_zune(void) { return global_settings.sloppy_theme == 3; }
/* The comic themes, 1 Night watch (4), 2 Bold panels (5), 3 Highlighter (6): Night watch is Navy
 * underneath, the other two Light. Their own colours, ink outlines with a hard shadow, a chunky
 * face for titles. */
static int sl_comic(void)
{
    int t = global_settings.sloppy_theme;
    return t >= 4 && t <= 6 ? t - 3 : 0;
}
static int sl_theme(void)
{
    if (sl_zune()) return 2;
    if (sl_comic()) return sl_comic() == 1 ? 0 : 1;
    return global_settings.sloppy_theme >= 0 && global_settings.sloppy_theme <= 2 ?
           global_settings.sloppy_theme : 0;
}
/* Navy: Dark in deep blue, a choice of its own on the Theme page; everywhere else it is Dark */
static bool sl_navy(void) { return (global_settings.sloppy_theme == 0 && global_settings.sloppy_theme_navy) || sl_comic() == 1; }
#define ZN_PINK  0xf2287a                /* the Zune's hot pink */
static uint32_t sl_accent(void)
{
    uint32_t c = (uint32_t)global_settings.sloppy_accent_color;
    if (sl_zune()) return ZN_PINK;
    if (sl_comic()) return sl_comic() == 1 ? 0xffd84d : sl_comic() == 2 ? 0x1e40af : 0x1a3d8f;
    return c <= 0xffffff ? c : 0x72d8cd;
}
static uint32_t sl_accent_ink(void)
{
    uint32_t c = sl_accent();
    int light = ((c >> 16) & 255) * 299 + ((c >> 8) & 255) * 587 + (c & 255) * 114;
    return light < 145000 ? 0xfefefe : 0x182735;   /* white text() leaves white: on a dark accent in a light theme too */
}
/* WCAG relative luminance, x 10000. The panel is small and often seen
 * outdoors, so controls keep 3:1 against their card and text 4.5:1. */
static int sl_lum(uint32_t c)
{
    double v = 0;
    static const double w[3] = { 0.2126, 0.7152, 0.0722 };
    for (int i = 0; i < 3; i++)
    {
        double x = ((c >> (16 - 8 * i)) & 255) / 255.0;
        x = x <= 0.03928 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
        v += w[i] * x;
    }
    return (int)(v * 10000 + 0.5);
}
static int sl_contrast_x10(uint32_t a, uint32_t b)
{
    int la = sl_lum(a), lb = sl_lum(b);
    if (la < lb) { int t = la; la = lb; lb = t; }
    return (la + 500) * 10 / (lb + 500);
}
/* HSV value v (0..1) and saturation sat applied to hue h (0..6) */
static uint32_t sl_hsv(double h, double sat, double v)
{
    int i = (int)h % 6;
    double f = h - (int)h, p = v * (1 - sat), q = v * (1 - sat * f), t = v * (1 - sat * (1 - f));
    double r = i == 0 ? v : i == 1 ? q : i == 2 ? p : i == 3 ? p : i == 4 ? t : v;
    double g = i == 0 ? t : i == 1 ? v : i == 2 ? v : i == 3 ? q : i == 4 ? p : p;
    double b = i == 0 ? p : i == 1 ? p : i == 2 ? t : i == 3 ? v : i == 4 ? v : q;
    return (uint32_t)(r * 255 + 0.5) << 16 | (uint32_t)(g * 255 + 0.5) << 8 | (uint32_t)(b * 255 + 0.5);
}
/* The accent on a control: the same hue lifted toward white (deepened toward black on a light
 * surface) just until it reaches the contrast asked for; a deep red left switches looking off. */
static uint32_t sl_accent_on(uint32_t surface, int min_x10)
{
    static struct { uint32_t in, surface, out; int min; } memo[4];
    static int next;
    uint32_t c = sl_accent();
    for (int i = 0; i < 4; i++)
        if (memo[i].min && memo[i].in == c && memo[i].surface == surface && memo[i].min == min_x10)
            return memo[i].out;
    /* brighter on a dark surface, deeper on a light one; once full
     * brightness is reached, saturation gives way */
    double r = (c >> 16 & 255) / 255.0, g = (c >> 8 & 255) / 255.0, b = (c & 255) / 255.0;
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double d = mx - mn, h = 0, sat = mx > 0 ? d / mx : 0;
    if (d > 0)
    {
        h = mx == r ? (g - b) / d : mx == g ? 2 + (b - r) / d : 4 + (r - g) / d;
        if (h < 0) h += 6;
    }
    bool dark = sl_lum(surface) < 1800;
    uint32_t out = c;
    for (int step = 1; step <= 40 && sl_contrast_x10(out, surface) < min_x10; step++)
    {
        double v = dark ? mx + step * 0.025 : mx - step * 0.025, s2 = sat;
        if (v > 1) { s2 = sat - (v - 1); v = 1; }
        if (v < 0) v = 0;
        if (s2 < 0) s2 = 0;
        out = sl_hsv(h, s2, v);
    }
    memo[next].in = c; memo[next].surface = surface; memo[next].min = min_x10; memo[next].out = out;
    next = (next + 1) & 3;
    return out;
}
/* text on a filled control: whichever of white and ink reads better */
static uint32_t sl_ink_on(uint32_t c)
{
    return sl_contrast_x10(0xffffff, c) >= sl_contrast_x10(0x182735, c) ? 0xfefefe : 0x182735;   /* as above */
}
/* Dark: charcoal black, surfaces one step up with hairline edges, neutral greys for secondary text.
 * Grey channels the 16-bit panel keeps equal, so none turns green on the R1. */
/* The comic ones: night-sky navy, sunny yellow under white cards, white paper; a pressed row lights
 * lighter navy, soft pink and highlighter yellow. Ink 0x141414 for words on the two light ones. */
#define SL_COMIC(night, panels, paper) (sl_comic() == 1 ? (night) : sl_comic() == 2 ? (panels) : (paper))
#define C_BG      (sl_comic() ? SL_COMIC(0x1b2a4e, 0xffd84d, 0xffffff) : sl_theme() == 1 ? 0xf1f4f7 : sl_theme() == 2 ? 0x000000 : sl_navy() ? 0x0d1219 : 0x101010)
#define C_CARD    (sl_comic() ? SL_COMIC(0x24386a, 0xffffff, 0xffffff) : sl_theme() == 1 ? 0xffffff : sl_theme() == 2 ? 0x000000 : sl_navy() ? 0x18202b : 0x181818)
#define C_CARD_P  (sl_comic() ? SL_COMIC(0x33497f, 0xffc4d6, 0xffd84d) : sl_theme() == 1 ? 0xdfe6ed : sl_theme() == 2 ? 0x111111 : sl_navy() ? 0x242f3d : 0x282828)
#define C_ACCENT  sl_accent()
#define C_TEXT    (sl_comic() > 1 ? 0x141414 : sl_theme() == 1 ? 0x182735 : 0xffffff)
#define C_SUB     (sl_comic() ? SL_COMIC(0xc3d0ea, 0x3f3f3f, 0x4a5160) : sl_theme() == 1 ? 0x43576a : sl_navy() ? 0xb3bfcb : 0xb8b8b8)
#define C_DIM     (sl_comic() ? SL_COMIC(0x9aabcc, 0x555555, 0x5b6370) : sl_theme() == 1 ? 0x5a7082 : sl_navy() ? 0x7d8a98 : 0x888888)
/* their ink outline and the hard shadow under cards and buttons */
#define C_INK     (sl_comic() == 1 ? 0x0a1020 : 0x141414)
#define C_INK_SH  SL_COMIC(0xffd84d, 0xff8fb1, 0xffd84d)
/* the accent on a card: filled controls, and text */
#define C_ACCENT_UI  sl_accent_on(C_CARD, 30)
#define C_ACCENT_TXT sl_accent_on(C_CARD, 45)
/* a sheet over everything (actions, sort, playlists), words in C_TEXT: white in light, black in
 * Zule, a grey above the cards in Dark and True dark (0x202020 stays grey on the panel, 0x1c1c1e
 * turns green) */
#define C_SHEET   (sl_zune() ? 0x0c0c0c : sl_comic() == 1 ? 0x24386a : sl_theme() == 1 ? 0xffffff : sl_navy() ? 0x1d2d3e : 0x202020)

static void sl_wallpaper_draw(lv_event_t *e);

LV_FONT_DECLARE(ss_regular_16)
LV_FONT_DECLARE(ss_regular_18)
LV_FONT_DECLARE(ss_regular_34)
LV_FONT_DECLARE(ss_regular_60)
LV_FONT_DECLARE(ss_semibold_18)
LV_FONT_DECLARE(ss_semibold_21)
LV_FONT_DECLARE(ss_semibold_23)
LV_FONT_DECLARE(ss_semibold_26)
LV_FONT_DECLARE(ss_semibold_30)
LV_FONT_DECLARE(ss_bold_28)
LV_FONT_DECLARE(ss_bold_56)
LV_FONT_DECLARE(sl_brand_50)
LV_FONT_DECLARE(sl_brand_34)
LV_FONT_DECLARE(sl_comic_30)               /* Lilita One: the comic themes' titles */
LV_FONT_DECLARE(ss_semibold_104)
LV_FONT_DECLARE(ss_regular_104)
LV_FONT_DECLARE(ss_regular_21)
LV_FONT_DECLARE(ss_regular_23)

/* Settings > Customization > Text size: four steps, each moving body and list text up a size
 * (titles, clocks and game art keep theirs). Pages read these names when they are built. */
LV_FONT_DECLARE(ss_regular_26)
LV_FONT_DECLARE(ss_semibold_34)
LV_FONT_DECLARE(ss_semibold_38)
#define SL_TEXT_STEPS 4
static int sl_text_step;
static const lv_font_t *const sl_fonts[SL_TEXT_STEPS][6] = {
    { &ss_regular_16, &ss_regular_18, &ss_semibold_18, &ss_semibold_21, &ss_semibold_23, &ss_semibold_26 },
    { &ss_regular_18, &ss_regular_21, &ss_semibold_21, &ss_semibold_23, &ss_semibold_26, &ss_semibold_30 },
    { &ss_regular_21, &ss_regular_23, &ss_semibold_23, &ss_semibold_26, &ss_semibold_30, &ss_semibold_34 },
    { &ss_regular_23, &ss_regular_26, &ss_semibold_26, &ss_semibold_30, &ss_semibold_34, &ss_semibold_38 },
};
#define SL_FONT(i) (*sl_fonts[sl_text_step][i])
static const char *const text_size_names[SL_TEXT_STEPS] = { "Standard", "Large", "Larger", "Largest" };
#define ss_regular_16  SL_FONT(0)
#define ss_regular_18  SL_FONT(1)
#define ss_semibold_18 SL_FONT(2)
#define ss_semibold_21 SL_FONT(3)
#define ss_semibold_23 SL_FONT(4)
#define ss_semibold_26 SL_FONT(5)

/* Settings > Language: interface text goes through sl_tr() (text(), toast()
 * and the label helpers). Anything not in the table stays as written. */
static const char *sl_tr(const char *s);
#include "sloppy_lang.inc"

/* time */
static uint32_t sl_ms(void)
{
    static uint64_t t0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ms = (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    uint64_t base = __atomic_load_n(&t0, __ATOMIC_RELAXED);
    if (!base)
    {
        base = ms ? ms : 1;
        uint64_t zero = 0;
        if (!__atomic_compare_exchange_n(&t0, &zero, base, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            base = zero;
    }
#ifdef SL_BATTERY_TRIAL
    return (uint32_t)(ms - base + 60001u);
#else
    return (uint32_t)(ms - base + 1u);
#endif
}

/* Line out (Settings > Sound > Output): the jack at full level for an
 * amplifier, the volume fixed, while the jack is the output (SL_OUT_JACK,
 * 0); Bluetooth and the USB DAC keep their own volume */
static bool sl_line_out_held(void)
{
    return global_settings.sloppy_line_out && global_status.sloppy_volume_on_bt == 0;
}

static lv_obj_t *wallpaper_lock_obj;
static bool wallpaper_screen_dark;
/* Set by the dark-screen timer tick: nothing may draw now, so the main loop
 * may rest. Cleared by any present (a wake draws before it clears the flag). */
static bool sl_idle_rest;
#include "sloppy_sfx.inc"
static void radio_flush(void);
static void hist_flush(void);
static void clicker_flush(void);
static void nw_flush(void);
static void nw_stop(const char *why);
static void rd_flush(void);          /* sloppy_reader.inc: where a book was left */
static void rd_open(const char *path);
static bool search_hides_mini(void);
static bool sl_reading_lyrics(void);       /* sloppy_lyrics.inc */
static void sl_screenshot(void);
static void shot_card_hide(void);   /* sloppy_shot.inc: a toast takes its place */
static bool rx_sheet_hit(int x, int y);   /* sloppy_receive.inc: LocalSend's ask under the finger */
static bool rx_sheet_up(void);
/* A start nobody is to see: the player moved itself into its flash copy
 * while the screen was dark (flash_move). It comes up dark, with no start
 * sound, and its light stays off until the screen is woken. */
static bool sl_quiet_start;
static void sl_quiet_end(void)
{
    if (!sl_quiet_start) return;
    sl_quiet_start = false;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    extern void backlight_quiet_end(void);
    backlight_quiet_end();
#endif
}
#include "sloppy_power.inc"
/* our symbols (sloppy_icons.inc): every font's chain ends at one */
extern const lv_font_t sl_sym_14, sl_sym_16, sl_sym_18, sl_sym_20, sl_sym_22, sl_sym_24, sl_sym_28, sl_sym_32, sl_sym_40, sl_sym_48;
#include "sloppy_xfont.inc"

/* log */
/* Breadcrumbs for field debugging, each line synced so the last ones survive a crash. Earlier
 * sessions are kept as sloppy.prev.log, then prev2 to prev8: a freeze takes a reset or two to
 * escape, and with one kept its log was gone by the time the card reached a computer. */
static int log_fd = -1;
static bool boot_changed;           /* a new rockbox.r1 came over USB: restart into it (sloppy_boot_changed) */
static bool log_started;            /* the previous log was rotated out this boot */
#define DB_USB_NOTE "/tmp/sloppy-usb-was-on"   /* USB mode was on: update the library (sloppy_dbupdate.inc) */
static volatile bool log_held;      /* USB mode: the card is being handed to the computer */
static volatile uint32_t card_sync_at, card_sync_took;   /* the card's last flush: when (sl_ms) and how long */
static unsigned log_dropped;        /* lines that came while it was held, past log_away */
/* ...the first 8 KB of them, written once the card is back */
static char log_away[8192];
static unsigned log_away_n;         /* bytes in it */
static bool log_sync_thread;        /* the watchdog thread syncs the log, not the writer */
static volatile bool log_unsynced;  /* lines written since its last sync */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
/* Queue log lines in RAM so the UI thread never blocks on ext4 inode_lock
 * while m6_log_sync_worker runs fdatasync/fsync on sloppy.log. */
static char m6_log_q[65536];
static unsigned m6_log_qn;
static void m6_log_flush_locked(void)
{
    if (log_fd >= 0 && m6_log_qn)
    {
        (void)write(log_fd, m6_log_q, m6_log_qn);
        m6_log_qn = 0;
        log_unsynced = true;
    }
}
#endif
/* sl_log's file, held lines and counts, one thread at a time: USB mode's hold must not land between
 * a worker's check of log_held and its open, nor a release between room taken and the copy. After
 * 200 ms without the lock (a writer stuck on the card) the line goes anyway: the watchdog's must. */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static bool log_lock_take(void)
{
    for (int i = 0; i < 200; i++)
    {
        if (!pthread_mutex_trylock(&log_lock)) return true;
        usleep(1000);
    }
    return false;
}
/* a line as the log has it: the time, the words, a newline */
static int log_line(char *b, size_t cap, const char *fmt, va_list ap)
{
    int n = snprintf(b, cap, "[%7ld.%02ld] ", current_tick / HZ, current_tick % HZ);
    n += vsnprintf(b + n, cap - n - 1, fmt, ap);
    if (n > (int)cap - 2) n = cap - 2;
    b[n++] = '\n';
    return n;
}
static int log_linef(char *b, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = log_line(b, cap, fmt, ap);
    va_end(ap);
    return n;
}
#define LOG_DIR ROCKBOX_DIR "/gabagool/"
#define LOG_KEEP 8                  /* earlier starts kept: sloppy.prev.log, sloppy.prev2.log ... */
/* only with a log there to keep: the open is tried again until the card
 * is up, and each try must not push the kept ones further back */
static bool log_rotated;
static void log_keep(void)
{
    char from[64], to[64];
    int fd = open(LOG_DIR "sloppy.log", O_RDONLY);
    if (fd < 0) return;
    close(fd);
    log_rotated = true;
    snprintf(to, sizeof to, LOG_DIR "sloppy.prev%d.log", LOG_KEEP);
    remove(to);
    for (int k = LOG_KEEP - 1; k >= 1; k--)
    {
        if (k == 1) snprintf(from, sizeof from, LOG_DIR "sloppy.prev.log");
        else snprintf(from, sizeof from, LOG_DIR "sloppy.prev%d.log", k);
        snprintf(to, sizeof to, LOG_DIR "sloppy.prev%d.log", k + 1);
        rename(from, to);
    }
    rename(LOG_DIR "sloppy.log", LOG_DIR "sloppy.prev.log");
    /* a crash's report still waiting (no Wi-Fi since): the start that ended
     * badly moves one further back; its report names it (sl_report_write).
     * Sent two clean starts later, it had held only their logs. */
    fd = open(LOG_DIR "report-pending", O_RDWR);
    if (fd >= 0)
    {
        char n[8] = "";
        int got = read(fd, n, sizeof n - 1);
        int back = got > 0 ? atoi(n) : 1;
        int len = snprintf(n, sizeof n, "%d", (back > 0 ? back : 1) + 1);
        if (lseek(fd, 0, SEEK_SET) == 0 && ftruncate(fd, 0) == 0) (void)!write(fd, n, len);
        close(fd);
    }
}
/* Two starts in a row that ended badly within a minute: a song may be crashing the player, so this
 * start plays nothing by itself and offers to skip it (trouble_note_tick). A clean end breaks the
 * chain; music the user starts ends the hold-back (periodic). */
#define SL_QUICK_END_S 60
static bool sl_trouble_start;
static bool sl_unclean_start;            /* the start before ended badly: its report may go (rs_tick) */
/* The start before ended without its last words (no power off or update restart): a freeze and
 * reset, the watchdog's restart, a crash or a flat battery. Its last lines open this log. */
static void log_last_end(void)
{
    static char tail[1536];
    int fd = open(LOG_DIR "sloppy.prev.log", O_RDONLY);
    if (fd < 0) return;
    long size = lseek(fd, 0, SEEK_END);
    long from = size > (long)sizeof tail - 1 ? size - ((long)sizeof tail - 1) : 0;
    lseek(fd, from, SEEK_SET);
    int n = read(fd, tail, sizeof tail - 1);
    if (n <= 0) { close(fd); return; }
    tail[n] = '\0';
    bool clean = strstr(tail, "power: off") || strstr(tail, "leaving for classic");
    for (char *r = tail; !clean && (r = strstr(r, "restarting")); r++)
        clean = r - tail < 16 || memcmp(r - 16, "key unanswered: ", 16);
    if (clean) { close(fd); return; }
    sl_unclean_start = true;
    long up = 0;                         /* how long it ran: its last stamped line */
    for (char *l = tail + n; l > tail; l--)
        if (l[-1] == '\n' && *l == '[') { up = strtol(l + 1, NULL, 10); break; }
    if (up < SL_QUICK_END_S)
    {
        /* quick, and the start before it too (its head says so): trouble */
        static const char was[] = "[      0.00] last start: ended without a clean shutdown, ";
        char first[sizeof was + 16];
        lseek(fd, 0, SEEK_SET);
        int k = read(fd, first, sizeof first - 1);
        if (k > (int)sizeof was - 1 && !memcmp(first, was, sizeof was - 1))
        {
            first[k] = '\0';
            char *end;
            long before = strtol(first + sizeof was - 1, &end, 10);
            sl_trouble_start = end > first + sizeof was - 1 && before < SL_QUICK_END_S;
        }
    }
    close(fd);
    char *at = tail + n;                 /* the last 12 lines, whole */
    for (int lines = 0; at > tail && lines < 13; ) if (*--at == '\n') lines++;
    if (at > tail || from > 0) at = strchr(at, '\n') ? strchr(at, '\n') + 1 : at;
    char head[160];
    int hn = snprintf(head, sizeof head, "[      0.00] last start: ended without a clean shutdown, %ld s in (a freeze and a reset, a crash or the battery); its last lines:\n", up);
    write(log_fd, head, (size_t)hn);
    for (char *line = at, *e; *line; line = e + 1)
    {
        if (!(e = strchr(line, '\n'))) break;
        write(log_fd, "    | ", 6);
        write(log_fd, line, (size_t)(e - line + 1));
    }
    if (sl_trouble_start)
    {
        static const char m[] = "[      0.00] start: the two starts before ended within a minute without a clean shutdown: nothing plays by itself\n";
        write(log_fd, m, sizeof m - 1);
    }
}
/* the line onto the card, or into log_away while it is held; log_lock held */
static void log_put(const char *b, int n)
{
    if (log_held)
    {
        if (log_away_n + (unsigned)n <= sizeof log_away) { memcpy(log_away + log_away_n, b, (size_t)n); log_away_n += (unsigned)n; }
        else log_dropped++;
        return;
    }
    if (log_fd < 0)
    {
        /* opened again after USB mode: carry on below the lines before it.
         * Until the first open succeeds (the card may still be coming up
         * when the player restarts) every try rotates again. */
        int how = log_started ? O_APPEND : O_TRUNC;
        if (!log_started)
        {
            mkdir(ROCKBOX_DIR "/gabagool");
            log_keep();
        }
        log_fd = open(ROCKBOX_DIR "/gabagool/sloppy.log", O_WRONLY | O_CREAT | how, 0640);
        if (log_fd < 0) return;
        if (!log_started && log_rotated) log_last_end();
        log_started = true;
    }
    /* A crash keeps written lines (kernel cache); only a power cut loses them. Syncing every line
     * stalls the UI, so at most every 2 s, except in the first two minutes (a forced reboot loses the
     * last steps). On the R1 the watchdog thread syncs (sl_log_sync): fsync took 250 ms a line at boot. */
    static uint32_t synced_at;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    if (log_sync_thread && (unsigned)n <= sizeof m6_log_q)
    {
        if (m6_log_qn + (unsigned)n > sizeof m6_log_q)
            m6_log_flush_locked();
        memcpy(m6_log_q + m6_log_qn, b, (size_t)n);
        m6_log_qn += (unsigned)n;
        log_unsynced = true;
        return;
    }
#endif
    if (write(log_fd, b, n) == n)
    {
        if (log_sync_thread)
            log_unsynced = true;
        else if (current_tick < 120 * HZ || sl_ms() - synced_at >= 2000)
        {
            fsync(log_fd);
            synced_at = sl_ms();
        }
    }
}
void sl_log(const char *fmt, ...)
{
    char b[512];                         /* a slow start's whole account */
    va_list ap;
    va_start(ap, fmt);
    int n = log_line(b, sizeof b, fmt, ap);
    va_end(ap);
    bool locked = log_lock_take();
    log_put(b, n);
    if (locked) pthread_mutex_unlock(&log_lock);
}

#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
extern void m6_cpu_boost(void);
void m6_async_cfg_flush(void);
#else
static inline void m6_cpu_boost(void) { }
#endif
static bool sl_atomic_write(const char *rb_path, const void *data, size_t len);
static void sl_log_flush(void)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    m6_async_cfg_flush();
    bool locked = log_lock_take();
    m6_log_flush_locked();
    if (log_fd >= 0) fsync(log_fd);
    if (locked) pthread_mutex_unlock(&log_lock);
#else
    if (log_fd >= 0) fsync(log_fd);
#endif
}

/* USB mode unmounts the card, and an open file keeps it mounted (umount: EBUSY) with both sides then
 * writing the same exFAT. So the log closes for the handover, counts lines meanwhile, reopens appending. */
static void sl_log_hold(bool on)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    if (on) m6_async_cfg_flush();
#endif
    bool locked = log_lock_take();
    if (on)
    {
        log_held = true;                /* from here a line from any thread waits in log_away */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
        m6_log_flush_locked();
#endif
        if (log_fd >= 0) { fsync(log_fd); close(log_fd); log_fd = -1; }
    }
    else
    {
        log_held = false;
        char b[200];
        if (log_away_n)
        {
            log_put(b, log_linef(b, sizeof b, "log: %u bytes written while the card was the computer's:", log_away_n));
            if (log_fd >= 0 && write(log_fd, log_away, log_away_n) == (ssize_t)log_away_n) log_unsynced = true;
        }
        if (log_dropped)
            log_put(b, log_linef(b, sizeof b, "log: %u line%s dropped while the card was the computer's", log_dropped, log_dropped == 1 ? "" : "s"));
        log_away_n = 0;
        log_dropped = 0;
    }
    if (locked) pthread_mutex_unlock(&log_lock);
}

void sl_lv_assert(const char *file, int line)
{
    const char *base = strrchr(file, '/');
    sl_log("lvgl assert: %s:%d", base ? base + 1 : file, line);
    sl_log_flush();
    for (;;) sleep(HZ);                 /* halt as before; the watchdog keeps reporting */
}

/* Sample UI work only while a panel or Cover Flow is moving. Logging each
 * frame would itself stall the card, so write one summary on exit. */
static struct {
    const char *name;
    uint32_t calls, over_16ms, gaps_over_25ms;
    uint32_t worst_us, worst_gap_us;
    uint64_t total_us, previous_us;
} sl_perf;

static uint64_t sl_perf_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000u;
}

static void sl_perf_begin(const char *name)
{
    memset(&sl_perf, 0, sizeof sl_perf);
    sl_perf.name = name;
}

static void sl_perf_sample(uint64_t started, uint32_t elapsed_us)
{
    if (!sl_perf.name) return;
    if (sl_perf.previous_us && started - sl_perf.previous_us < 200000u)
    {
        uint32_t gap = (uint32_t)(started - sl_perf.previous_us);
        if (gap > 25000u) sl_perf.gaps_over_25ms++;
        if (gap > sl_perf.worst_gap_us) sl_perf.worst_gap_us = gap;
    }
    sl_perf.previous_us = started;
    sl_perf.calls++;
    sl_perf.total_us += elapsed_us;
    if (elapsed_us > 16667u) sl_perf.over_16ms++;
    if (elapsed_us > sl_perf.worst_us) sl_perf.worst_us = elapsed_us;
}

/* Per-gesture trace, on only with a file perf-trace in .rockbox/gabagool: each touch and the 700 ms after
 * it is one sloppy.log line (passes, average, worst, count over 33 and 50 ms, what the screen did). */
static struct { bool on, active; uint32_t up_ms, start_ms, n, over33, over50, worst_us; uint64_t total_us; char doing[64]; } gp;
static void gp_pass(bool down, uint32_t took_us, const char *doing)
{
    if (!gp.on) return;
    uint32_t now = sl_ms();
    if (down && !gp.active)
    {
        gp.n = gp.over33 = gp.over50 = gp.worst_us = 0;
        gp.total_us = 0;
        gp.active = true; gp.start_ms = now; gp.up_ms = 0;
    }
    if (!gp.active) return;
    if (down) gp.up_ms = 0;
    else if (!gp.up_ms) gp.up_ms = now | 1;
    if (took_us >= 2000)                 /* a pass that drew: the idle ones would hide the rest */
    {
        gp.n++;
        gp.total_us += took_us;
    }
    if (took_us > 33000u) gp.over33++;
    if (took_us > 50000u) gp.over50++;
    if (took_us > gp.worst_us) gp.worst_us = took_us;
    strlcpy(gp.doing, doing, sizeof gp.doing);
    if (gp.up_ms && now - gp.up_ms >= 700)
    {
        sl_log("frames %s: %lu drawn in %lu ms, %lu us avg, %lu us worst, %lu over 33 ms, %lu over 50 ms", gp.doing,
               (unsigned long)gp.n, (unsigned long)(now - gp.start_ms), (unsigned long)(gp.n ? gp.total_us / gp.n : 0),
               (unsigned long)gp.worst_us, (unsigned long)gp.over33, (unsigned long)gp.over50);
        gp.active = false;
    }
}
static void sl_perf_end(void)
{
    if (!sl_perf.name) return;
    sl_log("perf %s: %lu handlers, %lu us avg, %lu us worst, %lu >16ms; "
           "%lu gaps >25ms, %lu us worst gap", sl_perf.name,
           (unsigned long)sl_perf.calls,
           (unsigned long)(sl_perf.calls ? sl_perf.total_us / sl_perf.calls : 0),
           (unsigned long)sl_perf.worst_us, (unsigned long)sl_perf.over_16ms,
           (unsigned long)sl_perf.gaps_over_25ms, (unsigned long)sl_perf.worst_gap_us);
    sl_perf.name = NULL;
}

/* RSS includes Rockbox and decoder memory, while the component counts below
 * show which UI allocations are responsible for a change. */
static unsigned long sl_perf_rss_kb(unsigned long *peak_kb)
{
    *peak_kb = 0;
    FILE *fp = fopen("/proc/self/status", "r");
    if (!fp) return 0;
    unsigned long kb = 0;
    char line[128];
    while (fgets(line, sizeof line, fp))
    {
        sscanf(line, "VmRSS: %lu", &kb);
        sscanf(line, "VmHWM: %lu", peak_kb);
    }
    fclose(fp);
    return kb;
}

/* An app's big static buffer, given back to the system when its page closes (kept, apps' buffers
 * filled memory until the R1 froze). Its whole pages read as 0 afterwards, so the app redraws on its
 * next open; the Mac clears them too so the harness sees what the R1 does. */
static void sl_give_back(void *p, size_t n)
{
    uintptr_t a = ((uintptr_t)p + 4095) & ~(uintptr_t)4095, e = ((uintptr_t)p + n) & ~(uintptr_t)4095;
    if (e <= a) return;
#if (defined(HIBY_LINUX) || defined(FIIO_M6_LINUX)) && !defined(SIMULATOR)
    madvise((void *)a, e - a, MADV_DONTNEED);
#else
    memset((void *)a, 0, e - a);
#endif
}

/* glibc returns only the top of its heap on its own, so memory freed below it grew until the R1 froze.
 * malloc_trim hands back every free page, a moment after a page closes, once nothing moves. */
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
#include <malloc.h>
#endif
static uint32_t sl_trim_at;              /* when a trim is due; 0 none */
static void sl_trim_soon(void) { sl_trim_at = sl_ms() + 400; if (!sl_trim_at) sl_trim_at = 1; }
static void sl_trim_now(const char *why)
{
    sl_trim_at = 0;
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    unsigned long peak, before = sl_perf_rss_kb(&peak);
    malloc_trim(0);
    unsigned long after = sl_perf_rss_kb(&peak);
    if (before >= after + 128)
        sl_log("memory: %lu KiB back to the system (%s), the player %lu KiB", before - after, why, after);
#else
    (void)why;
#endif
}

static void sl_perf_memory(const char *where);
#include "sloppy_cfmeter.inc"

/* display */
static lv_display_t *disp;
static lv_indev_t *touch;
static int dirty_x1, dirty_y1, dirty_x2, dirty_y2;

/* What is on the panel, for the control centre's frosted glass: read it from Rockbox's framebuffer
 * (lcd_bitmap already copies every strip there) rather than a second 768 KB copy kept each frame. */
#ifndef SL_SCREEN_PIXELS
#define SL_SCREEN_PIXELS() (lcd_set_viewport(NULL), (const uint16_t *)FBADDR(0, 0))
#define SL_SCREEN_STRIDE LCD_FBWIDTH
#endif

/* Cover Flow turns the display on its side. LVGL then renders landscape
 * strips; turn each one back to the panel's portrait orientation. */
static uint8_t *sl_rot_buf;
static size_t sl_rot_size;
static const uint8_t *sl_flush_portrait(lv_display_t *d, lv_area_t *a, const uint8_t *px)
{
    lv_display_rotation_t r = lv_display_get_rotation(d);
    if (r == LV_DISPLAY_ROTATION_0) return px;
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    size_t need = (size_t)w * h * 2;
    if (need > sl_rot_size)
    {
        free(sl_rot_buf);
        sl_rot_buf = malloc(need);
        sl_rot_size = sl_rot_buf ? need : 0;
        if (!sl_rot_buf) return px;
    }
    lv_draw_sw_rotate(px, sl_rot_buf, w, h, lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565),
                      lv_draw_buf_width_to_stride(r == LV_DISPLAY_ROTATION_180 ? w : h, LV_COLOR_FORMAT_RGB565),
                      r, LV_COLOR_FORMAT_RGB565);
    lv_display_rotate_area(d, a);
    return sl_rot_buf;
}

/* pixels put on the screen so far: how much a still copy of it (the
 * Control Center's glass, taken at touch-down) has fallen behind */
static unsigned long sl_flushed_px;
/* Upright screens draw straight into Rockbox's framebuffer (copying strips costs 3.6 ms a screen on
 * the R1); turned ones (Cover Flow, Spectrum) need rotating strips. An empty
 * /.rockbox/gabagool/partial-flush keeps strips everywhere, should the panel ever disagree. */
static bool sl_direct, sl_direct_ok;
static bool mini_core_ok;   /* the mini player's middle on screen is its own (mini_cut_cb) */
static void mini_hide(void);
static void sl_display_buffers(bool upright)
{
    static uint8_t draw_bufs[2][W * 100 * 2] __attribute__((aligned(64)));
    static bool set;
    bool direct = upright && sl_direct_ok;
    if (set && direct == sl_direct) return;
    set = true;
    if (direct)
        lv_display_set_buffers(disp, (void *)SL_SCREEN_PIXELS(), NULL, (uint32_t)W * H * 2,
                               LV_DISPLAY_RENDER_MODE_DIRECT);
    else
        lv_display_set_buffers(disp, draw_bufs[0], draw_bufs[1], sizeof draw_bufs[0],
                               LV_DISPLAY_RENDER_MODE_PARTIAL);
    sl_direct = direct;
    mini_core_ok = false;
    lv_obj_invalidate(lv_screen_active());
}
static void sl_set_rotation(lv_display_rotation_t r)
{
    /* The buffers take their row length from the display as it is turned
     * then: upright again, turn first, or the screen buffer keeps 800 px
     * rows, the frame no longer fits and LVGL asserts (a freeze on Done). */
    mini_core_ok = false;
    if (r != LV_DISPLAY_ROTATION_0) sl_display_buffers(false);
    lv_display_set_rotation(disp, r);
    if (r == LV_DISPLAY_ROTATION_0) sl_display_buffers(true);
}

static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *map)
{
    lv_area_t rotated = *area;
    const lv_area_t *a = &rotated;
    uint64_t m0 = cfm.on ? sl_perf_now_us() : 0;
    const uint8_t *px = sl_flush_portrait(d, &rotated, map);
    uint64_t m1 = cfm.on ? sl_perf_now_us() : 0;
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    sl_flushed_px += (unsigned long)w * h;
#ifdef SIMULATOR
    /* SLOPPY_FLUSH_STATS=1: log how much of the panel is redrawn, to find
     * what keeps an idle screen busy */
    static int stats = -1;
    static long stat_px, stat_n;
    static uint32_t since;
    if (stats < 0) stats = getenv("SLOPPY_FLUSH_STATS") != NULL;
    if (stats)
    {
        stat_px += (long)w * h; stat_n++;
        if (sl_ms() - since >= 1000)
        {
            sl_log("flush: %ld px in %ld strips, last %d,%d %dx%d", stat_px, stat_n, a->x1, a->y1, w, h);
            stat_px = stat_n = 0; since = sl_ms();
        }
    }
#endif
    /* a splash from a background thread can leave another viewport current */
    lcd_set_viewport(NULL);
    if (!sl_direct) lcd_bitmap((const fb_data *)px, a->x1, a->y1, w, h);   /* drawn in place otherwise */
    uint64_t m2 = cfm.on ? sl_perf_now_us() : 0;
    if (a->x1 < dirty_x1) dirty_x1 = a->x1;
    if (a->y1 < dirty_y1) dirty_y1 = a->y1;
    if (a->x2 > dirty_x2) dirty_x2 = a->x2;
    if (a->y2 > dirty_y2) dirty_y2 = a->y2;
    if (lv_display_flush_is_last(d))
    {
        sl_idle_rest = false;            /* something is on its way to the glass */
        lcd_update_rect(dirty_x1, dirty_y1, dirty_x2 - dirty_x1 + 1, dirty_y2 - dirty_y1 + 1);
        dirty_x1 = dirty_y1 = 0x7fff;
        dirty_x2 = dirty_y2 = -1;
    }
    if (cfm.on)
    {
        cfm.refr_rot += (uint32_t)(m1 - m0);
        cfm.refr_blit += (uint32_t)(m2 - m1);
        cfm.refr_present += (uint32_t)(sl_perf_now_us() - m2);
    }
    lv_display_flush_ready(d);
}

/* An ARGB8888 picture (a snapshot) as RGB565 plus an alpha plane: on this
 * RGB565 screen LVGL blends and turns that format with one multiply a pixel
 * where ARGB8888 takes three. NULL without memory. */
static lv_draw_buf_t *sl_rgb565a8_from(const lv_draw_buf_t *argb)
{
    int w = argb->header.w, h = argb->header.h;
    lv_draw_buf_t *out = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_RGB565A8, 0);
    if (!out) return NULL;
    uint8_t *a = out->data + out->header.stride * h;   /* the alpha plane follows the colours */
    for (int y = 0; y < h; y++)
    {
        const lv_color32_t *p = (const lv_color32_t *)(argb->data + y * argb->header.stride);
        uint16_t *c = (uint16_t *)(out->data + y * out->header.stride);
        for (int x = 0; x < w; x++)
        {
            c[x] = lv_color_to_u16(lv_color_make(p[x].red, p[x].green, p[x].blue));
            a[y * w + x] = p[x].alpha;
        }
    }
    return out;
}

static void periodic_ui(void);
static void per_mark(const char *name);
static void home_music_poll(void);
static void sl_card_error_note(void);
static void sl_power_redraw(lv_timer_t *t)
{
    (void)t;
    if (wallpaper_screen_dark) return;
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}
#ifdef HAVE_HIBY_BLUETOOTH
static void sl_bt_on_wake(void);
#endif
static void sl_power_finish_wake(void)
{
    if (!sl_power_wake_pending) return;
    periodic_ui();                      /* labels froze while the panel was dark */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    /* Render the woken lock screen into the Rockbox framebuffer FIRST while
     * PWM backlight is still off (bl_power == 4), then unblank DECON so
     * m6_blank_worker scans out the finished frame before turning PWM on. */
    if (!sl_power_hid_screen)
        lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lv_refr_now(disp);
#ifdef HAVE_LCD_ENABLE
    lcd_enable(true);
#endif
    sl_power_wake_pending = false;
    {
        int level = sl_power_level();
        if (sl_power_applied_level != level)
        {
            backlight_set_brightness(level);
            sl_power_applied_level = level;
        }
    }
    backlight_wake();
#ifdef HAVE_HIBY_BLUETOOTH
    sl_bt_on_wake();                    /* headphones switched on meanwhile */
#endif
    (void)sl_power_redraw;
#else
    /* The panel can lose its framebuffer while dark: draw the lock screen before the light. Enable the
     * panel first: while off, lcd_update_rect() drops the frame and the backlight shows an empty screen. */
#ifdef HAVE_LCD_ENABLE
    lcd_enable(true);
#endif
    if (!sl_power_hid_screen)
        lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lv_refr_now(disp);
    sl_power_wake_pending = false;
    {
        int level = sl_power_level();
        if (sl_power_applied_level != level)
        {
            backlight_set_brightness(level);
            sl_power_applied_level = level;
        }
    }
    backlight_wake();
#ifdef HAVE_HIBY_BLUETOOTH
    sl_bt_on_wake();                    /* headphones switched on meanwhile */
#endif
    /* The backlight thread powers the R1's panel up a moment later, and
     * the frame drawn before that can be lost: the lock screen stayed black
     * until a swipe redrew it. Draw it all again once the light is on. */
    lv_timer_t *t = lv_timer_create(sl_power_redraw, 90, NULL);
    lv_timer_set_repeat_count(t, 3);
#endif
}

/* system gestures state */
/* The system sees each contact first (top-edge pull: quick panel; rightward drag on a pushed page:
 * back). Once it claims one LVGL never sees the rest, so a swipe never also triggers its row. */
enum { G_IDLE, G_UNDECIDED, G_LVGL, G_BACK, G_PULL, G_MINI, G_SHEET, G_GAME, G_PANEL, G_GROW, G_CCPAGE, G_NP };
static int g_state = G_IDLE;
static int g_x0, g_y0, g_lx, g_ly;
static uint32_t g_t0, g_tl;
static int g_vy, g_vx;              /* recent vertical and sideways speed, px/s */
/* A tap that woke the paused touch reader but lifted before it was read:
 * 1 = press it at tap_x, tap_y on the next read, 2 = then let go. */
static int tap_replay, tap_x, tap_y;
static unsigned tap_trail_at;              /* the driver's trail, read up to here (touch_read) */
static bool tap_trail_skip;               /* the reader was paused: what it missed is not replayed */
static bool g_on_sheet;             /* may pull the Up Next sheet down */
static bool g_on_acts;              /* or a song's sheet (acts) */
static bool g_on_game;              /* a game steered by swipes (Snake) */
static bool nav_contact_blocked;
static bool g_on_mini;
static bool g_no_back;              /* contact started on a slider etc */
static bool g_mid_back;             /* may go back from mid screen, as newer iOS: nothing under it swipes sideways */
static bool g_np_out;               /* Now Playing on top, and nothing under the finger drags sideways: the edge puts it away */
static bool g_dragged;              /* a scroll must never also click a tile */
static bool quiz_active;             /* hide track titles while a music question is visible */

static void back_drag(int dx);
static void back_release(int dx, int vx);
static bool arc_side_playing(void);      /* sloppy_arcade.inc: a game held sideways, running */
static bool cf_is_open(void);
static int  page_depth(void);
static bool overlay_visible(void);
static bool pv_shown(void);               /* sloppy_preview.inc */
static void pv_close(void);
static void pv_saver_cb(lv_event_t *e);
static void pv_usb_cb(lv_event_t *e);
static bool home_shown(void);
static bool overlay_over_np(void);       /* sloppy_playback.inc */
static bool np_open;
static bool np_side_can(void);           /* Now Playing by a swipe from right to left, and away again */
static void np_side_begin(bool out);
static void np_side_drag(int dx);
static void np_side_release(int dx, int vx);
static lv_obj_t *ui_screen(void);
static bool kb_on_top(void);
static bool mini_held_off(void);
static bool gl_on_top(void);                         /* sloppy_globe.inc: the globe keeps its card where the mini player sits */
static void mini_update(void);
static bool qp_is_visible(void);
static void qp_drag_to(int dy);
static void sl_torture_boot(void);                    /* sloppy_torture.inc */
static void ha_arrange_page(void);                    /* Arrange apps and games (sloppy_settings.inc) */
static void wf_check_soon(void);                      /* sloppy_wifi.inc */
static void sl_torture_poll(void);
static void qp_glass_early(void);
static void qp_release(int dy, int vy);
static bool qp_edge_grab(int y);
static void qp_edge_drag(int dy);
static void qp_edge_release(int dy, int vy);
static void qp_pull(int dy);
static bool home_top_pull(void);          /* sloppy_refresh.inc */
static void home_top_settle(void);
static void mt_veil_off(void);
static void qp_glass_early(void);
static void qp_pull_release(int dy, int vy, int vy_now);
static bool qx_grab(int x, int y, int dx, int dy);
static void qx_drag(int dy);
static void qx_release(int dy, int vy);
static bool qx_page_grab(int x, int y, int dx, int dy);
static void qx_page_drag(int dx);
static void qx_page_release(int dx, int vx);
static void uq_show(void);
static bool something_playing(void);
static void kebab_cb(lv_event_t *e);
static void acts_open_np(int t);
static void sl_prev(void);
static void sl_next(void);
static void sl_prev_song(void);
static void np_ab_end(bool say);         /* A-B repeat ends with a skip or a new list */
static bool sr_on(void);
static void row_long_cb(lv_event_t *e);
static bool sel_on(void);
static bool sel_picking(lv_obj_t *host);
static void sel_mark(lv_obj_t *row, int track);
static void sel_tap_cb(lv_event_t *e);
static void sel_forget(void *view);
/* albums and artists: their sheets, picking them, the play menu (sloppy_playback.inc) */
enum { SEL_SONGS, SEL_ALBUMS, SEL_ARTISTS, SEL_FILES, SEL_PLAYLISTS, SEL_EPISODES };
static bool sel_kind_on(int kind);
static bool sel_has(int t);
static void sel_cell_cb(lv_event_t *e);
static void sel_cell_mark(lv_obj_t *art, int a);
static void sel_artist_cb(lv_event_t *e);
static void sel_artist_mark(lv_obj_t *row, int k0);
static void album_long_cb(lv_event_t *e);
static void album_acts_open(int a, bool pick);
static void album_delete_ask(int a);      /* sloppy_files.inc: an album's songs off the card */
static bool fm_del_allowed(void);
#include "sloppy_addon.h"
#include "sloppy_p8cat.h"
#if SL_APPS
static void xa_hold(void);              /* an add-on's app: sloppy_addonapp.inc */
static bool xa_key(int b, bool rel);
#endif
static void bootlogo_page(void);
static void offlogo_page(void);
static void usb_screen_page(void);
static void bootlogo_page_on(const char *name);
static void addons_page(void);
static void start_picture_usb_release(void);
static void start_picture_usb_back(void);
static bool usblogo_have(void);
static void usblogo_take(void);
static void usblogo_let_go(void);
static void about_page(void);
static void artist_long_cb(lv_event_t *e);
static void play_menu_button(lv_obj_t *page, int kind);
static bool st_on(void);
static bool nw_active;
static bool nw_on_top(void);
static void nw_toggle(void);
static void nw_apply_preset(int p);
static void nw_timer_menu_open(void);
static void nw_timer_select(int idx);
static void nw_poll(void);
static bool car_shown(void);
static bool car_off_shown(void);
static bool gb_theater_open(void);       /* the Gabagool clip */
static void eq_page(void);
static void play_settings_page(void);
/* Settings home, its vocabulary and its pages: sloppy_settings.inc */
static lv_obj_t *set_group(lv_obj_t *body, const char *label);
static lv_obj_t *set_row(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2, intptr_t ud);
static lv_obj_t *set_switch(lv_obj_t *g, const char *label, const char *note, bool on, void (*apply)(int value));
static lv_obj_t *set_switch_ex(lv_obj_t *g, const char *sym, uint32_t tint, const char *label, const char *note,
                               bool on, void (*apply)(int value));
static lv_obj_t *set_action(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                            lv_event_cb_t cb, void *ud);
static lv_obj_t *set_action_sub(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                                lv_event_cb_t cb, void *ud);
static lv_obj_t *set_info(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2, bool sub);
static void set_held(lv_obj_t *o, bool on);
static lv_obj_t *untouched_note(lv_obj_t *body, const char *kept);
static void untouched_hold_below(lv_obj_t *body, lv_obj_t *note);
static lv_obj_t *set_link(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                          lv_event_cb_t cb, void *ud);
static lv_obj_t *set_link_sub(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *line,
                              const char *value, lv_event_cb_t cb, void *ud);
static void set_link_text(lv_obj_t *r, const char *line, const char *value);
static lv_obj_t *set_check(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, bool on,
                           lv_event_cb_t cb, void *ud);
static void set_check_mark(lv_obj_t *chosen);
static lv_obj_t *set_danger(lv_obj_t *g, const char *sym, const char *t1, lv_event_cb_t cb, void *ud);
static lv_obj_t *set_row_button(lv_obj_t *r, int chevron, const char *sym, lv_event_cb_t cb, void *ud);
static lv_obj_t *set_slider_row(lv_obj_t *c, const char *label, const char *value, uint32_t value_color);
static void opt_steps_add(lv_obj_t *r);   /* sloppy_settings.inc: a slider row's - and + */
static lv_obj_t *set_text(lv_obj_t *g, const char *s, uint32_t color);
static void opt_note(lv_obj_t *body, const char *s);
static void opt_note_centred(lv_obj_t *body, const char *s);
static lv_obj_t *set_header(lv_obj_t *body, const char *label);
static void set_join_next(lv_obj_t *g);
static void set_sep(lv_obj_t *g, lv_obj_t *r, int x);
static bool set_rtl(void);
static void ap_page(void);
static lv_obj_t *set_field(lv_obj_t *g);
#define SET_PIC_W 72                         /* set_pick's picture */
#define SET_PIC_H 104
static lv_obj_t *set_pick(lv_obj_t *g, const char *t1, const char *t2, bool on, lv_event_cb_t cb, void *ud);
static lv_obj_t *set_pic_screen(lv_obj_t *pic, int w, int h, uint32_t bg);
static void set_confirm(lv_obj_t *body, const char *header, const char *what, const char *keep, const char *keep_sub,
                        lv_event_cb_t keep_cb, const char *go, const char *go_sub, lv_event_cb_t go_cb, bool danger);
static void qp_refresh(void);
static void label_if_changed(lv_obj_t *o, const char *value);
static lv_obj_t *icon_btn(lv_obj_t *, const char *, int, lv_event_cb_t, void *);
static bool sl_rtl(const char *s);
static void hairline(lv_obj_t *o);
static int ts_rating(int t);
static void ts_love(int t, bool love);
static void hidden_if_changed(lv_obj_t *o, bool hidden);
static uint32_t np_icon_color(void);
static void sw_attach(lv_obj_t *row, int track);
static bool sw_busy(void);
static bool pl_visible(void);
static void db_quiet_hold(uint32_t now);
static uint32_t last_touch_ms;
static lv_obj_t *mini;
static void mini_swipe_drag(int dx);
static void mini_swipe_release(int dx, int vx);
static bool uq_sheet_grab(lv_obj_t *hit);
static bool acts_sheet_grab(int x, int y);
static bool snake_takes_swipe(int y);
static bool arcade_key(int b, bool rel);   /* sloppy_arcade.inc */
static bool arc_on_top(void);
static bool t48_on_top(void);             /* the new games: sloppy_2048.inc and on */
static bool t48_key(int b, bool rel);
static bool fm_key(int b, bool rel, bool repeat);   /* sloppy_files.inc */
static bool rd_key(int b, bool rel, bool repeat);   /* sloppy_reader.inc */
static bool sdk_on_top(void);
static bool pt_on_top(void);
static bool fl_on_top(void);
static bool fl_key(int btn);
static void snake_swipe_begin(int x, int y);
static void snake_swipe_move(int x, int y);
static void snake_trail_feed(void);       /* the driver's trail: every touch sample in order */
static void snake_trail_skip(void);
static bool snake_trail_live(void);
static void santa_wake(const char *by);   /* Santa on the lock screen in December: sloppy_santa.inc */
static bool santa_month(void);
static void santa_end(void);
static void holiday_apply(int on);        /* Happy Holiday mode: falling snow on Home (sloppy_snow.inc) and Santa, one switch */
static void snow_puff(int x, int y);
static void snow_init(void);
static void spoon_trail_feed(void);       /* Freaky Spoon's presses, from the same trail */
static void spoon_trail_skip(void);
unsigned button_touch_trail_end(void);    /* button-devinput.c */
int button_touch_trail(unsigned *at, int *pos);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
int m6_touch_poll_now(int *pos);
int m6_touch_points(int *xy, int max_pts);
void m6_touch_wait_ms(unsigned int ms);
#endif
static void uq_sheet_drag(int dy);
static void uq_sheet_release(int dy, int vy);
static void acts_sheet_drag(int dy);
static void acts_sheet_release(int dy, int vy);

static void nav_guard_contact(void)
{
    int pos;
    if (button_status_wdata(&pos) & BUTTON_TOUCHSCREEN)
        nav_contact_blocked = true;
}

static bool hud_hit(int x, int y);
/* Upside down (Settings > Screen): the panel turns the picture (lcd_set_flip, in the driver's copy),
 * touches turn back and the volume keys swap. Screenshots and the glass still read pixels upright. */
static bool sl_flipped;
static void sl_flip_apply(bool on)
{
    sl_flipped = on;
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    lcd_set_flip(on);
#endif
    if (lv_screen_active()) lv_obj_invalidate(lv_screen_active());
}
static long sl_flip_key(long btn)
{
    if (!sl_flipped || btn == BUTTON_NONE || (btn & BUTTON_TOUCHSCREEN)) return btn;
    long ud = btn & (BUTTON_UP | BUTTON_DOWN);
    if (ud == BUTTON_UP || ud == BUTTON_DOWN) btn ^= BUTTON_UP | BUTTON_DOWN;
    return btn;
}
static uint32_t touch_down_since;     /* when the finger went down, 0: up (sl_hold_watch) */
static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    int pos = 0;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    int btn = m6_touch_poll_now(&pos);
#else
    int btn = button_status_wdata(&pos);
#endif
    bool down = (btn & BUTTON_TOUCHSCREEN) != 0;
    int x = pos >> 16, y = pos & 0xffff;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= W) x = W - 1;
    if (y >= H) y = H - 1;
    if (down) sl_torture_stop("a touch");   /* a person: the run ends */
    cfm_touch_read(down, x, y);
    /* A whole tap between two slow reads is never seen, but the driver's trail has it: a contact that
     * began and lifted since the last read, in place, plays back as a tap. One that moved is no tap
     * (Snake reads its swipes itself). */
    {
        static bool in, fresh, moved;
        static int sx, sy;
        int tp, td, fx = -1, fy = 0;
        if (tap_trail_skip) { tap_trail_skip = false; tap_trail_at = button_touch_trail_end(); in = false; }
        while ((td = button_touch_trail(&tap_trail_at, &tp)) >= 0)
        {
            int px = tp >> 16, py = tp & 0xffff;
            if (td && !in) { in = fresh = true; moved = false; sx = px; sy = py; }
            else if (td && (abs(px - sx) > 12 || abs(py - sy) > 12)) moved = true;
            else if (!td && in)
            {
                if (fresh && !moved) { fx = sx; fy = sy; }
                in = false;
            }
        }
        fresh = false;
        if (fx >= 0 && !down && g_state == G_IDLE && !tap_replay && fx < W && fy < H)
        {
            tap_x = fx; tap_y = fy; tap_replay = 1;
        }
    }
    if (tap_replay == 1)
    {
        if (down) tap_replay = 0;          /* still down: read it as it is */
        else { down = true; x = tap_x; y = tap_y; tap_replay = 2; }
    }
    else if (tap_replay == 2) tap_replay = 0;
    if (sl_flipped) { x = W - 1 - x; y = H - 1 - y; }   /* the panel's corner is the picture's opposite one */
    /* before the lock screen takes the contact: otherwise the reader paused
     * the moment a lock-screen swipe flickered, and came back on a stale
     * queued position (swipes logged as going down, stuck halfway) */
    if (down) { last_touch_ms = sl_ms(); db_quiet_hold(last_touch_ms); }
    if (down && !touch_down_since) touch_down_since = sl_ms() | 1;
    else if (!down) touch_down_since = 0;

    if (sl_power_filter_touch(down, x, y))
    {
        snake_trail_skip();
        spoon_trail_skip();
        if (g_state == G_NP) np_side_release(0, 0);   /* the screen went off under the finger: not left half way */
        g_state = G_IDLE;
        lv_indev_reset(indev, NULL);
        data->state = LV_INDEV_STATE_RELEASED;
        data->point.x = x; data->point.y = y;
        return;
    }
    if (nav_contact_blocked)
    {
        snake_trail_skip();
        spoon_trail_skip();
        nav_contact_blocked = down;
        if (g_state == G_NP) np_side_release(0, 0);
        g_state = G_IDLE;
        lv_indev_reset(indev, NULL);
        data->state = LV_INDEV_STATE_RELEASED;
        data->point.x = x; data->point.y = y;
        return;
    }
    snake_trail_feed();
    spoon_trail_feed();
    if (down)
    {
        /* Speed from the last few samples, not the whole contact: a flick
         * at the end of a slow drag is still a flick. */
        if (g_state != G_IDLE)
        {
            int dt = (int)(lv_tick_get() - g_tl);
            if (dt > 0)
            {
                int v = (y - g_ly) * 1000 / dt, vx = (x - g_lx) * 1000 / dt;
                g_vy = dt > 100 ? v : (g_vy + v) / 2;
                g_vx = dt > 100 ? vx : (g_vx + vx) / 2;
                g_tl = lv_tick_get();
            }
        }
        if (g_state == G_IDLE && (lv_display_get_rotation(disp) != LV_DISPLAY_ROTATION_0 || cf_is_open() ||
                                  po_is_open() || pv_shown() || arc_side_playing()))
        {
            /* Cover Flow and a preview: no system gestures; power off slider: none (its knob starts in the back-swipe
             * edge); a game held sideways: its up and down are where the Control Center pulls from */
            g_state = G_LVGL;
            g_dragged = false;
        }
        else if (g_state == G_IDLE && qp_edge_grab(y))
        {
            /* the Notification Center's bottom edge: the whole contact puts
             * it away, the list under the finger never scrolls first */
            g_state = G_PANEL;
            g_dragged = false;
            g_x0 = g_lx = x; g_y0 = g_ly = y; g_t0 = sl_ms();
            g_tl = lv_tick_get();
            g_vy = g_vx = 0;
            lv_indev_reset(indev, NULL);
        }
        else if (g_state == G_IDLE && hud_hit(x, y))
        {
            g_state = G_LVGL;                /* the volume bar: no system gestures */
            g_dragged = false;
            g_x0 = g_lx = x; g_y0 = g_ly = y; g_t0 = sl_ms();
        }
        else if (g_state == G_IDLE)
        {
            g_state = G_UNDECIDED;
            g_x0 = g_lx = x; g_y0 = g_ly = y; g_t0 = sl_ms();
            g_tl = lv_tick_get();
            g_vy = g_vx = 0;
            g_dragged = false;
            lv_obj_t *hit = lv_indev_search_obj(lv_screen_active(), &(lv_point_t){x, y});
            g_on_acts = acts_sheet_grab(x, y);
            g_on_sheet = g_on_acts || uq_sheet_grab(hit);
            g_on_game = snake_takes_swipe(y);
            bool over = car_shown() || car_off_shown() || gb_theater_open();   /* the whole screen theirs */
            g_no_back = overlay_visible() || over;
            if (y < SB_H && !g_no_back) qp_glass_early();   /* maybe a pull: blur now, not on its first frame */
            g_on_mini = false;
            g_mid_back = true;
            g_np_out = global_settings.sloppy_np_side && np_open && !overlay_over_np() && !over;
            for (lv_obj_t *o = hit; o; o = lv_obj_get_parent(o))
            {
                if (o == mini) g_on_mini = true;
                if (lv_obj_check_type(o, &lv_slider_class) || lv_obj_has_flag(o, LV_OBJ_FLAG_USER_1))
                    g_no_back = true, g_np_out = false;
                /* what swipes sideways itself keeps its swipe away from the
                 * edge: song rows (USER_3), a sideways list, a canvas, keys */
                if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_3) || lv_obj_check_type(o, &lv_canvas_class) ||
                    lv_obj_check_type(o, &lv_buttonmatrix_class) || lv_obj_check_type(o, &lv_roller_class) ||
                    ((lv_obj_get_scroll_dir(o) & LV_DIR_HOR) && lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) &&
                     (lv_obj_get_scroll_left(o) > 0 || lv_obj_get_scroll_right(o) > 0)))
                    g_mid_back = false;
            }
        }
        else if (g_state == G_UNDECIDED)
        {
            int dx = x - g_x0, dy = y - g_y0;
            if (dx * dx + dy * dy > 12 * 12)
            {
                g_dragged = true;
                if (g_on_game)
                {
                    /* the game has the whole contact: no back-swipe, no press */
                    g_state = G_GAME;          /* steered from the trail (snake_trail_feed) */
                    lv_indev_reset(indev, NULL);
                }
                else if (g_on_mini && abs(dx) > abs(dy))
                {
                    g_state = G_MINI;
                    lv_indev_reset(indev, NULL);
                }
                else if (g_on_sheet && dy > 0 && dy > abs(dx) * 6 / 5)
                {
                    g_state = G_SHEET;
                    lv_indev_reset(indev, NULL);      /* no row press, no scroll */
                }
                else if (g_y0 < SB_H && dy > 10 && dy > abs(dx) && !overlay_visible())
                {
                    g_state = G_PULL;
                    lv_indev_reset(indev, NULL);
                }
                else if (!g_on_mini && dy > 10 && dy > abs(dx) * 6 / 5 && !overlay_visible() && home_top_pull())
                {
                    /* the home screen already at its top, pulled down: the
                     * control centre, as from the status bar */
                    g_state = G_PULL;
                    lv_indev_reset(indev, NULL);
                    home_top_settle();             /* the few pixels the page had already followed the finger */
                    mt_veil_off();                 /* the tile pressed on the way: not dark in the panel's picture of the home */
                    qp_glass_early();
                }
                else if (qx_grab(g_x0, g_y0, dx, dy))
                {
                    /* the open control centre, pulled further or folded:
                     * no tile press, no scroll */
                    g_state = G_GROW;
                    lv_indev_reset(indev, NULL);
                }
                else if (qx_page_grab(g_x0, g_y0, dx, dy))
                {
                    /* the grown control centre, sideways on its shortcuts:
                     * its pages turn, no tile press */
                    g_state = G_CCPAGE;
                    lv_indev_reset(indev, NULL);
                }
                else if (dx > 0 && !g_no_back && page_depth() > 1 &&
                         (g_x0 < 48 ? dx > (dy < 0 ? -dy : dy) * 6 / 5
                                    : g_mid_back && dx > (dy < 0 ? -dy : dy) * 2))   /* mid screen: clearly sideways, not a scroll */
                {
                    g_state = G_BACK;
                    lv_indev_reset(indev, NULL);      /* cancel press, no click */
                }
                else if (dx < 0 && !g_no_back &&
                         g_mid_back && -dx > (g_x0 >= W - 48 ? abs(dy) * 6 / 5 : abs(dy) * 2) && np_side_can())   /* what swipes left itself keeps it, up to the edge: a book's pages, a song's row */
                {
                    /* the back swipe's mirror: Now Playing, in from the right under the finger */
                    g_state = G_NP;
                    lv_indev_reset(indev, NULL);
                    np_side_begin(false);
                }
                else if (g_np_out && g_x0 < 48 && dx > abs(dy) * 6 / 5)
                {
                    g_state = G_NP;                   /* and away again, as back does */
                    lv_indev_reset(indev, NULL);
                    np_side_begin(true);
                }
                else
                    g_state = G_LVGL;
            }
        }
        if (g_state == G_PANEL)
        {
            qp_edge_drag(y - g_y0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_GROW)
        {
            qx_drag(y - g_y0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_CCPAGE)
        {
            qx_page_drag(x - g_x0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_PULL)
        {
            qp_pull(y - g_y0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_BACK)
        {
            back_drag(x - g_x0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_NP)
        {
            np_side_drag(x - g_x0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_GAME)
        {
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_SHEET)
        {
            if (g_on_acts) acts_sheet_drag(y - g_y0); else uq_sheet_drag(y - g_y0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        if (g_state == G_MINI)
        {
            mini_swipe_drag(x - g_x0);
            data->state = LV_INDEV_STATE_RELEASED;
            data->point.x = x; data->point.y = y;
            g_lx = x; g_ly = y;
            return;
        }
        g_lx = x; g_ly = y;
        data->point.x = x; data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
        return;
    }

    if (g_state == G_PULL)
    {
        uint32_t dt = sl_ms() - g_t0;
        qp_pull_release(g_ly - g_y0, dt ? (g_ly - g_y0) * 1000 / (int)dt : 0,
                        lv_tick_get() - g_tl > 80 ? 0 : g_vy);
    }
    if (g_state == G_BACK)
    {
        uint32_t dt = sl_ms() - g_t0;
        back_release(g_lx - g_x0, dt ? (g_lx - g_x0) * 1000 / (int)dt : 0);
    }
    if (g_state == G_NP)     /* a finger that stopped before lifting has no flick */
        np_side_release(g_lx - g_x0, lv_tick_get() - g_tl > 80 ? 0 : g_vx);
    if (g_state == G_MINI)   /* a finger that stopped before lifting has no flick */
        mini_swipe_release(g_lx - g_x0, lv_tick_get() - g_tl > 80 ? 0 : g_vx);
    if (g_state == G_SHEET)   /* a finger that stopped before lifting has no flick */
    {
        if (g_on_acts) acts_sheet_release(g_ly - g_y0, lv_tick_get() - g_tl > 80 ? 0 : g_vy);
        else uq_sheet_release(g_ly - g_y0, lv_tick_get() - g_tl > 80 ? 0 : g_vy);
    }
    if (g_state == G_PANEL)   /* the same: a held finger lets the panel spring back */
        qp_edge_release(g_ly - g_y0, lv_tick_get() - g_tl > 80 ? 0 : g_vy);
    if (g_state == G_GROW)    /* and a held one lets it settle where it is nearer */
        qx_release(g_ly - g_y0, lv_tick_get() - g_tl > 80 ? 0 : g_vy);
    if (g_state == G_CCPAGE)  /* sideways, the same */
        qx_page_release(g_lx - g_x0, lv_tick_get() - g_tl > 80 ? 0 : g_vx);
    g_state = G_IDLE;
    data->point.x = g_lx; data->point.y = g_ly;
    data->state = LV_INDEV_STATE_RELEASED;
}

/* tokens */
/* The shapes, spaces and timings every page shares are in sloppy_int.h. */
/* elevation: 0 flat; 1 a hairline panel; 2 a knob; 3 something floating
 * over the page (mini player, banner, bubble); 4 a sheet over everything */
enum { SL_E0, SL_E1, SL_E2, SL_E3, SL_E4 };
static void sl_elevate(lv_obj_t *o, int level, lv_style_selector_t sel)
{
    static const uint8_t w[] = { 0, 0, 10, 28, 40 }, opa[] = { 0, 0, 127, 110, 153 }, dy[] = { 0, 0, 0, 6, 0 };
    lv_obj_set_style_shadow_width(o, w[level], sel);
    lv_obj_set_style_shadow_opa(o, opa[level], sel);
    lv_obj_set_style_shadow_offset_y(o, dy[level], sel);
    lv_obj_set_style_shadow_color(o, lv_color_black(), sel);
    lv_obj_set_style_shadow_offset_x(o, 0, sel);
    if (sl_comic() && level != SL_E2)
    {
        /* comic: an ink line round the outside (nothing inside moves), and a shadow with a hard
         * edge set down and right */
        int d = level == SL_E1 ? 4 : 6;
        lv_obj_set_style_border_width(o, 0, sel);
        lv_obj_set_style_outline_color(o, lv_color_hex(C_INK), sel);
        lv_obj_set_style_outline_opa(o, LV_OPA_COVER, sel);
        lv_obj_set_style_outline_pad(o, 0, sel);
        lv_obj_set_style_outline_width(o, level ? 3 : 0, sel);
        lv_obj_set_style_shadow_width(o, level ? 1 : 0, sel);
        lv_obj_set_style_shadow_opa(o, LV_OPA_COVER, sel);
        lv_obj_set_style_shadow_offset_x(o, d, sel);
        lv_obj_set_style_shadow_offset_y(o, d, sel);
        lv_obj_set_style_shadow_spread(o, 0, sel);
        lv_obj_set_style_shadow_color(o, lv_color_hex(C_INK_SH), sel);
        return;
    }
    if (level == SL_E1)
    {
        lv_obj_set_style_border_color(o, lv_color_hex(C_SUB), sel);
        lv_obj_set_style_border_opa(o, 36, sel);
        lv_obj_set_style_border_width(o, sl_zune() ? 0 : 1, sel);   /* Zule: words on black, no panel */
    }
}
/* Every slider's knob and caps: round ends on the track and the fill, a
 * white knob of one size centred on a track h high, swelling under the
 * finger and settling back on release. */
static void sl_slider_knob(lv_obj_t *s, int h, bool large)
{
    static lv_style_transition_dsc_t tr;
    static const lv_style_prop_t props[] = { LV_STYLE_PAD_TOP, LV_STYLE_PAD_BOTTOM, LV_STYLE_PAD_LEFT,
                                             LV_STYLE_PAD_RIGHT, LV_STYLE_SHADOW_WIDTH, 0 };
    if (!tr.time) lv_style_transition_dsc_init(&tr, props, lv_anim_path_ease_out, SL_T_FAST, 0, NULL);
    int rest = large ? SL_KNOB_LG : SL_KNOB, pr = large ? SL_KNOB_LG_PR : SL_KNOB_PR;
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, (rest - h) / 2, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, (pr - h) / 2, LV_PART_KNOB | LV_STATE_PRESSED);
    sl_elevate(s, SL_E2, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s, SL_E2_LIFT, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_style_transition(s, &tr, LV_PART_KNOB);
    lv_obj_set_style_transition(s, &tr, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(s, 24);
}

/* style bits */
static lv_style_t st_page, st_card, st_card_pr, st_title, st_sub, st_row, st_row_pr;

/* Press feedback eases in fast and settles back a little slower, so a tap
 * reads as a physical press rather than a snap between two frames. The
 * pressed state's transition runs on press, the default state's on release. */
static const lv_style_prop_t press_props[] = {
    LV_STYLE_BG_COLOR, LV_STYLE_BG_OPA, LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y,
    LV_STYLE_TRANSLATE_X, LV_STYLE_TEXT_OPA, 0
};
static lv_style_transition_dsc_t press_in, press_out;
static void press_motion(lv_obj_t *o)
{
    lv_obj_set_style_transition(o, &press_out, 0);
    lv_obj_set_style_transition(o, &press_in, LV_STATE_PRESSED);
}

static void styles_init(void)
{
    /* in: one frame or two, so the press shows under the finger at once */
    lv_style_transition_dsc_init(&press_in, press_props, lv_anim_path_ease_out, SL_T_TOUCH, 0, NULL);
    lv_style_transition_dsc_init(&press_out, press_props, lv_anim_path_ease_out, SL_T_PAGE, 0, NULL);
    lv_style_init(&st_page);
    lv_style_set_bg_color(&st_page, lv_color_hex(C_BG));
    lv_style_set_bg_opa(&st_page, LV_OPA_COVER);
    lv_style_set_text_color(&st_page, lv_color_hex(C_TEXT));
    lv_style_set_text_font(&st_page, &ss_semibold_21);

    lv_style_init(&st_card);
    lv_style_set_bg_color(&st_card, lv_color_hex(C_CARD));
    lv_style_set_bg_opa(&st_card, LV_OPA_COVER);
    lv_style_set_radius(&st_card, SL_R_LG);
    lv_style_set_transition(&st_card, &press_out);
    lv_style_init(&st_card_pr);
    lv_style_set_bg_color(&st_card_pr, lv_color_hex(C_CARD_P));
    lv_style_set_transition(&st_card_pr, &press_in);

    lv_style_init(&st_row);
    lv_style_set_radius(&st_row, SL_R_MD);
    lv_style_set_bg_opa(&st_row, LV_OPA_TRANSP);
    lv_style_set_bg_color(&st_row, lv_color_hex(C_CARD_P));   /* only the opacity eases: no flash of another colour */
    lv_style_set_transition(&st_row, &press_out);
    lv_style_init(&st_row_pr);
    lv_style_set_bg_opa(&st_row_pr, LV_OPA_COVER);
    lv_style_set_bg_color(&st_row_pr, lv_color_hex(C_CARD_P));
    lv_style_set_transition(&st_row_pr, &press_in);

    lv_style_init(&st_title);
    lv_style_set_text_font(&st_title, &ss_semibold_23);
    lv_style_set_text_color(&st_title, lv_color_hex(C_TEXT));
    lv_style_init(&st_sub);
    lv_style_set_text_font(&st_sub, &ss_regular_18);
    lv_style_set_text_color(&st_sub, lv_color_hex(C_SUB));
}

/* The shared styles in the current theme. styles_init runs at the splash,
 * before Rockbox has read the settings, so they start out dark. */
static void styles_retheme(void)
{
    sl_shape_apply();
    lv_style_set_radius(&st_card, sl_zune() ? 0 : SL_R_LG);   /* Zune: flat, type does the work */
    lv_style_set_radius(&st_row, SL_R_MD);
    lv_style_set_bg_color(&st_page, lv_color_hex(C_BG));
    lv_style_set_text_color(&st_page, lv_color_hex(C_TEXT));
    lv_style_set_bg_color(&st_card, lv_color_hex(C_CARD));
    lv_style_set_bg_color(&st_card_pr, lv_color_hex(C_CARD_P));
    lv_style_set_bg_color(&st_row, lv_color_hex(C_CARD_P));
    lv_style_set_bg_color(&st_row_pr, lv_color_hex(C_CARD_P));
    lv_style_set_text_color(&st_title, lv_color_hex(C_TEXT));
    lv_style_set_text_color(&st_sub, lv_color_hex(C_SUB));
    lv_obj_report_style_change(&st_page);
    lv_obj_report_style_change(&st_card);
    lv_obj_report_style_change(&st_card_pr);
    lv_obj_report_style_change(&st_row);
    lv_obj_report_style_change(&st_row_pr);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(C_BG), 0);
}

/* Lowercase as the Zune wrote it, capitals for a header: ASCII, Latin-1, Latin Extended-A and
 * Cyrillic, each pair two bytes in UTF-8 so words keep their length. Other scripts pass through. */
static uint32_t sl_recase_cp(uint32_t c, bool up)
{
    if (c >= 0xc0 && c <= 0xfe && c != 0xd7 && c != 0xf7 && c != 0xdf)   /* not the multiplication and division signs, nor sharp s */
        return up ? (c >= 0xe0 ? c - 0x20 : c) : (c < 0xe0 ? c + 0x20 : c);
    if (c >= 0x100 && c <= 0x17f && c != 0x130 && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x178 && c != 0x17f)
    {
        bool odd_up = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e);   /* the runs that start on an odd capital */
        bool is_up = odd_up ? (c & 1) : !(c & 1);
        return up == is_up ? c : up ? c - 1 : c + 1;   /* each capital's small letter follows it */
    }
    if (c >= 0x400 && c <= 0x40f) return up ? c : c + 0x50;
    if (c >= 0x410 && c <= 0x42f) return up ? c : c + 0x20;
    if (c >= 0x430 && c <= 0x44f) return up ? c - 0x20 : c;
    if (c >= 0x450 && c <= 0x45f) return up ? c - 0x50 : c;
    return c;
}
static const char *sl_recase(const char *s, char *buf, size_t n, bool up)
{
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++)
    {
        unsigned char c = (unsigned char)s[i];
        buf[i] = up ? (c >= 'a' && c <= 'z' ? (char)(c - 32) : (char)c) : (c >= 'A' && c <= 'Z' ? (char)(c + 32) : (char)c);
        unsigned char d = (unsigned char)s[i + 1];
        if (c >= 0xc3 && c <= 0xd1 && (d & 0xc0) == 0x80 && i + 2 < n)
        {
            uint32_t cp = sl_recase_cp(((uint32_t)(c & 0x1f) << 6) | (d & 0x3f), up);
            buf[i] = (char)(0xc0 | (cp >> 6));
            buf[++i] = (char)(0x80 | (cp & 0x3f));
        }
    }
    buf[i] = '\0';
    return buf;
}
static const char *sl_lower(const char *s, char *buf, size_t n) { return sl_recase(s, buf, n, false); }
/* A label's words as the theme writes them: translated, and lowercase
 * under Zune. Four buffers in turn, for the few labels of one build. */
static const char *sl_case(const char *s)
{
    static char buf[4][96];
    static int next;
    if (!sl_zune()) return sl_tr(s);
    next = (next + 1) & 3;
    return sl_lower(sl_tr(s), buf[next], sizeof buf[0]);
}
/* Hebrew or Arabic chosen in Settings > Language: right-to-left words run
 * from the right edge as the interface's own do */
static bool sl_ui_rtl(void) { return global_settings.sloppy_language == 4 || global_settings.sloppy_language == 5; }
/* A row laid out from its leading edge: the left in English, the right in
 * Hebrew and Arabic. Aligned, never set, as Settings' set_place: an
 * explicit alignment is not mirrored again by LVGL. */
static lv_align_t sl_lead(lv_align_t a)
{
    if (!sl_ui_rtl()) return a;
    switch (a)
    {
    case LV_ALIGN_TOP_LEFT: return LV_ALIGN_TOP_RIGHT;
    case LV_ALIGN_TOP_RIGHT: return LV_ALIGN_TOP_LEFT;
    case LV_ALIGN_LEFT_MID: return LV_ALIGN_RIGHT_MID;
    case LV_ALIGN_RIGHT_MID: return LV_ALIGN_LEFT_MID;
    case LV_ALIGN_BOTTOM_LEFT: return LV_ALIGN_BOTTOM_RIGHT;
    case LV_ALIGN_BOTTOM_RIGHT: return LV_ALIGN_BOTTOM_LEFT;
    default: return a;
    }
}
static void sl_align(lv_obj_t *o, lv_align_t a, int x, int y) { lv_obj_align(o, sl_lead(a), sl_ui_rtl() ? -x : x, y); }
/* words at x from the leading edge; they run from it (right-aligned in RTL,
 * a Latin name in a Hebrew list too) */
static void sl_place(lv_obj_t *l, int x, int y)
{
    sl_align(l, LV_ALIGN_TOP_LEFT, x, y);
    if (sl_ui_rtl() && lv_obj_check_type(l, &lv_label_class)) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
}
/* a row's chevron points the way the page reads */
static const char *sl_chevron(void) { return sl_ui_rtl() ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT; }
/* A count as the language writes it: 10,000 in English, 10.000 in
 * Spanish, German, Italian, Dutch and Portuguese, 10 000 in French, Polish,
 * Czech and Russian */
static const char *sl_fmt_count(char *buf, size_t n, int v)
{
    static const char sep[SL_LANG_LAST + 1] = { ',', '.', ' ', '.', ',', ',', ',', '.', '.', '.', ' ', ' ', ' ', ',' };
    int lang = global_settings.sloppy_language;
    char d[16];
    int len = snprintf(d, sizeof d, "%d", v < 0 ? 0 : v), o = 0;
    for (int i = 0; i < len && o + 2 < (int)n; i++)
    {
        if (i && (len - i) % 3 == 0) buf[o++] = sep[lang > 0 && lang <= SL_LANG_LAST ? lang : 0];
        buf[o++] = d[i];
    }
    buf[o] = '\0';
    return buf;
}
static const char *sl_upper(const char *s, char *buf, size_t n) { return sl_recase(s, buf, n, true); }
/* "80 songs" as the language says it: the count grouped its way inside
 * the singular or plural phrase from the table ("%s song", "%s songs") */
static const char *sl_count(char *buf, size_t n, int v, const char *one, const char *many)
{
    char num[16];
    snprintf(buf, n, sl_tr(v == 1 ? one : many), sl_fmt_count(num, sizeof num, v));
    return buf;
}
/* The big Zune type has ASCII only: words in another script or with
 * accents are set in the largest face that has them, not left with gaps. */
static const lv_font_t *sl_zune_font(const char *s, const lv_font_t *big)
{
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        if (*p >= 0x80) return &ss_semibold_30;
    return big;
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE);
    return o;
}
static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *f, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    const char *t = sl_tr(s);
    /* Hebrew and Arabic: a translated line reads right to left even when it
     * starts with a Latin word or a number ("R1 ...", "%s ..."); text left in
     * English finds its own way */
    lv_obj_set_style_base_dir(l, sl_ui_rtl() && t != s ? LV_BASE_DIR_RTL : LV_BASE_DIR_AUTO, 0);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color == 0xffffff ? C_TEXT : color), 0);
    return l;
}
/* words on a surface that is dark in every theme (a hero, glass): white,
 * where text() would take the light theme's dark ink */
static lv_obj_t *text_light(lv_obj_t *parent, const char *s, const lv_font_t *f)
{
    lv_obj_t *l = text(parent, s, f, 0xffffff);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    return l;
}
#define MAX_PAGES 12
static lv_obj_t *pages[MAX_PAGES];
static int npages;
/* A tap belongs to the page on top: during the 220 ms slide-in the covered page is still under the
 * finger, and a quick second tap opened a page twice (pages with globals then crashed). */
static bool on_covered_page(lv_obj_t *o)
{
    if (npages < 2) return false;
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_2))
        {
            for (int i = 0; i < npages - 1; i++)
                if (pages[i] == o) return true;
            return false;
        }
    return false;
}
static void click_drag_guard(lv_event_t *e)
{
    if ((g_dragged && lv_indev_active() == touch) ||
        (lv_indev_active() == touch && on_covered_page(lv_event_get_current_target(e))))
        lv_event_stop_processing(e);
}
/* LV_LABEL_LONG_DOT only truncates when the label has a fixed height; with
 * content height it silently wraps and overlaps whatever sits below. */
/* Arabic letters hang further below the line than the Latin font they
 * fall back from, past the quarter line LVGL lets a label draw beyond its
 * box: let it draw them. No layout moves. */
static void sl_label_deep_cb(lv_event_t *e)
{
    const lv_font_t *f = lv_obj_get_style_text_font(lv_event_get_target(e), LV_PART_MAIN);
    int below = 0;
    for (const lv_font_t *b = f->fallback; b; b = b->fallback)
        if (b->base_line - f->base_line > below) below = b->base_line - f->base_line;
    lv_event_set_ext_draw_size(e, lv_font_get_line_height(f) / 4 + below);
}
/* one line of f, with room for the deepest letters of the fonts it falls
 * back to: a fixed row that clips its words needs this much */
static int sl_line_h(const lv_font_t *f)
{
    int below = f->base_line;
    for (const lv_font_t *b = f->fallback; b; b = b->fallback)
        if (b->base_line > below) below = b->base_line;
    return lv_font_get_line_height(f) + below - f->base_line;
}
/* Arabic in s: its letters hang lower than the Latin line (sl_line_h) */
static bool sl_has_arabic(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; p && *p; p++)
        if (*p >= 0xd8 && *p <= 0xdb) return true;
    return false;
}
static void sl_label_deep(lv_obj_t *l)
{
    lv_obj_add_event_cb(l, sl_label_deep_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(l);
}
static void label_lines(lv_obj_t *l, int lines)
{
    sl_label_deep(l);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    const lv_font_t *font = lv_obj_get_style_text_font(l, LV_PART_MAIN);
    int line = lv_font_get_line_height(font) + lv_obj_get_style_text_line_space(l, LV_PART_MAIN);
    lv_obj_set_height(l, line * lines - lv_obj_get_style_text_line_space(l, LV_PART_MAIN));
}
/* Words in a button of fixed size: the text size in use, or the largest
 * smaller step whose words fit; failing even Standard, an ellipsis. A long
 * word in a long language ran out of its key, chip or tab. */
static void sl_fit_now(lv_obj_t *l, int room)
{
    const lv_font_t *f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
    int k = 0;
    while (k < 6 && sl_fonts[sl_text_step][k] != f) k++;
    if (room <= 0 || k == 6) return;
    for (int s = sl_text_step; s >= 0; s--)
    {
        lv_point_t z;
        lv_text_get_size(&z, lv_label_get_text(l), sl_fonts[s][k], lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), 0,
                         LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_set_style_text_font(l, sl_fonts[s][k], 0);
        if (z.x <= room) return;
    }
    lv_obj_set_width(l, room);
    label_lines(l, 1);
}
static void sl_fit_cb(lv_event_t *e)
{
    sl_fit_now(lv_event_get_user_data(e), lv_obj_get_content_width(lv_event_get_target(e)) - 2 * SL_SP_S);
}
/* fit l to its button, now and whenever the button is sized */
static void sl_fit(lv_obj_t *l)
{
    lv_obj_t *b = lv_obj_get_parent(l);
    lv_obj_add_event_cb(b, sl_fit_cb, LV_EVENT_SIZE_CHANGED, l);
    if (lv_obj_get_style_width(b, LV_PART_MAIN) > 0 && !LV_COORD_IS_SPEC(lv_obj_get_style_width(b, LV_PART_MAIN)))
        sl_fit_now(l, lv_obj_get_style_width(b, LV_PART_MAIN) - lv_obj_get_style_pad_left(b, LV_PART_MAIN) -
                      lv_obj_get_style_pad_right(b, LV_PART_MAIN) - 2 * SL_SP_S);
}
static void on_click(lv_obj_t *o, lv_event_cb_t cb, void *ud)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, click_drag_guard, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, ud);
}
#include "sloppy_icons.inc"

/* A generated cover: an album-coloured gradient until (unless) the art comes. With mark, a note in
 * the album's light tint; the title is printed under these covers, so not repeated in the art. */
static lv_obj_t *cover(lv_obj_t *parent, int album, int size, bool mark)
{
    const struct sl_album *al = &sl_lib.albums[album];
    lv_obj_t *c = box(parent);
    lv_obj_set_size(c, size, size);
    lv_obj_set_style_radius(c, sl_zune() ? 0 : size > 100 ? SL_R_MD : SL_R_SM, 0);   /* Zune: square art */
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hsv_to_rgb(al->hue, 62, 62), 0);
    lv_obj_set_style_bg_grad_color(c, lv_color_hsv_to_rgb((al->hue + 70) % 360, 70, 22), 0);
    lv_obj_set_style_bg_grad_dir(c, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_clip_corner(c, false, 0);
    lv_obj_t *n = NULL;
    if (mark)
    {
        int s = size * 3 / 8;
        n = sl_icon(c, IC_SONGS, s, lv_color_to_u32(lv_color_hsv_to_rgb(al->hue, 28, 88)) & 0xffffff,
                    lv_color_to_u32(lv_color_hsv_to_rgb(al->hue, 62, 62)) & 0xffffff);
        lv_obj_center(n);
        lv_obj_remove_flag(n, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(n, LV_OBJ_FLAG_EVENT_BUBBLE);
    }
    sl_art_apply(c, album, size);
    if (n && lv_obj_get_child_count(c) > 1) lv_obj_delete(n);   /* the art came at once: nothing to draw under it */
    return c;
}

static void fmt_time(char *b, int n, long ms)
{
    long s = ms < 0 ? 0 : ms / 1000;
    if (s >= 3600) snprintf(b, n, "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(b, n, "%ld:%02ld", s / 60, s % 60);   /* 3:05, as every player writes it */
}

/* How far the ears are behind Rockbox's position over Bluetooth (our ring, BlueALSA, the headphones'
 * reported delay): about 0.6-1.7 s on the R1. The jack's few tens of ms are left alone. */
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
unsigned hiby_out_delay_ms(void);
const char *hiby_pcm_get_bt_mac(void);
static unsigned sl_out_latency_ms(void) { return hiby_pcm_get_bt_mac() ? hiby_out_delay_ms() : 0; }
static bool sl_out_is_bt(void) { return hiby_pcm_get_bt_mac() != NULL; }
#else
static unsigned sl_test_out_latency_ms;  /* the harness's pretend Bluetooth delay */
static bool sl_test_out_bt;
static unsigned sl_out_latency_ms(void) { return sl_test_out_latency_ms; }
static bool sl_out_is_bt(void) { return sl_test_out_bt; }
#endif
/* Bluetooth out: BlueALSA's encoder (fdk-aac, LDAC) and daemons share the CPU and 64 MB with us, so
 * the costliest extras (full-rate visualizer, neighbour reflection, kept glass) give way. */
static bool sl_bt_streaming(void)
{
    int st = audio_status();
    return sl_out_is_bt() && (st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE);
}

/* A skip can briefly expose an invalid codec elapsed value. Keep the seek
 * controls bounded until the new track reports a usable position. The
 * position shown (progress bars, lyrics, the turntable) is the one heard. */
static unsigned long visible_elapsed(const struct mp3entry *id3)
{
    if (!id3->length ||
        (id3->elapsed > id3->length && id3->elapsed - id3->length > 2000UL))
        return 0;
    unsigned long at = id3->elapsed > id3->length ? id3->length : id3->elapsed, lag = sl_out_latency_ms();
    return at > lag ? at - lag : 0;
}

/* library state */
static int lib_state = SL_LIB_NO_DB;
static bool lib_usb_stopped;            /* USB mode stopped a library read: it starts over after */
bool sl_sort_as_written;                /* sloppy_int.h: Library options' Ignore The, A and An, off */
/* Library options the library is read and sorted with, before each read */
static void lib_options_apply(void)
{
    sl_sort_as_written = global_settings.sloppy_sort_articles != 0;
    sl_lib_keep_apart = global_settings.sloppy_albums_apart != 0;
}
/* a library read, timed for the log: all of it, and its longest step (the
 * longest the screen waited on it) */
static uint32_t lib_read_at, lib_step_max_us;
static bool lib_read_db;
static int lib_begin(void)
{
    uint64_t at = sl_perf_now_us();
    lib_read_at = sl_ms();
    int state = sl_lib_begin();
    lib_step_max_us = (uint32_t)(sl_perf_now_us() - at);
    lib_read_db = sl_lib_scanning();
    return state;
}
static lv_obj_t *lib_banner, *lib_banner_txt, *lib_banner_fill;
static void db_update_start(void);
static void db_update_begin(bool show);
static bool db_check_quiet;              /* sloppy_dbupdate.inc */
static bool dbu_showing(void);
static bool lib_ready(void)
{
    if (lib_state == SL_LIB_READY)
        return true;
    return false;
}

/* Notifications (sloppy_notify.inc): an event, a failure, and one whose
 * words can name something of yours. The file saying it is its source. */
static void notify_src_file(const char *file, int kind, unsigned flags, const char *msg);
static void notify_ex(int src, int kind, unsigned flags, int action, const char *key, const char *msg);
#define toast(m)         notify_src_file(__FILE__, 0, 0, (m))
/* Why the library isn't there yet, said for what it is (a failed read is not "still loading") */
static bool lib_first_scan;               /* the first scan of a card with no database, running */
static uint32_t lib_retry_ms;             /* a failed read is tried again then */
static int lib_retries;                   /* twice, 10 s apart, before it says so */
static void lib_failed(void);              /* below, with the notifications */
static const char *lib_state_words(void)
{
    return lib_state == SL_LIB_FAILED ? "Your library could not load. Settings > Library > Update library reads it again."
         : lib_state == SL_LIB_NO_DB ? "Your music is still being found. The first look through a card takes a few minutes."
         : "Your library is still loading";
}
static void lib_state_toast(void)
{
    sl_log("library not ready: %s%s", lib_state == SL_LIB_FAILED ? "could not read" : lib_state == SL_LIB_NO_DB ? "no database" : "loading",
           lib_first_scan ? ", first scan running" : "");
    toast(lib_state_words());
}
#define toast_warn(m)    notify_src_file(__FILE__, 1, 0, (m))
#define toast_private(m) notify_src_file(__FILE__, 0, 1, (m))

/* bug reports and Record lag (sloppy_report.inc) */
static void sl_doing_is(const char *what, const char *detail);
static bool rp_ours(const char *t);
static char sl_doing[64];                /* sloppy_report.inc: what was on screen */
static bool sl_report_write(char *path, size_t n);
static void report_make_cb(lv_event_t *e);
#if !defined(FIIO_M6_LINUX) || defined(SIMULATOR)
static void report_send_cb(lv_event_t *e);
static void rs_set(int on);
#endif
static void rs_tick(void);
static void recall_tick(void);
static void lag_set(int on);
static bool lag_rec;
static void heard_ask(const char *what, bool skip);
static void heard_before(uint32_t list_ms, uint32_t stop_ms);
/* playback */
#include "sloppy_queue.h"
#include "sloppy_albumshuf.h"
/* Something the user just picked cuts the old song: the core treats a new playlist as a manual change,
 * so crossfade on skip ran the old song under it for the whole fade. Crossfade stays inside a queue. */
static int album_chain = -1;          /* last album queued by play-through, as its albums_by_title spot */
/* A new list keeps what the user queued: note it before playlist_create()
 * wipes the old list, and queue it again once the new one plays. */
static unsigned lf_gen;                  /* a new list ends the one being filled (play_list_now) */
static int sl_new_list(const char *dir)
{
    lf_gen++;
    if (audio_status() & AUDIO_STATUS_PLAY) q_keep();
    else q_kept_n = 0;
    int result = playlist_create(dir, NULL);
    if (result < 0)
    {
        q_kept_n = 0;
        audio_stop();                 /* Rockbox has already replaced the old list */
    }
    return result;
}
static void sl_abort_list(void)
{
    q_kept_n = 0;
    audio_stop();                     /* a partial list cannot back the current decoder */
}
static void sr_stop(void);
static uint32_t list_from;            /* play_list_now: when the list being started was asked for */
/* from ms into the song at index (a cue sheet's track) */
static void sl_start_list_at(int index, unsigned long ms)
{
    if (global_settings.repeat_mode == REPEAT_AB) np_ab_end(false);
    album_chain = -1;                 /* a new list: play_album re-arms it after */
    sr_stop();                        /* and radio, which sets itself going after */
    uint32_t stop_from = sl_ms();
    if (audio_status() & AUDIO_STATUS_PLAY) audio_stop_for_play();   /* its fade goes on under the new song's start */
    heard_ask("a list started", false);
    heard_before(list_from ? stop_from - list_from : 0, sl_ms() - stop_from);   /* the time from the tap to here, for the log */
    list_from = 0;
    playlist_start(index, ms, 0);
    if (q_kept_n) sl_log("queue carried over: %d", q_restore());
}
static void sl_start_list(int index) { sl_start_list_at(index, 0); }
/* Callers pass 0 and playlist_shuffle keeps the start song first, so the first song always opened it:
 * start on a random one. The clock adds entropy so a shuffle at a fixed time after boot differs. */
static unsigned sl_shuffle_seed(void)
{
    struct tm *tm = get_time();
    unsigned seed = (unsigned)current_tick * 2654435761u
                  ^ (unsigned)(tm->tm_yday * 86400 + tm->tm_hour * 3600
                               + tm->tm_min * 60 + tm->tm_sec);
    return seed ? seed : 1;
}
/* Shuffle and unshuffle reorder the whole list, queued songs too: lift the
 * queue out first and put it back after the playing song. */
static void sl_set_shuffle(bool on)
{
    global_settings.playlist_shuffle = on;
    sl_doing_is(on ? "shuffle on" : "shuffle off", NULL);
    bool playing = (audio_status() & AUDIO_STATUS_PLAY) != 0;
    if (playing && q_keep()) q_drop();
    if (on) playlist_randomise(NULL, current_tick, true);
    else playlist_sort(NULL, true);
    if (playing) q_restore();
}
static bool play_list_now(const int *tracks, int n, int start, bool shuffle);
static bool play_list(const int *tracks, int n, int start, bool shuffle)
{
    if (!tracks || n <= 0 || start < 0 || start >= n) return false;
    album_chain = -1;
    for (int i = 0; i < n; i++)
        if (tracks[i] < 0 || tracks[i] >= sl_lib.n_tracks) return false;
    return play_list_now(tracks, n, start, shuffle);
}
/* A long list starts at once: the first LF_FIRST songs go in, the music starts, the rest follow
 * LF_STEP at a time from a timer. Laid out (and shuffled) here from the song picked, so nothing
 * moves later; it stops at the list's room. */
#define LF_FIRST 100
#define LF_STEP 200
static struct { int *ord, n, at, cap; unsigned gen; lv_timer_t *timer; uint32_t since; } lf;
static bool heard_waiting(void);       /* sloppy_report.inc */
static bool is_playing(void);
static bool sl_music_low(void);
static bool quiz_clip_on(void);         /* sloppy_quiz.inc */
static int lf_insert(const int *ord, int i, char *path)
{
    const struct sl_track *tr = &sl_lib.tracks[ord[i]];
    if (i && tr->cue && sl_lib.tracks[ord[i - 1]].cue && sl_track_same_file(ord[i], ord[i - 1]))
        return 0;                          /* a cue sheet's run: its file once */
    return playlist_insert_track(NULL, sl_track_path(ord[i], path, MAX_PATH), PLAYLIST_INSERT_LAST, false, false) < 0 ? -1 : 1;
}
static void lf_stop(void)
{
    if (lf.timer) { lv_timer_delete(lf.timer); lf.timer = NULL; }
    free(lf.ord);
    lf.ord = NULL;
}
static void lf_tick(lv_timer_t *t)
{
    (void)t;
    if (!lf.ord || lf.gen != lf_gen) { lf_stop(); return; }
    /* another list took over (radio, a podcast, a server's songs): it
     * shrank well below what this one had put in, so it is not ours */
    if (playlist_amount() + 50 < lf.cap) { sl_log("play: another list took over; the rest not added"); lf_stop(); return; }
    if (quiz_clip_on()) return;            /* Your taste's clip counts the list: after it */
    /* The first song's sound first, and its cover (made once the song is
     * open, apps/playback.c): 200 more songs each 40 ms kept the card busy
     * while the start read it. 8 s at most. */
    if ((heard_waiting() || playback_cover_owed() || sl_music_low()) && sl_ms() - lf.since < 8000) return;
    char path[MAX_PATH];
    int end = lf.at + LF_STEP < lf.n ? lf.at + LF_STEP : lf.n, added = 0;
    for (; lf.at < end; lf.at++)
    {
        if (q_room() <= 0) { sl_log("play: the list is full at %d songs", playlist_amount()); lf.at = lf.n; break; }
        int r = lf_insert(lf.ord, lf.at, path);
        if (r < 0) { sl_log("play: stopped adding at %d", lf.at); lf.at = lf.n; break; }
        added += r;
    }
    lf.cap = playlist_amount();            /* what it holds now: the take-over check */
    if (lf.at >= lf.n)
    {
        playlist_sync(NULL);               /* the card's copy, once, at the end */
        sl_log("play: the rest is in, %d songs", playlist_amount());
        lf_stop();
    }
    (void)added;
}
/* Album shuffle (sloppy_albumshuf.h): the albums in a random order, each
 * whole and in its own order. Off, songs and albums are one control on Now
 * Playing, the control centre and the phone remote; 0, 1, 2 here. */
static int sl_shuffle_state(void)
{
    return !global_settings.playlist_shuffle ? 0 : global_settings.sloppy_shuffle_albums ? 2 : 1;
}
/* A new list's songs, laid out by album with seed, in a list of the
 * caller's to free; NULL when they are one album (that would be the album
 * in order) or there is no memory: the songs are shuffled then. */
static int *sl_albums_of(const int *tracks, int n, unsigned seed)
{
    struct sl_as *e = n > 1 ? malloc((size_t)n * sizeof *e) : NULL;
    int *order = e ? malloc((size_t)n * sizeof *order) : NULL;
    if (order)
    {
        for (int i = 0; i < n; i++)
        {
            const struct sl_track *tr = &sl_lib.tracks[tracks[i]];
            sl_as_key_song(&e[i], tr->album, tr->disc, tr->num, tracks[i], i);
        }
        if (sl_as_groups(e, n))
        {
            sl_as_layout(e, n, seed, -1, order);
            for (int k = 0; k < n; k++) order[k] = tracks[order[k]];
            free(e);
            return order;
        }
    }
    free(order);
    free(e);
    return NULL;
}
/* The control file, written afresh in the new order a part at a time
 * between frames (playlist_reorder_step): all of it at once stalled the
 * screen on a long list. */
static lv_timer_t *as_write_timer;
static void as_write_tick(lv_timer_t *t)
{
    if (playlist_reorder_step()) return;
    lv_timer_delete(t);
    as_write_timer = NULL;
}
/* The list playing, laid out by album with seed, in place: the playing album carries on from the
 * playing song, the queue stays after it. Library songs key by album, others by folder.
 * resume: Rockbox replayed the seed as a song shuffle; the restored place stays. */
static bool sl_albums_lay_out(unsigned seed, bool resume)
{
    bool playing = (audio_status() & AUDIO_STATUS_PLAY) != 0;
    if (playing && q_keep()) q_drop();
    int n = playlist_amount(), done = 0;
    struct sl_as *e = n > 1 ? malloc((size_t)n * sizeof *e) : NULL;
    int *order = e ? malloc((size_t)n * sizeof *order) : NULL;
    bool ok = false, lib = lib_ready();
    if (order)
    {
        struct playlist_track_info info;
        for (; done < n; done++)
        {
            if (playlist_get_track_info(NULL, done, &info) < 0) break;
            int t = lib ? sl_lib_find_path(info.filename) : -1;
            if (t >= 0) sl_as_key_song(&e[done], sl_lib.tracks[t].album, sl_lib.tracks[t].disc, sl_lib.tracks[t].num, t, done);
            else sl_as_key_path(&e[done], info.filename, done);
            if ((done & 31) == 31) yield();
        }
        if (done == n && sl_as_groups(e, n))
        {
            int first = sl_as_layout(e, n, seed, q_cur(), order);
            ok = playlist_reorder(NULL, order, seed, resume ? -1 : first) >= 0;
            if (ok && !as_write_timer) as_write_timer = lv_timer_create(as_write_tick, 20, NULL);
        }
    }
    free(order);
    free(e);
    if (playing) q_restore();
    sl_log("shuffle albums: %d songs %s", n, ok ? "laid out" : "left as they were");
    return ok;
}
/* Laid out once a long list is all in, or after a resume once the song
 * sounds and the library is read; dropped when a new list or another
 * shuffle comes first, or after a minute. */
static lv_timer_t *as_timer;
static unsigned as_seed, as_gen;
static bool as_resume;
static int as_waits;
static void as_tick(lv_timer_t *t)
{
    lv_timer_set_period(t, 100);
    bool gone = sl_shuffle_state() != 2 || as_gen != lf_gen || ++as_waits > 600;
    if (!gone && (lf.ord || (as_resume && !lib_ready()))) return;
    lv_timer_delete(t);
    as_timer = NULL;
    if (!gone) sl_albums_lay_out(as_seed, as_resume);
}
static void sl_albums_later(unsigned seed, bool resume, uint32_t ms)
{
    if (as_timer) lv_timer_delete(as_timer);
    as_seed = seed; as_resume = resume; as_gen = lf_gen; as_waits = 0;
    as_timer = lv_timer_create(as_tick, ms, NULL);
}
static unsigned sl_albums_seed(void)
{
    unsigned seed = sl_shuffle_seed() & 0x7fffffff;   /* the control file keeps it as an int */
    return seed ? seed : 1;
}
static void sl_cycle_shuffle(void)
{
    if (sl_shuffle_state() == 1)
    {
        global_settings.sloppy_shuffle_albums = 1;
        sl_doing_is("shuffle albums", NULL);
        /* one album, or no memory: it stays a song shuffle */
        if (lf.ord) sl_albums_later(sl_albums_seed(), false, 100);   /* once the list is all in */
        else sl_albums_lay_out(sl_albums_seed(), false);
    }
    else
    {
        global_settings.sloppy_shuffle_albums = 0;
        sl_set_shuffle(!global_settings.playlist_shuffle);
    }
    replaygain_update();                  /* ReplayGain's Shuffle mode: album gain for albums */
}
static bool play_list_now(const int *tracks, int n, int start, bool shuffle)
{
    char path[MAX_PATH];
    if (shuffle && sl_shuffle_state() == 2)
    {
        /* albums: laid out here and played in that order */
        int *laid = sl_albums_of(tracks, n, sl_albums_seed());
        if (laid)
        {
            sl_log("play %d tracks: albums shuffled", n);
            bool ok = play_list_now(laid, n, 0, false);
            free(laid);
            return ok;
        }
    }
    lf_gen++;                              /* any list still filling stops */
    lf_stop();
    list_from = sl_ms() | 1;
    sl_log("play %d tracks from %d%s: %s", n, start, shuffle ? " shuffled" : "", sl_track_path(tracks[start], path, sizeof path));
    snprintf(path, sizeof path, "%d songs", n);
    sl_doing_is(shuffle ? "starting a shuffle" : "starting music", path);
    if (n > LF_FIRST * 2)
    {
        /* laid out here: from the song picked to the end, then the start
         * (in order); or all of it shuffled, as the short list below is */
        int *ord = malloc((size_t)n * sizeof *ord);
        if (ord)
        {
            for (int i = 0; i < n; i++) ord[i] = tracks[(start + i) % n];
            if (shuffle)
            {
                srand(sl_shuffle_seed());
                /* the first song too: Shuffle all asks from 0, and began on the library's first title every time */
                for (int i = n - 1; i > 0; i--) { int j = rand() % (i + 1), x = ord[i]; ord[i] = ord[j]; ord[j] = x; }
            }
            if (sl_new_list(NULL) < 0) { free(ord); toast_warn("Could not create playlist"); return false; }
            int i = 0;
            for (; i < LF_FIRST; i++)
                if (lf_insert(ord, i, path) < 0)
                {
                    free(ord);
                    sl_abort_list();
                    toast_warn("Could not load all songs. Check card space.");
                    return false;
                }
            long from = sl_lib.tracks[ord[0]].cue ? sl_lib.tracks[ord[0]].start : 0;
            sl_start_list_at(0, (unsigned long)from);
            lf.ord = ord; lf.n = n; lf.at = i; lf.gen = lf_gen; lf.cap = playlist_amount(); lf.since = sl_ms();
            lf.timer = lv_timer_create(lf_tick, 40, NULL);
            return true;
        }
    }
    if (sl_new_list(NULL) < 0)
    {
        toast_warn("Could not create playlist");
        return false;
    }
    /* a cue sheet's tracks one after another are their file once: it plays
     * on from the track picked through the rest of the sheet */
    int entries = 0, start_entry = 0;
    long from = 0;
    for (int i = 0; i < n; i++)
    {
        const struct sl_track *tr = &sl_lib.tracks[tracks[i]];
        bool same_file = i && tr->cue && sl_lib.tracks[tracks[i - 1]].cue
                         && sl_track_same_file(tracks[i], tracks[i - 1]);
        if (i == start) { start_entry = same_file ? entries - 1 : entries; from = tr->cue && !same_file ? tr->start : 0; }
        if (same_file) continue;
        if (playlist_insert_track(NULL, sl_track_path(tracks[i], path, sizeof path), PLAYLIST_INSERT_LAST, false, false) < 0)   /* it copies the path */
        {
            sl_log("playlist: stopped adding at track %d", i);
            sl_abort_list();
            toast_warn("Could not load all songs. Check card space.");
            return false;
        }
        entries++;
        if ((i & 15) == 15) yield();
    }
    /* started inside a run: the run's file from that track */
    if (sl_lib.tracks[tracks[start]].cue) from = sl_lib.tracks[tracks[start]].start;
    playlist_sync(NULL);
    if (shuffle)
    {
        unsigned seed = sl_shuffle_seed();
        srand(seed);
        start_entry = playlist_shuffle(seed, rand() % entries);
        from = 0;
    }
    sl_start_list_at(start_entry, (unsigned long)from);
    return true;
}
/* An album started in order; with play-through on, the next album in the
 * Albums list is queued while its last song plays. */
static bool play_album(int album, int start, bool shuffle)
{
    const struct sl_album *al = &sl_lib.albums[album];
    if (!play_list(al->tracks, al->n_tracks, start, shuffle)) return false;
    if (!shuffle && global_settings.sloppy_album_through)
        for (int i = 0; i < sl_lib.n_albums; i++)
            if (sl_lib.albums_by_title[i] == album) album_chain = i;
    return true;
}
static bool quiz_clip_active(void);
static void album_chain_poll(void)
{
    if (album_chain < 0 || quiz_clip_active()) return;   /* a clip is not the album */
    if (!global_settings.sloppy_album_through || !(audio_status() & AUDIO_STATUS_PLAY))
    { album_chain = -1; return; }
    if (playlist_get_display_index() < playlist_amount()) return;
    if (++album_chain >= sl_lib.n_albums) { album_chain = -1; return; }
    const struct sl_album *al = &sl_lib.albums[sl_lib.albums_by_title[album_chain]];
    char path[MAX_PATH];
    for (int i = 0; i < al->n_tracks; i++)
        if (playlist_insert_track(NULL, sl_track_path(al->tracks[i], path, sizeof path), PLAYLIST_INSERT_LAST, false, false) < 0)
        { album_chain = -1; break; }
    playlist_sync(NULL);
    sl_log("play through: queued %s", al->title);
}
static bool is_playing(void) { return (audio_status() & AUDIO_STATUS_PLAY) && !(audio_status() & AUDIO_STATUS_PAUSE); }
/* the music's sound buffer low, or run dry and refilling: the decoder first */
static bool sl_music_low(void) { return is_playing() && (pcmbuf_is_lowdata() || pcmbuf_is_starved()); }
static bool sl_bt_resume_due;              /* a route change paused, to resume shortly */
/* When playback last paused, by any hand (0: playing). A book picks up a
 * little before where it stopped, more the longer it waited: 3 seconds
 * after a short pause, 10 after a minute, 30 after an hour. */
static uint32_t sl_paused_at;
static bool sl_book_now(void);
static void sl_paused_poll(void)
{
    int st = audio_status();
    if (!(st & AUDIO_STATUS_PLAY) || !(st & AUDIO_STATUS_PAUSE)) sl_paused_at = 0;
    else if (!sl_paused_at) sl_paused_at = sl_ms();
}
static long sl_book_rewind_ms(uint32_t away)
{
    return away < 3000 ? 0 : away < 60000 ? 3000 : away < 3600000 ? 10000 : 30000;
}
static void sl_resume(void)
{
    if (global_settings.sloppy_book_rewind && sl_paused_at && sl_book_now())
    {
        struct mp3entry *id3 = audio_current_track();
        long back = sl_book_rewind_ms(sl_ms() - sl_paused_at);
        if (id3 && back)
        {
            long to = (long)id3->elapsed - back;
            audio_ff_rewind(to < 0 ? 0 : to);
        }
    }
    sl_paused_at = 0;
    audio_resume();
}
static void toggle_play(void)
{
    if (nw_active) { nw_stop(NULL); return; }
    if (nw_on_top()) { nw_toggle(); return; }
    int st = audio_status();
    sl_bt_resume_due = false;                 /* the user decides now */
    if (!(st & AUDIO_STATUS_PLAY))
    {
        heard_ask("play", false);
        if (playlist_resume() != -1)
        {
            /* Resume by the audible time when known: the saved byte offset is the decoder's read position,
             * seconds ahead of what was heard; the MP3 codec would seek there but show the older time. */
            unsigned long offset = global_status.resume_elapsed ? 0 : global_status.resume_offset;
            playlist_resume_track(global_status.resume_index, global_status.resume_crc32,
                                  global_status.resume_elapsed, offset);
            /* albums laid out here are in the control file as they play; a song shuffle Rockbox made keeps
             * only its seed, and the albums are laid out from it once the song sounds */
            if (sl_shuffle_state() == 2 && playlist_get_seed(NULL) != 0)
                sl_albums_later((unsigned)playlist_get_seed(NULL), true, 2000);
        }
    }
    else if (st & AUDIO_STATUS_PAUSE)
    {
        heard_ask("resume", false);
        sl_resume();
    }
    else
    {
        audio_pause();
        sl_paused_at = sl_ms();
    }
}

/* navigation */
static bool sb_on_wall;                   /* status bar inked for the home wallpaper */
static void statusbar_retheme(void);
static lv_obj_t *sb_ink_page;            /* the page that chose the status bar's ink (statusbar_ink) */
static uint32_t sb_ink_color;
static bool sb_ink_pending;              /* chosen while the page is built: it is the next one pushed */
static void sb_ink_forget_cb(lv_event_t *e) { if (lv_event_get_target(e) == sb_ink_page) sb_ink_page = NULL; }
static bool pet_care_locked;
/* mini player is declared above touch_read for its swipe gesture */

static int page_depth(void) { return npages; }

static void anim_x(lv_obj_t *o, int from, int to, int ms, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
    lv_anim_set_path_cb(&a, lv_anim_path_custom_bezier3);
    a.parameter.bezier3 = (lv_anim_bezier3_para_t){ LV_BEZIER_VAL_FLOAT(0.32), LV_BEZIER_VAL_FLOAT(0.72),
                                                    LV_BEZIER_VAL_FLOAT(0.0), LV_BEZIER_VAL_FLOAT(1.0) };
    if (done)
        lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

static void page_hide_cb(lv_anim_t *a)
{
    lv_obj_t *p = a->var;
    if (lv_obj_get_x(p) < 0)
        lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);   /* covered: skip drawing it */
}
static void page_delete_cb(lv_anim_t *a) { lv_obj_delete(a->var); sl_trim_soon(); }

/* Give the first visible menu items a quick, staggered entrance. Keeping the
 * reveal bounded avoids animating an entire long song or album list. */
static void ui_reveal_y(void *obj, int32_t value)
{ lv_obj_set_style_translate_y(obj, value, 0); }
static void ui_reveal_item(lv_obj_t *obj, unsigned delay)
{
    lv_obj_set_style_translate_y(obj, 12, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, 12, 0);
    lv_anim_set_duration(&a, SL_T_PAGE);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, ui_reveal_y);
    lv_anim_start(&a);
}
static void ui_reveal_page(lv_obj_t *p)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    /* On M6 the live horizontal slide is already ~12 ms/frame; adding 5
     * staggered opacity+translate-Y child animations stretches every push by
     * ~165-345 ms of extra full-card alpha blending. */
    (void)p;
    return;
#else
    if (!lv_obj_has_flag(p, LV_OBJ_FLAG_USER_2)) return;
    lv_obj_t *header = lv_obj_get_child(p, 0);
    lv_obj_t *body = lv_obj_get_child(p, 1);
    if (lv_obj_get_child_count(header))
        ui_reveal_item(lv_obj_get_child(header, lv_obj_get_child_count(header) - 1), 20);
    uint32_t count = lv_obj_get_child_count(body);
    if (count > 5) count = 5;
    for (uint32_t i = 0; i < count; i++)
        ui_reveal_item(lv_obj_get_child(body, i), 45 + i * 30);
#endif
}

/* A push slides two snapshots, not two live pages (a live slide costs about 50 ms a frame on the R1,
 * a picture is a copy). The Zune theme keeps the live slide: its big titles trail the page. */
static struct { lv_obj_t *img[2], *page, *below; lv_draw_buf_t *buf[2]; } ps;
static void ps_gone_cb(lv_event_t *e);
static long sl_mem_available_kb(void);
static bool sl_mem_room(long need_kb, const char *why);
static bool sl_app_room(long need_kb, const char *app);
#define SL_MEM_SWAP_KB 4096   /* free memory the R1 swapped under (its logs: 3.7-4.3 MB): nothing optional below it */
static long sl_mem_floor_kb(void);
/* The snapshots borrow 1.5 MB; short of memory that pushes out code and the song being read. So only
 * with the UI's floor plus 4 MB to spare after borrowing, else the live slide. -1 is no /proc (the desk). */
#define PS_KB ((long)W * H * 2 * 2 / 1024)
#define PS_SPARE_KB 4096
static bool ps_room(void)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    /* On M6 (dual Cortex-A53 + NEON lv_blend_neon.S + cpufreq boostpulse),
     * live two-page slides average ~12 ms/frame (<29 ms worst, 0 >33 ms),
     * whereas lv_snapshot_take() of two 480x800 pages stalls 70-310 ms upfront. */
    return false;
#else
    long kb = sl_mem_available_kb();
    return kb < 0 || kb - PS_KB >= sl_mem_floor_kb() + PS_SPARE_KB;
#endif
}
/* The page being left is on the screen already: its picture is copied from there, and only what lies over
 * it (the status bar, the player, the rounded corners) or was still to be redrawn is drawn. ps_look() notes,
 * before anything of the new page exists, whether the screen shows that page and nothing else. */
#include "src/misc/lv_area_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/core/lv_obj_draw_private.h"
#define PS_LEFT 4
static struct { lv_obj_t *page; unsigned long flushed; int n, foot; lv_area_t left[PS_LEFT]; } ps_seen;
static bool mini_covered(lv_obj_t *parent, uint32_t from, const lv_area_t *a);
static bool sm_waiting(void);            /* sloppy_scrollmove.inc */
#ifdef SIMULATOR
static int ps_copied, ps_drawn;          /* the tests: pictures copied from the screen, and drawn */
#endif
static bool ps_solid(lv_obj_t *o)
{
    return lv_obj_get_style_bg_opa(o, 0) == LV_OPA_COVER && lv_obj_get_style_opa(o, 0) == LV_OPA_COVER &&
           lv_obj_get_style_bg_main_opa(o, 0) == LV_OPA_COVER && lv_obj_get_style_bg_grad_opa(o, 0) == LV_OPA_COVER &&
           !lv_obj_get_style_radius(o, 0) && lv_obj_get_width(o) == W && lv_obj_get_height(o) == H && !lv_obj_get_ext_draw_size(o);
}
static void ps_look(lv_obj_t *o)
{
    ps_seen.page = NULL;
    if (!sl_direct || !o || lv_obj_get_screen(o) != lv_screen_active() || ps.page || sm_waiting() || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) || !ps_solid(o)) return;
    lv_area_t c;
    lv_obj_get_coords(o, &c);
    if (c.x1 || c.y1) return;
    int foot = H - SL_R_SCREEN;
    if (mini)                            /* hidden a moment ago, it is on the screen still */
    {
        lv_obj_get_coords(mini, &c);
        foot = LV_MIN(foot, c.y1 - lv_obj_get_ext_draw_size(mini));
    }
    if (foot < H / 2) return;
    lv_area_t mid = { 0, SB_H, W - 1, foot - 1 };
    if (mini_covered(lv_layer_top(), 0, &mid) || mini_covered(lv_layer_sys(), 0, &mid) ||
        mini_covered(lv_obj_get_parent(o), lv_obj_get_index(o) + 1, &mid)) return;
    long px = 0;
    ps_seen.n = 0;
    for (uint32_t i = 0; i < disp->inv_p; i++)
    {
        if (disp->inv_area_joined[i]) continue;
        px += (long)lv_area_get_size(&disp->inv_areas[i]);
        if (ps_seen.n == PS_LEFT || px > W * H / 3) return;
        ps_seen.left[ps_seen.n++] = disp->inv_areas[i];
    }
    ps_seen.foot = foot;
    ps_seen.flushed = sl_flushed_px;
    ps_seen.page = o;
}
/* the part of a page inside clip into its picture, as lv_snapshot_take_to_draw_buf() does the whole */
static void ps_draw(lv_obj_t *o, lv_draw_buf_t *buf, const lv_area_t *clip)
{
    lv_layer_t layer;
    lv_memzero(&layer, sizeof layer);
    layer.draw_buf = buf;
    lv_obj_get_coords(o, &layer.buf_area);
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer._clip_area = layer.buf_area;
    lv_area_t c = *clip;
    lv_area_move(&c, layer.buf_area.x1, layer.buf_area.y1);
    if (!lv_area_intersect(&layer._clip_area, &c, &layer.buf_area)) return;
    layer.phy_clip_area = layer._clip_area;
    lv_display_t *was = lv_refr_get_disp_refreshing();
    lv_layer_t *head = disp->layer_head;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);
    lv_obj_redraw(&layer, o);
    while (layer.draw_task_head)
    {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = head;
    lv_refr_set_disp_refreshing(was);
}
static lv_draw_buf_t *ps_picture(lv_obj_t *o)
{
    if (!ps_solid(o)) return lv_snapshot_take(o, LV_COLOR_FORMAT_RGB565);
    lv_draw_buf_t *buf = lv_snapshot_create_draw_buf(o, LV_COLOR_FORMAT_RGB565);
    if (!buf) return NULL;
    bool seen = ps_seen.page == o && ps_seen.flushed == sl_flushed_px;
    if (seen)
    {
        const uint16_t *screen = SL_SCREEN_PIXELS();
        for (int y = SB_H; y < ps_seen.foot; y++) memcpy(buf->data + y * buf->header.stride, &screen[y * SL_SCREEN_STRIDE], W * 2);
        ps_draw(o, buf, &(lv_area_t){ 0, 0, W - 1, SB_H - 1 });
        ps_draw(o, buf, &(lv_area_t){ 0, ps_seen.foot, W - 1, H - 1 });
        for (int i = 0; i < ps_seen.n; i++) ps_draw(o, buf, &ps_seen.left[i]);
    }
    else ps_draw(o, buf, &(lv_area_t){ 0, 0, W - 1, H - 1 });
#ifdef SIMULATOR
    if (seen) ps_copied++; else ps_drawn++;
#endif
    return buf;
}
static bool ps_back;                     /* the slide is a pop: ps.page goes at the end */
static void ps_end(void)
{
    if (!ps.page) return;
    if (ps_back)
    {
        ps_back = false;
        lv_obj_t *gone = ps.page;
        for (int i = 0; i < 2; i++) lv_anim_delete(ps.img[i], NULL);
        lv_obj_remove_event_cb(ps.page, ps_gone_cb);
        lv_obj_remove_event_cb(ps.below, ps_gone_cb);
        lv_obj_set_x(ps.below, 0);
        ps.page = ps.below = NULL;
        for (int i = 0; i < 2; i++)
        {
            lv_obj_delete(ps.img[i]);
            lv_draw_buf_destroy(ps.buf[i]);
            ps.img[i] = NULL; ps.buf[i] = NULL;
        }
        lv_obj_delete(gone);
        return;
    }
    for (int i = 0; i < 2; i++)
    {
        if (ps.img[i]) { lv_anim_delete(ps.img[i], NULL); lv_obj_delete(ps.img[i]); }
        if (ps.buf[i]) lv_draw_buf_destroy(ps.buf[i]);
        ps.img[i] = NULL; ps.buf[i] = NULL;
    }
    lv_obj_set_x(ps.page, 0);
    lv_obj_set_x(ps.below, -W * 3 / 10);
    lv_obj_add_flag(ps.below, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_event_cb(ps.page, ps_gone_cb);
    lv_obj_remove_event_cb(ps.below, ps_gone_cb);
    ps.page = ps.below = NULL;
}
static void ps_done_cb(lv_anim_t *a) { (void)a; ps_end(); }
/* a page deleted while it slides (page_bring_back, a theme change): the
 * pictures go with it */
static void ps_gone_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    if (o != ps.page && o != ps.below) return;
    lv_obj_t *other = o == ps.page ? ps.below : ps.page;
    bool back = ps_back;
    ps.page = ps.below = NULL;
    ps_back = false;
    for (int i = 0; i < 2; i++)
    {
        if (ps.img[i]) { lv_anim_delete(ps.img[i], NULL); lv_obj_delete(ps.img[i]); }
        if (ps.buf[i]) lv_draw_buf_destroy(ps.buf[i]);
        ps.img[i] = NULL; ps.buf[i] = NULL;
    }
    if (!other) return;
    lv_obj_remove_event_cb(other, ps_gone_cb);
    /* going back, the page above is out of the stack already: it goes too,
     * or it stays alive with nothing to delete it */
    if (back && other != pages[npages - 1]) { lv_obj_delete(other); return; }
    lv_obj_set_x(other, other == pages[npages - 1] ? 0 : -W * 3 / 10);
}
static bool ps_slide(lv_obj_t *p, lv_obj_t *below)
{
    if (sl_zune() || ps.page || !ps_room()) return false;
    lv_obj_set_x(p, 0);
    lv_obj_update_layout(p);
    ps.buf[0] = ps_picture(below);
    ps.buf[1] = ps.buf[0] ? ps_picture(p) : NULL;
    ps_seen.page = NULL;
    if (!ps.buf[1])
    {
        if (ps.buf[0]) lv_draw_buf_destroy(ps.buf[0]);
        ps.buf[0] = NULL;
        return false;                    /* no memory: the live slide */
    }
    ps.page = p; ps.below = below;
    lv_obj_add_event_cb(p, ps_gone_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(below, ps_gone_cb, LV_EVENT_DELETE, NULL);
    lv_obj_t *parent = lv_obj_get_parent(p);
    for (int i = 0; i < 2; i++)
    {
        ps.img[i] = lv_image_create(parent);
        lv_image_set_src(ps.img[i], ps.buf[i]);
        lv_obj_remove_flag(ps.img[i], LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_move_foreground(ps.img[0]);
    lv_obj_move_foreground(ps.img[1]);
    if (mini) lv_obj_move_foreground(mini);
    /* the pages wait just off the screen, not hidden: nothing draws them,
     * and a game on the new page runs from the first frame as before */
    lv_obj_set_x(p, W);
    lv_obj_set_x(below, -W);
    anim_x(ps.img[1], W, 0, 220, ps_done_cb);
    anim_x(ps.img[0], 0, -W * 3 / 10, 220, NULL);
    return true;
}

/* Back: the same, the other way; the page above is deleted at the end. */
static void ps_pop_done_cb(lv_anim_t *a) { (void)a; ps_end(); }
static bool ps_slide_back(lv_obj_t *p, lv_obj_t *below, int x, int ms)
{
    /* Mid-gesture back-swipe release: both pages are already live and laid out
     * on screen; taking two full-screen snapshots now costs ~250 ms to finish
     * a ~100 ms remainder. */
    if (x > 0 || sl_zune() || ps.page || !ps_room()) return false;
    lv_obj_set_x(below, 0);
    lv_obj_update_layout(below);
    ps.buf[0] = ps_picture(below);
    ps.buf[1] = ps.buf[0] ? ps_picture(p) : NULL;
    ps_seen.page = NULL;
    if (!ps.buf[1])
    {
        if (ps.buf[0]) lv_draw_buf_destroy(ps.buf[0]);
        ps.buf[0] = NULL;
        return false;
    }
    ps.page = p; ps.below = below;
    lv_obj_add_event_cb(p, ps_gone_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(below, ps_gone_cb, LV_EVENT_DELETE, NULL);
    lv_obj_t *parent = lv_obj_get_parent(p);
    for (int i = 0; i < 2; i++)
    {
        ps.img[i] = lv_image_create(parent);
        lv_image_set_src(ps.img[i], ps.buf[i]);
        lv_obj_remove_flag(ps.img[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(ps.img[i]);
    }
    if (mini) lv_obj_move_foreground(mini);
    lv_obj_set_x(p, W);
    lv_obj_set_x(below, -W);
    ps_back = true;
    anim_x(ps.img[1], x, W, ms, ps_pop_done_cb);
    anim_x(ps.img[0], -W * 3 / 10 + x * 3 / 10, 0, ms, NULL);
    return true;
}

static bool page_push_quiet;            /* the next push appears in place */
/* Settings tiles: the colour the page a tile opens wears, on it before it
 * slides in (the slide is a snapshot taken here), so it never pops in after */
static uint32_t page_wash_next;          /* 0: none; else the tint | 1 << 24 */
static void set_wash(lv_obj_t *p, uint32_t tint);
static void page_title_tx(void *o, int32_t v) { lv_obj_set_style_translate_x(o, v, 0); }
static uint64_t page_from_us;            /* measuring: when the page being built was begun */
static void page_push(lv_obj_t *p)
{
    m6_cpu_boost();
    uint64_t built = gp.on ? sl_perf_now_us() : 0;
    if (npages >= MAX_PAGES)
    {
        lv_obj_delete(p);
        return;
    }
    ps_end();                            /* one still sliding: settled first */
    lv_obj_t *below = npages ? pages[npages - 1] : NULL;
    pages[npages++] = p;
    if (page_wash_next) set_wash(p, page_wash_next & 0xffffff);
    page_wash_next = 0;
    if (sb_ink_pending)
    {
        sb_ink_page = p;
        sb_ink_pending = false;
        lv_obj_add_event_cb(p, sb_ink_forget_cb, LV_EVENT_DELETE, NULL);   /* its address may come back as another page */
    }
    statusbar_retheme();                 /* off the wallpaper; ink for the page's own background */
    lv_obj_move_foreground(p);
    if (mini)
        lv_obj_move_foreground(mini);
    if (mini && mini_held_off()) mini_hide();   /* at once: a keyboard or a game's controls hold the bottom edge */
    if (!below || page_push_quiet) ui_reveal_page(p);
    if (below && page_push_quiet)
    {
        /* opened by its own animation (the Settings search bubble): no slide */
        page_push_quiet = false;
        lv_anim_delete(below, NULL);
        lv_obj_set_x(p, 0);
        lv_obj_set_x(below, -W * 3 / 10);
        lv_obj_add_flag(below, LV_OBJ_FLAG_HIDDEN);
    }
    else if (below)
    {
        sfx_play(SFX_UI_OPEN);
        lv_anim_delete(below, NULL);
        nav_guard_contact();
        bool slides = ps_slide(p, below);
        if (gp.on && page_from_us)
            sl_log("%s: built in %lu us, its slide ready in %lu us", sl_doing, (unsigned long)(built - page_from_us),
                   (unsigned long)(sl_perf_now_us() - built));
        page_from_us = 0;
        if (slides) return;
        ui_reveal_page(p);
        anim_x(p, W, 0, 220, NULL);
        anim_x(below, lv_obj_get_x(below), -W * 3 / 10, 220, page_hide_cb);
        if (sl_zune())
        {
            /* the Zune's parallax: the big title trails the page in and
             * settles last (a translation: no redraw of anything else) */
            lv_obj_t *hdr = lv_obj_get_child(p, 0);
            lv_obj_t *title = hdr ? lv_obj_get_child(hdr, -1) : NULL;
            if (title && lv_obj_check_type(title, &lv_label_class))
            {
                lv_anim_t a;
                lv_anim_init(&a);
                lv_anim_set_var(&a, title);
                lv_anim_set_values(&a, 120, 0);
                lv_anim_set_duration(&a, SL_T_ENTER);
                lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&a, page_title_tx);
                lv_obj_set_style_translate_x(title, 120, 0);
                lv_anim_start(&a);
            }
        }
    }
}
static void page_replace(lv_obj_t *p, bool forward)
{
    if (!npages) { page_push(p); return; }
    lv_obj_t *old = pages[npages - 1];
    pages[npages - 1] = p;
    ui_reveal_page(p);
    lv_obj_move_foreground(p);
    if (mini) lv_obj_move_foreground(mini);
    nav_guard_contact();
    lv_anim_delete(old, NULL);
    anim_x(p, forward ? W : -W, 0, 200, NULL);
    anim_x(old, lv_obj_get_x(old), forward ? -W : W, 200, page_delete_cb);
}
static void page_pop_from(int x)
{
    if (pet_care_locked) return;
    if (npages < 2)
        return;
    m6_cpu_boost();
    pv_close();
    ps_end();
    ps_look(x ? NULL : pages[npages - 1]);
    sl_doing_is("back from a page", npages == 2 ? "home" : NULL);
    lv_obj_t *p = pages[--npages];
    lv_obj_t *below = pages[npages - 1];
    statusbar_retheme();                 /* back on the wallpaper, or the page under it */
    sfx_play(SFX_UI_BACK);
    if (x < 0) x = 0;
    if (x > W) x = W;
    int ms = 80 + 140 * (W - x) / W;
    nav_guard_contact();
    lv_anim_delete(p, NULL);
    lv_anim_delete(below, NULL);
    lv_obj_remove_flag(below, LV_OBJ_FLAG_HIDDEN);
    if (ps_slide_back(p, below, x, ms)) return;
    anim_x(p, x, W, ms, page_delete_cb);
    anim_x(below, -W * 3 / 10 + x * 3 / 10, 0, ms, NULL);
}
static void page_pop(void) { page_pop_from(0); }

/* Pages that keep their objects in globals (games, the transfer page) must exist once: reopened while
 * further down the stack, go back to it (a second copy left freed controls). Returns true when p was open. */
static bool page_bring_back(lv_obj_t *p)
{
    if (!p) return false;
    int i = npages - 1;
    while (i >= 0 && pages[i] != p) i--;
    if (i < 0) return false;
    if (i == npages - 1 || pet_care_locked) return true;
    while (npages - 1 > i + 1)
    {
        lv_obj_t *top = pages[--npages];
        lv_anim_delete(top, NULL);
        lv_obj_delete(top);
    }
    page_pop();                 /* the last page above it slides away */
    return true;
}

/* An album's or an artist's page, marked as such (its user data): "Go to
 * album" from a song of the album on show closes the sheet, rather than
 * opening the page again over itself. */
#define PG_ALBUM   (1 << 24)
#define PG_ARTIST  (2 << 24)
#define PG_TARTIST (3 << 24)
static bool page_top_is(intptr_t key)
{
    return npages && (intptr_t)lv_obj_get_user_data(pages[npages - 1]) == key;
}
/* Artists, Genres and a genre's albums: their rows are places in the
 * artists and genres one by one (sloppy_tags.inc) */
#define PG_TAGS    (4 << 24)
/* Split on or Keep together changed: those lists are made again (a moment
 * later, or when next asked for), so the pages built on the old ones, an
 * artist's too, go; they are under Settings, never home or on top */
static void tag_pages_drop(void)
{
    int k = 0;
    for (int i = 0; i < npages; i++)
    {
        intptr_t u = (intptr_t)lv_obj_get_user_data(pages[i]);
        if (i && i < npages - 1 && (u == PG_TAGS || (u & ~0xffffff) == PG_TARTIST))
        {
            lv_anim_delete(pages[i], NULL);
            lv_obj_delete(pages[i]);
        }
        else pages[k++] = pages[i];
    }
    npages = k;
}

static void back_drag(int dx)
{
    if (pet_care_locked) return;
    if (npages < 2) return;
    if (dx < 0) dx = 0;
    if (dx > W) dx = W;
    lv_obj_t *p = pages[npages - 1], *below = pages[npages - 2];
    lv_anim_delete(p, NULL);
    lv_anim_delete(below, NULL);
    lv_obj_remove_flag(below, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(p, dx);
    lv_obj_set_x(below, -W * 3 / 10 + dx * 3 / 10);
}
static void back_release(int dx, int vx)
{
    if (pet_care_locked) return;
    if (npages < 2) return;
    if (dx < 0) dx = 0;
    if (dx > W) dx = W;
    if (dx > W * 3 / 10 || (vx > 450 && dx > 30))
        page_pop_from(dx);
    else
    {
        lv_obj_t *p = pages[npages - 1], *below = pages[npages - 2];
        nav_guard_contact();
        anim_x(p, dx, 0, 180, NULL);
        anim_x(below, lv_obj_get_x(below), -W * 3 / 10, 180, page_hide_cb);
    }
}

static void back_cb(lv_event_t *e) { (void)e; page_pop(); }

static bool cf_is_open(void);
static void cf_close(void);
/* Which page it is, whatever the language: what its header keeps, so a page built again can go back to its place */
static uint32_t page_name(const char *title)
{
    uint32_t k = 2166136261u;
    for (const char *c = title ? title : ""; *c; c++) k = (k ^ (unsigned char)*c) * 16777619u;
    return k;
}
/* A new full-screen page with a header; returns the scrolling body. Closes Cover Flow first: it
 * deletes its own screen on exit, and a page built there would dangle in pages[]. */
static lv_obj_t *page_new(const char *title, lv_obj_t **page_out)
{
    if (gp.on) page_from_us = sl_perf_now_us();
    ps_look(npages ? pages[npages - 1] : NULL);
    /* a title of somebody's own (a network, headphones, a server, an album) is not noted: this goes in the log
     * and in bug reports, which promise to leave such names out */
    sl_doing_is("a page", !title || rp_ours(title) ? title : "one with a name of its own");
    if (cf_is_open()) cf_close();
    pv_close();                          /* it has Home in the top page's place */
    lv_obj_t *p = box(lv_screen_active());
    lv_obj_add_flag(p, LV_OBJ_FLAG_USER_2);
    lv_obj_add_style(p, &st_page, 0);
    lv_obj_set_size(p, W, H);

    lv_obj_t *hdr = box(p);
    lv_obj_set_size(hdr, W, SL_HDR_H);
    lv_obj_set_pos(hdr, 0, SB_H);
    lv_obj_set_user_data(hdr, (void *)(uintptr_t)page_name(title));
    lv_obj_t *b = NULL;
    if (npages > 0)
    {
        b = box(hdr);
        lv_obj_set_size(b, BACK_D, BACK_D);
        lv_obj_align(b, LV_ALIGN_LEFT_MID, BACK_X, 0);
        lv_obj_set_style_radius(b, SL_R_PILL, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_t *ic = text(b, LV_SYMBOL_LEFT, &sl_sym_28, 0xffffff);
        lv_obj_center(ic);
        on_click(b, back_cb, NULL);
    }
    if (sl_zune())
    {
        /* the Zune's pivot title: big, light, lowercase, running off the
         * edge. Same 66 px header (games are laid out under it): the
         * face's top bearing reaches up into the clear status bar strip. */
        char low[96];
        const char *ls = sl_lower(sl_tr(title), low, sizeof low);
        const lv_font_t *f = sl_zune_font(ls, &ss_regular_104);
        lv_obj_t *t = lv_label_create(hdr);
        lv_obj_set_style_base_dir(t, LV_BASE_DIR_AUTO, 0);
        lv_label_set_text(t, ls);
        lv_obj_set_style_text_font(t, f, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(C_TEXT), 0);
        lv_label_set_long_mode(t, LV_LABEL_LONG_CLIP);
        int x = npages > 0 ? 58 : 14;
        lv_obj_set_width(t, W - x);
        lv_obj_set_height(t, lv_font_get_line_height(f));
        /* the Zune HD's pivot title: so big it is cut off, the bodies of
         * the letters in the header and their tops lost over it */
        if (f == &ss_regular_104)
        {
            lv_obj_set_pos(t, x - 6, 62 - (lv_font_get_line_height(f) - f->base_line));
            /* the back chevron as the title's own mark: drawn as tall as
             * its x-height, standing on its baseline (62), in a stroke
             * lighter than the letters so the word stays the voice */
            if (b && ls[0])
            {
                static const lv_point_precise_t chev[] = { { 20, 3 }, { 3, 22 }, { 20, 41 } };
                lv_obj_clean(b);
                lv_obj_align(b, LV_ALIGN_TOP_LEFT, BACK_X, SL_HDR_H - BACK_D);
                lv_obj_t *ln = lv_line_create(b);
                lv_line_set_points(ln, chev, 3);
                lv_obj_set_style_line_width(ln, 6, 0);
                lv_obj_set_style_line_rounded(ln, true, 0);
                lv_obj_set_style_line_color(ln, lv_color_hex(C_TEXT), 0);
                lv_obj_align(ln, LV_ALIGN_TOP_MID, 0, 62 - (SL_HDR_H - BACK_D) - 44);
            }
        }
        else
        {
            /* letters the big face lacks: the regular title, on one line,
             * ending in an ellipsis when long (a file's name in a question) */
            lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
            lv_obj_align(t, LV_ALIGN_LEFT_MID, x, 0);
        }
    }
    else
    {
        lv_obj_t *t = text(hdr, title, sl_comic() ? &sl_comic_30 : &ss_semibold_30, 0xffffff);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, npages > 0 ? 66 : 20, 0);
        lv_obj_set_width(t, W - 90);
        label_lines(t, 1);
        if (sl_ui_rtl()) lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_RIGHT, 0);   /* a Latin name too, from the reading edge */
    }

    lv_obj_t *body = lv_obj_create(p);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, 0, SB_H + SL_HDR_H);
    lv_obj_set_size(body, W, H - SB_H - SL_HDR_H);
    lv_obj_set_style_pad_hor(body, SL_GUTTER, 0);
    lv_obj_set_style_pad_top(body, SL_SP_XS, 0);
    lv_obj_set_style_pad_bottom(body, 110, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 2, 0);
    if (page_out)
        *page_out = p;
    return body;
}
/* A long list's place in it: a slim bar down the right edge in the
 * theme's quiet grey, stopping above the mini player */
static void sl_scroll_indicator(lv_obj_t *body)
{
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(body, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(body, SL_R_FULL, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(body, lv_color_hex(C_DIM), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(body, LV_OPA_50, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(body, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_top(body, SL_SP_S, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(body, 82 + 2 * SL_FLOAT, LV_PART_SCROLLBAR);
}
/* A round button at the right of a page's header, the size of its back
 * button; a second one sits to the left of the first. */
/* A page's title stops short of what sits at the right of its header (x):
 * a long one, or one set right to left (it hugs the right edge), ran under
 * the buttons. Zule's 104 px pivot title runs off the edge on purpose. */
static void header_title_clear(lv_obj_t *page, int x)
{
    lv_obj_t *hdr = lv_obj_get_child(page, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(hdr); i++)
    {
        lv_obj_t *t = lv_obj_get_child(hdr, i);
        if (!lv_obj_check_type(t, &lv_label_class) || lv_obj_get_style_text_font(t, LV_PART_MAIN) == &ss_regular_104) continue;
        lv_obj_update_layout(hdr);
        int room = x - lv_obj_get_x(t) - SL_SP_S;
        if (room > 0 && lv_obj_get_width(t) > room) lv_obj_set_width(t, room);
    }
}
static lv_obj_t *header_button(lv_obj_t *page, const char *sym, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *hdr = lv_obj_get_child(page, 0);
    int n = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(hdr); i++)
        if (lv_obj_has_flag(lv_obj_get_child(hdr, i), LV_OBJ_FLAG_USER_4)) n++;
    lv_obj_t *b = box(hdr);
    lv_obj_add_flag(b, LV_OBJ_FLAG_USER_4);   /* marks a header button */
    lv_obj_set_size(b, 56, 56);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -6 - n * 58, 0);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_transition(b, &press_out, 0);
    lv_obj_set_style_transition(b, &press_in, LV_STATE_PRESSED);
    lv_obj_center(text(b, sym, &sl_sym_24, 0xffffff));
    on_click(b, cb, ud);
    lv_obj_update_layout(hdr);
    header_title_clear(page, lv_obj_get_x(b));
    return b;
}

/* toast */
#include "sloppy_notify.inc"
static bool db_rebuild_unreadable(void);   /* sloppy_dbupdate.inc */
/* a read that failed: tried twice more, 10 s apart, then the database scanned
 * again if it held songs and gave none, or said */
static void lib_failed(void)
{
    if (lib_retries < 2)
    {
        lib_retries++;
        lib_retry_ms = (sl_ms() + 10000) | 1;
        sl_log("library: read again in 10 s (%d of 2)", lib_retries);
    }
    else if (!db_rebuild_unreadable())
        notify_ex(NS_LIBRARY, NOTE_WARN, 0, NA_NONE, "library", "Library could not load. Check card space and restart.");
}
static void sl_keys_note(const char *msg) { notify_ex(NS_SYSTEM, NOTE_INFO, 0, NA_NONE, "keylock", msg); }

static void th_after_reload(void);          /* sloppy_themes.inc */
static void themes_page(void);
#include "sloppy_appearance.inc"
#include "sloppy_glass.inc"

/* What a song is called wherever the player shows it: its title, or its file name (no folder, no
 * extension) when it has no title tag. */
/* A cue sheet's track playing inside its file (an album in one file):
 * the song, and where in the file it starts and how long it is. -1 (the
 * whole file) for any other. */
static int cue_now(const struct mp3entry *id3, long *start, long *len)
{
    int t = id3 && id3->path[0] ? sl_lib_find_path_at(id3->path, (long)id3->elapsed) : -1;
    if (t < 0 || !sl_lib.tracks[t].cue)
    {
        if (start) *start = 0;
        if (len) *len = id3 ? (long)id3->length : 0;
        return -1;
    }
    if (start) *start = sl_lib.tracks[t].start;
    if (len) *len = sl_lib.tracks[t].len;
    return t;
}
static const char *track_title(const struct mp3entry *id3, char *buf, size_t n)
{
    int cue = cue_now(id3, NULL, NULL);
    if (cue >= 0) return sl_lib.tracks[cue].title;   /* the sheet's track, not the file's tag */
    if (id3->title && id3->title[0]) return id3->title;
    /* the file's tags not read yet (a song just started): the library's,
     * which read the same file */
    int t = sl_lib_find_path(id3->path);
    if (t >= 0 && sl_lib.tracks[t].title && sl_lib.tracks[t].title[0]) return sl_lib.tracks[t].title;
    const char *name = strrchr(id3->path, '/');
    strlcpy(buf, name ? name + 1 : id3->path, n);
    char *dot = strrchr(buf, '.');
    if (dot && dot != buf) *dot = '\0';
    return buf[0] ? buf : "Unknown song";
}
/* Who sings it: the song's own artist first (a compilation's tracks are
 * not all "Various Artists"), its album's when it has none */
static const char *track_artist(const struct mp3entry *id3)
{
    int cue = cue_now(id3, NULL, NULL);
    if (cue >= 0) return sl_track_artist(cue);
    if (id3->artist && id3->artist[0]) return id3->artist;
    if (id3->albumartist && id3->albumartist[0]) return id3->albumartist;
    int t = sl_lib_find_path(id3->path);   /* its tags not read yet: the library's */
    if (t >= 0)
    {
        const char *a = sl_track_artist(t);
        if (a && a[0]) return a;
    }
    if (sl_pod_is_episode(id3->path))      /* a podcast's episode: its show, by its folder's name */
    {
        static char show[96];
        const char *rest = id3->path + strlen(sl_pod_folder) + 1, *slash = strchr(rest, '/');
        if (slash && slash > rest) { snprintf(show, sizeof show, "%.*s", (int)(slash - rest), rest); return show; }
    }
    return "Unknown artist";
}
/* After a start, before Play: the song Play picks up (toggle_play), from words saved on the card as
 * each song starts, shown when the saved place's checksum matches. The saved list itself is not
 * opened: reading it sets up the playlist, which is Play's to do. */
#define SAVED_FILE ROCKBOX_DIR "/gabagool/last-song"
static char saved_seen[MAX_PATH], saved_path[MAX_PATH], saved_title[96], saved_artist[64];
static int saved_read = -1;               /* -1 not read yet, 0 nothing, 1 read */
static uint32_t saved_crc;
static uint32_t saved_path_crc(const char *path)
{
    const char *base = path;
#if defined(HAVE_MULTIVOLUME) && !defined(SIMULATOR)   /* as playlist_get_filename_crc32; the harness has no volumes */
    path_strip_volume(path, &base, false);
    if (!base) base = path;
#endif
    return crc_32(base, strlen(base), -1);
}
static bool saved_paused;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
static volatile int m6_saved_song_unsynced;
#endif
static void sl_saved_song_note(void)
{
    struct mp3entry *id3 = something_playing() ? audio_current_track() : NULL;
    bool paused = id3 && (audio_status() & AUDIO_STATUS_PAUSE);
    if (paused != saved_paused)
    {
        saved_paused = paused;
        /* Rockbox keeps the place on the card every 15 minutes and at a clean power-off: a pause keeps it now */
        if (paused && id3->path[0] && !strcmp(id3->path, saved_seen))
        {
            playlist_update_resume_info(id3);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
            status_save(false);
#else
            status_save(true);
#endif
        }
    }
    if (!id3 || !id3->path[0] || !strcmp(id3->path, saved_seen)) return;
    strlcpy(saved_seen, id3->path, sizeof saved_seen);
    char nb[64], b[MAX_PATH + 200];
    int n = snprintf(b, sizeof b, "%s\n%s\n%s\n", id3->path, track_title(id3, nb, sizeof nb), track_artist(id3));
    int fd = open(SAVED_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        if (n > 0) write(fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
        /* Commit via m6_log_sync_worker off the UI thread so track swipes
         * never block 130 ms on SD card ext4 journal fsync(). */
        __atomic_store_n(&m6_saved_song_unsynced, 1, __ATOMIC_RELEASE);
#else
        fsync(fd);                         /* once a song: kept through a crash or a reset too */
#endif
        close(fd);
    }
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    status_save(false);
#else
    status_save(true);                     /* and the place Play picks up, this song's */
#endif
    saved_read = -1;
}
static bool sl_saved_song(const char **title, const char **artist)
{
    if (global_status.resume_index < 0) return false;
    if (saved_read < 0)
    {
        saved_read = 0;
        char b[MAX_PATH + 200];
        int fd = open(SAVED_FILE, O_RDONLY), n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
        if (fd >= 0) close(fd);
        char *t = n > 0 ? (b[n] = '\0', strchr(b, '\n')) : NULL, *a = t ? strchr(t + 1, '\n') : NULL;
        if (a)
        {
            *t++ = '\0'; *a++ = '\0';
            a[strcspn(a, "\n")] = '\0';
            saved_crc = saved_path_crc(b);
            strlcpy(saved_path, b, sizeof saved_path);   /* its cover's way in */
            strlcpy(saved_title, t, sizeof saved_title);
            strlcpy(saved_artist, a, sizeof saved_artist);
            saved_read = saved_title[0] ? 1 : 0;
        }
    }
    if (saved_read != 1 || saved_crc != global_status.resume_crc32) return false;
    *title = saved_title;
    *artist = saved_artist;
    return true;
}

/* Which album: a cue sheet's, the tag's, or the library's for the file;
 * nothing when none says */
static const char *track_album(const struct mp3entry *id3)
{
    int cue = cue_now(id3, NULL, NULL);
    int t = cue >= 0 ? cue : -1;
    if (t < 0 && id3->album && id3->album[0]) return id3->album;
    if (t < 0) t = sl_lib_find_path(id3->path);
    if (t >= 0 && t < sl_lib.n_tracks && sl_lib.tracks[t].album >= 0 && sl_lib.tracks[t].album < sl_lib.n_albums)
        return sl_lib.albums[sl_lib.tracks[t].album].title;
    return "";
}

/* now playing */
static lv_obj_t *np_zn;                    /* Zune: the artist, huge and faint, behind the song */
static lv_obj_t *np_scrim;                 /* the shade under the status bar, when it shows */
static bool np_status_on(void) { return global_settings.sloppy_np_status == 1; }   /* the status bar over the cover */
static lv_obj_t *np_album;                 /* the album, under the artist (Customization > Now Playing) */
static bool np_album_on(void) { return global_settings.sloppy_np_album == 1; }
static lv_obj_t *np, *np_art, *np_art_img, *np_art_none, *np_title, *np_artist, *np_fmt, *np_seek,
                *np_t0, *np_t1, *np_pp, *np_shuffle, *np_repeat, *np_queue, *np_vol, *np_vol_lo, *np_vol_hi, *np_love, *np_more;
static int np_love_track = -1;             /* the song the heart shows, or none */
static bool np_open;
static int aa_slot = -1;
static lv_image_dsc_t np_img;
static uint16_t *np_img_buf;
static int np_img_album = -1;
static bool np_img_provisional;
static int np_img_hid = -1;                /* the playback picture shown, or none */
static char np_last_path[MAX_PATH];
/* sloppy_npwave.inc: the waveform seek bar */
#define WV_H 28                          /* its tallest bar, and the control's box */
static bool np_wave(void);
static void wv_apply(void);
static void wv_progress(int prog);
static void wv_draw_cb(lv_event_t *e);
static void wv_poll(void);
static void np_ab_draw_cb(lv_event_t *e);   /* the A-B markers, over it */
static bool np_covered(void);            /* the tape or the board over Now Playing: after sloppy_board.inc */
static bool np_glow_owed;                /* its glass not made while covered or shut */
static bool np_glow_hold;                /* about to be asked for: not made twice */
#include "sloppy_npglass.inc"

static void np_anim_y(int from, int to, int ms, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, np);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_set_path_cb(&a, lv_anim_path_custom_bezier3);
    a.parameter.bezier3 = (lv_anim_bezier3_para_t){ LV_BEZIER_VAL_FLOAT(0.32), LV_BEZIER_VAL_FLOAT(0.72),
                                                    LV_BEZIER_VAL_FLOAT(0.0), LV_BEZIER_VAL_FLOAT(1.0) };
    if (done) lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
/* hidden, a long title stops scrolling: an endless animation nobody sees
 * kept the cover maker waiting for good */
static void np_hidden_cb(lv_anim_t *a) { (void)a; lv_obj_add_flag(np, LV_OBJ_FLAG_HIDDEN); lv_obj_set_x(np, 0); lv_label_set_long_mode(np_title, LV_LABEL_LONG_CLIP); }
static void statusbar_retheme(void);
static void np_shown_cb(lv_anim_t *a) { (void)a; statusbar_retheme(); }
static void np_skip(int side);
static bool nps_drag(lv_event_code_t c, lv_point_t p);
static void nps_release(void);
static void nps_build(lv_obj_t *parent);
static void nps_track_changed(void);
static bool nps_pending(void);
static void statusbar_show(bool on);
static void np_update(bool force);
static void song_lists_mark(int was, int now);
static uint32_t np_ink(void);
static lv_obj_t *vnl;
static bool vnl_on(void);
static void vnl_apply(lv_obj_t *np_parent, bool drop);
static void vnl_wake(void);
static void vz_build_button(lv_obj_t *parent);
/* sloppy_tape.inc, after the clock */
static lv_obj_t *tape;
static bool tape_on(void);
static void tape_apply(void);
static bool tape_opening;                /* np_show: the picture waits for np_update, which has the song's cover */
static void tape_track_changed(void);
static void tape_progress(unsigned long elapsed, long length);
/* sloppy_board.inc */
static lv_obj_t *bd;
static void bd_apply(void);
static void bd_progress(unsigned long elapsed, long length);
static uint32_t np_art_ms, np_lyr_ms;     /* np_update: what the song's cover and its lyrics took, for np_show's line */
static bool lag_on(void);
/* everything but the way in: up (np_show) or from the right (np_side_begin) */
static bool np_ready(void)
{
    if (np_open) return false;
    sl_log("now playing open");
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        return false;
    uint32_t t0 = sl_ms();
    np_open = true;
    sl_doing_is("Now Playing", NULL);
    if (vnl_on() && !vnl) vnl_apply(np, false);   /* built on first use: it costs 0.5 MB */
    vnl_wake();
    tape_opening = true;
    if (tape_on()) tape_apply();             /* the tape: built on first use; its song's pictures made by np_update below */
    tape_opening = false;
    bd_apply();                              /* the Departures board, when the button is on it */
    lv_label_set_long_mode(np_title, LV_LABEL_LONG_SCROLL_CIRCULAR);   /* clipped while hidden */
    uint32_t t1 = sl_ms();
    np_art_ms = np_lyr_ms = 0;
    np_update(true);
    uint32_t t2 = sl_ms();
    if (!np_glow_buf || (np_centred() && !nc_bd_px) || (np_glow_owed && !np_covered())) np_glow_refresh(true);   /* given back while it was shut, or skipped under the tape */
    /* a tap on a song waits for all of this before its slide starts and its song is read */
    if (lag_on()) sl_log("now playing: opened in %u ms (its style %u, the song %u: cover %u, lyrics %u; the glass %u)",
                         (unsigned)(sl_ms() - t0), (unsigned)(t1 - t0), (unsigned)(t2 - t1), (unsigned)np_art_ms, (unsigned)np_lyr_ms, (unsigned)(sl_ms() - t2));
    if (!np_covered()) np_glow_owed = false;
    lv_obj_remove_flag(np, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(np);
    lv_anim_delete(np, NULL);            /* still on its way out */
    statusbar_show(np_status_on() && !tape_on());   /* over the cover when asked, white once it is up; the tape prints its own */
    return true;
}
static void np_show(void)
{
    m6_cpu_boost();
    if (!np_ready()) return;
    lv_obj_set_x(np, 0);
    mini_hide();
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    np_anim_y(H, 0, 280, np_shown_cb);
#else
    np_anim_y(H, 0, 460, np_shown_cb);
#endif
}
/* the sound is not a song's: a station, AirPlay, a phone */
static bool sl_sound_elsewhere(void);
/* The last song put back where it stopped and held there: nothing sounds, Play carries on. */
static bool np_load_last(void)
{
    if (something_playing()) return true;
    if (global_status.resume_index < 0 || sl_sound_elsewhere()) return false;   /* loading one could silence that */
    toggle_play();
    if (!something_playing()) return false;
    audio_pause();
    return true;
}
/* after a song is picked: Now Playing, unless the user stays in the list */
static void np_show_auto(void)
{
    if (global_settings.sloppy_auto_np) np_show();
}
static void np_leave(void)
{
    np_open = false;
    sl_doing_is("back from Now Playing", NULL);
    statusbar_retheme();                 /* the page's ink again, not the cover's white */
    nps_release();
    statusbar_show(true);
    mini_update();   /* back, unless the page under it keeps the bottom (a keyboard, picking) */
}
static void np_hide(int from)
{
    m6_cpu_boost();
    np_leave();
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    np_anim_y(from, H, 240, np_hidden_cb);
#else
    np_anim_y(from, H, 380, np_hidden_cb);
#endif
}
/* A swipe from right to left brings Now Playing in from the right, under the finger; one from the left
 * edge takes it out the same way. With nothing loaded there is no picture to drag yet: the last song is
 * put back when the finger lifts. */
static bool np_side_out, np_side_wait;
static bool mt_busy(void);
static bool page_owns_touch(void);
static bool np_side_can(void)
{
    return global_settings.sloppy_np_side && !np_open && !mt_busy() && !page_owns_touch() && !pet_care_locked &&
           (something_playing() || global_status.resume_index >= 0);
}
static void np_side_begin(bool out)
{
    np_side_out = out;
    np_side_wait = !out && !something_playing();
    if (out) lv_anim_delete(np, NULL);
    else if (np_side_wait || !np_ready()) return;
    else lv_obj_set_x(np, W);
    lv_obj_set_y(np, 0);
}
static void np_side_drag(int dx)
{
    if (!np_open) return;                /* waiting, or shut meanwhile (the song ended) */
    lv_obj_set_x(np, LV_CLAMP(0, np_side_out ? dx : W + dx, W));
}
static void np_side_release(int dx, int vx)
{
    if (np_side_out) { dx = -dx; vx = -vx; }
    bool go = -dx > W * 3 / 10 || (vx < -450 && -dx > 30);
    if (np_side_wait)
    {
        np_side_wait = false;
        if (!go || !np_load_last() || !np_ready()) return;
        lv_obj_set_pos(np, W, 0);
    }
    if (!np_open) return;
    int x = lv_obj_get_style_x(np, 0);
    if (go != np_side_out)
    {
        mini_hide();
        anim_x(np, x, 0, 260, np_shown_cb);
        return;
    }
    np_leave();
    anim_x(np, x, W, 260, np_hidden_cb);
}

/* The heart: the accent when the song is loved, the icon grey otherwise. */
static void np_love_paint(void)
{
    bool loved = np_love_track >= 0 && ts_rating(np_love_track) == 1;
    lv_obj_t *heart = lv_obj_get_child(np_love, 0);
    lv_obj_set_style_text_color(heart, lv_color_hex(loved ? np_ink() : np_icon_color()), 0);
    lv_obj_set_style_opa(heart, loved ? LV_OPA_COVER : LV_OPA_60, 0);
    hidden_if_changed(np_love, np_love_track < 0);
    for (uint32_t i = 0; np_more && i < lv_obj_get_child_count(np_more); i++)   /* its dots in the heart's grey */
    {
        lv_obj_t *d = lv_obj_get_child(np_more, (int32_t)i);
        lv_obj_set_style_bg_color(d, lv_color_hex(np_icon_color()), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_60, 0);
    }
    if (np_more) hidden_if_changed(np_more, np_love_track < 0);
}
/* An audiobook playing: back and ahead are 30 seconds, not a chapter */
bool audiobooks_is_book(const char *path);
static lv_obj_t *np_prev_btn, *np_next_btn;
static bool np_book;
static void np_book_buttons(bool book)
{
    if (!np_prev_btn || book == np_book) return;
    np_book = book;
    lv_obj_t *p = lv_obj_get_child(np_prev_btn, 0), *n = lv_obj_get_child(np_next_btn, 0);
    lv_label_set_text(p, book ? "-30" : LV_SYMBOL_PREV);
    lv_label_set_text(n, book ? "+30" : LV_SYMBOL_NEXT);
    lv_obj_set_style_text_font(p, book ? &ss_semibold_26 : &sl_sym_40, 0);
    lv_obj_set_style_text_font(n, book ? &ss_semibold_26 : &sl_sym_40, 0);
}
static void np_book_skip(int side)
{
    struct mp3entry *id3 = audio_current_track();
    if (!id3) return;
    long to = (long)id3->elapsed + side * 30000L;
    if (to < 0) to = 0;
    if (id3->length && to > (long)id3->length - 1000)   /* past the chapter's end: the next */
    {
        if (global_settings.repeat_mode == REPEAT_AB) np_ab_end(false);   /* or the loop would start it again */
        audio_next();
        return;
    }
    if (!(audio_status() & AUDIO_STATUS_PAUSE)) audio_pre_ff_rewind();
    audio_ff_rewind(to);
}
/* A-B repeat: holds on the seek bar mark A, then B; a third hold or the repeat button ends it. abrepeat.c
 * loops under REPEAT_AB by the position heard (not the codec's, seconds ahead). Every skip ends the
 * loop first, or the playlist lands on the same song. A mark is the heard position at finger down. RAM only. */
#define NP_AB_HOLD_MS 600
#define NP_AB_SLOP 10                     /* px a held finger may wander, as the volume's */
#define NP_AB_MIN_MS 1000                 /* the shortest loop */
static int np_ab_prev = REPEAT_OFF;       /* the repeat mode a loop came from */
static char np_ab_path[MAX_PATH];         /* the song its markers are in */
static long np_ab_a = -1, np_ab_b = -1;   /* ms into the file; -1 not set */
static int np_ab_a_pm = -1, np_ab_b_pm = -1, np_ab_pin_pm = -1;   /* thousandths of the bar; a held finger's pin */
static int np_ab_look;                    /* 0 pins and the span to play, 1 brackets, 2 dots */
static lv_point_t np_ab_p0;
static uint32_t np_ab_t0;
static unsigned long np_ab_ms;            /* where the song was at the touch */
static bool np_ab_still, np_ab_armed;
/* the repeat mode under a loop: what a skip and the phone go by */
static int np_repeat_base(void)
{
    return global_settings.repeat_mode == REPEAT_AB ? np_ab_prev : global_settings.repeat_mode;
}
static int np_ab_pm(const struct mp3entry *id3, long ms)
{
    long cs, cl;
    if (!id3 || ms < 0) return -1;
    cue_now(id3, &cs, &cl);              /* a cue sheet's track: its own bar */
    if (cl <= 0) return -1;
    ms -= cs;
    if (ms < 0) ms = 0;
    if (ms > cl) ms = cl;
    return (int)((uint64_t)ms * 1000 / cl);
}
static void np_ab_place(void)
{
    struct mp3entry *id3 = audio_current_track();
    np_ab_a_pm = np_ab_pm(id3, np_ab_a);
    np_ab_b_pm = np_ab_pm(id3, np_ab_b);
    if (np_seek) lv_obj_invalidate(np_seek);
}
static void np_ab_end(bool say)
{
    if (global_settings.repeat_mode == REPEAT_AB) global_settings.repeat_mode = np_ab_prev;
    ab_reset_markers();
    np_ab_a = np_ab_b = -1;
    np_ab_path[0] = '\0';
    np_ab_place();
    audio_flush_and_reload_tracks();
    settings_save();
    if (say) notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "repeat", "A-B repeat off");
    np_update(false);
}
/* a hold at ms into the song: A, then B, then off */
static void np_ab_hold(const struct mp3entry *id3, unsigned long ms)
{
    char b[96], t0[16], t1[16];
    long at = ms > 200 ? (long)ms - 200 : 0, cs;   /* abrepeat.c's ear-to-hand allowance */
    cue_now(id3, &cs, NULL);
    if (global_settings.repeat_mode != REPEAT_AB || np_ab_a < 0)
    {
        np_ab_prev = global_settings.repeat_mode == REPEAT_AB ? REPEAT_OFF : global_settings.repeat_mode;
        global_settings.repeat_mode = REPEAT_AB;
        strlcpy(np_ab_path, id3->path, sizeof np_ab_path);
        ab_reset_markers();
        ab_set_A_marker(ms);
        np_ab_a = at;
        np_ab_b = -1;
        audio_flush_and_reload_tracks();
        fmt_time(t0, sizeof t0, at - cs);
        snprintf(b, sizeof b, sl_tr("A set at %s. Hold again to set B"), t0);
    }
    else if (np_ab_b < 0)
    {
        long a = np_ab_a, z = at;
        if (z < a) { a = at; z = np_ab_a; }   /* B before A: they swap */
        if (z < a + NP_AB_MIN_MS) z = a + NP_AB_MIN_MS;
        np_ab_a = a;
        np_ab_b = z;
        ab_reset_markers();
        ab_set_A_marker(a + 200);
        ab_set_B_marker(z + 200);        /* the codec turns at B in the song itself, so over Bluetooth too it is where it was heard */
        if (!(audio_status() & AUDIO_STATUS_PAUSE))
            audio_pre_ff_rewind();
        audio_ff_rewind(a);              /* and straight back to A */
        fmt_time(t0, sizeof t0, a - cs);
        fmt_time(t1, sizeof t1, z - cs);
        snprintf(b, sizeof b, sl_tr("Repeating %s to %s"), t0, t1);
    }
    else
    {
        np_ab_end(true);
        return;
    }
    notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "repeat", b);
    np_ab_place();
    np_update(false);
}
/* a loop's song gone (another started, or nothing plays): the loop with it */
static void np_ab_poll(void)
{
    if (global_settings.repeat_mode != REPEAT_AB) return;
    struct mp3entry *id3 = audio_current_track();
    if (!id3 || strcmp(id3->path, np_ab_path)) np_ab_end(false);
}
/* Now Playing's repeat and shuffle buttons, and the phone remote's */
static void np_cycle_repeat(void)
{
    if (global_settings.repeat_mode == REPEAT_AB) { np_ab_end(true); return; }   /* a loop on: only off */
    global_settings.repeat_mode = global_settings.repeat_mode == REPEAT_OFF ? REPEAT_ALL :
                                  global_settings.repeat_mode == REPEAT_ALL ? REPEAT_ONE : REPEAT_OFF;
    audio_flush_and_reload_tracks();
    settings_save();
    notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "repeat", global_settings.repeat_mode == REPEAT_ONE ? "Repeat one" :
              global_settings.repeat_mode == REPEAT_ALL ? "Repeat all" : "Repeat off");
    np_update(false);
}
static void np_cycle_shuffle(void)
{
    sl_cycle_shuffle();
    settings_save();
    int st = sl_shuffle_state();
    notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "shuffle", st == 2 ? "Shuffle albums" : st ? "Shuffle songs" : "Shuffle off");
    np_update(false);
}
static void rt_set(int t, int stars);      /* star ratings: sloppy_taste.inc */
static int rt_get(int t);
static void rt_sheet(int t);
/* hold the heart: one to five stars */
static void np_love_hold_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_wait_release(lv_indev_active());
    if (np_love_track >= 0) rt_sheet(np_love_track);
}
static void np_btn_cb(lv_event_t *e)
{
    intptr_t k = (intptr_t)lv_event_get_user_data(e);
    switch (k)
    {
        case 0: np_hide(0); break;
        case 1: if (np_book) np_book_skip(-1); else np_skip(-1); break;
        case 2: toggle_play(); break;
        case 3: if (np_book) np_book_skip(1); else np_skip(1); break;
        case 5: uq_show(); break;
        case 8: if (np_love_track >= 0) acts_open_np(np_love_track); break;
        case 6:
            if (np_love_track >= 0)
            {
                bool love = ts_rating(np_love_track) != 1;
                rt_set(np_love_track, love ? 5 : 0);   /* loved is five stars; unloved has none */
                sfx_play(love ? SFX_UI_ON : SFX_UI_OFF);
                np_love_paint();
            }
            break;
        case 7: np_cycle_repeat(); break;
        case 4: np_cycle_shuffle(); break;
    }
}
static char np_seek_path[MAX_PATH];
static int np_seek_index, np_seek_from;   /* where the knob was at the touch: a tap that moved nothing seeks nothing */
/* the seek bar held still: true when a release was a hold, not a seek */
static bool np_ab_touch(lv_event_code_t c, struct mp3entry *id3)
{
    lv_indev_t *in = lv_indev_active();
    if (c == LV_EVENT_PRESSED)
    {
        np_ab_still = np_ab_armed = false;
        if (!in || !id3 || !id3->length || sr_on()) return false;   /* radio: no length to mark in */
        lv_indev_get_point(in, &np_ab_p0);
        np_ab_t0 = lv_tick_get();
        np_ab_ms = visible_elapsed(id3);
        np_ab_still = true;
        return false;
    }
    if (c == LV_EVENT_PRESSING)
    {
        lv_point_t p;
        if (!np_ab_still || !in) return false;
        lv_indev_get_point(in, &p);
        if (abs(p.x - np_ab_p0.x) > NP_AB_SLOP || abs(p.y - np_ab_p0.y) > NP_AB_SLOP || lv_slider_is_dragged(np_seek))
        {
            np_ab_still = false;         /* a drag after all: the seek it always was */
            if (np_ab_armed) { np_ab_armed = false; np_ab_pin_pm = -1; lv_obj_invalidate(np_seek); }
        }
        else if (!np_ab_armed && lv_tick_elaps(np_ab_t0) >= NP_AB_HOLD_MS)
        {
            np_ab_armed = true;          /* a pin where the mark will go, and the press sound */
            if (global_settings.repeat_mode != REPEAT_AB || np_ab_b < 0)
                np_ab_pin_pm = np_ab_pm(id3, np_ab_ms > 200 ? (long)np_ab_ms - 200 : 0);
            sfx_play(SFX_UI_ON);
            lv_obj_invalidate(np_seek);
        }
        return false;
    }
    bool armed = np_ab_armed;
    np_ab_still = np_ab_armed = false;
    if (np_ab_pin_pm >= 0) { np_ab_pin_pm = -1; lv_obj_invalidate(np_seek); }
    if (c != LV_EVENT_RELEASED || !armed) return false;
    if (id3 && np_seek_path[0] && np_seek_index == q_cur() && !strcmp(np_seek_path, id3->path))
        np_ab_hold(id3, np_ab_ms);
    np_seek_path[0] = '\0';
    return true;
}
static void np_seek_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    struct mp3entry *id3 = audio_current_track();
    if (np_ab_touch(c, id3)) return;
    if (c == LV_EVENT_PRESSED)
    {
        np_seek_path[0] = '\0';
        if (id3 && id3->length)
        {
            strlcpy(np_seek_path, id3->path, sizeof np_seek_path);
            np_seek_index = q_cur();
            np_seek_from = lv_slider_get_value(np_seek);
        }
    }
    else if (c == LV_EVENT_RELEASED)
    {
        if (id3 && np_seek_path[0] && np_seek_index == q_cur() &&
            !strcmp(np_seek_path, id3->path) && id3->length && lv_slider_get_value(np_seek) != np_seek_from)
        {
            long cs, cl;
            cue_now(id3, &cs, &cl);
            long ms = cs + (long)((uint64_t)lv_slider_get_value(np_seek) * cl / 1000);
            if (!(audio_status() & AUDIO_STATUS_PAUSE))
                audio_pre_ff_rewind();
            audio_ff_rewind(ms);
        }
        np_seek_path[0] = '\0';
    }
    else if (c == LV_EVENT_PRESS_LOST)
        np_seek_path[0] = '\0';
    else if (c == LV_EVENT_VALUE_CHANGED && id3 && np_seek_path[0] &&
             !strcmp(np_seek_path, id3->path))
    {
        char b[16];
        long cl;
        cue_now(id3, NULL, &cl);
        fmt_time(b, sizeof b, (long)((int64_t)lv_slider_get_value(np_seek) * cl / 1000));
        lv_label_set_text(np_t0, b);
    }
}

/* swipe the Now Playing sheet down to close it */
static int np_drag_y0;
static void np_drag_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p;
    if (!in) return;
    lv_indev_get_point(in, &p);
    if (nps_drag(c, p)) return;          /* a swipe of the cover, not a pull */
    if (c == LV_EVENT_PRESSED)
        np_drag_y0 = p.y;
    else if (c == LV_EVENT_PRESSING)
    {
        int dy = p.y - np_drag_y0;
        if (dy > 0) { lv_anim_delete(np, NULL); lv_obj_set_y(np, dy); }
    }
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST)
    {
        int dy = p.y - np_drag_y0;
        if (dy < -80) uq_show();
        else if (dy > 140) np_hide(dy);
        else if (dy > 0) np_anim_y(dy, 0, 300, NULL);
    }
}

/* the small round buttons' icons: pale on the dark themes, ink on the light
 * one, white on the glass */
static uint32_t np_icon_color(void) { return np_glass() || np_centred() || sl_zune() ? 0xffffff : sl_theme() == 1 ? 0x182735 : 0xbfe3ff; }
/* A Now Playing control: size is what a finger may hit, glyph how big it
 * is drawn. Only play and pause has a disc, as on the stock player; the
 * others are bare glyphs, a soft disc showing under the finger. */
static lv_obj_t *round_btn(lv_obj_t *parent, const char *sym, int size, const lv_font_t *glyph,
                           bool primary, intptr_t k)
{
    lv_obj_t *b = box(parent);
    lv_obj_set_size(b, size, size);
    lv_obj_set_style_radius(b, SL_R_FULL, 0);
    if (primary)
    {
        lv_obj_set_style_bg_color(b, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xdfe8f2), LV_STATE_PRESSED);
    }
    else
    {
        lv_obj_set_style_bg_color(b, lv_color_hex(0xffffff), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_20, LV_STATE_PRESSED);
    }
    press_motion(b);
    lv_obj_set_style_transform_scale(b, 230, LV_STATE_PRESSED);   /* gives a little under the finger */
    lv_obj_set_style_transform_pivot_x(b, size / 2, 0);
    lv_obj_set_style_transform_pivot_y(b, size / 2, 0);
    lv_obj_t *l = text(b, sym, glyph, primary ? sl_accent_on(0xffffff, 30) : np_icon_color());
    lv_obj_center(l);
    on_click(b, np_btn_cb, (void *)k);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_ext_click_area(b, 10);    /* a near miss still lands */
    return b;
}

static void now_playing_retheme(void);
#include "sloppy_vinyl.inc"

/* Now Playing's sliders: a thin rounded line h thick, a small knob that
 * swells by grow under the finger; a generous strip to touch. The
 * colours are np_paint's. */
/* Now Playing's sliders: thin lines over the art, with the family's knob */
#define NP_TRACK_H 6
static void np_slider_style(lv_obj_t *s, int w)
{
    lv_obj_set_size(s, w, NP_TRACK_H);
    sl_slider_knob(s, NP_TRACK_H, false);
}

static int volume_pct(void);
static int volume_from_pct(int pct);
static void statusbar_update(void);
static int np_vol_seen = -100000;         /* the volume the slider last showed or set; none yet */
static void np_vol_cb(lv_event_t *e)
{
    (void)e;
    global_status.volume = volume_from_pct(lv_slider_get_value(np_vol));
    np_vol_seen = global_status.volume;   /* its own drag: no snapping to the rounded step after */
    setvol();
    statusbar_update();
}
/* The volume moves only by sliding, as far as the finger goes: a tap jumping to its place let a thumb
 * going for Next play at full volume. Ahead of the slider's own handling, which never sees the press. */
#define NP_VOL_SLOP 10                    /* px before a contact is a slide */
static void np_vol_touch_cb(lv_event_t *e)
{
    static int x0, v0;
    static bool sliding;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (indev) lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED)
    {
        x0 = p.x;
        v0 = lv_slider_get_value(np_vol);
        sliding = false;
    }
    else if (code == LV_EVENT_PRESSING && indev)
    {
        int dx = p.x - x0;
        if (!sliding && (dx > NP_VOL_SLOP || dx < -NP_VOL_SLOP))
        {
            sliding = true;
            x0 += dx > 0 ? NP_VOL_SLOP : -NP_VOL_SLOP;   /* only the slop is lost, not the step that crossed it */
        }
        if (sliding)
        {
            int w = lv_obj_get_width(np_vol);
            int v = v0 + (p.x - x0) * 100 / (w > 0 ? w : 1);
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            if (v != lv_slider_get_value(np_vol))
            {
                lv_slider_set_value(np_vol, v, LV_ANIM_OFF);
                np_vol_cb(e);
            }
        }
    }
    else if (code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST && code != LV_EVENT_CLICKED &&
             code != LV_EVENT_SHORT_CLICKED && code != LV_EVENT_LONG_PRESSED && code != LV_EVENT_LONG_PRESSED_REPEAT)
        return;
    lv_event_stop_processing(e);
}

static bool sr_on(void);
static void lyr_build(lv_obj_t *parent);
static void lyr_track(const char *path);
static void np_paint(void);
static void np_build(void)
{
    np = box(ui_screen());
    lv_obj_set_size(np, W, H);
    lv_obj_set_style_bg_color(np, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(np, LV_OPA_COVER, 0);
    lv_obj_add_flag(np, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(np, np_drag_cb, LV_EVENT_ALL, NULL);

    np_art = box(np);
    lv_obj_set_size(np_art, W, W);
    lv_obj_set_style_bg_opa(np_art, LV_OPA_COVER, 0);
    np_art_img = lv_image_create(np_art);
    lv_obj_center(np_art_img);
    lv_obj_add_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);
    /* no cover: a record on the album's own colour, not an empty square */
    np_art_none = sl_icon(np_art, IC_ALBUMS, 176, 0xffffff, 0x000000);
    lv_obj_center(np_art_none);
    lv_obj_add_flag(np_art_none, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(np_art, LV_OBJ_FLAG_EVENT_BUBBLE);
    nps_build(np);                           /* the neighbour's cover, beside it */
    np_glow = lv_image_create(np);           /* the glass: under everything but the cover */
    lv_obj_set_pos(np_glow, 0, NG_TOP);
    lv_obj_add_flag(np_glow, LV_OBJ_FLAG_EVENT_BUBBLE);
    /* the status bar over the cover: a shade under it, so it and
     * the buttons read on a pale cover */
    np_scrim = box(np);
    lv_obj_set_size(np_scrim, W, 120);
    lv_obj_set_style_bg_color(np_scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_color(np_scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(np_scrim, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(np_scrim, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(np_scrim, 150, 0);
    lv_obj_set_style_bg_grad_opa(np_scrim, 0, 0);
    lv_obj_add_flag(np_scrim, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(np_scrim, LV_OBJ_FLAG_CLICKABLE);
    lyr_build(np);

    lv_obj_t *down = np_down = box(np);
    lv_obj_set_size(down, 56, 56);
    lv_obj_set_pos(down, 8, 10);
    lv_obj_set_style_radius(down, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(down, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(down, LV_OPA_30, 0);
    lv_obj_t *chev = text(down, LV_SYMBOL_DOWN, &sl_sym_24, 0xffffff);
    lv_obj_set_style_text_color(chev, lv_color_white(), 0);   /* on the art: white in every theme */
    lv_obj_center(chev);
    lv_obj_set_style_bg_opa(down, LV_OPA_50, LV_STATE_PRESSED);
    on_click(down, np_btn_cb, (void *)0);
    lv_obj_remove_flag(down, LV_OBJ_FLAG_EVENT_BUBBLE);
    vnl_build_button(np);
    vz_build_button(np);
    /* the queue: a view, as the lyrics are, beside their button (np_queue_place),
     * so the row below is playback alone. Plain as the Lyrics pill: no lens
     * (a fourth cost every cover change 10 % more) */
    np_queue = box(np);
    lv_obj_set_size(np_queue, 56, 56);
    lv_obj_set_pos(np_queue, W - 8 - 56, 10);
    lv_obj_set_style_radius(np_queue, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(np_queue, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(np_queue, LV_OPA_30, 0);
    lv_obj_set_style_bg_opa(np_queue, LV_OPA_50, LV_STATE_PRESSED);
    /* its own glyph: lines with the next one coming, as the Up next
     * tile; the list glyph means Songs and Add to queue elsewhere */
    lv_obj_center(sl_icon(np_queue, IC_UPNEXT, 28, 0xffffff, 0x000000));
    on_click(np_queue, np_btn_cb, (void *)5);
    lv_obj_remove_flag(np_queue, LV_OBJ_FLAG_EVENT_BUBBLE);

    int y = W + 14;
    /* Zune HD's Now Playing set the artist across the screen, far bigger
     * than anything else and barely there; the song reads over it. Still,
     * so it costs nothing per frame. */
    np_zn = lv_label_create(np);
    lv_obj_set_style_text_font(np_zn, &ss_regular_60, 0);
    lv_obj_set_style_text_color(np_zn, lv_color_white(), 0);
    lv_obj_set_style_text_opa(np_zn, 34, 0);
    lv_label_set_long_mode(np_zn, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(np_zn, W + 8, lv_font_get_line_height(&ss_regular_60));
    lv_obj_set_pos(np_zn, -4, y - 10);   /* all of it under the cover, the song over it */
    lv_label_set_text(np_zn, "");
    lv_obj_add_flag(np_zn, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    np_title = text(np, "", sl_comic() ? &sl_comic_30 : &ss_semibold_30, 0xffffff);
    lv_obj_set_pos(np_title, 24, y);
    lv_obj_set_width(np_title, W - 48 - 94);   /* up to the heart and the dots */
    lv_label_set_long_mode(np_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    /* love it: a heart at the end of the title line, lit when the song is
     * in Loved (the Taste swipes' yes pile); a tap puts it there or takes
     * it out again */
    np_love = box(np);
    lv_obj_set_size(np_love, 48, 48);
    lv_obj_set_pos(np_love, W - 62 - 48, y - 4);
    lv_obj_set_style_radius(np_love, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(np_love, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(np_love, LV_OPA_20, LV_STATE_PRESSED);
    press_motion(np_love);
    lv_obj_set_style_transform_scale(np_love, 230, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(np_love, 24, 0);
    lv_obj_set_style_transform_pivot_y(np_love, 24, 0);
    lv_obj_center(sl_icon(np_love, IC_HEART, 26, 0xffffff, 0x000000));
    lv_obj_set_ext_click_area(np_love, 8);
    on_click(np_love, np_btn_cb, (void *)6);
    lv_obj_add_event_cb(np_love, np_love_hold_cb, LV_EVENT_LONG_PRESSED, NULL);   /* hold: stars */
    lv_obj_remove_flag(np_love, LV_OBJ_FLAG_EVENT_BUBBLE);
    /* more: the song's sheet, as its row's dots open it, with
     * Playback's settings at its end */
    np_more = icon_btn(np, NULL, 48, np_btn_cb, (void *)8);
    lv_obj_set_pos(np_more, W - 14 - 48, y - 4);
    np_artist = text(np, "", &ss_semibold_23, 0xeef1f7);
    lv_obj_set_pos(np_artist, 24, y + 38);
    lv_obj_set_width(np_artist, W - 48);   /* the whole line: long and right-to-left names */
    label_lines(np_artist, 1);
    /* the album, when asked for: a quieter line under the artist; the
     * song's lines close up by 2 and what is under them moves down 12 */
    np_album = text(np, "", &ss_regular_18, 0xeef1f7);
    lv_obj_set_pos(np_album, 24, y + 64);
    lv_obj_set_width(np_album, W - 48);
    label_lines(np_album, 1);

    /* where in the song: a thick rounded track, its knob swelling under
     * the finger; a release seeks, so dragging never jumps the audio */
    np_seek = lv_slider_create(np);
    np_slider_style(np_seek, W - 48);
    lv_obj_set_pos(np_seek, 24, y + 86);
    lv_slider_set_range(np_seek, 0, 1000);
    lv_obj_add_event_cb(np_seek, np_seek_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(np_seek, np_seek_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(np_seek, np_seek_cb, LV_EVENT_PRESSING, NULL);   /* a still hold: A-B repeat */
    lv_obj_add_event_cb(np_seek, np_seek_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(np_seek, np_seek_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(np_seek, wv_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(np_seek, np_ab_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);

    np_t0 = text(np, "0:00", &ss_regular_18, 0xeef1f7);
    lv_obj_set_pos(np_t0, 24, y + 104);
    /* between the times: the format, the bit rate and where in the list,
     * each only when known */
    np_fmt = text(np, "", &ss_regular_18, 0xeef1f7);
    lv_obj_set_width(np_fmt, W - 210);
    lv_obj_set_style_text_align(np_fmt, LV_TEXT_ALIGN_CENTER, 0);
    label_lines(np_fmt, 1);
    lv_obj_align(np_fmt, LV_ALIGN_TOP_MID, 0, y + 104);
    np_t1 = text(np, "0:00", &ss_regular_18, 0xeef1f7);
    lv_obj_align(np_t1, LV_ALIGN_TOP_RIGHT, -24, y + 104);

    /* the controls: prev and next big and bare either side of the one
     * disc, play and pause; shuffle and the queue small at the ends */
    lv_obj_t *row = box(np);
    lv_obj_set_size(row, W - 40, 96);
    lv_obj_set_pos(row, 20, y + 136);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    np_shuffle = round_btn(row, LV_SYMBOL_SHUFFLE, 56, &sl_sym_24, false, 4);
    /* albums wears a small sleeve on the glyph, as repeat one its "1" */
    lv_obj_t *sleeve = box(np_shuffle);
    lv_obj_set_size(sleeve, 20, 20);
    lv_obj_set_pos(sleeve, 33, 5);
    lv_obj_set_style_radius(sleeve, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(sleeve, LV_OPA_COVER, 0);
    lv_obj_t *sleeve_sq = box(sleeve);
    lv_obj_set_size(sleeve_sq, 9, 9);
    lv_obj_set_style_radius(sleeve_sq, 2, 0);
    lv_obj_set_style_bg_opa(sleeve_sq, LV_OPA_COVER, 0);
    lv_obj_center(sleeve_sq);
    lv_obj_add_flag(sleeve, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    np_prev_btn = round_btn(row, LV_SYMBOL_PREV, 76, &sl_sym_40, false, 1);
    np_pp = round_btn(row, LV_SYMBOL_PLAY, 84, &sl_sym_40, true, 2);
    np_next_btn = round_btn(row, LV_SYMBOL_NEXT, 76, &sl_sym_40, false, 3);
    /* repeat mirrors shuffle across the transport: off, all, one;
     * one wears a small "1" on the glyph */
    np_repeat = round_btn(row, LV_SYMBOL_LOOP, 56, &sl_sym_24, false, 7);
    lv_obj_t *one = box(np_repeat);
    lv_obj_set_size(one, 20, 20);
    lv_obj_set_pos(one, 33, 5);
    lv_obj_set_style_radius(one, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(one, LV_OPA_COVER, 0);
    lv_obj_t *one_l = text(one, "1", &ss_semibold_18, 0xffffff);
    lv_obj_center(one_l);
    lv_obj_add_flag(one, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);

    /* loudness, between a quiet and a loud speaker */
    /* each in a box of one width, set in from the edges as the seek bar is,
     * the same gap to the track either side */
    np_vol_lo = text(np, LV_SYMBOL_VOLUME_MID, &sl_sym_20, 0xffffff);
    np_vol_hi = text(np, LV_SYMBOL_VOLUME_MAX, &sl_sym_20, 0xffffff);
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *v = k ? np_vol_hi : np_vol_lo;
        lv_obj_set_width(v, 28);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(v, k ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, k ? -24 : 24, y + 240);
    }
    np_vol = lv_slider_create(np);
    np_slider_style(np_vol, W - 128);
    lv_obj_set_pos(np_vol, 64, y + 248);
    lv_slider_set_range(np_vol, 0, 100);
    lv_obj_add_event_cb(np_vol, np_vol_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(np_vol, np_vol_touch_cb, LV_EVENT_ALL | LV_EVENT_PREPROCESS, NULL);
    lv_obj_set_style_opa(np_vol, LV_OPA_40, LV_STATE_DISABLED);   /* Line out holds it */
    np_paint();   /* a light or true-dark theme from boot, not only after a change */
}

static void hidden_if_changed(lv_obj_t *o, bool hidden);
/* Where things sit for the layout chosen (square cover, or Centred's smaller one a little higher);
 * the buttons over the cover lower while the status bar shows. Places are read once, at the first call. */
static lv_obj_t *lyr_btn;
static bool lyr_visible(void);
#define LYR_TOP0 70                      /* the lyric lines' top, under the buttons */
static void lyr_layout(int top, int bottom);
static void np_layout(void)
{
    lv_obj_t *below[] = { np_zn, np_title, np_love, np_artist, np_album, np_seek, np_t0, np_fmt, np_t1,
                          lv_obj_get_parent(np_pp), np_vol_lo, np_vol_hi, np_vol, np_more };
    lv_obj_t *over[] = { np_down, vnl_btn, vz_btn, np_queue, lyr_btn };
    static int32_t below_y[14], over_y[5];
    static bool read;
    if (!read)
    {
        for (int i = 0; i < 14; i++) below_y[i] = lv_obj_get_style_y(below[i], 0);
        for (int i = 0; i < 5; i++) over_y[i] = over[i] ? lv_obj_get_style_y(over[i], 0) : 0;
        read = true;
    }
    /* the song's words from the leading edge, whatever their script: in
     * Hebrew and Arabic the title and artist run from the right and the
     * heart sits at the left (the transport and times stay as they are) */
    sl_align(np_title, LV_ALIGN_TOP_LEFT, 24, lv_obj_get_style_y(np_title, 0));
    sl_align(np_artist, LV_ALIGN_TOP_LEFT, 24, lv_obj_get_style_y(np_artist, 0));
    sl_align(np_album, LV_ALIGN_TOP_LEFT, 24, lv_obj_get_style_y(np_album, 0));
    sl_align(np_love, LV_ALIGN_TOP_RIGHT, -62, lv_obj_get_style_y(np_love, 0));
    sl_align(np_more, LV_ALIGN_TOP_RIGHT, -14, lv_obj_get_style_y(np_more, 0));
    lv_text_align_t ta = sl_ui_rtl() ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT;
    lv_obj_set_style_text_align(np_title, ta, 0);
    lv_obj_set_style_text_align(np_artist, ta, 0);
    lv_obj_set_style_text_align(np_album, ta, 0);
    bool c = np_centred(), alb = np_album_on();
    hidden_if_changed(np_album, !alb);
    int dy = c ? NC_DY : 0, top = np_status_on() ? SB_H - 4 : 0;
    for (int i = 0; i < 14; i++)
    {
        /* with the album: the artist 2 higher, the seek bar and all under it 12 lower */
        int extra = !alb || i < 3 || below[i] == np_album || below[i] == np_more ? 0 : below[i] == np_artist ? -2 : 12;
        if (below[i] == np_seek && np_wave()) extra -= (WV_H - NP_TRACK_H) / 2;   /* the waveform's box on the track's middle */
        if (lv_obj_get_style_y(below[i], 0) != below_y[i] + dy + extra) lv_obj_set_y(below[i], below_y[i] + dy + extra);
    }
    for (int i = 0; i < 5; i++)
        if (over[i] && lv_obj_get_style_y(over[i], 0) != over_y[i] + top) lv_obj_set_y(over[i], over_y[i] + top);
    lv_obj_set_pos(np_art, c ? (W - NC_S) / 2 : 0, c ? NC_Y : 0);
    lv_obj_set_size(np_art, c ? NC_S : W, c ? NC_S : W);
    lv_obj_set_style_radius(np_art, c ? SL_R_LG : 0, 0);
    lv_obj_set_style_clip_corner(np_art, c, 0);
    if (!c && lv_image_get_src(np_art_img) == &nc_cov_dsc) lv_image_set_src(np_art_img, &np_img);
    hidden_if_changed(np_scrim, !np_status_on());
    if (!vnl_on()) hidden_if_changed(np_art, c && lyr_visible());   /* Centred puts the cover away under the lyrics */
    lyr_layout(LYR_TOP0 + top, c ? W + NC_DY : W);
}
/* Now Playing's ink: the accent, or (Customization > Now Playing) the
 * cover's own colour, brightened enough to read, when it has one */
static uint32_t np_cover_ink;            /* 0: no cover, or a grey one */
static uint32_t np_ink(void) { return global_settings.sloppy_np_cover_ink && np_cover_ink ? np_cover_ink : C_ACCENT; }
static uint32_t cover_ink(const uint16_t *px, int w, int h, int stride)
{
    uint32_t bins[36] = { 0 };
    uint64_t chroma = 0;
    int n = 0;
    for (int y = h / 32; y < h; y += h / 16 ? h / 16 : 1)
        for (int x = w / 32; x < w; x += w / 16 ? w / 16 : 1)
        {
            uint16_t p = px[y * stride + x];
            int r = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
            int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), c = mx - mn;
            chroma += (uint64_t)c;
            n++;
            if (c < 28 || mx < 40) continue;
            int hu = mx == r ? 60 * (g - b) / c : mx == g ? 120 + 60 * (b - r) / c : 240 + 60 * (r - g) / c;
            if (hu < 0) hu += 360;
            bins[(hu / 10) % 36] += (uint32_t)(c * c);
        }
    int best = 0;
    for (int k = 1; k < 36; k++) if (bins[k] > bins[best]) best = k;
    if (!n || !bins[best] || chroma / (uint64_t)n < 18) return 0;   /* grey: the accent stays */
    lv_color_t c = lv_color_hsv_to_rgb((uint16_t)(best * 10 + 5), 62, 92);
    return lv_color_to_u32(c) & 0xffffff;
}
static void np_paint(void);
static int np_repeat_shown = -1;          /* 0 off, 1 all, 2 one, 3 A-B, as last painted */
static int np_shuffle_shown = -1;         /* 0 off, 1 songs, 2 albums, as last painted */
static void np_ink_set(uint32_t ink)
{
    if (ink == np_cover_ink) return;
    np_cover_ink = ink;
    np_glow_hold = true;                 /* the glass has nothing of the ink; np_set_art asks for it right after */
    if (global_settings.sloppy_np_cover_ink && np) np_paint();
    np_glow_hold = false;
}
/* the cover's colour (or the accent) deepened until it reads at 3:1 on
 * the white play button */
static uint32_t np_ink_on_white(void)
{
    if (!(global_settings.sloppy_np_cover_ink && np_cover_ink)) return sl_accent_on(0xffffff, 30);
    uint32_t c = np_cover_ink;
    for (int k = 1; k <= 12 && sl_contrast_x10(c, 0xffffff) < 30; k++)
        c = lv_color_to_u32(lv_color_mix(lv_color_black(), lv_color_hex(np_cover_ink), (uint8_t)(k * 18))) & 0xffffff;
    return c;
}
static void np_paint(void)
{
    np_layout();
    lv_obj_set_style_bg_color(np, lv_color_hex(C_BG), 0);
    hidden_if_changed(np_zn, !sl_zune());
    struct mp3entry *zid3 = audio_current_track();
    if (zid3)
    {
        char up[96];
        lv_label_set_text(np_artist, sl_zune() ? sl_upper(track_artist(zid3), up, sizeof up) : track_artist(zid3));
    }
    if (!sl_zune()) zid3 = NULL;
    if (zid3)
    {
        char low[96];
        const char *a = sl_lower(track_artist(zid3), low, sizeof low);
        lv_obj_set_style_text_font(np_zn, sl_zune_font(a, &ss_regular_60), 0);
        lv_label_set_text(np_zn, a);
    }
    np_love_paint();                         /* the heart in this theme's grey or accent */
    lv_obj_t *labels[] = { np_title, np_artist, np_fmt, np_t0, np_t1, np_album };
    for (unsigned i = 0; i < sizeof labels / sizeof labels[0]; i++)
        lv_obj_set_style_text_color(labels[i], lv_color_hex(i ? C_SUB : C_TEXT), 0);
    /* On the light page a white play button and pale icons all but
     * vanished, and so did the white seek track: ink and accent there. */
    bool light = sl_theme() == 1, black = sl_theme() == 2;
    /* true dark: an accent-tinted disc like a lit toggle; a black one on
     * black was no button at all, and pressing it flashed near-white */
    uint32_t ink = np_ink();
    lv_obj_set_style_bg_color(np_pp, lv_color_hex(light || black ? ink : 0xffffff), 0);
    lv_obj_set_style_bg_opa(np_pp, black ? LV_OPA_20 : LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(np_pp, lv_color_hex(light || black ? ink : 0xdfe8f2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(np_pp, light ? LV_OPA_80 : black ? LV_OPA_40 : LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_text_color(lv_obj_get_child(np_pp, 0), lv_color_hex(light ? 0xffffff : ink), 0);
    /* bare glyphs: a soft disc only while pressed; shuffle and the queue
     * a step quieter than the transport */
    lv_obj_t *row = lv_obj_get_parent(np_pp);
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++)
    {
        lv_obj_t *b = lv_obj_get_child(row, i);
        if (b == np_pp) continue;
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(np_icon_color()), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(light ? 0x182735 : 0xffffff), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, light ? 30 : 46, LV_STATE_PRESSED);
        lv_obj_set_style_text_opa(lv_obj_get_child(b, 0), lv_obj_get_style_width(b, 0) < 70 ? 190 : LV_OPA_COVER, 0);
    }
    /* Zune HD: every control a thin white ring, the play button too */
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++)
    {
        lv_obj_t *b = lv_obj_get_child(row, i);
        lv_obj_set_style_border_width(b, sl_zune() ? 2 : 0, 0);
        lv_obj_set_style_border_color(b, lv_color_white(), 0);
        lv_obj_set_style_border_opa(b, lv_obj_get_style_width(b, 0) < 70 ? 120 : 220, 0);
    }
    if (sl_zune())
    {
        lv_obj_set_style_bg_opa(np_pp, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(np_pp, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(np_pp, 46, LV_STATE_PRESSED);
        lv_obj_set_style_text_color(lv_obj_get_child(np_pp, 0), lv_color_white(), 0);
    }
    /* the sliders: the played part in the accent, the rest receding, a
     * white knob (ringed on the light page, where white on white vanished) */
    lv_obj_t *sliders[] = { np_seek, np_vol };
    for (int i = 0; i < 2; i++)
    {
        lv_obj_set_style_bg_color(sliders[i], lv_color_hex(ink), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sliders[i], lv_color_hex(C_TEXT), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sliders[i], light ? LV_OPA_20 : LV_OPA_30, LV_PART_MAIN);
        lv_obj_set_style_border_width(sliders[i], light ? 2 : 0, LV_PART_KNOB);
        lv_obj_set_style_border_color(sliders[i], lv_color_hex(ink), LV_PART_KNOB);
    }
    lv_obj_set_style_text_color(np_vol_lo, lv_color_hex(np_icon_color()), 0);
    lv_obj_set_style_text_color(np_vol_hi, lv_color_hex(np_icon_color()), 0);
    /* the comic ones: the title in their face, an ink panel line under the cover, the play button in
     * their accent with its ink line and hard shadow (Now Playing is built once: set at each paint) */
    lv_obj_set_style_text_font(np_title, sl_comic() ? &sl_comic_30 : &ss_semibold_30, 0);
    lv_obj_set_style_border_side(np_art, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(np_art, lv_color_hex(C_INK), 0);
    lv_obj_set_style_border_width(np_art, sl_comic() ? 4 : 0, 0);
    if (sl_comic())
    {
        sl_elevate(np_pp, SL_E1, 0);
        lv_obj_set_style_bg_color(np_pp, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(np_pp, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(np_pp, lv_color_darken(lv_color_hex(C_ACCENT), 40), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(lv_obj_get_child(np_pp, 0), lv_color_hex(sl_accent_ink()), 0);
    }
    else
    {
        lv_obj_set_style_outline_width(np_pp, 0, 0);
        lv_obj_set_style_shadow_width(np_pp, 0, 0);
    }
    np_shuffle_shown = -1;                                /* np_update repaints it in the new accent */
    np_repeat_shown = -1;                                 /* and repeat */
    bool glass = np_glass();
    lv_obj_update_flag(np_glow, LV_OBJ_FLAG_HIDDEN, !glass);
    if (!glass && !np_centred()) { wv_apply(); np_glow_refresh(true); return; }   /* the lyrics' backdrop, the buttons */
    /* on the glass, and Centred's blur: white type and a white track in
     * every theme, a white play button, black under all of it; the played
     * part and the play glyph in the cover's colour when asked */
    lv_obj_set_style_bg_color(np, lv_color_black(), 0);
    for (unsigned i = 0; i < sizeof labels / sizeof labels[0]; i++)
        lv_obj_set_style_text_color(labels[i], lv_color_hex(i ? 0xdfe3ea : 0xffffff), 0);
    bool tint = global_settings.sloppy_np_cover_ink && np_cover_ink;
    for (int i = 0; i < 2; i++)
    {
        lv_obj_set_style_bg_color(sliders[i], tint ? lv_color_hex(np_cover_ink) : lv_color_white(), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sliders[i], lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sliders[i], 64, LV_PART_MAIN);
        lv_obj_set_style_border_width(sliders[i], 0, LV_PART_KNOB);
    }
    lv_obj_set_style_text_color(np_vol_lo, lv_color_white(), 0);
    lv_obj_set_style_text_color(np_vol_hi, lv_color_white(), 0);
    lv_obj_set_style_bg_color(np_pp, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(np_pp, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(np_pp, lv_color_hex(0xdfe8f2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(np_pp, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_text_color(lv_obj_get_child(np_pp, 0), lv_color_hex(np_ink_on_white()), 0);   /* 3:1 on the white disc */
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++)
    {
        lv_obj_t *b = lv_obj_get_child(row, i);
        if (b == np_pp) continue;
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_white(), 0);
        lv_obj_set_style_bg_color(b, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, 50, LV_STATE_PRESSED);
    }
    wv_apply();
    np_glow_refresh(true);
}

static void now_playing_retheme(void)
{
    if (!np) return;
    /* Now Playing is built once: its fixed words follow a change of language here */
    if (lyr_btn) lv_label_set_text(lv_obj_get_child(lyr_btn, 0), sl_tr("Lyrics"));
    if (tape_on() ? np_open : tape != NULL) tape_apply();   /* the tape: built when it shows, let go when another style is picked */
    bd_apply();
    np_paint();
    np_update(false);
}

/* Setting a style or flag invalidates the object even when nothing changes.
 * Songs without art retry every tick (4 times a second), so only touch
 * what differs, or the 480x480 art box repaints for nothing. */
static void bg_if_changed(lv_obj_t *o, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c))
        lv_obj_set_style_bg_color(o, c, 0);
}
static void hidden_if_changed(lv_obj_t *o, bool hidden)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) != hidden)
        lv_obj_update_flag(o, LV_OBJ_FLAG_HIDDEN, hidden);
}

static bool wf_online(void);
static bool wf_fetch(const char *url, size_t cap, void (*done)(bool ok, const char *text, int len));
#include "sloppy_lyrics.inc"

static uint32_t np_glow_at;              /* the glass is due for the cover shown since then */
static void np_glow_soon(void) { if (!np_glow_at) np_glow_at = lv_tick_get() ? lv_tick_get() : 1; }
/* After quick skips playback can hand over the song before's picture for a
 * moment (the new one not buffered yet): a picture whose handle is no longer
 * the current one is taken again. */
static unsigned np_art_gen;              /* counts the pictures put up: what was drawn from it is redrawn only when it moves on */
static bool np_art_stale(void)
{
    return np_img_hid >= 0 && aa_slot >= 0 && playback_current_aa_hid(aa_slot) != np_img_hid;
}
static void np_set_art(struct mp3entry *id3)
{
    int track = sl_lib_find_path(id3->path);
    int album = track >= 0 ? sl_lib.tracks[track].album : -1;
    int hid = aa_slot >= 0 ? playback_current_aa_hid(aa_slot) : -1;
    struct bitmap *bmp = NULL;
    int w = 0, h = 0, stride = 0;
    if (np_img_buf && hid >= 0 && bufgetdata(hid, 0, (void **)&bmp) > 0 && bmp && bmp->data)
    {
        w = bmp->width; h = bmp->height;
        if (w > 0 && h > 0 && w <= W && h <= W)
        {
            if (!lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN) && np_img.data == (const uint8_t *)np_img_buf &&
                np_img.header.w == (uint32_t)w && np_img.header.h == (uint32_t)h && np_img.header.stride == (uint32_t)w * 2 &&
                !memcmp(np_img_buf, bmp->data, (size_t)w * h * 2))
            {
                /* the album's next song, the same picture: nothing drawn from it is made again */
                np_img_provisional = false;
                np_img_hid = hid;
                np_img_album = album;
                np_ink_set(cover_ink(np_img_buf, w, h, w));   /* a slide may have put it up without its colour */
                np_glow_at = 0;
                np_glow_refresh(false);
                return;
            }
            memcpy(np_img_buf, bmp->data, (size_t)bmp->width * h * 2);
            stride = bmp->width * 2;
            np_img_provisional = false;
            np_img_hid = hid;
            goto show_art;
        }
    }
    /* Keep this album's existing picture during a track transition. The
     * full-size playback image can replace it on a later tick. */
    if (album >= 0 && album == np_img_album &&
        !lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN))
    { np_img_provisional = true; return; }
    if (np_img_buf && sl_art_load_square(album, W, np_img_buf))
    {
        w = h = W;
        stride = W * 2;
        np_img_provisional = true;
        np_img_hid = -1;
        goto show_art;
    }
    np_img_album = -1;
    np_img_provisional = false;
    np_img_hid = -1;
    hidden_if_changed(np_art_img, true);
    unsigned hue = 0;
    for (const char *p = id3->album ? id3->album : id3->path; *p; p++) hue = hue * 31 + (unsigned char)*p;
    lv_color_t bg = lv_color_hsv_to_rgb(hue % 360, 55, 45);
    bg_if_changed(np_art, bg);
    if (!lv_color_eq(lv_obj_get_style_bg_color(np_art_none, 0), bg))
    {
        lv_obj_set_style_bg_color(np_art_none, bg, 0);   /* the icon's cut-outs */
        lv_obj_set_style_text_color(np_art_none, lv_color_hsv_to_rgb(hue % 360, 30, 72), 0);
    }
    hidden_if_changed(np_art_none, false);
    np_ink_set(0);
    np_glow_refresh(false);
    return;
show_art:
    np_art_gen++;
    np_img_album = album;
    np_img.header.magic = LV_IMAGE_HEADER_MAGIC;
    np_img.header.cf = LV_COLOR_FORMAT_RGB565;
    np_img.header.w = w;
    np_img.header.h = h;
    np_img.header.stride = stride;
    np_img.data = (const uint8_t *)np_img_buf;
    np_img.data_size = (uint32_t)stride * h;
    lv_image_cache_drop(&np_img);
    lv_image_set_src(np_art_img, &np_img);
    lv_obj_remove_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);
    hidden_if_changed(np_art_none, true);
    lv_obj_set_style_bg_color(np_art, lv_color_black(), 0);
    if (np_centred() && nc_cov_px)        /* Centred: the small cover at once, its backdrop with the glass */
    {
        nc_scale(np_img_buf, w, h, stride / 2, 0);
        nc_show(np_art_img, &nc_cov_dsc, nc_cov_px, NC_S, NC_S);
    }
    np_ink_set(cover_ink((const uint16_t *)np_img_buf, w, h, stride / 2));
    /* The thumbnail stands in until the full-size cover comes, often a
     * moment later: the glass waits for that one, or rebuilding it twice
     * (~140 ms each on the R1) made every skip stutter. */
    if (np_img_provisional) np_glow_soon();
    else { np_glow_at = 0; np_glow_refresh(false); }
}

/* Bits per sample, which Rockbox's track info does not keep: from a FLAC
 * file's STREAMINFO, read once a song. 0 when not known. */
static int np_bits(const char *path)
{
    static char seen[MAX_PATH];
    static int bits;
    if (!strcmp(seen, path)) return bits;
    strlcpy(seen, path, sizeof seen);
    bits = 0;
    unsigned char h[26];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    /* "fLaC", the block header, then STREAMINFO: its bits per sample less
     * one sit across bytes 12 and 13 */
    if (read(fd, h, sizeof h) == (ssize_t)sizeof h && !memcmp(h, "fLaC", 4) && (h[4] & 0x7f) == 0)
        bits = ((h[8 + 12] & 1) << 4 | h[8 + 13] >> 4) + 1;
    close(fd);
    return bits;
}
/* Shuffle and repeat on: a lit accent disc, the glyph in the ink that
 * reads on it (an accent glyph on a faint accent wash fell under 3:1 on
 * many covers). Off: the bare glyph, as the transport. */
static void np_state_paint(lv_obj_t *b, bool on)
{
    lv_obj_set_state(b, LV_STATE_CHECKED, on);
    uint32_t ink = np_ink();             /* the cover's colour, when Now Playing takes it */
    lv_obj_set_style_bg_color(b, lv_color_hex(ink), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(on ? sl_ink_on(ink) : np_icon_color()), 0);
    lv_obj_set_style_text_opa(lv_obj_get_child(b, 0), on ? LV_OPA_COVER : 190, 0);
}
/* beside the Lyrics button, or in its place when a song has none */
static void np_queue_place(void)
{
    int x = lyr_btn && !lv_obj_has_flag(lyr_btn, LV_OBJ_FLAG_HIDDEN) ? lv_obj_get_x(lyr_btn) - 8 - 56 : W - 8 - 56;
    if (lv_obj_get_x(np_queue) != x) lv_obj_set_x(np_queue, x);
}
static void np_update(bool force)
{
    struct mp3entry *id3 = audio_current_track();
    if (!id3 || !np)
        return;
    bool path_changed = strcmp(np_last_path, id3->path) != 0;
    static int np_last_cue = -1;         /* a cue sheet's next track is a new song in the same file */
    static int np_last_tags = -1;        /* the file's own tags came after the song started */
    int cue = cue_now(id3, NULL, NULL);
    int tags = (id3->title && id3->title[0]) | (id3->artist && id3->artist[0]) << 1 | (id3->album && id3->album[0]) << 2;
    bool song = force || path_changed || cue != np_last_cue;
    bool changed = song || tags != np_last_tags;   /* tags alone: the words, nothing else */
    np_last_cue = cue;
    np_last_tags = tags;
    if (changed)
    {
        uint32_t c0 = sl_ms(), c1 = 0, c2 = 0, c3 = 0;
        strlcpy(np_last_path, id3->path, sizeof np_last_path);
        int was = np_love_track;
        np_love_track = cue >= 0 ? cue : sl_lib_find_path(id3->path);
        np_love_paint();
        if (was != np_love_track) song_lists_mark(was, np_love_track);
        char name[64];
        label_if_changed(np_title, track_title(id3, name, sizeof name));
        char up[96];   /* Zune: the artist in bold capitals over the song */
        label_if_changed(np_artist, sl_zune() ? sl_upper(track_artist(id3), up, sizeof up) : track_artist(id3));
        label_if_changed(np_album, track_album(id3));
        if (sl_zune())
        {
            char low[96];
            const char *a = sl_lower(track_artist(id3), low, sizeof low);
            lv_obj_set_style_text_font(np_zn, sl_zune_font(a, &ss_regular_60), 0);
            label_if_changed(np_zn, a);
        }
        c1 = c2 = c3 = sl_ms();
        if (song)
        {
            uint32_t a0 = sl_ms();
            if (path_changed || np_img_provisional || np_art_stale() ||
                lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN)) np_set_art(id3);
            uint32_t a1 = c2 = sl_ms();
            lyr_track(id3->path);
            np_art_ms = a1 - a0; np_lyr_ms = sl_ms() - a1;
            c3 = sl_ms();
            np_book_buttons(audiobooks_is_book(id3->path) || sl_pod_is_episode(id3->path));
            vnl_track_changed();
            tape_track_changed();
            if (global_settings.repeat_mode == REPEAT_AB) np_ab_place();   /* a cue sheet's bar: the markers on it */
            if (path_changed) { nps_pending(); nps_track_changed(); }   /* the song a slide showed, checked */
        }
        /* a song change held the screen 125 to 400 ms on R1s (GB-8JG2T, GB-KHVEH): which part */
        if (sl_ms() - c0 >= 100)
            sl_log("np: the new song took %u ms on screen (words %u, cover %u, lyrics %u, the rest %u)", (unsigned)(sl_ms() - c0),
                   (unsigned)(c1 - c0), (unsigned)(c2 - c1), (unsigned)(c3 - c2), (unsigned)(sl_ms() - c3));
    }
    else if (np_img_provisional || np_art_stale() || lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN))
    {
        unsigned gen = np_art_gen;
        np_set_art(id3);   /* art may arrive after the track starts */
        /* only a picture that came: a song whose cover is the library's kept
         * asking, and the tape was made again twice a second (237 ms each on the R1) */
        if (gen != np_art_gen && !lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN)) { vnl_label_dirty = true; tape_track_changed(); }
    }
    if (np_glow_at && lv_tick_elaps(np_glow_at) >= 700) { np_glow_at = 0; np_glow_refresh(false); }

    char b[16];
    if (!lv_slider_is_dragged(np_seek))
    {
        unsigned long elapsed = visible_elapsed(id3), lag = vnl_lag_ms();
        elapsed = elapsed > lag ? elapsed - lag : 0;    /* the turntable's needle trails */
        long cs, cl;                                     /* a cue sheet's track: its own time */
        cue_now(id3, &cs, &cl);
        elapsed = elapsed > (unsigned long)cs ? elapsed - cs : 0;
        if (cl > 0 && elapsed > (unsigned long)cl) elapsed = cl;
        int progress = cl > 0 ? (int)((uint64_t)elapsed * 1000 / cl) : 0;
        if (np_wave()) wv_progress(progress);   /* only the strip it moved across */
        else if (lv_slider_get_value(np_seek) != progress)
            lv_slider_set_value(np_seek, progress, LV_ANIM_OFF);
        fmt_time(b, sizeof b, elapsed);
        label_if_changed(np_t0, b);
        if (tape) tape_progress(elapsed, cl);
        if (bd) bd_progress(elapsed, cl);
    }
    {
        long cl;
        cue_now(id3, NULL, &cl);
        fmt_time(b, sizeof b, cl);
        label_if_changed(np_t1, b);
    }
    if (lv_obj_has_state(np_vol, LV_STATE_DISABLED) != sl_line_out_held())
        lv_obj_set_state(np_vol, LV_STATE_DISABLED, sl_line_out_held());   /* Line out: 100, fixed */
    if (!lv_slider_is_dragged(np_vol) && global_status.volume != np_vol_seen)
    {
        lv_slider_set_value(np_vol, volume_pct(), LV_ANIM_OFF);   /* the buttons on the side move it too */
        np_vol_seen = global_status.volume;
    }
    /* "FLAC 320 kbps · 3/6": an unknown bit rate or place is left out, not
     * shown as 0kbps or 0/0 */
    char f[48];
    int len = 0, i = playlist_get_display_index(), all = playlist_amount();
    const char *ext = strrchr(id3->path, '.');
    if (ext && ext[1] && strlen(ext + 1) <= 5)
        for (const char *q = ext + 1; *q; q++) f[len++] = *q >= 'a' && *q <= 'z' ? *q - 32 : *q;
    f[len] = '\0';
    /* lossless says its bits and sample rate ("24/96 kHz"), and Hi-Res past
     * CD's; lossy its bit rate */
    int track = sl_lib_find_path(id3->path);
    if (track >= 0 && sl_lib.tracks[track].lossless && id3->frequency)
    {
        int bits = np_bits(id3->path);
        unsigned long khz = id3->frequency / 1000, tenth = id3->frequency % 1000 / 100;
        char rate[16], depth[8] = "";
        if (tenth) snprintf(rate, sizeof rate, "%lu.%lu", khz, tenth); else snprintf(rate, sizeof rate, "%lu", khz);
        if (bits) snprintf(depth, sizeof depth, "%d/", bits);
        len += snprintf(f + len, sizeof f - len, "%s%s%s kHz%s", len ? " " : "", depth, rate,
                        id3->frequency > 48000 || bits > 16 ? " Hi-Res" : "");
    }
    else if (id3->bitrate) len += snprintf(f + len, sizeof f - len, "%s%u kbps", len ? " " : "", (unsigned)id3->bitrate);
    if (sr_on()) snprintf(f + len, sizeof f - len, "%sRadio", len ? "  \xc2\xb7  " : "");   /* no end to count to */
    else if (i > 0 && all > 0 && i <= all) snprintf(f + len, sizeof f - len, "%s%d/%d", len ? "  \xc2\xb7  " : "", i, all);
    label_if_changed(np_fmt, f);
    label_if_changed(lv_obj_get_child(np_pp, 0), is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    /* shuffle shows whether it is on, not only a toast when pressed;
     * albums with a sleeve on it */
    int shuf = sl_shuffle_state();
    if (shuf != np_shuffle_shown)
    {
        np_shuffle_shown = shuf;
        np_state_paint(np_shuffle, shuf > 0);
        lv_obj_t *sleeve = lv_obj_get_child(np_shuffle, 1);   /* the reverse of the disc, as repeat's "1" */
        lv_obj_set_style_bg_color(sleeve, lv_color_hex(sl_ink_on(C_ACCENT)), 0);
        lv_obj_set_style_bg_color(lv_obj_get_child(sleeve, 0), lv_color_hex(C_ACCENT), 0);
        /* Classic dark: an accent ring round it, or its dark edge was lost in the black page */
        bool ring = !np_glass() && !np_centred() && !sl_zune() && sl_theme() != 1;
        lv_obj_set_style_border_width(sleeve, ring ? 2 : 0, 0);
        lv_obj_set_style_border_color(sleeve, lv_color_hex(C_ACCENT), 0);
        lv_obj_update_flag(sleeve, LV_OBJ_FLAG_HIDDEN, shuf != 2);
    }
    int rep = global_settings.repeat_mode == REPEAT_AB ? 3 : global_settings.repeat_mode == REPEAT_ONE ? 2 :
              global_settings.repeat_mode != REPEAT_OFF ? 1 : 0;
    if (rep != np_repeat_shown)
    {
        np_repeat_shown = rep;
        np_state_paint(np_repeat, rep > 0);
        lv_obj_t *one = lv_obj_get_child(np_repeat, 1);   /* the reverse of the disc: ink, the accent in it */
        lv_obj_set_style_bg_color(one, lv_color_hex(sl_ink_on(C_ACCENT)), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(one, 0), lv_color_hex(C_ACCENT), 0);
        /* Classic dark: the accent ring album shuffle's sleeve wears, or its dark edge was lost in the black page */
        bool ring = !np_glass() && !np_centred() && !sl_zune() && sl_theme() != 1;
        lv_obj_set_style_border_width(one, ring ? 2 : 0, 0);
        lv_obj_set_style_border_color(one, lv_color_hex(C_ACCENT), 0);
        lv_obj_update_flag(one, LV_OBJ_FLAG_HIDDEN, rep < 2);
        lv_label_set_text(lv_obj_get_child(one, 0), rep == 3 ? "AB" : "1");   /* A-B: a pill */
        lv_obj_set_size(one, rep == 3 ? (ring ? 32 : 28) : 20, 20);   /* the ring takes 2 px a side: "AB" keeps its room */
        lv_obj_set_x(one, rep == 3 ? (ring ? 21 : 25) : 33);
    }
    np_queue_place();
}

#include "sloppy_npswipe.inc"

/* mini player */
static lv_obj_t *mini_title, *mini_artist, *mini_pp, *mini_nx, *mini_prog, *mini_txt;
static lv_obj_t *mini_peek, *mini_peek_title, *mini_peek_artist;
static bool mini_leaving;            /* sliding to the next song: keep the titles */
static int mini_peek_side;           /* 1: next song on the right, -1: previous on the left */
static bool mini_peek_ok;            /* there is a song on that side */
/* Title and artist ride under the finger with the next song on the right, the previous on the left.
 * Let go past a third of the way, or flick, and that song slides in; the buttons stay put. */
#define MINI_TXT_W (W - 170)
#define MINI_GAP 28
#define MINI_STEP (mini_txt_w + MINI_GAP)
/* The song's cover at a list row's size, inset as far from the edge as from the top. Only once its
 * thumbnail is on the card (never a stand-in); a later one fades in as the words make room. */
#define MINI_ART_IN 12
#define MINI_ART_X (MINI_ART_IN + SL_ART_ROW + SL_GUTTER)   /* the words' lane beside a cover */
static lv_obj_t *mini_art, *mini_lane;
static int mini_txt_w = MINI_TXT_W;  /* the lane: narrower beside a cover */
static int mini_art_album = -1;      /* whose cover is in mini_art, or -1 */
static int mini_art_want = -1;       /* the song's album, its cover not on the card yet */
static unsigned mini_art_made;       /* sl_art_made when last looked */
static char mini_art_path[MAX_PATH]; /* the song looked up */
#define MINI_PROG_X LV_MAX(SL_R_LG, SL_INSET)   /* the progress line: clear of the corners, under the words */
#define MINI_PROG_W (W - 2 * SL_FLOAT - 2 * MINI_PROG_X)
static int cur_index(void);
static void mini_swipe_x(void *o, int32_t x)
{
    (void)o;
    lv_obj_set_style_translate_x(mini_txt, x, 0);
    lv_obj_set_style_translate_x(mini_peek, x + (mini_peek_side ? mini_peek_side : 1) * MINI_STEP, 0);
}
/* Put the song on this side in the peek. Only on a change of side: the
 * previous song's name is read from the playlist on the card. */
static void mini_peek_fill(int side)
{
    if (side == mini_peek_side) return;
    mini_peek_side = side;
    const char *title = NULL, *artist = "";
    struct mp3entry *next = side > 0 ? audio_next_track() : NULL;
    struct playlist_track_info info;
    if (next)
    {
        static char name[64];
        title = track_title(next, name, sizeof name);
        artist = track_artist(next);
    }
    else if (side < 0 && cur_index() > 0 && playlist_get_track_info(NULL, cur_index() - 1, &info) >= 0)
    {
        int t = sl_lib_find_path(info.filename);
        const char *slash = strrchr(info.filename, '/');
        title = t >= 0 ? sl_lib.tracks[t].title : slash ? slash + 1 : info.filename;
        if (t >= 0) artist = sl_track_artist(t);
    }
    else if (side < 0)
    {
        /* the first song: back means from the top */
        title = lv_label_get_text(mini_title);
        artist = lv_label_get_text(mini_artist);
    }
    mini_peek_ok = title != NULL;
    label_if_changed(mini_peek_title, title ? title : "");
    label_if_changed(mini_peek_artist, artist ? artist : "");
}
static void mini_swipe_drag(int dx)
{
    lv_anim_delete(mini_txt, mini_swipe_x);
    if (mini_leaving) return;            /* still settling the last one */
    if (dx) mini_peek_fill(dx < 0 ? 1 : -1);
    /* one to one while there is a song to bring in; stiff when not */
    if (!mini_peek_ok) dx /= 4;
    else if (dx > MINI_STEP) dx = MINI_STEP;
    else if (dx < -MINI_STEP) dx = -MINI_STEP;
    mini_swipe_x(mini_txt, dx);
}
static void mini_slide(int32_t from, int32_t to, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, mini_txt);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, SL_T_SPAN((int)abs(to - from), MINI_STEP));
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, mini_swipe_x);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
static void mini_update(void);
static void mini_landed(lv_anim_t *a)
{
    (void)a;
    /* the peek is now where the title was: take its words and step back */
    label_if_changed(mini_title, lv_label_get_text(mini_peek_title));
    label_if_changed(mini_artist, lv_label_get_text(mini_peek_artist));
    mini_leaving = false;
    mini_peek_side = 0;                  /* the neighbours have changed */
    mini_swipe_x(mini_txt, 0);
    mini_update();
}
/* back where it was: look at the neighbours afresh next time */
static void mini_back(lv_anim_t *a) { (void)a; mini_peek_side = 0; }
static void mini_swipe_release(int dx, int vx)
{
    int from = lv_obj_get_style_translate_x(mini_txt, 0);
    bool go = mini_peek_ok && !mini_leaving &&
              (abs(dx) > mini_txt_w / 3 || (abs(dx) > 30 && abs(vx) > 450 && (vx < 0) == (dx < 0)));
    if (!go)
    {
        if (!mini_leaving) mini_slide(from, 0, mini_back);
        return;
    }
    if (mini_peek_side > 0) sl_next(); else sl_prev_song();
    mini_leaving = true;
    mini_slide(from, -mini_peek_side * MINI_STEP, mini_landed);
}
static void mini_retheme(void)
{
    if (!mini) return;
    lv_obj_set_style_bg_color(mini, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_radius(mini, sl_zune() ? 0 : SL_R_LG, 0);   /* Zune: a square bar */
    lv_obj_set_style_radius(mini_art, sl_zune() ? 0 : SL_R_SM, 0);
    lv_obj_align(mini_prog, LV_ALIGN_BOTTOM_LEFT, MINI_PROG_X, -SL_SP_XS);
    if (mini_pp) lv_obj_set_style_radius(mini_pp, SL_R_PILL, 0);
    if (mini_nx) lv_obj_set_style_radius(mini_nx, SL_R_PILL, 0);
    lv_obj_set_style_text_color(mini_title, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_color(mini_artist, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_text_color(mini_peek_title, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_color(mini_peek_artist, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_bg_color(mini_prog, lv_color_hex(C_ACCENT), 0);
    if (mini_pp && lv_obj_get_child_count(mini_pp))
        lv_obj_set_style_text_color(lv_obj_get_child(mini_pp, 0), lv_color_hex(C_TEXT), 0);
    if (mini_nx && lv_obj_get_child_count(mini_nx))   /* it was white on the light card */
        lv_obj_set_style_text_color(lv_obj_get_child(mini_nx, 0), lv_color_hex(C_TEXT), 0);
}
static void mini_cb(lv_event_t *e)
{
    intptr_t k = (intptr_t)lv_event_get_user_data(e);
    if (k == 0) np_show();
    else if (k == 1) toggle_play();
    else if (k == 2) sl_next();
}
/* Under the floating player, the page's own colour from its top edge to the foot of the screen, so
 * rows scrolling behind don't show in the gap or round its corners (a fade would band on the 16-bit
 * panel). Comes and goes with the player; leaves home's wallpaper alone. */
static void mini_scrim_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_REFR_EXT_DRAW_SIZE) { lv_event_set_ext_draw_size(e, SL_FLOAT); return; }
    if (npages < 2) return;
    lv_obj_t *pg = pages[npages - 1];
    if (lv_obj_get_style_bg_opa(pg, 0) < LV_OPA_COVER || lv_obj_get_style_bg_grad_dir(pg, 0) != LV_GRAD_DIR_NONE) return;
    lv_area_t m;
    lv_obj_get_coords(lv_event_get_current_target(e), &m);   /* the player, or the picking bar in its place */
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_obj_get_style_bg_color(pg, 0);
    lv_area_t a = { 0, m.y1, W - 1, H - 1 };
    lv_draw_rect(lv_event_get_layer(e), &d, &a);
}
#include "src/misc/lv_area_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/core/lv_obj_draw_private.h"
static bool qp_bd_idle(lv_obj_t *o);   /* sloppy_playback.inc */
static void sm_finish(void);           /* sloppy_scrollmove.inc */
/* Something visible drawn over the player's middle, inside a: it can't be
 * left out of a redraw then. */
static bool mini_covered(lv_obj_t *parent, uint32_t from, const lv_area_t *a)
{
    for (uint32_t i = from; i < lv_obj_get_child_count(parent); i++)
    {
        lv_obj_t *o = lv_obj_get_child(parent, i);
        lv_area_t c, x;
        lv_obj_get_coords(o, &c);
        int32_t ext = lv_obj_get_ext_draw_size(o);   /* a shadow reaches past it */
        lv_area_increase(&c, ext, ext);
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) && !qp_bd_idle(o) && lv_area_intersect(&x, &c, a)) return true;
    }
    return false;
}
/* The player is opaque but for its corners, so a redraw under it skips its middle (not drawn or sent
 * again). Only while the middle on screen is known to be the player's (mini_core_ok, kept by
 * mini_core_track): not while it moves, fades, is scaled or has anything over it. */
static bool mini_core(lv_area_t *core)
{
    if (!mini || lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t m;
    lv_obj_get_coords(mini, &m);
    int r = lv_obj_get_style_radius(mini, 0);
    *core = (lv_area_t){ m.x1 + r, m.y1, m.x2 - r, m.y2 };
    return true;
}
static bool mini_on_top(const lv_area_t *core)
{
    return lv_obj_get_style_opa_recursive(mini, 0) >= LV_OPA_MAX && lv_obj_get_style_bg_opa(mini, 0) >= LV_OPA_MAX &&
           lv_obj_get_style_transform_scale_x(mini, 0) == LV_SCALE_NONE &&
           lv_obj_get_style_transform_scale_y(mini, 0) == LV_SCALE_NONE &&
           !lv_obj_get_style_transform_rotation(mini, 0) && !lv_anim_get(mini, NULL) &&
           !lv_obj_has_flag(lv_obj_get_parent(mini), LV_OBJ_FLAG_HIDDEN) &&
           !mini_covered(lv_obj_get_parent(mini), lv_obj_get_index(mini) + 1, core) &&
           !mini_covered(lv_layer_top(), 0, core) && !mini_covered(lv_layer_sys(), 0, core);
}
/* After each render: the middle redrawn with anything else over it, or the
 * player away, is no longer the player's; redrawn whole with the player on
 * top, it is again. */
static void mini_core_track(lv_event_t *e)
{
    lv_display_t *d = lv_event_get_target(e);
    lv_area_t core, x;
    if (!mini_core(&core)) { mini_core_ok = false; return; }
    bool top = mini_on_top(&core), whole = false;
    for (uint32_t i = 0; i < d->inv_p; i++)
    {
        if (d->inv_area_joined[i] || !lv_area_intersect(&x, &d->inv_areas[i], &core)) continue;
        if (!top) { mini_core_ok = false; return; }
        if (lv_area_is_in(&core, &d->inv_areas[i], 0)) whole = true;
    }
    if (whole) mini_core_ok = true;
}
static void mini_cut_cb(lv_event_t *e)
{
    static bool cutting;
    lv_area_t *a = lv_event_get_param(e), core;
    if (cutting) return;
    if (a->x1 <= 0 && a->y1 <= 0 && a->x2 >= lv_display_get_horizontal_resolution(disp) - 1 &&
        a->y2 >= lv_display_get_vertical_resolution(disp) - 1)
    {
        mini_core_ok = false;            /* the whole screen: drawn over by someone else (a turn, Rockbox) */
        return;
    }
    if (!mini_core_ok || !mini_core(&core)) return;
    if (a->x1 > core.x1 || a->x2 < core.x2 || a->y1 > core.y1 || a->y2 < core.y2) return;
    lv_area_t left = { a->x1, core.y1, core.x1 - 1, core.y2 }, right = { core.x2 + 1, core.y1, a->x2, core.y2 };
    if (a->y1 >= core.y1 && left.x2 < left.x1 && right.x2 < right.x1) return;   /* a must keep something */
    if (!mini_on_top(&core)) return;
    cutting = true;
    if (left.x2 >= left.x1) lv_inv_area(disp, &left);
    if (right.x2 >= right.x1) lv_inv_area(disp, &right);
    if (a->y2 > core.y2) lv_inv_area(disp, &(lv_area_t){ a->x1, core.y2 + 1, a->x2, a->y2 });
    cutting = false;
    if (a->y1 < core.y1) a->y2 = core.y1 - 1;
    else if (left.x2 >= left.x1) *a = left;   /* nothing above: one already kept, so it is dropped */
    else *a = right;
}
/* Put away: its middle is no longer kept out of the redraw, or it stayed on the page and scrolled with it */
static void mini_hide(void)
{
    if (!mini || lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN)) return;
    mini_core_ok = false;
    lv_obj_add_flag(mini, LV_OBJ_FLAG_HIDDEN);
}
static void mini_build(void)
{
    mini = box(ui_screen());
    lv_obj_set_size(mini, W - 2 * SL_FLOAT, 82);
    lv_obj_align(mini, LV_ALIGN_BOTTOM_MID, 0, -SL_FLOAT);
    lv_obj_set_style_radius(mini, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(mini, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(mini, LV_OPA_COVER, 0);
    sl_elevate(mini, SL_E3, 0);
    /* no clip_corner: every child stays inside the rounded corners, and
     * clipping drew the corners again through a layer on every frame the
     * page under the player moved (1.3 ms of a 22 ms home scroll) */
    lv_obj_add_event_cb(mini, mini_scrim_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    lv_obj_add_event_cb(mini, mini_scrim_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    on_click(mini, mini_cb, (void *)0);
    lv_obj_add_flag(mini, LV_OBJ_FLAG_USER_1);   /* no back-swipe from here */

    mini_art = box(mini);
    lv_obj_set_size(mini_art, SL_ART_ROW, SL_ART_ROW);
    lv_obj_align(mini_art, LV_ALIGN_LEFT_MID, MINI_ART_IN, 0);
    lv_obj_set_style_radius(mini_art, sl_zune() ? 0 : SL_R_SM, 0);
    lv_obj_set_style_clip_corner(mini_art, true, 0);
    lv_obj_add_flag(mini_art, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(mini_art, LV_OBJ_FLAG_CLICKABLE);
    mini_art_album = mini_art_want = -1;
    mini_art_path[0] = 0;
    mini_txt_w = MINI_TXT_W;

    lv_obj_t *lane = mini_lane = box(mini);   /* clips the sliding title */
    lv_obj_set_pos(lane, SL_INSET, 0);
    lv_obj_set_size(lane, MINI_TXT_W, 82);
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *t = box(lane), *l1, *l2;
        lv_obj_set_size(t, MINI_TXT_W, 82);
        l1 = text(t, "", &ss_semibold_21, 0xffffff);
        lv_obj_set_pos(l1, 0, 12);
        lv_obj_set_width(l1, MINI_TXT_W);
        label_lines(l1, 1);
        l2 = text(t, "", &ss_regular_16, C_SUB);
        lv_obj_set_pos(l2, 0, 42);
        lv_obj_set_width(l2, MINI_TXT_W);
        label_lines(l2, 1);
        if (k) { mini_peek = t; mini_peek_title = l1; mini_peek_artist = l2; }
        else { mini_txt = t; mini_title = l1; mini_artist = l2; }
    }
    lv_obj_set_style_translate_x(mini_peek, MINI_STEP, 0);   /* out of sight */

    mini_pp = box(mini);
    lv_obj_set_size(mini_pp, 56, 56);
    lv_obj_align(mini_pp, LV_ALIGN_RIGHT_MID, -70, 0);
    lv_obj_add_style(mini_pp, &st_row, 0);
    lv_obj_add_style(mini_pp, &st_row_pr, LV_STATE_PRESSED);
    lv_obj_set_style_radius(mini_pp, SL_R_PILL, 0);
    lv_obj_center(text(mini_pp, LV_SYMBOL_PLAY, &sl_sym_28, 0xffffff));
    on_click(mini_pp, mini_cb, (void *)1);
    lv_obj_remove_flag(mini_pp, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *nx = mini_nx = box(mini);
    lv_obj_set_size(nx, 56, 56);
    lv_obj_align(nx, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_add_style(nx, &st_row, 0);
    lv_obj_add_style(nx, &st_row_pr, LV_STATE_PRESSED);
    lv_obj_set_style_radius(nx, SL_R_PILL, 0);
    lv_obj_center(text(nx, LV_SYMBOL_NEXT, &sl_sym_28, 0xffffff));
    on_click(nx, mini_cb, (void *)2);
    lv_obj_remove_flag(nx, LV_OBJ_FLAG_EVENT_BUBBLE);

    mini_prog = box(mini);
    lv_obj_set_size(mini_prog, 0, 3);
    lv_obj_align(mini_prog, LV_ALIGN_BOTTOM_LEFT, MINI_PROG_X, -SL_SP_XS);
    lv_obj_set_style_radius(mini_prog, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(mini_prog, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(mini_prog, LV_OPA_COVER, 0);
    lv_obj_add_flag(mini, LV_OBJ_FLAG_HIDDEN);
    lv_display_add_event_cb(disp, mini_cut_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_add_event_cb(disp, mini_core_track, LV_EVENT_RENDER_READY, NULL);
}
static bool quiz_menu_shown(void);
static bool spoon_on_top(void);
static bool chess_on_top(void);
static bool clicker_on_top(void);
static bool spacey_on_top(void);
static bool kb_on_top(void);
static bool coin_on_top(void);
static bool snake_on_top(void);
/* Freaky Spoon's arrows, the chess toolbar, the coin's Flip, the snake's
 * hint and a keyboard sit where the mini player would */
static bool fm_dest_on_top(void);
/* Where the mini player floats, and whether a page keeps something to tap there. A long list may run
 * under it; a fixed control, or one in a page that barely scrolls, may not: the player steps aside. */
#define MINI_H 82
#define MINI_CLEAR (MINI_H + SL_FLOAT)   /* a list scrolling this far takes anything out from under it */
static bool mini_area_has_control(lv_obj_t *o)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (a.y2 < H - SL_FLOAT - MINI_H || a.y1 >= H - SL_FLOAT) return false;   /* nothing of it down there */
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) &&
        lv_obj_get_scroll_top(o) + lv_obj_get_scroll_bottom(o) >= MINI_CLEAR) return false;
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) &&
        lv_area_get_height(&a) < H / 2)   /* not a page's body or a catcher */
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        if (mini_area_has_control(lv_obj_get_child(o, i))) return true;
    return false;
}
static bool page_needs_mini_area(void)
{
    if (npages < 2) return false;        /* home is laid out around the player */
    lv_obj_t *p = pages[npages - 1];
    lv_obj_update_layout(p);             /* a page just made has not been laid out yet */
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); i++)
        if (mini_area_has_control(lv_obj_get_child(p, i))) return true;
    return false;
}
/* a game, a keyboard, picking, the radio: the screen's own touches, all of it */
static bool page_owns_touch(void)
{
    return quiz_active || quiz_menu_shown() || kb_on_top() || coin_on_top() || snake_on_top() || sel_on() ||
           st_on() || nw_active || nw_on_top() || spoon_on_top() || chess_on_top() || clicker_on_top() || spacey_on_top() || arc_on_top() ||
           t48_on_top() || sdk_on_top() || pt_on_top() || fl_on_top() || gl_on_top();
}
static bool mini_held_off(void)
{
    return page_needs_mini_area() || fm_dest_on_top() || search_hides_mini() || page_owns_touch();
}
/* the lane at x, w wide, and the titles in it */
static void mini_lane_set(int x)
{
    mini_txt_w = MINI_TXT_W - (x - SL_INSET);
    lv_obj_set_x(mini_lane, x);
    lv_obj_set_width(mini_lane, mini_txt_w);
    lv_obj_t *const ls[] = { mini_txt, mini_peek, mini_title, mini_artist, mini_peek_title, mini_peek_artist };
    for (unsigned i = 0; i < sizeof ls / sizeof ls[0]; i++) lv_obj_set_width(ls[i], mini_txt_w);
    if (!mini_peek_side) lv_obj_set_style_translate_x(mini_peek, MINI_STEP, 0);
}
static void mini_lane_anim(void *o, int32_t v)
{
    (void)o;
    mini_lane_set(SL_INSET + (MINI_ART_X - SL_INSET) * v / 256);
    lv_obj_set_style_opa(mini_art, (lv_opa_t)(v > 255 ? 255 : v), 0);
}
static void mini_art_gone(void)
{
    lv_obj_add_flag(mini_art, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(mini_art);              /* its pixels go with it */
}
static void mini_art_hidden(lv_anim_t *a) { (void)a; if (mini_art_album < 0) mini_art_gone(); }
/* album's cover in (when its thumbnail is on the card), or none (-1);
 * eased when the player is on screen, at once when not */
static void mini_art_show(int album, bool ease)
{
    if (album >= 0)
    {
        /* the thumbnail, copied once into memory (6.7 KB, freed with it) */
        lv_obj_t *old = lv_obj_get_child_count(mini_art) ? lv_obj_get_child(mini_art, 0) : NULL;
        if (!sl_art_apply_scaled(mini_art, album, SL_ART_ROW)) return;   /* not made yet: keep what shows */
        if (old) lv_obj_delete(old);
        lv_obj_remove_flag(mini_art, LV_OBJ_FLAG_HIDDEN);
    }
    bool was = mini_art_album >= 0, now = album >= 0;
    mini_art_album = album;
    if (was == now) return;
    lv_anim_delete(mini_art, mini_lane_anim);
    if (!ease)
    {
        mini_lane_anim(mini_art, now ? 256 : 0);
        if (!now) mini_art_gone();
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, mini_art);
    lv_anim_set_exec_cb(&a, mini_lane_anim);
    lv_anim_set_values(&a, now ? 0 : 256, now ? 256 : 0);
    lv_anim_set_duration(&a, SL_T_PAGE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (!now) lv_anim_set_completed_cb(&a, mini_art_hidden);
    lv_anim_start(&a);
}
/* a new song: its album, and its cover if the card has it */
static void mini_art_track(struct mp3entry *id3)
{
    bool shown = !lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN);
    if (strcmp(mini_art_path, id3->path))
    {
        strlcpy(mini_art_path, id3->path, sizeof mini_art_path);
        int t = sl_lib_find_path(id3->path);
        int album = t >= 0 ? sl_lib.tracks[t].album : -1;
        mini_art_want = album >= 0 && album != mini_art_album ? album : -1;
        mini_art_made = sl_art_made;
        if (album < 0 || sl_art_no_cover(album)) { mini_art_want = -1; mini_art_show(-1, shown); }
        else if (album != mini_art_album) { mini_art_show(album, shown); if (mini_art_album != album) mini_art_show(-1, shown); }
        if (mini_art_album == album) mini_art_want = -1;
    }
    else if (mini_art_want >= 0 && mini_art_made != sl_art_made)
    {
        /* thumbnails were made since: is this one among them? */
        mini_art_made = sl_art_made;
        mini_art_show(mini_art_want, shown);
        if (mini_art_album == mini_art_want || sl_art_no_cover(mini_art_want)) mini_art_want = -1;
    }
}
static void mini_update(void)
{
    if (mini_held_off()) { mini_hide(); return; }
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    if (!id3)
    {
        mini_hide();
        return;
    }
    if (!np_open)
        lv_obj_remove_flag(mini, LV_OBJ_FLAG_HIDDEN);
    char name[64];
    if (!mini_leaving)
    {
        label_if_changed(mini_title, track_title(id3, name, sizeof name));
        label_if_changed(mini_artist, track_artist(id3));
        mini_art_track(id3);
    }
    label_if_changed(lv_obj_get_child(mini_pp, 0), is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    long cs, cl;
    cue_now(id3, &cs, &cl);
    unsigned long at = visible_elapsed(id3);
    at = at > (unsigned long)cs ? at - cs : 0;
    int32_t progress = cl > 0 ? (int32_t)LV_MIN((uint64_t)MINI_PROG_W, (uint64_t)MINI_PROG_W * at / cl) : 0;
    if (lv_obj_get_width(mini_prog) != progress)
        lv_obj_set_width(mini_prog, progress);
}

static int volume_pct(void);
static int volume_snap(int v);
static void statusbar_update(void);
static const struct tm *sl_clock(void);   /* one clock for the bar and the lock screen */
#include "sloppy_lockplayer.inc"

/* status bar */
static lv_obj_t *sb, *sb_vol, *sb_vol_n, *sb_clock, *sb_batt, *sb_bolt, *sb_radio, *sb_bt;
#define SB_LOWBAT_INK 0xffc21a                /* Low Battery Mode: the battery in amber */
#define SB_LOWBAT_INK_DEEP 0x9a5b00           /* the same over a light bar: #ffc21a read 1.6:1 on Light, this 4.9:1 */
static bool sb_bt_linked(void);
static const char *sb_bt_codec(void);
static uint32_t sb_ink = 0xffffff;          /* the bar's ink, for the codec's tint */
/* Low Battery Mode's amber for the bar's ink: deep where the ink is dark (a light bar) */
static uint32_t sb_lowbat_ink(uint32_t ink) { return ((ink >> 16 & 0xff) + (ink >> 8 & 0xff) + (ink & 0xff)) < 384 ? SB_LOWBAT_INK_DEEP : SB_LOWBAT_INK; }
/* The Bluetooth codec as its glyph's colour (gold LDAC, violet aptX HD and Adaptive, blue aptX, teal
 * AAC, SBC the bar's ink), a light tone over dark ground and a deep one over light; the codec list too. */
static bool sb_has(const char *s, const char *w)
{
    for (size_t n = strlen(w); s && *s; s++) if (!strncasecmp(s, w, n)) return true;
    return false;
}
static uint32_t bt_codec_tint(const char *codec, bool on_light)
{
    if (sb_has(codec, "ldac")) return on_light ? 0x8f6200 : 0xf2bd4b;
    if (sb_has(codec, "aptx") && (sb_has(codec, "hd") || sb_has(codec, "adaptive"))) return on_light ? 0x6a43c4 : 0xb9a0ff;
    if (sb_has(codec, "aptx")) return on_light ? 0x1b62bf : 0x7fbaff;
    if (sb_has(codec, "aac")) return on_light ? 0x0a7a6f : 0x62d8ca;
    return 0;
}
/* the glyph's colour: its codec's, or the ink */
static uint32_t sb_bt_ink(void)
{
    uint32_t t = bt_codec_tint(sb_bt_codec(), lv_color_luminance(lv_color_hex(sb_ink)) < 128);
    return t ? t : sb_ink;
}
static void sb_set_ink(uint32_t c)
{
    sb_ink = c;
    lv_obj_set_style_text_color(sb_vol, lv_color_hex(global_status.sloppy_volume_on_bt == 1 ? sb_bt_ink() : c), 0);
    lv_obj_set_style_text_color(sb_vol_n, lv_color_hex(c), 0);
    lv_obj_set_style_text_color(sb_clock, lv_color_hex(c), 0);
    lv_obj_set_style_text_color(sb_batt, lv_color_hex(sl_lowbat() ? sb_lowbat_ink(c) : c), 0);
    lv_obj_set_style_text_color(sb_radio, lv_color_hex(c), 0);
    lv_obj_set_style_text_color(sb_bt, lv_color_hex(sb_bt_ink()), 0);
}
/* On home the status bar sits on the wallpaper: the photos are all dark,
 * so it is white there even in the light theme, until a page covers home. */
static void statusbar_retheme(void)
{
    if (!sb) return;
    sb_on_wall = home_shown() && wallpaper_dark(wallpaper_id(false));
    uint32_t c = sb_on_wall || (np_open && np_status_on()) ? 0xffffff : C_TEXT;   /* over Now Playing's cover: white */
    /* a page with its own dark stage in the light theme (the games, the
     * quiz) or its own light one in a dark theme: ink for what is under it */
    if (np_open && np_status_on()) {}
    else if (!sb_on_wall && npages > 1 && pages[npages - 1] == sb_ink_page) c = sb_ink_color;   /* it chose its own */
    else if (!sb_on_wall && npages > 1 && lv_obj_get_style_bg_opa(pages[npages - 1], LV_PART_MAIN) >= LV_OPA_50)
        c = lv_color_luminance(lv_obj_get_style_bg_color(pages[npages - 1], LV_PART_MAIN)) < 128 ? 0xffffff : 0x182735;
    sb_set_ink(c);
}
/* a light page (Flip a Coin) darkens the status bar until it is deleted */
static void statusbar_ink(uint32_t color)
{
    if (!sb) return;
    sb_ink_color = color;
    sb_ink_pending = true;
    sb_on_wall = false;
    sb_set_ink(color);
}
static void statusbar_show(bool on)
{
    if (on) lv_obj_remove_flag(sb, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(sb, LV_OBJ_FLAG_HIDDEN);
}
/* 0 % is the mute stop; 1-100 % travels the whole -74..0 dB range, so 1 %
 * is about -73 dB (below the noise of anything being played) and 100 % is
 * the same 0 dB ceiling the old curve had.  The old "top 45 %" curve put
 * 1 % at -33 dB: audible on sensitive IEMs.
 *
 * The M6 attenuator has 75 steps, so a few neighbouring slider positions
 * share a level; sloppy_volume.h states and tests what round-trip means on
 * a grid that fine. */
#include "sloppy_volume.h"
static int volume_pct(void)
{
    return sl_vol_pct(global_status.volume, sound_min(SOUND_VOLUME),
                      sound_max(SOUND_VOLUME), sound_steps(SOUND_VOLUME));
}
static int volume_snap(int v)
{
    return sl_vol_snap(v, sound_min(SOUND_VOLUME), sound_max(SOUND_VOLUME),
                       sound_steps(SOUND_VOLUME));
}
static int volume_from_pct(int pct)
{
    return sl_vol_from_pct(pct, sound_min(SOUND_VOLUME),
                           sound_max(SOUND_VOLUME), sound_steps(SOUND_VOLUME));
}
static void statusbar_build(void)
{
    sb = box(lv_layer_top());
    lv_obj_set_size(sb, W, SB_H);
    sb_vol = text(sb, "", &ss_semibold_21, 0xffffff);   /* the output's glyph */
    lv_obj_align(sb_vol, LV_ALIGN_LEFT_MID, 16, 0);
    sb_vol_n = text(sb, "", &ss_semibold_21, 0xffffff);   /* and its level, a space after it */
    sb_clock = text(sb, "", &ss_semibold_21, 0xffffff);
    sb_batt = text(sb, "", &ss_semibold_21, 0xffffff);
    sb_radio = text(sb, "", &ss_semibold_21, 0xffffff);   /* play state and Wi-Fi, while connected */
    sb_bt = text(sb, LV_SYMBOL_BLUETOOTH, &ss_semibold_21, 0xffffff);   /* Bluetooth, in its codec's colour */
    lv_obj_add_flag(sb_bt, LV_OBJ_FLAG_HIDDEN);
    /* charging: a lime bolt struck across the battery, on a dark stroke so
     * it reads over the battery's white fill */
    static const lv_point_precise_t bolt[] = { { 8, 1 }, { 3, 8 }, { 9, 8 }, { 4, 15 } };
    sb_bolt = box(sb);
    lv_obj_set_size(sb_bolt, 12, 16);
    lv_obj_add_flag(sb_bolt, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *l = lv_line_create(sb_bolt);
        lv_line_set_points(l, bolt, 4);
        lv_obj_set_style_line_width(l, k ? 2 : 5, 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        lv_obj_set_style_line_color(l, lv_color_hex(k ? 0x7cff4f : 0x0b0d10), 0);
    }
}
/* the time as Language and time says: 24 hour, or 12 hour */
static void clock_text(char *b, int n, const struct tm *tm)
{
    if (global_settings.timeformat)
        snprintf(b, n, "%d:%02d", tm->tm_hour % 12 ? tm->tm_hour % 12 : 12, tm->tm_min);
    else
        snprintf(b, n, "%02d:%02d", tm->tm_hour, tm->tm_min);
}
#include "sloppy_tape.inc"
#include "sloppy_board.inc"
static bool np_covered(void)
{
    return (tape && !lv_obj_has_flag(tape, LV_OBJ_FLAG_HIDDEN)) || (bd && !lv_obj_has_flag(bd, LV_OBJ_FLAG_HIDDEN));
}
/* Where the clock sits (Customization > Status bar): after the
 * volume, in the middle, or at the far right with the battery before it.
 * The rest of the bar keeps its order around them. */
static int sb_clock_pos(void) { int c = global_settings.sloppy_clock_pos; return c >= 0 && c <= 2 ? c : 0; }
static void sb_place(void)
{
    int c = sb_clock_pos();
    /* only on a change: a style set again redraws the bar */
    static int placed = -1;
    static int32_t placed_w;
    const char *ct = lv_label_get_text(sb_clock), *bt = lv_label_get_text(sb_batt);
    /* at the right, the battery hangs off the clock: either's width moves it */
    int32_t w = c == 2 ? lv_text_get_width(ct, strlen(ct), &ss_semibold_21, 0) * 1000 +
                         lv_text_get_width(bt, strlen(bt), &ss_semibold_21, 0) : 0;
    if (c == placed && w == placed_w) return;
    placed = c;
    placed_w = w;
    if (c == 0) lv_obj_align(sb_clock, LV_ALIGN_LEFT_MID, 96, 0);
    else if (c == 1) lv_obj_align(sb_clock, LV_ALIGN_CENTER, 0, 0);
    else lv_obj_align(sb_clock, LV_ALIGN_RIGHT_MID, -16, 0);
    if (c == 2)
    {
        lv_obj_update_layout(sb);
        lv_obj_align_to(sb_batt, sb_clock, LV_ALIGN_OUT_LEFT_MID, -12, 0);
    }
    else lv_obj_align(sb_batt, LV_ALIGN_RIGHT_MID, -16, 0);
}
static const struct tm *sl_clock(void)
{
    static struct tm base;
    static uint32_t base_ms, next_ms;
    static bool started;
    uint32_t now = sl_ms();
    if (!started || (int32_t)(now - next_ms) >= 0)
    {
        base = *get_time();
        base_ms = now;
        next_ms = now + 60000;
        started = true;
        return &base;
    }
    /* between reads the clock advances on the tick counter, not frozen */
    static struct tm shown;
    shown = base;
    time_t t = mktime(&shown);
    if (t == (time_t)-1) return &base;
    t += (time_t)((now - base_ms) / 1000);
    struct tm *moved = localtime(&t);
    if (moved) shown = *moved;
    return &shown;
}
static void statusbar_update(void)
{
    char b[32];
    /* the level is Bluetooth's own while headphones play (see sloppy_bluetooth.inc) */
    int out = global_status.sloppy_volume_on_bt;
    const lv_font_t *sf = &ss_semibold_21;
    int32_t space = lv_text_get_width(" ", 1, sf, 0);
    label_if_changed(sb_vol, out >= 2 ? LV_SYMBOL_USB : out ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_VOLUME_MAX);
    snprintf(b, sizeof b, "%d", volume_pct());
    label_if_changed(sb_vol_n, b);
    const char *vt = lv_label_get_text(sb_vol);
    lv_obj_align(sb_vol_n, LV_ALIGN_LEFT_MID, 16 + lv_text_get_width(vt, strlen(vt), sf, 0) + space, 0);
    clock_text(b, sizeof b, sl_clock());
    label_if_changed(sb_clock, b);
    int level = battery_level();
    const char *icon = level > 80 ? LV_SYMBOL_BATTERY_FULL : level > 55 ? LV_SYMBOL_BATTERY_3 :
                       level > 30 ? LV_SYMBOL_BATTERY_2 : level > 10 ? LV_SYMBOL_BATTERY_1 :
                       LV_SYMBOL_BATTERY_EMPTY;
    if (global_settings.battery_display) snprintf(b, sizeof b, "%d%% %s", level, icon);
    else strlcpy(b, icon, sizeof b);
    label_if_changed(sb_batt, b);
    sb_place();
    {   /* Low Battery Mode: the battery in amber */
        uint32_t bc = sl_lowbat() ? sb_lowbat_ink(sb_ink) : sb_ink;
        if (!lv_color_eq(lv_obj_get_style_text_color(sb_batt, 0), lv_color_hex(bc))) lv_obj_set_style_text_color(sb_batt, lv_color_hex(bc), 0);
    }
    /* what the player is linked to, left of the battery; Bluetooth only when
     * the volume beside the clock is not already saying so */
    bool bt = sb_bt_linked() && global_status.sloppy_volume_on_bt != 1;
    /* and whether a song or ambient noise plays or waits, first */
    const char *pp = nw_active ? LV_SYMBOL_PLAY : !audio_current_track() ? "" : is_playing() ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE;
    snprintf(b, sizeof b, "%s%s%s", pp, pp[0] && (wf_online() || bt) ? "  " : "", wf_online() ? LV_SYMBOL_WIFI : "");
    if (strcmp(lv_label_get_text(sb_radio), b))
    {
        lv_label_set_text(sb_radio, b);
        lv_obj_update_layout(sb);
    }
    hidden_if_changed(sb_bt, !bt);
    /* the codec may change under the same glyph */
    uint32_t bi = sb_bt_ink();
    if (!lv_color_eq(lv_obj_get_style_text_color(sb_bt, 0), lv_color_hex(bi))) lv_obj_set_style_text_color(sb_bt, lv_color_hex(bi), 0);
    uint32_t vi = out == 1 ? bi : sb_ink;
    if (!lv_color_eq(lv_obj_get_style_text_color(sb_vol, 0), lv_color_hex(vi))) lv_obj_set_style_text_color(sb_vol, lv_color_hex(vi), 0);
    if (bt)
    {
        lv_obj_align_to(sb_bt, sb_batt, LV_ALIGN_OUT_LEFT_MID, -10, 0);
        lv_obj_align_to(sb_radio, sb_bt, LV_ALIGN_OUT_LEFT_MID, wf_online() ? -space : 0, 0);
    }
    else lv_obj_align_to(sb_radio, sb_batt, LV_ALIGN_OUT_LEFT_MID, -10, 0);
#if CONFIG_CHARGING
    bool charging = charger_inserted();
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    if (charging && !m6_power_charge_enabled())
        charging = false;
#endif
#else
    bool charging = false;
#endif
    if (charging)
    {
        /* over the middle of the battery glyph, the label's last character */
        const lv_font_t *f = lv_obj_get_style_text_font(sb_batt, 0);
        int32_t gw = lv_text_get_width(icon, strlen(icon), f, 0);
        lv_obj_update_layout(sb);
        lv_obj_align_to(sb_bolt, sb_batt, LV_ALIGN_RIGHT_MID, -(gw - 12) / 2 - 2, 0);
    }
    hidden_if_changed(sb_bolt, !charging);
}
#include "sloppy_devhud.inc"

/* library UI */
static void album_open_cb(lv_event_t *e);

/* All songs: user data is the position in songs_by_title */
static void song_all_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= sl_lib.n_tracks) return;
    if (play_list(sl_lib.songs_by_title, sl_lib.n_tracks, idx, false)) np_show_auto();
}
/* Album rows: user data is album << 16 | position, both non-negative */
static void song_album_cb(lv_event_t *e)
{
    uintptr_t v = (uintptr_t)lv_event_get_user_data(e);
    int a = (int)(v >> 16), idx = (int)(v & 0xffff);
    if (a < 0 || a >= sl_lib.n_albums || idx >= sl_lib.albums[a].n_tracks) return;
    if (play_album(a, idx, false)) np_show_auto();
}

/* Labels are laid out before the row knows its width (the A-Z rail narrows it): size them once it does,
 * so a title ends before the dots. Lead is from the leading edge (the number, at 0, keeps its width). */
static void song_row_sized(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_target(e);
    for (uint32_t i = 0; i < lv_obj_get_child_count(r); i++)
    {
        lv_obj_t *l = lv_obj_get_child(r, i);
        int lead = LV_ABS(lv_obj_get_style_x(l, 0));
        int w = lv_obj_get_width(r) - lead - SL_ROW_END;
        if (lv_obj_check_type(l, &lv_label_class) && lead >= SL_ROW_NUM_X && lv_obj_get_style_width(l, 0) != w)
            lv_obj_set_width(l, w);
    }
}
/* The song playing, in any list it is in: its title in the accent and
 * three bars rising and falling where its number or cover was. */
static void now_bar_h(void *o, int32_t v) { lv_obj_set_height(o, v); }
/* the bars move as long as their row lives: no reason for the cover maker
 * to wait, so they are left out of anims_moving() */
static int ambient_anims;
static void ambient_gone(lv_anim_t *a) { (void)a; if (ambient_anims > 0) ambient_anims--; }
static bool anims_moving(void) { return (int)lv_anim_count_running() > ambient_anims; }
static lv_obj_t *now_bars(lv_obj_t *parent, uint32_t ink)
{
    lv_obj_t *b = box(parent);
    lv_obj_set_size(b, 3 * 5 + 2 * 3, 20);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    bool moving = is_playing();
    static const uint16_t ms[] = { 420, 330, 510 };
    static const uint8_t still[] = { 12, 20, 8 };
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *bar = box(b);
        lv_obj_set_size(bar, 5, still[i]);
        lv_obj_set_style_radius(bar, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(ink), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, i * 8, 0);
        if (!moving) continue;            /* paused: the bars hold still */
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, bar);
        lv_anim_set_values(&a, 4, 20);
        lv_anim_set_duration(&a, ms[i]);
        lv_anim_set_playback_duration(&a, ms[i]);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, now_bar_h);
        lv_anim_set_deleted_cb(&a, ambient_gone);
        if (lv_anim_start(&a)) ambient_anims++;
    }
    return b;
}
/* "  ·  FLAC": a lossless song's own format, by its file */
static void lossless_badge(char *b, size_t n, const char *path)
{
    const char *ext = strrchr(path, '.'), *name = NULL;
    if (!ext) return;
    static const char *const map[][2] = { { ".flac", "FLAC" }, { ".wav", "WAV" }, { ".aiff", "AIFF" }, { ".aif", "AIFF" },
                                          { ".ape", "APE" }, { ".wv", "WavPack" }, { ".dsf", "DSD" }, { ".dff", "DSD" } };
    for (unsigned i = 0; i < sizeof map / sizeof map[0] && !name; i++)
        if (!strcasecmp(ext, map[i][0])) name = map[i][1];
    if (!name) return;
    strlcat(b, "  \xc2\xb7  ", n);
    strlcat(b, name, n);
}
/* A line of a row: LVGL measures the words again at each style that can move them, ten times a line. Styled
 * with that held, they are measured once. */
static lv_obj_t *song_line(lv_obj_t *r, const char *s, const lv_font_t *f, uint32_t color, int x, int y, int w, int h)
{
    lv_obj_t *l = lv_label_create(r);
    const char *t = sl_tr(s);
    lv_obj_enable_style_refresh(false);
    lv_obj_set_style_base_dir(l, sl_ui_rtl() && t != s ? LV_BASE_DIR_RTL : LV_BASE_DIR_AUTO, 0);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color == 0xffffff ? C_TEXT : color), 0);
    /* every title and artist starts by the cover, whatever its script, in either direction of
     * interface (sl_place from the right); the words still read their own way */
    sl_place(l, x, y);
    if (!sl_ui_rtl()) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_size(l, w, h);
    lv_obj_enable_style_refresh(true);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_label_set_text(l, t);
    lv_obj_refresh_style(l, LV_PART_MAIN, LV_STYLE_PROP_ANY);
    return l;
}
static lv_obj_t *song_row(lv_obj_t *parent, int track, const char *left, intptr_t ud)
{
    const struct sl_track *t = &sl_lib.tracks[track];
    bool now = track == np_love_track;
    lv_obj_t *r = box(parent);
    lv_obj_add_style(r, &st_row, 0);
    lv_obj_add_style(r, &st_row_pr, LV_STATE_PRESSED);
    lv_obj_set_size(r, lv_pct(100), SL_ROW_H);
    bool marked = now && sl_comic() == 3;   /* Highlighter: the playing song marked in yellow */
    if (marked) lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    if (left)
    {
        if (now) sl_align(now_bars(r, marked ? C_TEXT : C_ACCENT), LV_ALIGN_LEFT_MID, 10, 0);
        else
        {
            lv_obj_t *n = text(r, left, &ss_regular_18, C_DIM);
            lv_obj_set_width(n, 40);
            lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
            sl_align(n, LV_ALIGN_LEFT_MID, 0, 0);
        }
    }
    else
    {
        /* Hebrew and Arabic: the row mirrored, the cover at the right */
        lv_obj_t *c = cover(r, t->album, SL_ART_ROW, false);
        sl_align(c, LV_ALIGN_LEFT_MID, SL_ROW_ART_X, 0);
        if (now)
        {
            /* the cover dimmed under the bars */
            lv_obj_t *dim = box(r);
            lv_obj_set_size(dim, SL_ART_ROW, SL_ART_ROW);
            sl_align(dim, LV_ALIGN_LEFT_MID, SL_ROW_ART_X, 0);
            lv_obj_set_style_radius(dim, lv_obj_get_style_radius(c, 0), 0);
            lv_obj_set_style_bg_color(dim, lv_color_black(), 0);
            lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);
            lv_obj_remove_flag(dim, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_center(now_bars(dim, 0xffffff));
        }
    }
    /* the two lines stacked by their fonts' heights, so the bigger text
     * sizes still fit the row's height */
    int lh1 = lv_font_get_line_height(&ss_semibold_23), lh2 = lv_font_get_line_height(&ss_regular_18);
    int ty = (SL_ROW_H - lh1 - lh2) / 2;
    if (ty < 0) ty = 0;
    /* the width song_row_sized keeps once the row has its own */
    int lead = left ? SL_ROW_NUM_X : SL_ROW_TXT_X, rw = lv_obj_get_content_width(parent);
    int tw = (rw > W / 2 ? rw : W - 2 * SL_GUTTER) - lead - SL_ROW_END;
    song_line(r, t->title, &ss_semibold_23, marked ? C_TEXT : now ? C_ACCENT_TXT : 0xffffff, lead, ty, tw, lh1);   /* the accent as words */
    char b[160];
    if (left)
    {
        /* a compilation's song (or a guest's) says whose it is, before its length */
        int n = 0;
        if (t->artist && strcasecmp(t->artist, sl_lib.albums[t->album].artist))
            n = snprintf(b, sizeof b, "%s  \xc2\xb7  ", t->artist);
        fmt_time(b + LV_MIN(n, (int)sizeof b - 1), sizeof b - LV_MIN(n, (int)sizeof b - 1), t->len);
        if (t->lossless) lossless_badge(b, sizeof b, t->file);   /* by its name's extension */
    }
    else
    {
        strlcpy(b, sl_track_artist(track), sizeof b);
        if (t->lossless) lossless_badge(b, sizeof b, t->file);   /* by its name's extension */
    }
    song_line(r, b, &ss_regular_18, C_SUB, lead, ty + lh1, tw, lh2);
    lv_obj_add_event_cb(r, song_row_sized, LV_EVENT_SIZE_CHANGED, NULL);
    lv_obj_add_event_cb(r, sel_tap_cb, LV_EVENT_CLICKED, NULL);   /* first: picking a song is not playing it */
    on_click(r, left ? song_album_cb : song_all_cb, (void *)ud);
    lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_user_data(r, (void *)(intptr_t)track);
    lv_obj_add_event_cb(r, row_long_cb, LV_EVENT_LONG_PRESSED, NULL);
    sw_attach(r, track);    /* swipe left to queue, right to add to a playlist */
    if (sel_picking(parent)) sel_mark(r, track);   /* picking songs: a mark where the dots were */
    else
    {
        lv_obj_t *more = icon_btn(r, NULL, SL_ROW_MORE_W, kebab_cb, (void *)(intptr_t)track);   /* three dots: more */
        sl_align(more, LV_ALIGN_RIGHT_MID, -SL_ROW_MORE_IN, 0);
    }
    return r;
}

/* Keep long song lists bounded: only visible rows and a small overscan
 * are instantiated. Covers/events are released as rows leave the pool. */
struct song_list_view {
    lv_obj_t *body, *host, *rows[14];
    const int *tracks;
    int *owned;              /* SL_LIST_CUSTOM: the list, freed with the view */
    int count, album, indexes[14];
    int *heads;              /* an album of discs: the disc headings above each row, counted; else NULL */
    bool binding;
    lv_timer_t *rest;        /* rows past the screen still to be made */
};
#define SL_DISC_H 48
/* where row k sits, below the disc headings before it */
static int song_row_y(const struct song_list_view *v, int k) { return k * SL_ROW_PITCH + (v->heads ? v->heads[k] * SL_DISC_H : 0); }
/* album value for a list of any songs (smart playlists, search results):
 * rows look like All songs, and a tap plays this list from that row */
#define SL_LIST_CUSTOM (-2)
static void song_custom_cb(lv_event_t *e)
{
    struct song_list_view *v = lv_event_get_user_data(e);
    int k = lv_obj_get_y(lv_event_get_current_target(e)) / SL_ROW_PITCH;
    if (k < 0 || k >= v->count) return;
    if (play_list(v->tracks, v->count, k, false)) np_show_auto();
}
static void song_list_rest(lv_timer_t *t);
/* The rows in view at once; those past the screen one at a time, the rest by the timer: fourteen in
 * one go held the page as it opened, and every jump along the letters, for over 100 ms on the R1. */
static void song_list_bind(struct song_list_view *v)
{
    if (v->binding) return;
    v->binding = true;
    int ahead = 1;
    bool owed = false;
    int y = lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host);
    int first = y / SL_ROW_PITCH;
    while (first > 0 && song_row_y(v, first) > y) first--;
    first -= 2;
    if (first < 0) first = 0;
    if (first > v->count - 14) first = v->count > 14 ? v->count - 14 : 0;
    for (int k = first; k < v->count && k < first + 14; k++)
    {
        int slot = k % 14;
        if (v->indexes[slot] == k) continue;
        int top = song_row_y(v, k);
        if ((top + SL_ROW_PITCH <= y || top >= y + lv_obj_get_height(v->body)) && ahead-- <= 0) { owed = true; continue; }
        if (v->rows[slot]) lv_obj_delete(v->rows[slot]);
        char number[16];
        int track = v->tracks[k];
        snprintf(number, sizeof number, "%d", sl_lib.tracks[track].num > 0 ? sl_lib.tracks[track].num : k + 1);
        intptr_t data = v->album < 0 ? k : (intptr_t)(((uintptr_t)v->album << 16) | (unsigned)k);
        v->rows[slot] = song_row(v->host, track, v->album < 0 ? NULL : number, data);
        lv_obj_set_pos(v->rows[slot], 0, song_row_y(v, k));
        if (v->album == SL_LIST_CUSTOM)
        {
            lv_obj_remove_event_cb(v->rows[slot], song_all_cb);
            lv_obj_add_event_cb(v->rows[slot], song_custom_cb, LV_EVENT_CLICKED, v);
        }
        v->indexes[slot] = k;
    }
    if (owed && !v->rest) v->rest = lv_timer_create(song_list_rest, 20, v);
    else if (!owed && v->rest) { lv_timer_delete(v->rest); v->rest = NULL; }
    v->binding = false;
}
static void song_list_rest(lv_timer_t *t)
{
    if (!touch_down_since && !anims_moving()) song_list_bind(lv_timer_get_user_data(t));   /* not while the page slides in */
}
static void song_list_scroll(lv_event_t *e) { song_list_bind(lv_event_get_user_data(e)); }
/* the lists on screen, so a new song can be marked in them */
static struct song_list_view *song_views[8];
static void song_lists_mark(int was, int now)
{
    for (int i = 0; i < 8; i++)
    {
        struct song_list_view *v = song_views[i];
        if (!v) continue;
        bool any = false;
        for (int slot = 0; slot < 14; slot++)
        {
            int k = v->indexes[slot];
            if (k < 0 || !v->rows[slot] || (v->tracks[k] != was && v->tracks[k] != now)) continue;
            lv_obj_delete(v->rows[slot]);
            v->rows[slot] = NULL;
            v->indexes[slot] = -1;
            any = true;
        }
        if (any) song_list_bind(v);
    }
}
static void song_list_delete(lv_event_t *e)
{
    struct song_list_view *v = lv_event_get_user_data(e);
    for (int i = 0; i < 8; i++) if (song_views[i] == v) song_views[i] = NULL;
    lv_obj_remove_event_cb_with_user_data(v->body, song_list_scroll, v);
    if (v->rest) lv_timer_delete(v->rest);
    sel_forget(v);
    free(v->owned);
    free(v->heads);
    free(v);
}
static struct song_list_view *song_list(lv_obj_t *body, const int *tracks, int count, int album)
{
    if (count <= 0) return NULL;
    struct song_list_view *v = calloc(1, sizeof(*v));
    if (!v) { toast_warn("Not enough memory to show songs"); return NULL; }
    v->body = body; v->tracks = tracks; v->count = count; v->album = album;
    for (int i = 0; i < 14; i++) v->indexes[i] = -1;
    v->host = box(body);
    lv_obj_set_user_data(v->host, v);    /* a row finds its list (selecting songs) */
    /* an album on more than one disc: "Disc 2" over the first song of each */
    int discs = 0;
    for (int k = 1; album >= 0 && k < count; k++)
        if (sl_lib.tracks[tracks[k]].disc != sl_lib.tracks[tracks[k - 1]].disc) discs++;
    if (discs && (v->heads = malloc((size_t)count * sizeof *v->heads)))
        for (int k = 0, h = 0; k < count; k++)
        {
            if (!k || sl_lib.tracks[tracks[k]].disc != sl_lib.tracks[tracks[k - 1]].disc)
            {
                v->heads[k] = ++h;
                char b[24];
                int d = sl_lib.tracks[tracks[k]].disc;
                if (d > 0) snprintf(b, sizeof b, "%s %d", sl_tr("DISC"), d); else strlcpy(b, sl_tr("OTHER SONGS"), sizeof b);
                lv_obj_t *l = text(v->host, b, &ss_semibold_18, C_SUB);
                lv_obj_set_pos(l, 6, song_row_y(v, k) - SL_DISC_H + 16);
            }
            else v->heads[k] = h;
        }
    lv_obj_set_size(v->host, lv_pct(100), count * SL_ROW_PITCH + (v->heads ? v->heads[count - 1] * SL_DISC_H : 0));
    lv_obj_add_event_cb(v->host, song_list_delete, LV_EVENT_DELETE, v);
    lv_obj_add_event_cb(body, song_list_scroll, LV_EVENT_SCROLL, v);
    for (int i = 0; i < 8; i++) if (!song_views[i]) { song_views[i] = v; break; }
    lv_obj_update_layout(body);
    lv_obj_send_event(body, LV_EVENT_SCROLL, NULL);
    return v;
}

static void pill_cb(lv_event_t *e)
{
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    int album = v >> 1;
    if (play_album(album, 0, v & 1)) np_show_auto();
}
static lv_obj_t *pill(lv_obj_t *parent, const char *label, bool primary, intptr_t ud)
{
    lv_obj_t *b = box(parent);
    lv_obj_set_height(b, 56);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, SL_R_PILL, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? C_ACCENT : C_CARD), 0);
    /* pressed: the accent a shade deeper, whatever the accent is */
    lv_obj_set_style_bg_color(b, primary ? lv_color_darken(lv_color_hex(C_ACCENT), 50) : lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    press_motion(b);
    if (!primary) hairline(b);
    lv_obj_center(text(b, label, &ss_semibold_21, primary ? sl_accent_ink() : 0xffffff));
    on_click(b, pill_cb, (void *)ud);
    return b;
}

/* An album's quality by its first song: Lossy, CD (16 bits, 48 kHz at most), Hi-Res past either, DSD,
 * or Lossless when unsaid. Read once from the first 36 bytes (FLAC STREAMINFO, WAV fmt, WavPack flags). */
enum { AQ_UNREAD, AQ_LOSSY, AQ_CD, AQ_HIRES, AQ_DSD, AQ_LOSSLESS };
static uint8_t *album_q;
static const struct sl_album *album_q_lib;
static int album_q_n;
static int album_quality(int a)
{
    if (album_q_lib != sl_lib.albums || album_q_n != sl_lib.n_albums)
    {
        free(album_q);
        album_q = calloc(sl_lib.n_albums ? sl_lib.n_albums : 1, 1);
        album_q_lib = sl_lib.albums;
        album_q_n = sl_lib.n_albums;
    }
    if (!album_q || a < 0 || a >= sl_lib.n_albums || !sl_lib.albums[a].n_tracks) return AQ_UNREAD;
    if (album_q[a]) return album_q[a];
    const struct sl_track *t = &sl_lib.tracks[sl_lib.albums[a].tracks[0]];
    const char *ext = t->file ? strrchr(t->file, '.') : NULL;
    int q = AQ_LOSSLESS;
    if (ext && (!strcasecmp(ext, ".dsf") || !strcasecmp(ext, ".dff"))) q = AQ_DSD;
    else if (!t->lossless) q = AQ_LOSSY;
    else
    {
        unsigned char h[36];
        unsigned long rate = 0;
        char path[MAX_PATH];
        int bits = 0, fd = open(sl_track_path(sl_lib.albums[a].tracks[0], path, sizeof path), O_RDONLY);
        if (fd >= 0)
        {
            if (read(fd, h, sizeof h) == (ssize_t)sizeof h)
            {
                if (!memcmp(h, "fLaC", 4) && (h[4] & 0x7f) == 0)
                {
                    rate = (unsigned long)h[18] << 12 | h[19] << 4 | h[20] >> 4;
                    bits = ((h[20] & 1) << 4 | h[21] >> 4) + 1;
                }
                else if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVEfmt ", 8))
                {
                    rate = h[24] | h[25] << 8 | (unsigned long)h[26] << 16;
                    bits = h[34] | h[35] << 8;
                }
                else if (!memcmp(h, "wvpk", 4) && (h[27] & 0x80))
                    q = AQ_DSD;   /* WavPack's DSD flag */
            }
            close(fd);
        }
        if (rate && bits) q = rate > 48000 || bits > 16 ? AQ_HIRES : AQ_CD;
    }
    return album_q[a] = (uint8_t)q;
}
static void pl_open_many(const int *tracks, int n);
static void album_add_cb(lv_event_t *e)
{
    int a = (int)(intptr_t)lv_event_get_user_data(e);
    if (a >= 0 && a < sl_lib.n_albums) pl_open_many(sl_lib.albums[a].tracks, sl_lib.albums[a].n_tracks);
}
/* the quality as a small tag in the cover's top corner (Library options) */
static lv_timer_t *badge_settle_timer;
static bool badge_deferred;
static bool album_scrolling;
static void album_virtual_rebind(void);
static void badge_settle_cb(lv_timer_t *t)
{
    if (!badge_deferred) { lv_timer_pause(t); return; }
    if (g_state != G_IDLE || anims_moving()) return;
    badge_deferred = false;
    lv_timer_pause(t);
    album_virtual_rebind();
}
static int album_quality_fast(int a)
{
    if (album_q_lib == sl_lib.albums && album_q_n == sl_lib.n_albums && album_q &&
        a >= 0 && a < sl_lib.n_albums && album_q[a])
        return album_q[a];
    if (a < 0 || a >= sl_lib.n_albums || !sl_lib.albums[a].n_tracks) return AQ_UNREAD;
    const struct sl_track *t = &sl_lib.tracks[sl_lib.albums[a].tracks[0]];
    const char *ext = t->file ? strrchr(t->file, '.') : NULL;
    if (ext && (!strcasecmp(ext, ".dsf") || !strcasecmp(ext, ".dff"))) return AQ_DSD;
    if (!t->lossless) return AQ_LOSSY;
    return AQ_UNREAD;   /* would open and read the audio header */
}
static void album_badge(lv_obj_t *art, int a)
{
    if (!global_settings.sloppy_album_badges) return;
    static const char *const names[] = { NULL, "Lossy", "CD", "Hi-Res", "DSD", "Lossless" };
    int q;
    if (album_scrolling && (g_state != G_IDLE || anims_moving()))
    {
        q = album_quality_fast(a);
        if (q == AQ_UNREAD)
        {
            badge_deferred = true;
            if (!badge_settle_timer) badge_settle_timer = lv_timer_create(badge_settle_cb, 140, NULL);
            else { lv_timer_reset(badge_settle_timer); lv_timer_resume(badge_settle_timer); }
            return;
        }
    }
    else
        q = album_quality(a);
    if (!names[q]) return;
    lv_obj_t *b = box(art);
    lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(b, sl_zune() ? 0 : SL_R_XS, 0);
    lv_obj_set_style_bg_color(b, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(b, 150, 0);
    lv_obj_set_style_pad_hor(b, 7, 0);
    lv_obj_set_style_pad_ver(b, 1, 0);
    lv_obj_t *l = text_light(b, names[q], &ss_semibold_18);
    lv_obj_set_style_text_color(l, lv_color_hex(q == AQ_HIRES ? 0xffd479 : 0xffffff), 0);   /* Hi-Res in gold */
    /* inside the cover whatever the word and size: a long one ends in an ellipsis */
    int room = lv_obj_get_style_width(art, 0) - 16 - 14;
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(l), &ss_semibold_18, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > room)
    {
        lv_obj_set_size(l, room, lv_font_get_line_height(&ss_semibold_18));
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, 8, 8);
}

/* Big cover: the thumbnail scaled up at once, then the cover itself as
 * the cover thread makes it (a timer asks a few times a second); its
 * pixels go with the page */
struct album_big { lv_obj_t *box; int album; lv_timer_t *timer; lv_image_dsc_t dsc; uint16_t *px; int tries; };
static void album_big_deleted(lv_event_t *e)
{
    struct album_big *ab = lv_event_get_user_data(e);
    if (ab->timer) lv_timer_delete(ab->timer);
    if (ab->px) { lv_image_cache_drop(&ab->dsc); free(ab->px); }
    free(ab);
}
static void album_big_fade(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void album_big_poll(lv_timer_t *t)
{
    struct album_big *ab = lv_timer_get_user_data(t);
    uint16_t *px;
    int w, h, got = sl_art_big_poll(ab->album, &px, &w, &h);
    if (got == 0 && ++ab->tries < 120) return;           /* still making it, for up to 30 s */
    lv_timer_delete(t);
    ab->timer = NULL;
    if (got != 1) return;                                 /* the scaled thumbnail stays */
    ab->px = px;
    memset(&ab->dsc, 0, sizeof ab->dsc);
    ab->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    ab->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    ab->dsc.header.w = w;
    ab->dsc.header.h = h;
    ab->dsc.header.stride = w * 2;
    ab->dsc.data = (const uint8_t *)px;
    ab->dsc.data_size = (uint32_t)w * h * 2;
    /* in place of what was there: the thumbnail it replaces goes, so the two
     * do not stack with the small one showing through */
    for (uint32_t i = 0; i < lv_obj_get_child_count(ab->box); i++)
        if (lv_obj_check_type(lv_obj_get_child(ab->box, i), &lv_image_class))
        { lv_obj_delete(lv_obj_get_child(ab->box, i)); i--; }
    lv_obj_t *img = lv_image_create(ab->box);
    lv_image_set_src(img, &ab->dsc);
    lv_obj_center(img);
    lv_obj_add_flag(img, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_radius(img, lv_obj_get_style_radius(ab->box, 0), 0);
    lv_obj_set_style_clip_corner(img, true, 0);
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, img);
    lv_anim_set_values(&an, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&an, SL_T_SLOW);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&an, album_big_fade);
    lv_anim_start(&an);
}
/* Its thumbnail not made yet (an album just added, the first art pass):
 * looked for again twice a second for 30 s, not given up at once, which
 * left the note on the page until it was opened again */
static void album_big_cover(lv_obj_t *box, int a);
struct album_big_wait { lv_obj_t *box; int album, tries; lv_timer_t *timer; };
static void album_big_wait_gone(lv_event_t *e)
{
    struct album_big_wait *w = lv_event_get_user_data(e);
    if (w->timer) lv_timer_delete(w->timer);
    free(w);
}
static void album_big_wait_tick(lv_timer_t *t)
{
    struct album_big_wait *w = lv_timer_get_user_data(t);
    if (sl_art_src(w->album, SL_ART_GRID) || sl_art_no_cover(w->album) || ++w->tries >= 60)
    {
        lv_timer_delete(t);
        w->timer = NULL;
        lv_obj_remove_event_cb_with_user_data(w->box, album_big_wait_gone, w);
        lv_obj_t *box = w->box;
        int a = w->album;
        bool came = sl_art_src(a, SL_ART_GRID) != NULL;
        free(w);
        if (came) album_big_cover(box, a);   /* now; given up after 30 s, the note stays */
    }
}
static void album_big_cover(lv_obj_t *box, int a)
{
    /* Beside the UI loop: this reads a 219x219 thumbnail (96 KB) off the card
     * and scales it up to the box width, which is the largest cover read in the
     * program.  The async form falls back to the synchronous one only when all
     * its slots are busy, so the worst case is what used to be the only case. */
    /* The note under the box goes only once a picture is actually attached:
     * the async call answers "queued", and a failed job would leave it blank.
     * sc_poll() clears non-image children at attach time instead. */
    if (!sl_art_apply_scaled_async(box, a, lv_obj_get_style_width(box, 0)))
    {
        if (sl_art_no_cover(a) || sl_art_src(a, SL_ART_GRID)) return;   /* no cover: the placeholder, nothing to sharpen */
        struct album_big_wait *w = calloc(1, sizeof *w);
        if (!w) return;
        w->box = box; w->album = a;
        w->timer = lv_timer_create(album_big_wait_tick, 500, w);
        lv_obj_add_event_cb(box, album_big_wait_gone, LV_EVENT_DELETE, w);
        return;
    }
    struct album_big *ab = calloc(1, sizeof *ab);
    if (!ab) return;
    ab->box = box;
    ab->album = a;
    sl_art_big_start(a, lv_obj_get_style_width(box, 0));
    ab->timer = lv_timer_create(album_big_poll, 250, ab);
    lv_obj_add_event_cb(box, album_big_deleted, LV_EVENT_DELETE, ab);
}
static bool fav_has(int a);
static void fav_set(int a, bool on);
static void album_fav_paint(lv_obj_t *b, bool on)
{
    lv_obj_t *ic = lv_obj_get_child(b, 1);
    lv_obj_set_style_text_color(ic, lv_color_hex(on ? C_ACCENT_TXT : C_TEXT), 0);
    lv_obj_set_style_opa(ic, on ? LV_OPA_COVER : LV_OPA_60, 0);
    lv_obj_invalidate(ic);
}
static void album_fav_cb(lv_event_t *e)
{
    int a = (int)(intptr_t)lv_event_get_user_data(e);
    bool on = !fav_has(a);
    fav_set(a, on);
    album_fav_paint(lv_event_get_current_target(e), fav_has(a));
    sfx_play(on ? SFX_UI_ON : SFX_UI_OFF);
    notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, NULL, on ? "Added to Favourite albums" : "Removed from Favourite albums");
}
/* the album page's list button: the album's own sheet (Play next, Add to queue, ...) */
static void album_more_cb(lv_event_t *e) { album_acts_open((int)(intptr_t)lv_event_get_user_data(e), false); }
static void album_page(int a)
{
    sl_log("album page %d", a);
    const struct sl_album *al = &sl_lib.albums[a];
    lv_obj_t *body = page_new("", NULL);
    lv_obj_t *p = lv_obj_get_parent(body);

    /* The album as a hero: its cover large in the middle on a wash of its
     * own colour that fades into the page, the words centred under it.
     * The wash spans the screen edge to edge (the body is inset 14). */
    lv_obj_t *head = box(body);
    lv_obj_set_size(head, W, LV_SIZE_CONTENT);
    lv_obj_set_style_translate_x(head, -14, 0);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(head, 6, 0);
    lv_obj_set_style_pad_bottom(head, 18, 0);
    lv_obj_set_style_pad_hor(head, 28, 0);
    lv_obj_set_style_pad_row(head, 6, 0);
    bool big = global_settings.sloppy_album_layout == 1 && !sl_zune();
    if (!sl_zune() && !big)                  /* Zune: words on black, no wash; Big cover: the cover is the colour */
    {
        /* the cover's own colour once it has a thumbnail; a grey sleeve, a grey wash */
        int hue = al->hue, sat = 100;
        if (!sl_art_hue(a, &hue, &sat)) hue = al->hue;
        lv_color_t wash = sl_theme() == 1 ? lv_color_hsv_to_rgb(hue, 4 + sat * 26 / 100, 94)
                                          : lv_color_hsv_to_rgb(hue, 6 + sat * 52 / 100, sl_theme() == 2 ? 24 : 36);
        /* on the page itself, behind its header and the status bar, so it
         * runs up to the top edge with no seam, fading out under the words */
        lv_obj_set_style_bg_color(p, wash, 0);
        lv_obj_set_style_bg_grad_color(p, lv_color_hex(C_BG), 0);
        lv_obj_set_style_bg_grad_dir(p, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_stop(p, 36, 0);
        lv_obj_set_style_bg_grad_stop(p, 180, 0);
        for (uint32_t i = 0; i < lv_obj_get_child_count(p); i++)
        {
            /* the header keeps covering what scrolls under it, in the wash */
            lv_obj_t *o = lv_obj_get_child(p, i);
            if (o == body) lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
            else lv_obj_set_style_bg_color(o, wash, 0);
            lv_obj_set_style_border_width(o, 0, 0);
            sl_elevate(o, SL_E0, 0);
        }
    }
    /* Library options > Album page > Big cover: the cover across the page,
     * the words under it from its edge; the cover's own pixels come from
     * the cover thread, the thumbnail scaled up showing until they do */
    /* Cover and colour: the grid's own thumbnail size, one every album has.
     * 220 had none (thumbnails come in SL_ART_GRID and smaller), so the
     * cover never came and the note stayed, on every album */
    int cs = big ? W - 2 * SL_GUTTER : SL_ART_GRID;
    if (big)
    {
        lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_hor(head, SL_GUTTER, 0);
        lv_obj_set_style_pad_top(head, 0, 0);
    }
    lv_obj_t *c = cover(head, a, cs, true);
    lv_obj_set_style_margin_bottom(c, 8, 0);
    sl_elevate(c, sl_zune() ? SL_E0 : SL_E3, 0);   /* the cover stands off the page */
    if (big) album_big_cover(c, a);
    lv_obj_t *t = text(head, al->title, sl_zune() ? sl_zune_font(al->title, &ss_regular_34) : &ss_bold_28, 0xffffff);
    lv_obj_set_width(t, big ? cs : W - 56);
    lv_obj_set_style_text_align(t, big ? LV_TEXT_ALIGN_AUTO : LV_TEXT_ALIGN_CENTER, 0);
    /* two lines at most, the second ending in an ellipsis: a third was cut
     * in half and ran into the artist */
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    note_lines(t, al->title, W - 56, 2);   /* the title itself: LONG_DOT had already put its dots in the label's copy */
    sl_label_deep(t);
    lv_obj_t *ar = text(head, al->artist, &ss_semibold_18, C_SUB);
    lv_obj_set_width(ar, big ? cs : W - 56);
    lv_obj_set_style_text_align(ar, big ? LV_TEXT_ALIGN_AUTO : LV_TEXT_ALIGN_CENTER, 0);
    label_lines(ar, 1);
    long long total = 0;
    for (int i = 0; i < al->n_tracks; i++) total += sl_lib.tracks[al->tracks[i]].len;
    char b[128], sg[40], mn[32];
    sl_count(sg, sizeof sg, al->n_tracks, "%s song", "%s songs");
    sl_count(mn, sizeof mn, (int)(total / 60000), "%s min", "%s min");
    int n = 0;
    if (al->genre && al->genre[0]) n = snprintf(b, sizeof b, "%.20s · ", al->genre);
    if (al->year) snprintf(b + n, sizeof b - n, "%d · %s · %s", al->year, sg, mn);
    else snprintf(b + n, sizeof b - n, "%s · %s", sg, mn);
    lv_obj_t *m = text(head, b, &ss_regular_16, C_SUB);   /* on the cover's wash C_DIM fell under 4.5:1 */
    lv_obj_set_style_text_align(m, big ? LV_TEXT_ALIGN_AUTO : LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *pl = box(body);
    lv_obj_set_size(pl, lv_pct(100), 72);
    lv_obj_set_flex_flow(pl, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(pl, 12, 0);
    lv_obj_set_style_pad_hor(pl, 6, 0);
    lv_obj_set_style_pad_top(pl, 4, 0);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(pl, LV_BASE_DIR_RTL, 0);   /* Hebrew and Arabic: Play, the first, on the right */
    pill(pl, LV_SYMBOL_PLAY "  Play", true, (intptr_t)(a << 1));
    pill(pl, LV_SYMBOL_SHUFFLE "  Shuffle", false, (intptr_t)(a << 1 | 1));

    song_list(body, al->tracks, al->n_tracks, a);
    /* the whole album: Play next, Add to queue and the rest of its sheet */
    header_button(p, LV_SYMBOL_LIST, album_more_cb, (void *)(intptr_t)a);
    /* the whole album into a playlist, from the header */
    header_button(p, LV_SYMBOL_PLUS, album_add_cb, (void *)(intptr_t)a);
    /* and a favourite (Favourite albums), the heart filled in the accent */
    lv_obj_t *fav = header_button(p, "", album_fav_cb, (void *)(intptr_t)a);
    lv_obj_center(sl_icon(fav, IC_HEART, 26, C_TEXT, C_BG));
    album_fav_paint(fav, fav_has(a));
    lv_obj_set_user_data(p, (void *)(intptr_t)(PG_ALBUM | a));
    page_push(p);
}
static void album_open_cb(lv_event_t *e) { album_page((int)(intptr_t)lv_event_get_user_data(e)); }
/* the words under a cover: the title, then the artist (unless Library
 * options hides it) and the year when asked for */
static void album_caption(char *b, size_t n, const struct sl_album *al, bool year)
{
    b[0] = '\0';
    if (!global_settings.sloppy_album_no_artist) strlcpy(b, al->artist, n);
    if (year && al->year) snprintf(b + strlen(b), n - strlen(b), b[0] ? " \xc2\xb7 %d" : "%d", al->year);
}

/* the words under a cover read from the cover's right edge in Hebrew and Arabic */
static void album_caption_align(lv_obj_t *l)
{
    if (sl_ui_rtl()) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
}
static void album_grid(lv_obj_t *body, const int *albums, int n)
{
    lv_obj_t *g = box(body);
    lv_obj_set_width(g, lv_pct(100));
    lv_obj_set_height(g, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g, 14, 0);
    lv_obj_set_style_pad_row(g, 16, 0);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(g, LV_BASE_DIR_RTL, 0);   /* Hebrew and Arabic: the first album on the right */
    int cw = (W - 28 - 14) / 2;
    for (int k = 0; k < n; k++)
    {
        int a = albums[k];
        const struct sl_album *al = &sl_lib.albums[a];
        lv_obj_t *cell = box(g);
        char b[80];
        album_caption(b, sizeof b, al, true);
        /* the captions by the fonts in use (cw + 58 at Standard) */
        int th = lv_font_get_line_height(&ss_semibold_18) + 2, sh = b[0] ? lv_font_get_line_height(&ss_regular_16) + 1 : 0;
        lv_obj_set_size(cell, cw, cw + 8 + th + sh + 6);
        album_badge(cover(cell, a, cw, true), a);
        lv_obj_t *t = text(cell, al->title, &ss_semibold_18, 0xffffff);
        lv_obj_set_width(t, cw);
        lv_obj_set_height(t, th);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        album_caption_align(t);
        sl_label_deep(t);
        lv_obj_set_pos(t, 0, cw + 8);
        if (b[0])
        {
            lv_obj_t *s = text(cell, b, &ss_regular_16, C_SUB);   /* a fixed pale grey vanished on the light theme */
            lv_obj_set_width(s, cw);
            lv_obj_set_height(s, sh);
            lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
            album_caption_align(s);
            sl_label_deep(s);
            lv_obj_set_pos(s, 0, cw + 8 + th);
        }
        on_click(cell, album_open_cb, (void *)(intptr_t)a);
        lv_obj_add_event_cb(cell, album_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)(a << 1));   /* hold: its sheet */
    }
}

#define ALBUM_VSLOTS 24
/* Two covers across with their names, or (Zune) three small ones alone */
static int av_cols(void) { return sl_zune() ? 3 : 2; }
static int av_w(void) { return sl_zune() ? 138 : 199; }
/* a cover, its title and artist, by the fonts in use (246 at Standard) */
static int av_title_h(void) { return lv_font_get_line_height(&ss_semibold_18) + 2; }
static int av_artist_h(void) { return global_settings.sloppy_album_no_artist ? 0 : lv_font_get_line_height(&ss_regular_16) + 1; }
static int av_row(void) { return sl_zune() ? 146 : 179 + av_title_h() + (av_artist_h() ? 5 + av_artist_h() : 0) + 18; }
static int av_slots(void) { return sl_zune() ? 24 : 12; }
struct album_grid_view {
    lv_obj_t *body, *host;
    lv_obj_t *cells[ALBUM_VSLOTS];
    int indexes[ALBUM_VSLOTS];
    int count;
    bool binding;
};
static struct album_grid_view *album_view;
/* The order the Albums page shows: by title, by artist, newest year
 * first, or the albums last added first (an array of its own for the
 * last two, rebuilt when the page opens). */
#define albums_sort global_settings.sloppy_albums_sort   /* kept across restarts */
static int *albums_year_order;
static uint32_t *albums_added;    /* while sorting by it: each album's newest song */
static const int *albums_order(void)
{
    return albums_sort == 1 ? sl_lib.albums_by_artist : albums_sort >= 2 && albums_year_order ? albums_year_order
                                                                                             : sl_lib.albums_by_title;
}
static int cmp_album_added(const void *a, const void *b)
{
    uint32_t x = albums_added[*(const int *)a], y = albums_added[*(const int *)b];
    return x < y ? 1 : x > y ? -1 : strcasecmp(sl_lib.albums[*(const int *)a].title, sl_lib.albums[*(const int *)b].title);
}
static int cmp_album_year(const void *a, const void *b)
{
    int x = sl_lib.albums[*(const int *)a].year, y = sl_lib.albums[*(const int *)b].year;
    return x < y ? 1 : x > y ? -1 : strcasecmp(sl_lib.albums[*(const int *)a].title, sl_lib.albums[*(const int *)b].title);
}
static lv_obj_t *album_virtual_cell(lv_obj_t *host, int position)
{
    int a = albums_order()[position];
    const struct sl_album *al = &sl_lib.albums[a];
    lv_obj_t *cell = box(host);
    lv_obj_set_size(cell, av_w(), av_row() - 8);
    int col = position % av_cols();
    if (sl_ui_rtl()) col = av_cols() - 1 - col;   /* Hebrew and Arabic: the first album on the right */
    lv_obj_set_pos(cell, col * (av_w() + 8), (position / av_cols()) * av_row());
    /* picking albums takes the tap first; a hold opens the album's sheet */
    lv_obj_add_event_cb(cell, sel_cell_cb, LV_EVENT_CLICKED, (void *)(intptr_t)a);
    lv_obj_add_event_cb(cell, album_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)(a << 1 | 1));
    lv_obj_t *art = cover(cell, a, sl_zune() ? SL_ART_SMALL : SL_ART_PAGE, !sl_zune());
    lv_obj_align(art, LV_ALIGN_TOP_MID, 0, 0);
    album_badge(art, a);
    if (sel_kind_on(SEL_ALBUMS)) sel_cell_mark(art, a);
    if (!sl_zune())
    {
        lv_obj_t *title = text(cell, al->title, &ss_semibold_18, 0xffffff);
        lv_obj_set_pos(title, 0, 179);
        lv_obj_set_size(title, av_w(), av_title_h());
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        album_caption_align(title);
        sl_label_deep(title);
        if (av_artist_h())
        {
            lv_obj_t *artist = text(cell, al->artist, &ss_regular_16, C_SUB);
            lv_obj_set_pos(artist, 0, 179 + av_title_h() + 5);
            lv_obj_set_size(artist, av_w(), av_artist_h());
            lv_label_set_long_mode(artist, LV_LABEL_LONG_DOT);
            album_caption_align(artist);
            sl_label_deep(artist);
        }
    }
    on_click(cell, album_open_cb, (void *)(intptr_t)a);
    return cell;
}
static void album_virtual_scroll(lv_event_t *e)
{
    struct album_grid_view *v = lv_event_get_user_data(e);
    if (v->binding) return;
    v->binding = true;
    int cols = av_cols(), slots = av_slots(), rows = slots / cols;
    int first_row = (lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host)) / av_row() - 1;
    if (first_row < 0) first_row = 0;
    int last_row = (v->count + cols - 1) / cols;
    if (first_row > last_row - rows)
        first_row = last_row > rows ? last_row - rows : 0;
    for (int k = first_row * cols; k < v->count && k < first_row * cols + slots; k++)
    {
        int slot = k % slots;
        if (v->indexes[slot] == k) continue;
        if (v->cells[slot]) lv_obj_delete(v->cells[slot]);
        album_scrolling = true;
        v->cells[slot] = album_virtual_cell(v->host, k);
        album_scrolling = false;
        v->indexes[slot] = k;
    }
    album_scrolling = false;
    v->binding = false;
}
static void album_virtual_rebind(void)
{
    struct album_grid_view *v = album_view;
    if (!v || v->binding) return;
    v->binding = true;
    int cols = av_cols(), slots = av_slots(), rows = slots / cols;
    int first_row = (lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host)) / av_row() - 1;
    if (first_row < 0) first_row = 0;
    int last_row = (v->count + cols - 1) / cols;
    if (first_row > last_row - rows)
        first_row = last_row > rows ? last_row - rows : 0;
    for (int k = first_row * cols; k < v->count && k < first_row * cols + slots; k++)
    {
        int slot = k % slots;
        int a = albums_order()[k];
        if (v->indexes[slot] == k && album_q && album_q_lib == sl_lib.albums &&
            album_q_n == sl_lib.n_albums && a >= 0 && a < sl_lib.n_albums && album_q[a])
            continue;
        if (v->cells[slot]) lv_obj_delete(v->cells[slot]);
        v->cells[slot] = album_virtual_cell(v->host, k);
        v->indexes[slot] = k;
    }
    v->binding = false;
}
static void album_virtual_deleted(lv_event_t *e)
{
    struct album_grid_view *v = lv_event_get_user_data(e);
    lv_obj_remove_event_cb_with_user_data(v->body, album_virtual_scroll, v);
    sel_forget(v);
    if (album_view == v) album_view = NULL;
    free(v);
}
/* A-Z index rail, iOS style. Lists sort with strcasecmp, so digits come first and Hebrew (high UTF-8 bytes)
 * last; '#' goes to the Hebrew block at the end when there is one, else to the first non-letter. */
struct az_state;
typedef const char *(*az_key_fn)(int i);
typedef void (*az_jump_fn)(struct az_state *r, int i, bool final);
static const char az_letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ#";
#define AZ_W       22                 /* the rail is a slim gutter column */
#define AZ_X       (W - AZ_W - 3)
#define AZ_TOP     (SB_H + 72)
#define AZ_BOTTOM  (H - 96)            /* stops above the mini player */
#define AZ_PAD     (AZ_W + 6)          /* list padding that leaves room for it */
#define AZ_BUBBLE  92                  /* the letter being scrubbed to, on a card */
struct az_state { lv_obj_t *rail, *bubble, *bubble_txt; az_key_fn key; az_jump_fn jump; void *ctx; int n, letter;
                  lv_timer_t *hide;
                  int (*first)(struct az_state *r);   /* the first row in view, when the list can say; else NULL */
                  int here;                           /* the letter lit for it, -1 none */
                  bool asleep;                        /* picking: out of sight and out of reach */
                  /* a rail of groups instead of letters (decades, years added, Z to A):
                   * each group's short label, its name in the bubble, its first row */
                  int nb; char (*lab)[8], (*big)[12]; int *start; };
/* The rail rests dimmed and comes up while the list moves or the finger
 * is on it, then dims again a moment after. */
#define AZ_REST 220                       /* at rest the letters still read 4.5:1 (their ink is deepened for it) */
static void az_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void az_fade(lv_obj_t *rail, int to, int ms)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, rail);
    lv_anim_set_values(&a, lv_obj_get_style_opa(rail, 0), to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, az_opa);
    lv_anim_start(&a);
}
static void az_rest_cb(lv_timer_t *t)
{
    struct az_state *r = lv_timer_get_user_data(t);
    r->hide = NULL;                      /* a one-shot timer deletes itself */
    az_fade(r->rail, AZ_REST, SL_T_SLOW);
}
static void az_wake(struct az_state *r)
{
    if (r->asleep) return;
    if (r->hide) { lv_timer_reset(r->hide); return; }
    r->hide = lv_timer_create(az_rest_cb, 1400, r);
    lv_timer_set_repeat_count(r->hide, 1);
    az_fade(r->rail, LV_OPA_COVER, SL_T_FAST);
}
static int az_initial(const char *s);
/* Where the list is: the letter of the first row in view stands out from
 * the others, so the rail is the scroll position as well as the index */
static void az_here(struct az_state *r)
{
    if (!r->first || !r->n) return;
    int i = r->first(r);
    i = i < 0 ? 0 : i >= r->n ? r->n - 1 : i;
    int k;
    if (r->nb) { k = 0; while (k + 1 < r->nb && r->start[k + 1] <= i) k++; }   /* the group it is in */
    else { int c = az_initial(r->key(i)); k = c == '#' ? 26 : c - 'A'; }
    if (k == r->here) return;
    if (r->here >= 0) lv_obj_set_style_text_color(lv_obj_get_child(r->rail, r->here), lv_color_hex(sl_accent_on(C_BG, 65)), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(r->rail, k), lv_color_hex(C_TEXT), 0);
    r->here = k;
}
static void az_scroll_cb(lv_event_t *e)
{
    struct az_state *r = lv_event_get_user_data(e);
    az_wake(r);
    az_here(r);
}

static int az_initial(const char *s)
{
    s = sl_sort_key(s);                 /* where the list put it: The Beatles under B, Édith under E */
    unsigned char f[4];
    int fl = 0;
    if (s && *s) sl_q_fold_char((const unsigned char *)s, f, &fl);
    int c = fl == 1 ? f[0] : 0;
    if (c >= 'a' && c <= 'z') c -= 32;
    return c >= 'A' && c <= 'Z' ? c : '#';
}
static int az_find(const struct az_state *r, int letter)
{
    if (letter == '#')
    {
        int i = r->n;
        while (i > 0 && az_initial(r->key(i - 1)) == '#') i--;
        if (i < r->n) return i;                      /* trailing block */
        for (i = 0; i < r->n; i++) if (az_initial(r->key(i)) == '#') return i;
        return -1;
    }
    for (int i = 0; i < r->n; i++)
    {
        int c = az_initial(r->key(i));
        if (c != '#' && c >= letter) return i;
    }
    return az_find(r, '#');
}
static void az_rail_cb(lv_event_t *e)
{
    struct az_state *r = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) { if (r->hide) lv_timer_delete(r->hide); free(r->lab); free(r->big); free(r->start); free(r); return; }
    if (!lv_indev_active()) return;
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) az_wake(r);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
    {
        lv_obj_add_flag(r->bubble, LV_OBJ_FLAG_HIDDEN);
        int i = r->letter ? (r->nb ? r->start[r->letter - 1] : az_find(r, r->letter)) : -1;
        r->letter = 0;
        if (i >= 0) r->jump(r, i, true);            /* may replace the page */
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    lv_area_t a;
    lv_obj_get_coords(r->rail, &a);
    int slots = r->nb ? r->nb : 27;
    int k = (pt.y - a.y1) * slots / lv_area_get_height(&a);
    k = k < 0 ? 0 : k > slots - 1 ? slots - 1 : k;
    int letter = r->nb ? k + 1 : az_letters[k];
    if (letter == r->letter) return;
    r->letter = letter;
    sfx_play_ex(SFX_UI_TICK, 80 + k * 50 / (slots > 1 ? slots - 1 : 1), 75);   /* a comb: A low, # high */
    char b[2] = { (char)r->letter, 0 };
    lv_label_set_text(r->bubble_txt, r->nb ? r->big[k] : b);
    int by = pt.y - AZ_BUBBLE / 2;
    lv_obj_set_y(r->bubble, by < AZ_TOP ? AZ_TOP : by > AZ_BOTTOM - AZ_BUBBLE ? AZ_BOTTOM - AZ_BUBBLE : by);
    lv_obj_remove_flag(r->bubble, LV_OBJ_FLAG_HIDDEN);
    int i = r->nb ? r->start[k] : az_find(r, r->letter);
    if (i >= 0) r->jump(r, i, false);
}
/* Picking songs, albums or artists: the rail sleeps, so only the marks
 * answer beside the rows, and wakes when picking ends */
static void az_sleep(lv_obj_t *page, bool sleep)
{
    for (uint32_t i = 0; page && i < lv_obj_get_child_count(page); i++)
    {
        lv_obj_t *c = lv_obj_get_child(page, i);
        for (uint32_t k = 0; k < lv_obj_get_event_count(c); k++)
        {
            lv_event_dsc_t *d = lv_obj_get_event_dsc(c, k);
            if (lv_event_dsc_get_cb(d) != az_rail_cb) continue;
            struct az_state *r = lv_event_dsc_get_user_data(d);
            if (r->asleep == sleep) return;
            r->asleep = sleep;
            if (r->hide) { lv_timer_delete(r->hide); r->hide = NULL; }
            if (sleep) lv_obj_remove_flag(r->rail, LV_OBJ_FLAG_CLICKABLE);
            else lv_obj_add_flag(r->rail, LV_OBJ_FLAG_CLICKABLE);
            az_fade(r->rail, sleep ? LV_OPA_TRANSP : AZ_REST, SL_T_FAST);
            return;
        }
    }
}
static struct az_state *az_rail_groups(lv_obj_t *page, lv_obj_t *body, int n, az_key_fn key, az_jump_fn jump, void *ctx,
                                       int nb, char (*lab)[8], char (*big)[12], int *start)
{
    struct az_state *r = calloc(1, sizeof *r);
    if (!r) { free(lab); free(big); free(start); return NULL; }
    r->key = key; r->jump = jump; r->ctx = ctx; r->n = n; r->here = -1;
    r->nb = nb; r->lab = lab; r->big = big; r->start = start;
    lv_obj_add_event_cb(body, az_scroll_cb, LV_EVENT_SCROLL, r);
    /* a slim column of letters in the page's right gutter; a soft capsule
     * shows only while it is touched, and the touch area is wider than
     * the letters so it is easy to hit */
    lv_obj_t *rail = box(page);
    r->rail = rail;
    lv_obj_set_pos(rail, AZ_X, AZ_TOP);
    lv_obj_set_size(rail, AZ_W, AZ_BOTTOM - AZ_TOP);
    lv_obj_set_style_radius(rail, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(rail, lv_color_hex(C_CARD_P), 0);
    lv_obj_set_style_bg_opa(rail, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(rail, LV_OPA_80, LV_STATE_PRESSED);
    lv_obj_set_style_opa(rail, AZ_REST, 0);
    lv_obj_set_ext_click_area(rail, 12);
    lv_obj_add_flag(rail, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);   /* no back-swipe */
    lv_obj_remove_flag(rail, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(rail, az_rail_cb, LV_EVENT_ALL, r);
    int slots = nb ? nb : 27, step = (AZ_BOTTOM - AZ_TOP) / slots;
    for (int i = 0; i < slots; i++)
    {
        char value[2] = { az_letters[i % 27], 0 };
        lv_obj_t *l = text(rail, nb ? lab[i] : value, &ss_regular_16, sl_accent_on(C_BG, 65));   /* the accent, made to read on the page, dimmed at rest */
        lv_obj_set_width(l, AZ_W);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, 0, i * step + (step - 20) / 2);
    }
    /* the letter being scrubbed to, on a card beside the finger */
    r->bubble = box(page);
    lv_obj_set_size(r->bubble, AZ_BUBBLE, AZ_BUBBLE);
    /* left of the rows' ⋮ column, a gutter clear of it: over the words,
     * which the scrub is moving anyway, never over a button */
    lv_obj_set_x(r->bubble, W - SL_GUTTER - AZ_PAD - SL_ROW_MORE_IN - SL_ROW_MORE_W - SL_GUTTER - AZ_BUBBLE);
    lv_obj_set_style_radius(r->bubble, SL_R_LG, 0);
    lv_obj_set_style_bg_color(r->bubble, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(r->bubble, 240, 0);
    lv_obj_set_style_border_width(r->bubble, 2, 0);
    lv_obj_set_style_border_color(r->bubble, lv_color_hex(C_ACCENT), 0);
    sl_elevate(r->bubble, SL_E3, 0);
    r->bubble_txt = lv_label_create(r->bubble);
    lv_obj_set_style_text_font(r->bubble_txt, nb ? &ss_semibold_26 : &ss_regular_60, 0);   /* a year or decade: smaller, to fit */
    lv_obj_set_style_text_color(r->bubble_txt, lv_color_hex(C_TEXT), 0);
    lv_obj_center(r->bubble_txt);
    lv_obj_add_flag(r->bubble, LV_OBJ_FLAG_HIDDEN);
    return r;
}
static struct az_state *az_rail(lv_obj_t *page, lv_obj_t *body, int n, az_key_fn key, az_jump_fn jump, void *ctx)
{
    return az_rail_groups(page, body, n, key, jump, ctx, 0, NULL, NULL, NULL);
}
/* Groups along a list that isn't A to Z: grp(i) says row i's group as a
 * number that only grows or only shrinks down the list (a decade, a year
 * added, a letter), name() its short label and its bubble. At most 27. */
static struct az_state *az_rail_by(lv_obj_t *page, lv_obj_t *body, int n, az_jump_fn jump, void *ctx,
                                   int (*grp)(int i), void (*name)(int g, char *lab, char *big))
{
    char (*lab)[8] = malloc(27 * sizeof *lab), (*big)[12] = malloc(27 * sizeof *big);
    int *start = malloc(27 * sizeof *start), nb = 0, last = 0;
    if (!lab || !big || !start || n <= 0) { free(lab); free(big); free(start); return NULL; }
    for (int i = 0; i < n && nb < 27; i++)
    {
        int g = grp(i);
        if (nb && g == last) continue;
        name(g, lab[nb], big[nb]);
        start[nb++] = i;
        last = g;
    }
    if (nb < 2) { free(lab); free(big); free(start); return NULL; }   /* one group: nothing to jump between */
    return az_rail_groups(page, body, n, NULL, jump, ctx, nb, lab, big, start);
}

static const char *az_album_key(int i)
{
    const struct sl_album *al = &sl_lib.albums[albums_order()[i]];
    return albums_sort == 1 ? al->artist : al->title;
}
static void az_album_jump(struct az_state *r, int i, bool final)
{
    (void)r; (void)final;
    if (album_view)
        lv_obj_scroll_to_y(album_view->body, lv_obj_get_y(album_view->host) + (i / av_cols()) * av_row(), LV_ANIM_OFF);
}
static void album_virtual_grid(lv_obj_t *body)
{
    struct album_grid_view *v = calloc(1, sizeof *v);
    if (!v) { toast_warn("Not enough memory to show albums"); return; }
    v->body = body;
    v->count = sl_lib.n_albums;
    for (int i = 0; i < ALBUM_VSLOTS; i++) v->indexes[i] = -1;
    v->host = box(body);
    lv_obj_set_size(v->host, av_w() * av_cols() + 8 * (av_cols() - 1),
                    ((v->count + av_cols() - 1) / av_cols()) * av_row());
    lv_obj_add_event_cb(v->host, album_virtual_deleted, LV_EVENT_DELETE, v);
    lv_obj_add_event_cb(body, album_virtual_scroll, LV_EVENT_SCROLL, v);
    album_view = v;
    lv_obj_update_layout(body);
    lv_obj_send_event(body, LV_EVENT_SCROLL, NULL);
}

/* In a page's column a long heading wraps, never running off the screen;
 * placed by hand in a row (beside a chip or a button) it keeps its size */
static void section_wrap(lv_obj_t *body, lv_obj_t *l)
{
    if (lv_obj_get_style_layout(body, LV_PART_MAIN) != LV_LAYOUT_FLEX ||
        lv_obj_get_style_flex_flow(body, LV_PART_MAIN) != LV_FLEX_FLOW_COLUMN) return;
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
}
static lv_obj_t *section(lv_obj_t *body, const char *s)
{
    if (sl_zune())
    {
        /* the Zune HD's small capitals over a list, in grey */
        char up[96];
        lv_obj_t *l = text(body, sl_upper(sl_tr(s), up, sizeof up), &ss_semibold_18, C_SUB);
        lv_obj_set_style_text_letter_space(l, 1, 0);
        lv_obj_set_style_pad_top(l, 18, 0);
        lv_obj_set_style_pad_bottom(l, 4, 0);
        lv_obj_set_style_pad_left(l, 4, 0);
        section_wrap(body, l);
        return l;
    }
    lv_obj_t *l = text(body, s, &ss_semibold_18, C_DIM);   /* the quietest words: under titles and subtitles */
    lv_obj_set_style_pad_top(l, 12, 0);
    lv_obj_set_style_pad_bottom(l, 8, 0);
    lv_obj_set_style_pad_left(l, 6, 0);
    section_wrap(body, l);
    return l;
}

static void sl_pager_button(lv_obj_t *bar, const char *label, bool right,
                            lv_event_cb_t cb, intptr_t value)
{
    lv_obj_t *button = box(bar);
    lv_obj_set_size(button, lv_pct(47), 54);
    sl_align(button, right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);   /* More is ahead: on the left in RTL */
    lv_obj_set_style_radius(button, SL_R_MD, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    lv_obj_center(text(button, label, &ss_semibold_21, 0xffffff));
    on_click(button, cb, (void *)value);
}
static lv_obj_t *sl_pager(lv_obj_t *body)
{
    lv_obj_t *bar = box(body);
    lv_obj_set_size(bar, lv_pct(100), 64);
    return bar;
}
enum { ACT_MUSIC = 1, ACT_ALL, ACT_ALBUMS, ACT_ARTISTS, ACT_SOON, ACT_CLASSIC, ACT_SYSTEM, ACT_REBUILD, ACT_BLUETOOTH, ACT_PET, ACT_RAGDOLL, ACT_PLAYLISTS, ACT_FILES, ACT_GAMES, ACT_LIBRARY, ACT_SHUFFLE, ACT_NOW, ACT_SNAKE, ACT_RADIO, ACT_SPOON, ACT_QUIZ, ACT_COIN, ACT_MAGIC, ACT_CHESS, ACT_COVERFLOW, ACT_FORYOU, ACT_SEARCH, ACT_SPECTRUM, ACT_LOVED, ACT_VISUALIZER, ACT_CLICKER, ACT_ARCADE, ACT_DOOM, ACT_MARIO, ACT_GENRES, ACT_YEARS, ACT_METRONOME, ACT_BOOKS, ACT_WEBRADIO, ACT_OFFLINERADIO, ACT_SPACEY, ACT_2048, ACT_SUDOKU, ACT_POINTS, ACT_FLAPPY, ACT_ALBUMARTISTS, ACT_FAVALBUMS, ACT_RECENTALBUMS, ACT_PODCASTS, ACT_EBOOKS, ACT_SUBSONIC, ACT_ARRANGE, ACT_THEMES, ACT_ADDONS, ACT_NOISE };
/* An empty library says what to do about it, and offers to do it */
static lv_obj_t *card_row(lv_obj_t *parent, const char *t1, const char *t2, intptr_t ud);
/* The one empty state: icon, what is missing, what to do, centred; the caller may add an action.
 * top is the space above, so a sheet can sit it higher than a page does. */
static lv_obj_t *sl_empty_last;   /* the empty state made last: a note under it centres with it (opt_note) */
static void sl_empty_gone(lv_event_t *e) { if (lv_event_get_target(e) == sl_empty_last) sl_empty_last = NULL; }
static lv_obj_t *sl_empty(lv_obj_t *parent, int icon, int size, const char *what, const char *how, int top)
{
    lv_obj_t *c = box(parent);
    sl_empty_last = c;
    lv_obj_add_event_cb(c, sl_empty_gone, LV_EVENT_DELETE, NULL);
    lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(c, top, 0);
    lv_obj_set_style_pad_hor(c, SL_INSET, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *ic = sl_icon(c, icon, size, C_DIM, C_BG);
    lv_obj_set_style_margin_bottom(ic, SL_INSET, 0);
    lv_obj_t *l = text(c, what, &ss_semibold_23, C_TEXT);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_t *h = text(c, how, &ss_regular_18, C_SUB);
    lv_obj_set_width(h, lv_pct(100));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_margin_top(h, SL_SP_S, 0);
    lv_obj_set_style_pad_bottom(c, SL_SP_XS, 0);   /* Arabic's marks below the last line stay inside */
    return c;
}
/* The empty state's one action: a pill centred under its words, as wide
 * as Audiobooks' Look for books always was */
static lv_obj_t *mn_pill(lv_obj_t *parent, const char *label, int w, int h, bool primary, lv_event_cb_t cb, void *ud);
static lv_obj_t *sl_empty_action(lv_obj_t *c, const char *label, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *go = mn_pill(c, label, W - 2 * SL_GUTTER - 80, SL_PILL_H, true, cb, ud);
    lv_obj_set_style_margin_top(go, SL_INSET, 0);
    return go;
}
/* An empty library says what to do about it, and offers to do it */
static void card_row_cb(lv_event_t *e);
static void lib_empty(lv_obj_t *body, const char *what)
{
    lv_obj_t *c = sl_empty(body, IC_ALBUMS, 96, what, "Copy music to the player, then update the database.", 56);
    sl_empty_action(c, LV_SYMBOL_REFRESH "  Update library", card_row_cb, (void *)(intptr_t)ACT_REBUILD);
}
/* Wi-Fi and Bluetooth on an R1 with the newer AIC8800 chip: the page says
 * so plainly in the one empty state, names the chip for a bug report, and
 * offers nothing that would only fail */
static void sl_wireless_gone(lv_obj_t *body, int icon, const char *what)
{
#if defined(FIIO_M6_LINUX)
    /* The M6's radio is a Samsung SCSC combo behind /dev/scsc_h4_0 and scsc_wlan,
     * not an AIC chip. Naming the wrong chip sent bug reports at hardware this
     * player does not have, so say what the board actually carries. */
    const char *body_text =
        "This build has no audio backend for this player's radio. Wi-Fi and Bluetooth "
        "stay independent of each other. Everything else works.";
    const char *chip = "Chip: Samsung SCSC (Exynos combo)";
    /* Bluetooth is a different answer on this board. The radio is there: the
     * combo firmware loads, /dev/scsc_h4_0 is owned by bluetooth, and the
     * vendor's own stack ships as bluetooth.default.so -- but it is loaded by
     * system_server, which this player stops to own the panel, and the kernel
     * offers no standalone H4 client. So the hardware exists and nothing drives
     * it: say that, not "no radio" (which was wrong) and not "no backend". */
    if (icon == IC_BLUETOOTH) {
        body_text = "Bluetooth is not driven on this player yet. The radio is "
                    "present; the driver for it is part of the Android stack this "
                    "player does not run. Listening is by wire for now.";
        chip = "Radio: Samsung SCSC combo \xc2\xb7 driver not exposed";
    }
    lv_obj_t *c = sl_empty(body, icon, 96, what, body_text, 56);
    lv_obj_t *n = text(body, chip, &ss_regular_16, C_DIM);
#else
    /* no driver on this system (a boot menu built on 1.6), or HiBy 2.0's
     * failed to load at boot */
    lv_obj_t *c = sl_empty(body, icon, 96, what, sl_net_aic_state() == 0 ?
        "This player\'s wireless chip has no driver on this system yet. Its driver needs the GabagoolOS native boot menu. Everything else works." :
        "This player\'s wireless chip is there, but its driver didn't start. Restart the player to try again. Everything else works.", 56);
    char b[96];
    snprintf(b, sizeof b, "%s: AIC8800D40 \xc2\xb7 %s", sl_tr("Chip"), sl_net_soc_name(sl_net_soc_id()));
    lv_obj_t *n = text(body, b, &ss_regular_16, C_DIM);
#endif
    lv_obj_set_width(n, lv_pct(100));
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_margin_top(n, SL_INSET, 0);
}
/* The header button for a list's order: it says the order it is in */
static void albums_page_at(int offset, bool replace);
static int albums_current_offset;
static lv_obj_t *sort_chip(lv_obj_t *parent, const char *now, lv_event_cb_t cb);
static void count_row(lv_obj_t *body, const char *count, const char *now, lv_event_cb_t cb);
static void sort_sheet(const char *const *names, int n, int cur, void (*pick)(int));
static void albums_sort_pick(int k)
{
    if (k == albums_sort) return;
    albums_sort = k;
    settings_save();
    albums_page_at(0, true);
}
static void albums_sort_cb(lv_event_t *e)
{
    (void)e;
    static const char *const names[] = { "A to Z", "Artist", "Year", "Recently added" };
    sort_sheet(names, 4, albums_sort, albums_sort_pick);
}
/* the rail by Year: a decade a mark; by Recently added: the year each album last gained a song */
static int added_year(uint32_t added);
static void added_name(int g, char *lab, char *big);
static int albums_decade_group(int i)
{
    int y = sl_lib.albums[albums_order()[i]].year;
    return y > 0 ? -(y / 10) : 1;
}
static void decade_name(int g, char *lab, char *big)
{
    if (g > 0) { strlcpy(lab, "?", 8); strlcpy(big, "?", 12); return; }
    snprintf(lab, 8, "%02d", (-g * 10) % 100);   /* '90 */
    snprintf(big, 12, "%ds", -g * 10);
}
static int albums_added_group(int i)
{
    const struct sl_album *al = &sl_lib.albums[albums_order()[i]];
    uint32_t newest = 0;
    for (int j = 0; j < al->n_tracks; j++) newest = LV_MAX(newest, sl_lib.tracks[al->tracks[j]].added);
    int y = added_year(newest);
    return y ? -y : 1;
}
static void albums_page_at(int offset, bool replace)
{
    if (offset < 0 || (sl_lib.n_albums && offset >= sl_lib.n_albums)) return;
    lv_obj_t *p, *body = page_new("Albums", &p);
    char b[72];
    if (albums_sort < 0 || albums_sort > 3) albums_sort = 0;
    free(albums_year_order);
    albums_year_order = NULL;
    if (albums_sort >= 2 && sl_lib.n_albums)
    {
        albums_year_order = malloc(sl_lib.n_albums * sizeof *albums_year_order);
        if (albums_sort == 3) albums_added = calloc(sl_lib.n_albums, sizeof *albums_added);
        if (albums_year_order && (albums_sort == 2 || albums_added))
        {
            memcpy(albums_year_order, sl_lib.albums_by_title, sl_lib.n_albums * sizeof *albums_year_order);
            for (int i = 0; albums_sort == 3 && i < sl_lib.n_albums; i++)
                for (int j = 0; j < sl_lib.albums[i].n_tracks; j++)
                    albums_added[i] = LV_MAX(albums_added[i], sl_lib.tracks[sl_lib.albums[i].tracks[j]].added);
            qsort(albums_year_order, sl_lib.n_albums, sizeof *albums_year_order, albums_sort == 2 ? cmp_album_year : cmp_album_added);
        }
        else { free(albums_year_order); albums_year_order = NULL; }
        free(albums_added);
        albums_added = NULL;
    }
    if (!sl_lib.n_albums)
        lib_empty(body, "No albums in your library yet.");   /* no "0 ALBUMS" over it: it sits where Songs' does */
    else
    {
        /* the count, and the order beside it, as the All list has them */
        sl_count(b, sizeof b, sl_lib.n_albums, "%s ALBUM", "%s ALBUMS");
        static const char *const shown[] = { "A to Z", "Artist", "Year", "Recently added" };
        lv_obj_set_style_pad_right(body, AZ_PAD, 0);
        count_row(body, b, shown[albums_sort], albums_sort_cb);
        album_virtual_grid(body);
        struct az_state *r = albums_sort < 2 ? az_rail(p, body, sl_lib.n_albums, az_album_key, az_album_jump, NULL)
                           : az_rail_by(p, body, sl_lib.n_albums, az_album_jump, NULL,
                                        albums_sort == 2 ? albums_decade_group : albums_added_group,
                                        albums_sort == 2 ? decade_name : added_name);
        if (!r) sl_scroll_indicator(body);
        play_menu_button(p, SEL_ALBUMS);
    }
    if (replace) page_replace(p, offset >= albums_current_offset); else page_push(p);
    if (offset && album_view)
        lv_obj_scroll_to_y(body, lv_obj_get_y(album_view->host) + (offset / av_cols()) * av_row(), LV_ANIM_OFF);
    albums_current_offset = offset;
}
static void albums_page(void) { albums_page_at(0, false); }
static const char *az_song_key(int i) { return sl_lib.tracks[sl_lib.songs_by_title[i]].title; }
static void az_song_jump(struct az_state *r, int i, bool final)
{
    struct song_list_view *v = r->ctx;
    (void)final;
    lv_obj_scroll_to_y(v->body, lv_obj_get_y(v->host) + i * SL_ROW_PITCH, LV_ANIM_OFF);
}
static int az_song_first(struct az_state *r)
{
    struct song_list_view *v = r->ctx;
    return (lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host) + SL_ROW_PITCH / 2) / SL_ROW_PITCH;
}
static void tile_cb(lv_event_t *e);
/* Every song: Play all and Shuffle in the header, the count and the order
 * over the list. */
#define songs_sort global_settings.sloppy_songs_sort   /* 0 title A-Z, 1 title Z-A, 2 newest first, 3 the most stars first */
static int cmp_song_added(const void *a, const void *b)
{
    uint32_t x = sl_lib.tracks[*(const int *)a].added, y = sl_lib.tracks[*(const int *)b].added;
    return x < y ? 1 : x > y ? -1 : 0;
}
static void songs_page_at(bool replace);
static void songs_sort_pick(int k)
{
    if (k == songs_sort) return;
    songs_sort = k;
    settings_save();
    songs_page_at(true);
}
static void songs_sort_cb(lv_event_t *e)
{
    (void)e;
    static const char *const names[] = { "A to Z", "Z to A", "Recently added", "Top rated" };
    sort_sheet(names, 4, songs_sort, songs_sort_pick);
}
static void songs_page(void) { songs_page_at(false); }
/* The order a list is in, as a button: lines that step down beside its
 * name, on a chip that presses like a card */
static lv_obj_t *sort_chip(lv_obj_t *parent, const char *now, lv_event_cb_t cb)
{
    lv_obj_t *c = box(parent);
    lv_obj_add_style(c, &st_card, 0);
    lv_obj_add_style(c, &st_card_pr, LV_STATE_PRESSED);
    lv_obj_set_size(c, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_radius(c, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_pad_hor(c, SL_GUTTER, 0);
    lv_obj_set_style_pad_column(c, SL_SP_S, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *ic = box(c);
    lv_obj_set_size(ic, 16, 12);
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *bar = box(ic);
        lv_obj_set_size(bar, 16 - i * 5, 2);
        lv_obj_set_pos(bar, 0, i * 5);
        lv_obj_set_style_radius(bar, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(C_ACCENT_TXT), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }
    text(c, now, &ss_semibold_18, C_TEXT);
    on_click(c, cb, NULL);
    lv_obj_set_ext_click_area(c, SL_SP_S);
    return c;
}
/* A list's count with its order beside it; a long order's name ends in
 * an ellipsis before it reaches the count */
static void count_row(lv_obj_t *body, const char *count, const char *now, lv_event_cb_t cb)
{
    lv_obj_t *cr = box(body);
    lv_obj_set_size(cr, lv_pct(100), 52);
    lv_obj_t *l = section(cr, count);
    sl_align(l, LV_ALIGN_LEFT_MID, 0, 0);   /* the count leads and the chip trails, either way round */
    /* Zule's heading sits lower; at Largest, with Arabic's deep letters, the row grows to hold it */
    int need = lv_obj_get_style_pad_top(l, 0) + lv_obj_get_style_pad_bottom(l, 0) + sl_line_h(&ss_semibold_18) + 2;
    if (need > 52) lv_obj_set_height(cr, need);
    lv_obj_t *c = sort_chip(cr, now, cb);
    sl_align(c, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_update_layout(cr);
    lv_obj_t *w = lv_obj_get_child(c, 1);
    int room = lv_obj_get_content_width(cr) - lv_obj_get_width(l) - SL_SP_S;   /* beside the count, on either side */
    int chrome = lv_obj_get_width(c) - lv_obj_get_width(w);    /* the chip less its words */
    if (lv_obj_get_width(c) <= room) return;
    lv_obj_set_size(w, LV_MAX(40, room - chrome), lv_font_get_line_height(&ss_semibold_18));
    lv_label_set_long_mode(w, LV_LABEL_LONG_DOT);
}
/* The rail for the other orders: Z to A by letter (other scripts first,
 * as the list has them, figures last), Recently added by the year each
 * song came, newest first */
static const int *songs_rail_list;
static int songs_rail_n;
static int songs_za_group(int i)
{
    int c = az_initial(sl_lib.tracks[songs_rail_list[i]].title);
    return c == '#' ? (i < songs_rail_n / 2 ? 0 : 27) : 'Z' - c + 1;
}
static void letter_name(int g, char *lab, char *big)
{
    lab[0] = g <= 0 || g >= 27 ? '#' : (char)('Z' - g + 1);
    lab[1] = '\0';
    strlcpy(big, lab, 12);
}
static int added_year(uint32_t added)
{
    if (!added) return 0;
    time_t t = (time_t)added;
    struct tm tm;
    localtime_r(&t, &tm);
    return tm.tm_year + 1900;
}
static int songs_added_group(int i)
{
    int y = added_year(sl_lib.tracks[songs_rail_list[i]].added);
    return y ? -y : 1;                   /* newest first; an unknown time last */
}
static void added_name(int g, char *lab, char *big)
{
    if (g > 0) { strlcpy(lab, "?", 8); strlcpy(big, "?", 12); return; }
    snprintf(lab, 8, "%02d", -g % 100);   /* '26 */
    snprintf(big, 12, "%d", -g);
}
/* by stars: five first, the songs with none last, each run in A-Z; the
 * stars of each row are kept behind the list (rt_song_order) */
static int *rt_song_order(const int *by_title, int n);   /* sloppy_taste.inc */
static int songs_rated_group(int i) { return 5 - ((const unsigned char *)(songs_rail_list + songs_rail_n))[i]; }
static void rated_name(int g, char *lab, char *big)
{
    snprintf(lab, 8, "%d", 5 - g);
    strlcpy(big, lab, 12);
}
static void songs_page_at(bool replace)
{
    lv_obj_t *p, *body = page_new("Songs", &p);
    int n = sl_lib.n_tracks;
    if (!n) lib_empty(body, "No songs in your library yet.");
    /* any order but A-Z is a list of its own, played from the row tapped */
    int *order = NULL;
    if (songs_sort < 0 || songs_sort > 3) songs_sort = 0;
    if (songs_sort == 3 && n) order = rt_song_order(sl_lib.songs_by_title, n);
    else if (songs_sort && n && (order = malloc(n * sizeof *order)))
    {
        for (int i = 0; i < n; i++) order[i] = sl_lib.songs_by_title[songs_sort == 1 ? n - 1 - i : i];
        if (songs_sort == 2) qsort(order, n, sizeof *order, cmp_song_added);
    }
    if (n && !order) lv_obj_set_style_pad_right(body, AZ_PAD, 0);   /* the rail's gutter */
    if (n)
    {
        /* the count, and the order beside it */
        char num[16], b[64];
        snprintf(b, sizeof b, sl_tr(n == 1 ? "%s SONG" : "%s SONGS"), sl_fmt_count(num, sizeof num, n));
        static const char *const names[] = { "A to Z", "Z to A", "Recently added", "Top rated" };
        count_row(body, b, names[songs_sort], songs_sort_cb);
    }
    struct song_list_view *v = song_list(body, order ? order : sl_lib.songs_by_title, n, order ? SL_LIST_CUSTOM : -1);
    if (v)
    {
        v->owned = order;
        struct az_state *r = !order ? az_rail(p, body, n, az_song_key, az_song_jump, v)
                           : (songs_rail_list = order, songs_rail_n = n,
                              az_rail_by(p, body, n, az_song_jump, v,
                                         songs_sort == 1 ? songs_za_group : songs_sort == 3 ? songs_rated_group : songs_added_group,
                                         songs_sort == 1 ? letter_name : songs_sort == 3 ? rated_name : added_name));
        if (r) { r->first = az_song_first; az_here(r); lv_obj_set_style_pad_right(body, AZ_PAD, 0); }
        else sl_scroll_indicator(body);   /* one group (every song added the same year): a scroll bar */
        /* Play all, Shuffle and the play menu in the header, as on Albums and Artists */
        play_menu_button(p, SEL_SONGS);
    }
    else free(order);
    if (replace) page_replace(p, true); else page_push(p);
}

static void card_row_cb(lv_event_t *e);
static void tone_page(void);
static void wf_share_cb(lv_event_t *e);
static void libjob_page(void);
static void card_row_open(intptr_t v);
static void sp_page(void);
static void eq_profiles_page(void);
static void reset_all_settings_page(void);
static void er_page(void);
static void saver_page(void);
static void usb_car_page(void);
static void turn_off_page(void);
static void screen_page(void);
static void accounts_page(void);
static void lang_time_page(void);
static void system_hub_page(void);
static void bugs_page(void);
static void reset_page(void);
static void status_bar_page(void);
static void music_look_page(void);
static void tone_controls_page(void);
static void rg_page(void);
static void stereo_page(void);
static void outputs_page(void);
static void dac_page(void);
static void signal_path_page(void);
static void time_date_page(void);
static void qp_sleep_page(void);
static void speed_card(lv_obj_t *body);
static void settings_layout_page(void);
static void sound_page(void);
static void buttons_page(void);
static void shortcuts_page(void);
static void battery_page(void);
static void lyrics_color_page(void);
static void sl_wifi_page(void);
#if defined(FIIO_M6_LINUX)
static void sl_wifi_cmd(const char *arg);
#endif
static void language_page(void);
static void text_size_page(void);
static void keyboards_page(void);
static void library_options_page(void);
static void lo_seps_page(void);
static void lo_folders_page(void);
static void lo_keep_page(void);
static const char *wf_row_text(void);
/* Text is laid out before the row knows its width (lists with an index
 * rail are narrower), so size the labels once it does: a right-to-left
 * title then ends before the chevron instead of under it. */
static void card_row_sized(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_target(e);
    for (uint32_t i = 0; i < 2 && i < lv_obj_get_child_count(r); i++)
    {
        lv_obj_t *l = lv_obj_get_child(r, i);
        /* a row with no subtitle has the chevron second: leave it be; the
         * words start their lead (18, or 76 after an icon) from the leading
         * edge, whichever side that is */
        if (lv_obj_check_type(l, &lv_label_class) && strcmp(lv_label_get_text(l), LV_SYMBOL_RIGHT)
            && strcmp(lv_label_get_text(l), LV_SYMBOL_LEFT))
            lv_obj_set_width(l, lv_obj_get_width(r) - LV_ABS(lv_obj_get_style_x(l, 0)) - 58);
    }
}
static bool sl_rtl(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; p && *p; p++)
    {
        if ((*p | 32) >= 'a' && (*p | 32) <= 'z') return false;
        if (*p >= 0xd6 && *p <= 0xdb) return true;         /* Hebrew, Arabic */
    }
    return false;
}
static lv_obj_t *card_row(lv_obj_t *parent, const char *t1, const char *t2, intptr_t ud)
{
    lv_obj_t *r = box(parent);
    lv_obj_add_style(r, &st_card, 0);
    lv_obj_add_style(r, &st_card_pr, LV_STATE_PRESSED);
    /* the lines' heights from the fonts in use, so every text size fits
     * (at Standard: a 31 px title at 14, a 23 px subtitle at 48, 86 tall) */
    int h1 = lv_font_get_line_height(&ss_semibold_23) + 3, h2 = lv_font_get_line_height(&ss_regular_18) + 1;
    int y2 = 14 + h1 + 3;
    lv_obj_set_size(r, lv_pct(100), t2 ? y2 + h2 + 15 : 20 + h1 + 19);
    lv_obj_set_style_margin_bottom(r, 8, 0);
    /* the hairline edge of the Settings panels (set_group()) */
    lv_obj_set_style_radius(r, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_border_color(r, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_border_opa(r, 36, 0);
    lv_obj_set_style_border_width(r, sl_zune() ? 0 : 1, 0);
    char up[96];
    /* Zune: its lists are words in bold capitals, nothing else on the row */
    lv_obj_t *a = text(r, sl_zune() ? sl_upper(sl_tr(t1), up, sizeof up) : t1, &ss_semibold_23, 0xffffff);
    sl_place(a, 18, t2 ? 14 : 20);
    lv_obj_set_width(a, W - 100);
    lv_obj_set_height(a, h1);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    sl_label_deep(a);
    if (t2)
    {
        lv_obj_t *b = text(r, t2, &ss_regular_18, C_SUB);
        sl_place(b, 18, y2);
        lv_obj_set_width(b, W - 100);
        lv_obj_set_height(b, h2);
        lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
        sl_label_deep(b);
        if (sl_rtl(t1)) lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_RIGHT, 0);
    }
    lv_obj_add_event_cb(r, card_row_sized, LV_EVENT_SIZE_CHANGED, NULL);
    if (!sl_zune())                     /* the Zune's words need no arrows */
    {
        lv_obj_t *ch = text(r, sl_chevron(), &sl_sym_18, C_DIM);
        sl_align(ch, LV_ALIGN_RIGHT_MID, -20, 0);
    }
    on_click(r, card_row_cb, (void *)ud);
    return r;
}

#include "sloppy_tags.inc"
static void q_add_many(const int *l, int n);
static void acts_head(int album, const char *title, const char *line);

/* long lists, made as shown */
/* A list of artist rows or a grid of covers too long to make whole: only
 * what is in view and a little either side exists, made again as it
 * scrolls, so ten thousand albums scroll as smoothly as ten. */
#define RV_SLOTS 16
struct row_view {
    lv_obj_t *body, *host, *rows[RV_SLOTS];
    int indexes[RV_SLOTS], count, pitch;
    lv_obj_t *(*make)(struct row_view *v, int k);
    int *list;                           /* what the rows are of, freed with the view */
    bool binding;
};
/* a card row's height with a second line, by the fonts in use (card_row) */
static int card_row_h(void)
{
    int h1 = lv_font_get_line_height(&ss_semibold_23) + 3, h2 = lv_font_get_line_height(&ss_regular_18) + 1;
    return 14 + h1 + 3 + h2 + 15;
}
static void row_view_bind(struct row_view *v)
{
    if (v->binding) return;
    v->binding = true;
    int first = (lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host)) / v->pitch - 3;
    if (first > v->count - RV_SLOTS) first = v->count - RV_SLOTS;
    if (first < 0) first = 0;
    for (int k = first; k < v->count && k < first + RV_SLOTS; k++)
    {
        int slot = k % RV_SLOTS;
        if (v->indexes[slot] == k && v->rows[slot]) continue;
        if (v->rows[slot]) lv_obj_delete(v->rows[slot]);
        v->rows[slot] = v->make(v, k);
        lv_obj_set_pos(v->rows[slot], 0, k * v->pitch);
        v->indexes[slot] = k;
    }
    v->binding = false;
}
static void row_view_scroll(lv_event_t *e) { row_view_bind(lv_event_get_user_data(e)); }
static struct row_view *artists_view;   /* Album artists' rows, for picking and Go to current song */
static void row_view_deleted(lv_event_t *e)
{
    struct row_view *v = lv_event_get_user_data(e);
    lv_obj_remove_event_cb_with_user_data(v->body, row_view_scroll, v);
    if (artists_view == v) artists_view = NULL;
    free(v->list);
    free(v);
}
static struct row_view *row_view_new(lv_obj_t *body, int count, lv_obj_t *(*make)(struct row_view *, int), int *list)
{
    struct row_view *v = calloc(1, sizeof *v);
    if (!v) { free(list); toast_warn("Not enough memory to show this list"); return NULL; }
    v->body = body; v->count = count; v->make = make; v->list = list;
    v->pitch = card_row_h() + 8;
    for (int i = 0; i < RV_SLOTS; i++) v->indexes[i] = -1;
    v->host = box(body);
    lv_obj_set_size(v->host, lv_pct(100), count * v->pitch);
    lv_obj_add_event_cb(v->host, row_view_deleted, LV_EVENT_DELETE, v);
    lv_obj_add_event_cb(body, row_view_scroll, LV_EVENT_SCROLL, v);
    lv_obj_update_layout(body);
    row_view_bind(v);
    return v;
}

/* The covers of an artist's, a genre's or a year's albums, two across,
 * made as they come into view. A second run of them (the albums an artist
 * is only on) can follow under a heading of its own. */
#define GV_SLOTS 16
struct grid_view {
    lv_obj_t *body, *host, *cells[GV_SLOTS];
    int indexes[GV_SLOTS];
    int *list, count, split;             /* list[0..split) then, under the heading, the rest */
    int cw, pitch, head_h;
    bool binding;
};
static int gv_y(const struct grid_view *v, int k)
{
    if (k < v->split) return (k / 2) * v->pitch;
    return ((v->split + 1) / 2) * v->pitch + v->head_h + ((k - v->split) / 2) * v->pitch;
}
static lv_obj_t *gv_cell(struct grid_view *v, int k)
{
    int a = v->list[k];
    const struct sl_album *al = &sl_lib.albums[a];
    lv_obj_t *cell = box(v->host);
    char b[80];
    album_caption(b, sizeof b, al, true);
    int th = lv_font_get_line_height(&ss_semibold_18) + 2, sh = lv_font_get_line_height(&ss_regular_16) + 1;
    lv_obj_set_size(cell, v->cw, v->pitch - 16);
    int col = (k < v->split ? k : k - v->split) % 2;
    if (sl_ui_rtl()) col = 1 - col;      /* Hebrew and Arabic: the first album on the right */
    lv_obj_set_pos(cell, col * (v->cw + 14), gv_y(v, k));
    album_badge(cover(cell, a, v->cw, true), a);
    lv_obj_t *t = text(cell, al->title, &ss_semibold_18, 0xffffff);
    lv_obj_set_size(t, v->cw, th);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    album_caption_align(t);
    sl_label_deep(t);
    lv_obj_set_pos(t, 0, v->cw + 8);
    if (b[0])
    {
        lv_obj_t *s = text(cell, b, &ss_regular_16, C_SUB);
        lv_obj_set_size(s, v->cw, sh);
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        album_caption_align(s);
        sl_label_deep(s);
        lv_obj_set_pos(s, 0, v->cw + 8 + th);
    }
    on_click(cell, album_open_cb, (void *)(intptr_t)a);
    lv_obj_add_event_cb(cell, album_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)(a << 1));   /* hold: its sheet */
    return cell;
}
static void grid_view_bind(struct grid_view *v)
{
    if (v->binding) return;
    v->binding = true;
    int y = lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host) - v->pitch;
    int lo = 0, hi = v->count;
    while (lo < hi) { int mid = (lo + hi) / 2; if (gv_y(v, mid) + v->pitch <= y) lo = mid + 1; else hi = mid; }
    int first = lo & ~1;                 /* a row starts on an even place in either run */
    if (first > v->split && ((first - v->split) & 1)) first--;
    if (first > v->count - GV_SLOTS) first = v->count - GV_SLOTS;
    if (first < 0) first = 0;
    for (int k = first; k < v->count && k < first + GV_SLOTS; k++)
    {
        int slot = k % GV_SLOTS;
        if (v->indexes[slot] == k && v->cells[slot]) continue;
        if (v->cells[slot]) lv_obj_delete(v->cells[slot]);
        v->cells[slot] = gv_cell(v, k);
        v->indexes[slot] = k;
    }
    v->binding = false;
}
static void grid_view_scroll(lv_event_t *e) { grid_view_bind(lv_event_get_user_data(e)); }
static void grid_view_deleted(lv_event_t *e)
{
    struct grid_view *v = lv_event_get_user_data(e);
    lv_obj_remove_event_cb_with_user_data(v->body, grid_view_scroll, v);
    free(v->list);
    free(v);
}
/* list (malloc'd, taken over): count albums, the first split of them, then
 * the rest under heading (NULL: one run) */
static struct grid_view *grid_view_new(lv_obj_t *body, int *list, int count, int split, const char *heading)
{
    struct grid_view *v = calloc(1, sizeof *v);
    if (!v) { free(list); toast_warn("Not enough memory to show albums"); return NULL; }
    v->body = body; v->list = list; v->count = count;
    v->split = heading && split < count ? split : count;
    v->cw = (W - 28 - 14) / 2;
    v->pitch = v->cw + 8 + lv_font_get_line_height(&ss_semibold_18) + 2 + lv_font_get_line_height(&ss_regular_16) + 1 + 6 + 16;
    for (int i = 0; i < GV_SLOTS; i++) v->indexes[i] = -1;
    v->host = box(body);
    lv_obj_set_width(v->host, lv_pct(100));
    if (v->split < count)
    {
        lv_obj_t *l = section(v->host, heading);
        lv_obj_update_layout(l);
        v->head_h = lv_obj_get_height(l) + 4;
        lv_obj_set_pos(l, 0, ((v->split + 1) / 2) * v->pitch);
    }
    lv_obj_set_height(v->host, count ? gv_y(v, count - 1) + v->pitch - 16 : 0);
    lv_obj_add_event_cb(v->host, grid_view_deleted, LV_EVENT_DELETE, v);
    lv_obj_add_event_cb(body, grid_view_scroll, LV_EVENT_SCROLL, v);
    lv_obj_update_layout(body);
    grid_view_bind(v);
    return v;
}

/* Play and Shuffle under a page's title, for any list of songs */
static void play_pair(lv_obj_t *body, lv_event_cb_t cb, intptr_t v, int top)
{
    lv_obj_t *pl = box(body);
    lv_obj_set_size(pl, lv_pct(100), 72);
    lv_obj_set_flex_flow(pl, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(pl, 12, 0);
    lv_obj_set_style_pad_hor(pl, 6, 0);
    lv_obj_set_style_pad_top(pl, top, 0);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(pl, LV_BASE_DIR_RTL, 0);   /* Hebrew and Arabic: Play, the first, on the right */
    lv_obj_t *play = pill(pl, LV_SYMBOL_PLAY "  Play", true, 0), *shuf = pill(pl, LV_SYMBOL_SHUFFLE "  Shuffle", false, 0);
    lv_obj_remove_event_cb(play, pill_cb);
    lv_obj_remove_event_cb(shuf, pill_cb);
    on_click(play, cb, (void *)(v << 1));
    on_click(shuf, cb, (void *)(v << 1 | 1));
}
/* a count and its word as one: no-break spaces, so a narrow line breaks
 * only at the dots (in Hebrew "58 דק'" had left דק' alone on a line) */
static const char *amount_kept(const char *s, char *b, size_t n)
{
    size_t k = 0;
    for (; *s && k + 3 <= n; s++)
    {
        if (*s == ' ') { b[k++] = '\xc2'; b[k++] = '\xa0'; }
        else b[k++] = *s;
    }
    b[k] = '\0';
    return b;
}
/* how much there is: "12 albums · 140 songs · 610 min" */
static lv_obj_t *amount_line(lv_obj_t *body, int albums, const int *tracks, int n_tracks)
{
    long long ms = 0;   /* 32 bits on the R1: past 596 hours it went negative */
    for (int i = 0; i < n_tracks; i++) ms += sl_lib.tracks[tracks[i]].len;
    char label[160], a1[40], a2[40], a3[32], k1[60], k2[60], k3[48];
    snprintf(label, sizeof label, "%s \xc2\xb7 %s \xc2\xb7 %s",
             amount_kept(sl_count(a1, sizeof a1, albums, "%s album", "%s albums"), k1, sizeof k1),
             amount_kept(sl_count(a2, sizeof a2, n_tracks, "%s song", "%s songs"), k2, sizeof k2),
             amount_kept(sl_count(a3, sizeof a3, (int)(ms / 60000), "%s min", "%s min"), k3, sizeof k3));
    lv_obj_t *m = text(body, label, &ss_regular_18, C_SUB);
    lv_obj_set_width(m, lv_pct(100));   /* the whole width: Hebrew and Arabic read it from the right edge */
    lv_obj_set_style_pad_hor(m, 6, 0);
    return m;
}

/* An artist's photo */
/* The artist's photo atop their page when a folder of theirs has one (artist.jpg; folder.jpg or
 * cover.jpg in their own folder), made on a thread and kept on the card (sloppy_art.c). */
/* the look it takes: 0 beside the amount line, 1 centred over it (as an
 * album's cover is over its words), 2 across the top, behind it */
static int artist_photo_look = 1;
/* a name as photo folders are matched: folded as search folds it, a
 * leading "the " and ASCII spaces and punctuation left out ("AC_DC" is
 * "AC/DC", "beatles" is "The Beatles"); len bytes of s */
static int artist_fold(const char *s, int len, char *out, int cap)
{
    const unsigned char *p = (const unsigned char *)s, *e = p + len;
    int n = 0;
    if (len > 4 && !strncasecmp(s, "the ", 4)) p += 4;
    while (p < e && *p)
    {
        unsigned char f[4];
        int fl;
        p += sl_q_fold_char(p, f, &fl);
        if (fl == 1 && f[0] < 0x80 && !isalnum(f[0])) continue;
        if (n + fl >= cap) break;
        memcpy(out + n, f, (size_t)fl);
        n += fl;
    }
    out[n] = '\0';
    return n;
}
/* a disc's folder: "CD1", "CD 2", "Disc 1", "Disk2" */
static bool artist_disc_dir(const char *s, int len)
{
    int k = len > 4 && (!strncasecmp(s, "disc", 4) || !strncasecmp(s, "disk", 4)) ? 4 : len > 2 && !strncasecmp(s, "cd", 2) ? 2 : 0;
    if (!k) return false;
    while (k < len && (s[k] == ' ' || s[k] == '_' || s[k] == '-')) k++;
    if (k == len) return false;
    while (k < len && isdigit((unsigned char)s[k])) k++;
    return k == len;
}
/* where the last name in p[0, end) starts */
static int artist_last(const char *p, int end)
{
    while (end > 0 && p[end - 1] != '/') end--;
    return end;
}
/* a folder as the first len bytes of sl_lib.dirs[d] */
struct artist_at { int d, len; };
static bool artist_at_has(const struct artist_at *l, int n, int d, int len)
{
    for (int i = 0; i < n; i++)
        if (l[i].len == len && !strncmp(sl_lib.dirs[l[i].d], sl_lib.dirs[d], (size_t)len)) return true;
    return false;
}
/* Where an artist's photo may be, from the library alone: their first 64 albums' folders (a disc's
 * parent). A parent named for them also counts folder.* and cover.*; otherwise only artist.*; a library
 * root or genre folder never counts. Own folders first, SL_ARTIST_DIRS at most; name hash in *key. */
static int artist_dirs(const char *name, const int *albums, int n, char dirs[][MAX_PATH], bool *own, uint32_t *key)
{
    char want[96], got[96];
    struct artist_at mine[SL_ARTIST_DIRS], named[SL_ARTIST_DIRS], plain[2];
    int wl = artist_fold(name, (int)strlen(name), want, sizeof want), nm = 0, nn = 0, np = 0, k = 0;
    if (!wl) return 0;
    *key = 2166136261u;
    for (int i = 0; i < wl; i++) *key = (*key ^ (unsigned char)want[i]) * 16777619u;
    for (int i = 0; i < n && i < 64; i++)
    {
        const struct sl_album *al = &sl_lib.albums[albums[i]];
        if (al->n_tracks <= 0 || !sl_lib.tracks[al->tracks[0]].file) continue;
        int d = (int)sl_lib.tracks[al->tracks[0]].dir;
        const char *p = sl_lib.dirs[d];
        int end = (int)strlen(p) - 1, s;   /* the album folder's name is p[s, end) */
        if (end <= 0) continue;
        s = artist_last(p, end);
        if (s > 1 && artist_disc_dir(p + s, end - s)) { end = s - 1; s = artist_last(p, end); }
        int ps = s > 1 ? artist_last(p, s - 1) : 0;   /* and its parent's p[ps, s - 1) */
        if (s > 1 && artist_fold(p + ps, s - 1 - ps, got, sizeof got) == wl && !memcmp(got, want, (size_t)wl))
        {
            if (nm < SL_ARTIST_DIRS && !artist_at_has(mine, nm, d, s)) mine[nm++] = (struct artist_at){ d, s };
        }
        else if (artist_fold(p + s, end - s, got, sizeof got) == wl && !memcmp(got, want, (size_t)wl))
        {
            if (nn < SL_ARTIST_DIRS && !artist_at_has(named, nn, d, end + 1)) named[nn++] = (struct artist_at){ d, end + 1 };
        }
        else if (np < 2 && !artist_at_has(plain, np, d, end + 1)) plain[np++] = (struct artist_at){ d, end + 1 };
    }
    if (nm || nn) np = 0;
    for (int i = 0; i < nm + nn + np && k < SL_ARTIST_DIRS; i++)
    {
        const struct artist_at *a = i < nm ? &mine[i] : i < nm + nn ? &named[i - nm] : &plain[i - nm - nn];
        int len = a->len < MAX_PATH ? a->len : MAX_PATH - 1;
        memcpy(dirs[k], sl_lib.dirs[a->d], (size_t)len);
        dirs[k][len] = '\0';
        own[k++] = i < nm;
    }
    return k;
}
/* the page's photo: asked for on opening, its pixels the page's own and
 * freed with it */
struct artist_photo {
    lv_obj_t *body, *amount;
    lv_timer_t *timer;
    lv_image_dsc_t dsc;
    uint8_t *px;
    uint32_t key, born;
    int n, w, h, shape, tries;
    bool started;                        /* a job of ours is with the thread */
    bool own[SL_ARTIST_DIRS];
    char dirs[SL_ARTIST_DIRS][MAX_PATH];
};
static void artist_photo_gone(lv_event_t *e)
{
    struct artist_photo *ap = lv_event_get_user_data(e);
    if (ap->timer) lv_timer_delete(ap->timer);
    if (ap->started) sl_artist_photo_drop(ap->key);
    if (ap->px) { lv_image_cache_drop(&ap->dsc); free(ap->px); }
    free(ap);
}
static void artist_photo_fade(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void artist_photo_grow(void *o, int32_t v) { lv_obj_set_height(o, v); }
static int artist_photo_ask(struct artist_photo *ap)
{
    const char *d[SL_ARTIST_DIRS];
    for (int i = 0; i < ap->n; i++) d[i] = ap->dirs[i];
    int r = sl_artist_photo_start(ap->key, d, ap->own, ap->n, ap->w, ap->h, ap->shape);
    ap->started = r == SL_PIC_STARTED;
    return r;
}
/* The photo: at once while the page slides in; if decoded later, grown in and faded up so what is
 * under it moves rather than jumps, or, when scrolled down, put above with the view left in place */
static void artist_photo_show(struct artist_photo *ap, uint8_t *px, int w, int h)
{
    ap->px = px;
    memset(&ap->dsc, 0, sizeof ap->dsc);
    ap->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    ap->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    ap->dsc.header.w = w;
    ap->dsc.header.h = h;
    ap->dsc.header.stride = w * 2;
    ap->dsc.data = px;
    ap->dsc.data_size = (uint32_t)w * h * 3;
    lv_obj_t *m = ap->amount, *last = lv_obj_get_child(ap->body, -1);
    int was = lv_obj_get_y(last);
    lv_obj_t *hold = box(ap->body);
    lv_obj_move_to_index(hold, 0);
    lv_obj_t *img = lv_image_create(hold);
    lv_image_set_src(img, &ap->dsc);
    lv_obj_add_flag(img, LV_OBJ_FLAG_EVENT_BUBBLE);
    if (artist_photo_look == 0)
    {
        /* beside the amount line, at the reading edge */
        lv_obj_set_size(hold, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(hold, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(hold, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(hold, 16, 0);
        lv_obj_set_style_pad_hor(hold, 6, 0);
        lv_obj_set_style_pad_ver(hold, 6, 0);
        if (sl_ui_rtl()) lv_obj_set_style_base_dir(hold, LV_BASE_DIR_RTL, 0);
        lv_obj_set_parent(m, hold);
        lv_obj_set_style_pad_hor(m, 0, 0);
        lv_obj_set_flex_grow(m, 1);
        lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    }
    else if (artist_photo_look == 1)
    {
        /* centred over it, as an album's cover is over its words */
        lv_obj_set_size(hold, lv_pct(100), h + 12 + 14);
        lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 12);
        lv_obj_set_width(m, lv_pct(100));
        lv_obj_set_style_pad_hor(m, 6, 0);
        lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    }
    else
    {
        /* across the top edge to edge (the body is inset), fading into
         * the page under the amount line */
        lv_obj_set_size(hold, W, h);
        lv_obj_set_style_translate_x(hold, -SL_GUTTER, 0);
        lv_obj_set_style_margin_top(hold, -SL_SP_XS, 0);
        lv_obj_set_style_margin_bottom(hold, 6, 0);
        /* the photo's own alpha falls from a third of the way down to none at its foot, so it
         * meets whatever the page is: a box of the page's colour over it drew a line at its foot
         * in light, and its gradient stepped in stripes; a 4x4 dither, a step either way, breaks them */
        static const int8_t dith[4][4] = { { -8, 0, -6, 2 }, { 4, -4, 6, -2 }, { -5, 3, -7, 1 }, { 7, -1, 5, -3 } };
        uint8_t *a = px + (size_t)w * h * 2;
        int y0 = h / 3;
        for (int y = y0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                int v = 255 * (h - 1 - y) / (h - 1 - y0) + (y < h - 1 ? dith[y & 3][x & 3] : 0);
                a[(size_t)y * w + x] = (uint8_t)LV_CLAMP(0, v, 255);
            }
        lv_obj_set_parent(m, hold);
        lv_obj_set_width(m, W - 2 * SL_GUTTER);
        lv_obj_set_style_pad_hor(m, 6, 0);
        lv_obj_set_style_text_color(m, lv_color_hex(C_TEXT), 0);
        lv_obj_set_style_text_align(m, sl_ui_rtl() ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(m, LV_ALIGN_BOTTOM_MID, 0, -10);
    }
    lv_obj_update_layout(ap->body);
    if (lv_tick_elaps(ap->born) <= SL_T_PAGE) return;   /* it slides in with the page */
    if (lv_obj_get_scroll_y(ap->body) > 0)
    {
        lv_obj_scroll_by(ap->body, 0, was - lv_obj_get_y(last), LV_ANIM_OFF);
        return;
    }
    int full = lv_obj_get_height(hold);
    lv_obj_set_height(hold, 0);
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, hold);
    lv_anim_set_values(&an, 0, full);
    lv_anim_set_duration(&an, SL_T_SLOW);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&an, artist_photo_grow);
    lv_anim_start(&an);
    lv_anim_set_var(&an, img);
    lv_anim_set_values(&an, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_exec_cb(&an, artist_photo_fade);
    lv_anim_start(&an);
}
static void artist_photo_poll(lv_timer_t *t)
{
    struct artist_photo *ap = lv_timer_get_user_data(t);
    uint8_t *px = NULL;
    int w = 0, h = 0, got;
    if (ap->started) got = sl_artist_photo_poll(ap->key, &px, &w, &h);
    else
    {
        int r = artist_photo_ask(ap);   /* busy with another artist's: asked again */
        got = r == SL_PIC_STARTED || r == SL_PIC_BUSY ? 0 : -1;
    }
    if (got == 0 && ++ap->tries < 600) return;   /* for up to 30 s */
    lv_timer_delete(t);
    ap->timer = NULL;
    if (got == 0 && ap->started) sl_artist_photo_drop(ap->key);
    ap->started = false;
    if (got == 1) artist_photo_show(ap, px, w, h);
}
/* the photo of the artist name, from the folders of albums[0..n), over
 * (or beside) the page's amount line once it comes */
static void artist_photo(lv_obj_t *body, lv_obj_t *amount, const char *name, const int *albums, int n)
{
    struct artist_photo *ap = calloc(1, sizeof *ap);
    if (!ap) return;
    ap->n = artist_dirs(name, albums, n, ap->dirs, ap->own, &ap->key);
    if (!ap->n) { free(ap); return; }
    ap->body = body;
    ap->amount = amount;
    ap->born = lv_tick_get();
    ap->w = artist_photo_look == 2 ? W : artist_photo_look == 0 ? 104 : 176;
    ap->h = artist_photo_look == 2 ? 240 : ap->w;
    /* round, but square in Zule, whose corners are all square; across
     * the top, dimmed when bright where the words on it are light */
    ap->shape = artist_photo_look == 2 ? (sl_theme() == 1 ? SL_ARTIST_PLAIN : SL_ARTIST_DIMMED)
              : sl_zune() ? SL_ARTIST_PLAIN : SL_ARTIST_ROUND;
    artist_photo_ask(ap);
    ap->timer = lv_timer_create(artist_photo_poll, 50, ap);
    lv_obj_add_event_cb(body, artist_photo_gone, LV_EVENT_DELETE, ap);
}

/* Album artists */
/* An album artist's page: every album of theirs, oldest first */
/* how many albums the artist at k0 (of albums_by_artist) has */
static int artist_span(int k0)
{
    int n = 0;
    if (k0 < 0 || k0 >= sl_lib.n_albums) return 0;
    const char *name = sl_lib.albums[sl_lib.albums_by_artist[k0]].artist;
    while (k0 + n < sl_lib.n_albums && !strcasecmp(sl_lib.albums[sl_lib.albums_by_artist[k0 + n]].artist, name)) n++;
    return n;
}
/* the songs of n albums, album by album; the caller frees the list */
static int albums_tracks(const int *albums, int n, int **out)
{
    int total = 0, at = 0;
    for (int i = 0; i < n; i++) total += sl_lib.albums[albums[i]].n_tracks;
    *out = total ? malloc((size_t)total * sizeof **out) : NULL;
    if (!*out) return 0;
    for (int i = 0; i < n; i++)
    {
        const struct sl_album *al = &sl_lib.albums[albums[i]];
        memcpy(*out + at, al->tracks, (size_t)al->n_tracks * sizeof **out);
        at += al->n_tracks;
    }
    return total;
}
static void artist_play_cb(lv_event_t *e)
{
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    int k0 = (int)(v >> 1), *tracks;
    int total = albums_tracks(sl_lib.albums_by_artist + k0, artist_span(k0), &tracks);
    if (total && play_list(tracks, total, 0, v & 1)) np_show_auto();
    free(tracks);
}
static void artist_page(int k0)
{
    int n = artist_span(k0);
    if (!n) return;
    const char *name = sl_lib.albums[sl_lib.albums_by_artist[k0]].artist;
    lv_obj_t *p, *body = page_new(name, &p);
    int *tracks, total = albums_tracks(sl_lib.albums_by_artist + k0, n, &tracks);
    lv_obj_t *m = amount_line(body, n, tracks, total);
    free(tracks);
    artist_photo(body, m, name, sl_lib.albums_by_artist + k0, n);
    play_pair(body, artist_play_cb, k0, 10);
    section(body, "ALBUMS");
    int *list = malloc((size_t)n * sizeof *list);
    if (list)
    {
        memcpy(list, sl_lib.albums_by_artist + k0, (size_t)n * sizeof *list);
        grid_view_new(body, list, n, n, NULL);
    }
    lv_obj_set_user_data(p, (void *)(intptr_t)(PG_ARTIST | k0));
    page_push(p);
}

/* The album artists, A to Z: a row each, made as the list scrolls. The
 * list keeps where each one's albums start in albums_by_artist. */
static int *aa_starts;                  /* the shown list's, while it is up */
static int aa_n;
static const char *az_artist_key(int i) { return sl_lib.albums[sl_lib.albums_by_artist[aa_starts[i]]].artist; }
static void az_artist_jump(struct az_state *r, int i, bool final)
{
    (void)r; (void)final;
    if (artists_view) lv_obj_scroll_to_y(artists_view->body, lv_obj_get_y(artists_view->host) + i * artists_view->pitch, LV_ANIM_OFF);
}
static int az_artist_first(struct az_state *r)
{
    (void)r;
    if (!artists_view) return 0;
    return (lv_obj_get_scroll_y(artists_view->body) - lv_obj_get_y(artists_view->host) + artists_view->pitch / 2) / artists_view->pitch;
}
static lv_obj_t *aa_row(struct row_view *v, int i)
{
    int k = v->list[i], n = artist_span(k), songs = 0;
    for (int j = 0; j < n; j++) songs += sl_lib.albums[sl_lib.albums_by_artist[k + j]].n_tracks;
    char b[96], a1[40], a2[40];
    snprintf(b, sizeof b, "%s · %s", sl_count(a1, sizeof a1, n, "%s album", "%s albums"), sl_count(a2, sizeof a2, songs, "%s song", "%s songs"));
    lv_obj_t *r = card_row(v->host, sl_lib.albums[sl_lib.albums_by_artist[k]].artist, b, (intptr_t)(0x10000 | k));
    /* the row knows its artist (k + 1): picking, and a hold for its sheet */
    lv_obj_set_user_data(r, (void *)(intptr_t)(k + 1));
    lv_obj_remove_event_cb(r, card_row_cb);   /* picking takes the tap before the row opens */
    lv_obj_add_event_cb(r, sel_artist_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(r, card_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(0x10000 | k));
    lv_obj_add_event_cb(r, artist_long_cb, LV_EVENT_LONG_PRESSED, NULL);
    if (sel_kind_on(SEL_ARTISTS)) sel_artist_mark(r, k);
    return r;
}
static void aa_list_deleted(lv_event_t *e)
{
    if (lv_event_get_user_data(e) != aa_starts) return;
    aa_starts = NULL;
    aa_n = 0;
}
static void artists_page(void)
{
    lv_obj_t *p, *body = page_new("Album artists", &p);
    int n = 0, *starts = malloc(((size_t)sl_lib.n_albums + 1) * sizeof *starts);
    for (int k = 0; starts && k < sl_lib.n_albums; k += artist_span(k)) starts[n++] = k;
    if (!n)
    {
        free(starts);
        lib_empty(body, "No artists in your library yet.");
    }
    else
    {
        char b[48];
        lv_obj_set_style_pad_right(body, AZ_PAD, 0);
        section(body, sl_count(b, sizeof b, n, "%s ALBUM ARTIST", "%s ALBUM ARTISTS"));
        struct row_view *v = row_view_new(body, n, aa_row, starts);
        if (v)
        {
            artists_view = v;
            aa_starts = starts; aa_n = n;
            lv_obj_add_event_cb(v->host, aa_list_deleted, LV_EVENT_DELETE, starts);
            struct az_state *r = az_rail(p, body, n, az_artist_key, az_artist_jump, NULL);
            if (r) { r->first = az_artist_first; az_here(r); }
            play_menu_button(p, SEL_ARTISTS);
        }
    }
    page_push(p);
}

/* Artists */
/* Everyone a song names, one by one when a tag names several: the albums
 * they're on, theirs first; Play plays only their songs. */
static void tartist_play_cb(lv_event_t *e)
{
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    int *l, n = tg_artist_tracks((int)(v >> 1), &l);
    if (n && play_list(l, n, 0, v & 1)) np_show_auto();
    free(l);
}
static void tartist_page(int id)
{
    if (!tg_ready() || id < 0 || id >= tgx.n) return;
    lv_obj_t *p, *body = page_new(TG_NAME(id), &p);
    int *l, n = tg_artist_tracks(id, &l), albums = tg_albums_of(id), mine = tgx.mine[id];
    lv_obj_t *m = amount_line(body, albums, l, n);
    free(l);
    artist_photo(body, m, TG_NAME(id), tgx.alb + tgx.first[id], mine);   /* their own albums' folders, not those they appear on */
    play_pair(body, tartist_play_cb, id, 10);
    section(body, mine ? "ALBUMS" : "APPEARS ON");
    int *list = malloc((size_t)(albums ? albums : 1) * sizeof *list);
    if (list)
    {
        memcpy(list, tgx.alb + tgx.first[id], (size_t)albums * sizeof *list);
        grid_view_new(body, list, albums, mine ? mine : albums, "APPEARS ON");
    }
    lv_obj_set_user_data(p, (void *)(intptr_t)(PG_TARTIST | id));
    page_push(p);
}
static void tartist_open_cb(lv_event_t *e) { tartist_page((int)(intptr_t)lv_event_get_user_data(e)); }
/* hold an artist: play, shuffle, queue or keep their songs */
static void tartist_act_cb(lv_event_t *e)
{
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    int id = (int)(v >> 3), k = (int)(v & 7), *l, n;
    acts_close();
    n = tg_artist_tracks(id, &l);
    if (k <= 1) { if (n && play_list(l, n, 0, k == 1)) np_show_auto(); }
    else if (k == 2) q_add_many(l, n);
    else if (n) pl_open_many(l, n);
    free(l);
}
static void tartist_long_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    lv_indev_wait_release(lv_indev_active());
    if (!tg_ready() || id < 0 || id >= tgx.n || tg_albums_of(id) < 1) return;
    acts_begin();
    char b[96], a1[40], a2[40];
    snprintf(b, sizeof b, "%s · %s", sl_count(a1, sizeof a1, tg_albums_of(id), "%s album", "%s albums"),
             sl_count(a2, sizeof a2, tgx.songs[id], "%s song", "%s songs"));
    acts_head(tgx.alb[tgx.first[id]], TG_NAME(id), b);
    intptr_t v = (intptr_t)id << 3;
    acts_row_cb(LV_SYMBOL_PLAY, "Play", tartist_act_cb, v | 0);
    acts_row_cb(LV_SYMBOL_SHUFFLE, "Shuffle", tartist_act_cb, v | 1);
    acts_row_cb(LV_SYMBOL_LIST, "Add to queue", tartist_act_cb, v | 2);
    acts_row_cb(LV_SYMBOL_PLUS, "Add to playlist", tartist_act_cb, v | 3);
    acts_show();
}
static struct row_view *tartists_view;
static lv_obj_t *tartist_row(struct row_view *v, int i)
{
    int id = tgx.order[i];
    char b[96], a1[40], a2[40];
    snprintf(b, sizeof b, "%s · %s", sl_count(a1, sizeof a1, tg_albums_of(id), "%s album", "%s albums"),
             sl_count(a2, sizeof a2, tgx.songs[id], "%s song", "%s songs"));
    lv_obj_t *r = card_row(v->host, TG_NAME(id), b, 0);
    lv_obj_remove_event_cb(r, card_row_cb);
    on_click(r, tartist_open_cb, (void *)(intptr_t)id);
    lv_obj_add_event_cb(r, tartist_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)id);
    return r;
}
static const char *az_tartist_key(int i) { return TG_NAME(tgx.order[i]); }
static void az_tartist_jump(struct az_state *r, int i, bool final)
{
    (void)r; (void)final;
    if (tartists_view) lv_obj_scroll_to_y(tartists_view->body, lv_obj_get_y(tartists_view->host) + i * tartists_view->pitch, LV_ANIM_OFF);
}
static int az_tartist_first(struct az_state *r)
{
    (void)r;
    if (!tartists_view) return 0;
    return (lv_obj_get_scroll_y(tartists_view->body) - lv_obj_get_y(tartists_view->host) + tartists_view->pitch / 2) / tartists_view->pitch;
}
static void tartists_deleted(lv_event_t *e) { if (lv_event_get_user_data(e) == tartists_view) tartists_view = NULL; }
/* Play in order, Shuffle, or the play menu: every artist's songs, A to Z */
static void tartists_play_cb(lv_event_t *e)
{
    bool shuffle = (intptr_t)lv_event_get_user_data(e) & 1;
    int *l = malloc(((size_t)sl_lib.n_tracks + 1) * sizeof *l), n = 0;
    uint8_t *seen = calloc((size_t)sl_lib.n_tracks + 1, 1);
    for (int i = 0; l && seen && tg_ready() && i < tgx.listed; i++)
    {
        int *t, m = tg_artist_tracks(tgx.order[i], &t);
        for (int j = 0; j < m; j++) if (!seen[t[j]]) { seen[t[j]] = 1; l[n++] = t[j]; }
        free(t);
    }
    if (n && play_list(l, n, 0, shuffle)) np_show_auto();
    free(l); free(seen);
}
static void tartists_page(void)
{
    lv_obj_t *p, *body = page_new("Artists", &p);
    lv_obj_set_user_data(p, (void *)(intptr_t)PG_TAGS);
    int n = tg_n_artists();
    if (!tg_ready() && sl_lib.n_albums) sl_empty(body, IC_ARTISTS, 96, "Not enough memory to list artists one by one.",
                                                 "Album artists still lists them by album.", 56);
    else if (!n) lib_empty(body, "No artists in your library yet.");
    else
    {
        char b[48];
        lv_obj_set_style_pad_right(body, AZ_PAD, 0);
        section(body, sl_count(b, sizeof b, n, "%s ARTIST", "%s ARTISTS"));
        struct row_view *v = row_view_new(body, n, tartist_row, NULL);
        if (v)
        {
            tartists_view = v;
            lv_obj_add_event_cb(v->host, tartists_deleted, LV_EVENT_DELETE, v);
            struct az_state *r = az_rail(p, body, n, az_tartist_key, az_tartist_jump, NULL);
            if (r) { r->first = az_tartist_first; az_here(r); }
            header_button(p, LV_SYMBOL_SHUFFLE, tartists_play_cb, (void *)1);   /* as Album artists has them, less picking */
            header_button(p, LV_SYMBOL_PLAY, tartists_play_cb, (void *)0);
        }
    }
    page_push(p);
}

/* genres, years, decades */
/* The albums of one genre, one year or one decade, as an artist's are.
 * The key: 0x30000 | the genre's place A to Z, 0x40000 | the year, or
 * 0x50000 | the decade's first year. */
static int fav_albums(int **out);
static int hist_recent_albums(int *albums, int max);
#define RECENT_ALBUMS 200
static int group_albums(intptr_t key, int **out)
{
    *out = NULL;
    int kind = (int)(key & 0xf0000), k = (int)(key & 0xffff), n = 0;
    if (kind == 0x60000) return fav_albums(out);
    if (kind == 0x70000)
    {
        if (!(*out = malloc(RECENT_ALBUMS * sizeof **out))) return 0;
        return hist_recent_albums(*out, RECENT_ALBUMS);
    }
    if (kind == 0x30000)
    {
        if (!tg_ready() || k >= tgx.ng) return 0;
        n = tgx.gfirst[k + 1] - tgx.gfirst[k];
        if (!(*out = malloc((size_t)(n ? n : 1) * sizeof **out))) return 0;
        memcpy(*out, tgx.galb + tgx.gfirst[k], (size_t)n * sizeof **out);
        return n;
    }
    if (!(*out = malloc(((size_t)sl_lib.n_albums + 1) * sizeof **out))) return 0;
    for (int i = 0; i < sl_lib.n_albums; i++)
    {
        int a = sl_lib.albums_by_title[i], y = sl_lib.albums[a].year;
        if (kind == 0x40000 ? y == k : y > 0 && y / 10 * 10 == k) (*out)[n++] = a;
    }
    return n;
}
/* Play or Shuffle a genre, a year or a decade: every song of its albums */
static void group_play_cb(lv_event_t *e)
{
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    int *list, n = group_albums(v >> 1, &list), *tracks;
    int total = albums_tracks(list, n, &tracks);
    if (total && play_list(tracks, total, 0, v & 1)) np_show_auto();
    free(list);
    free(tracks);
}
static void group_page(intptr_t key)
{
    int *list, n = group_albums(key, &list);
    int kind = (int)(key & 0xf0000), k = (int)(key & 0xffff);
    bool own = kind == 0x60000 || kind == 0x70000;   /* yours: a page even with nothing on it yet */
    if (!list) { toast_warn("Not enough memory to show albums"); return; }
    if (!n && !own) { free(list); return; }
    char title[24];
    const char *name = kind == 0x30000 ? TG_GNAME(k) : kind == 0x60000 ? "Favourite albums" : kind == 0x70000 ? "Recently played" : title;
    snprintf(title, sizeof title, kind == 0x50000 ? "%ds" : "%d", k);
    lv_obj_t *p, *body = page_new(name, &p);
    if (kind == 0x30000) lv_obj_set_user_data(p, (void *)(intptr_t)PG_TAGS);   /* its Play asks the genres again */
    if (!n)
    {
        free(list);
        if (kind == 0x60000) sl_empty(body, IC_HEART, 96, "No favourite albums yet",
                                      "Tap the heart on an album's page, or hold its cover and choose Add to favourites.", 56);
        else sl_empty(body, IC_ALBUMS, 96, "Nothing played yet", "The albums you play show up here, the latest first.", 56);
        page_push(p);
        return;
    }
    int songs = 0;
    for (int i = 0; i < n; i++) songs += sl_lib.albums[list[i]].n_tracks;
    if (songs && kind != 0x70000) play_pair(body, group_play_cb, key, 4);
    char label[48];
    section(body, sl_count(label, sizeof label, n, "%s ALBUM", "%s ALBUMS"));
    grid_view_new(body, list, n, n, NULL);
    page_push(p);
}
/* A list of genres or years: a row each, made as it scrolls */
static lv_obj_t *genre_row(struct row_view *v, int k)
{
    char b[40];
    sl_count(b, sizeof b, tgx.gfirst[k + 1] - tgx.gfirst[k], "%s album", "%s albums");
    (void)v;
    return card_row(v->host, TG_GNAME(k), b, (intptr_t)(0x30000 | k));
}
/* Every genre in the library, with how many albums carry it; "Rock; Pop"
 * counts for both (Library options) */
static void genres_page(void)
{
    lv_obj_t *p, *body = page_new("Genres", &p);
    lv_obj_set_user_data(p, (void *)(intptr_t)PG_TAGS);
    int n = tg_ready() ? tgx.ng : 0;
    if (!n) lib_empty(body, "No genres in your library yet.");
    else
    {
        char b[40];
        section(body, sl_count(b, sizeof b, n, "%s GENRE", "%s GENRES"));
        row_view_new(body, n, genre_row, NULL);
        sl_scroll_indicator(body);
    }
    page_push(p);
}
/* Years: a row a year, newest first, or a row a decade; the order chip
 * switches, and the choice is kept */
static int cmp_year_desc(const void *a, const void *b) { return *(const int *)b - *(const int *)a; }
static lv_obj_t *year_row(struct row_view *v, int k)
{
    int y = v->list[2 * k], c = v->list[2 * k + 1];
    char t[16], b[40];
    bool dec = global_settings.sloppy_years_decades;
    snprintf(t, sizeof t, dec ? "%ds" : "%d", y);
    sl_count(b, sizeof b, c, "%s album", "%s albums");
    return card_row(v->host, t, b, (intptr_t)((dec ? 0x50000 : 0x40000) | y));
}
static void years_page_at(bool replace);
static void years_view_pick(int k)
{
    if (k == global_settings.sloppy_years_decades) return;
    global_settings.sloppy_years_decades = k;
    settings_save();
    years_page_at(true);
}
static void years_view_cb(lv_event_t *e)
{
    (void)e;
    static const char *const names[] = { "By year", "By decade" };
    sort_sheet(names, 2, global_settings.sloppy_years_decades ? 1 : 0, years_view_pick);
}
static void years_page_at(bool replace)
{
    lv_obj_t *p, *body = page_new("Years", &p);
    bool dec = global_settings.sloppy_years_decades;
    /* each year (or decade) with an album, and how many: pairs in one list */
    int *years = malloc(((size_t)sl_lib.n_albums + 1) * sizeof *years), n = 0;
    if (years)
    {
        for (int i = 0; i < sl_lib.n_albums; i++)
            if (sl_lib.albums[i].year > 0) years[n++] = dec ? sl_lib.albums[i].year / 10 * 10 : sl_lib.albums[i].year;
        qsort(years, n, sizeof *years, cmp_year_desc);
    }
    int *pairs = years ? malloc(((size_t)n + 1) * 2 * sizeof *pairs) : NULL, m = 0;
    for (int i = 0; pairs && i < n; i++)
    {
        if (m && pairs[2 * (m - 1)] == years[i]) { pairs[2 * (m - 1) + 1]++; continue; }
        pairs[2 * m] = years[i]; pairs[2 * m + 1] = 1; m++;
    }
    free(years);
    if (!m) { free(pairs); lib_empty(body, "No years in your library yet."); }
    else
    {
        static const char *const names[] = { "By year", "By decade" };
        char b[48];
        sl_count(b, sizeof b, m, dec ? "%s DECADE" : "%s YEAR", dec ? "%s DECADES" : "%s YEARS");
        count_row(body, b, names[dec], years_view_cb);
        row_view_new(body, m, year_row, pairs);
        sl_scroll_indicator(body);
    }
    if (replace) page_replace(p, true); else page_push(p);
}
static void years_page(void) { years_page_at(false); }

/* favourite and recent albums */
/* Favourite albums: a heart on the album's page, or Add to favourites on
 * its sheet. Kept on the card by name, "artist<TAB>title" a line, so they
 * outlast a rescan; newest first. */
#define FAV_FILE ROCKBOX_DIR "/gabagool/favourite_albums.txt"
#define FAV_MAX 4096
static char *fav_buf;
static const char *fav_artist[FAV_MAX], *fav_title[FAV_MAX];
static int fav_n = -1;                  /* -1: not read yet */
static void fav_load(void)
{
    if (fav_n >= 0) return;
    fav_n = 0;
    int fd = open(FAV_FILE, O_RDONLY);
    if (fd < 0) return;
    off_t size = lseek(fd, 0, SEEK_END);
    if (size > 0 && size < 1024 * 1024 && lseek(fd, 0, SEEK_SET) == 0 && (fav_buf = malloc((size_t)size + 1)))
    {
        ssize_t got = read(fd, fav_buf, (size_t)size);
        fav_buf[got > 0 ? got : 0] = '\0';
        for (char *p = fav_buf; *p && fav_n < FAV_MAX; )
        {
            char *e = p + strcspn(p, "\n"), *tab = memchr(p, '\t', (size_t)(e - p));
            bool last = !*e;
            *e = '\0';
            if (tab) { *tab = '\0'; fav_artist[fav_n] = p; fav_title[fav_n++] = tab + 1; }
            if (last) break;
            p = e + 1;
        }
    }
    close(fd);
}
static int fav_find(int a)
{
    fav_load();
    if (a < 0 || a >= sl_lib.n_albums) return -1;
    const struct sl_album *al = &sl_lib.albums[a];
    for (int i = 0; i < fav_n; i++) if (!strcmp(fav_title[i], al->title) && !strcmp(fav_artist[i], al->artist)) return i;
    return -1;
}
static bool fav_has(int a) { return fav_find(a) >= 0; }
static unsigned fav_hash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }
static void fav_set(int a, bool on)
{
    int at = fav_find(a);
    if ((at >= 0) == on || a < 0 || a >= sl_lib.n_albums) return;
    const struct sl_album *al = &sl_lib.albums[a];
    if (on && fav_n >= FAV_MAX) { toast("That's as many favourite albums as there can be"); return; }
    size_t total = 0;
    for (int i = 0; i <= fav_n; i++)
    {
        if (i == at || (i == fav_n && !on)) continue;
        const char *ar = i < fav_n ? fav_artist[i] : al->artist;
        const char *ti = i < fav_n ? fav_title[i] : al->title;
        total += strlen(ar) + 1 + strlen(ti) + 1;
    }
    char *wire = malloc(total + 1);
    char *mem = malloc(total + 1);
    if (!wire || !mem) { free(wire); free(mem); toast_warn("Could not save that. Check the card."); return; }
    size_t off = 0;
    for (int i = 0; i <= fav_n; i++)
    {
        if (i == at || (i == fav_n && !on)) continue;
        const char *ar = i < fav_n ? fav_artist[i] : al->artist;
        const char *ti = i < fav_n ? fav_title[i] : al->title;
        size_t alen = strlen(ar), tlen = strlen(ti);
        memcpy(wire + off, ar, alen); off += alen;
        wire[off++] = '\t';
        memcpy(wire + off, ti, tlen); off += tlen;
        wire[off++] = '\n';
    }
    wire[off] = '\0';
    memcpy(mem, wire, off + 1);
    bool ok = sl_atomic_write(FAV_FILE, wire, off);
    free(wire);
    if (!ok) { free(mem); toast_warn("Could not save that. Check the card."); return; }
    free(fav_buf);
    fav_buf = mem;
    fav_n = 0;
    for (char *p = fav_buf; *p && fav_n < FAV_MAX; )
    {
        char *e = p + strcspn(p, "\n"), *tab = memchr(p, '\t', (size_t)(e - p));
        bool last = !*e;
        *e = '\0';
        if (tab) { *tab = '\0'; fav_artist[fav_n] = p; fav_title[fav_n++] = tab + 1; }
        if (last) break;
        p = e + 1;
    }
}
/* the favourites in the library now, newest first */
static int fav_albums(int **out)
{
    fav_load();
    *out = malloc(((size_t)fav_n + 1) * sizeof **out);
    if (!*out) return 0;
    /* the albums by name once, then each favourite looked up in it */
    int cap = 1024, n = 0;
    while (cap < 2 * sl_lib.n_albums) cap *= 2;
    int *h = malloc((size_t)cap * sizeof *h);
    if (!h) { free(*out); *out = NULL; return 0; }
    for (int i = 0; i < cap; i++) h[i] = -1;
    for (int a = 0; a < sl_lib.n_albums; a++)
    {
        unsigned slot = (fav_hash(sl_lib.albums[a].title) ^ fav_hash(sl_lib.albums[a].artist) * 31u) & (unsigned)(cap - 1);
        while (h[slot] >= 0) slot = (slot + 1) & (unsigned)(cap - 1);
        h[slot] = a;
    }
    for (int i = fav_n - 1; i >= 0; i--)
        for (unsigned slot = (fav_hash(fav_title[i]) ^ fav_hash(fav_artist[i]) * 31u) & (unsigned)(cap - 1);
             h[slot] >= 0; slot = (slot + 1) & (unsigned)(cap - 1))
        {
            const struct sl_album *al = &sl_lib.albums[h[slot]];
            if (!strcmp(fav_title[i], al->title) && !strcmp(fav_artist[i], al->artist)) { (*out)[n++] = h[slot]; break; }
        }
    free(h);
    return n;
}

/* home & music */
static bool want_classic;
static const char *want_plugin, *want_plugin_arg;   /* Arcade: a classic Rockbox program to run once the loop ends */
int plugin_load(const char *plugin, const void *parameter);   /* apps/plugin.h, without its world */
static void cf_open(void);
static void spa_open(void);
static void vz_open(void);
/* sloppy_taste.inc, after the Spotify matcher it uses */
static bool ts_blocked_track(int t);
static bool ts_blocked_album(int a);
static bool ts_liked_album(int a);
static bool ts_passed_album(int a);
static bool ts_first_visit(void);
static void taste_page(bool first);
static void loved_page(void);
static void hidden_page(void);
static void ts_hide_artist(const char *artist);
static int *ts_unhidden(const int *tracks, int n, int *out_n);

static void music_page(void);
static void system_page(void);
static void advanced_page(void);
static void settings_search_pill(lv_obj_t *body);
static void sounds_page(void);
static void pet_page(void);
static void ragdoll_page(void);
static void snake_page(void);
static void radio_page(void);
static void radio_tile(lv_obj_t *t, int w, bool wide);
static void spoon_page(void);
static bool spoon_key(int button, bool rel);
static void quiz_page(void);
static void coin_page(void);
static void magic_page(void);
static void chess_page(void);
static void clicker_page(void);
static void metronome_page(void);
static void nw_page(void);
static void spacey_page(void);
static void t48_page(void);
static void sudoku_page(void);
static void points_page(void);
static void flappy_page(void);
static void books_page(void);
static void webradio_page(void);
static void offline_radio_page(void);
static void podcasts_page(void);
static void ebooks_page(void);
static void subsonic_page(void);          /* sloppy_subsonic.inc: a music server */
static void sub_servers_page(void);
static void abs_page(void);               /* sloppy_abs.inc: Audiobookshelf */
static void ts_page(void);                /* sloppy_tailscale.inc: Tailscale remote access */
static const char *ts_row_text(void);
static void ts_open_cb(lv_event_t *e);
static void abs_books_entry(lv_obj_t *body);
static void abs_srv_group(lv_obj_t *body);
static void sl_saved_playlists_page(int offset);
static void sl_files_page(const char *path, int offset);
static void fm_usb_release(void);
static void sl_games_page(void);
static void arcade_page(void);
static void doom_open(void);

static void sl_library_page(void);
static void scr_page(void);
static void lfm_page(void);
static void scr_music_folder(char *out, size_t n);
static void recall_page(void);
static void classic_confirm_page(void);
static void dual_boot_confirm_page(void);
static void sl_bt_page(void);
static void foryou_page(void);
static void search_page(void);
static void action(int k)
{
    sl_log("action %d (pages %d)", k, npages);
    if ((k == ACT_ALL || k == ACT_ALBUMS || k == ACT_ARTISTS || k == ACT_ALBUMARTISTS || k == ACT_LOVED ||
         k == ACT_SHUFFLE || k == ACT_FORYOU || k == ACT_SEARCH || k == ACT_OFFLINERADIO) && !lib_ready())
    {
        lib_state_toast();
        return;
    }
    switch (k)
    {
        case ACT_ARRANGE: ha_arrange_page(); break;   /* the List and Tiles homes' way in */
        case ACT_MUSIC:   music_page(); break;
        case ACT_ALL:     songs_page(); break;
        case ACT_ALBUMS:  albums_page(); break;
        case ACT_ARTISTS: tartists_page(); break;
        case ACT_ALBUMARTISTS: artists_page(); break;
        case ACT_FAVALBUMS: group_page(0x60000); break;
        case ACT_RECENTALBUMS: group_page(0x70000); break;
        case ACT_GENRES:  genres_page(); break;
        case ACT_METRONOME: metronome_page(); break;
        case ACT_NOISE:   nw_page(); break;
        case ACT_SPACEY:  spacey_page(); break;
        case ACT_2048:    t48_page(); break;
        case ACT_SUDOKU:  sudoku_page(); break;
        case ACT_POINTS:  points_page(); break;
        case ACT_FLAPPY:  flappy_page(); break;
        case ACT_BOOKS:   books_page(); break;
        case ACT_WEBRADIO: webradio_page(); break;
        case ACT_OFFLINERADIO: offline_radio_page(); break;
        case ACT_PODCASTS: podcasts_page(); break;
        case ACT_THEMES: themes_page(); break;
        case ACT_ADDONS: addons_page(); break;
        case ACT_EBOOKS: ebooks_page(); break;
        case ACT_SUBSONIC: subsonic_page(); break;
        case ACT_YEARS:   years_page(); break;
        case ACT_SYSTEM:  system_page(); break;
        case ACT_PET:     pet_page(); break;
        case ACT_RAGDOLL: ragdoll_page(); break;
        case ACT_SNAKE: snake_page(); break;
        case ACT_RADIO: radio_page(); break;
        case ACT_SPOON: spoon_page(); break;
        case ACT_QUIZ: quiz_page(); break;
        case ACT_COIN: coin_page(); break;
        case ACT_MAGIC: magic_page(); break;
        case ACT_CHESS: chess_page(); break;
        case ACT_CLICKER: clicker_page(); break;
        case ACT_COVERFLOW: cf_open(); break;
        case ACT_SPECTRUM: spa_open(); break;
        case ACT_VISUALIZER:
            if (something_playing()) vz_open();
            else toast("Play a song to see the visualizer");
            break;
        case ACT_FORYOU: foryou_page(); break;
        case ACT_LOVED: loved_page(); break;
        case ACT_SEARCH: search_page(); break;
        case ACT_PLAYLISTS: sl_saved_playlists_page(0); break;
        case ACT_FILES: sl_files_page("/", 0); break;
        case ACT_GAMES: sl_games_page(); break;
        case ACT_ARCADE: arcade_page(); break;
        case ACT_DOOM: doom_open(); break;
        case ACT_MARIO: arcade_page(); break;   /* the old Game Boy action: the Arcade lists every cartridge */
        case ACT_LIBRARY: sl_library_page(); break;
        case ACT_SHUFFLE:
            if (!sl_lib.n_tracks) toast("Your library is empty");
            else
            {
                int n, *l = ts_unhidden(sl_lib.songs_by_title, sl_lib.n_tracks, &n);   /* no hidden artists */
                if (l && n) play_list(l, n, 0, true);
                else if (!l) play_list(sl_lib.songs_by_title, sl_lib.n_tracks, 0, true);
                free(l);
            }
            break;
        case ACT_NOW:
            if (something_playing()) uq_show();
            else toast("Play a song to see Up next");
            break;
        case ACT_BLUETOOTH:
            sl_bt_page();
            break;
        case ACT_CLASSIC:
            classic_confirm_page();
            break;
        case ACT_REBUILD:
            db_update_start();
            break;
        default: toast("Coming in a later milestone"); break;
    }
}
/* what a row's code opens; also Settings search's way in */
static void update_page(void);
static void card_row_open(intptr_t v)
{
    if (v == 0x20001) eq_page();
    else if (v == 0x20002) play_settings_page();
    else if (v == 0x20003) appearance_page();
    else if (v == 0x2002f) themes_page();
    else if (v == 0x20031) addons_page();
    else if (v == 0x20004) theme_page();
    else if (v == 0x20005) accent_page();
    else if (v == 0x20006) wallpaper_page(false);
    else if (v == 0x20007) wallpaper_page(true);
    else if (v == 0x20043 || v == 0x20044) { wallpaper_page(v == 0x20044); wall_from_hub = true; }
    else if (v == 0x20008) settings_layout_page();
    else if (v == 0x20009) home_style_page();
    else if (v == 0x2000a) sounds_page();
    else if (v == 0x2000b) lock_player_page();
    else if (v == 0x20016) np_style_page();
    else if (v == 0x2001a) cf_style_page();
    else if (v == 0x2002c) usb_screen_page();
    else if (v == 0x2000c || v == 0x20021) screen_page();
    else if (v == 0x2000d) sound_page();
    else if (v == 0x2000e) buttons_page();
    else if (v == 0x2000f) shortcuts_page();
    else if (v == 0x20010) battery_page();
    else if (v == 0x20011) lyrics_color_page();
    else if (v == 0x20012) sl_wifi_page();
    else if (v == 0x20013) language_page();
    else if (v == 0x20014) text_size_page();
    else if (v == 0x20020) keyboards_page();
    else if (v == 0x20015) dual_boot_confirm_page();
    else if (v == 0x20017) advanced_page();
    else if (v == 0x20018) sp_page();
    else if (v == 0x20019) reset_all_settings_page();
    else if (v == 0x2001b) scr_page();
    else if (v == 0x20030) recall_page();
    else if (v == 0x2001c) eq_profiles_page();
    else if (v == 0x2001d) settings_layout_page();
    else if (v == 0x2001e) library_options_page();
    else if (v == 0x2001f) tone_page();
    else if (v == 0x20022) lo_seps_page();
    else if (v == 0x20024) lo_folders_page();
    else if (v == 0x20023) lo_keep_page();
    else if (v == 0x20025) libjob_page();
    else if (v == 0x20026) wf_share_cb(NULL);
    else if (v == 0x20027) er_page();
    else if (v == 0x20028) saver_page();
    else if (v == 0x2002d) bootlogo_page();
    else if (v == 0x20032) turn_off_page();
    else if (v == 0x2002e) about_page();
    else if (v == 0x20029 || v == 0x20034) usb_car_page();
    else if (v == 0x20033) accounts_page();
    else if (v == 0x20035) status_bar_page();
    else if (v == 0x20036) music_look_page();
    else if (v == 0x20037) tone_controls_page();
    else if (v == 0x20038) rg_page();
    else if (v == 0x20039) stereo_page();
    else if (v == 0x2003a) outputs_page();
    else if (v == 0x2003b) dac_page();
    else if (v == 0x2003c) signal_path_page();
    else if (v == 0x2003d) qp_sleep_page();
    else if (v == 0x2003e) lang_time_page();
    else if (v == 0x2003f) time_date_page();
    else if (v == 0x20040) system_hub_page();
    else if (v == 0x20041) bugs_page();
    else if (v == 0x20042) reset_page();
    else if (v == 0x2002a) sub_servers_page();
    else if (v == 0x20060) ts_page();
    else if (v == 0x20061) lk_settings_page();
    else if (v == 0x2002b) update_page();
    else if ((v & 0xf0000) >= 0x30000 && (v & 0xf0000) <= 0x70000) group_page(v);
    else if ((v & 0xf0000) == 0x10000) artist_page(v & 0xffff);
    else action((int)v);
}
static void card_row_cb(lv_event_t *e) { card_row_open((intptr_t)lv_event_get_user_data(e)); }
#include "sloppy_kb.inc"
#include "sloppy_browse.inc"
#include "sloppy_bluetooth.inc"
static bool sb_bt_linked(void) { return sl_bt_state.connected; }
static const char *sb_bt_codec(void) { return sl_bt_state.connected ? sl_bt_state.codec : ""; }
static void tile_cb(lv_event_t *e) { action((int)(intptr_t)lv_event_get_user_data(e)); }

/* Home motion: opacity and translation only, as a transform (scale) makes LVGL draw the object into
 * an off-screen layer every frame on the R1's software renderer. */
static unsigned home_intro_ms;   /* extra wait before the cascade (boot splash) */
static void home_tile_motion(void *obj, int32_t value)
{
    lv_obj_set_style_translate_y(obj, value, 0);
}
static void home_tile_fade(void *obj, int32_t value)
{
    lv_obj_set_style_opa(obj, (lv_opa_t)value, 0);
}
/* A long, soft deceleration (easeOutQuint): motion lands without a visible stop. */
static void motion_decel(lv_anim_t *a)
{
    lv_anim_set_path_cb(a, lv_anim_path_custom_bezier3);
    a->parameter.bezier3 = (lv_anim_bezier3_para_t){ LV_BEZIER_VAL_FLOAT(0.22), LV_BEZIER_VAL_FLOAT(1.0),
                                                     LV_BEZIER_VAL_FLOAT(0.36), LV_BEZIER_VAL_FLOAT(1.0) };
}
/* iPhone-style arrival: each tile starts pushed out from the centre and rushes in as it fades up. The push is measured
 * once layout placed the tile and kept in the animation as (dx << 16) | dy. */
static void home_rush_step(lv_anim_t *a, int32_t v)
{
    intptr_t d = (intptr_t)lv_anim_get_user_data(a);
    int dx = (int16_t)(d >> 16), dy = (int16_t)(d & 0xffff);
    int opa = (1024 - v) * 255 / 640;
    lv_obj_set_style_translate_x(a->var, dx * v / 1024, 0);
    lv_obj_set_style_translate_y(a->var, dy * v / 1024, 0);
    lv_obj_set_style_opa(a->var, (lv_opa_t)(opa > 255 ? 255 : opa), 0);
}
static void home_rush_start(lv_anim_t *a)
{
    lv_area_t c;
    lv_obj_update_layout(a->var);        /* a page built this pass has no places yet */
    lv_obj_get_coords(a->var, &c);
    int dx = ((c.x1 + c.x2) / 2 - W / 2) * 2 / 5;   /* two fifths further out */
    int dy = ((c.y1 + c.y2) / 2 - H / 2) * 2 / 5;
    dx = LV_CLAMP(-W, dx, W);
    dy = LV_CLAMP(-H, dy, H);
    lv_anim_set_user_data(a, (void *)(intptr_t)((dx << 16) | (dy & 0xffff)));
}
/* The end is set here too: LVGL skips a step when the animation list changed while it was starting, so
 * a tile whose whole arrival fell in one long pass never got its last step and stayed see-through. */
static void home_rush_done(lv_anim_t *a)
{
    lv_obj_set_style_translate_x(a->var, 0, 0);
    lv_obj_set_style_translate_y(a->var, 0, 0);
    lv_obj_set_style_opa(a->var, LV_OPA_COVER, 0);
}
static void home_rush_in(lv_obj_t *tile, unsigned delay)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, tile);
    lv_anim_set_values(&a, 1024, 0);
    lv_anim_set_duration(&a, SL_T_ENTER);
    lv_anim_set_delay(&a, delay);
    motion_decel(&a);
    lv_anim_set_start_cb(&a, home_rush_start);
    lv_anim_set_custom_exec_cb(&a, home_rush_step);   /* early: hidden while it waits */
    lv_anim_set_completed_cb(&a, home_rush_done);
    lv_anim_start(&a);
}

/* The icon trails its tile a little and settles with a slight overshoot,
 * which reads as the old scale "pop" without rendering a scaled layer. */
static void home_icon_rise(lv_obj_t *ic, unsigned delay)
{
    lv_obj_set_style_translate_y(ic, 14, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ic);
    lv_anim_set_values(&a, 14, 0);
    lv_anim_set_duration(&a, SL_T_ENTER);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, home_tile_motion);
    lv_anim_start(&a);
}

/* The Cards home, in Settings' and the Music page's card system: a wide Music card that sums up and
 * shuffles the library, then six destinations two across. Sizes come from the tokens. */
#define HOME_CARD_W ((W - 3 * SL_GUTTER) / 2)
#define HOME_ICON   56                   /* a destination's lit square: Settings and the Music page use the same */
static lv_obj_t *lit_square(lv_obj_t *parent, uint32_t tint, int size);
static lv_obj_t *home_card(lv_obj_t *grid, int w)
{
    lv_obj_t *c = box(grid);
    lv_obj_set_size(c, w, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(c, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(c, SL_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(c, w / 2, 0);
    sl_elevate(c, SL_E1, 0);
    lv_obj_set_style_pad_all(c, SL_INSET, 0);
    press_motion(c);
    return c;
}
/* Over a wallpaper the cards let a little of it through, as the stock
 * player's squares do; on the plain background they stay solid */
static void home_card_wall(lv_obj_t *c)
{
    /* white cards over a dark picture go grey sooner: more of them */
    if (wallpaper_id(false) > 0 && !sl_comic()) lv_obj_set_style_bg_opa(c, sl_theme() == 1 ? LV_OPA_90 : LV_OPA_80, 0);
}   /* the comic ones stay solid: their cards are panels, see-through white read grey on black */
/* a destination: a square-ish card, its icon over its name, both centred
 * (the stock player's menu): the six fill the screen under Music */
#define HOME_CELL_H (HOME_CARD_W * 4 / 5)
#define HOME_CELL_ICON 64
static void home_cell(lv_obj_t *grid, const char *sym, int icon, const char *label, uint32_t icbg, int k, int col, int row)
{
    lv_obj_t *c = home_card(grid, HOME_CARD_W);
    home_card_wall(c);
    lv_obj_set_height(c, HOME_CELL_H);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, SL_SP_S + SL_SP_XS + 2, 0);
    lv_obj_t *ic = lit_square(c, icbg, HOME_CELL_ICON);   /* child 0: the icon rises after the card */
    if (k == ACT_SYSTEM)
    {
        home_settings_icon = ic;
        home_icon_small = true;
        settings_icon_fill(ic, global_settings.sloppy_skull_icon);
    }
    else if (icon) lv_obj_center(sl_icon(ic, icon, 40, 0xffffff, icbg));
    else lv_obj_center(text_light(ic, sym, &sl_sym_40));
    lv_obj_t *l = text(c, label, &ss_semibold_21, 0xffffff);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    sl_fit_now(l, HOME_CARD_W - 2 * SL_INSET);   /* a smaller step, not "Playlists" cut short (Hebrew at the largest text) */
    label_lines(l, 1);
    on_click(c, tile_cb, (void *)(intptr_t)k);
    unsigned delay = home_intro_ms + (unsigned)(row * 30 + col * 15);
    home_rush_in(c, delay);
    home_icon_rise(ic, delay + 60);
}
/* the six names in one size: the smallest any of them stepped down to */
static lv_obj_t *home_cell_name(lv_obj_t *c)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(c); i++)
        if (lv_obj_check_type(lv_obj_get_child(c, i), &lv_label_class)) return lv_obj_get_child(c, i);
    return NULL;
}
static void home_cells_even(lv_obj_t *g)
{
    int least = sl_text_step;
    for (uint32_t i = 1; i < lv_obj_get_child_count(g); i++)   /* after Music */
    {
        lv_obj_t *l = home_cell_name(lv_obj_get_child(g, i));
        for (int s = 0; l && s < least; s++)
            if (sl_fonts[s][3] == lv_obj_get_style_text_font(l, 0)) least = s;
    }
    if (least == sl_text_step) return;
    for (uint32_t i = 1; i < lv_obj_get_child_count(g); i++)
    {
        lv_obj_t *l = home_cell_name(lv_obj_get_child(g, i));
        if (!l || lv_obj_get_style_text_font(l, 0) == sl_fonts[least][3]) continue;
        lv_obj_set_style_text_font(l, sl_fonts[least][3], 0);
        label_lines(l, 1);
    }
}
static void home_shuffle_cb(lv_event_t *e) { (void)e; action(ACT_SHUFFLE); }
/* Music, wide: its icon, what the library holds, and Shuffle all */
/* Home is drawn before the library is read, so the Music card is refilled when its count is no
 * longer the library's (home_music_poll), or it kept saying there was no music. */
static lv_obj_t *home_music_c;
static int home_music_n;
static void home_music_gone(lv_event_t *e) { if (lv_event_get_target(e) == home_music_c) home_music_c = NULL; }
static lv_obj_t *home_music_fill(lv_obj_t *c)
{
    home_music_n = sl_lib.n_tracks;
    lv_obj_t *ic = lit_square(c, 0x4487a7, 64);   /* child 0, as every card */
    lv_obj_center(text_light(ic, LV_SYMBOL_AUDIO, &sl_sym_40));
    lv_obj_t *words = box(c);
    lv_obj_set_flex_grow(words, 1);
    lv_obj_set_height(words, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(words, 2, 0);
    lv_obj_t *t = text(words, "Music", &ss_semibold_30, 0xffffff);
    lv_obj_set_width(t, lv_pct(100));
    label_lines(t, 1);
    char b[96], n1[16], n2[16];
    snprintf(b, sizeof b, "%s %s \xc2\xb7 %s %s", sl_fmt_count(n1, sizeof n1, sl_lib.n_tracks),
             sl_tr_count(sl_lib.n_tracks, "song", "songs"), sl_fmt_count(n2, sizeof n2, sl_lib.n_albums),
             sl_tr_count(sl_lib.n_albums, "album", "albums"));
    if (sl_ui_rtl() && sl_lib.n_tracks)
    {
        /* Hebrew and Arabic: LVGL's bidi puts the second count on the wrong
         * side of the dot when one line holds two, so each "count word" is
         * its own label in a right-to-left row */
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_t *row = box(words);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_base_dir(row, LV_BASE_DIR_RTL, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        /* Arabic's final meem ("ألبوم") hangs under the line: let it show */
        lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_add_flag(words, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        snprintf(b, sizeof b, "%s %s", n1, sl_tr_count(sl_lib.n_tracks, "song", "songs"));
        text(row, b, &ss_regular_18, C_SUB);
        text(row, " \xc2\xb7 ", &ss_regular_18, C_SUB);
        snprintf(b, sizeof b, "%s %s", n2, sl_tr_count(sl_lib.n_albums, "album", "albums"));
        text(row, b, &ss_regular_18, C_SUB);
    }
    else
    {
        lv_obj_t *n = text(words, sl_lib.n_tracks ? b : "Tap to find your music", &ss_regular_18, C_SUB);
        lv_obj_set_width(n, lv_pct(100));
        label_lines(n, 1);
        if (sl_ui_rtl())
        {
            lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_RIGHT, 0);
        }
    }
    if (sl_lib.n_tracks)
    {
        /* Shuffle all, a round accent button: the card's one shortcut */
        lv_obj_t *s = box(c);
        lv_obj_set_size(s, SL_PILL_H - 4, SL_PILL_H - 4);
        lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s, lv_color_darken(lv_color_hex(C_ACCENT), 50), LV_STATE_PRESSED);
        lv_obj_set_style_transform_scale(s, SL_PRESSED, LV_STATE_PRESSED);
        press_motion(s);
        lv_obj_t *g = text(s, LV_SYMBOL_SHUFFLE, &sl_sym_24, sl_accent_ink());
        lv_obj_set_style_text_color(g, lv_color_hex(sl_accent_ink()), 0);
        lv_obj_center(g);
        on_click(s, home_shuffle_cb, NULL);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_EVENT_BUBBLE);   /* its own tap, not the card's */
    }
    return ic;
}
static void home_music_card(lv_obj_t *grid)
{
    lv_obj_t *c = home_card(grid, W - 2 * SL_GUTTER);
    home_card_wall(c);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, SL_GUTTER + 2, 0);
    home_music_c = c;
    lv_obj_add_event_cb(c, home_music_gone, LV_EVENT_DELETE, NULL);
    lv_obj_t *ic = home_music_fill(c);
    on_click(c, tile_cb, (void *)(intptr_t)ACT_MUSIC);
    home_rush_in(c, home_intro_ms);
    home_icon_rise(ic, home_intro_ms + 60);
}
/* the library has come, or changed, since the card was filled: its words again, in place */
static void home_music_poll(void)
{
    if (!home_music_c || home_music_n == sl_lib.n_tracks || lib_state == SL_LIB_LOADING || lv_anim_count_running()) return;
    lv_obj_clean(home_music_c);
    home_music_fill(home_music_c);
}
#include "sloppy_refresh.inc"
static int hist_recent_albums(int *albums, int max);
static void appearance_reload_soon(int settings_only);
/* The home's apps and games, on every home layout (Cards, Tiles, List):
 * in the order the user put them (Arrange apps and games), kept in apps.txt
 * as their places in ha_defs; one added since comes at the end. */
#define HA_FILE ROCKBOX_DIR "/gabagool/apps.txt"
#define HA_N 25
static const struct { const char *name, *sub; int act, icon; uint32_t tint; } ha_defs[HA_N] = {
    { "Files", "Every folder on the card", ACT_FILES, IC_FILES, 0xa88a5c },
    { "Tamagotchi", "A little friend, always growing", ACT_PET, IC_PET, 0xb57c8f },
    { "Ragdoll", "Grab, toss and watch it tumble", ACT_RAGDOLL, IC_RAGDOLL, 0x6199a1 },
    { "Snake", "Classic walls or level challenge", ACT_SNAKE, IC_SNAKE, 0x6aa87c },
    { "2048", "Slide the tiles, join the twins", ACT_2048, IC_2048, 0xd9893b },
    { "Sudoku", "Four levels, with notes and hints", ACT_SUDOKU, IC_SUDOKU, 0x4f7fe0 },
    { "24 Points", "Make 24 from four cards", ACT_POINTS, IC_POINTS, 0xc2574a },
    { "Flappy Bird", "Tap to flap through the pipes", ACT_FLAPPY, IC_FLAPPY, 0x4fb8c4 },
    { "Sloppy FM", "Tap to tune and grow your station", ACT_RADIO, IC_RADIO, 0x6b9eaa },
    { "Freaky Spoon", "Bounce up with a very strange spoon", ACT_SPOON, IC_SPOON, 0x947da7 },
    { "Music Bip Bop Smarty", "Music, movies and TV trivia", ACT_QUIZ, IC_QUIZ, 0x738b7d },
    { "Flip a Coin", "A quick call for heads or tails", ACT_COIN, IC_COIN, 0xba8957 },
    { "Magic 8 Ball", "Ask a question and tap the ball", ACT_MAGIC, IC_MAGIC, 0x6d83ba },
    { "Chess", "Play the computer or a friend", ACT_CHESS, IC_CHESS, 0x8a6a4a },
    { "Clicker", "Count anything, one tap at a time", ACT_CLICKER, IC_CLICKER, 0x4e9e8f },
    { "Metronome", "Keep time, 30 to 250 beats a minute", ACT_METRONOME, IC_METRONOME, 0xc4794a },
    { "Arcade", "Game Boy and NES games from your card, and Doom", ACT_ARCADE, IC_CARTRIDGE, 0x7a5bd6 },
    { "Spectrum", "Full screen, sideways", ACT_SPECTRUM, IC_SPECTRUM, 0x8a4fc9 },
    { "Visualizer", "Your music, painting the screen", ACT_VISUALIZER, IC_VISUALIZER, 0x4b6fd6 },
    { "Spacey Lines", "Draw into a spinning tunnel", ACT_SPACEY, IC_SPACEY, 0xb5568a },
    { "Audiobooks", "Pick up where you left off", ACT_BOOKS, IC_LIBRARY, 0x5b7fa6 },
    { "Podcasts", "Your shows and their new episodes", ACT_PODCASTS, IC_PODCAST, 0x8a5fb0 },
    { "Themes", "How everything looks, in one tap", ACT_THEMES, IC_THEMES, 0x9b5de5 },
    { "Add-ons", "More themes, wallpapers and start pictures", ACT_ADDONS, IC_ADDONS, 0x2f9e8f },
    { "Noise Wall", "7 colored noise channels, live", ACT_NOISE, IC_NOISE, 0x5c7fa8 },
};
/* Music's own places, there to be put on the home too (Audiobooks
 * one tap away): off it until shown in Arrange apps and games */
static bool ha_off_at_first(int id)
{
    if (ha_defs[id].act == ACT_THEMES || ha_defs[id].act == ACT_ADDONS) return file_exists(HA_FILE);   /* on a new player's home; one arranged keeps its own */
    return ha_defs[id].act == ACT_BOOKS || ha_defs[id].act == ACT_PODCASTS;
}
static uint8_t ha_order[HA_N];
static bool ha_hidden[HA_N];              /* kept off the home screen and the Playroom (Arrange apps and games); still in search */
static bool ha_act_hidden(int act)
{
    for (int i = 0; i < HA_N; i++) if (ha_defs[i].act == act) return ha_hidden[i];
    return false;
}
static bool ha_read, ha_dirty;
static lv_obj_t *ha_body;               /* the home's list, its rows from ha_first on */
static uint32_t ha_first;
/* A list's order and hidden places in a file: a magic line, a place a line, then "-" and the hidden
 * ones (older readers stop at "-"). A place the file doesn't name goes at the end, off(i) says if hidden. */
static void ord_load(const char *file, const char *magic, int n, uint8_t *order, bool *hidden, bool (*off)(int))
{
    for (int i = 0; i < n; i++) { order[i] = (uint8_t)i; hidden[i] = off && off(i); }
    char b[24 + 32 * 8];
    int fd = open(file, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got < 5 || strncmp(b, magic, 5)) return;
    b[got] = '\0';
    bool seen[32] = { false };
    uint8_t got_order[32];
    int k = 0;
    for (char *q = b + 5; *q && k < n; )
    {
        char *end;
        long id = strtol(q, &end, 10);
        if (end == q) break;
        q = end;
        if (id < 0 || id >= n || seen[id]) continue;
        seen[id] = true;
        got_order[k++] = (uint8_t)id;
    }
    for (int i = 0; i < n; i++) if (!seen[i]) got_order[k++] = (uint8_t)i;
    for (int i = 0; i < n; i++) if (seen[i]) hidden[i] = false;   /* a new one keeps its first place, on or off */
    memcpy(order, got_order, (size_t)n);
    char *h = strstr(b + 4, "\n-\n");
    for (char *q = h ? h + 3 : NULL; q && *q; )
    {
        char *end;
        long id = strtol(q, &end, 10);
        if (end == q) break;
        q = end;
        if (id >= 0 && id < n) hidden[id] = true;
    }
}
static void ord_save(const char *file, const char *magic, int n, const uint8_t *order, const bool *hidden)
{
    char b[24 + 32 * 8];
    int len = snprintf(b, sizeof b, "%s", magic);
    for (int i = 0; i < n; i++) len += snprintf(b + len, sizeof b - len, "%d\n", order[i]);
    len += snprintf(b + len, sizeof b - len, "-\n");
    for (int i = 0; i < n; i++) if (hidden[i]) len += snprintf(b + len, sizeof b - len, "%d\n", i);
    if (len < 0) return;
    if ((size_t)len >= sizeof b) len = (int)sizeof b - 1;
    (void)sl_atomic_write(file, b, (size_t)len);
}
static void ha_load(void)
{
    if (ha_read) return;
    ha_read = true;
    ord_load(HA_FILE, "SLA1\n", HA_N, ha_order, ha_hidden, ha_off_at_first);
}
static void ha_save(void) { ord_save(HA_FILE, "SLA1\n", HA_N, ha_order, ha_hidden); }
static void ha_rows(void)
{
    for (int i = 0; i < HA_N; i++)
    {
        int d = ha_order[i];
        if (ha_hidden[d]) continue;
        sl_app_row(ha_body, ha_defs[d].name, ha_defs[d].sub, ha_defs[d].act, ha_defs[d].icon, ha_defs[d].tint);
    }
}
/* back from Arrange: the home's rows again, in the new order (only they) */
static void sl_apps_redo(void);          /* Apps in one folder, below */
static bool zp_dirty;                    /* the List home's places changed in Arrange */
static void ha_refresh_async(void *unused)
{
    (void)unused;
    if (!ha_dirty) return;
    sl_apps_redo();
    if (global_settings.sloppy_home_style == 1 || global_settings.sloppy_home_style == 2)
    {
        /* Tiles and List: the home built again, its list in the new order, and the home
         * alone; with the apps in one folder only a change of places shows there */
        bool home = !global_settings.sloppy_apps_folder || zp_dirty;
        ha_dirty = zp_dirty = false;
        if (home) appearance_reload_soon(2);
        return;
    }
    if (!ha_body || !npages || ha_body != lv_obj_get_child(pages[0], 0)) { ha_dirty = false; return; }
    ha_dirty = false;
    while (lv_obj_get_child_count(ha_body) > ha_first) lv_obj_delete(lv_obj_get_child(ha_body, (int32_t)ha_first));
    ha_rows();
}
static void ha_arrange_page(void);   /* sloppy_settings.inc */
/* The List home's places: its six, then any of Music's ways in, arranged in Arrange and kept in
 * zule.txt as ord_load reads it. Playroom is "Apps" while the apps are in one folder (Home layout). */
#define ZP_FILE ROCKBOX_DIR "/gabagool/zule.txt"
#define ZP_N 23
static const struct { const char *name; int act; } zp_defs[ZP_N] = {
    { "Music", ACT_MUSIC }, { "Playlists", ACT_PLAYLISTS }, { "Up next", ACT_NOW }, { "Playroom", ACT_GAMES },
    { "Bluetooth", ACT_BLUETOOTH }, { "Settings", ACT_SYSTEM },
    { "For you", ACT_FORYOU }, { "Songs", ACT_ALL }, { "Albums", ACT_ALBUMS }, { "Artists", ACT_ARTISTS },
    { "Loved", ACT_LOVED }, { "Album artists", ACT_ALBUMARTISTS }, { "Genres", ACT_GENRES }, { "Years", ACT_YEARS },
    { "Favourite albums", ACT_FAVALBUMS }, { "Recently played", ACT_RECENTALBUMS }, { "Audiobooks", ACT_BOOKS },
    { "Books", ACT_EBOOKS }, { "Podcasts", ACT_PODCASTS }, { "Server", ACT_SUBSONIC }, { "Online Radio", ACT_WEBRADIO },
    { "Files", ACT_FILES }, { "Offline Radio", ACT_OFFLINERADIO },
};
static uint8_t zp_order[ZP_N];
static bool zp_hidden[ZP_N], zp_read;
static bool zp_off_at_first(int id) { return id >= 6; }
static void zp_load(void)
{
    if (zp_read) return;
    zp_read = true;
    ord_load(ZP_FILE, "SLZ1\n", ZP_N, zp_order, zp_hidden, zp_off_at_first);
}
static void zp_save(void) { ord_save(ZP_FILE, "SLZ1\n", ZP_N, zp_order, zp_hidden); }
static const char *zp_name(int id)
{
    return zp_defs[id].act == ACT_GAMES && global_settings.sloppy_apps_folder ? "Apps" : zp_defs[id].name;
}
static void line_out_end(void);      /* sloppy_settings.inc */
static void sl_untouched_apply(void);
static void ha_arrange_cb(lv_event_t *e) { (void)e; ha_arrange_page(); }
static lv_obj_t *set_group(lv_obj_t *body, const char *label);
static lv_obj_t *set_action(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                            lv_event_cb_t cb, void *ud);
/* Apps in one folder (Home layout): every app and game the home would
 * list, in its order, with Arrange at the end */
static lv_obj_t *sl_apps_obj;
static void sl_apps_gone(lv_event_t *e) { if (lv_event_get_target(e) == sl_apps_obj) sl_apps_obj = NULL; }
static lv_obj_t *sl_apps_build(void)
{
    lv_obj_t *p, *body = page_new("Apps", &p);
    if (global_settings.sloppy_home_style == 2)   /* the List home lists it with its apps */
        sl_app_row(body, "Cover Flow", "Your albums, flipping by", ACT_COVERFLOW, IC_COVERFLOW, 0xd0663c);
    ha_load();
    for (int i = 0; i < HA_N; i++)
    {
        int d = ha_order[i];
        if (!ha_hidden[d]) sl_app_row(body, ha_defs[d].name, ha_defs[d].sub, ha_defs[d].act, ha_defs[d].icon, ha_defs[d].tint);
    }
    set_action(set_group(body, NULL), LV_SYMBOL_EDIT, 0x66738a, global_settings.sloppy_home_style == 2 ? "Arrange the home" : "Arrange apps and games",
               NULL, ha_arrange_cb, NULL);
    sl_apps_obj = p;
    lv_obj_add_event_cb(p, sl_apps_gone, LV_EVENT_DELETE, NULL);
    return p;
}
/* back from Arrange onto Apps: drawn again in place */
static void sl_apps_redo(void)
{
    if (!sl_apps_obj || !npages || pages[npages - 1] != sl_apps_obj) return;
    lv_obj_t *old = sl_apps_obj, *p = sl_apps_build();
    pages[npages - 1] = p;
    lv_obj_move_foreground(p);
    if (mini) lv_obj_move_foreground(mini);
    lv_obj_delete(old);
}
#include "sloppy_zune.inc"
#include "sloppy_metro.inc"
#include "sloppy_spectrum.inc"
#include "sloppy_visualizer.inc"
#include "sloppy_npwave.inc"
/* A-B markers over the seek bar and waveform: a pin at A and B in the knob's white, the loop still to
 * play tinted. A held finger's pin shows where its mark will go. Drawn after sloppy_npwave.inc's bars. */
static void np_ab_draw_cb(lv_event_t *e)
{
    if (global_settings.repeat_mode != REPEAT_AB && np_ab_pin_pm < 0) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    bool on = global_settings.repeat_mode == REPEAT_AB;
    int a = on ? np_ab_a_pm : -1, b = on ? np_ab_b_pm : -1;
    if (np_ab_pin_pm >= 0) { if (a < 0) a = np_ab_pin_pm; else if (b < 0) b = np_ab_pin_pm; }
    if (a >= 0 && b >= 0 && b < a) { int t = a; a = b; b = t; }
    if (a < 0) return;
    lv_area_t box;
    lv_obj_get_coords(o, &box);
    int w = lv_area_get_width(&box), cy = (box.y1 + box.y2) / 2;
    int xa = box.x1 + a * w / 1000, xb = b >= 0 ? box.x1 + b * w / 1000 : 0;
    lv_color_t ink = lv_obj_get_style_bg_color(o, LV_PART_INDICATOR), pin = lv_obj_get_style_bg_color(o, LV_PART_KNOB);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    if (np_ab_look == 0)
    {
        if (b >= 0 && !np_wave())
        {
            /* still to play: from the knob's edge (or A) to B; the waveform shows it itself */
            int from = box.x1 + lv_slider_get_value(o) * w / 1000 + NP_TRACK_H / 2 + lv_obj_get_style_pad_right(o, LV_PART_KNOB);
            if (from < xa) from = xa;
            lv_area_t s = { from, cy - NP_TRACK_H / 2, xb - 2, cy - NP_TRACK_H / 2 + NP_TRACK_H - 1 };
            if (s.x1 <= s.x2)
            {
                d.bg_color = ink;
                d.bg_opa = LV_OPA_40;
                lv_draw_rect(layer, &d, &s);
                d.bg_opa = LV_OPA_COVER;
            }
        }
        d.bg_color = pin;
        d.radius = sl_zune() ? 0 : 1;
        d.shadow_width = lv_obj_get_style_shadow_width(o, LV_PART_KNOB);
        d.shadow_color = lv_obj_get_style_shadow_color(o, LV_PART_KNOB);
        d.shadow_opa = lv_obj_get_style_shadow_opa(o, LV_PART_KNOB);
        /* ringed as the knob is on the light page, where a white pin on the pale track vanished */
        int ring = lv_obj_get_style_border_width(o, LV_PART_KNOB) ? 1 : 0;
        d.border_width = ring;
        d.border_color = lv_obj_get_style_border_color(o, LV_PART_KNOB);
        d.border_opa = LV_OPA_COVER;
        for (int k = 0; k < (b >= 0 ? 2 : 1); k++)
        {
            int x = k ? xb : xa;
            lv_area_t r = { x - 1 - ring, box.y1 - 4 - ring, x + 1 + ring, box.y2 + 4 + ring };
            lv_draw_rect(layer, &d, &r);
        }
    }
    else if (np_ab_look == 1)
    {
        /* brackets, their feet turned in: [ at A, ] at B */
        d.bg_color = ink;
        for (int k = 0; k < (b >= 0 ? 2 : 1); k++)
        {
            int x = k ? xb - 1 : xa, in = k ? -4 : 4;
            lv_area_t r[3] = { { x, box.y1 - 4, x + 1, box.y2 + 4 },
                               { LV_MIN(x, x + in), box.y1 - 4, LV_MAX(x + 1, x + 1 + in), box.y1 - 3 },
                               { LV_MIN(x, x + in), box.y2 + 3, LV_MAX(x + 1, x + 1 + in), box.y2 + 4 } };
            for (int i = 0; i < 3; i++) lv_draw_rect(layer, &d, &r[i]);
        }
    }
    else
    {
        /* dots on the track, ringed in the knob's white so they read on the played part */
        d.bg_color = ink;
        d.radius = sl_zune() ? 0 : LV_RADIUS_CIRCLE;
        d.border_color = pin;
        d.border_width = 2;
        d.border_opa = LV_OPA_COVER;
        for (int k = 0; k < (b >= 0 ? 2 : 1); k++)
        {
            int x = k ? xb : xa;
            lv_area_t r = { x - 5, cy - 5, x + 4, cy + 4 };
            lv_draw_rect(layer, &d, &r);
        }
    }
}
#include "sloppy_gabagool.inc"

static void reset_all_settings_cancel_cb(lv_event_t *e)
{
    (void)e;
    page_pop();
}

static void reset_all_settings_apply_cb(lv_event_t *e)
{
    (void)e;
    /* Rockbox owns the persisted preferences, including GabagoolOS theme and
     * playback choices. The tile arrangement is a separate preference file. */
    if (global_settings.sloppy_line_out) line_out_end();   /* the jack's own level back, not full */
    settings_reset();
    global_settings.sloppy_looks_kept = 1;   /* a reset means Theme 1, not the look kept from before */
    global_settings.sloppy_pics_kept = 1;    /* and no picture chosen before it */
    global_settings.sloppy_recall_asked = 1;
    settings_save();
    settings_apply(true);
    settings_apply_skins();
    sl_untouched_apply();                /* the DSP hears Untouched's default too */

    bool tiles_reset = true;
    int fd = open(MT_FILE, O_RDONLY);
    if (fd >= 0)
    {
        close(fd);
        tiles_reset = remove(MT_FILE) == 0;
    }

    /* The running GabagoolOS session keeps touch and display ownership after
     * Rockbox applies its defaults. */
    touchscreen_set_mode(TOUCHSCREEN_POINT);
    FOR_NB_SCREENS(i)
        viewportmanager_theme_enable(i, false, NULL);
    if (sl_power_running) { sl_power_take_display(); sl_power_apply(); }

    appearance_reload_soon(true); /* return to Settings */
    toast(tiles_reset ? "Settings restored" : "Settings restored; tiles could not reset");
}

static void reset_all_settings_page(void)
{
    lv_obj_t *p, *body = page_new("Reset all settings?", &p);
    set_confirm(body, "RESTORE DEFAULTS",
        "This restores system, playback, sound and appearance settings, plus your pinned tile layout. "
        "Music, playlists, pet and game progress stay on the player.",
        "Keep my settings", "Go back without changing anything", reset_all_settings_cancel_cb,
        "Reset all settings", "Restore the defaults now", reset_all_settings_apply_cb, true);
    page_push(p);
}

static void reset_all_settings_open_cb(lv_event_t *e)
{
    (void)e;
    reset_all_settings_page();
}


static void home_page(void)
{
    if (sl_home_tiles()) { metro_home_page(); return; }
    if (global_settings.sloppy_home_style == 2) { zune_home_page(); return; }
    lv_obj_t *p = box(ui_screen());
    lv_obj_add_style(p, &st_page, 0);
    lv_obj_set_size(p, W, H);
    lv_obj_add_event_cb(p, sl_wallpaper_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(p, sl_wallpaper_first, LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS, NULL);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p, wallpaper_nexus_tap_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_t *body = lv_obj_create(p);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, 0, SB_H);
    /* Let the list reach the screen edge. The mini player floats above it;
     * scroll padding keeps the last app row reachable when playback is on. */
    lv_obj_set_size(body, W, H - SB_H);
    lv_obj_add_event_cb(body, wallpaper_nexus_tap_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_hor(body, SL_GUTTER, 0);
    lv_obj_set_style_pad_top(body, SL_SP_S, 0);
    lv_obj_set_style_pad_bottom(body, 110, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *g = box(body);
    /* Music wide, then the six two across on the page's gutter */
    lv_obj_set_size(g, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(g, SL_GUTTER, 0);
    lv_obj_add_flag(g, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   /* the cards' press shrink and hairlines, whole */
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(g, LV_BASE_DIR_RTL, 0);   /* Hebrew and Arabic: from the right */
    home_music_card(g);
    home_cell(g, NULL, IC_PLAYLISTS, "Playlists", 0x697da5, ACT_PLAYLISTS, 0, 0);
    home_cell(g, NULL, IC_UPNEXT, "Up next", 0x7aa689, ACT_NOW, 1, 0);
    home_cell(g, NULL, IC_COVERFLOW, "Cover Flow", 0xd0663c, ACT_COVERFLOW, 0, 1);
    home_cell(g, NULL, IC_PLAYROOM, global_settings.sloppy_apps_folder ? "Apps" : "Playroom", 0xc47d70, ACT_GAMES, 1, 1);
    home_cell(g, LV_SYMBOL_BLUETOOTH, IC_NONE, "Bluetooth", 0x4e999f, ACT_BLUETOOTH, 0, 2);
    home_cell(g, LV_SYMBOL_SETTINGS, IC_NONE, "Settings", 0x657b93, ACT_SYSTEM, 1, 2);
    home_cells_even(g);
    ha_body = NULL;
    if (global_settings.sloppy_apps_folder)   /* in one folder: in Apps, a card */
    {
        ptr_attach(p, body, wallpaper_dark(wallpaper_id(false)) ? 0xffffff : C_TEXT);
        pages[npages++] = p;
        return;
    }
    /* the heading, and its pencil: Arrange apps and games */
    lv_obj_t *hr = box(body);
    lv_obj_set_size(hr, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(hr, LV_BASE_DIR_RTL, 0);
    lv_obj_t *head = section(hr, "APPS & GAMES");
    lv_obj_set_style_pad_top(head, SL_GUTTER + SL_SP_S, 0);
    lv_obj_t *pen = icon_btn(hr, LV_SYMBOL_EDIT, 44, ha_arrange_cb, NULL);
    if (wallpaper_dark(wallpaper_id(false))) lv_obj_set_style_text_color(lv_obj_get_child(pen, 0), lv_color_hex(0xdde3ea), 0);
    /* it sits on the wallpaper, not a card: on the photos (all dark) it
     * goes white like the status bar, or the light theme's grey vanishes */
    if (wallpaper_dark(wallpaper_id(false))) lv_obj_set_style_text_color(head, lv_color_hex(0xdde3ea), 0);
    ha_load();
    ha_body = body;
    ha_first = lv_obj_get_child_count(body);
    ha_rows();
    ptr_attach(p, body, wallpaper_dark(wallpaper_id(false)) ? 0xffffff : C_TEXT);
    pages[npages++] = p;
}

/* sym, or a drawn icon (sl_icon) when sym is NULL */
/* A rounded square in a colour, lit from above: the icon tiles of
 * Settings and of the Music page. */
static lv_obj_t *lit_square(lv_obj_t *parent, uint32_t tint, int size)
{
    lv_obj_t *ic = box(parent);
    lv_obj_set_size(ic, size, size);
    lv_obj_set_style_radius(ic, SL_R_ICON(size), 0);
    lv_obj_set_style_bg_color(ic, lv_color_lighten(lv_color_hex(tint), 36), 0);
    lv_obj_set_style_bg_grad_color(ic, lv_color_hex(tint), 0);
    lv_obj_set_style_bg_grad_dir(ic, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    return ic;
}
/* The hairline edge the panels of Settings have (set_group()). */
static void hairline(lv_obj_t *o)
{
    lv_obj_set_style_border_color(o, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_border_opa(o, 36, 0);
    lv_obj_set_style_border_width(o, sl_zune() ? 0 : 1, 0);
}
/* A tile sinks under the finger: the card's colour change plus a small
 * scale about its centre, on the press transitions. */
static void press_sink(lv_obj_t *o, int w, int h)
{
    lv_obj_set_style_transform_scale(o, SL_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(o, w / 2, 0);
    lv_obj_set_style_transform_pivot_y(o, h / 2, 0);
}
/* A Music tile is a Cards home card: icon leading top, name leading foot, count (in the language's
 * digit grouping) trailing top. h is the height the page's fold asks for, never less than the words need. */
#define MU_TILE_W HOME_CARD_W
static int music_tile_h(void)
{
    return 2 * SL_INSET + HOME_ICON + SL_SP_S + SL_SP_XS + lv_font_get_line_height(&ss_semibold_21);
}
static int music_low_h(void)
{
    return LV_MAX(SL_PILL_H + SL_SP_S, lv_font_get_line_height(&ss_semibold_21) + 2 * SL_GUTTER);
}
static void music_tile(lv_obj_t *g, int icon, const char *label, uint32_t c1, int k, int count, int h)
{
    bool rtl = sl_ui_rtl();
    lv_obj_t *t = home_card(g, MU_TILE_W);
    lv_obj_set_height(t, h);
    lv_obj_set_style_pad_all(t, 0, 0);
    lv_obj_set_style_transform_pivot_y(t, h / 2, 0);
    lv_obj_t *ic = lit_square(t, c1, HOME_ICON);
    lv_obj_align(ic, rtl ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, rtl ? -SL_INSET : SL_INSET, SL_INSET);
    lv_obj_center(sl_icon(ic, icon, 34, 0xffffff, c1));
    int lw = MU_TILE_W - 2 * SL_INSET;
    const char *tr = sl_tr(label);
    lv_obj_t *l = text(t, label, lv_text_get_width(tr, strlen(tr), &ss_semibold_21, 0) > lw ? &ss_semibold_18 : &ss_semibold_21, 0xffffff);
    lv_obj_set_width(l, lw);
    lv_obj_set_style_text_align(l, rtl ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
    sl_fit_now(l, lw);
    label_lines(l, 1);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, SL_INSET, -(SL_INSET - SL_SP_XS));
    if (count >= 0)
    {
        char n[16];
        static const lv_font_t *const f[SL_TEXT_STEPS] = { &ss_regular_21, &ss_regular_23, &ss_regular_26, &ss_regular_26 };
        lv_obj_t *c = text(t, sl_fmt_count(n, sizeof n, count), f[sl_text_step], C_SUB);
        /* on the icon's middle, at the far edge of its card; Zule has no
         * card to end at, so the count sits a gutter after the icon */
        int cy = SL_INSET + (HOME_ICON - lv_font_get_line_height(f[sl_text_step])) / 2;
        if (sl_zune()) lv_obj_align(c, rtl ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT,
                                    rtl ? -(SL_INSET + HOME_ICON + SL_GUTTER) : SL_INSET + HOME_ICON + SL_GUTTER, cy);
        else lv_obj_align(c, rtl ? LV_ALIGN_TOP_LEFT : LV_ALIGN_TOP_RIGHT, rtl ? SL_INSET : -SL_INSET, cy);
    }
    on_click(t, tile_cb, (void *)(intptr_t)k);
}
/* More ways in, a low card each: the name, and a chevron the way the
 * page reads */
static void music_low(lv_obj_t *g, const char *label, int k, int h)
{
    bool rtl = sl_ui_rtl();
    lv_obj_t *c = home_card(g, MU_TILE_W);
    lv_obj_set_height(c, h);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_style_transform_pivot_y(c, h / 2, 0);
    int lw = MU_TILE_W - 2 * SL_INSET - (sl_zune() ? 0 : 24);
    const char *tr = sl_tr(label);   /* a size down where it would be cut ("Favourite albums") */
    lv_obj_t *l = text(c, label, lv_text_get_width(tr, strlen(tr), &ss_semibold_21, 0) > lw ? &ss_semibold_18 : &ss_semibold_21, 0xffffff);
    lv_obj_set_width(l, lw);
    lv_obj_set_style_text_align(l, rtl ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
    label_lines(l, 1);
    lv_obj_align(l, rtl ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, rtl ? -SL_INSET : SL_INSET, 0);
    if (!sl_zune())
        lv_obj_align(text(c, rtl ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT, &sl_sym_18, C_DIM),
                     rtl ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, rtl ? SL_INSET - 2 : -(SL_INSET - 2), 0);
    on_click(c, tile_cb, (void *)(intptr_t)k);
}
static lv_obj_t *sq_glass(lv_obj_t *parent, uint32_t color);
/* Music: a search bar across the top, then six tiles. Files and Cover Flow
 * live on the home screen; shuffle is the big button atop All songs. */
/* The Music page's ways in, in the order and with the ones you keep:
 * music.txt on the card, "SLM1" then a line each, "<id> <hidden>". The
 * first six are tiles, the rest low cards, wherever they are moved. */
#define MU_FILE ROCKBOX_DIR "/gabagool/music.txt"
#define MU_N 18
static const struct { const char *sym; int icon; const char *name; uint32_t tint; int act; bool tile; } mu_defs[MU_N] = {
    { NULL, IC_FORYOU, "For you", 0xdb2f9c, ACT_FORYOU, true },
    { NULL, IC_SONGS, "Songs", 0x2d8ff0, ACT_ALL, true },
    { NULL, IC_ALBUMS, "Albums", 0x34b84e, ACT_ALBUMS, true },
    { NULL, IC_ARTISTS, "Artists", 0xf0872e, ACT_ARTISTS, true },
    { NULL, IC_PLAYLISTS, "Playlists", 0x697da5, ACT_PLAYLISTS, false },
    { NULL, IC_HEART, "Loved", 0xd94a4a, ACT_LOVED, false },
    { NULL, IC_NONE, "Genres", 0, ACT_GENRES, false },
    { NULL, IC_NONE, "Years", 0, ACT_YEARS, false },
    { NULL, IC_NONE, "Audiobooks", 0, ACT_BOOKS, false },
    { NULL, IC_ONRADIO, "Online Radio", 0x0aa9c7, ACT_WEBRADIO, true },
    { NULL, IC_NONE, "Album artists", 0, ACT_ALBUMARTISTS, false },
    { NULL, IC_NONE, "Favourite albums", 0, ACT_FAVALBUMS, false },
    { NULL, IC_NONE, "Recently played", 0, ACT_RECENTALBUMS, false },
    { NULL, IC_NONE, "Podcasts", 0, ACT_PODCASTS, false },
    { NULL, IC_NONE, "Books", 0, ACT_EBOOKS, false },
    { NULL, IC_NONE, "Server", 0, ACT_SUBSONIC, false },
    { NULL, IC_NONE, "Files", 0, ACT_FILES, false },   /* every folder on the card */
    { NULL, IC_OFFRADIO, "Offline Radio", 0x7c5ce6, ACT_OFFLINERADIO, true },
};
/* the order they come in until moved: the 6 main tiles (For you, Songs,
 * Albums, Artists, Offline Radio, Online Radio), then the lower menu cards */
static const uint8_t mu_first_order[MU_N] = { 0, 1, 2, 3, 17, 9, 10, 6, 7, 11, 12, 8, 14, 13, 15, 4, 5, 16 };
static uint8_t mu_order[MU_N];
static bool mu_hidden[MU_N], mu_read;
static void mu_load(void)
{
    if (mu_read) return;
    mu_read = true;
    for (int i = 0; i < MU_N; i++) { mu_order[i] = mu_first_order[i]; mu_hidden[i] = false; }
    char b[16 + MU_N * 8];
    int fd = open(MU_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got < 5 || strncmp(b, "SLM1\n", 5)) return;
    b[got] = '\0';
    bool seen[MU_N] = { false };
    uint8_t order[MU_N];
    int n = 0;
    for (char *q = b + 5; *q && n < MU_N; )
    {
        char *end;
        long id = strtol(q, &end, 10), hid;
        if (end == q) break;
        hid = strtol(end, &q, 10);
        if (id < 0 || id >= MU_N || seen[id]) continue;
        seen[id] = true;
        order[n++] = (uint8_t)id;
        mu_hidden[id] = hid != 0;
    }
    for (int i = 0; i < MU_N; i++) if (!seen[mu_first_order[i]]) order[n++] = mu_first_order[i];   /* added since: at the end */
    memcpy(mu_order, order, sizeof mu_order);
}
static void mu_save(void)
{
    char b[16 + MU_N * 8];
    int len = snprintf(b, sizeof b, "SLM1\n");
    for (int i = 0; i < MU_N; i++) len += snprintf(b + len, sizeof b - len, "%d %d\n", mu_order[i], mu_hidden[mu_order[i]]);
    if (len < 0) return;
    if ((size_t)len >= sizeof b) len = (int)sizeof b - 1;
    (void)sl_atomic_write(MU_FILE, b, (size_t)len);
}
static void music_page(void);
static void mu_arrange_page(void);
static lv_obj_t *mu_page_obj;            /* the Music page, rebuilt when Arrange Music closes over it */
static bool mu_dirty;
static void music_page_at(bool replace);
static void mu_page_deleted(lv_event_t *e) { if (lv_event_get_target(e) == mu_page_obj) mu_page_obj = NULL; }
static void mu_refresh_async(void *unused)
{
    (void)unused;
    if (mu_dirty && mu_page_obj && npages && pages[npages - 1] == mu_page_obj) music_page_at(true);
    mu_dirty = false;
}
static void mu_arrange_cb(lv_event_t *e) { (void)e; mu_arrange_page(); }
static void music_page(void) { music_page_at(false); }
static void music_page_at(bool replace)
{
    mu_load();
    bool rtl = sl_ui_rtl();
    lv_obj_t *p, *body = page_new("Music", &p);
    mu_page_obj = p;
    lv_obj_add_event_cb(p, mu_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(body, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(body, SL_GUTTER, 0);
    /* Hebrew and Arabic: the grid starts at the right, as the page reads */
    if (rtl) lv_obj_set_style_base_dir(body, LV_BASE_DIR_RTL, 0);
    lv_obj_add_flag(body, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   /* the cards' press shrink, whole */
    lv_obj_t *bar = box(body);
    lv_obj_set_size(bar, lv_pct(100), SL_PILL_H);
    lv_obj_set_style_radius(bar, SL_R_PILL, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    hairline(bar);
    press_motion(bar);
    lv_obj_align(sq_glass(bar, C_SUB), rtl ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, rtl ? -SL_INSET : SL_INSET, 0);
    /* the placeholder is the lightest words on the page: regular, a size
     * up from the body's and with the text size */
    static const lv_font_t *const ph_font[SL_TEXT_STEPS] = { &ss_regular_21, &ss_regular_23, &ss_regular_26, &ss_regular_26 };
    lv_obj_t *ph = text(bar, "Songs, albums, artists", ph_font[sl_text_step], C_SUB);
    lv_obj_set_width(ph, W - 2 * SL_GUTTER - 2 * SL_INSET - 24 - SL_GUTTER);
    lv_obj_set_style_text_align(ph, rtl ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
    label_lines(ph, 1);
    lv_obj_align(ph, rtl ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, rtl ? -(SL_INSET + 24 + SL_GUTTER) : SL_INSET + 24 + SL_GUTTER, 0);
    on_click(bar, tile_cb, (void *)(intptr_t)ACT_SEARCH);
    /* A deliberate fold: with the mini player up, the last row on screen ends a gutter above it and
     * the next starts under it; the tiles take the height that lands it. */
    int nt = 0, nl = 0;
    for (int i = 0; i < MU_N; i++) if (!mu_hidden[i]) { if (mu_defs[i].tile) nt++; else nl++; }
    int rows = (nt + 1) / 2, hc = music_tile_h(), lh = music_low_h(), h = hc;
    int y0 = SB_H + SL_HDR_H + SL_SP_XS + SL_PILL_H + SL_GUTTER;     /* the tiles' top on screen */
    int fold = H - SL_FLOAT - 82 - SL_GUTTER;                            /* a gutter above the mini player */
    if (rows)
    {
        int a = nl ? (fold - y0 - rows * SL_GUTTER - lh) / rows : 0, b = (fold - y0 - (rows - 1) * SL_GUTTER) / rows;
        if (a >= hc && a <= hc + SL_SP_S + SL_SP_XS) h = a;
        else if (b >= hc && b <= hc + 2 * SL_GUTTER) h = b;
    }
    /* six colours a step apart round the wheel, no two neighbours alike;
     * then more ways in as low cards; in the order Arrange Music keeps */
    for (int pass = 0; pass < 2; pass++)   /* the tiles, then the cards */
    for (int i = 0; i < MU_N; i++)
    {
        int id = mu_order[i];
        if (mu_hidden[id] || mu_defs[id].tile != !pass) continue;
        if (mu_defs[id].tile)
        {
            int act = mu_defs[id].act;
            int count = act == ACT_ALL ? sl_lib.n_tracks : act == ACT_ALBUMS ? sl_lib.n_albums : act == ACT_ARTISTS ? tg_n_artists() : -1;
            music_tile(body, mu_defs[id].icon, mu_defs[id].name, mu_defs[id].tint, act, count, h);
        }
        else music_low(body, mu_defs[id].name, mu_defs[id].act, lh);
    }
    if (sl_lib.n_tracks) header_button(p, LV_SYMBOL_SHUFFLE, tile_cb, (void *)(intptr_t)ACT_SHUFFLE);
    header_button(p, LV_SYMBOL_EDIT, mu_arrange_cb, NULL);
    if (replace) page_replace(p, true); else page_push(p);
}

static void classic_accept_cb(lv_event_t *e)
{
    (void)e;
#ifndef SLOPPY_STRESS
    want_classic = true;
#endif
}
static void classic_cancel_cb(lv_event_t *e) { (void)e; page_pop(); }
static void dual_boot_accept_cb(lv_event_t *e)
{
    (void)e;
#ifdef HIBY_R1
    const char *path = ROCKBOX_DIR "/sloppy/boot-menu.once";   /* the old folder: what the boot menu reads, old ones too */
    mkdir(ROCKBOX_DIR "/sloppy");
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    bool saved = fd >= 0;
    if (saved)
    {
        saved = write(fd, "1", 1) == 1 && fsync(fd) == 0;
        if (close(fd) != 0) saved = false;
    }
    if (!saved)
    {
        remove(path);
        toast_warn("Could not prepare the boot menu. Check the card.");
        return;
    }
    settings_save();
    hist_flush();
    notes_flush();
    sl_log("power: restarting into the dual boot screen");   /* a clean end: no crash report for it */
    sl_log_flush();
    system_reboot();
#else
    toast("The dual boot screen is available on the R1 only.");
#endif
}
static void dual_boot_confirm_page(void)
{
    lv_obj_t *p, *body = page_new("Start menu", &p);
    set_confirm(body, "RESTART",
        "Restart to choose GabagoolOS, the stock player or Tools. The choice screen appears once; later starts go straight to GabagoolOS. Hold Volume Down at power-on to open it again.",
        "Stay in GabagoolOS", "Keep listening", classic_cancel_cb,
        "Restart to dual boot", "Show the player selection screen once", dual_boot_accept_cb, false);
    page_push(p);
}
static void classic_confirm_page(void)
{
    lv_obj_t *p, *body = page_new("Open Rockbox?", &p);
    set_confirm(body, "LEAVE GABAGOOLOS MENUS",
        "Classic Rockbox opens its original menus. Your music stays on the player. GabagoolOS returns after a restart.",
        "Stay in GabagoolOS", "Keep using this interface", classic_cancel_cb,
        "Open Classic Rockbox", "Confirm the switch", classic_accept_cb, false);
    page_push(p);
}

#define WF_KB_H KB_H                    /* the keyboard's height (sloppy_kb.inc), for pages that make room for it */
static void wf_kb_build(lv_obj_t *p, lv_obj_t *ta, int kind, lv_event_cb_t enter, const char *enter_label);
#include "sloppy_pet.inc"
#include "sloppy_ragdoll.inc"
#include "sloppy_snake.inc"
#include "sloppy_radio.inc"
#include "sloppy_spoon.inc"
#include "sloppy_chance.inc"
#include "sloppy_chess.inc"
#include "sloppy_clicker.inc"
#include "sloppy_metronome.inc"
#include "sloppy_spacey.inc"
#include "sloppy_books.inc"

/* empty or missing database: explain and offer to build it */
static lv_obj_t *nolib, *nolib_txt;
static void nolib_build(void)
{
    nolib = box(ui_screen());
    lv_obj_add_style(nolib, &st_page, 0);
    lv_obj_set_size(nolib, W, H);
    lv_obj_t *t = text(nolib, "Getting your music ready", &ss_bold_28, 0xffffff);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 220);
    lv_obj_t *s = text(nolib, "Rockbox is building its music database.\nThis happens once and takes a few minutes.", &ss_regular_18, C_SUB);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 270);
    lv_obj_t *sp = lv_spinner_create(nolib);
    lv_obj_set_size(sp, 80, 80);
    lv_obj_align(sp, LV_ALIGN_TOP_MID, 0, 360);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    nolib_txt = text(nolib, "", &ss_regular_16, C_DIM);
    lv_obj_set_width(nolib_txt, W - 60);
    lv_obj_set_style_text_align(nolib_txt, LV_TEXT_ALIGN_CENTER, 0);
    label_lines(nolib_txt, 2);
    lv_obj_align(nolib_txt, LV_ALIGN_TOP_MID, 0, 470);
}
/* what the database builder is doing right now */
static void nolib_update(void)
{
    if (!nolib_txt) return;
    struct tagcache_stat *st = tagcache_get_stat();
    char b[96];
    const char *cur = (const char *)st->curentry;
    if (st->commit_delayed)
        strlcpy(b, "Almost done. Restart the player to finish.", sizeof b);
    else if (st->commit_step > 0)
        snprintf(b, sizeof b, "Saving the library (step %d)", st->commit_step);
    else if (cur)
    {
        const char *leaf = strrchr(cur, '/');
        snprintf(b, sizeof b, "Looking in %s", leaf && leaf[1] ? leaf + 1 : cur);
    }
    else
        strlcpy(b, "Starting", sizeof b);
    if (strcmp(lv_label_get_text(nolib_txt), b))
        lv_label_set_text(nolib_txt, b);
}

/* The loading banner rises in, carries a progress track that glides between
 * the quarter-second updates (or sweeps while the total is unknown), and
 * fades away when the library lands instead of vanishing mid-frame. */
#define BANNER_TRACK (W - 88)
static void banner_set_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void banner_set_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void banner_set_w(void *o, int32_t v) { lv_obj_set_width(o, v); }
static void banner_set_x(void *o, int32_t v) { lv_obj_set_x(o, v); }
static void banner_gone(lv_anim_t *a) { lv_obj_delete(a->var); }
static void banner_fade(lv_obj_t *o, int y0, int y1, int o0, int o1, int ms, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_values(&a, y0, y1);
    lv_anim_set_exec_cb(&a, banner_set_y);
    lv_anim_start(&a);
    lv_anim_set_values(&a, o0, o1);
    lv_anim_set_exec_cb(&a, banner_set_opa);
    if (done) lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
static void banner_sweep(void)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, lib_banner_fill);
    lv_anim_set_values(&a, 0, BANNER_TRACK * 7 / 10);
    lv_anim_set_duration(&a, SL_T_LOOP);
    lv_anim_set_playback_duration(&a, SL_T_LOOP);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, banner_set_x);
    lv_anim_start(&a);
}
static void banner_show(void)
{
    if (lib_banner || !sl_lib_scanning()) return;   /* library.bin is read in under a second: no banner */
    lib_banner = box(lv_layer_top());
    lv_obj_set_size(lib_banner, W - 40, 60);
    lv_obj_align(lib_banner, LV_ALIGN_BOTTOM_MID, 0, -110);
    lv_obj_set_style_radius(lib_banner, SL_R_LG, 0);
    /* a lifted surface, so it floats above the tiles rather than cutting them */
    lv_obj_set_style_bg_color(lib_banner, lv_color_hex(C_CARD_P), 0);
    lv_obj_set_style_bg_opa(lib_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(lib_banner, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_border_opa(lib_banner, LV_OPA_30, 0);
    lv_obj_set_style_border_width(lib_banner, 1, 0);
    lib_banner_txt = text(lib_banner, "Loading your library", &ss_semibold_18, C_TEXT);
    lv_obj_align(lib_banner_txt, LV_ALIGN_TOP_MID, 0, 9);
    lv_obj_t *track = box(lib_banner);
    lv_obj_set_size(track, BANNER_TRACK, 5);
    lv_obj_align(track, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_radius(track, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(track, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(track, true, 0);
    lib_banner_fill = box(track);
    lv_obj_set_size(lib_banner_fill, BANNER_TRACK * 3 / 10, 5);
    lv_obj_set_style_radius(lib_banner_fill, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(lib_banner_fill, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(lib_banner_fill, LV_OPA_COVER, 0);
    banner_sweep();
    banner_fade(lib_banner, 20, 0, LV_OPA_TRANSP, LV_OPA_COVER, SL_T_PAGE, NULL);
}
static void banner_update(void)
{
    if (!lib_banner) return;
    char b[64];
    if (sl_lib.scan_total > 0)
    {
        int pct = sl_lib.scan_done * 100 / sl_lib.scan_total;
        snprintf(b, sizeof b, "Loading your library · %d%%", pct);
        int w = BANNER_TRACK * (pct < 3 ? 3 : pct > 100 ? 100 : pct) / 100;
        if (lv_anim_get(lib_banner_fill, banner_set_x))
        {
            lv_anim_delete(lib_banner_fill, banner_set_x);
            lv_obj_set_x(lib_banner_fill, 0);
        }
        /* glide to the new width over the next update interval */
        lv_anim_delete(lib_banner_fill, banner_set_w);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, lib_banner_fill);
        lv_anim_set_values(&a, lv_obj_get_width(lib_banner_fill), w);
        lv_anim_set_duration(&a, SL_T_PAGE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, banner_set_w);
        lv_anim_start(&a);
    }
    else
        snprintf(b, sizeof b, "Loading your library · %d songs", sl_lib.scan_done);
    lv_label_set_text(lib_banner_txt, b);
}
static void banner_hide(void)
{
    if (!lib_banner) return;
    lv_obj_t *o = lib_banner;
    lv_anim_delete(lib_banner_fill, NULL);
    lib_banner = lib_banner_txt = lib_banner_fill = NULL;
    banner_fade(o, 0, 16, lv_obj_get_style_opa(o, 0), LV_OPA_TRANSP, SL_T_FAST, banner_gone);
}

/* hardware keys */
static lv_obj_t *hud, *hud_lvl, *hud_fill, *hud_txt;
static lv_timer_t *hud_timer;
static bool hud_dragging;
/* Long enough to reach the screen after pressing a side key */
#define VOL_HUD_SHOW_MS 2600
#define VOL_HUD_AFTER_TOUCH_MS 1500
#define VOL_HUD_W 72
#define VOL_HUD_H 260
#define VOL_HUD_RIM 2
#define VOL_HUD_PAD 28                      /* extra touch margin around it */
#define VOL_HUD_OFF (VOL_HUD_W + 24)       /* slid out past the right edge */
static void hud_touch(lv_event_t *e);
/* It glides in from the edge like the charging drop: dark glass with a
 * rim of light, settling with a little overshoot, and glides back out. */
static void hud_slide(void *o, int32_t v)
{
    int opa = 255 - (v > 0 ? v : 0) * 255 / VOL_HUD_OFF;
    lv_obj_set_style_translate_x(o, v, 0);
    lv_obj_set_style_opa(o, (lv_opa_t)(opa < 0 ? 0 : opa > 255 ? 255 : opa), 0);
}
static void hud_gone(lv_anim_t *a)
{
    if (!hud_dragging) lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN);
}
static void hud_glide(bool in)
{
    lv_anim_t a;
    lv_anim_delete(hud, hud_slide);
    lv_anim_init(&a);
    lv_anim_set_var(&a, hud);
    lv_anim_set_values(&a, lv_obj_get_style_translate_x(hud, 0), in ? 0 : VOL_HUD_OFF);
    lv_anim_set_duration(&a, in ? SL_T_SLOW : SL_T_PAGE);
    lv_anim_set_path_cb(&a, in ? lv_anim_path_overshoot : lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, hud_slide);
    if (!in) lv_anim_set_completed_cb(&a, hud_gone);
    lv_anim_start(&a);
}
static void hud_hide(lv_timer_t *t)
{
    if (!hud_dragging) hud_glide(false);
    lv_timer_pause(t);
}
static bool hud_hit(int x, int y)
{
    if (!hud || lv_obj_has_flag(hud, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(hud, &a);
    return x >= a.x1 - VOL_HUD_PAD && x <= a.x2 + VOL_HUD_PAD &&
           y >= a.y1 - VOL_HUD_PAD && y <= a.y2 + VOL_HUD_PAD;
}
/* The level is a window as tall as the volume over a bar-sized pill, so its bottom keeps the round
 * end at any level, even below one radius. The colour runs light to shade over the filled part only. */
static void hud_level(void *o, int32_t v)
{
    lv_obj_set_height(o, v);
    int stop = VOL_HUD_H > 0 ? 255 * (VOL_HUD_H - v) / VOL_HUD_H : 0;
    lv_obj_set_style_bg_main_stop(hud_fill, (int32_t)(stop < 0 ? 0 : stop > 255 ? 255 : stop), 0);
}
/* smooth: a key press eases the level to its new height; a finger on the
 * bar moves it directly */
static void hud_update(bool smooth)
{
    int v = volume_pct(), to = VOL_HUD_H * v / 100;
    char b[8];
    snprintf(b, sizeof b, "%d", v);
    lv_label_set_text(hud_txt, b);
    /* the number sits at the top: dark once the fill reaches it */
    lv_obj_set_style_text_color(hud_txt, lv_color_hex(to > VOL_HUD_H - 44 && !sl_zune() ? 0x16191f : 0xffffff), 0);
    lv_anim_delete(hud_lvl, hud_level);
    if (!smooth) { hud_level(hud_lvl, to); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, hud_lvl);
    lv_anim_set_values(&a, lv_obj_get_height(hud_lvl), to);
    lv_anim_set_duration(&a, SL_T_FAST);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, hud_level);
    lv_anim_start(&a);
}
static void hud_show(void)
{
    if (!hud)
    {
        hud = box(lv_layer_top());
        lv_obj_set_size(hud, VOL_HUD_W, VOL_HUD_H);
        lv_obj_align(hud, LV_ALIGN_TOP_RIGHT, -12, 110);
        lv_obj_set_style_radius(hud, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(hud, lv_color_hex(0x262a31), 0);
        lv_obj_set_style_bg_grad_color(hud, lv_color_hex(0x050506), 0);
        lv_obj_set_style_bg_grad_dir(hud, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(hud, 235, 0);
        lv_obj_set_style_border_width(hud, VOL_HUD_RIM, 0);
        lv_obj_set_style_border_color(hud, lv_color_hex(0xdfe9e2), 0);
        lv_obj_set_style_border_opa(hud, 70, 0);
        lv_obj_set_style_border_post(hud, true, 0);           /* the rim over the fill */
        sl_elevate(hud, SL_E3, 0);
        lv_obj_add_flag(hud, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_remove_flag(hud, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(hud, VOL_HUD_PAD);
        lv_obj_add_event_cb(hud, hud_touch, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(hud, hud_touch, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(hud, hud_touch, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(hud, hud_touch, LV_EVENT_PRESS_LOST, NULL);
        hud_lvl = box(hud);
        lv_obj_set_width(hud_lvl, VOL_HUD_W);
        /* children sit inside the rim: this puts the level on the outline */
        lv_obj_align(hud_lvl, LV_ALIGN_BOTTOM_MID, 0, VOL_HUD_RIM);
        hud_fill = box(hud_lvl);
        lv_obj_set_size(hud_fill, VOL_HUD_W, VOL_HUD_H);
        lv_obj_align(hud_fill, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_radius(hud_fill, SL_R_FULL, 0);
        lv_obj_set_style_bg_opa(hud_fill, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_dir(hud_fill, LV_GRAD_DIR_VER, 0);
        /* light from the window, across the top of the glass */
        lv_obj_t *hi = box(hud);
        lv_obj_set_size(hi, VOL_HUD_W - 18, 34);
        lv_obj_align(hi, LV_ALIGN_TOP_MID, 0, 5);
        lv_obj_set_style_radius(hi, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(hi, lv_color_white(), 0);
        lv_obj_set_style_bg_main_opa(hi, 60, 0);
        lv_obj_set_style_bg_grad_color(hi, lv_color_white(), 0);
        lv_obj_set_style_bg_grad_opa(hi, 0, 0);
        lv_obj_set_style_bg_grad_dir(hi, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(hi, LV_OPA_COVER, 0);
        hud_txt = text(hud, "", &ss_semibold_18, 0xffffff);
        lv_obj_align(hud_txt, LV_ALIGN_TOP_MID, 0, 12);
        hud_timer = lv_timer_create(hud_hide, VOL_HUD_SHOW_MS, NULL);
        hud_slide(hud, VOL_HUD_OFF);
    }
    lv_obj_set_style_bg_color(hud_fill, sl_zune() ? lv_color_hex(ZN_PINK) : lv_color_white(), 0);
    lv_obj_set_style_bg_grad_color(hud_fill, sl_zune() ? lv_color_hex(ZN_PINK) : lv_color_hex(0xc9d3dc), 0);
    bool hidden = lv_obj_has_flag(hud, LV_OBJ_FLAG_HIDDEN) || lv_obj_get_style_translate_x(hud, 0) > 0;
    hud_update(!hidden);                  /* arriving, it shows the level at once */
    lv_obj_remove_flag(hud, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(hud);          /* over the lock screen too */
    if (hidden || lv_anim_get(hud, hud_slide)) hud_glide(true);
    lv_timer_set_period(hud_timer, VOL_HUD_SHOW_MS);
    lv_timer_reset(hud_timer);
    if (!hud_dragging) lv_timer_resume(hud_timer);
}
static void hud_set_pct(int pct)
{
    if (sl_line_out_held()) return;      /* Line out: it stays at 100 */
    int volume = volume_from_pct(pct);
    if (volume != global_status.volume)
    {
        global_status.volume = volume;
        setvol();
        statusbar_update();
    }
    hud_update(false);
}
/* Slide anywhere on (or near) the bar and the level follows the finger
 * from where it was, rather than jumping to it; a tap that does not move
 * sets the level where it lands. */
static void hud_touch(lv_event_t *e)
{
    static int y0, pct0;
    static bool moved;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    lv_area_t area;
    lv_obj_get_coords(hud, &area);
    int h = area.y2 - area.y1;
    if (code == LV_EVENT_PRESSED)
    {
        hud_dragging = true;
        lv_timer_pause(hud_timer);
        y0 = p.y; pct0 = volume_pct(); moved = false;
        return;
    }
    if (code == LV_EVENT_PRESSING)
    {
        int dy = y0 - p.y;
        if (!moved && (dy > 6 || dy < -6)) { moved = true; y0 = p.y; pct0 = volume_pct(); dy = 0; }
        if (moved) hud_set_pct(pct0 + dy * 100 / h);
        return;
    }
    if (code == LV_EVENT_RELEASED && !moved && in)
        hud_set_pct((area.y2 - p.y) * 100 / h);
    hud_dragging = false;
    lv_timer_set_period(hud_timer, VOL_HUD_AFTER_TOUCH_MS);
    lv_timer_reset(hud_timer);
    lv_timer_resume(hud_timer);
}

#include "sloppy_volhold.h"
/* A press moves the volume by Settings > Sound > Volume button step. */
static void volume_move(int steps)
{
    if (sl_line_out_held()) { toast("Line out is on. The volume is fixed."); return; }
    adjust_volume(steps);
    if (lp_volume_shown()) lp_refresh();   /* its own bar moves at once */
    else hud_show();
    statusbar_update();
    /* With music playing, the music getting louder is the answer.
     * Otherwise a tick that climbs with the level says where it is. */
    if (!is_playing())
        sfx_play_ex(SFX_UI_TICK, 80 + volume_pct() * 40 / 100, 100);
}
static void volume_key(int dir) { volume_move(dir * sl_vol_step()); }

/* Previous, as on any player: back to the start of the song first, then
 * to the song before when pressed again near the start. */
/* Next and previous step through a cue sheet's tracks inside their file */
static void cue_seek(long ms)
{
    if (!(audio_status() & AUDIO_STATUS_PAUSE)) audio_pre_ff_rewind();
    audio_ff_rewind(ms);
}
static void sl_next(void)
{
    if (global_settings.repeat_mode == REPEAT_AB) np_ab_end(false);   /* a skip ends a loop, quietly */
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    int t = cue_now(id3, NULL, NULL);
    if (t >= 0 && t + 1 < sl_lib.n_tracks && sl_lib.tracks[t + 1].cue == sl_lib.tracks[t].cue + 1
        && sl_track_path_is(t + 1, id3->path))
    { cue_seek(sl_lib.tracks[t + 1].start); return; }
    heard_ask("next", true);
    audio_next();
}
/* the song before, never a restart (a swipe back): in a cue sheet, its track before */
static void sl_prev_song(void)
{
    if (global_settings.repeat_mode == REPEAT_AB) np_ab_end(false);
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    int t = cue_now(id3, NULL, NULL);
    if (t > 0 && sl_lib.tracks[t].cue > 1 && sl_track_path_is(t - 1, id3->path)) { cue_seek(sl_lib.tracks[t - 1].start); return; }
    heard_ask("previous", true);
    audio_prev();
}
static void sl_prev(void)
{
    if (global_settings.repeat_mode == REPEAT_AB) np_ab_end(false);
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    long cs;
    int t = cue_now(id3, &cs, NULL);
    if (t >= 0)
    {
        if ((long)id3->elapsed - cs > 3000) { cue_seek(cs); return; }   /* back to its start */
        if (sl_lib.tracks[t].cue > 1 && t > 0 && sl_track_path_is(t - 1, id3->path))
        { cue_seek(sl_lib.tracks[t - 1].start); return; }
    }
    if (id3 && id3->elapsed > 3000)
    {
        heard_ask("back to the start", true);
        if (!(audio_status() & AUDIO_STATUS_PAUSE))
            audio_pre_ff_rewind();
        audio_ff_rewind(0);
    }
    else
    {
        heard_ask("previous", true);
        audio_prev();
    }
}

/* What a key can do (Settings > Buttons). A book playing, next and
 * previous are 30 seconds ahead and back rather than a chapter. */
enum { KA_NONE, KA_PLAY, KA_NEXT, KA_PREV, KA_NP, KA_BACK, KA_AHEAD };
static bool sl_book_now(void)
{
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    return id3 && (audiobooks_is_book(id3->path) || sl_pod_is_episode(id3->path));   /* a podcast episode too */
}
static void np_book_skip(int side);
static void key_do(int act)
{
    bool book = (act == KA_NEXT || act == KA_PREV) && sl_book_now();
    switch (act)
    {
        case KA_PLAY: toggle_play(); break;
        case KA_NEXT: if (book) np_book_skip(1); else sl_next(); break;
        case KA_PREV: if (book) np_book_skip(-1); else sl_prev(); break;
        case KA_NP: if (np_open || !(audio_status() & AUDIO_STATUS_PLAY)) toggle_play(); else np_show(); break;
    }
}
/* Held, a seek key scrubs through the song in steps you can hear: small
 * at first, longer the longer it is held. It stops short of the end
 * rather than running into the next song. */
#define KEY_HOLD_MS     600
#define KEY_SEEK_EVERY  300
#define KEY_DOUBLE_MS   250
/* The wired in-line remote listens while a plug is in and its keys are
 * wanted (Settings > Buttons > Headset and Bluetooth controls), not on
 * Line out or while the sound goes to Bluetooth or USB-C */
static bool remote_wanted;                  /* what was last asked: the harness reads it */
static void remote_apply(void)
{
#ifdef HAVE_HEADPHONE_DETECTION
    bool on = global_settings.sloppy_remote_keys && headphones_inserted() && !global_settings.sloppy_line_out;
#else
    bool on = global_settings.sloppy_remote_keys && !global_settings.sloppy_line_out;
#endif
#if defined(HAVE_HIBY_BLUETOOTH) && !defined(SIMULATOR)
    if (bt_is_routed_fast()) on = false;
#endif
    if (sl_usbc_on()) on = false;
    remote_wanted = on;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    extern void hiby_remote_apply(bool on);
    hiby_remote_apply(on);
#endif
}
static void key_seek(int dir, uint32_t held_ms)
{
    static uint32_t last;
    uint32_t now = sl_ms();
    if (held_ms && now - last < KEY_SEEK_EVERY) return;
    last = now;
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    if (!id3 || !id3->length) return;
    long step = held_ms < 3000 ? 5000 : held_ms < 8000 ? 15000 : 30000;
    long to = (long)id3->elapsed + dir * step;
    if (to < 0) to = 0;
    if (to > (long)id3->length - 2000) to = (long)id3->length - 2000;
    if (to < 0 || to == (long)id3->elapsed) return;
    if (!(audio_status() & AUDIO_STATUS_PAUSE)) audio_pre_ff_rewind();
    audio_ff_rewind(to);
}
/* A key: press, hold (KEY_HOLD_MS) and, when set, a second press within KEY_DOUBLE_MS. Only keys with a
 * double-press action wait; the rest answer on release. The release after a hold does nothing more. */
struct sl_key { uint32_t down_at, up_at; bool down, held, second; int pending; lv_timer_t *wait; };
static struct sl_key key_play, key_next, key_rnext, key_rprev;   /* the player's keys, then a remote's next and previous */
static void key_wait_cb(lv_timer_t *t)
{
    struct sl_key *k = lv_timer_get_user_data(t);
    k->wait = NULL;
    int act = k->pending;
    k->pending = KA_NONE;
    key_do(act);
}
static void key_event(struct sl_key *k, long btn, int press, int hold, int twice)
{
    bool rel = btn & BUTTON_REL, repeat = btn & BUTTON_REPEAT;
    if (!rel && !repeat)
    {
        k->down = true; k->held = false; k->down_at = sl_ms();
        k->second = k->wait != NULL;      /* the second press of a double */
        if (k->second)
        {
            lv_timer_delete(k->wait);
            k->wait = NULL;
            k->pending = KA_NONE;
            key_do(twice);
        }
        return;
    }
    if (!rel)
    {
        if (!k->down || k->second || hold == KA_NONE) return;
        uint32_t held = sl_ms() - k->down_at;
        if (held < KEY_HOLD_MS) return;
        if (hold == KA_BACK || hold == KA_AHEAD)
        {
            key_seek(hold == KA_AHEAD ? 1 : -1, k->held ? held : 0);
            k->held = true;
        }
        else if (!k->held) { k->held = true; key_do(hold); }
        return;
    }
    bool held = k->held, second = k->second;
    k->down = k->held = k->second = false;
    if (held || second) return;
    if (twice == KA_NONE) { key_do(press); return; }
    k->pending = press;
    k->wait = lv_timer_create(key_wait_cb, KEY_DOUBLE_MS, k);
    lv_timer_set_repeat_count(k->wait, 1);
}
/* The middle button of USB-C earphones: they send each click as it is, so the clicks are counted here, as
 * the wired remote's driver does for the jack: one plays or pauses, two skip on, three go back.
 * Bluetooth headphones count their own. */
#define CLICK_WAIT_MS 500                    /* from one click's end to the next one's: a stiff button took 270 to 352 */
static int clicks_n;
static lv_timer_t *clicks_wait;
static void clicks_do(void)
{
    int n = clicks_n;
    clicks_n = 0;
    if (!sl_usbc_on()) return;               /* pulled out meanwhile: paused by that, and left so */
    key_do(n == 1 ? KA_PLAY : n == 2 ? KA_NEXT : KA_PREV);
}
static void clicks_wait_cb(lv_timer_t *t) { (void)t; clicks_wait = NULL; clicks_do(); }
static void headset_play(void)
{
    if (!sl_usbc_on()) { toggle_play(); return; }
    clicks_n++;
    if (clicks_wait) { lv_timer_delete(clicks_wait); clicks_wait = NULL; }
    if (clicks_n >= 3) { clicks_do(); return; }
    clicks_wait = lv_timer_create(clicks_wait_cb, CLICK_WAIT_MS, NULL);
    lv_timer_set_repeat_count(clicks_wait, 1);
}
static const int key_play_press[] = { KA_PLAY, KA_NEXT, KA_PREV, KA_NP };
static const int key_play_twice[] = { KA_NONE, KA_NEXT, KA_PREV, KA_NP };
static const int key_next_hold[] = { KA_NONE, KA_PREV, KA_AHEAD };
static const int key_next_twice[] = { KA_NONE, KA_PREV, KA_PLAY };
static int key_pick(const int *acts, int n, int i) { return acts[i >= 0 && i < n ? i : 0]; }
/* the player's own play key, as set in Settings > Buttons */
static void play_key(long btn)
{
    key_event(&key_play, btn, key_pick(key_play_press, 4, global_settings.sloppy_play_key),
              global_settings.sloppy_play_hold == 1 ? KA_BACK : KA_NONE,
              key_pick(key_play_twice, 4, global_settings.sloppy_play_double));
}
/* The R1 has a next key and no previous key. A tap skips ahead (in a
 * book, 30 seconds ahead or back, as chosen); holding it goes back a
 * song or scrubs ahead; pressing it twice does what was chosen. */
static void next_key(long btn)
{
    int press = sl_book_now() && global_settings.sloppy_book_next == 1 ? KA_PREV : KA_NEXT;
    key_event(&key_next, btn, press, key_pick(key_next_hold, 3, global_settings.sloppy_next_hold),
              key_pick(key_next_twice, 3, global_settings.sloppy_next_double));
}
static void bye_cancel(void);
static volatile uint32_t sl_beat_ms;   /* the watchdog's heartbeat; 0 holds it */
static bool sl_pass_slept;              /* this loop pass put the player to sleep and woke it: no stall */
static uint32_t sl_sleep_down_ms;       /* what going down and back up took, the sleep itself not counted */
/* Where the interface was when USB mode came, for the USB trace: the top
 * page by its title (its first label that is not the back arrow). */
static const char *sl_label_in(lv_obj_t *o, int depth)
{
    if (lv_obj_check_type(o, &lv_label_class) && strcmp(lv_label_get_text(o), LV_SYMBOL_LEFT))
        return lv_label_get_text(o);
    if (depth <= 0) return NULL;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    {
        const char *t = sl_label_in(lv_obj_get_child(o, i), depth - 1);
        if (t) return t;
    }
    return NULL;
}
static void sl_usb_where(char *b, size_t n)
{
    const char *top = npages > 1 ? sl_label_in(pages[npages - 1], 4) : NULL;
    snprintf(b, n, "%s%s%s, %d page%s deep%s%s, screen %s",
             npages > 1 ? "page \"" : "home", npages > 1 ? (top ? top : "?") : "", npages > 1 ? "\"" : "",
             npages, npages == 1 ? "" : "s", np_open ? ", Now Playing open" : "", cf_is_open() ? ", Cover Flow open" : "",
             sl_power.mode == SL_POWER_ACTIVE ? "on" : sl_power.mode == SL_POWER_DIM ? "dim" :
             sl_power.mode == SL_POWER_LOCKED ? "locked" : "dark");
}
#if defined(HIBY_R1) && !defined(SIMULATOR)
#define SL_USB_TRACE(...) usb_trace(__VA_ARGS__)
#else
static char sl_usb_traced[1024];         /* the test reads them */
#define SL_USB_TRACE(...) do { size_t l_ = strlen(sl_usb_traced); \
    if (l_ < sizeof sl_usb_traced - 1) snprintf(sl_usb_traced + l_, sizeof sl_usb_traced - l_, __VA_ARGS__); } while (0)
#endif
static void handle_button(long btn)
{
    if (btn & SYS_EVENT)
    {
        /* the tick repeats a Bluetooth event until it is acted on */
        static long last_event;
        if (btn != last_event) sl_log("system event %lx", btn);
        last_event = btn;
#ifdef HAVE_HIBY_BLUETOOTH
        if (btn == SYS_BT_PLUGGED) { sl_bt_auto_request(); return; }
#endif
        /* Headphones in or out, a battery reading: Rockbox handles these
         * without drawing (unplugging pauses). Handing it the display
         * lit a dark player in a pocket to its lock screen every time. */
        if (((unsigned long)btn >> SYS_EVENT_CLS_SHIFT & 7) == SYS_EVENT_CLS_PLUG ||
            btn == SYS_BATTERY_UPDATE)
        {
            bool was_playing = is_playing();
            if (btn == SYS_PHONE_UNPLUGGED && sl_usbc_on()) return;   /* the song plays over USB-C */
            if (btn == SYS_BT_UNPLUGGED && sl_usbc_on()) return;      /* sl_usbc_watch sees to it */
            default_event_handler(btn);
            remote_apply();                   /* the wired remote listens while a plug is in */
            if (btn == SYS_PHONE_UNPLUGGED && was_playing && !is_playing())
                notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "headphones", "Paused. Headphones unplugged.");
#if defined(HAVE_HIBY_BLUETOOTH) && !defined(SIMULATOR)
            if (btn == SYS_BT_UNPLUGGED && !bt_is_routed_fast())
            {
                if (was_playing && !is_playing())
                    notify_ex(NS_BT, NOTE_INFO, 0, NA_BT, "bluetooth", "Paused. Bluetooth headphones disconnected.");
                statusbar_update();           /* the jack's level now (sloppy_bt_lost) */
                sl_bt_known = false;          /* the page asks the stack again */
                if (sl_bt_page_obj && !sl_bt_busy) sl_bt_begin(SL_BT_JOB_REFRESH, "");
                sl_bt_on_lost();              /* out of range or flat: looked for again, backing off */
            }
#endif
            return;
        }
        /* USB screen, shutdown prompt etc draw with Rockbox's own UI; take
         * the screen back afterwards */
        radio_flush();
        hist_flush();
    notes_flush();
        clicker_flush();
        nw_flush();
        rd_flush();                     /* where a book was left */
        /* Hold the watchdog: a log line now would land on a card the computer has mounted (left dirty,
         * the Mac refused it). The loop's next pass starts the heartbeat again. */
        sl_beat_ms = 0;
        sl_power_suspend();
        /* The card belongs to the computer during USB mode, so nothing is
         * logged while it lasts: note the battery either side instead, to
         * tell whether the computer charged it. */
        bool usb = btn == SYS_USB_CONNECTED;
        uint32_t usb_from = sl_ms();
        if (usb)
        {
            char where[160];
            sl_usb_where(where, sizeof where);
            SL_USB_TRACE("ui: USB mode asked on %s", where);
            sl_log("usb: USB mode on %s, battery %d%% %d mV", where, battery_level(), battery_voltage());
            pv_close();                      /* it may hold that picture */
            usblogo_take();                  /* your picture, while the card is still ours */
            /* A library read keeps the tag database open between passes
             * (database_idx.tcd and a tag file), which keeps
             * the card from the Mac. It lets go and starts over after. */
            lib_usb_stopped = lib_state == SL_LIB_LOADING;
            if (lib_usb_stopped)
            {
                sl_lib_free();
                sl_log("library: read stopped for USB mode");
            }
            /* Our open files on the card (log, thumbnail pruner, scrobbler, DLNA download) let go before the
             * unmount, or it stays mounted and two drivers write one exFAT. Rockbox closes its own
             * (fonts, control file, playing track) in default_event_handler. */
            sl_shot_wait();               /* a screenshot being written finishes first */
            sl_log_hold(true);
            { FILE *note = fopen(DB_USB_NOTE, "w"); if (note) fclose(note); }   /* the library updates once it is back (fopen: Rockbox's open() would put it on the card) */
            sl_art_release();
            fm_usb_release();             /* a copy in Files stops and closes its files */
            start_picture_usb_release();  /* a GIF on the Start picture page, or still playing after the start */
            sl_net_scrobble_hold(true);
            sl_share_hold(true);          /* a transfer coming in stops, its half file removed */
            sl_libjob_hold(true);         /* lyrics and covers wait; nothing half-written */
            sl_pod_hold(true);            /* a podcast download stops, its part kept; where an episode was is saved first */
            sl_epub_hold(true);           /* a book being read or the shelf being looked over stops */
            sl_sub_hold(true);            /* a server's song coming down stops, its part kept */
            sl_abs_hold(true);            /* and an Audiobookshelf book's */
#if SL_APPS
            xa_hold();                    /* an app of an add-on's ends, and starts over after */
#endif
            sl_addon_hold(true);          /* an add-on coming in stops, its half removed */
            sl_p8cat_hold(true);          /* a PICO-8 catalog download stops cleanly */
            sl_ota_hold(true);            /* an update being checked or sent stops; nothing half-staged stays */
            SL_USB_TRACE("ui: our files let go after %u ms: answering, the USB screen is up",
                         (unsigned)(sl_ms() - usb_from));
            /* The USB screen darkens after our sleep time (a key lights it), not the user's timeouts, which
             * can be "always on" and would wear the panel. sl_power_resume() restores ours after. */
            backlight_set_timeout(sl_power_usb_sleep_s());
#if CONFIG_CHARGING
            backlight_set_timeout_plugged(sl_power_usb_sleep_s());
#endif
#ifdef HAVE_BACKLIGHT_DIM_IDLE
            /* That timeout only dims it; off follows the user's own "off"
             * time, which is never by default. Dark 15 s on. */
            backlight_set_off_timeout(15);
#endif
        }
        default_event_handler(btn);
        if (usb)
        {
            sl_net_scrobble_hold(false);
            sl_share_hold(false);
            sl_libjob_hold(false);
            sl_pod_hold(false);
            sl_epub_hold(false);
            sl_sub_hold(false);
            sl_abs_hold(false);
            sl_ota_hold(false);
            sl_addon_hold(false);
            sl_p8cat_hold(false);
            start_picture_usb_back();
            SL_USB_TRACE("ui: USB screen closed after %u s", (unsigned)((sl_ms() - usb_from) / 1000));
            sl_log_hold(false);
            sl_log("usb: back after %u s, battery %d%% %d mV", (unsigned)((sl_ms() - usb_from) / 1000),
                   battery_level(), battery_voltage());
            usblogo_let_go();
            wf_check_soon();              /* the link may have dropped meanwhile: ask now, not in 30 s */
#if defined(HIBY_R1) && !defined(SIMULATOR)
            int handover = usb_card_handover_error();
            if (handover > 0)
                sl_log("usb: the card was NOT handed over: umount failed, errno %d (%s); still open: %s", handover,
                       strerror(handover), usb_card_busy_files()[0] ? usb_card_busy_files() : "nothing of ours");
            else if (handover == 0)
                sl_log("usb: card handed over unmounted, and mounted again");
#endif
            if (boot_changed)
            {
                boot_changed = false;
                sl_log("usb: a new build came over USB: restarting into it");
                settings_save();
                hist_flush();
                notes_flush();
                sl_log_flush();
                system_reboot();
            }
            /* still running (USB mode usually restarts us): the library now */
            if (lib_usb_stopped)
            {
                lib_epoch++;
                lib_state = lib_begin();
                sl_log("library: read again after USB mode");
                sl_art_reset();
                if (lib_state != SL_LIB_LOADING) banner_hide();
            }
            /* a read still going: the update waits for it (db_auto_poll) */
            if (lib_state != SL_LIB_LOADING && !unlink(DB_USB_NOTE)) { db_check_quiet = true; db_update_begin(false); }
        }
        bye_cancel();                   /* a power off that did not happen */
        sl_power_resume();
        touchscreen_set_mode(TOUCHSCREEN_POINT);
        lcd_set_viewport(NULL);
        lv_obj_invalidate(lv_screen_active());
        return;
    }
    if (btn & BUTTON_TOUCHSCREEN)
        return;
    int b = btn & ~(BUTTON_REL | BUTTON_REPEAT);
    /* headset and Bluetooth remote keys, when the user turned them off */
    if (!global_settings.sloppy_remote_keys && (b == BUTTON_PLAY || b == BUTTON_NEXT || b == BUTTON_PREV))
        return;
    if (clicker_key(btn)) return;           /* the volume keys count in Clicker, even locked */
    if (sl_power_filter_button(btn)) return;
    bool rel = btn & BUTTON_REL;

    if (spoon_on_top() && spoon_key(b, rel)) return;
    if (arcade_key(b, rel)) return;           /* a game: Play is A, Next is B */
#if SL_APPS
    if (xa_key(b, rel)) return;
#endif
    if (t48_key(b, rel) || fl_key(btn)) return;   /* 2048 slides by the keys; Flappy Bird flaps on Play and Next */
    if (sl_power.mode < SL_POWER_LOCKED && (fm_key(b, rel, btn & BUTTON_REPEAT) || rd_key(b, rel, btn & BUTTON_REPEAT))) return;   /* a picture, a text or a book open: the side keys turn it (not over the lock screen) */
    /* Simulator arrow keys map to these hardware buttons. Keep steering
     * local to Snake instead of changing the player's volume or track. */
    if (snake_page_obj && npages && pages[npages - 1] == snake_page_obj &&
        (b == BUTTON_UP || b == BUTTON_DOWN || b == BUTTON_LEFT || b == BUTTON_RIGHT))
    {
        if (!rel) snake_key(b);
        return;
    }

    if ((b == BUTTON_UP || b == BUTTON_DOWN) && !rel)
    {
        static struct sl_vol_hold hold;
        int dir = b == BUTTON_UP ? 1 : -1;
        if (sl_line_out_held() && (btn & BUTTON_REPEAT)) return;   /* one word a press, none while held */
        int n = sl_vol_hold_move(&hold, dir, btn & BUTTON_REPEAT, (uint32_t)current_tick * (1000 / HZ), sl_vol_step());
        if (n) volume_move(dir * n);
    }
    else if (b == BUTTON_LEFT) play_key(btn);
    else if (b == BUTTON_PLAY && rel) headset_play();
    else if (b == BUTTON_RIGHT) next_key(btn);
    /* headset, wired remote and car: a press skips (in a book, 30 seconds),
     * a hold seeks and its release skips nothing */
    else if (b == BUTTON_NEXT) key_event(&key_rnext, btn, KA_NEXT, KA_AHEAD, KA_NONE);
    else if (b == BUTTON_PREV) key_event(&key_rprev, btn, KA_PREV, KA_BACK, KA_NONE);

}

#include "sloppy_playback.inc"
#include "sloppy_poweroff.inc"
#include "sloppy_themes.inc"
#include "sloppy_settings.inc"
#include "sloppy_plsedit.inc"
#include "sloppy_snow.inc"
#include "sloppy_batlog.inc"
#include "sloppy_erase.inc"
#include "sloppy_saver.inc"
#include "sloppy_car.inc"
#include <linux/input.h>
#include "button.h"

/* M6_PROBE_LOG=1 in the launcher's environment: the UI and the watchdog each
 * say where they stand. A silent log cannot tell a frozen loop from one that
 * simply draws nothing, and only the watchdog can. */
static bool probe_log_on(void) { static int on = -1; if (on < 0) on = getenv("M6_PROBE_LOG") != NULL; return on; }

static void rm_set(int on);
static void rm_code_row(lv_obj_t *card, const char *url);
#ifdef SIMULATOR
static bool m6_remote_once = true;   /* simulator harnesses drive the player over 127.0.0.1:4400 */
#else
static bool m6_remote_once;          /* production: opt-in only (Settings > Wi-Fi > Remote) */
#endif
static unsigned m6_cmd_ticks;        /* passes of the loop that read /run/m6-cmd */
/* A tap asked for by the host: press is queued at once, the release on the
 * next pass, as a real contact reaches the button thread. */
static uint32_t sl_cmd_tap_at;
static int cmd_tap_x, cmd_tap_y;     /* where the injected contact is, for its lift */
/* The press is already queued; the release goes a frame later, the way a
 * real contact reaches the button thread (a press and release in one pass
 * is read as nothing: proved on the M6, 2026-12-06). */
#ifdef SIMULATOR
/* No evdev to inject into; the simulator drives touches itself. */
void touchscreen_inject(int x, int y, bool down) { (void)x; (void)y; (void)down; }
#endif
static void sl_cmd_tap_release(void)
{
    if (!sl_cmd_tap_at) return;
    if (sl_ms() - (sl_cmd_tap_at & ~1u) < 40) return;
    sl_cmd_tap_at = 0;
    /* The injected contact must lift too, or the driver keeps reporting a
     * finger down and every later tap is read as a drag. */
    touchscreen_inject(cmd_tap_x, cmd_tap_y, false);
    button_queue_post(BUTTON_NONE, 0);
}
/* The host reaches the UI through a file beside the log, on the card the
 * player and the host both see: FIFOs cannot cross the player's own mount
 * namespace, files can. One word a line; the file is truncated once acted on. */
/* Diagnostic only (M6_NO_TIMERS=periodic,wallpaper,coin): which idle timer
 * keeps the loop at 86 passes a second in the dark.  Not a product switch. */
bool sl_timer_off(const char *name)
{
    const char *list = getenv("M6_NO_TIMERS");
    return list && strstr(list, name);
}

/* What the idle loop saw last, for the test channel's status line: a rate
 * measured without the probe's own writes, which change the thing measured. */
static unsigned m6_last_wait;

static void m6_cmd_run(char *w);

/* One consumed command file: every complete line is acted on, in order.  The
 * file is renamed to cmd.take before it is read, so a writer that creates a
 * new cmd while this one is being processed is never lost, and a burst of
 * lines is not truncated after the first (the old pread/ftruncate pair did
 * both).  A take left by a crash is finished on the next pass. */
static void m6_cmd_file(const char *path)
{
    int fd = open(path, O_RDWR | O_CLOEXEC);
    bool rw = fd >= 0;
    if (!rw) fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    static char buf[4096];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    /* Truncate before unlinking: a power loss or a filesystem that refuses
     * the unlink must not replay the same commands on the next pass. */
    if (rw && n > 0) (void)ftruncate(fd, 0);
    close(fd);
    (void)unlink(path);
    if (n <= 0) return;
    if (n == (ssize_t)sizeof buf - 1)
        sl_log("cmd: file longer than %d bytes, tail dropped", (int)sizeof buf - 1);
    buf[n] = 0;
    for (char *s = buf; *s; )
    {
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        char *nl = strchr(s, '\n');
        if (nl) *nl = 0;
        char *e = s + strlen(s);
        while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        if (*s) m6_cmd_run(s);
        if (!nl) break;
        s = nl + 1;
    }
}

static void m6_cmd_poll(void)
{
    /* A test channel, not an interface: a file on the card must not be able to
     * drive the player the user carries.  The launcher marks a candidate
     * session, M6_CMD marks a debug run; anything else ignores the file. */
    static int on = -1;
    if (on < 0)
    {
        const char *candidate = getenv("M6_CANDIDATE");
        const char *debug = getenv("M6_CMD");
        /* exact "1": an inherited empty or 0 value is not an authorisation */
        on = (candidate && !strcmp(candidate, "1")) || (debug && !strcmp(debug, "1"));
    }
    if (!on) return;
    /* Called from the UI loop, which passes tens of times a second; a file per
     * pass is waste.  A call counter, not a clock: the simulator's clock does
     * not advance, and a clock-based gate starved the file there. */
    static unsigned gate;
    if (gate++ & 7) return;
    const char *src = LOG_DIR "cmd";
    const char *take = LOG_DIR "cmd.take";
    int fd = open(take, O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        close(fd);
        m6_cmd_file(take);   /* finishes a take left by a crash; truncates it */
        /* Do not stop here: an empty or undeletable take must not block the
         * next command.  The rename below replaces it atomically. */
    }
    if (rename(src, take) != 0) return;
    m6_cmd_file(take);
}

static void m6_cmd_run(char *w)
{
    if (!*w) return;
    if (!strcmp(w, "next")) np_skip(1);
    else if (!strcmp(w, "prev")) np_skip(-1);
    else if (!strcmp(w, "toggle")) toggle_play();
    else if (!strcmp(w, "volup")) volume_key(1);
    else if (!strcmp(w, "voldown")) volume_key(-1);
    else if (!strcmp(w, "shot")) sl_screenshot();
    else if (!strncmp(w, "play ", 5))
    {
        /* The same call the remote's /api/play makes: a real playback start,
         * not a UI poke at a list row. */
        int t = atoi(w + 5);
        /* "play 3" is the library from track 3 on, so next/prev have somewhere
         * to go; "play 3 5" is exactly five.  A one-song list has no next
         * entry, which is how every later `next` silently did nothing
         * (proved on the M6, 2026-12-10). */
        int n = sl_lib.n_tracks - t;
        const char *sp = strchr(w + 5, ' ');
        if (sp) n = atoi(sp + 1);
        if (n < 1) n = 1;
        if (n > 64) n = 64;
        if (t >= 0 && t < sl_lib.n_tracks && n > sl_lib.n_tracks - t)
            n = sl_lib.n_tracks - t;          /* ask for five, get what exists */
        int list[64];
        bool ok = t >= 0 && t < sl_lib.n_tracks;
        for (int i = 0; ok && i < n; i++) list[i] = t + i;
        sl_log("cmd: play %d from %d of %d", ok ? n : 0, t, sl_lib.n_tracks);
        if (ok && play_list(list, n, 0, false)) np_show_auto();
    }
    else if (!strcmp(w, "wifi")) sl_wifi_page();
    else if (!strcmp(w, "bluetooth")) sl_bt_page();
    else if (!strcmp(w, "playroom")) sl_games_page();
    else if (!strcmp(w, "noise")) nw_page();
    else if (!strcmp(w, "noise toggle")) nw_toggle();
    else if (!strncmp(w, "noise preset ", 13)) nw_apply_preset(atoi(w + 13));
    else if (!strcmp(w, "noise timer")) nw_timer_menu_open();
    else if (!strncmp(w, "noise timer ", 12)) nw_timer_select(atoi(w + 12));
#if defined(FIIO_M6_LINUX)
    /* Same entry points as the UI controls, so a command exercises the shipped
     * path. Gated by M6_CMD like every other verb here: a diagnostics channel,
     * not a backdoor. */
    else if (!strcmp(w, "bt on") || !strcmp(w, "bt off"))
    {
        bool on = w[3] == 'o' && w[4] == 'n';
        if (on) sl_bt_m6_poll_arm();
        bool ok = sl_bt_power(on);
        sl_log("cmd: bt %s -> %d state %d (%s)", on ? "on" : "off", (int)ok, (int)m6_bt_get(), m6_bt_text());
    }
    else if (!strncmp(w, "bt connect ", 11))
    {
        struct hiby_bt_device dev;
        memset(&dev, 0, sizeof dev);
        strlcpy(dev.mac, w + 11, sizeof dev.mac);
        strlcpy(dev.name, w + 11, sizeof dev.name);
        sl_bt_m6_poll_arm();
        bool ok = sl_bt_connect(&dev);
        sl_log("cmd: bt connect %s -> %d state %d (%s)", dev.mac, (int)ok, (int)m6_bt_get(), m6_bt_text());
    }
    else if (!strcmp(w, "bt disconnect"))
    {
        bool ok = sl_bt_disconnect();
        sl_log("cmd: bt disconnect -> %d state %d (%s)", (int)ok, (int)m6_bt_get(), m6_bt_text());
    }
    else if (!strcmp(w, "bt reconnect"))
    {
        sl_bt_m6_poll_arm();
        int rc = sl_bt_reconnect();
        sl_log("cmd: bt reconnect -> %d state %d (%s)", rc, (int)m6_bt_get(), m6_bt_text());
    }
    else if (!strcmp(w, "bt forget"))
    {
        bool ok = sl_bt_forget(NULL);
        sl_log("cmd: bt forget -> %d state %d (%s)", (int)ok, (int)m6_bt_get(), m6_bt_text());
    }
    else if (!strcmp(w, "bt status"))
    {
        struct hiby_bt_status st;
        struct m6_bt_battery mb;
        bool has_mb = m6_bt_battery_get(&mb);
        sl_bt_status(&st);
        sl_log("cmd: bt status enabled=%d conn=%d routed=%d state=%d (%s) mac=%s name='%s' codec=%s batt=%d proto=%s aap=%d L=%d(%d) R=%d(%d) B=%d(%d) HS=%d(%d) noise=%d",
               (int)st.enabled, (int)st.connected, (int)st.routed,
               (int)m6_bt_get(), m6_bt_text(), st.mac, st.name, st.codec,
               (int)has_mb, mb.proto, (int)mb.aap,
               mb.left, (int)mb.left_charging, mb.right, (int)mb.right_charging,
               mb.box, (int)mb.box_charging, mb.headset, (int)mb.headset_charging,
               mb.noise);
    }
    else if (!strncmp(w, "wifi ", 5))
        sl_wifi_cmd(w + 5);
    else if (!strcmp(w, "scrobble"))
        scr_page();
    else if (!strcmp(w, "scrobble status"))
    {
        struct sl_scrobble_status st;
        char dir[128];
        sl_net_scrobble_status(&st);
        scr_music_folder(dir, sizeof dir);
        sl_log("cmd: scrobble status wifi=%d lfm_on=%d lfm=%d keyless=%d queued=%d sent=%d auth=%d has_url=%d busy=%d music_only=%d dir='%s' err='%s'",
               (int)wf_st.connected, (int)global_settings.sloppy_lastfm, st.lfm, (int)st.lfm_keyless,
               st.lfm_queued, st.lfm_sent, st.lfm_auth, (int)(st.lfm_url[0] != '\0'),
               (int)sl_net_scrobble_busy(), (int)global_settings.sloppy_scrobble_music_only, dir, st.lfm_error);
    }
    else if (!strcmp(w, "lastfm auth"))
    {
        scr_apply();
        sl_net_lastfm_reload_keys();
        lfm_page();
    }
    else if (!strcmp(w, "lastfm cancel"))
        sl_net_lastfm_signin_cancel();
#endif
    else if (!strcmp(w, "dump"))
    {
        extern int m6_pcm_dump(const char *path);
        int n = m6_pcm_dump(LOG_DIR "pcm.raw");
        sl_log("cmd: dump %d bytes", n);
    }
    else if (!strcmp(w, "stop")) audio_stop();
    else if (!strcmp(w, "pause")) audio_pause();
    else if (!strcmp(w, "resume")) audio_resume();
    else if (!strncmp(w, "seek ", 5))
    {
        /* A seek past the end stops the track, which looks like a crash to a
         * test; clamp inside the file when its length is known. */
        long ms = atol(w + 5);
        struct mp3entry *id3 = audio_current_track();
        if (ms > 0)
        {
            if (id3 && id3->length && ms > (long)id3->length - 250)
                ms = (long)id3->length - 250;
            audio_ff_rewind(ms);
        }
    }
    else if (!strncmp(w, "meta ", 5))
    {
        /* Test-only: parse one file through the same reader the scan uses, so
         * a metadata change can be checked on the device, not only on host. */
        struct mp3entry id3;
        memset(&id3, 0, sizeof id3);
        int mfd = open(w + 5, O_RDONLY);
        if (mfd < 0)
            sl_log("meta: cannot open %s", w + 5);
        else
        {
            if (get_metadata(&id3, mfd, w + 5))
                sl_log("meta: title=%s year=%d origyear=%d artist=%s",
                       id3.title ? id3.title : "-", id3.year, id3.original_year,
                       id3.artist ? id3.artist : "-");
            else
                sl_log("meta: no metadata for %s", w + 5);
            close(mfd);
        }
    }
    else if (!strcmp(w, "status"))
    {
        /* One line in the log instead of scraping the UI: the test needs the
         * track, the position and the decoder flags, not a picture. */
        struct mp3entry *id3 = audio_current_track();
        {
            /* The samples we handed to ALSA, so "silent" can be told apart
             * from "nothing was ever written". -1 when nothing has been
             * written for two seconds. */
            extern int m6_pcm_peak_get(int *age_ms);
            int age = -1, peak = m6_pcm_peak_get(&age);
            sl_log("status: flags=%x track=%s pos=%lu len=%lu loops=%lu wait=%u dark=%d pcm=%d age=%d vol=%d vraw=%d vmin=%d vmax=%d vstep=%d",
                   audio_status(), id3 ? id3->path : "-",
                   id3 ? id3->elapsed : 0UL, id3 ? id3->length : 0UL,
                   (unsigned long)bl_loops, (unsigned)m6_last_wait,
                   sl_power.mode == SL_POWER_DARK, peak, age, volume_pct(),
                   global_status.volume, sound_min(SOUND_VOLUME), sound_max(SOUND_VOLUME),
                   sound_steps(SOUND_VOLUME));
        }
    }
    else if (!strncmp(w, "tap ", 4))
    {
        /* "tap <x> <y> [ms]": a finger down and up where the panel would
         * report one, through the same path a real touch takes */
        int x = -1, y = -1, ms = 80;
        if (sscanf(w + 4, "%d %d %d", &x, &y, &ms) >= 2 && x >= 0 && y >= 0 && x < W && y < H)
        {
            /* Through the same call the button thread makes: a real contact
             * is data and then release, and a one-shot report is not seen as
             * a touch (proved on the M6, 2026-12-06). */
            (void)ms;
            /* The queue carries the id, not the position: touch_read() reads
             * coordinates from button_status_wdata(), filled only by evdev.
             * Injecting there too is what makes the tap land where asked. */
            touchscreen_inject(x, y, true);
            cmd_tap_x = x; cmd_tap_y = y;
            button_queue_post(BUTTON_TOUCHSCREEN, (intptr_t)((x << 16) | y));
            /* the release follows this pass: the reader must have been woken
             * by the press first, or the pair collapses into nothing */
            sl_cmd_tap_at = sl_ms() | 1;
        }
        else
            sl_log("cmd: bad tap \"%s\"", w);
    }
    else if (!strcmp(w, "bt-scan"))
    {
#if defined(FIIO_M6_LINUX)
        sl_bt_scan_cb(NULL); /* use the same request and countdown as the page button */
#else
        sl_bt_scanning = true;
        sl_bt_begin(SL_BT_JOB_SCAN_FINISH, "Scanning for devices…");
#endif
    }
    else sl_log("cmd not understood: %s", w);
    /* said on every command: silence here cannot tell a command the loop never
     * saw from one it read and acted on */
    sl_log("cmd: %s", w);
}
#include "sloppy_wifi.inc"
#include "sloppy_receive.inc"
#include "sloppy_scrobble.inc"
#include "sloppy_libjob.inc"
#include "sloppy_swipe.inc"
#include "sloppy_quiz.inc"
#include "sloppy_coverflow.inc"
#include "sloppy_history.inc"
#include "sloppy_recall.inc"
#include "sloppy_spotify_match.h"
#include "sloppy_songradio.inc"
#include "sloppy_spotify.inc"
#include "sloppy_taste.inc"
#include "sloppy_grave.inc"
#include "sloppy_mixtape.inc"
#include "sloppy_search.inc"
#if defined(HIBY_R1) && !defined(SIMULATOR)
#include "flash-run.h"                   /* sloppy_update.inc: the new player's flash copy */
#endif
#include "sloppy_update.inc"
#include "sloppy_remote.inc"
#include "sloppy_stations.inc"
static bool sl_sound_elsewhere(void) { return st_on() || ap_active || sl_btrx_active; }
#include "sloppy_globe.inc"
#include "sloppy_podcast.inc"
#include "sloppy_offradio.inc"
#include "sloppy_subsonic.inc"
#include "sloppy_abs.inc"
#include "sloppy_tailscale.inc"
#include "sloppy_lock.inc"
#include "sloppy_reader.inc"
#include "sloppy_scrollmove.inc"

/* Back faces of the game tiles on the tiles home: a best score, a coin
 * tally, an answer from the ball. */
static bool mt_game_back(struct mt_slot *s)
{
    lv_obj_t *b = s->back;
    int w = mt_px(mt_span_w(s->size));
    char big[32], line[64];
    const char *kicker;
    lv_obj_clean(b);
    if (s->id == TL_COIN) coin_load();   /* the saved tally, before the page has been opened */
    if (s->size == SZ_SMALL)
    {
        /* one short thing, centred: an answer, the last flip, the best */
        const lv_font_t *font = &ss_semibold_23;
        line[0] = 0;
        if (s->id == TL_MAGIC)
        {
            int n = (int)(sizeof magic_answers / sizeof magic_answers[0]) - 1;
            strlcpy(big, magic_answers[mt_rand() % (unsigned)n], sizeof big);
            font = &ss_semibold_18;
        }
        else if (s->id == TL_COIN)
        {
            strlcpy(big, !coin_flips ? "flip?" : coin_heads ? "heads" : "tails", sizeof big);
            if (coin_flips)
                snprintf(line, sizeof line, "%lu - %lu", (unsigned long)coin_head_count,
                         (unsigned long)(coin_flips - coin_head_count));
        }
        else
        {
            quiz_stats_load();
            if (quiz_stats.games) quiz_money(big, sizeof big, quiz_stats.best_cash);
            else strlcpy(big, "play!", sizeof big);
            strlcpy(line, quiz_stats.games ? "best" : "name it", sizeof line);
        }
        lv_obj_t *l = mt_label(b, big, font, LV_OPA_COVER);
        lv_obj_set_width(l, w - 12);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, line[0] ? -10 : 0);
        if (line[0])
        {
            lv_obj_t *sub = mt_label(b, line, &ss_regular_16, 215);
            lv_obj_align(sub, LV_ALIGN_CENTER, 0, 22);
        }
        return true;
    }
    if (s->id == TL_MAGIC)
    {
        /* any answer but the rare one: that stays a surprise */
        int n = (int)(sizeof magic_answers / sizeof magic_answers[0]) - 1;
        lv_obj_set_pos(mt_label(b, "the ball says", &ss_regular_18, 215), 14, 14);
        lv_obj_t *l = mt_label(b, magic_answers[mt_rand() % (unsigned)n], &ss_regular_34, LV_OPA_COVER);
        lv_obj_set_pos(l, 12, 40);
        lv_obj_set_width(l, w - 24);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        label_lines(l, 3);
        mt_title(b, mt_defs[s->id].name);
        return true;
    }
    if (s->id == TL_COIN)
    {
        kicker = coin_flips ? "last flip" : "call it";
        strlcpy(big, !coin_flips ? "heads or tails?" : coin_heads ? "heads" : "tails", sizeof big);
        if (coin_flips)
            snprintf(line, sizeof line, "%lu heads  ·  %lu tails", (unsigned long)coin_head_count,
                     (unsigned long)(coin_flips - coin_head_count));
        else line[0] = 0;
    }
    else
    {
        quiz_stats_load();
        kicker = quiz_stats.games ? "best winnings" : "name that song";
        if (quiz_stats.games) quiz_money(big, sizeof big, quiz_stats.best_cash);
        else strlcpy(big, "5 rounds", sizeof big);
        if (quiz_stats.games)
            snprintf(line, sizeof line, "%d game%s  ·  best streak %d", quiz_stats.games,
                     quiz_stats.games == 1 ? "" : "s", quiz_stats.best_streak);
        else strlcpy(line, "3 seconds a clip", sizeof line);
    }
    lv_obj_set_pos(mt_label(b, kicker, &ss_regular_18, 215), 14, 14);
    lv_obj_t *l = mt_label(b, big, &ss_regular_34, LV_OPA_COVER);
    lv_obj_set_pos(l, 12, 40);
    lv_obj_set_width(l, w - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    label_lines(l, 2);
    l = mt_label(b, line, &ss_regular_18, 215);
    lv_obj_set_pos(l, 14, 40 + 2 * lv_font_get_line_height(&ss_regular_34) + 2);
    lv_obj_set_width(l, w - 28);
    label_lines(l, 1);
    l = mt_title(b, mt_defs[s->id].name);
    lv_obj_set_width(l, w - 20);
    label_lines(l, 1);
    return true;
}

/* boot */
static void lv_core_init(void)
{
    static bool done;
    if (done) return;
    done = true;
    lv_init();
    lv_tick_set_cb(sl_ms);
    disp = lv_display_create(W, H);
#if (defined(HIBY_R1) || defined(FIIO_M6_LINUX)) && !defined(SIMULATOR)
    {   /* the framebuffer is one upright 480 x 800 RGB565 panel, 4-aligned */
        const uint16_t *fb = SL_SCREEN_PIXELS();
        sl_direct_ok = LCD_FBWIDTH == W && fb && ((uintptr_t)fb & 3) == 0 &&
                       !file_exists(ROCKBOX_DIR "/gabagool/partial-flush");
        sl_log("display: %s", sl_direct_ok ? "drawing in place" : "drawing in strips");
    }
#endif
    sl_display_buffers(true);   /* static buffers: a failed allocation can't hand LVGL NULL */
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_add_event_cb(disp, cfm_refr_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(disp, cfm_refr_cb, LV_EVENT_REFR_READY, NULL);
    lv_display_add_event_cb(disp, cfm_refr_cb, LV_EVENT_RENDER_READY, NULL);
    dirty_x1 = dirty_y1 = 0x7fff; dirty_x2 = dirty_y2 = -1;
    sm_init();
    touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, touch_read);
    lv_indev_set_scroll_throw(touch, 6);   /* long, iOS-like glide */
    styles_init();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(C_BG), 0);
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(lv_screen_active(), LV_SCROLLBAR_MODE_OFF);
}

/* The splash is drawn the moment the LCD exists, long before the rest of
 * Rockbox is up, and fades into the home screen. Boot stages are timed so
 * the log shows where startup time goes. */
static lv_obj_t *splash;
static struct { const char *name; uint32_t ms; } marks[16];
static int n_marks;
static uint32_t boot_ms0;

/* For hangs before sloppy.log opens: an empty .rockbox/gabagool/boot-trace makes each start step go to
 * boot-trace.txt, synced, plus a beat a second for a minute (hang: beats go on; death: they stop).
 * R1 only: the card is mounted before Rockbox starts. */
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
#define BOOT_TRACE_DIR "/data/mnt/sd_0/.rockbox/gabagool/"
static int boot_trace_on = -1;
static const char *volatile boot_trace_last = "start";
static void boot_trace_put(const char *what, const char *stage)
{
    FILE *fp = fopen(BOOT_TRACE_DIR "boot-trace.txt", "a");
    if (!fp) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    fprintf(fp, "%5ld.%03ld %s%s\n", (long)ts.tv_sec, ts.tv_nsec / 1000000, what, stage);
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
}
static void *boot_trace_beat(void *arg)
{
    (void)arg;
    /* nanosleep: Rockbox's sleep() is its own, for its own threads */
    for (int i = 0; i < 60; i++)
    {
        struct timespec second = { 1, 0 };
        nanosleep(&second, NULL);
        boot_trace_put("alive, last step: ", boot_trace_last);
    }
    return NULL;
}
#endif
/* Linux 4.4's guess of free memory (free + page cache - shared + reclaimable
 * slab, KiB) at the first step of main, so as near the load as can be
 * read: the room the program's .bss was weighed against (core_alloc.c) */
static long boot_room_kib = -1;
void sloppy_boot_trace(const char *stage)
{
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    if (boot_room_kib < 0)
    {
        char line[96];
        long v, free_k = 0, cached = 0, shmem = 0, srecl = 0;
        FILE *fp = fopen("/proc/meminfo", "r");
        while (fp && fgets(line, sizeof line, fp))
        {
            if (sscanf(line, "MemFree: %ld", &v) == 1) free_k = v;
            else if (sscanf(line, "Cached: %ld", &v) == 1) cached = v;
            else if (sscanf(line, "Shmem: %ld", &v) == 1) shmem = v;
            else if (sscanf(line, "SReclaimable: %ld", &v) == 1) srecl = v;
        }
        if (fp) fclose(fp);
        boot_room_kib = free_k + cached - shmem + srecl;
    }
    if (boot_trace_on <= 0)   /* until the marker is found: each step looks again */
    {
        FILE *fp = fopen(BOOT_TRACE_DIR "boot-trace", "r");
        boot_trace_on = fp != NULL;
        if (fp) fclose(fp);
        if (boot_trace_on)
        {
            boot_trace_put("--- start ---", "");
            /* every signal blocked for it from birth: Rockbox's own (its
             * thread switches) must only ever reach Rockbox's threads */
            sigset_t all, was;
            sigfillset(&all);
            pthread_sigmask(SIG_SETMASK, &all, &was);
            pthread_t t;
            if (pthread_create(&t, NULL, boot_trace_beat, NULL) == 0) pthread_detach(t);
            pthread_sigmask(SIG_SETMASK, &was, NULL);
        }
    }
    if (!boot_trace_on) return;
    boot_trace_last = stage;
    boot_trace_put("", stage);
#else
    (void)stage;
#endif
}

void sloppy_boot_mark(const char *stage)
{
    sloppy_boot_trace(stage);
    if (n_marks < (int)(sizeof marks / sizeof marks[0]))
    {
        marks[n_marks].name = stage;
        marks[n_marks].ms = sl_ms();
        n_marks++;
    }
}

/* The splash is drawn once on Rockbox's thread and stays still: animating it from another thread
 * raced startup over the framebuffer's two pages and left the R1 drawing into the hidden one. */
static lv_obj_t *splash_word;
static void splash_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }

/* Boot logo: the first picture by name in /Bootlogo replaces the splash wordmark. Fitted once when new
 * or changed (never enlarged) and kept as RGB565 with its source's name, size and time, so nothing is
 * decoded at start. The bootloader's boot menu keeps its own picture. */
static const char *bootlogo_root = "";   /* the card's top ("" on the player; the harness has its own) */
#define BOOTLOGO_CACHE ROCKBOX_DIR "/gabagool/bootlogo.rgb565"
#include "hiby/start-picture.h"
#define BOOTLOGO_STAMP ROCKBOX_DIR "/gabagool/bootlogo.src"
static uint16_t *bootlogo_px;
static lv_image_dsc_t bootlogo_dsc;
/* the kinds of file a start picture can be: JPG, PNG, BMP, and GIF (its first frame) */
static bool bootlogo_kind(const char *name, bool *gif)
{
    const char *x = strrchr(name, '.');
    if (name[0] == '.' || !x) return false;        /* hidden, and a Mac's ._ shadows */
    if (gif) *gif = !strcasecmp(x, ".gif");
    return !strcasecmp(x, ".jpg") || !strcasecmp(x, ".jpeg") || !strcasecmp(x, ".png") || !strcasecmp(x, ".bmp") || !strcasecmp(x, ".gif");
}
#include "sloppy_startgifs.inc"
/* Every folder your pictures are read from, at the top of the card. New ones go in the first, for the start, the turn-off
 * screen, home and the lock screen alike; the others are from before 1.6.6 and stay as they are: nothing is moved. A choice
 * names its folder ("folder/name"), so another folder here, or another place that shows one, changes no choice made before. */
#define PIC_SHARED SL_PIC_FOLDER
static const char *const pic_dirs[] = { PIC_SHARED, "Bootlogo", "Offlogo", "USBlogo" };
#define PIC_DIRS ((int)ARRAYLEN(pic_dirs))
/* Such a choice stands beside the setting from before it, which keeps the last one from the page's own folder, and
 * begins with that one's mark. An older version knows only the old setting: one picked there since has another mark,
 * and the newer pick is the one that counts. */
static uint32_t pic_mark(const char *old)
{
    uint32_t h = 2166136261u;
    for (; *old; old++) h = (h ^ (unsigned char)*old) * 16777619u;
    return h;
}
static void pic_from_set(char *from, size_t n, const char *old, const char *folder, const char *name)
{
    snprintf(from, n, "%08x %s/%s", (unsigned)pic_mark(old), folder, name);
}
static const char *pic_from(const char *from, const char *old)     /* "folder/name"; "": the old setting counts */
{
    char mark[10];
    snprintf(mark, sizeof mark, "%08x ", (unsigned)pic_mark(old));
    return strncmp(from, mark, 9) ? "" : from + 9;
}
/* the folder's place there, and the file's name in it; -1: neither, or not one of these */
static int pic_dir_of(const char *from, const char **name)
{
    for (int i = 0; i < PIC_DIRS; i++)
    {
        size_t n = strlen(pic_dirs[i]);
        if (strncmp(from, pic_dirs[i], n) || from[n] != '/' || !from[n + 1] || strchr(from + n + 1, '/')) continue;
        *name = from + n + 1;
        return i;
    }
    return -1;
}
/* that very file, or nothing: only its name is looked for, however many there are */
static bool pic_find(const char *from, char *path, size_t n, char *stamp, size_t sn)
{
    const char *name;
    char dir[MAX_PATH];
    if (pic_dir_of(from, &name) < 0 || !bootlogo_kind(name, NULL)) return false;
    snprintf(dir, sizeof dir, "%s/%.*s", bootlogo_root, (int)(name - from - 1), from);
    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *e;
    struct dirinfo info = { 0 };
    while ((e = readdir(d)) && strcmp(e->d_name, name)) { }
    if (e) info = dir_get_info(d, e);
    closedir(d);
    if (!e || (info.attribute & ATTR_DIRECTORY) || info.size <= 0) return false;
    return snprintf(path, n, "%s/%s", dir, name) < (int)n &&
           snprintf(stamp, sn, "%s %lld %lld", path, (long long)info.size, sp_second((long long)info.mtime)) < (int)sn;
}
/* a choice's picture: where it was picked, or under the same name in PIC_SHARED, for whoever tidied the old folders into it */
static bool pic_get(const char *from, char *path, size_t n, char *stamp, size_t sn)
{
    const char *name;
    char moved[MAX_PATH];
    int f = pic_dir_of(from, &name);
    if (f < 0) return false;
    if (pic_find(from, path, n, stamp, sn)) return true;
    return f > 0 && snprintf(moved, sizeof moved, PIC_SHARED "/%s", name) < (int)sizeof moved && pic_find(moved, path, n, stamp, sn);
}
/* the same for one named without its folder, which is pic_dirs[own] */
static bool pic_get_in(int own, const char *name, char *path, size_t n, char *stamp, size_t sn)
{
    char from[MAX_PATH];
    return name[0] && snprintf(from, sizeof from, "%s/%s", pic_dirs[own], name) < (int)sizeof from && pic_get(from, path, n, stamp, sn);
}
/* the picture to show and what it is ("path size mtime"): false when none. The one chosen in
 * Settings (its name); with none chosen, or that one gone from the folder, the first by name of
 * the owner's own; with the built-in poster chosen ("*"), none. */
static bool bootlogo_named(const char *folder, const char *chosen, char *path, size_t n, char *stamp, size_t sn)
{
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s/%s", bootlogo_root, folder);
    DIR *d = opendir(dir);
    if (!d) return false;
    char best[MAX_PATH] = "";
    struct dirinfo bi = { 0 };
    struct dirent *e;
    static char ours[4096];              /* the start GIFs that came with GabagoolOS: only by name */
    sg_read(ours, sizeof ours);
    bool boot = !strcmp(folder, "Bootlogo");   /* one copied to Offlogo was put there by the owner */
    bool found = false;
    while (!found && (e = readdir(d)))
    {
        if (!bootlogo_kind(e->d_name, NULL)) continue;
        struct dirinfo info = dir_get_info(d, e);
        if ((info.attribute & ATTR_DIRECTORY) || info.size <= 0) continue;
        found = chosen[0] && !strcmp(e->d_name, chosen);
        if (found || ((!best[0] || strcasecmp(e->d_name, best) < 0) && !(boot && sg_ours(ours, e->d_name, (long long)info.size)))) { strlcpy(best, e->d_name, sizeof best); bi = info; }
    }
    closedir(d);
    if (!best[0]) return false;
    if (snprintf(path, n, "%s/%s", dir, best) >= (int)n) return false;   /* too long a name to open */
    return snprintf(stamp, sn, "%s %lld %lld", path, (long long)bi.size, sp_second((long long)bi.mtime)) < (int)sn;
}
static bool bootlogo_source(char *path, size_t n, char *stamp, size_t sn)
{
    const char *chosen = (const char *)global_settings.sloppy_bootlogo, *from = pic_from((const char *)global_settings.sloppy_start_from, chosen), *in;
    if (pic_dir_of(from, &in) >= 0) return pic_get(from, path, n, stamp, sn);   /* gone from there: the poster, never another */
    if (pic_get_in(1, chosen, path, n, stamp, sn)) return true;
    return strcmp(chosen, "*") && bootlogo_named("Bootlogo", chosen, path, n, stamp, sn);
}
/* The turn-off screen's picture, from /Offlogo by the same rules; but one that was chosen and is gone
 * from the folder gives the GabagoolOS goodbye back, never another picture. */
#define OFFLOGO_CACHE ROCKBOX_DIR "/gabagool/offlogo.rgb565"
#define OFFLOGO_STAMP ROCKBOX_DIR "/gabagool/offlogo.src"
static bool offlogo_source(char *path, size_t n, char *stamp, size_t sn)
{
    const char *chosen = (const char *)global_settings.sloppy_offlogo, *from = pic_from((const char *)global_settings.sloppy_off_from, chosen), *in;
    if (pic_dir_of(from, &in) >= 0) return pic_get(from, path, n, stamp, sn);
    return chosen[0] ? pic_get_in(2, chosen, path, n, stamp, sn) : bootlogo_named("Offlogo", "", path, n, stamp, sn);
}
static bool logo_stamp_is(const char *file, const char *stamp)
{
    char b[MAX_PATH + 64];
    int fd = open(file, O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) return false;
    b[r] = 0;
    return !strcmp(b, stamp);
}
static bool bootlogo_stamp_is(const char *stamp) { return logo_stamp_is(BOOTLOGO_STAMP, stamp); }
/* a fitted picture's file into memory (the caller's to free), with its size; NULL when it is not one */
static uint16_t *bootlogo_read(const char *file, int *wp, int *hp)
{
    int fd = open(file, O_RDONLY);
    unsigned char hd[8];
    if (fd < 0) return NULL;
    int w = 0, h = 0;
    if (read(fd, hd, 8) == 8 && !memcmp(hd, "SLBL", 4)) { w = hd[4] | hd[5] << 8; h = hd[6] | hd[7] << 8; }
    size_t size = (size_t)w * h * 2, got = 0;
    uint16_t *px = w > 0 && h > 0 && w <= W && h <= H ? malloc(size) : NULL;
    while (px && got < size)
    {
        ssize_t r = read(fd, (char *)px + got, size - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (!px || got != size) { free(px); return NULL; }
    *wp = w;
    *hp = h;
    return px;
}
static void bootlogo_dsc_set(lv_image_dsc_t *d, const uint16_t *px, int w, int h)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * 2;
    d->data = (const uint8_t *)px;
    d->data_size = (uint32_t)((size_t)w * h * 2);
}
/* A picture smaller than the screen both ways is shown enlarged until it meets the screen's sides or
 * its top and bottom, whichever comes first, its shape kept (LVGL's scale: 256 is as it is). A GIF is
 * nearly always small. One the screen's size, or its shape, fills it. */
static int bootlogo_zoom(int w, int h)
{
    if (w <= 0 || h <= 0 || w >= W || h >= H) return 256;
    return LV_MIN(256 * W / w, 256 * H / h);
}
/* The picture the fitted one was made from, when that file is still in the folder as it was. The
 * splash asks this and not bootlogo_source: it is drawn before the settings are read, so which
 * picture was chosen is known then only from what the fitted one says of itself. */
static bool logo_noted(const char *file, char *was, size_t wn, char *name, size_t nn)
{
    int fd = open(file, O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = read(fd, was, wn - 1);
    close(fd);
    if (r <= 0) return false;
    was[r] = 0;
    /* "path size mtime": the folder and the name are what lies between the last slash but one and the two numbers */
    char *end = strrchr(was, ' ');
    if (end) { *end = 0; char *e2 = strrchr(was, ' '); *end = ' '; end = e2; }
    char *slash = end;
    for (int k = 0; slash && k < 2; k++)
    {
        if (k && slash > was) slash--;
        while (slash > was && *slash != '/') slash--;
        if (*slash != '/') slash = NULL;
    }
    if (!slash || (size_t)(end - slash) > nn) return false;
    memcpy(name, slash + 1, (size_t)(end - slash - 1));
    name[end - slash - 1] = 0;
    return true;
}
static bool bootlogo_stamped(char *path, size_t n)
{
    char was[MAX_PATH + 64], now[MAX_PATH + 64], name[MAX_PATH];
    return logo_noted(BOOTLOGO_STAMP, was, sizeof was, name, sizeof name) && pic_find(name, path, n, now, sizeof now) && !strcmp(now, was);
}
/* Nothing chosen, and the one shown so far, the first in its old folder, was moved into PIC_SHARED: it is the choice
 * from now on. file: the note of the one shown; old: the setting beside this one, NULL for USB mode's, which has none */
static void pic_adopt(const char *file, int own, const char *old, unsigned char *from, size_t n)
{
    char was[MAX_PATH + 64], name[MAX_PATH], path[MAX_PATH];
    const char *in;
    if (from[0] || (old && old[0]) || !logo_noted(file, was, sizeof was, name, sizeof name) || pic_dir_of(name, &in) != own ||
        !pic_get(name, path, sizeof path, was, sizeof was) || strlen(PIC_SHARED) + strlen(in) + 11 > n) return;
    if (old) pic_from_set((char *)from, n, old, PIC_SHARED, in);
    else snprintf((char *)from, n, PIC_SHARED "/%s", in);
    sl_log("pictures: %s was moved to " PIC_SHARED " and stays the one shown", in);
    settings_save();
}
/* A GIF start picture stands on its first frame while the player starts (that time is the start's: a
 * GIF stepped between its steps moved five times in two seconds and cost it 0.35 s), and plays once
 * home is ready and the main loop runs: whole passes from its first frame, to its own clock, until
 * SPLASH_GIF_LEAST_MS have been shown, never past SPLASH_GIF_MOST_MS; a tap sends it off at once.
 * Then home shows. What lies under it is not drawn meanwhile (LVGL draws the screen under its top
 * layer again for every frame, though none of it can be seen). */
#define SPLASH_GIF_LEAST_MS 1500
#define SPLASH_GIF_MOST_MS 2500
#define SPLASH_GIF_DECODE_MS 40          /* a tick's most for frames passed over to keep time */
static struct
{
    bool on;                             /* the picture is a GIF */
    char path[MAX_PATH];
    struct sl_gif *g;
    int fd;
    lv_timer_t *play;                    /* home is ready and it plays (splash_gif_tick) */
    lv_obj_t *under;                     /* the screen hidden meanwhile */
    uint32_t t0, due, decode_ms;         /* t0: the first tick, 0 before it */
    int shown, passes;
} splash_gif;
static void splash_gif_stop(void)
{
    free(splash_gif.g);
    splash_gif.g = NULL;
    if (splash_gif.fd > 0) close(splash_gif.fd);
    splash_gif.fd = 0;
    splash_gif.on = false;
    if (splash_gif.play) lv_timer_delete(splash_gif.play);
    splash_gif.play = NULL;
    if (splash_gif.under && !sl_power_hid_screen) lv_obj_remove_flag(splash_gif.under, LV_OBJ_FLAG_HIDDEN);
    splash_gif.under = NULL;
}
/* the fitted picture, when it is the one in the folder now */
static char bootlogo_drew[MAX_PATH + 48] = "the poster (never asked)";   /* what the splash drew, for the log */
static bool bootlogo_load(void)
{
    char path[MAX_PATH];
    bool gif = false;
    if (!bootlogo_stamped(path, sizeof path))
    {
        strlcpy(bootlogo_drew, file_exists(BOOTLOGO_STAMP) ? "the poster (the picture fitted is not the one on the card now)" : "the poster (no picture fitted)", sizeof bootlogo_drew);
        return false;
    }
    splash_gif_stop();
    if (bootlogo_kind(strrchr(path, '/') ? strrchr(path, '/') + 1 : path, &gif) && gif)
    {
        strlcpy(splash_gif.path, path, sizeof splash_gif.path);
        splash_gif.on = true;
    }
    int w, h;
    uint16_t *px = bootlogo_read(BOOTLOGO_CACHE, &w, &h);
    if (!px)
    {
        splash_gif.on = false;
        snprintf(bootlogo_drew, sizeof bootlogo_drew, "the poster (the fitted copy of %s could not be read)", path);
        return false;
    }
    bootlogo_px = px;
    bootlogo_dsc_set(&bootlogo_dsc, px, w, h);
    snprintf(bootlogo_drew, sizeof bootlogo_drew, "%s, %d x %d", path, w, h);
    return true;
}
static void bootlogo_free(void)
{
    splash_gif_stop();
    free(bootlogo_px);
    bootlogo_px = NULL;
    memset(&bootlogo_dsc, 0, sizeof bootlogo_dsc);
}
/* A GIF as the start picture: its first frame, as it is (never scaled: one no larger than the screen),
 * written as the fitted picture is. 1 done, -1 unreadable, -2 larger than the screen. Read here and not
 * by the picture worker: one frame of at most the screen's size, once per new picture. */
#include "sloppy_gif.h"
/* a small file of ours, whole or not at all: written beside it, synced, moved over it */
static bool bootlogo_put(const char *file, const void *a, size_t an, const void *b, size_t bn, const void *c, size_t cn)
{
    char tmp[MAX_PATH];
    if (snprintf(tmp, sizeof tmp, "%s.new", file) >= (int)sizeof tmp) return false;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    bool ok = fd >= 0 && write(fd, a, an) == (ssize_t)an && (!bn || write(fd, b, bn) == (ssize_t)bn) && (!cn || write(fd, c, cn) == (ssize_t)cn);
    if (fd >= 0)
    {
        fsync(fd);
        if (close(fd) != 0) ok = false;
    }
    if (ok) ok = rename(tmp, file) == 0;
    if (!ok) remove(tmp);
    return ok;
}
static bool bootlogo_note(const char *stamp) { return bootlogo_put(BOOTLOGO_STAMP, stamp, strlen(stamp), NULL, 0, NULL, 0); }
static int bootlogo_gif_fit(const char *path, const char *out)
{
    int fd = open(path, O_RDONLY), r = -1;
    struct sl_gif *g = fd >= 0 ? malloc(sizeof *g) : NULL;
    uint16_t *px = NULL;
    if (g && sl_gif_open(g, fd) == 0)
    {
        if (g->w > W || g->h > H) r = -2;
        else if ((px = calloc((size_t)g->w * g->h, 2)) != NULL && sl_gif_next(g, px) >= 0)
        {
            unsigned char hd[8] = { 'S', 'L', 'B', 'L', (unsigned char)(g->w & 255), (unsigned char)(g->w >> 8), (unsigned char)(g->h & 255), (unsigned char)(g->h >> 8) };
            size_t size = (size_t)g->w * g->h * 2;
            if (bootlogo_put(out, hd, 8, px, size, NULL, 0)) r = 1;
        }
    }
    free(px);
    free(g);
    if (fd >= 0) close(fd);
    return r;
}
static lv_timer_t *show_timer;           /* the send-off has begun (below) */
static void splash_gif_done(void);
/* the splash's GIF opened at its first frame, the one showing; false when it is not the file the
 * fitted picture was made from any more */
static bool splash_gif_open(void)
{
    splash_gif.fd = open(splash_gif.path, O_RDONLY);
    splash_gif.g = splash_gif.fd > 0 ? malloc(sizeof *splash_gif.g) : NULL;
    return splash_gif.g && sl_gif_open(splash_gif.g, splash_gif.fd) == 0 &&
           splash_gif.g->w == (int)bootlogo_dsc.header.w && splash_gif.g->h == (int)bootlogo_dsc.header.h &&
           sl_gif_next(splash_gif.g, bootlogo_px) >= 0;
}
/* The frame that is due, drawn over the last; frames whose time has passed are read and passed over
 * while that is quick, else it plays slower than it was made. False when it has played enough. */
static bool splash_gif_frame(uint32_t now)
{
    uint32_t t0 = sl_ms();
    bool more = true;
    do
    {
        int ms = sl_gif_next(splash_gif.g, bootlogo_px);
        if (ms < 0)
        {
            /* a pass is over: another from the first frame, unless it was the only one */
            splash_gif.passes++;
            if (now - splash_gif.t0 >= SPLASH_GIF_LEAST_MS || splash_gif.g->frames < 2 || !sl_gif_rewind(splash_gif.g)) { more = false; break; }
            memset(bootlogo_px, 0, bootlogo_dsc.data_size);
            if ((ms = sl_gif_next(splash_gif.g, bootlogo_px)) < 0) { more = false; break; }
        }
        splash_gif.due += (uint32_t)ms;
    } while ((int32_t)(now - splash_gif.due) >= 0 && sl_ms() - t0 < SPLASH_GIF_DECODE_MS);
    splash_gif.decode_ms += sl_ms() - t0;
    if ((int32_t)(sl_ms() - splash_gif.due) >= 0) splash_gif.due = sl_ms();
    return more;
}
static void bootposter_keep(void);      /* below, after the poster itself */
/* after the boot: a new picture fitted for the next one, a removed one forgotten */
static int bootlogo_job;                 /* 0 to check, 1 fitting */
static int bootlogo_last;                /* for the tests, this start's try: 1 fitted, -1 could not be used, -2 a GIF larger than the screen */
static char bootlogo_making[MAX_PATH + 64];
/* The last two starts ended within a minute: a new picture is left for a later one. If opening it is what ends
 * them, this start stays up and another can be chosen. */
static bool logo_not_now(const char *what, const char *stamp)
{
    if (sl_trouble_start) sl_log("%s: %s left for another start, after two quick restarts", what, stamp);
    return sl_trouble_start;
}
static void bootlogo_tick(lv_timer_t *t)
{
    if (bootlogo_job == 1)
    {
        int r = sl_wall_poll();
        if (!r) return;
        if (r > 0 && !bootlogo_note(bootlogo_making)) r = -1;
        sl_log("boot logo: %s %s", bootlogo_making, r > 0 ? "fitted for the next start" : "could not be read");
        bootlogo_last = r > 0 ? 1 : -1;
        bootlogo_job = 0;
        bootlogo_settled = true; lv_timer_delete(t);
        return;
    }
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    bootposter_keep();
    bool have = bootlogo_source(path, sizeof path, stamp, sizeof stamp);
    if (!have)
    {
        pic_adopt(BOOTLOGO_STAMP, 1, (const char *)global_settings.sloppy_bootlogo, global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from);
        have = bootlogo_source(path, sizeof path, stamp, sizeof stamp);
    }
    if (!have)
    {
        int had = open(BOOTLOGO_STAMP, O_RDONLY);
        if (had >= 0)
        {
            close(had);
            remove(BOOTLOGO_CACHE);
            remove(BOOTLOGO_STAMP);
            sl_log("boot logo: the folder is empty, the wordmark is back");
        }
        bootlogo_settled = true; lv_timer_delete(t);
        return;
    }
    if (bootlogo_stamp_is(stamp)) { bootlogo_settled = true; lv_timer_delete(t); return; }
    if (logo_not_now("boot logo", stamp)) { bootlogo_settled = true; lv_timer_delete(t); return; }
    remove(BOOTLOGO_STAMP);              /* the old picture is not this one */
    mkdir(ROCKBOX_DIR "/gabagool");
    bool gif = false;
    if (bootlogo_kind(strrchr(path, '/') ? strrchr(path, '/') + 1 : path, &gif) && gif)
    {
        uint32_t t0 = sl_ms();
        int r = bootlogo_gif_fit(path, BOOTLOGO_CACHE);
        if (r > 0 && !bootlogo_note(stamp)) r = -1;
        sl_log("boot logo: %s %s (GIF, %u ms)", stamp, r > 0 ? "its first frame kept for the next start" : r == -2 ? "is larger than the screen" : "could not be read",
               (unsigned)(sl_ms() - t0));
        bootlogo_last = r;
        bootlogo_settled = true; lv_timer_delete(t);
        return;
    }
    if (sl_bootlogo_start(path, BOOTLOGO_CACHE, W, H) != SL_PIC_STARTED) return;   /* the worker is busy: again next tick */
    strlcpy(bootlogo_making, stamp, sizeof bootlogo_making);
    bootlogo_job = 1;
}

/* The copy inside the player: the first thing a start shows, before the card can be read, with a boot menu that
 * has the program for it (start-picture.h). Kept the same as the fitted picture on the card, by a thread (the
 * player's own storage is slow to write); with the switch off, the poster in use or nothing fitted, none is kept.
 * And the light's level, so the start is as bright as the player was. */
static const char *start_copy_dir = SP_DIR, *start_copy_tool = SP_TOOL;   /* the harness has its own */
#ifdef SIMULATOR
static const char *start_copy_card = "";     /* where the card is for the C library */
static const char *start_copy_bad = "/nowhere";
#else
static const char *start_copy_card = "/data/mnt/sd_0", *start_copy_bad = SP_TMP_BAD;
#endif
static bool start_copy_can(void) { return !access(start_copy_tool, F_OK); }
/* and made ready while the card still offers that boot menu, so the start right after its install has it */
static bool start_copy_wanted(void) { struct sl_ota_status s; sl_ota_status(&s); return start_copy_can() || s.bm_brings_picture; }
static bool early_off_file(void);        /* the switch, below */
static void logo_again(void);            /* fitted again, and copied: below */
static bool start_copy_due = true;       /* look again: a start, another picture, the switch */
static volatile bool start_copy_going;
static struct { uint16_t *px; int w, h, light; uint32_t src; bool drop, fresh; char gif[MAX_PATH + 32]; } start_copy_job;
static uint32_t start_copy_still;       /* the picture last tried in this run */
static void *start_copy_thread(void *arg)
{
    (void)arg;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    nice(19);                            /* this thread only, on Linux: only what the music and the screen leave */
#endif
    if (start_copy_job.light)
    {
        int r = sp_light_put(start_copy_dir, start_copy_job.light);
        if (r < 0) sl_log("boot logo: the light's level could not be kept for the start (%d)", r);
    }
    if (start_copy_job.px)
    {
        uint32_t t0 = sl_ms();
        if (start_copy_job.fresh) { sp_copy_remove(start_copy_dir); sp_bad_done(); }
        int r = sp_copy_put(start_copy_dir, start_copy_job.px, start_copy_job.w, start_copy_job.h, start_copy_job.src);
        if (r != SP_SAME)
            sl_log("boot logo: %s (%u ms)", r == SP_OK ? "kept inside the player for the first moment of a start"
                   : r == SP_NO_ROOM ? "no room inside the player: a start begins with the logo" : "could not be kept inside the player: a start begins with the logo",
                   (unsigned)(sl_ms() - t0));
        if (r < 0 || !start_copy_job.gif[0]) sp_gif_remove(start_copy_dir);
        else
        {
            t0 = sl_ms();
            r = sp_gif_put(start_copy_dir, start_copy_job.gif, start_copy_job.w, start_copy_job.h, start_copy_job.src);
            if (r != SP_SAME)
                sl_log("boot logo: the GIF: %s (%u ms)", r == SP_OK ? "kept inside the player, moving from the first moment of a start"
                       : r == SP_NO_ROOM ? "too large, or no room inside the player: its first frame stands at the start" : "could not be kept inside the player: its first frame stands at the start",
                       (unsigned)(sl_ms() - t0));
        }
        free(start_copy_job.px);
        start_copy_job.px = NULL;
    }
    else if (start_copy_job.drop) sp_copy_remove(start_copy_dir);
    start_copy_going = false;
    return NULL;
}
static int start_light_level(void)
{
#if defined(HIBY_R1) && !defined(SIMULATOR)
    return backlight_hw_raw(global_settings.brightness);
#else
    return LV_CLAMP(1, global_settings.brightness, SP_LIGHT_MAX);
#endif
}
static void start_copy_tick(lv_timer_t *t)
{
    static int light_seen, light_kept;
    (void)t;
    {   /* chosen otherwise than on its page: settings reset or brought back, a theme */
        static char seen[sizeof global_settings.sloppy_bootlogo + sizeof global_settings.sloppy_start_from];
        static bool know;
        char now[sizeof seen];
        snprintf(now, sizeof now, "%s/%s", (const char *)global_settings.sloppy_start_from, (const char *)global_settings.sloppy_bootlogo);
        if (know && strcmp(seen, now)) logo_again();
        strlcpy(seen, now, sizeof seen);
        know = true;
    }
    if (start_copy_going || !start_copy_wanted()) return;
    memset(&start_copy_job, 0, sizeof start_copy_job);
    int light = start_light_level();
    if (light == light_seen && light != light_kept) start_copy_job.light = light_kept = light;   /* settled, not half way through a drag */
    light_seen = light;
    if (start_copy_due && bootlogo_settled)
    {
        char path[MAX_PATH], stamp[MAX_PATH + 64];
        start_copy_due = false;
        if (!early_off_file() && bootlogo_source(path, sizeof path, stamp, sizeof stamp) && bootlogo_stamp_is(stamp))
        {
            bool gif = false;
            const char *name = strrchr(path, '/');
            start_copy_job.src = sp_source(stamp);
            if (bootlogo_kind(name ? name + 1 : path, &gif) && gif)
                snprintf(start_copy_job.gif, sizeof start_copy_job.gif, "%s%s", start_copy_card, path);
            /* there already, and the start had nothing to say against it: not read again at every start */
            if (sp_copy_is(start_copy_dir, start_copy_job.src) && access(start_copy_bad, F_OK) &&
                (!gif || sp_gif_is(start_copy_dir, start_copy_job.src) || start_copy_still == start_copy_job.src)) start_copy_job.gif[0] = 0;
            else
            {
                start_copy_job.px = bootlogo_read(BOOTLOGO_CACHE, &start_copy_job.w, &start_copy_job.h);
                start_copy_job.drop = !start_copy_job.px;
                start_copy_job.fresh = !access(start_copy_bad, F_OK);
                start_copy_still = start_copy_job.src;   /* a GIF that can't be kept is tried once a start */
            }
        }
        else start_copy_job.drop = true;
    }
    if (!start_copy_job.light && !start_copy_job.px && !start_copy_job.drop) return;
    pthread_t th;
    start_copy_going = true;
    if (pthread_create(&th, NULL, start_copy_thread, NULL) == 0) pthread_detach(th);
    else start_copy_thread(NULL);
}
static void start_copy_now(void) { start_copy_due = true; start_copy_tick(NULL); }
/* On the way out: a picture just chosen is still being copied, or is next, and cut off the next start would show
 * the logo. Waited for, not for ever: 0.3 s as a rule, over 3.5 s once on a test R1. */
#define START_COPY_MOST_MS 6000
static void start_copy_finish(uint32_t most)
{
    uint32_t t0 = sl_ms();
    for (;;)
    {
        if (!start_copy_going && start_copy_due && bootlogo_settled) start_copy_tick(NULL);
        if (!start_copy_going || sl_ms() - t0 >= most) break;
        sleep(1);
    }
    if (sl_ms() - t0 > 50) sl_log("boot logo: the way out waited %u ms for the copy%s", (unsigned)(sl_ms() - t0), start_copy_going ? ", which is not done" : "");
}
static void start_copy_leave(void) { start_copy_finish(START_COPY_MOST_MS); }

/* USB picture: your own in place of the dog or the plug in USB mode. sloppy_usb_from says which: "folder/name", or "*"
 * for the dog or the plug (sloppy_usb_classic). Empty, nothing chosen yet: the first by name in /USBlogo, as before
 * there was a choice. Fitted like the boot logo; read into memory before the computer takes the card, and let go when
 * USB mode ends. */
#define USBLOGO_CACHE ROCKBOX_DIR "/gabagool/usblogo.rgb565"
#define USBLOGO_STAMP ROCKBOX_DIR "/gabagool/usblogo.src"
const void *sl_usb_picture;
int sl_usb_picture_w, sl_usb_picture_h;
static bool usblogo_first(char *path, size_t n, char *stamp, size_t sn)
{
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s/USBlogo", bootlogo_root);
    DIR *d = opendir(dir);
    if (!d) return false;
    char best[MAX_PATH] = "";
    struct dirinfo bi = { 0 };
    struct dirent *e;
    while ((e = readdir(d)))
    {
        const char *x = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !x) continue;
        if (strcasecmp(x, ".jpg") && strcasecmp(x, ".jpeg") && strcasecmp(x, ".png") && strcasecmp(x, ".bmp")) continue;
        struct dirinfo info = dir_get_info(d, e);
        if ((info.attribute & ATTR_DIRECTORY) || info.size <= 0) continue;
        if (!best[0] || strcasecmp(e->d_name, best) < 0) { strlcpy(best, e->d_name, sizeof best); bi = info; }
    }
    closedir(d);
    if (!best[0] || snprintf(path, n, "%s/%s", dir, best) >= (int)n) return false;
    return snprintf(stamp, sn, "%s %lld %lld", path, (long long)bi.size, sp_second((long long)bi.mtime)) < (int)sn;
}
static bool usblogo_source(char *path, size_t n, char *stamp, size_t sn)
{
    const char *from = (const char *)global_settings.sloppy_usb_from, *in;
    if (!strcmp(from, "*")) return false;
    if (pic_dir_of(from, &in) >= 0) return pic_get(from, path, n, stamp, sn);   /* gone from there: the dog or the plug, never another */
    return usblogo_first(path, n, stamp, sn);
}
static bool usblogo_stamp_is(const char *stamp)
{
    char b[MAX_PATH + 64];
    int fd = open(USBLOGO_STAMP, O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) return false;
    b[r] = 0;
    return !strcmp(b, stamp);
}
/* USB mode begins: the fitted picture into memory, if there is one and it is current */
static void usblogo_take(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    if (sl_usb_picture || !usblogo_source(path, sizeof path, stamp, sizeof stamp) || !usblogo_stamp_is(stamp)) return;
    int fd = open(USBLOGO_CACHE, O_RDONLY);
    unsigned char hd[8];
    if (fd < 0) return;
    int w = 0, h = 0;
    if (read(fd, hd, 8) == 8 && !memcmp(hd, "SLBL", 4)) { w = hd[4] | hd[5] << 8; h = hd[6] | hd[7] << 8; }
    size_t size = (size_t)w * h * 2, got = 0;
    uint16_t *px = w > 0 && h > 0 && w <= W && h <= H ? malloc(size) : NULL;
    while (px && got < size)
    {
        ssize_t r = read(fd, (char *)px + got, size - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (!px || got != size) { free(px); return; }
    sl_usb_picture_w = w;
    sl_usb_picture_h = h;
    sl_usb_picture = px;
}
static void usblogo_let_go(void)
{
    free((void *)sl_usb_picture);
    sl_usb_picture = NULL;
}
/* after the start picture's own: a new USB picture fitted, a removed one forgotten */
static int usblogo_job;                  /* 0 to check, 1 fitting */
static char usblogo_making[MAX_PATH + 64];
static void usblogo_tick(lv_timer_t *t)
{
    if (!bootlogo_settled) return;       /* one picture at a time for the worker */
    if (usblogo_job == 1)
    {
        int r = sl_wall_poll();
        if (!r) return;
        if (r > 0)
        {
            int fd = open(USBLOGO_STAMP, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) { if (write(fd, usblogo_making, strlen(usblogo_making)) < 0) {} close(fd); }
        }
        sl_log("usb picture: %s %s", usblogo_making, r > 0 ? "fitted" : "could not be read");
        usblogo_job = 0;
        lv_timer_delete(t);
        return;
    }
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    bool have = usblogo_source(path, sizeof path, stamp, sizeof stamp);
    if (!have)
    {
        pic_adopt(USBLOGO_STAMP, 3, NULL, global_settings.sloppy_usb_from, sizeof global_settings.sloppy_usb_from);
        have = usblogo_source(path, sizeof path, stamp, sizeof stamp);
    }
    if (!have)
    {
        int had = open(USBLOGO_STAMP, O_RDONLY);
        if (had >= 0) { close(had); remove(USBLOGO_CACHE); remove(USBLOGO_STAMP); sl_log("usb picture: none now"); }
        lv_timer_delete(t);
        return;
    }
    if (usblogo_stamp_is(stamp)) { lv_timer_delete(t); return; }
    if (logo_not_now("usb picture", stamp)) { lv_timer_delete(t); return; }
    remove(USBLOGO_STAMP);
    if (sl_bootlogo_start(path, USBLOGO_CACHE, W, H) != SL_PIC_STARTED) return;
    strlcpy(usblogo_making, stamp, sizeof usblogo_making);
    usblogo_job = 1;
}
/* and last the turn-off screen's: fitted when it is new, forgotten when there is none. A GIF is read as it is, then */
static int offlogo_job;                  /* 0 to check, 1 fitting */
static char offlogo_making[MAX_PATH + 64];
static void offlogo_tick(lv_timer_t *t)
{
    if (!bootlogo_settled) return;
    if (offlogo_job == 1)
    {
        int r = sl_wall_poll();
        if (!r) return;
        if (r > 0 && !bootlogo_put(OFFLOGO_STAMP, offlogo_making, strlen(offlogo_making), NULL, 0, NULL, 0)) r = -1;
        sl_log("turn-off picture: %s %s", offlogo_making, r > 0 ? "fitted" : "could not be read");
        offlogo_job = 0;
        lv_timer_delete(t);
        return;
    }
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    bool gif = false, have = offlogo_source(path, sizeof path, stamp, sizeof stamp);
    if (!have)
    {
        pic_adopt(OFFLOGO_STAMP, 2, (const char *)global_settings.sloppy_offlogo, global_settings.sloppy_off_from, sizeof global_settings.sloppy_off_from);
        have = offlogo_source(path, sizeof path, stamp, sizeof stamp);
    }
    if (!have || (bootlogo_kind(strrchr(path, '/') + 1, &gif) && gif))
    {
        remove(OFFLOGO_STAMP);
        remove(OFFLOGO_CACHE);
        lv_timer_delete(t);
        return;
    }
    if (logo_stamp_is(OFFLOGO_STAMP, stamp)) { lv_timer_delete(t); return; }
    if (logo_not_now("turn-off picture", stamp)) { lv_timer_delete(t); return; }
    remove(OFFLOGO_STAMP);
    mkdir(ROCKBOX_DIR "/gabagool");
    if (sl_bootlogo_start(path, OFFLOGO_CACHE, W, H) != SL_PIC_STARTED) return;   /* the worker is busy: again next tick */
    strlcpy(offlogo_making, stamp, sizeof offlogo_making);
    offlogo_job = 1;
}
/* what a setting may name: the built-in one, the first in the folder, or a file that is in it */
static bool logo_there(bool off, const char *chosen, const char *from)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    from = pic_from(from, chosen);
    if (from[0]) return pic_get(from, path, sizeof path, stamp, sizeof stamp);
    return !chosen[0] || !strcmp(chosen, "*") || pic_get_in(off ? 2 : 1, chosen, path, sizeof path, stamp, sizeof stamp);
}
/* A theme chose other pictures, or a computer or Files changed those on the card: all looked at again, as after a start, once the worker has nothing to hand over */
/* The choices also stand in a file of their own: 1.6.5 and older drop the settings they don't know at their first save.
 * Read back only at the first start after one of those (sloppy_pics_kept is dropped too) and with no choice made since. */
#define PICKS_FILE ROCKBOX_DIR "/gabagool/picture-choices.txt"
#define PICK(key, f) { key, global_settings.f, sizeof global_settings.f }
static const struct { const char *key; unsigned char *s; size_t n; } picks[] = {
    PICK("start=", sloppy_bootlogo), PICK("startfrom=", sloppy_start_from), PICK("off=", sloppy_offlogo), PICK("offfrom=", sloppy_off_from),
    PICK("usb=", sloppy_usb_from), PICK("homefrom=", sloppy_home_from), PICK("lockfrom=", sloppy_lock_from) };
#define PICKS_MOST 1200
static uint32_t picks_kept;                  /* what the file holds, as pic_mark has it */
static void picks_tick(lv_timer_t *t)
{
    (void)t;
    char b[PICKS_MOST];
    int len = snprintf(b, sizeof b, "offscreen=%d\nclassic=%d\n", global_settings.sloppy_off_screen, global_settings.sloppy_usb_classic ? 1 : 0);
    for (int i = 0; i < (int)ARRAYLEN(picks); i++) len += snprintf(b + len, sizeof b - len, "%s%s\n", picks[i].key, picks[i].s);
    uint32_t now = pic_mark(b);
    if (now == picks_kept) return;
    mkdir(ROCKBOX_DIR "/gabagool");
    if (bootlogo_put(PICKS_FILE, b, (size_t)len, NULL, 0, NULL, 0)) picks_kept = now;
}
static void picks_start(void)
{
    char b[PICKS_MOST];
    int fd = open(PICKS_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : 0;
    if (fd >= 0) close(fd);
    b[got > 0 ? got : 0] = 0;
    picks_kept = pic_mark(b);
    if (!global_settings.sloppy_pics_kept)
    {
        bool none = global_settings.sloppy_off_screen == 1, usb = true;
        for (int i = 0; i < (int)ARRAYLEN(picks); i++) if (picks[i].s[0]) none = false;
        for (char *line = b, *next; none && *line; line = next)
        {
            next = line + strcspn(line, "\n");
            if (*next) *next++ = 0;
            if (!strcmp(line, "offscreen=0")) global_settings.sloppy_off_screen = 0;
            if (!strncmp(line, "classic=", 8)) usb = (line[8] == '1') == (global_settings.sloppy_usb_classic != 0);   /* else it was chosen again there */
            for (int i = 0; i < (int)ARRAYLEN(picks); i++)
            {
                size_t k = strlen(picks[i].key);
                if (!strncmp(line, picks[i].key, k) && strlen(line + k) < picks[i].n && (usb || picks[i].s != global_settings.sloppy_usb_from))
                    strcpy((char *)picks[i].s, line + k);
            }
        }
        if (none && got > 0) sl_log("pictures: the choices from before the older version are back");
        global_settings.sloppy_pics_kept = 1;
        settings_save();
    }
    picks_tick(NULL);
}
static lv_timer_t *logo_again_due;
static void logo_again_tick(lv_timer_t *t)
{
    if (!bootlogo_settled || offlogo_job || usblogo_job || !sl_wall_idle()) return;
    logo_again_due = NULL;
    bootlogo_settled = false;
    bootlogo_last = 0;
    start_copy_due = true;               /* and the copy inside the player, once it is fitted */
    lv_timer_create(bootlogo_tick, 100, NULL);
    lv_timer_create(offlogo_tick, 100, NULL);
    lv_timer_create(usblogo_tick, 100, NULL);
    lv_timer_delete(t);
}
static void logo_again(void) { if (!logo_again_due) logo_again_due = lv_timer_create(logo_again_tick, 300, NULL); }
/* Files changed this: one of the pictures, or their folder? */
static void logo_file_changed(const char *path)
{
    for (int i = 0; i < PIC_DIRS; i++)
    {
        const char *at = strcasestr(path, pic_dirs[i]);
        if (at && at > path && at[-1] == '/') { logo_again(); return; }
    }
}
static bool usblogo_have(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    return usblogo_source(path, sizeof path, stamp, sizeof stamp);
}

/* Customization > Start picture: the Bootlogo folder, findable */
static const char *set_v_bootlogo(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    return bootlogo_source(path, sizeof path, stamp, sizeof stamp) ? "Your picture" : "Built-in";
}
/* Customization > Turn-off screen */
static const char *set_v_offlogo(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    if (!global_settings.sloppy_off_screen) return "Off";
    return offlogo_source(path, sizeof path, stamp, sizeof stamp) ? "Your picture" : "Built-in";
}
/* Two pages. The first shows every picture at once, small, a tick on the one in use: the built-in poster,
 * then your pictures by name, from every folder they can be in (pic_dirs). A tap opens the second: that picture large, as it will fill the
 * screen, a GIF playing; swipe (or tap the one peeking at a side) for the next, and Done uses the one
 * showing and goes back. A JPG, PNG or BMP is fitted by the picture worker into a file of its own, which
 * becomes the start picture's when it is chosen, so nothing is made twice; a GIF is read here and plays.
 * What can't be used says why in place of Done. */
static const lv_image_dsc_t splash_art_dsc;   /* the poster, below */
/* The Turn-off screen's pages are the same (blp.off), their first the GabagoolOS goodbye. So are the ones for the
 * home's and the lock screen's wallpaper (blp.wall): pictures cut to fill the screen, as sl_wall_start makes them,
 * and first the one there is when it is none of these: a screenshot, or a file that has gone. And the USB mode
 * screen's (blp.usb). Those two have pictures of the player's own among the files, before them (blp_own): the
 * wallpapers, and the plug beside the dog. */
#include "sloppy_tag.h"
#ifndef BMPWIDTH_usbclassic              /* the tests have their own */
#include "bitmaps/usblogo.h"
#include "bitmaps/usbclassic.h"
#endif
static void tag_paint(uint16_t *px, int x0, int x1, int mid);
#define BLP_MAX   60
#define BLP_OWN   24                     /* and the player's own, at most: the plug, or the wallpapers */
#define BLP_ALL   (BLP_MAX + BLP_OWN)
#define BLP_W     252                    /* the screen, a little over half its size */
#define BLP_H     420
#define BLP_PREVIEW ROCKBOX_DIR "/gabagool/bootlogo-preview.rgb565"
#define BLP_WALL_FIT ROCKBOX_DIR "/gabagool/bootlogo-wall.rgb565"
#define BLP_GIF_FIT ROCKBOX_DIR "/gabagool/bootlogo-gif.rgb565"   /* its own: the worker may still be writing the other */
enum { BLP_OPENING, BLP_SHOWN, BLP_UNREADABLE = -1, BLP_TOO_BIG = -2 };
static struct
{
    /* the folder, as the first page read it */
    char names[BLP_ALL][sizeof global_settings.sloppy_bootlogo];
    uint8_t dir[BLP_ALL];                /* its folder, in pic_dirs; past them one of the player's own: a wallpaper's id, or the plug */
    long long size[BLP_ALL];
    uint32_t keys[BLP_ALL];              /* which file it is: its path, size and time, hashed */
    bool off;                            /* the Turn-off screen's */
    bool usb;                            /* the USB mode screen's */
    int wall;                            /* a wallpaper: 1 home's, 2 the lock screen's */
    int lo;                              /* the first cell: 1 when there is nothing but the files */
    bool more;                           /* it holds more than BLP_MAX */
    bool ours[BLP_ALL];                  /* one that came with GabagoolOS */
    int own;                             /* the player's own among them, first */
    int n;                               /* files, with those */
    /* the second page */
    lv_obj_t *page, *stage, *screen, *img, *side[2], *name, *dots, *count, *foot;
    lv_obj_t *off_word;                  /* the goodbye's own words, in the frame */
    int at;                              /* showing: 0 the poster, 1.. a file */
    int state;
    bool want, peek;                     /* Done, or the preview, was tapped while the picture was still opening */
    lv_timer_t *timer;
    int job;                             /* the worker: 0 idle, 1 wanted, 2 fitting */
    int fitting;                         /* which one it is fitting (it may not be the one showing any more) */
    uint16_t *px;
    lv_image_dsc_t dsc;
    struct sl_gif *gif;
    int gif_fd;
    uint32_t gif_due;                    /* on LVGL's clock, as its timers are */
    bool moving;
    int press_x, press_y;
    bool dragged;                        /* this press went sideways */
} blp;
static void blp_forget(void)             /* the second page's part; the folder stays read */
{
    memset(&blp.page, 0, sizeof blp - offsetof(__typeof__(blp), page));
    blp.gif_fd = -1;
}
/* The first page's small pictures: each a whole cell in one opaque picture, its corners and hairline in
 * it, so a scroll only copies. The worker makes one once (sl_logo_thumb_start) and it is kept on the card
 * under its key; a GIF's is a still. */
#define BLG_W     ((SET_INNER - 2 * SL_GUTTER) / 3)
#define BLG_H     (BLG_W * H / W)
#define BLG_DIR   ROCKBOX_DIR "/gabagool/startthumbs"
enum { BLG_NEED, BLG_READY, BLG_BAD };
static struct
{
    lv_obj_t *page, *grid;
    lv_obj_t *off_sw;                    /* the Turn-off screen's switch */
    lv_obj_t *early, *early_sw;          /* Show my picture sooner: its card and switch */
    struct { lv_obj_t *box, *img, *tick, *why; lv_image_dsc_t dsc; uint16_t *px; int state; } cell[BLP_ALL + 1];
    int n;                               /* cells */
    uint16_t *blank;                     /* a cell with no picture yet */
    lv_image_dsc_t blank_dsc;
    lv_color_t ground;                   /* the page's colour, which the corners are cut to */
    lv_timer_t *timer;
    int job;                             /* the cell the worker makes, or -1 */
    bool hold;                           /* USB mode has the card */
} blg = { .job = -1 };
static bool blp_orphan;                  /* the worker's result waits for blp_collect_tick, nobody else's to take */
static lv_obj_t *mn_pill(lv_obj_t *parent, const char *label, int w, int h, bool primary, lv_event_cb_t cb, void *ud);
static char *blp_chosen(void) { return (char *)(blp.off ? global_settings.sloppy_offlogo : global_settings.sloppy_bootlogo); }
static char *blp_from(void) { return (char *)(blp.off ? global_settings.sloppy_off_from : global_settings.sloppy_start_from); }
static int blp_own_dir(void) { return blp.usb ? 3 : blp.off ? 2 : 1; }   /* the folder blp_chosen's names are in, in pic_dirs */
static bool blp_own(int at) { return at >= 1 && at <= blp.own; }
static int blp_wall_id(int at) { return blp.wall && blp_own(at) ? blp.dir[at - 1] - PIC_DIRS : -1; }   /* a wallpaper of the player's, or -1 */
static uint32_t blp_ink(void) { return blp.off || blp.usb ? 0x000000 : 0x10161d; }   /* what is behind a picture there */
static bool blp_source(char *path, size_t n, char *stamp, size_t sn) { return (blp.usb ? usblogo_source : blp.off ? offlogo_source : bootlogo_source)(path, n, stamp, sn); }
/* the picture in use, as "folder/name"; false: none of a folder's */
static bool blp_using(char *b, size_t n)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    if (blp.wall)
    {
        bool lock = blp.wall == 2;
        if (wall_set_id(lock) != WALL_CUSTOM) return false;
        strlcpy(b, (const char *)(wall_own_of(lock) ? global_settings.sloppy_lock_from : global_settings.sloppy_home_from), n);
        return b[0] != 0;
    }
    if ((blp.off && !global_settings.sloppy_off_screen) || !blp_source(path, sizeof path, stamp, sizeof stamp)) return false;
    strlcpy(b, path + strlen(bootlogo_root) + 1, n);
    return true;
}
/* Two files of one size: the same picture? A BMP is compared whole: two of one shape are of one size, and much of both may
 * be the same black. The other kinds are packed, and differ all through: eight places say so. What was found out is
 * remembered, so a page opened again reads none of it. */
static bool blp_same(const char *a, uint32_t ka, const char *b, uint32_t kb, long long size)
{
    static struct { uint32_t a, b; bool same; } known[BLP_MAX];
    static int next;
    static char x[8192], y[8192];
    for (int i = 0; i < BLP_MAX; i++) if (known[i].a == ka && known[i].b == kb && ka) return known[i].same;
    const char *kind = strrchr(a, '.');
    long long step = kind && !strcasecmp(kind, ".bmp") ? (long long)sizeof x : LV_MAX((long long)sizeof x, size / 8);
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY);
    bool same = fa >= 0 && fb >= 0, read_all = same;
    for (long long at = 0; same && at < size; at += step)
    {
        if (at + step >= size) at = LV_MAX(at, size - (long long)sizeof x);     /* the end too */
        ssize_t n = lseek(fa, (off_t)at, SEEK_SET) == (off_t)at && lseek(fb, (off_t)at, SEEK_SET) == (off_t)at ? read(fa, x, sizeof x) : -1;
        if (n <= 0 || read(fb, y, sizeof y) != n) { same = read_all = false; break; }
        same = !memcmp(x, y, (size_t)n);
    }
    if (fa >= 0) close(fa);
    if (fb >= 0) close(fb);
    if (read_all)
    {
        known[next].a = ka; known[next].b = kb; known[next].same = same;
        next = (next + 1) % BLP_MAX;
    }
    return same;
}
static bool blp_path(int at, char *path, size_t n)
{
    return at >= 1 && at <= blp.n && !blp_own(at) && snprintf(path, n, "%s/%s/%s", bootlogo_root, pic_dirs[blp.dir[at - 1]], blp.names[at - 1]) < (int)n;
}
/* One list of all the folders, nothing in them touched: the first BLP_MAX, whatever order the card gives them in, your
 * own by name, then the GIFs that came with GabagoolOS; more says there are others. The same picture in two folders is
 * there once: as the one in use when one of them is, else as the one in the page's own folder, which an older version
 * finds too. The one in use is always there, whatever its name. */
static void blp_list(void)
{
    char dir[MAX_PATH], id[MAX_PATH + 64], file[MAX_PATH], other[MAX_PATH], now[MAX_PATH] = "";
    int unusable = 0;
    static char list[4096];
    blp.n = blp.own = 0;
    blp.more = false;
    struct { char name[sizeof blp.names[0]]; uint32_t key; long long size; uint8_t dir; bool ours; } used = { .name = "" };
    sg_read(list, sizeof list);
    blp_using(now, sizeof now);
    for (int f = 0; f < PIC_DIRS; f++)
    {
        snprintf(dir, sizeof dir, "%s/%s", bootlogo_root, pic_dirs[f]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d)))
        {
            if (!bootlogo_kind(e->d_name, NULL)) continue;
            if (strlen(e->d_name) >= sizeof blp.names[0]) { unusable++; continue; }   /* the setting could not keep it */
            struct dirinfo info = dir_get_info(d, e);
            if ((info.attribute & ATTR_DIRECTORY) || info.size <= 0) continue;
            snprintf(file, sizeof file, "%s/%s", dir, e->d_name);
            snprintf(id, sizeof id, "%s %lld %lld", file, (long long)info.size, sp_second((long long)info.mtime));
            uint32_t k = 2166136261u;
            for (const char *c = id; *c; c++) k = (k ^ (unsigned char)*c) * 16777619u;
            bool in_use = !strcmp(file + strlen(bootlogo_root) + 1, now), ours = f < 2 && sg_ours(list, e->d_name, (long long)info.size);   /* one in Offlogo was put there by the owner */
            if (in_use)
            {
                strlcpy(used.name, e->d_name, sizeof used.name);
                used.key = k; used.size = (long long)info.size; used.dir = (uint8_t)f; used.ours = ours;
            }
            int twin = -1;
            for (int i = 0; i < blp.n && twin < 0; i++)
                if (blp.dir[i] != f && blp.size[i] == (long long)info.size && snprintf(other, sizeof other, "%s/%s/%s", bootlogo_root, pic_dirs[blp.dir[i]], blp.names[i]) < (int)sizeof other &&
                    blp_same(file, k, other, blp.keys[i], blp.size[i])) twin = i;
            if (twin >= 0)
            {
                snprintf(id, sizeof id, "%s/%s", pic_dirs[blp.dir[twin]], blp.names[twin]);
                if (!in_use && (blp.wall || f != blp_own_dir() || !strcmp(id, now))) continue;
                strlcpy(blp.names[twin], e->d_name, sizeof blp.names[0]);
                blp.dir[twin] = (uint8_t)f;
                blp.keys[twin] = k;
                continue;
            }
            int at = blp.n;
            while (at > 0 && (ours != blp.ours[at - 1] ? !ours : strcasecmp(e->d_name, blp.names[at - 1]) < 0)) at--;
            if (blp.n == BLP_MAX) blp.more = true;
            else blp.n++;
            if (at >= BLP_MAX) continue;
            for (int i = blp.n - 1; i > at; i--)
            {
                memcpy(blp.names[i], blp.names[i - 1], sizeof blp.names[0]);
                blp.keys[i] = blp.keys[i - 1];
                blp.ours[i] = blp.ours[i - 1];
                blp.dir[i] = blp.dir[i - 1];
                blp.size[i] = blp.size[i - 1];
            }
            blp.ours[at] = ours;
            strlcpy(blp.names[at], e->d_name, sizeof blp.names[0]);
            blp.keys[at] = k;
            blp.dir[at] = (uint8_t)f;
            blp.size[at] = (long long)info.size;
        }
        closedir(d);
    }
    bool there = !used.name[0];
    for (int i = 0; i < blp.n && !there; i++) there = blp.dir[i] == used.dir && !strcmp(blp.names[i], used.name);
    if (!there)                          /* it comes after all of these by name: the last place is its */
    {
        int i = blp.n - 1;
        strlcpy(blp.names[i], used.name, sizeof blp.names[0]);
        blp.keys[i] = used.key; blp.size[i] = used.size; blp.dir[i] = used.dir; blp.ours[i] = used.ours;
    }
    /* the player's own, before them all */
    uint8_t own[BLP_OWN];
    int m = 0;
    if (blp.usb) own[m++] = 0;
    for (int i = 0; blp.wall && i <= WALL_LAST && m < BLP_OWN; i++)
        if (i != WALL_CUSTOM && i != WALL_COLOR && wall_offered(i, blp.wall == 2)) own[m++] = (uint8_t)i;
    if (m)
    {
        memmove(blp.names[m], blp.names[0], (size_t)blp.n * sizeof blp.names[0]);
        memmove(&blp.keys[m], &blp.keys[0], (size_t)blp.n * sizeof blp.keys[0]);
        memmove(&blp.size[m], &blp.size[0], (size_t)blp.n * sizeof blp.size[0]);
        memmove(&blp.dir[m], &blp.dir[0], (size_t)blp.n * sizeof blp.dir[0]);
        memmove(&blp.ours[m], &blp.ours[0], (size_t)blp.n * sizeof blp.ours[0]);
        for (int i = 0; i < m; i++)
        {
            blp.names[i][0] = 0;
            blp.dir[i] = PIC_DIRS + own[i];
            blp.size[i] = 0;
            blp.ours[i] = false;
            snprintf(id, sizeof id, "2 %d %x %x", own[i], own[i] < 5 ? (unsigned)C_BG : 0, own[i] < 5 ? (unsigned)C_ACCENT : 0);   /* the drawn ones are in the theme's colours */
            blp.keys[i] = page_name(id);
        }
        blp.own = m;
        blp.n += m;
    }
    if (blp.more) sl_log("boot logo: more than %d pictures in the folders: the first by name are listed", BLP_MAX);
    if (unusable) sl_log("boot logo: %d pictures not listed: their names are too long to keep", unusable);
}
static bool blp_is_gif(int at) { bool gif = false; return at >= 1 && at <= blp.n && !blp_own(at) && bootlogo_kind(blp.names[at - 1], &gif) && gif; }
/* is this the one shown there now? */
static bool blp_in_use(int at)
{
    char now[MAX_PATH], mine[MAX_PATH];
    int id = blp_wall_id(at);
    if (id >= 0) return wall_set_id(blp.wall == 2) == id && wallpaper_id(blp.wall == 2) == id;
    if (blp.wall ? wall_set_id(blp.wall == 2) != WALL_CUSTOM : blp.off && !global_settings.sloppy_off_screen) return false;
    if (at < 1 || at > blp.n)
    {
        for (int i = 1; blp.wall && i <= blp.n; i++) if (blp_in_use(i)) return false;
        return at == 0 && (blp.wall || (!blp_using(now, sizeof now) && !(blp.usb && global_settings.sloppy_usb_classic)));
    }
    if (!blp_using(now, sizeof now)) return blp_own(at) && global_settings.sloppy_usb_classic;
    if (blp_own(at)) return false;
    snprintf(mine, sizeof mine, "%s/%s", pic_dirs[blp.dir[at - 1]], blp.names[at - 1]);
    return !strcmp(mine, now);
}
/* a wallpaper's cell 0: your picture as it is, when no file here is the one it was made of */
static bool blp_kept(void)
{
    int k = wall_own_of(blp.wall == 2);
    const char *from = (const char *)(k ? global_settings.sloppy_lock_from : global_settings.sloppy_home_from);
    char mine[MAX_PATH];
    for (int i = blp.own; i < blp.n; i++)
    {
        snprintf(mine, sizeof mine, "%s/%s", pic_dirs[blp.dir[i]], blp.names[i]);
        if (!strcmp(mine, from)) return false;
    }
    return file_exists(wall_own_file[k]);
}
static void blp_let_go(void)
{
    if (blp.img) lv_image_set_src(blp.img, NULL);
    free(blp.px);
    blp.px = NULL;
    free(blp.gif);
    blp.gif = NULL;
    if (blp.gif_fd >= 0) close(blp.gif_fd);
    blp.gif_fd = -1;
    blp.moving = false;
}
static void blp_done_cb(lv_event_t *e);
static void blg_refresh(void);
/* Show my picture sooner: the boot menu (from 1.6.6) puts the picture up itself, seconds before GabagoolOS runs. The
 * switch says what is so, never what was asked for: on only when the menu running does it and BOOTPIC_OFF, which
 * that menu reads, is not there. Turned on without that menu, it stays off and the install is asked about. */
#define BOOTPIC_OFF ROCKBOX_DIR "/gabagool/bootpicture.off"
static bool early_can(void) { struct sl_ota_status s; sl_ota_status(&s); return s.bm_picture && start_copy_can(); }
static bool early_off_file(void)
{
    int fd = open(BOOTPIC_OFF, O_RDONLY);
    if (fd >= 0) close(fd);
    return fd >= 0;
}
/* a card and a player that both lack such a menu have nothing to switch: the card is not there */
static bool early_there(void) { struct sl_ota_status s; sl_ota_status(&s); return early_can() || s.bm_brings_picture; }
static bool early_on(void) { return early_can() && !early_off_file(); }
static int early_now(void) { return !early_can() ? 0 : early_off_file() ? 1 : 2; }
static bool early_file(bool on)          /* and the copy inside the player with it: a start reads that one first */
{
    if (on) { remove(BOOTPIC_OFF); if (early_off_file()) return false; }
    else
    {
        mkdir(ROCKBOX_DIR "/gabagool");
        int fd = open(BOOTPIC_OFF, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0 || close(fd) != 0) return false;
    }
    start_copy_now();
    return true;
}
static void early_sheet_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (!k) return;                      /* Not now: the switch never left off */
    remove(BOOTPIC_OFF);                 /* one turned off with an earlier boot menu */
    up_bm_go();
}
static void early_switch(int v)
{
    if (early_can())
    {
        if (!early_file(v)) toast_warn("Couldn't write to the card");
        else
        {
            sl_log("boot logo: from power-on: %s", v ? "on" : "off");
            toast("You'll see this at the next restart");
        }
    }
    else if (v)
    {
        struct sl_ota_status s;
        sl_ota_status(&s);
        if (s.bm == SL_OTA_BM_NONE) toast_warn("The boot menu isn't on the card. Install the update again.");
        else if (battery_level() < SL_OTA_BM_BATTERY) toast_warn("Charge to 50% first.");
        else
        {
            acts_begin();
            lyr_sheet_head("Show your picture sooner?", "The player restarts and installs its new boot menu. It takes about a minute. Keep the card in and don't turn it off.");
            acts_row_cb(LV_SYMBOL_DOWNLOAD, "Install and restart", early_sheet_cb, 1);
            acts_row_cb(LV_SYMBOL_CLOSE, "Not now", early_sheet_cb, 0);
            acts_show();
        }
    }
    if (blg.early_sw) lv_obj_set_state(blg.early_sw, LV_STATE_CHECKED, early_on());
}
/* a picture's name as it is shown: without the kind of file it is */
static void blp_called(int at, char *b, size_t n)
{
    if (blp_wall_id(at) >= 0) { strlcpy(b, sl_tr(wall_names[blp_wall_id(at)]), n); return; }
    if (blp.usb && at <= 1) { strlcpy(b, sl_tr(at ? "Classic" : "Gabagool"), n); return; }
    if (at == 0) { strlcpy(b, sl_tr(blp.wall ? "Your picture" : blp.off ? "GabagoolOS goodbye" : "GabagoolOS poster"), n); return; }
    strlcpy(b, blp.names[at - 1], n);
    char *x = strrchr(b, '.');
    if (x && x > b) *x = 0;
}
/* under the picture: its name, a dot for each with its own lit, then Done or why not */
static void blp_words(void)
{
    char b[160];
    blp_called(blp.at, b, sizeof b);
    lv_label_set_text(blp.name, b);
    for (int i = blp.lo; blp.dots && i <= blp.n; i++)
        lv_obj_set_style_bg_color(lv_obj_get_child(blp.dots, i - blp.lo), lv_color_hex(i == blp.at ? C_TEXT : C_DIM), 0);
    if (blp.count) lv_label_set_text_fmt(blp.count, "%d / %d", blp.at - blp.lo + 1, blp.n - blp.lo + 1);
    lv_obj_clean(blp.foot);
    const char *why = blp.state == BLP_TOO_BIG ? "This GIF is larger than the screen (480 x 800), so it can't be used."
                    : blp.state == BLP_UNREADABLE ? (blp_is_gif(blp.at) ? "GabagoolOS can't read this picture"
                                                                        : "Couldn't use it. Try a smaller picture, under 2000 pixels on its longest side")
                    : NULL;
    if (why)
    {
        lv_obj_t *l = text(blp.foot, why, &ss_regular_18, C_SUB);
        lv_obj_set_width(l, SET_INNER - 2 * SL_INSET);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    else lv_obj_center(mn_pill(blp.foot, "Done", SET_INNER, 56, true, blp_done_cb, NULL));
}
/* the picture in the frame: as a start draws it, in the middle of the screen, at the frame's scale. USB mode never enlarges one */
static void blp_picture(const lv_image_dsc_t *d)
{
    lv_image_set_src(blp.img, d);
    lv_image_set_scale(blp.img, (d && !blp.usb ? bootlogo_zoom(d->header.w, d->header.h) : 256) * BLP_W / W);
    lv_obj_center(blp.img);
    hidden_if_changed(blp.img, d == NULL);
}
static const lv_image_dsc_t *blg_small(int i) { return i >= 0 && i < blg.n && blg.cell[i].state == BLG_READY ? &blg.cell[i].dsc : NULL; }
/* the small one of the picture still opening, the size of the frame */
static void blp_meanwhile(void)
{
    blp_picture(blg_small(blp.at));
    lv_image_set_scale(blp.img, 256 * BLP_W / BLG_W);
}
/* the ones peeking at the sides, small, dimmed: there when there is one that way */
static void blp_sides(void)
{
    for (int k = 0; k < 2; k++)
    {
        int i = blp.at + (k ? 1 : -1);
        const lv_image_dsc_t *d = blg_small(i);
        lv_image_set_src(blp.side[k], d ? d : &blg.blank_dsc);
        hidden_if_changed(blp.side[k], i < blp.lo || i > blp.n);
    }
}
/* a wallpaper as made, or the one kept: its pixels, the screen's size */
static uint16_t *blp_wall_px(const char *file)
{
    int fd = open(file, O_RDONLY);
    uint16_t *px = fd >= 0 ? malloc(WALL_PX * 2) : NULL;
    if (px && !wall_raw_read(fd, px)) { free(px); px = NULL; }
    if (fd >= 0) close(fd);
    return px;
}
/* one of the player's own, the screen's size. Nexus live stands still: its preview moves */
static uint16_t *blp_wall_own_px(int id)
{
    if (id >= WALL_CARD)
    {
        char path[96];
        snprintf(path, sizeof path, WALL_CARD_DIR "%s.rgb565", wall_card_file[id - WALL_CARD]);
        return blp_wall_px(path);
    }
    uint16_t *px = malloc(WALL_PX * 2);
    if (!px) return NULL;
    if (id >= 5) { memcpy(px, wallpaper_image(id, false)->data, WALL_PX * 2); return px; }
    lv_draw_buf_t *buf = lv_draw_buf_create(W, H, LV_COLOR_FORMAT_RGB565, 0);
    if (!buf) { free(px); return NULL; }
    lv_layer_t layer;
    lv_area_t all = { 0, 0, W - 1, H - 1 };
    wallpaper_layer(&layer, buf);
    wallpaper_rect(&layer, 0, 0, W - 1, H - 1, C_BG, LV_OPA_COVER, 0);
    wallpaper_draw_id(&layer, &all, id, false);
    wallpaper_layer_finish(&layer);
    for (int y = 0; y < H; y++) memcpy(px + y * W, buf->data + (size_t)y * buf->header.stride, W * 2);
    lv_draw_buf_destroy(buf);
    return px;
}
static bool blp_gif_large(const char *path)
{
    int fd = open(path, O_RDONLY);
    struct sl_gif *g = fd >= 0 ? malloc(sizeof *g) : NULL;
    bool large = g && sl_gif_open(g, fd) == 0 && (g->w > W || g->h > H);
    free(g);
    if (fd >= 0) close(fd);
    return large;
}
/* a copy of the dog, or of the plug with its see-through colour made black: as gui/usb_screen.c draws them */
static uint16_t *usb_builtin(bool plug, int *w, int *h)
{
    const struct bitmap *b = plug ? &bm_usbclassic : &bm_usblogo;
    const int n = b->width * b->height;
    uint16_t *px = malloc((size_t)n * 2);
    if (px) memcpy(px, b->data, (size_t)n * 2);
    for (int i = 0; px && plug && i < n; i++) if (px[i] == 0xf81f) px[i] = 0;
    *w = b->width;
    *h = b->height;
    return px;
}
static void blp_show(int at)
{
    char path[MAX_PATH];
    blp_let_go();
    blp.at = at;
    blp.want = blp.peek = false;
    blp.state = BLP_SHOWN;
    if (blp.off_word) hidden_if_changed(blp.off_word, at != 0);
    if (at == 0 && blp.wall)
    {
        if ((blp.px = blp_wall_px(wall_own_file[wall_own_of(blp.wall == 2)])) != NULL) bootlogo_dsc_set(&blp.dsc, blp.px, W, H);
        else blp.state = BLP_UNREADABLE;
        blp_picture(blp.px ? &blp.dsc : NULL);
    }
    else if (at == 0 && blp.off)
    {
        /* its lettering, at the frame's scale and never enlarged */
        if ((blp.px = malloc(SL_TAG_W * SL_TAG_H * sizeof *blp.px)) != NULL)
        {
            tag_paint(blp.px, 0, SL_TAG_W - 1, -SL_TAG_W);
            bootlogo_dsc_set(&blp.dsc, blp.px, SL_TAG_W, SL_TAG_H);
            blp_picture(&blp.dsc);
            lv_image_set_scale(blp.img, 256 * BLP_W / W);
            lv_obj_align(blp.img, LV_ALIGN_CENTER, 0, -14);
        }
        else blp_picture(NULL);
    }
    else if (blp_wall_id(at) >= 0)
    {
        if ((blp.px = blp_wall_own_px(blp_wall_id(at))) != NULL) bootlogo_dsc_set(&blp.dsc, blp.px, W, H);
        else blp.state = BLP_UNREADABLE;
        blp_picture(blp.px ? &blp.dsc : NULL);
    }
    else if (blp.usb && at <= 1)
    {
        int w, h;
        if ((blp.px = usb_builtin(at == 1, &w, &h)) != NULL) bootlogo_dsc_set(&blp.dsc, blp.px, w, h);
        else blp.state = BLP_UNREADABLE;
        blp_picture(blp.px ? &blp.dsc : NULL);
    }
    else if (at == 0) blp_picture(&splash_art_dsc);
    else if (!blp_path(at, path, sizeof path)) { blp.state = BLP_UNREADABLE; blp_picture(NULL); }
    else if ((blp.wall || blp.usb) && blp_is_gif(at) && blp_gif_large(path)) { blp.state = BLP_TOO_BIG; blp_picture(NULL); }
    else if (!blp.wall && !blp.usb && blp_is_gif(at))
    {
        blp.gif_fd = open(path, O_RDONLY);
        blp.gif = blp.gif_fd >= 0 ? malloc(sizeof *blp.gif) : NULL;
        blp.state = BLP_UNREADABLE;
        if (blp.gif && sl_gif_open(blp.gif, blp.gif_fd) == 0)
        {
            if (blp.gif->w > W || blp.gif->h > H) blp.state = BLP_TOO_BIG;
            else if ((blp.px = calloc((size_t)blp.gif->w * blp.gif->h, 2)) != NULL)
            {
                int ms = sl_gif_next(blp.gif, blp.px);
                if (ms >= 0)
                {
                    blp.state = BLP_SHOWN;
                    blp.gif_due = lv_tick_get() + (uint32_t)ms;
                    blp.moving = true;       /* until its second frame says there is none */
                    bootlogo_dsc_set(&blp.dsc, blp.px, blp.gif->w, blp.gif->h);
                }
            }
        }
        if (blp.state != BLP_SHOWN) blp_let_go();
        blp_picture(blp.state == BLP_SHOWN ? &blp.dsc : NULL);
    }
    else
    {
        blp.state = BLP_OPENING;         /* the worker's: blp_tick; its small one meanwhile */
        if (blp.job == 0) blp.job = 1;
        blp_meanwhile();
    }
    blp_words();
    blp_sides();
}
static bool blp_use(void);
static void pv_logo_cb(lv_event_t *e);       /* sloppy_preview.inc */
static void blp_tick(lv_timer_t *t)
{
    (void)t;
    if (pv_shown()) return;
    char path[MAX_PATH];
    if (blp.moving && blp.gif && (int32_t)(lv_tick_get() - blp.gif_due) >= 0)
    {
        int ms = sl_gif_next(blp.gif, blp.px);
        if (ms < 0)
        {
            /* the last frame: round again, unless it was the only one */
            if (blp.gif->frames < 2 || !sl_gif_rewind(blp.gif)) blp.moving = false;
            else ms = sl_gif_next(blp.gif, blp.px);
        }
        if (blp.moving && ms >= 0)
        {
            blp.gif_due = lv_tick_get() + (uint32_t)LV_MAX(ms, 60);
            lv_image_cache_drop(&blp.dsc);
            lv_obj_invalidate(blp.img);
        }
        else blp.moving = false;
    }
    if (blp.job == 2)
    {
        int r = sl_wall_poll();
        if (!r) return;
        blp.job = 0;
        if (blp.fitting != blp.at) { if (blp.state == BLP_OPENING) blp.job = 1; return; }   /* moved on while it worked */
        int w = W, h = H;
        if (r > 0 && (blp.px = blp.wall ? blp_wall_px(BLP_WALL_FIT) : bootlogo_read(BLP_PREVIEW, &w, &h)) != NULL)
        {
            bootlogo_dsc_set(&blp.dsc, blp.px, w, h);
            blp.state = BLP_SHOWN;
            blp_picture(&blp.dsc);
        }
        else { blp.state = BLP_UNREADABLE; blp_picture(NULL); }
        blp_words();
        if (blp.want) blp_done_cb(NULL);
        else if (blp.peek) pv_logo_cb(NULL);
        return;
    }
    if (blp.job == 1 && !blp_orphan && !blg.hold && bootlogo_settled && blp_path(blp.at, path, sizeof path))
    {
        mkdir(ROCKBOX_DIR "/gabagool");
        int rc = blp.wall ? sl_wall_start(path, BLP_WALL_FIT, W, H) : sl_bootlogo_start(path, BLP_PREVIEW, W, H);
        if (rc == SL_PIC_BUSY) return;   /* another picture is being made: again next tick */
        blp.job = 0;
        if (rc == SL_PIC_STARTED) { blp.job = 2; blp.fitting = blp.at; }
        else { blp.state = BLP_UNREADABLE; blp_picture(NULL); blp_words(); }
    }
}
/* the one showing is the start's (or the turn-off's) from now on; false: it could not be, and it says so */
/* the USB mode screen's */
static bool blp_use_usb(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64], old[sizeof global_settings.sloppy_usb_from];
    char *from = (char *)global_settings.sloppy_usb_from;
    strlcpy(old, from, sizeof old);
    if (blp.at <= 1)
    {
        strlcpy(from, "*", sizeof old);
        global_settings.sloppy_usb_classic = blp.at == 1;
    }
    else
    {
        snprintf(from, sizeof old, "%s/%s", pic_dirs[blp.dir[blp.at - 1]], blp.names[blp.at - 1]);
        int fd = open(BLP_PREVIEW, O_RDONLY);
        bool ok = fd >= 0 && usblogo_source(path, sizeof path, stamp, sizeof stamp);
        if (fd >= 0) close(fd);
        if (ok)
        {
            remove(USBLOGO_STAMP);       /* never the old one's note beside the new picture */
            ok = rename(BLP_PREVIEW, USBLOGO_CACHE) == 0 && bootlogo_put(USBLOGO_STAMP, stamp, strlen(stamp), NULL, 0, NULL, 0);
        }
        if (!ok)
        {
            strlcpy(from, old, sizeof old);
            toast_warn("GabagoolOS can't read this picture");
            return false;
        }
    }
    sl_log("usb picture: chosen: %s", from[0] != '*' ? from : blp.at ? "the plug" : "the dog");
    if (settings_save() != 0) toast_warn("Could not save settings");
    else toast("Shows the next time you connect to a computer");
    return true;
}
static bool blp_use(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    if (blp.state != BLP_SHOWN) return false;
    if (blp.wall)
    {
        bool lock = blp.wall == 2;
        if (blp_wall_id(blp.at) >= 0) { wallpaper_use(lock, blp_wall_id(blp.at)); return true; }
        if (blp.at > 0 && !(blp_path(blp.at, path, sizeof path) && wall_own_put(BLP_WALL_FIT, path + strlen(bootlogo_root), lock)))
        {
            toast_warn(wall_no_room ? "Not enough space on the card" : "GabagoolOS can't make a wallpaper of this picture");
            return false;
        }
        sl_log("wallpaper: chosen for the %s: %s", lock ? "lock screen" : "home", blp.at ? blp.names[blp.at - 1] : "the one kept");
        wallpaper_use(lock, WALL_CUSTOM);
        return true;
    }
    if (blp.usb) return blp_use_usb();
    const char *cache = blp.off ? OFFLOGO_CACHE : BOOTLOGO_CACHE, *note = blp.off ? OFFLOGO_STAMP : BOOTLOGO_STAMP;
    char old[sizeof global_settings.sloppy_bootlogo], from[sizeof global_settings.sloppy_start_from];
    strlcpy(old, blp_chosen(), sizeof old);
    strlcpy(from, blp_from(), sizeof from);
    if (blp.at > 0 && blp.dir[blp.at - 1] != blp_own_dir())   /* beside the last one from its own folder, which an older version goes back to */
        pic_from_set(blp_from(), sizeof from, blp_chosen(), pic_dirs[blp.dir[blp.at - 1]], blp.names[blp.at - 1]);
    else
    {
        strlcpy(blp_chosen(), blp.at == 0 ? "*" : blp.names[blp.at - 1], sizeof old);
        blp_from()[0] = 0;
    }
    bool ok = true;
    if (blp.at == 0) { remove(note); remove(cache); }
    else if (!blp_source(path, sizeof path, stamp, sizeof stamp)) ok = false;
    else
    {
        /* the picture as fitted for this page is the start's: the GIF's first frame again, or the worker's
         * file. The one in use stays, with its note, until the new one is whole */
        const char *fit = blp_is_gif(blp.at) ? BLP_GIF_FIT : BLP_PREVIEW;
        if (blp_is_gif(blp.at)) ok = bootlogo_gif_fit(path, fit) > 0;
        else { int fd = open(BLP_PREVIEW, O_RDONLY); ok = fd >= 0; if (ok) close(fd); }
        if (ok)
        {
            remove(note);                /* never the old one's note beside the new picture */
            ok = rename(fit, cache) == 0 && bootlogo_put(note, stamp, strlen(stamp), NULL, 0, NULL, 0);
        }
    }
    if (!ok)
    {
        strlcpy(blp_chosen(), old, sizeof old);
        strlcpy(blp_from(), from, sizeof from);
        toast_warn("GabagoolOS can't read this picture");
        return false;
    }
    if (blp.off) global_settings.sloppy_off_screen = 1;   /* chosen: so there is to be one */
    else { bootlogo_last = 0; start_copy_now(); }
    sl_log("%s: chosen: %s", blp.off ? "turn-off screen" : "boot logo", blp.at == 0 ? "the built-in one" : blp.names[blp.at - 1]);
    if (settings_save() != 0) toast_warn("Could not save settings");
    toast(blp.off ? "Shows the next time you turn off" : "Shows from the next start");
    return true;
}
static void blp_done_cb(lv_event_t *e)
{
    (void)e;
    if (blp.state == BLP_OPENING) { blp.want = true; return; }   /* blp_tick comes back here with it */
    blp.want = false;
    if (blp.state != BLP_SHOWN) return;
    if (!blp_in_use(blp.at))
    {
        if (!blp_use()) return;
        if (blp.wall) return;            /* the pages come again in it, back where the wallpapers are */
    }
    blg_refresh();
    page_pop();
}
static void blp_step(int dir)
{
    int to = blp.at + dir;
    if (to < blp.lo || to > blp.n || !blp.stage) return;
    sfx_play(SFX_UI_TICK);
    blp_show(to);
    /* it comes in from the side it was on */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, blp.screen);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
    int x = (W - BLP_W) / 2;
    lv_anim_set_values(&a, x + dir * 70, x);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
static void blp_side_cb(lv_event_t *e) { if (!blp.dragged) blp_step((int)(intptr_t)lv_event_get_user_data(e)); }
/* The picture and the two peeking follow the finger; let go after a drag or a short flick, the next that way
 * comes in, and otherwise they go back. */
#define BLP_TURN 24
static void blp_shift(int dx)
{
    if ((dx > 0 && blp.at == blp.lo) || (dx < 0 && blp.at == blp.n)) dx /= 4;   /* nothing that way: it gives a little */
    for (uint32_t k = 0; k < lv_obj_get_child_count(blp.stage); k++)
        lv_obj_set_style_translate_x(lv_obj_get_child(blp.stage, (int32_t)k), dx, 0);
}
static void blp_shift_cb(void *var, int32_t v) { (void)var; if (blp.stage) blp_shift(v); }
static void blp_drag_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (!blp.stage) return;
    if (in) lv_indev_get_point(in, &p);
    int dx = p.x - blp.press_x, dy = p.y - blp.press_y;
    if (code == LV_EVENT_PRESSED)
    {
        blp.press_x = p.x;
        blp.press_y = p.y;
        blp.dragged = false;
        lv_anim_delete(blp.stage, blp_shift_cb);
        blp_shift(0);
    }
    else if (code == LV_EVENT_PRESSING)
    {
        if (LV_ABS(dx) > 8 && LV_ABS(dx) > LV_ABS(dy)) blp.dragged = true;
        if (blp.dragged) blp_shift(dx);
    }
    else                                 /* let go, or taken away */
    {
        bool turn = code == LV_EVENT_RELEASED && LV_ABS(dx) >= BLP_TURN && LV_ABS(dx) > LV_ABS(dy);
        int to = blp.at + (dx < 0 ? 1 : -1);
        if (turn) blp.dragged = true;    /* a flick too quick to follow: not a tap on the one peeking as well */
        if (turn && to >= blp.lo && to <= blp.n) { blp_shift(0); blp_step(dx < 0 ? 1 : -1); }
        else if (blp.dragged)
        {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, blp.stage);
            lv_anim_set_exec_cb(&a, blp_shift_cb);
            lv_anim_set_values(&a, dx, 0);
            lv_anim_set_duration(&a, 160);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        }
    }
}
/* the stage takes it, and the picture's name under it: the thumb is often there */
static void blp_draggable(lv_obj_t *o)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);   /* no back-swipe: to the right is the picture before */
    lv_obj_remove_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(o, blp_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, blp_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(o, blp_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, blp_drag_cb, LV_EVENT_PRESS_LOST, NULL);
}
/* The page closed while the worker was fitting for it: its result is collected here (the worker is not idle
 * before, and the screensaver's pictures wait for that), and the file nobody will use goes. */
static void blp_collect_tick(lv_timer_t *t)
{
    if (sl_wall_poll() == 0) return;
    remove(BLP_PREVIEW);
    remove(BLP_WALL_FIT);
    blp_orphan = false;
    lv_timer_delete(t);
}
static void blp_leave_job(void) { blp_orphan = true; lv_timer_create(blp_collect_tick, 200, NULL); }
static void start_picture_usb_back(void) { blg.hold = false; logo_again(); }   /* the computer may have changed the pictures */
static void blg_set(int i, uint16_t *px, int state);
static void start_picture_usb_release(void)
{
    pv_close();                          /* it may be playing a GIF */
    blg.hold = true;                     /* no picture is read or made until the card is back */
    if (splash_gif.play) splash_gif_done();
    if (blg.job >= 0)                    /* the small one being made is let finish, up to 3 s: it reads the card */
    {
        int r = 0;
        for (int k = 0; k < 150 && !(r = sl_wall_poll()); k++) sleep(HZ / 50);
        if (r < 0) blg_set(blg.job, NULL, BLG_BAD);
        if (r) blg.job = -1;             /* made: read back once the card is */
    }
    /* the page's GIF stands on the frame it shows */
    if (!blp.page) return;
    blp.moving = false;
    free(blp.gif);
    blp.gif = NULL;
    if (blp.gif_fd >= 0) close(blp.gif_fd);
    blp.gif_fd = -1;
}
static void blp_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != blp.page) return;   /* only its own */
    if (blp.timer) lv_timer_delete(blp.timer);
    blp.img = NULL;
    blp_let_go();
    if (blp.job == 2) blp_leave_job();
    else { remove(BLP_PREVIEW); remove(BLP_WALL_FIT); }
    blp_forget();
}
static lv_obj_t *blp_frame(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *f = box(parent);
    lv_obj_set_size(f, w, h);
    lv_obj_set_style_radius(f, sl_zune() ? 0 : LV_MIN(w / 7, SL_R_MD * 3), 0);   /* square when the corners are */
    lv_obj_set_style_clip_corner(f, true, 0);
    lv_obj_set_style_bg_color(f, lv_color_hex(0x10161d), 0);   /* the splash's own ink */
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(f, 1, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_border_opa(f, LV_OPA_20, 0);
    return f;
}
/* one cell's picture: sw x sh pixels (or none) shrunk or as they are into its middle, on the splash's ink, with the
 * hairline and the page's own colour at the corners */
static void blg_compose(uint16_t *out, const uint16_t *src, int sw, int sh, int dw, int dh, int up, uint32_t ink)
{
    const int r = sl_zune() ? 0 : LV_MIN(SL_R_MD, BLG_W / 4);
    int x0 = (BLG_W - dw) / 2, y0 = (BLG_H - dh) / 2 - up;
    uint16_t base = lv_color_to_u16(lv_color_hex(ink));
    lv_color_t line = lv_color_hex(C_TEXT);
    for (int i = 0; i < BLG_W * BLG_H; i++) out[i] = base;
    for (int y = 0; src && y < dh; y++)
        for (int x = 0; x < dw; x++)
        {
            int ox = x0 + x, oy = y0 + y;
            if (ox < 0 || oy < 0 || ox >= BLG_W || oy >= BLG_H) continue;
            int sx0 = x * sw / dw, sx1 = LV_MAX(sx0 + 1, (x + 1) * sw / dw), sy0 = y * sh / dh, sy1 = LV_MAX(sy0 + 1, (y + 1) * sh / dh);
            unsigned cr = 0, cg = 0, cb = 0, n = 0;
            for (int yy = sy0; yy < sy1; yy++)
                for (int xx = sx0; xx < sx1; xx++, n++)
                {
                    unsigned c = src[yy * sw + xx];
                    cr += c >> 11;
                    cg += c >> 5 & 63;
                    cb += c & 31;
                }
            out[oy * BLG_W + ox] = (uint16_t)((cr / n) << 11 | (cg / n) << 5 | cb / n);
        }
    for (int y = 0; y < BLG_H; y++)
        for (int x = 0; x < BLG_W; x++)
        {
            int ex = LV_MIN(x, BLG_W - 1 - x), ey = LV_MIN(y, BLG_H - 1 - y);
            bool corner = ex < r && ey < r;
            if (!corner && ex > 0 && ey > 0) { x = LV_MAX(x, ey < r ? BLG_W - r - 1 : BLG_W - 2); continue; }
            uint16_t *o = &out[y * BLG_W + x];
            uint32_t was = (uint32_t)(*o >> 11) * 255 / 31 << 16 | (uint32_t)(*o >> 5 & 63) * 255 / 63 << 8 | (uint32_t)(*o & 31) * 255 / 31;
            lv_color_t c = lv_color_hex(was);
            int in = 256, core = 0;          /* how much of the pixel is inside the edge, and inside the hairline */
            if (corner)
            {
                float d = sqrtf((r - ex - 0.5f) * (r - ex - 0.5f) + (r - ey - 0.5f) * (r - ey - 0.5f));
                in = LV_CLAMP(0, (int)((r - d + 0.5f) * 256), 256);
                core = LV_CLAMP(0, (int)((r - 1 - d + 0.5f) * 256), 256);
            }
            c = lv_color_mix(line, c, (uint8_t)(LV_MIN(in - core, 255) * LV_OPA_20 / 255));
            *o = lv_color_to_u16(lv_color_mix(c, blg.ground, (uint8_t)LV_MIN(in, 255)));
        }
}
static void blg_file(int i, char *b, size_t n) { snprintf(b, n, BLG_DIR "/%c%08lx.rgb565", blp.usb ? 'u' : blp_wall_id(i) >= 0 ? 'w' : 'b', (unsigned long)blp.keys[i - 1]); }
static void blg_set(int i, uint16_t *px, int state)
{
    if (px)
    {
        lv_image_cache_drop(&blg.cell[i].dsc);
        free(blg.cell[i].px);
        blg.cell[i].px = px;
        bootlogo_dsc_set(&blg.cell[i].dsc, px, BLG_W, BLG_H);
        lv_image_set_src(blg.cell[i].img, &blg.cell[i].dsc);
        lv_obj_invalidate(blg.cell[i].img);
    }
    blg.cell[i].state = state;
    hidden_if_changed(blg.cell[i].why, state != BLG_BAD);
    if (blp.page && LV_ABS(i - blp.at) <= 1)   /* made while the large one shows: there too */
    {
        blp_sides();
        if (i == blp.at && blp.state == BLP_OPENING) blp_meanwhile();
    }
}
/* the cell from what is kept on the card, or for the first one from the player itself; false: it has to be made */
static bool blg_fill(int i)
{
    int w = 0, h = 0;
    uint16_t *got = NULL, *px;
    if (i > 0 && !(blp.usb && blp_own(i)))
    {
        char f[MAX_PATH];
        blg_file(i, f, sizeof f);
        if (!(got = bootlogo_read(f, &w, &h))) return false;
        if (w > BLG_W || h > BLG_H) { free(got); return false; }
    }
    if ((px = malloc(BLG_W * BLG_H * sizeof *px)) != NULL)
    {
        if (blp.usb && i <= 1)
        {
            uint16_t *own = usb_builtin(i == 1, &w, &h);
            blg_compose(px, own, w, h, w * BLG_W / W, h * BLG_H / H, 0, blp_ink());
            free(own);
        }
        else if (i > 0) blg_compose(px, got, w, h, w, h, 0, blp_ink());
        else if (blp.wall)
        {
            uint16_t *own = blp_wall_px(wall_own_file[wall_own_of(blp.wall == 2)]);
            blg_compose(px, own, W, H, BLG_W, BLG_H, 0, 0x10161d);
            free(own);
        }
        else if (!blp.off) blg_compose(px, (const uint16_t *)splash_art_dsc.data, W, H, BLG_W, BLG_H, 0, 0x10161d);
        else
        {
            uint16_t *tag = malloc(SL_TAG_W * SL_TAG_H * sizeof *tag);
            if (tag) tag_paint(tag, 0, SL_TAG_W - 1, -SL_TAG_W);
            blg_compose(px, tag, SL_TAG_W, SL_TAG_H, SL_TAG_W * BLG_W / W, SL_TAG_H * BLG_W / W, 0, 0x000000);
            free(tag);
        }
    }
    free(got);
    blg_set(i, px, px ? BLG_READY : BLG_BAD);
    return true;
}
/* a small one of a wallpaper of the player's, made here and kept on the card as the others are */
static void blg_wall_make(int i)
{
    uint16_t *px = blp_wall_own_px(blp_wall_id(i)), *small = px ? malloc(BLG_W * BLG_H * sizeof *small) : NULL;
    if (!small) { free(px); blg_set(i, NULL, BLG_BAD); return; }
    for (int y = 0; y < BLG_H; y++)
        for (int x = 0; x < BLG_W; x++)
        {
            int x0 = x * W / BLG_W, x1 = (x + 1) * W / BLG_W, y0 = y * H / BLG_H, y1 = (y + 1) * H / BLG_H;
            unsigned cr = 0, cg = 0, cb = 0, n = (unsigned)((x1 - x0) * (y1 - y0));
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) { unsigned c = px[yy * W + xx]; cr += c >> 11; cg += c >> 5 & 63; cb += c & 31; }
            small[y * BLG_W + x] = (uint16_t)((cr / n) << 11 | (cg / n) << 5 | cb / n);
        }
    free(px);
    char f[MAX_PATH];
    const unsigned char hd[8] = { 'S', 'L', 'B', 'L', BLG_W & 255, BLG_W >> 8, BLG_H & 255, BLG_H >> 8 };
    mkdir(ROCKBOX_DIR "/gabagool");
    mkdir(BLG_DIR);
    blg_file(i, f, sizeof f);
    if (!bootlogo_put(f, hd, sizeof hd, small, BLG_W * BLG_H * sizeof *small, NULL, 0) || !blg_fill(i))   /* a full card: only here */
    {
        uint16_t *cell = malloc(BLG_W * BLG_H * sizeof *cell);
        if (cell) blg_compose(cell, small, BLG_W, BLG_H, BLG_W, BLG_H, 0, blp_ink());
        blg_set(i, cell, cell ? BLG_READY : BLG_BAD);
    }
    free(small);
}
/* the corners are the page's own colour, which a Settings tile tints */
static lv_color_t blg_ground(void)
{
    if (blg.page && npages && lv_obj_get_screen(blg.page)) return lv_obj_get_style_bg_color(blg.page, 0);
    return lv_color_hex(C_BG);
}
static void blg_blank(void)
{
    if (!blg.blank && !(blg.blank = malloc(BLG_W * BLG_H * sizeof *blg.blank))) return;
    lv_image_cache_drop(&blg.blank_dsc);
    blg_compose(blg.blank, NULL, 0, 0, 0, 0, 0, blp_ink());
    bootlogo_dsc_set(&blg.blank_dsc, blg.blank, BLG_W, BLG_H);
}
/* Only the cells near the screen have their pictures in memory (61 KB each): the rest are a read away */
static bool blg_near(int i)
{
    lv_area_t a;
    if (blp.page && LV_ABS(i - blp.at) <= 1) return true;
    lv_obj_get_coords(blg.cell[i].box, &a);
    return a.y2 > -BLG_H && a.y1 < H + BLG_H;
}
/* One small thing a tick: a picture read back (a few ms), or the worker started on one that has none yet. The
 * large picture's own come first. */
static void blg_tick(lv_timer_t *t)
{
    (void)t;
    if (pv_shown()) return;
    if (blg.job >= 0)
    {
        int r = sl_wall_poll();
        if (!r) return;
        int i = blg.job;
        blg.job = -1;
        if (r < 0 || !blg_fill(i)) blg_set(i, NULL, BLG_BAD);
        return;
    }
    if (blg.hold) return;
    if (!lv_color_eq(blg.ground, blg_ground()))
    {
        blg.ground = blg_ground();
        blg_blank();
        for (int i = blp.lo; i < blg.n; i++)
        {
            if (blg.cell[i].state == BLG_READY) blg.cell[i].state = BLG_NEED;
            lv_obj_invalidate(blg.cell[i].img);
        }
    }
    int make = -1;
    for (int i = blp.lo; i < blg.n; i++)
    {
        bool near = blg_near(i);
        if (!near && blg.cell[i].px)
        {
            lv_image_set_src(blg.cell[i].img, &blg.blank_dsc);
            lv_image_cache_drop(&blg.cell[i].dsc);
            free(blg.cell[i].px);
            blg.cell[i].px = NULL;
            blg.cell[i].state = BLG_NEED;
        }
        if (!near || blg.cell[i].state != BLG_NEED) continue;
        if (blg_fill(i)) return;
        make = i;
        break;
    }
    if (make >= 0 && blp_wall_id(make) >= 0) { blg_wall_make(make); return; }
    if (make < 0 || blp.page || blp_orphan || !bootlogo_settled || !sl_wall_idle()) return;
    char path[MAX_PATH], f[MAX_PATH];
    mkdir(ROCKBOX_DIR "/gabagool");
    mkdir(BLG_DIR);
    blg_file(make, f, sizeof f);
    int rc = blp_path(make, path, sizeof path) ? sl_logo_thumb_start(path, f, BLG_W, BLG_H, !blp.usb) : SL_PIC_UNREADABLE;
    if (rc == SL_PIC_STARTED) blg.job = make;
    else if (rc != SL_PIC_BUSY) blg_set(make, NULL, BLG_BAD);
}
/* the small ones of pictures no longer in the folder, or changed since, go */
static void blg_prune(void)
{
    DIR *d = opendir(BLG_DIR);
    if (!d) return;
    struct dirent *e;
    char gone[8][24];
    int k = 0;
    while (k < 8 && (e = readdir(d)))
    {
        if ((blp.usb ? e->d_name[0] != 'u' : e->d_name[0] != 'o' && e->d_name[0] != 'b' && !(blp.wall && e->d_name[0] == 'w')) || strlen(e->d_name) >= sizeof gone[0]) continue;
        bool kept = false;
        for (int i = 1; i <= blp.n && !kept; i++)
        {
            char f[MAX_PATH];
            blg_file(i, f, sizeof f);
            kept = !strcmp(strrchr(f, '/') + 1, e->d_name);
        }
        if (!kept) strlcpy(gone[k++], e->d_name, sizeof gone[0]);
    }
    closedir(d);
    while (k-- > 0) { char f[MAX_PATH]; snprintf(f, sizeof f, BLG_DIR "/%s", gone[k]); remove(f); }
}
/* which one is in use, and what goes with that */
static void blg_refresh(void)
{
    if (!blg.page) return;
    for (int i = blp.lo; i < blg.n; i++) hidden_if_changed(blg.cell[i].tick, !blp_in_use(i));
    if (blg.off_sw) lv_obj_set_state(blg.off_sw, LV_STATE_CHECKED, global_settings.sloppy_off_screen != 0);
    if (blg.early) hidden_if_changed(blg.early, blp_in_use(0) || !early_there());   /* the poster is there from power-on as it is */
}
static void offlogo_switch(int v)
{
    global_settings.sloppy_off_screen = v;
    if (settings_save() != 0) toast_warn("Could not save settings");
    blg_refresh();
}
static void blg_end(void)
{
    if (blg.timer) lv_timer_delete(blg.timer);
    if (blg.job >= 0) blp_leave_job();
    if (blp.page)                        /* the large one goes too, but may go after */
    {
        lv_image_set_src(blp.side[0], NULL);
        lv_image_set_src(blp.side[1], NULL);
        if (blp.state == BLP_OPENING) lv_image_set_src(blp.img, NULL);
    }
    for (int i = blp.lo; i < blg.n; i++) { lv_image_set_src(blg.cell[i].img, NULL); free(blg.cell[i].px); }
    free(blg.blank);
    bool hold = blg.hold;
    memset(&blg, 0, sizeof blg);
    blg.job = -1;
    blg.hold = hold;
}
static void blg_deleted(lv_event_t *e) { if (lv_event_get_current_target(e) == blg.page) blg_end(); }
/* the second page, at one of them */
static void blp_open(int at)
{
    lv_obj_t *p, *body = page_new(blp.usb ? "USB mode screen" : blp.wall == 2 ? "Lock wallpaper" : blp.wall ? "Home wallpaper" : blp.off ? "Turn-off screen" : "Start picture", &p);
    header_button(p, LV_SYMBOL_EYE_OPEN, pv_logo_cb, NULL);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    if (blp.timer) lv_timer_delete(blp.timer);   /* one left from a page not yet deleted */
    if (blp.job == 2) blp_leave_job();
    blp_let_go();
    blp_forget();
    blp.page = p;
    lv_obj_t *stage = blp.stage = box(body);
    lv_obj_set_size(stage, W, BLP_H + 16);
    lv_obj_set_style_margin_left(stage, -SL_GUTTER, 0);   /* the two at the sides run off the screen's edges */
    blp_draggable(stage);
    const int sw = BLP_W * 4 / 5, sh = BLP_H * 4 / 5, gap = 20;
    for (int k = 0; k < 2; k++)          /* the ones before and after, peeking: a tap goes to them */
    {
        lv_obj_t *side = blp.side[k] = lv_image_create(stage);
        int mid = W / 2 + (k ? 1 : -1) * (BLP_W / 2 + gap + sw / 2);
        lv_obj_set_size(side, BLG_W, BLG_H);
        lv_obj_set_pos(side, mid - BLG_W / 2, 8 + BLP_H / 2 - BLG_H / 2);
        lv_image_set_scale(side, 256 * sw / BLG_W);
        lv_obj_set_style_image_opa(side, LV_OPA_40, 0);
        blp_draggable(side);
        lv_obj_set_ext_click_area(side, (sh - BLG_H) / 2);
        lv_obj_add_event_cb(side, blp_side_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(k ? 1 : -1));
    }
    blp.screen = blp_frame(stage, BLP_W, BLP_H);
    lv_obj_set_pos(blp.screen, (W - BLP_W) / 2, 8);
    blp.img = lv_image_create(blp.screen);
    lv_obj_set_style_bg_color(blp.screen, lv_color_hex(blp_ink()), 0);
    if (blp.off)
    {
        blp.off_word = text(blp.screen, "See you soon", &ss_regular_16, 0x9caa9a);   /* the goodbye's own (BYE_NOTE) */
        lv_obj_align(blp.off_word, LV_ALIGN_CENTER, 0, 24);
    }
    lv_obj_t *cap = box(body);
    lv_obj_set_size(cap, SET_INNER, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cap, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cap, SL_SP_S, 0);
    lv_obj_set_style_pad_ver(cap, SL_SP_XS, 0);
    blp_draggable(cap);
    blp.name = text(cap, "", &ss_semibold_21, C_TEXT);
    lv_obj_set_width(blp.name, SET_INNER);
    lv_label_set_long_mode(blp.name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(blp.name, LV_TEXT_ALIGN_CENTER, 0);
    if (blp.n - blp.lo >= 25) blp.count = text(cap, "", &ss_regular_18, C_SUB);   /* more dots than fit */
    else
    {
        blp.dots = box(cap);                 /* one alone says nothing */
        if (blp.n == blp.lo) lv_obj_add_flag(blp.dots, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(blp.dots, LV_SIZE_CONTENT, SL_SP_S);
        lv_obj_set_flex_flow(blp.dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_base_dir(blp.dots, LV_BASE_DIR_LTR, 0);   /* the next is to the right in every language, as the pictures are */
        lv_obj_set_style_pad_column(blp.dots, SL_SP_S, 0);
        for (int i = blp.lo; i <= blp.n; i++)
        {
            lv_obj_t *o = box(blp.dots);
            lv_obj_set_size(o, SL_SP_S, SL_SP_S);
            lv_obj_set_style_radius(o, SL_R_FULL, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        }
    }
    blp.foot = box(body);
    lv_obj_set_size(blp.foot, SET_INNER, 84);
    blp_show(at);
    blp.timer = lv_timer_create(blp_tick, 30, NULL);
    lv_obj_add_event_cb(p, blp_deleted, LV_EVENT_DELETE, NULL);
    page_push(p);
}
static void blg_cell_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i <= blp.n) blp_open(i);
}
/* opt_note, the size on one line: "480" had ended one and "x 800" begun the next */
static void blg_note(lv_obj_t *body, const char *s)
{
    char b[640], *at;
    strlcpy(b, sl_tr(s), sizeof b - 2);
    if ((at = strstr(b, "480 x 800")) != NULL)
    {
        memmove(at + 11, at + 9, strlen(at + 9) + 1);
        memcpy(at, "480\xc2\xa0x\xc2\xa0" "800", 11);
    }
    opt_note(body, b);
    if (sl_ui_rtl() && sl_tr(s) != s) lv_obj_set_style_base_dir(lv_obj_get_child(body, -1), LV_BASE_DIR_RTL, 0);   /* as text() does for a phrase */
}
static void blg_folder_note(lv_obj_t *body)
{
    char b[640];
    snprintf(b, sizeof b, sl_tr("Your own pictures go in a folder called %s at the top of the card. Put one there once, and use it for the start picture, the turn-off screen, home, the lock screen and USB mode."), PIC_SHARED);
    opt_note(body, b);
    blg_note(body, "JPG, PNG and BMP work, and GIF up to 480 x 800. Other files are not shown.");
}
static void blg_help_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p, *body = page_new("Add your own pictures", &p);
    blg_folder_note(body);
    if (blp.usb) blg_note(body, "Best is a picture exactly 480 x 800: it fills the screen. A smaller one stands in the middle.");
    else blg_note(body, "Best is a picture exactly 480 x 800, or one of the same tall shape (3 wide to 5 tall): it fills the screen. A smaller one is enlarged to the screen's width.");
    if (blp.wall)
    {
        opt_note(body, "A wallpaper is cut to fill the screen, and a bright one is made a little darker, so what is on it can be read.");
        opt_note(body, "A GIF stands still as a wallpaper.");
    }
    else if (blp.usb) opt_note(body, "A GIF stands still in USB mode.");
    else if (blp.off)
    {
        opt_note(body, "A GIF plays once, for up to 2.5 seconds, after everything is saved. A restart shows this screen too.");   /* BYE_GIF_MOST_MS */
        opt_note(body, "On a low battery the player only says so, and turns off sooner.");
    }
    else
    {
        opt_note(body, "A GIF plays when the player starts.");
        opt_note(body, "Change your picture any time. That never installs anything.");
    }
    char b[640];
    snprintf(b, sizeof b, sl_tr("Pictures in the folders from before, %s, are listed here too. They can stay where they are."), "Bootlogo, Offlogo, USBlogo");
    opt_note(body, b);
    page_push(p);
}
static void pv_wall_cb(lv_event_t *e);
static void pv_usb_cb(lv_event_t *e);
/* wall: a wallpaper's, 1 home's, 2 the lock screen's; or 3, the USB mode screen's */
static void logo_page_for(bool off, int wall)
{
    bool usb = wall == 3;
    if (usb) wall = 0;
    lv_obj_t *p, *body = page_new(usb ? "USB mode screen" : wall == 2 ? "Lock wallpaper" : wall ? "Home wallpaper" : off ? "Turn-off screen" : "Start picture", &p);
    header_button(p, LV_SYMBOL_EYE_OPEN, usb ? pv_usb_cb : wall ? pv_wall_cb : pv_logo_cb, (void *)(intptr_t)(wall == 2));
    if (blg.page) blg_end();             /* one left from a page not yet deleted */
    blp.off = off;
    blp.wall = wall;
    blp.usb = usb;
    {   /* the folder is there to be found: made, empty, the first time the page is opened without one */
        char dir[MAX_PATH];
        snprintf(dir, sizeof dir, "%s/%s", bootlogo_root, PIC_SHARED);
        DIR *d = opendir(dir);
        if (d) closedir(d);
        else if (mkdir(dir) == 0) sl_log("boot logo: made the %s folder", PIC_SHARED);
    }
    char first[MAX_PATH];
    blp_list();
    blp.lo = wall && !blp_kept();
    blg_prune();
    blg.page = p;
    if (off)
        blg.off_sw = set_switch(set_group(body, NULL), "Show a turn-off screen", "Off: the screen goes dark at once and the player turns off.",
                                global_settings.sloppy_off_screen != 0, offlogo_switch);
    else if (!wall && !usb)
    {
        struct sl_ota_status s;
        sl_ota_status(&s);
        blg.early = set_group(body, NULL);
        blg.early_sw = set_switch(blg.early, "Show my picture sooner",
                                  early_can() ? "There as soon as the screen lights up"
                                  : s.bm == SL_OTA_BM_FAILED ? "The boot menu didn't install last time. The player still has the old one."
                                  : "Needs the new boot menu: one restart, about a minute", early_on(), early_switch);
    }
    if (wall)                            /* one colour is made on its wheel, which has its own preview */
    {
        lv_obj_t *row = set_pick(set_group(body, NULL), "Color", NULL, wall_set_id(wall == 2) == WALL_COLOR, wallpaper_choice_cb,
                                 (void *)(intptr_t)(WALL_COLOR | (wall == 2 ? 64 : 0)));
        lv_obj_t *sample = box(set_pic_screen(lv_obj_get_child(row, 2), 60, 100, C_BG));
        lv_obj_set_size(sample, lv_pct(100), lv_pct(100));
        lv_obj_add_event_cb(sample, wallpaper_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)WALL_COLOR);
    }
    if (off && !global_settings.sloppy_offlogo[0] && !pic_from((const char *)global_settings.sloppy_off_from, "")[0] && global_settings.sloppy_off_screen && blp_using(first, sizeof first)) opt_note(body, "Until you choose one, the first picture in Offlogo is shown.");
    if (usb && !global_settings.sloppy_usb_from[0] && blp_using(first, sizeof first)) opt_note(body, "Until you choose one, the first picture in USBlogo is shown.");
    blg.ground = page_wash_next ? set_tint_on(page_wash_next & 0xffffff, C_BG, SET_TINT) : lv_color_hex(C_BG);
    if (page_wash_next) lv_obj_set_style_bg_color(p, blg.ground, 0);   /* as the push gives it */
    blg_blank();
    lv_obj_t *g = blg.grid = box(body);
    lv_obj_set_size(g, SET_INNER, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_base_dir(g, sl_ui_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    lv_obj_set_style_pad_column(g, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(g, SL_GUTTER - SL_SP_XS, 0);
    lv_obj_set_style_margin_top(g, SL_GUTTER, 0);
    blg.n = blp.n + 1;
    for (int i = blp.lo; i < blg.n; i++)
    {
        char b[160];
        int id = blp_wall_id(i), before = blp_wall_id(i - 1);
        if (wall && i == 1) set_header(g, "Background");
        else if (id >= WALL_CARD && before < WALL_CARD) set_header(g, "Deep space");
        if (id >= WALL_CARD + 8 && before < WALL_CARD + 8) set_header(g, "Animals");
        if (wall && i == blp.own + 1) set_header(g, "Your pictures");
        lv_obj_t *c = blg.cell[i].box = box(g);
        lv_obj_set_size(c, BLG_W, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_bottom(c, SL_SP_XS, 0);   /* some scripts reach under their line */
        press_motion(c);
        on_click(c, blg_cell_cb, (void *)(intptr_t)i);
        blg.cell[i].img = lv_image_create(c);
        lv_image_set_src(blg.cell[i].img, &blg.blank_dsc);
        lv_obj_t *why = blg.cell[i].why = text(c, LV_SYMBOL_WARNING, &sl_sym_28, 0xb8c0c8);   /* on the pictures' own dark ground, whatever the theme */
        lv_obj_align(why, LV_ALIGN_TOP_MID, 0, BLG_H / 2 - 14);
        lv_obj_add_flag(why, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *t = blg.cell[i].tick = box(c);
        lv_obj_set_size(t, 32, 32);
        lv_obj_align(t, LV_ALIGN_TOP_RIGHT, -SL_SP_S, SL_SP_S);
        lv_obj_set_style_radius(t, sl_zune() ? 0 : SL_R_FULL, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_center(text(t, LV_SYMBOL_OK, &sl_sym_18, sl_accent_ink()));
        blp_called(i, b, sizeof b);
        if (!i && !wall && !usb) strlcpy(b, "GabagoolOS", sizeof b);   /* its whole name is under the large one: too long for here */
        lv_obj_t *l = text(c, "", &ss_regular_16, C_SUB);
        lv_label_set_text(l, b);
        lv_obj_set_pos(l, 0, BLG_H + SL_SP_XS);
        lv_obj_set_width(l, BLG_W);
        if (i <= blp.own) sl_fit_now(l, BLG_W);      /* the player's own names whole at the largest text; a file's ends in dots */
        label_lines(l, 1);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if (i < 6) blg_fill(i);          /* what the page opens on, when it is kept: there as it slides in */
    }
    if (blp.more)
    {
        char b[160];
        snprintf(b, sizeof b, sl_tr("Only the first %d by name are listed here."), BLP_MAX);
        opt_note(body, b);
    }
    if (blp.n == blp.own) blg_folder_note(body);     /* no files */
    set_link(set_group(body, NULL), LV_SYMBOL_PLUS, 0x8a5cf0, "Add your own pictures", NULL, blg_help_cb, NULL);
    blg_refresh();
    blg.timer = lv_timer_create(blg_tick, 30, NULL);
    lv_obj_add_event_cb(p, blg_deleted, LV_EVENT_DELETE, NULL);
    page_push(p);
}

static void logo_page(bool off) { logo_page_for(off, 0); }
static void bootlogo_page(void) { logo_page(false); }
static void offlogo_page(void) { logo_page(true); }
static void usb_screen_page(void) { logo_page_for(false, 3); }
/* a picture an add-on just brought: opened large, the others behind it */
static void bootlogo_page_on(const char *name)
{
    page_push_quiet = npages > 0;
    bootlogo_page();
    int at = 0;                          /* the one in the shared folder, or its twin in one from before */
    for (int i = blp.n; i >= 1; i--) if (!strcmp(blp.names[i - 1], name) && (!at || blp.dir[i - 1] <= blp.dir[at - 1])) at = i;
    if (at) blp_open(at);
}
#include "sloppy_addons.inc"

/* The logo poster: the wordmark and the pool photo on deep ink, a pool-blue
 * halftone rising under them (splash/make_splash.py). Already RGB565 at
 * the screen's size, so it is copied out, never decoded or scaled. */
#include "splash/splash.inc"
static const lv_image_dsc_t splash_art_dsc = {
    .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = W, .h = H, .stride = W * 2 },
    .data = (const uint8_t *)splash_art,
    .data_size = sizeof splash_art,
};
/* The poster as a fitted picture on the card, for the boot menu: it puts up the start picture before
 * GabagoolOS runs, and with none chosen it shows this, so the screen is the same from the boot menu
 * on. Written once (768 KB), and again when it is not whole or not this build's poster: four bytes
 * after the picture, which the boot menu does not use, say which poster it is. */
#define BOOTPOSTER ROCKBOX_DIR "/gabagool/bootposter.rgb565"
static void bootposter_keep(void)
{
    const size_t size = sizeof splash_art;
    uint32_t mark = 2166136261u, had = 0;
    for (size_t i = 0; i < size / sizeof splash_art[0]; i += 61) mark = (mark ^ splash_art[i]) * 16777619u;
    int fd = open(BOOTPOSTER, O_RDONLY);
    if (fd >= 0)
    {
        bool whole = lseek(fd, 0, SEEK_END) == (off_t)(8 + size + sizeof had) && lseek(fd, (off_t)(8 + size), SEEK_SET) >= 0 &&
                     read(fd, &had, sizeof had) == (ssize_t)sizeof had && had == mark;
        close(fd);
        if (whole) return;
    }
    unsigned char hd[8] = { 'S', 'L', 'B', 'L', (unsigned char)(W & 255), (unsigned char)(W >> 8), (unsigned char)(H & 255), (unsigned char)(H >> 8) };
    mkdir(ROCKBOX_DIR "/gabagool");
    bool ok = bootlogo_put(BOOTPOSTER, hd, 8, splash_art, size, &mark, sizeof mark);
    sl_log("boot logo: the poster %s for the boot menu", ok ? "kept on the card" : "could not be written to the card");
}
static void splash_build_as(bool own)        /* your picture, in the middle; or the poster */
{
    splash = box(lv_layer_top());
    lv_obj_set_size(splash, W, H);
    lv_obj_set_style_bg_color(splash, lv_color_hex(0x10161d), 0);
    lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
    splash_word = lv_image_create(splash);
    lv_image_set_src(splash_word, own ? &bootlogo_dsc : &splash_art_dsc);
    if (own) lv_image_set_scale(splash_word, bootlogo_zoom(bootlogo_dsc.header.w, bootlogo_dsc.header.h));
    lv_obj_center(splash_word);
}
static void splash_build(void) { splash_build_as(bootlogo_load()); }

void sloppy_boot_splash(void)
{
    lcd_set_viewport(NULL);
    lv_core_init();
    if (!splash)
    {
        boot_ms0 = sl_ms();
        splash_build();
    }
    lv_refr_now(disp);
}

/* The poster's send-off over home: the photo dissolves at once so home takes taps, the wordmark stays a
 * moment longer on a band, then the pistol. Adds nothing to start time. Pieces drawn by
 * sloppy-dev/gen-boot-gun.swift; the pistol "boils" through three drawings. */
#include "sloppy_boot_gun.h"              /* the wordmark came in with sloppy_settings.inc */
#define SHOW_WX 66                          /* the wordmark's place on the poster (gen-wordmark.swift) */
#define SHOW_WY 168
#define SHOW_GK (SL_BG_SCALE / 0.75f)       /* the pistol's size against its first drawing */
#ifndef SHOW_GX
#define SHOW_GX (SHOW_WX + 340)             /* the pistol's grip, where it turns */
#define SHOW_GY (SHOW_WY + 42)
#endif
#define SHOW_SLOW 1.6f                       /* the whole send-off, slowed from the 1.45 s preview (too fast to see) */
#define SHOW_MS 2320
#define SHOW_PUFFS 5
static lv_image_dsc_t show_dsc[SL_BG_N], show_wm;
static lv_obj_t *show_word, *show_shine[4], *show_spark[4], *show_gun, *show_flash, *show_puff[SHOW_PUFFS];
static lv_timer_t *show_timer;
static uint32_t show_t0;
static const lv_image_dsc_t *show_src(int k)
{
    lv_image_dsc_t *d = &show_dsc[k];
    if (!d->data)
    {
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_ARGB8888;
        d->header.w = sl_bg_sprite[k].w;
        d->header.h = sl_bg_sprite[k].h;
        d->header.stride = sl_bg_sprite[k].w * 4;
        d->data = sl_bg_sprite[k].data;
        d->data_size = (uint32_t)sl_bg_sprite[k].w * sl_bg_sprite[k].h * 4;
    }
    return d;
}
static lv_obj_t *show_img(const lv_image_dsc_t *src)
{
    lv_obj_t *im = lv_image_create(splash);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(im, src);
    lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
    return im;
}
static lv_obj_t *show_sprite(int k)
{
    lv_obj_t *im = show_img(show_src(k));
    lv_image_set_pivot(im, sl_bg_sprite[k].px, sl_bg_sprite[k].py);
    return im;
}
/* put sprite k's pivot at (x, y), scaled (256 = drawn size) and turned (0.1 degree) */
static void show_put(lv_obj_t *im, int k, float x, float y, float sx, float sy, float rot, float opa)
{
    if (opa <= 0.01f || sx <= 0.01f || sy <= 0.01f) { lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); return; }
    if (lv_image_get_src(im) != show_src(k)) lv_image_set_src(im, show_src(k));
    lv_obj_set_pos(im, (int32_t)lroundf(x) - sl_bg_sprite[k].px, (int32_t)lroundf(y) - sl_bg_sprite[k].py);
    lv_image_set_scale_x(im, (uint32_t)(256 * sx));
    lv_image_set_scale_y(im, (uint32_t)(256 * sy));
    lv_image_set_rotation(im, (int32_t)(rot * 1800 / (float)M_PI));
    lv_obj_set_style_image_opa(im, (lv_opa_t)(255 * (opa > 1 ? 1 : opa)), 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
}
static float show_ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
/* LVGL redraws an object whenever a style is set, even to what it was:
 * set the big ones only when they change, or each frame is the whole screen */
static void show_opa(lv_obj_t *o, lv_style_prop_t prop, int v)
{
    if ((int)lv_obj_get_style_prop(o, LV_PART_MAIN, prop).num == v) return;
    lv_obj_set_local_style_prop(o, prop, (lv_style_value_t){ .num = v }, 0);
}
static void show_end(void)
{
    lv_timer_delete(show_timer);
    show_timer = NULL;
    lv_obj_delete(splash);
    splash = splash_word = NULL;
    bootlogo_free();
}
static void show_tick(lv_timer_t *tm)
{
    (void)tm;
    uint32_t ms = lv_tick_elaps(show_t0);
    if (ms >= SHOW_MS) { show_end(); return; }
    float t = ms / (1000.0f * SHOW_SLOW);
    float pw = 1 - show_ease((t - 1.15f) / 0.3f);    /* the poster and all on it, held until the pistol is done */
    if (pw > 0) show_opa(splash_word, LV_STYLE_IMAGE_OPA, (int)(255 * pw));
    else lv_obj_add_flag(splash_word, LV_OBJ_FLAG_HIDDEN);
    show_opa(show_word, LV_STYLE_IMAGE_OPA, (int)(255 * pw));
    /* the shine: a wide soft band, a brighter core and a thin one chasing it */
    static const int16_t sw[4] = { 64, 34, 14, 10 }, soff[4] = { 0, 0, 0, -30 };
    static const uint8_t sop[4] = { 80, 130, 220, 170 };
    float p = -64 + t / 0.5f * (SL_WORDMARK_W + 128);
    for (int i = 0; i < 4; i++)
    {
        lv_obj_t *b = show_shine[i];
        if (t > 0.5f) { lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN); continue; }
        int32_t x = (int32_t)p + soff[i] - 16 - sw[i] / 2;
        lv_obj_set_x(b, SHOW_WX + x);
        lv_obj_set_x(lv_obj_get_child(b, 0), -x);
        show_opa(lv_obj_get_child(b, 0), LV_STYLE_IMAGE_OPA, sop[i]);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
    /* sparkles left on the letters as it passes */
    static const int16_t spx[4] = { 52, 139, 202, 268 }, spy[4] = { -2, -12, 0, 58 }, spr[4] = { 15, 11, 17, 12 };
    static const uint16_t spat[4] = { 120, 240, 330, 430 };
    for (int i = 0; i < 4; i++)
    {
        float u = (t - spat[i] / 1000.0f) / 0.3f;
        float k = u > 0 && u < 1 ? sinf(u * (float)M_PI) * spr[i] / 17.0f : 0;
        show_put(show_spark[i], SL_BG_SPARK, SHOW_WX + spx[i], SHOW_WY + spy[i], k, k, u * 1.2f, pw);
    }
    /* the pistol: pops out with a bounce, kicks up when it fires at 0.75 s */
    float rot = 0, sx = 1, sy = 1, ft = t - 0.75f;
    if (t >= 0.45f)
    {
        float u = (t - 0.45f) / 0.22f; if (u > 1) u = 1;
        float grow = 1 - (1 - u) * (1 - u) * (1 - u), pop = 1 + 0.18f * sinf(u * (float)M_PI);
        rot = -0.35f * (1 - grow);
        if (ft >= 0)
        {
            /* e^-x by its series: expf is newer than the R1's glibc */
            float x = ft * 9, k = cosf(ft * 22) / (1 + x + x * x / 2 + x * x * x / 6); if (k < 0) k = 0;
            rot -= 0.32f * k; sx = 1 - 0.08f * k; sy = 1 + 0.08f * k;
        }
        show_put(show_gun, SL_BG_GUN0 + (int)(ms / 100) % 3, SHOW_GX, SHOW_GY, grow * pop * sx, grow * pop * sy, rot, pw);
    }
    else lv_obj_add_flag(show_gun, LV_OBJ_FLAG_HIDDEN);
    /* the flash at the muzzle, turned with the pistol */
    if (ft >= 0 && ft < 0.14f)
    {
        float fx = 57 * SHOW_GK * sx, fy = -23 * SHOW_GK * sy;
        show_put(show_flash, ft < 0.07f ? SL_BG_FLASH0 : SL_BG_FLASH1, SHOW_GX + fx * cosf(rot) - fy * sinf(rot),
                 SHOW_GY + fx * sinf(rot) + fy * cosf(rot), 1, 1, 0, pw);
    }
    else lv_obj_add_flag(show_flash, LV_OBJ_FLAG_HIDDEN);
    /* smoke: round puffs rising from the muzzle, drifting back over the letters */
    for (int n = 0; n < SHOW_PUFFS; n++)
    {
        float st = t - 0.8f - n * 0.09f;
        float r = 5 + st * 20, fade = 1 - st / 0.7f;
        if (st < 0 || fade <= 0) { lv_obj_add_flag(show_puff[n], LV_OBJ_FLAG_HIDDEN); continue; }
        show_put(show_puff[n], SL_BG_PUFF0 + (n + (int)(ms / 100)) % 2,
                 SHOW_GX + 44 * SHOW_GK - st * 34 + sinf(st * 6 + n * 1.7f) * 6, SHOW_GY - 31 * SHOW_GK - st * 62, r / 20, r / 20, 0, pw * fade);
    }
}
static void show_start(void)
{
    if (!show_wm.data)
    {
        show_wm.header.magic = LV_IMAGE_HEADER_MAGIC;
        show_wm.header.cf = LV_COLOR_FORMAT_RGB565A8;
        show_wm.header.w = SL_WORDMARK_W;
        show_wm.header.h = SL_WORDMARK_H;
        show_wm.header.stride = SL_WORDMARK_W * 2;
        show_wm.data = sl_wordmark_px;
        show_wm.data_size = sizeof sl_wordmark_px;
    }
    lv_obj_set_style_bg_opa(splash, LV_OPA_TRANSP, 0);      /* the photo covers the screen */
    show_word = show_img(&show_wm);
    lv_obj_set_pos(show_word, SHOW_WX, SHOW_WY);
    lv_obj_remove_flag(show_word, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 4; i++)                              /* the shine: the word in white, seen through a slit */
    {
        static const int16_t sw[4] = { 64, 34, 14, 10 };
        lv_obj_t *b = show_shine[i] = box(splash);
        lv_obj_set_pos(b, SHOW_WX, SHOW_WY);
        lv_obj_set_size(b, sw[i], SL_WORDMARK_H);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *im = lv_image_create(b);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(im, &show_wm);
        lv_obj_set_style_image_recolor(im, lv_color_hex(0xfffef4), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    }
    for (int i = 0; i < 4; i++) show_spark[i] = show_sprite(SL_BG_SPARK);
    for (int i = 0; i < SHOW_PUFFS; i++) show_puff[i] = show_sprite(SL_BG_PUFF0);
    show_gun = show_sprite(SL_BG_GUN0);
    show_flash = show_sprite(SL_BG_FLASH0);
    show_t0 = lv_tick_get();
    show_timer = lv_timer_create(show_tick, 15, NULL);
    show_tick(show_timer);
}
static void splash_gone(lv_anim_t *a) { lv_obj_delete(a->var); bootlogo_free(); }
static void splash_lift(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
/* Off it goes as the home screen rushes in: the word lifts away while the
 * backdrop dissolves. */
/* your own picture has the screen to itself until it goes; the poster's send-off wants the bar over it, as ever */
static void splash_in_front(void) { if (splash && bootlogo_px) lv_obj_move_foreground(splash); }
static void splash_fade_go(void);
/* The GIF has played since the screen lit up, by a process of its own (start-picture.h). Home is ready: it
 * plays to the end of its pass, SP_GIF_FINISH_MS at most, and home takes over from the frame it ended on. */
#if defined(HIBY_R1) && !defined(SIMULATOR)
static void start_gif_finish(void) { sp_player_finish(); }
static uint16_t *start_gif_last(int *w, int *h) { return sp_player_last(w, h); }
#elif !defined(SL_START_GIF_TEST)       /* the harness has its own four */
static bool lcd_start_held(void) { return false; }
static void lcd_start_take(void) { }
static void start_gif_finish(void) { }
static uint16_t *start_gif_last(int *w, int *h) { (void)w; (void)h; return NULL; }
#endif
/* the GIF has played: said in the log, and off it goes */
static void start_gif_over(void);
static void splash_gif_done(void)
{
    if (lcd_start_held()) { start_gif_over(); return; }
    if (splash_gif.t0 && !pv_shown())
        sl_log("boot: the start picture (a GIF) played %d frames in %lu ms (%lu of them reading it), %d whole passes, then home",
               splash_gif.shown, (unsigned long)(sl_ms() - splash_gif.t0), (unsigned long)splash_gif.decode_ms, splash_gif.passes);
    splash_gif_stop();
    splash_fade_go();
}
static uint32_t start_gif_t0;
static void start_gif_over(void)
{
    int w = 0, h = 0;
    lcd_start_take();
    uint16_t *last = start_gif_last(&w, &h);
    sl_log("boot: the start picture (a GIF) moved from the first moment; home came %lu ms after it was ready%s",
           (unsigned long)(sl_ms() - start_gif_t0), last ? "" : ", its last frame not known");
    if (last && bootlogo_px && w == (int)bootlogo_dsc.header.w && h == (int)bootlogo_dsc.header.h)
    {
        memcpy(bootlogo_px, last, (size_t)w * h * 2);
        lv_image_cache_drop(&bootlogo_dsc);
    }
    free(last);
    splash_gif_stop();
    lv_obj_invalidate(lv_layer_top());
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
    splash_fade_go();
}
static void start_gif_tick(lv_timer_t *t)
{
    (void)t;
    if (!lcd_start_held() || sl_ms() - start_gif_t0 >= SP_GIF_FINISH_MS + 100) start_gif_over();
}
static void start_gif_tap(lv_event_t *e) { (void)e; if (splash_gif.play) start_gif_over(); }
static void splash_gif_tap(lv_event_t *e) { (void)e; if (splash_gif.play) splash_gif_done(); }
static void splash_gif_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t now = sl_ms();
    if (!splash || !bootlogo_px || !splash_gif.g) { splash_gif_done(); return; }
    if (!splash_gif.t0) { splash_gif.t0 = now ? now : 1; splash_gif.due = now; }   /* the main loop runs: from here on it is smooth */
    if (now - splash_gif.t0 >= SPLASH_GIF_MOST_MS) { splash_gif_done(); return; }
    if ((int32_t)(now - splash_gif.due) < 0) return;
    if (!splash_gif_frame(now)) { splash_gif_done(); return; }
    lv_image_cache_drop(&bootlogo_dsc);
    lv_obj_invalidate(splash_word);
    splash_gif.shown++;
}
static void splash_fade_out(void)
{
    if (!splash || show_timer || splash_gif.play) return;
    if (!pv_shown()) sl_log("boot: the start picture was %s", bootlogo_drew);
    if (lcd_start_held())
    {
        start_gif_t0 = sl_ms();
        start_gif_finish();
        splash_in_front();
        lv_obj_add_flag(splash, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(splash, start_gif_tap, LV_EVENT_CLICKED, NULL);
        splash_gif.play = lv_timer_create(start_gif_tick, 10, NULL);
        return;
    }
    if (splash_gif.on && bootlogo_px && !sl_quiet_start && splash_gif_open())
    {
        splash_gif.t0 = splash_gif.decode_ms = 0;
        splash_gif.shown = splash_gif.passes = 0;
        splash_gif.under = lv_screen_active();
        lv_obj_add_flag(splash_gif.under, LV_OBJ_FLAG_HIDDEN);
        splash_in_front();
        lv_obj_add_flag(splash, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(splash, splash_gif_tap, LV_EVENT_CLICKED, NULL);
        splash_gif.play = lv_timer_create(splash_gif_tick, 5, NULL);
        return;
    }
    splash_gif_stop();
    splash_fade_go();
}
static void splash_fade_go(void)
{
    if (!splash || show_timer) return;
    if (lv_image_get_src(splash_word) == &splash_art_dsc) { show_start(); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, splash_word);
    /* a picture smaller than the screen lifts away; the poster only fades */
    lv_anim_set_values(&a, 0, lv_image_get_src(splash_word) == &splash_art_dsc ? 0 : -26);
    lv_anim_set_duration(&a, SL_T_SLOW);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, splash_lift);
    lv_anim_start(&a);
    lv_anim_init(&a);
    lv_anim_set_var(&a, splash);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, SL_T_SLOW);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, splash_opa);
    lv_anim_set_completed_cb(&a, splash_gone);
    lv_anim_start(&a);
    splash = splash_word = NULL;
}

/* The goodbye screen: the logo's own lettering on black with a word under it, and one shine that crosses the
 * letters. Rockbox's clean_shutdown() keeps it up while it saves; the shine comes once all is saved (or while the
 * shutdown chime sounds, which is waited for anyway), so nothing on the card ever waits for it. */
static lv_obj_t *bye, *bye_logo, *bye_note;
static uint16_t *bye_px;                 /* the lettering as shown; NULL: no memory for it, Settings' own stands in */
static bool bye_saving, bye_shone;       /* clean_shutdown() has begun; the shine is over, once a goodbye */
enum { BYE_OFF, BYE_LOW, BYE_EMPTY, BYE_RESTART };
#define BYE_SAGE   0xc8dcc4
#define BYE_YELLOW 0xdcd76e
#define BYE_NOTE   0x9caa9a
#define BYE_SHINE_MS 520
#define BYE_BAND 46                      /* half the shine's width; it leans as a slash does */
#define BYE_LEAN(y_) ((SL_TAG_H - (y_)) * 2 / 5)
static void bye_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
/* columns x0 to x1 of the lettering, with the shine's middle at mid (at the foot of the letters) */
static void tag_paint(uint16_t *px, int x0, int x1, int mid)
{
    x0 = LV_MAX(x0, 0);
    x1 = LV_MIN(x1, SL_TAG_W - 1);
    for (int y = 0; y < SL_TAG_H; y++)
        for (int x = x0; x <= x1; x++)
        {
            unsigned a = sl_tag_a[y * SL_TAG_W + x];
            uint32_t c = x < SL_TAG_SPLIT ? BYE_SAGE : BYE_YELLOW;
            unsigned r = c >> 16, g = c >> 8 & 0xff, b = c & 0xff;
            int d = LV_ABS(x - mid - BYE_LEAN(y));
            if (d < BYE_BAND)            /* to white, soft at both sides */
            {
                unsigned k = (unsigned)(BYE_BAND - d) * 256 / BYE_BAND;
                k = k * k / 256 * (768 - 2 * k) / 256;
                r += (255 - r) * k / 256; g += (255 - g) * k / 256; b += (255 - b) * k / 256;
            }
            px[y * SL_TAG_W + x] = (uint16_t)((r * a / 255 >> 3) << 11 | (g * a / 255 >> 2) << 5 | b * a / 255 >> 3);
        }
}
static void bye_paint(int x0, int x1, int mid) { tag_paint(bye_px, x0, x1, mid); }
/* the shine ms after it began: only the columns it left and those it is on are painted and shown */
static void bye_shine_at(uint32_t ms)
{
    static int was;
    const int from = -BYE_BAND - BYE_LEAN(0), to = SL_TAG_W + BYE_BAND;
    if (!bye_px || !bye_logo) return;
    if (ms > BYE_SHINE_MS) ms = BYE_SHINE_MS;
    if (!ms) was = from;
    int mid = from + (int)((to - from) * (int32_t)ms / BYE_SHINE_MS);
    int x0 = LV_MIN(was, mid) - BYE_BAND, x1 = LV_MAX(was, mid) + BYE_BAND + BYE_LEAN(0);
    bye_paint(x0, x1, mid);
    was = mid;
    lv_area_t a;
    lv_obj_get_coords(bye_logo, &a);
    lv_area_t p = { a.x1 + LV_MAX(x0, 0), a.y1, a.x1 + LV_MIN(x1, SL_TAG_W - 1), a.y2 };
    if (p.x2 >= p.x1) lv_obj_invalidate_area(bye_logo, &p);
}
/* Settings > Customization > Turn-off screen: the goodbye above, your own picture, or none (the screen dark at
 * once). A battery that is low or empty always has the goodbye's words, whatever was chosen. */
enum { BYE_TAG, BYE_PICTURE, BYE_NONE };
#define BYE_STILL_MS    900              /* a picture's least time on the screen */
#define BYE_GIF_MOST_MS 2500             /* a GIF's most, once through */
static int bye_kind;
static struct
{
    uint16_t *px;
    lv_image_dsc_t dsc;
    lv_obj_t *img;
    struct sl_gif *g;                    /* open while there are frames to come */
    int fd, delay;                       /* the first frame's */
    uint32_t t0;                         /* when it came up */
} byo;
static void byo_close(void)
{
    if (byo.g) close(byo.fd);
    free(byo.g);
    byo.g = NULL;
}
static void byo_free(void)
{
    byo_close();
    if (byo.img) lv_image_set_src(byo.img, NULL);
    free(byo.px);
    byo.px = NULL;
}
/* a GIF open at its first frame */
static bool byo_gif(const char *path, int *w, int *h)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    if (!(byo.g = malloc(sizeof *byo.g))) { close(fd); return false; }
    byo.fd = fd;
    if (sl_gif_open(byo.g, fd) != 0 || byo.g->w > W || byo.g->h > H ||
        (byo.px = calloc((size_t)byo.g->w * byo.g->h, 2)) == NULL || (byo.delay = sl_gif_next(byo.g, byo.px)) < 0)
    {
        byo_free();
        return false;
    }
    *w = byo.g->w;
    *h = byo.g->h;
    return true;
}
/* your picture into memory; false (and the goodbye comes) when there is none, or it can't be read */
static bool byo_load(void)
{
    char path[MAX_PATH], stamp[MAX_PATH + 64];
    bool gif = false;
    int w = 0, h = 0;
    if (byo.px) return true;
    if (!offlogo_source(path, sizeof path, stamp, sizeof stamp)) return false;
    if (bootlogo_kind(strrchr(path, '/') + 1, &gif) && gif) { if (!byo_gif(path, &w, &h)) return false; }
    else if (!logo_stamp_is(OFFLOGO_STAMP, stamp) || !(byo.px = bootlogo_read(OFFLOGO_CACHE, &w, &h))) return false;
    bootlogo_dsc_set(&byo.dsc, byo.px, w, h);
    return true;
}
static int bye_as = -1;                  /* a preview's: this kind, whatever was chosen */
static int bye_pick(int why)
{
    if (bye_as >= 0) return bye_kind = bye_as;
    return bye_kind = why == BYE_LOW || why == BYE_EMPTY ? BYE_TAG : !global_settings.sloppy_off_screen ? BYE_NONE : byo_load() ? BYE_PICTURE : BYE_TAG;
}
/* The GIF's frame that is due, frames whose time has passed read and passed over while that is quick; false:
 * that was all of it */
static bool byo_step(uint32_t *due)
{
    uint32_t f0 = sl_ms();
    bool more = true;
    if ((int32_t)(f0 - *due) < 0) return true;
    do
    {
        int ms = sl_gif_next(byo.g, byo.px);
        if (ms < 0) { more = false; break; }
        *due += (uint32_t)ms;
    } while ((int32_t)(sl_ms() - *due) >= 0 && sl_ms() - f0 < SPLASH_GIF_DECODE_MS);
    if ((int32_t)(sl_ms() - *due) >= 0) *due = sl_ms();
    lv_image_cache_drop(&byo.dsc);
    lv_obj_invalidate(byo.img);
    return more;
}
/* A picture's end, with all saved: a GIF once through; one that stands still stays its least time. */
static void byo_play(void)
{
    uint32_t t0 = sl_ms(), due = t0 + (uint32_t)byo.delay;
    bool more = byo.g != NULL && byo.g->frames > 0;
    while (more && sl_ms() - t0 < BYE_GIF_MOST_MS)
    {
        if ((int32_t)(sl_ms() - due) < 0) { sleep(1); continue; }
        more = byo_step(&due);
        lv_refr_now(disp);
    }
    byo_close();                         /* the card can be let go */
    while (sl_ms() - byo.t0 < BYE_STILL_MS) sleep(1);
}
/* the whole shine, nothing else of ours running: all is saved by now */
static void bye_shine(void)
{
    if (bye_shone || bye_kind == BYE_NONE || (bye_kind == BYE_TAG && !bye_px)) return;
    bye_shone = true;
    if (bye_kind == BYE_PICTURE) { byo_play(); return; }
    uint32_t t0 = sl_ms(), ms;
    bye_shine_at(0);
    do
    {
        ms = sl_ms() - t0;
        bye_shine_at(ms);
        lv_refr_now(disp);
        sleep(1);
    } while (ms < BYE_SHINE_MS);
}
static void bye_show(int why, bool animate)
{
    static const char *const notes[] = { "See you soon", "Battery low", "Battery empty", "Restarting" };
    if (!bye)
    {
        static lv_image_dsc_t im;
        cf_close();                         /* the logo is portrait */
        bye = box(lv_layer_top());
        lv_obj_set_size(bye, W, H);
        lv_obj_set_style_bg_color(bye, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(bye, LV_OPA_COVER, 0);
        lv_obj_add_flag(bye, LV_OBJ_FLAG_CLICKABLE);   /* nothing below takes a touch */
        lv_obj_remove_flag(bye, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t *mid = box(bye);
        lv_obj_set_size(mid, W, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(mid, 26, 0);
        lv_obj_center(mid);
        bye_px = malloc(SL_TAG_W * SL_TAG_H * sizeof *bye_px);
        if (bye_px)
        {
            im.header.magic = LV_IMAGE_HEADER_MAGIC;
            im.header.cf = LV_COLOR_FORMAT_RGB565;
            im.header.w = SL_TAG_W;
            im.header.h = SL_TAG_H;
            im.header.stride = SL_TAG_W * 2;
            im.data = (const uint8_t *)bye_px;
            im.data_size = SL_TAG_W * SL_TAG_H * 2;
            bye_logo = lv_image_create(mid);
            lv_image_set_src(bye_logo, &im);
        }
        else bye_logo = poster_wordmark(mid);
        bye_note = text(mid, notes[0], &ss_regular_23, BYE_NOTE);
        byo.img = lv_image_create(bye);
        lv_obj_set_width(bye_note, W - 2 * SL_INSET);
        lv_label_set_long_mode(bye_note, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(bye_note, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (why < 0 || why >= (int)ARRAYLEN(notes)) why = 0;
    if (!bye_saving && !bye_shone && bye_px) bye_paint(0, SL_TAG_W - 1, -SL_TAG_W);
    lv_obj_set_style_text_font(bye_note, &ss_regular_23, 0);
    lv_obj_set_style_base_dir(bye_note, sl_ui_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_AUTO, 0);
    lv_label_set_text(bye_note, sl_tr(notes[why]));
    lv_obj_set_style_text_color(bye_note, lv_color_hex(why == BYE_LOW || why == BYE_EMPTY ? BYE_YELLOW : BYE_NOTE), 0);
    bye_pick(why);
    hidden_if_changed(lv_obj_get_parent(bye_logo), bye_kind != BYE_TAG);
    hidden_if_changed(byo.img, bye_kind != BYE_PICTURE);
    if (bye_kind == BYE_PICTURE && lv_image_get_src(byo.img) != &byo.dsc)
    {
        lv_image_set_src(byo.img, &byo.dsc);
        lv_image_set_scale(byo.img, bootlogo_zoom(byo.dsc.header.w, byo.dsc.header.h));
        lv_obj_center(byo.img);
        byo.t0 = sl_ms();
    }
    lv_obj_remove_flag(bye, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(bye, -1);
    lv_anim_delete(bye_logo, NULL);
    lv_anim_delete(bye_note, NULL);
    bye_opa(bye_logo, LV_OPA_COVER);
    bye_opa(bye_note, LV_OPA_COVER);
    if (!animate || bye_kind != BYE_TAG) return;
    /* half there in its first frame: never a black screen between the power sheet and this */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_values(&a, LV_OPA_50, LV_OPA_COVER);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, bye_opa);
    lv_anim_set_var(&a, bye_logo);
    lv_anim_start(&a);
    lv_anim_set_var(&a, bye_note);
    lv_anim_start(&a);
    bye_opa(bye_logo, LV_OPA_50);
    bye_opa(bye_note, LV_OPA_50);
}
/* Light a dark or locked screen for it: shutting down, nothing else wants
 * the panel. The panel is enabled before drawing, as on wake. */
static void bye_light(void)
{
    sl_power_restore_display();
#ifdef HAVE_LCD_ENABLE
    lcd_enable(true);
#endif
}
/* the screen lit for what is to be shown, or dark once the last page is off it */
static void bye_up(int why, bool animate)
{
    pv_close();
    lcd_start_take();                    /* a start picture still moving would keep this from the screen */
    if (bye_pick(why) != BYE_NONE) bye_light();
    bye_show(why, animate);
    if (bye_kind != BYE_NONE) return;
    lcd_set_viewport(NULL);
    lv_refr_now(disp);
    backlight_off();
}
/* Power off from GabagoolOS: the goodbye comes in; with the chime on, its shine crosses while that sounds */
static void bye_play(bool chime)
{
    bye_shone = bye_saving = false;
    bye_up(BYE_OFF, true);
    uint32_t t0 = sl_ms(), ms;
    if (bye_kind != BYE_TAG)             /* only the chime is waited for: a picture plays when all is saved */
    {
        lcd_set_viewport(NULL);
        lv_refr_now(disp);
        while (chime && sl_ms() - t0 < 700) sleep(1);
        return;
    }
    if (chime) { bye_shone = true; bye_shine_at(0); }
    while ((ms = sl_ms() - t0) < (chime ? 700u : 190u))
    {
        if (chime && ms > 180) bye_shine_at(ms - 180);
        lv_timer_handler();
        sleep(1);
    }
    if (chime) bye_shine_at(BYE_SHINE_MS);   /* gone from the letters, however slow the frames were */
}
/* A restart asked for: the same, up while things are saved, its shine the last thing before the reboot */
static void bye_restart(void)
{
    bye_shone = bye_saving = false;
    bye_up(BYE_RESTART, false);
    lcd_set_viewport(NULL);
    lv_refr_now(disp);
}
bool sloppy_boot_changed(void)
{
    if (!sl_power_running) return false;    /* classic Rockbox owns the screen: it asks */
    boot_changed = true;
    return true;
}
static uint32_t bat_empty_ms;           /* the battery-empty countdown's start; 0 none */
bool sloppy_shutdown_screen(int why)
{
    if (!sl_power_running) return false;    /* classic Rockbox owns the screen */
    if (why != 2 && bat_empty_ms) why = 2;   /* the countdown said empty: no change of words at the end */
    if (why == BYE_OFF && bye_saving && bat_empty_ms == 0)   /* asked again: everything is saved */
    {
        bye_shine();
        return true;
    }
    dl_repeat_back();                       /* a phone's song had Repeat off: the settings are saved after this */
    bye_up(why, false);
    bye_saving = true;
    lcd_set_viewport(NULL);
    lv_refr_now(disp);
    if (why != 2) start_copy_leave();   /* not on an empty battery */
    /* the log's file let go, so the card can be unmounted before the power
     * goes (usb_card_park): switched off mounted, it was left dirty */
#if SL_APPS
    xa_hold();                          /* its files closed, and no failure of its own */
#endif
    sl_log("power: off, the card let go");
    sl_log_hold(true);
    return true;
}
static void bye_away(void)
{
    if (bye) lv_obj_add_flag(bye, LV_OBJ_FLAG_HIDDEN);
    byo_free();
    bye_saving = bye_shone = false;
}
/* its lettering's memory back: a real one makes it again */
static void bye_forget(void)
{
    if (!bye) return;
    if (bye_px) lv_image_cache_drop(lv_image_get_src(bye_logo));
    lv_obj_delete(bye);
    bye = bye_logo = bye_note = byo.img = NULL;
    free(bye_px);
    bye_px = NULL;
}
/* clean_shutdown() gave up (the database was busy): carry on */
static void bye_cancel(void)
{
    if (bye && bye_kind == BYE_NONE && !lv_obj_has_flag(bye, LV_OBJ_FLAG_HIDDEN)) bye_light();
    bye_away();
    sl_log_hold(false);                 /* the log again: the player goes on */
}
#include "sloppy_preview.inc"

static void log_boot_times(void)
{
    sl_log("boot: GabagoolOS splash at %lu.%03lus after the device powered on", (unsigned long)boot_ms0 / 1000, (unsigned long)boot_ms0 % 1000);
    uint32_t prev = boot_ms0;
    for (int i = 0; i < n_marks; i++)
    {
        sl_log("boot: %-10s +%lums", marks[i].name, (unsigned long)(marks[i].ms - prev));
        prev = marks[i].ms;
    }
    sl_log("boot: home screen %lums after the splash", (unsigned long)(sl_ms() - boot_ms0));
    sl_torture_boot();
}

#if defined(HIBY_R1) && !defined(SIMULATOR)
#include <sys/statvfs.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include "flash-run.h"
/* This build's copy on the flash, for the next start to run from: made
 * once, while nothing plays (it reads and writes 13 MB), on a thread that
 * only takes what the music and the screen leave. */
static volatile int flash_copy_going;
static volatile bool flash_copy_made;     /* this start made it: flash_move may go to it */
static void *flash_copy_thread(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 19);
    uint32_t t0 = sl_ms();
    int why = flash_run_copy(FLASH_RUN_SRC, FLASH_RUN_DIR);
    if (!why) sl_log("start: the flash copy of this build is made (%lu ms): the next start runs from it", (unsigned long)(sl_ms() - t0));
    else if (why == 4)
    {
        /* the stock player's room would be gone: say what fills the flash, for the report (-x: not the card, mounted under it) */
        char line[160], all[400] = "";
        FILE *fp = popen("du -xsk /usr/data/* 2>/dev/null | sort -rn | head -5", "r");
        while (fp && fgets(line, sizeof line, fp))
        {
            line[strcspn(line, "\n")] = '\0';
            for (char *c = line; *c; c++) if (*c == '\t') *c = ' ';
            if (strlen(all) + strlen(line) + 3 < sizeof all) { if (all[0]) strcat(all, "; "); strcat(all, line); }
        }
        if (fp) pclose(fp);
        sl_log("start: no flash copy made: too little room on the flash once it's written (KiB: %s)", all[0] ? all : "not read");
    }
    else sl_log("start: no flash copy made (%d)", why);
    flash_copy_made = !why;
    flash_copy_going = 2;
    return NULL;
}
/* Cable wake (firmware/target/hosted/hiby/r1/cable_wake): the stock system masks the charger interrupt
 * and HiBy's USB-C driver makes the port a source while asleep. Loaded once start settles; an empty
 * .rockbox/gabagool/no-cable-wake leaves it out. A restart undoes it. */
#define CABLE_WAKE_KO "/data/mnt/sd_0/.rockbox/cable_wake.ko"
/* on a thread of its own: the insmod held the screen 100 ms (an R1, 19 Dec) */
static void *cable_wake_thread(void *arg)
{
    (void)arg;
    int r = system("insmod " CABLE_WAKE_KO " pmu_int_gpio=PB23 i2c_bus_num=0 tcs1421_cfg0_gpio=PA09 tcs1421_cfg1_gpio=PB24");
    sl_log("cable wake: %s (%d)", r == 0 && !access("/sys/module/cable_wake", F_OK) ? "loaded" : "load failed", r);
    return NULL;
}
static void cable_wake_tick(lv_timer_t *t)
{
    (void)t;
    if (!access("/sys/module/cable_wake", F_OK)) { sl_log("cable wake: already loaded"); return; }
    if (!access("/data/mnt/sd_0/.rockbox/gabagool/no-cable-wake", F_OK)) { sl_log("cable wake: left out (no-cable-wake)"); return; }
    if (access(CABLE_WAKE_KO, R_OK)) { sl_log("cable wake: no module on the card"); return; }
    pthread_attr_t attr;
    pthread_t th;
    if (pthread_attr_init(&attr)) return;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, cable_wake_thread, NULL)) cable_wake_thread(NULL);
    pthread_attr_destroy(&attr);
}
static void flash_copy_tick(lv_timer_t *t)
{
    if (flash_copy_going || flash_run_state() != FLASH_RUN_NO_COPY) { if (flash_copy_going != 1) lv_timer_delete(t); return; }
    int st = audio_status();
    if ((st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE)) return;      /* later, when it is quiet */
    pthread_attr_t attr;
    pthread_t th;
    if (pthread_attr_init(&attr)) return;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    flash_copy_going = 1;
    if (pthread_create(&th, &attr, flash_copy_thread, NULL)) flash_copy_going = 0;
    pthread_attr_destroy(&attr);
}
/* Where the player runs from and what internal storage has: the boot menu copies the player (13 MB) to
 * /tmp, RAM never given back (Shmem, a quarter of 57 MB). Logged to judge running from flash instead. */
static void log_start_facts(void)
{
    char line[256];
    flash_run_ok(FLASH_RUN_SRC, FLASH_RUN_DIR);            /* the screen is up: a start from the flash worked */
    sl_log("start: the player runs %s", flash_run_says());
    extern struct sl_cardmove { int moved, replaced, dropped, left; } sl_cardmove_done;   /* main.c */
    if (sl_cardmove_done.moved || sl_cardmove_done.dropped || sl_cardmove_done.left)
        sl_log("start: .rockbox/sloppy moved to .rockbox/gabagool: %d moved or joined, %d newer copies in place, %d older ones kept aside or the same, %d left behind",
               sl_cardmove_done.moved, sl_cardmove_done.replaced, sl_cardmove_done.dropped, sl_cardmove_done.left);
    extern struct sl_savebackup { int files, skipped, why; long bytes; char name[64], first_skipped[64]; } sl_savebackup_done;   /* main.c */
    if (sl_savebackup_done.why == 0)
        sl_log("start: the saves from before this build are copied to .gabagool-backups/%s (%d files, %ld KiB%s%s)",
               sl_savebackup_done.name, sl_savebackup_done.files, sl_savebackup_done.bytes / 1024,
               sl_savebackup_done.skipped ? "; too big to copy: " : "", sl_savebackup_done.skipped ? sl_savebackup_done.first_skipped : "");
    if (sl_savebackup_done.skipped > 1)
        sl_log("start: and %d more files too big to copy", sl_savebackup_done.skipped - 1);
    else if (sl_savebackup_done.why > 2)
        sl_log("start: no copy of the saves made for this build (%d)", sl_savebackup_done.why);
    extern bool sl_keyfiles_done;                          /* main.c */
    if (!sl_keyfiles_done) sl_log("start: a sign-in is still in a copy of the saves; the next start tries again");
    if (flash_run_state() == FLASH_RUN_NO_COPY) lv_timer_create(flash_copy_tick, 30000, NULL);
    lv_timer_set_repeat_count(lv_timer_create(cable_wake_tick, 4000, NULL), 1);
    static const char *const at[] = { "/usr/data", "/tmp", "/" };
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++)
    {
        struct statvfs v;
        if (statvfs(at[i], &v)) { sl_log("start: %s: %s", at[i], strerror(errno)); continue; }
        sl_log("start: %s holds %lu KiB, %lu free%s%s", at[i], (unsigned long)((unsigned long long)v.f_blocks * v.f_frsize / 1024),
               (unsigned long)((unsigned long long)v.f_bavail * v.f_frsize / 1024),
               v.f_flag & ST_RDONLY ? ", read only" : "", v.f_flag & ST_NOEXEC ? ", no programs run from it" : "");
    }
    FILE *fp = fopen("/proc/mounts", "r");
    for (int shown = 0; fp && shown < 8 && fgets(line, sizeof line, fp); )
    {
        char dev[64], dir[64], type[24], opts[96];
        if (sscanf(line, "%63s %63s %23s %95s", dev, dir, type, opts) != 4) continue;
        if (strcmp(dir, "/") && strcmp(dir, "/tmp") && strncmp(dir, "/usr/data", 9) && strcmp(dir, "/data") && strcmp(dir, "/dev/shm")) continue;
        if (strstr(dir, "/mnt/")) continue;                /* the card: known */
        sl_log("start: mount %s on %s, %s (%s)", dev, dir, type, opts);
        shown++;
    }
    if (fp) fclose(fp);
    fp = fopen("/proc/meminfo", "r");
    long avail = -1, shm = -1;
    while (fp && fgets(line, sizeof line, fp))
        if (sscanf(line, "MemAvailable: %ld", &avail) != 1) sscanf(line, "Shmem: %ld", &shm);
    if (fp) fclose(fp);
    sl_log("start: %ld KiB of memory available, %ld held in /tmp and shared memory; at load about %ld KiB by Linux's guess", avail, shm, boot_room_kib);
    /* Can the R1 play out through USB-C to a DAC? That needs the kernel's
     * USB host side and its USB audio driver: what this one has, once a
     * start. */
    {
        static const char *const look[] = { "/sys/class/udc", "/sys/class/usb_role", "/sys/bus/usb/drivers/snd-usb-audio",
                                            "/sys/module/snd_usb_audio", "/proc/asound/cards", "/sys/bus/usb/devices/usb1" };
        char b[200]; int n = 0;
        b[0] = '\0';
        for (unsigned i = 0; i < sizeof look / sizeof look[0]; i++)
            n += snprintf(b + n, sizeof b - n > 0 ? sizeof b - n : 0, "%s%s %s", n ? "," : "", strrchr(look[i], '/') + 1,
                          access(look[i], F_OK) ? "no" : "yes");
        sl_log("start: USB: %s", b);
        fp = fopen("/proc/asound/cards", "r");
        for (int k = 0; fp && k < 6 && fgets(line, sizeof line, fp); k++)
        { line[strcspn(line, "\n")] = '\0'; if (line[0]) sl_log("start: sound card %s", line); }
        if (fp) fclose(fp);
    }
}
#elif defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
static void log_start_facts(void)
{
    extern struct sl_cardmove { int moved, replaced, dropped, left; } sl_cardmove_done;   /* main.c */
    if (sl_cardmove_done.moved || sl_cardmove_done.dropped || sl_cardmove_done.left)
        sl_log("start: .gabagoolos-m6/sloppy moved to .gabagoolos-m6/gabagool: %d moved, %d newer copies kept, %d older dropped, %d left behind",
               sl_cardmove_done.moved, sl_cardmove_done.replaced, sl_cardmove_done.dropped, sl_cardmove_done.left);
}
#else
static void log_start_facts(void) {}
#endif

#include "sloppy_charge.inc"
#include "sloppy_santa.inc"

/* Charger and battery sounds from the status tick; the first look only learns the charger state.
 * Low battery sounds at 15 % and 5 %, re-arming at 20 % or charging so a wavering reading stays quiet. */
static void car_power(bool charging, bool first);
static void power_sounds(int level, bool charging)
{
    static int known = -1;              /* charging, as last seen */
    static int warned = 100;            /* the lowest level announced */
    if (known != (int)charging) car_power(charging, known < 0);   /* car mode: the car's power came or went */
    if (known >= 0 && charging != known)
    {
        sfx_play(charging ? SFX_SYS_CHARGE : SFX_SYS_UNPLUG);
        if (charging) sl_power_cable_wake();   /* lit first, so the bubble rises on a screen that shows it */
        if (charging) charge_bubble_show(level);
        else charge_bubble_unplugged();
    }
    known = charging;
    if (level < 0) return;              /* not measured yet */
    if (charging || level >= 20) { warned = 100; return; }
    int at = level <= 5 ? 5 : level <= 15 ? 15 : 100;
    if (at >= warned) return;
    warned = at;
    char b[32];
    snprintf(b, sizeof b, "Battery low: %d%%", level);
    notify_ex(NS_SYSTEM, NOTE_WARN, 0, NA_NONE, "battery", b);   /* the words for those who can't hear it */
    sfx_play(SFX_SYS_BATT_LOW);         /* and it outranks the toast's chime */
}

#include "sloppy_dbupdate.inc"

static void sl_perf_memory(const char *where)
{
    unsigned slots = 0;
    unsigned long peak_kb;
    unsigned long rss_kb = sl_perf_rss_kb(&peak_kb);
    for (int i = 0; i < CF_SLOTS; i++)
        if (cf.art[i].px) slots++;
    sl_log("memory %s: rss %lu KiB, peak %lu KiB, LVGL images %lu KiB, cover %u/%d (%lu KiB), "
           "glass %lu KiB, sharp %lu KiB, symbols %lu KiB", where, rss_kb, peak_kb,
           (unsigned long)(lv_image_cache_get_used_size() / 1024), slots, CF_SLOTS,
           (unsigned long)((size_t)slots * CF_ART * CF_ART * 2 / 1024),
           (unsigned long)(qp_glass_px ? (size_t)W * H * 2 / 1024 : 0),
           (unsigned long)(qp_sharp_px ? (size_t)W * H * 2 / 1024 : 0), sym_bytes / 1024);
}

#include "sloppy_shot.inc"
#include "sloppy_files.inc"
#include "sloppy_arcade.inc"
#include "sloppy_p8cat.inc"
#include "sloppy_noise.inc"
#include "sloppy_2048.inc"
#include "sloppy_sudoku.inc"
#include "sloppy_points.inc"
#include "sloppy_flappy.inc"

/* main */
static void settings_startup(void);
static void db_auto_poll(void);
/* Now Playing shut: the next song still comes, and the lists' mark and
 * "Go to current song" move to it */
static void np_follow_track(void)
{
    struct mp3entry *id3 = audio_current_track();
    if (!id3) return;
    int cue = cue_now(id3, NULL, NULL), t = cue >= 0 ? cue : sl_lib_find_path(id3->path);
    if (t == np_love_track) return;
    int was = np_love_track;
    np_love_track = t;
    song_lists_mark(was, t);
}
/* What is on screen: labels, progress, the open sheets. Nothing is seen
 * while the panel is dark, so this waits and runs once on wake. */
/* A Rockbox sleep, block or switch some plain thread asked for (refused by
 * the kernel, which kept that caller's stack): said once, to be named with
 * the build's .elf */
static void sl_kernel_misuse_note(void)
{
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    static unsigned told;
    unsigned n = kernel_misuse_n;
    if (!n || n == told || !kernel_misuse_what) return;
    if (!told)
    {
        char b[160];
        int k = 0;
        for (int i = 0; i < 8 && kernel_misuse_stack[i] && k < (int)sizeof b - 10; i++)
            k += snprintf(b + k, sizeof b - k, " %08lx", kernel_misuse_stack[i]);
        b[k] = 0;
        sl_log("kernel: a plain thread asked for '%s', refused; its stack%s", kernel_misuse_what, b);
    }
    else sl_log("kernel: %u refused asks from plain threads in all", n);
    told = n;
#endif
}
static void stuck_song_note(void);       /* below, with the watchdog */
static void periodic_ui(void)
{
    sl_card_error_note();
    stuck_song_note();
    statusbar_update();
    mini_update();
    lp_refresh();
    per_mark("status bar, mini player and lock screen");
    if (np_open)
    {
        if (audio_status() & AUDIO_STATUS_PLAY) np_update(false);
        else np_hide(0);
    }
    else if (audio_status() & AUDIO_STATUS_PLAY) np_follow_track();
    per_mark("Now Playing");
    if (uq_open && !(audio_status() & AUDIO_STATUS_PLAY)) uq_close();
    if (qp_open) qp_refresh();
    if (uq_open) uq_refresh_if_changed();
    per_mark("panel and queue");
    set_live_refresh();                  /* Settings' values, as they are now */
}

/* memory budget */
/* 64 MB of RAM is shared with the stock system services, Rockbox's audio
 * buffer and the decoders. The UI keeps some big buffers for speed; when
 * the kernel reports little left, give back what can be rebuilt. */
/* R1s stall at 4.3-5.0 MB free with Bluetooth on and run smoothly at 7-9 MB, where they usually sit;
 * 10 MB turned Cover Flow away. 6 MB over Bluetooth, 5 on the jack, keeps a MB over the worst seen. */
#define SL_MEM_LOW_KB 5120
#define SL_MEM_BT_EXTRA_KB 1024
static void sl_mem_release(const char *why, bool images)
{
    size_t freed = 0;
    /* the control centre's frosted glass: rebuilt on the next pull */
    if (!qp_open && !qp_bd_on() && !cf_is_open() && !po_is_open() && (qp_glass_px || qp_sharp_px))
    {
        freed += (qp_glass_px ? 1 : 0) + (qp_sharp_px ? 1 : 0);
        free(qp_glass_px); free(qp_sharp_px);
        qp_glass_px = qp_sharp_px = NULL;
        qp_glass_ok = false;
    }
    /* Now Playing's glass, while it is shut: rebuilt when it opens */
    if (!np_open && np_glow_buf)
    {
        lv_image_set_src(np_glow, NULL);
        lv_image_cache_drop(&np_glow_img);
        free(np_glow_buf);
        np_glow_buf = NULL;
        free(nps.glow_buf);                 /* the neighbour's too: remade with the cover's */
        nps.glow_buf = NULL;
        nps.glow_ready = false;
        sl_log("memory: released Now Playing's glass (%s)", why);
    }
    /* The cassette's pictures, while Now Playing is shut: about 2 MB, made again as it opens (a second or
     * two), so only when memory is short, not at each screen off. Kept, they left Cover Flow short and it
     * asked to stop the music, only with the cassette. */
    if (images && !np_open && tape)
    {
        /* the glass under it stays owed: showing its own again made it here, 140 ms and 1.5 MB, for a page that is shut */
        bool owed = np_glow_owed;
        np_glow_owed = false;
        tape_stock_show(true);
        np_glow_owed = owed;
        tape_free();
        sl_log("memory: released the cassette's pictures (%s)", why);
    }
    if (!np_open && (nc_bd_px || lyr_bd_px))   /* Centred's backdrop and the lyrics': remade when it opens */
    {
        nc_free();
        lyr_bd_free();
        sl_log("memory: released Now Playing's backdrops (%s)", why);
    }
    xe_free();                               /* colour emoji: read again as words need them */
    if (images && !sq_page) sq_idx_free();   /* cached folded search index: rebuilds on next open if reclaimed */
    if (images) lv_image_cache_drop(NULL);   /* decoded art reloads from the thumbnails */
    /* Cover Flow's covers, shut: kept 10 minutes for a quick return, but
     * short of memory they go now (they can hold 3.7 MB) */
    if (images && !cf.active && cf_covers_held())
    {
        int n = cf_covers_held();
        cf.closed_at = 0;
        cf_art_flush();
        sl_log("memory: released Cover Flow's %d covers, %d KiB (%s)", n, n * (CF_ART * CF_ART * 2 / 1024), why);
    }
    cf_art_trim();
    coin_faces_release();                    /* the coin's faces, painted again when there is room */
    if (freed || images)
        sl_log("memory: released %lu KiB of glass%s (%s)",
               (unsigned long)(freed * W * H * 2 / 1024), images ? " and the image cache" : "", why);
    sl_trim_now(why);                        /* what was let go, back to the system */
}
static long sl_mem_test_kb;               /* the harness: free memory as the R1 would have it, 0 the real one */
#if !(defined(HIBY_R1) && !defined(SIMULATOR))
static long sl_mem_test_unfilled_kb;      /* the harness: the music buffer not yet filled */
#endif
/* The music buffer (4 MB of the 7 MB pool, see playback.c) gets its pages only as playback fills it,
 * so the kernel counts it free until then. The budget counts what is still to come as taken (only
 * where songs go: the rest of the pool never fills). */
static long sl_music_unfilled_kb(void)
{
#if defined(HIBY_R1) && !defined(SIMULATOR)
    extern unsigned char *audio_fill_start;
    extern size_t audio_fill_len;
    static unsigned char vec[(MEMORYSIZE - 1) * 1024 * 1024 / 4096 + 1];
    long ps = sysconf(_SC_PAGESIZE);
    if (ps < 4096 || !audio_fill_start) return 0;
    uintptr_t end = ((uintptr_t)audio_fill_start + audio_fill_len) & ~(uintptr_t)(ps - 1);
    uintptr_t start = ((uintptr_t)audio_fill_start + ps - 1) & ~(uintptr_t)(ps - 1);
    size_t pages = (end - start) / ps;
    if (end <= start || pages > sizeof vec || mincore((void *)start, end - start, vec)) return 0;
    size_t out = 0;
    for (size_t i = 0; i < pages; i++) out += !(vec[i] & 1);
    return (long)(out * (ps / 1024));
#else
    return sl_mem_test_unfilled_kb;
#endif
}
static long sl_mem_available_kb(void)
{
    if (sl_mem_test_kb) return sl_mem_test_kb - sl_music_unfilled_kb();
    FILE *fp = fopen("/proc/meminfo", "r");
    if (!fp) return -1;
    char line[96];
    long kb = -1;
    while (fgets(line, sizeof line, fp))
        if (sscanf(line, "MemAvailable: %ld", &kb) == 1) break;
    fclose(fp);
    return kb < 0 ? kb : kb - sl_music_unfilled_kb();
}
/* The floor: what stays free for the music, its decoder and, over
 * Bluetooth, the encoder and its daemons. The UI never borrows into it. */
static long sl_mem_floor_kb(void)
{
    return SL_MEM_LOW_KB + (sl_bt_streaming() ? SL_MEM_BT_EXTRA_KB : 0);
}
/* The budget: anything optional (glass, backdrop, reflection, covers ahead) asks here first. Short,
 * the UI gives back what it can rebuild and asks again; still short, the extra goes without.
 * -1 (no /proc, the desk) is plenty. */
static bool sl_mem_room(long need_kb, const char *why)
{
    long kb = sl_mem_available_kb();
    if (kb < 0 || kb - need_kb >= sl_mem_floor_kb()) return true;
    sl_mem_release(why, true);
    kb = sl_mem_available_kb();
    if (kb - need_kb >= sl_mem_floor_kb()) return true;
    sl_log("memory: %s goes without, %ld KiB free, %ld wanted", why, kb, need_kb);
    return false;
}
/* Before an app opens: room for it and a margin (R1s freeze with 1.5 to 2.5 MB left). Short, the caches
 * go first and are given back to the system; still short, the app says so and doesn't open.
 * -1 (the desk) is plenty. */
#define SL_APP_MIN_KB 2560
static bool sl_app_room(long need_kb, const char *app)
{
    long keep = SL_APP_MIN_KB + (sl_bt_streaming() ? SL_MEM_BT_EXTRA_KB : 0);
    long kb = sl_mem_available_kb();
    if (kb < 0 || kb - need_kb >= keep) return true;
    sl_mem_release(app, true);
    kb = sl_mem_available_kb();
    if (kb - need_kb >= keep) return true;
    sl_log("memory: %s not opened, %ld KiB free, %ld wanted, %ld kept", app, kb, need_kb, keep);
    toast_warn("Not enough memory to open this right now.");
    return false;
}
/* Who else holds the memory, logged once as it first runs low: the kernel's split and the biggest
 * other programs. Raw syscalls for /proc's list: Rockbox's opendir maps paths onto the card. */
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
#include <fcntl.h>
static void sl_mem_who(void)
{
    char line[96], key[32], out[480];
    size_t n = 0;
    long v;
    out[0] = '\0';
    FILE *fp = fopen("/proc/meminfo", "r");
    if (fp)
    {
        while (fgets(line, sizeof line, fp) && n < sizeof out)
            if (sscanf(line, "%31[^:]: %ld", key, &v) == 2 &&
                (!strcmp(key, "MemTotal") || !strcmp(key, "MemFree") || !strcmp(key, "Cached") ||
                 !strcmp(key, "Shmem") || !strcmp(key, "AnonPages") || !strcmp(key, "Slab")))
                n += snprintf(out + n, sizeof out - n, "%s %ld, ", key, v);
        fclose(fp);
    }
    struct { char name[20]; long kb; } top[5];
    memset(top, 0, sizeof top);
    int dfd = syscall(SYS_openat, AT_FDCWD, "/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    char buf[2048];
    long r;
    pid_t self = getpid();
    while (dfd >= 0 && (r = syscall(SYS_getdents64, dfd, buf, sizeof buf)) > 0)
        for (long off = 0; off < r; )
        {
            struct { uint64_t ino; int64_t off; unsigned short reclen; unsigned char type; char name[]; }
                *d = (void *)(buf + off);
            off += d->reclen;
            long pid = strtol(d->name, NULL, 10);
            if (pid <= 0 || pid == self) continue;
            char path[40], name[20] = "?";
            long kb = 0;
            snprintf(path, sizeof path, "/proc/%ld/status", pid);
            if (!(fp = fopen(path, "r"))) continue;
            while (fgets(line, sizeof line, fp))
                if (!strncmp(line, "Name:", 5)) sscanf(line + 5, "%19s", name);
                else if (sscanf(line, "VmRSS: %ld", &kb) == 1) break;
            fclose(fp);
            for (int i = 0; i < 5; i++)
                if (kb > top[i].kb)
                {
                    memmove(&top[i + 1], &top[i], (4 - i) * sizeof top[0]);
                    strlcpy(top[i].name, name, sizeof top[i].name);
                    top[i].kb = kb;
                    break;
                }
        }
    if (dfd >= 0) syscall(SYS_close, dfd);   /* Rockbox's close() is for its own files */
    for (int i = 0; i < 5 && top[i].kb && n < sizeof out; i++)
        n += snprintf(out + n, sizeof out - n, "%s%s %ld", i ? ", " : "biggest besides us (KiB): ", top[i].name, top[i].kb);
    sl_log("memory: %s", out[0] ? out : "(no /proc)");
}
#else
static void sl_mem_who(void) {}
#endif
/* The watcher: every 5 s, every second near the floor, so a fall is met
 * before the kernel starts throwing out the code and the song being read
 * (the freezes in the R1 logs). Low, it gives back again every 30 s. */
static void sl_mem_watch(void)
{
    static uint32_t next_ms, released_ms;
    static long unfilled_kb;
    static bool low;
    uint32_t now = sl_ms();
    /* the big picture decodes, on threads of their own, stay above this
     * floor and the music still to come: Bluetooth's share at once */
    __atomic_store_n(&sl_art_keep_kb, sl_mem_floor_kb() + unfilled_kb, __ATOMIC_RELAXED);
    if (sl_trim_at && (int32_t)(now - sl_trim_at) >= 0 && g_state == G_IDLE && !lv_anim_count_running())
        sl_trim_now("a page closed");
    if ((int32_t)(now - next_ms) < 0) return;
    unfilled_kb = sl_music_unfilled_kb();
    long kb = sl_mem_available_kb();
    if (kb < 0) { next_ms = now + 5000; return; }
    long floor_kb = sl_mem_floor_kb();
    next_ms = now + (kb < floor_kb + 4096 ? 1000 : 5000);
    bool was_low = low;
    low = kb < floor_kb;
    if (low && (!was_low || (int32_t)(now - released_ms) >= 30000))
    {
        /* ours or the system's: the player's own size says which */
        unsigned long peak, rss = sl_perf_rss_kb(&peak);
        sl_log("memory: only %ld KiB available, the player %lu KiB (peak %lu)", kb, rss, peak);
        if (!was_low) sl_mem_who();
        sl_mem_release("low memory", true);
        released_ms = now;
    }
    /* the reflection, given back or never made: again once there is room */
    if (!wallpaper_screen_dark && np_open && np_glass() && !np_glow_buf && kb >= NG_MIN_FREE_KB) np_glow_soon();
}
/* The panel went dark: the glass would be stale by the next pull anyway. */
static void sl_mem_on_dark(void)
{
    sl_mem_release("screen off", false);
}

#include "sloppy_report.inc"
#include "sloppy_torture.inc"
/* Underruns are heard as clicks or gaps: note them on the card at most
 * once a minute, with the output and rate they happened on. */
/* A finger held still for seconds: once a second, log what is under it and the memory left, so a
 * freeze under a held finger says where it was. */
static int cf_covers_held(void);
static void sl_hold_watch(void)
{
    static uint32_t next_ms;
    uint32_t now = sl_ms();
    if (!touch_down_since || (int32_t)(now - touch_down_since) < 2000) { next_ms = 0; return; }
    if (next_ms && (int32_t)(now - next_ms) < 0) return;
    next_ms = now + 1000;
    char a[32];
    sl_log("hold: %u s, doing %s, gesture %d%s; %s, %ld KiB free", (unsigned)((now - touch_down_since) / 1000), sl_doing,
           (int)g_state, g_dragged ? " (dragged)" : "", lag_audio_now(a, sizeof a), sl_mem_available_kb());
    if (cf_is_open())
        sl_log("hold: Cover Flow %d covers held of %d, album %s", cf_covers_held(), cf_cap, cf.panel ? "open" : "shut");
}
static void sl_audio_watch(void)
{
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    static unsigned seen;
    static uint32_t next_ms;
    uint32_t now = sl_ms();
    if ((int32_t)(now - next_ms) < 0) return;
    next_ms = now + 60000;
    unsigned x = pcm_alsa_get_xruns();
    if (x != seen)
        sl_log("audio: %u underruns in the last minute, %u Hz, %s", x - seen,
               pcm_alsa_get_rate(), bt_is_routed_fast() ? "Bluetooth" : sl_usbc_on() ? "USB-C" : "jack");
    seen = x;
#endif
}

/* A track that dies at the very start is what an unplayable file looks like
 * from here: the decoder moves on before any of it was heard.  Three real
 * decoder/load failures with no three seconds of audio in between and the
 * folder or the card is not playing at all, so stop instead of walking the
 * rest of the queue in silence.  Manual skip, seek, stop, a queue change and
 * a short but valid track do not increment the counter, so none of them can
 * be mistaken for a broken file. */
static void sl_bad_track_watch(void)
{
    static struct sl_bad_track_state state;
    struct mp3entry *id3 = audio_current_track();

    if (!sl_bad_track_update(&state, is_playing(), id3 ? id3->path : NULL,
                             audio_track_error_count(), id3 ? id3->elapsed : 0,
                             id3 ? id3->length : 0))
        return;

    sl_log("audio: 3+ decoder/load errors without audio progress, stopping");
    state.fails = 0;
    audio_stop();
}

/* the battery log's second half (sloppy_batlog.inc): one getrusage and one
 * small file read a minute */
/* Once a start, log what this kernel offers for sleeping. Not /sys/power/wakeup_count: reading it
 * waits for wake-ups in progress and held the screen 3 to 4 s at every start. */
static void bl_probe(void)
{
    static const char * const f[] = {
        "/sys/power/state", "/sys/power/mem_sleep", "/sys/power/autosleep", "/sys/power/wake_lock",
        "/sys/class/rtc/rtc0/wakealarm",
        "/sys/devices/system/cpu/cpuidle/current_driver",
        "/sys/devices/system/cpu/cpu0/cpufreq/scaling_available_governors",
    };
    for (unsigned i = 0; i < sizeof f / sizeof *f; i++)
    {
        char v[96] = "";
        /* O_NONBLOCK: /sys/power/wakeup_count blocks pm_get_wakeup_count()
         * until a suspend completes, freezing the whole UI on kernels that
         * never suspend. This is a diagnostic log, it must not hang. */
        int fd = open(f[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        FILE *fp = fd < 0 ? NULL : fdopen(fd, "r");
        if (fp)
        {
            size_t got = fread(v, 1, sizeof v - 1, fp);
            fclose(fp);
            v[got] = '\0';
            for (char *q = v; *q; q++) if (*q == '\n') *q = ' ';
        }
        sl_log("power probe: %s: %s", f[i], fp ? v : "not there");
    }
}

#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
static void bl_radios(int *wifi, int *bt)
{
    *wifi = !global_settings.sloppy_wifi ? 0 : wf_resting ? 1 : wf_st.connected ? 3 : 2;
    *bt = !sl_bt_state.enabled ? 0 : !sl_bt_state.connected ? 1 : sl_bt_streaming() ? 3 : 2;
}
static int bl_extra_m6(const struct bl_snap *s, char *b, int n)
{
    static struct rusage was;
    static uint32_t loops_was;
    static bool probed;
    struct rusage ru;
    if (!probed) { probed = true; bl_probe(); }
    getrusage(RUSAGE_SELF, &ru);
    long cpu_ms = (ru.ru_utime.tv_sec - was.ru_utime.tv_sec + ru.ru_stime.tv_sec - was.ru_stime.tv_sec) * 1000L
                  + (ru.ru_utime.tv_usec - was.ru_utime.tv_usec + ru.ru_stime.tv_usec - was.ru_stime.tv_usec) / 1000;
    long wakes = ru.ru_nvcsw - was.ru_nvcsw;
    uint32_t loops = s->loops - loops_was;
    was = ru; loops_was = s->loops;
    long khz = devhud_read_long("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    long gauge = devhud_read_long("/sys/class/power_supply/battery/capacity");
    long ua = devhud_read_long("/sys/class/power_supply/battery/current_avg");
    long uv = devhud_read_long("/sys/class/power_supply/battery/voltage_avg");
    long mv = uv >= 0 ? uv / 1000 : -1;
    return snprintf(b, n, "%ld,%d,%d,%d,%d,%d,%lu,%ld,%ld,%d,%d,%d,%d,%ld,%ld,%ld,%ld\n",
                    s->t, s->level, s->mv, s->charging, s->screen, s->playing,
                    (unsigned long)loops, cpu_ms, wakes, s->wifi, s->bt,
                    s->bright, s->screen, khz > 0 ? khz / 1000 : 0, gauge,
                    ua >= 0 ? ua / 1000 : -1, mv);
}
#else
static int bl_extra(char *b, int n)
{
    static struct rusage was;
    static uint32_t loops_was;
    static bool probed;
    struct rusage ru;
    if (!probed) { probed = true; bl_probe(); }
    getrusage(RUSAGE_SELF, &ru);
    long cpu_ms = (ru.ru_utime.tv_sec - was.ru_utime.tv_sec + ru.ru_stime.tv_sec - was.ru_stime.tv_sec) * 1000L
                  + (ru.ru_utime.tv_usec - was.ru_utime.tv_usec + ru.ru_stime.tv_usec - was.ru_stime.tv_usec) / 1000;
    long wakes = ru.ru_nvcsw - was.ru_nvcsw;
    uint32_t loops = bl_loops - loops_was;
    was = ru; loops_was = bl_loops;
    int wifi = !global_settings.sloppy_wifi ? 0 : wf_resting ? 1 : wf_st.connected ? 3 : 2;
    int bt = !sl_bt_state.enabled ? 0 : !sl_bt_state.connected ? 1 : sl_bt_streaming() ? 3 : 2;
    long khz = devhud_read_long("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
#ifdef FIIO_M6_LINUX
    int lcd_on = 1; /* no lcd_active() power-management hook on this target */
#else
    int lcd_on = lcd_active();
#endif
    long gauge = devhud_read_long("/sys/class/power_supply/battery/capacity");   /* the kernel's own percent */
    long ua = -1, mv = -1;
#if defined(FIIO_M6_LINUX)
    ua = devhud_read_long("/sys/class/power_supply/battery/current_avg");
    long uv = devhud_read_long("/sys/class/power_supply/battery/voltage_avg");
    mv = uv >= 0 ? uv / 1000 : -1;
#else
    ua = devhud_read_long("/sys/class/power_supply/axp_battery/current_now");   /* the charger chip's, in uA */
#endif
    return snprintf(b, n, ",%lu,%ld,%ld,%d,%d,%d,%d,%ld,%ld,%ld,%ld\n", (unsigned long)loops, cpu_ms, wakes, wifi, bt,
                    global_settings.brightness, lcd_on, khz > 0 ? khz / 1000 : 0, gauge,
                    ua >= 0 ? ua / 1000 : -1, mv);
}
#endif

/* Sleep when dark: suspend to RAM after five dark, silent minutes with nothing needing it awake, as HiBy's
 * own player does; never with a cable in or Wi-Fi or Bluetooth up. The power key or the clock (next thing due) wakes it; panel and touch
 * are powered down. Uptime (sl_ms, current_tick) stops asleep but time() doesn't, so slept time is added here. */
#define SLEEP_TEST_ALARM "/sys/class/rtc/rtc0/wakealarm"
#ifdef SL_BATTERY_TRIAL                  /* our own test builds (build-r1.sh ... trial) */
#define SL_SLEEP_AFTER_MS 60000          /* dark and silent this long first */
#else
#define SL_SLEEP_AFTER_MS 300000
#endif
#define SL_SLEEP_LOWBAT_MS 60000         /* Low Battery Mode: a minute */
#define SL_SLEEP_MAX_S 600               /* the clock wakes it at least this often */
#define SL_SLEEP_AGAIN_MS 10000          /* awake this long after the clock woke it */
#define SL_SLEEP_PAUSED_MS (30u * 60000u) /* a paused song keeps it awake this long: asleep, only Power wakes it */
#define SL_FLASH_MOVE_DARK_MS 30000      /* started from /tmp: dark and silent this long, it moves to flash */
/* Asleep: panel powered down, sound device closed (DAC, headphone amp), USB gadget lets go of the
 * controller (the kernel leaves its clock running). Panel alone drains 2.2 %/h asleep; all three 0.3 %/h. */
struct sl_sleep_why { uint32_t dark_ms; bool off, cable, playing, wifi, bt, busy; };
/* what keeps the player awake, or NULL when it may sleep */
static const char *sl_sleep_blocker(const struct sl_sleep_why *w)
{
    if (w->off) return "sleep is off";
    if (w->cable) return "a cable is in";
    if (w->playing) return "music is playing";
    if (w->wifi) return "Wi-Fi is on";
    if (w->bt) return "Bluetooth is on";
    if (w->busy) return "the player is busy";
    if (w->dark_ms < (sl_lowbat() ? SL_SLEEP_LOWBAT_MS : SL_SLEEP_AFTER_MS)) return "not dark long enough";
    return NULL;
}
/* how long to sleep: until Auto power off is due, at most SL_SLEEP_MAX_S;
 * 0 when it is due now */
static long sl_sleep_secs(int poweroff_min, long dark_s)
{
    if (poweroff_min <= 0) return SL_SLEEP_MAX_S;
    long left = poweroff_min * 60L - dark_s;
    return left <= 0 ? 0 : left < SL_SLEEP_MAX_S ? left : SL_SLEEP_MAX_S;
}
static bool sleep_test_put(const char *path, const char *v)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    int sfd = !strcmp(path, SLEEP_TEST_ALARM) ? 76 :
              !strcmp(path, "/sys/power/state") ? 77 : -1;
    if (sfd >= 0)
    {
        int fl = fcntl(sfd, F_GETFL);
        if (fl >= 0 && (fl & O_ACCMODE) == O_WRONLY)
        {
            size_t n = strlen(v);
            (void)lseek(sfd, 0, SEEK_SET);
            return write(sfd, v, n) == (ssize_t)n;
        }
    }
#endif
    FILE *fp = fopen(path, "w");
    if (!fp) return false;
    bool ok = fputs(v, fp) >= 0;
    return fclose(fp) == 0 && ok;          /* sysfs refuses at the flush */
}
static int sleep_test_irqs(char *b, int n)
{
    FILE *fp = fopen("/proc/interrupts", "r");   /* not open(): Rockbox's maps the path onto the card */
    int got = fp ? (int)fread(b, 1, n - 1, fp) : 0;
    if (fp) fclose(fp);
    b[got] = '\0';
    return got;
}
/* the lines of /proc/interrupts whose counts changed: what woke it */
static void sleep_test_woke_by(const char *was, const char *now)
{
    int told = 0;
    for (const char *l = now; *l && told < 6; )
    {
        const char *e = strchr(l, '\n');
        int len = e ? (int)(e - l) : (int)strlen(l);
        const char *colon = memchr(l, ':', len);
        if (colon)
        {
            int key = (int)(colon - l) + 1;   /* "  45:" */
            const char *m = was;
            bool same = false;
            while (m && *m)
            {
                const char *me = strchr(m, '\n');
                int mlen = me ? (int)(me - m) : (int)strlen(m);
                if (mlen >= key && !strncmp(m, l, key)) { same = mlen == len && !strncmp(m, l, len); break; }
                m = me ? me + 1 : NULL;
            }
            if (!same)
            {
                char line[120];
                int k = len < (int)sizeof line - 1 ? len : (int)sizeof line - 1;
                memcpy(line, l, k);
                line[k] = '\0';
                for (char *q = line; *q; q++) if (*q == ' ' && q[1] == ' ') { memmove(q, q + 1, strlen(q)); q--; }
                sl_log("sleep: counted up: %s", line[0] == ' ' ? line + 1 : line);
                told++;
            }
        }
        l = e ? e + 1 : l + len;
    }
}
#ifndef SL_SLEEP_SYSTEM
#define SL_SLEEP_SYSTEM sl_sleep_system
/* the alarm set, then the system asked to sleep: returns when it wakes,
 * false (errno set) when it would not */
static bool sl_sleep_system(long secs, long *slept)
{
    char at[24];
    long rtc = devhud_read_long("/sys/class/rtc/rtc0/since_epoch");
    snprintf(at, sizeof at, "%ld\n", rtc + secs);
    sleep_test_put(SLEEP_TEST_ALARM, "0\n");
    if (rtc <= 0 || !sleep_test_put(SLEEP_TEST_ALARM, at)) return false;
    time_t t0 = time(NULL);
    bool ok = sleep_test_put("/sys/power/state", "mem\n");
    int err = errno;
    *slept = (long)(time(NULL) - t0);
    sleep_test_put(SLEEP_TEST_ALARM, "0\n");
    errno = err;
    return ok;
}
#endif
/* The shown percentage falls 1 % a minute at most, on a clock that stops asleep: after a night it stood
 * 11 % too high and came down only once a cable went in. Is it above the gauge's after this sleep? The
 * gauge's as r1_battery_level() turns it into the shown one; at the gauge's 0 the voltage counts, not it. */
#define SL_SLEEP_LEVEL_S 60
static bool sl_sleep_level_late(long slept, int shown, long gauge)
{
    return slept >= SL_SLEEP_LEVEL_S && gauge > 0 && (700 + 93 * gauge + 50) / 100 < shown;
}
static uint32_t sl_sleep_dark_ms;        /* the dark stretch that sl_sleep_slept_s belongs to */
static long sl_sleep_slept_s;            /* asleep in it: the uptime clock missed this */
static int sl_sleep_n;
static int sl_sleep_pct0, sl_sleep_mv0;  /* the battery when this dark stretch first slept */
static uint32_t sl_sleep_next_ms;        /* not before this */
/* Started from /tmp after an update (13 MB of RAM never given back): once this build's flash copy
 * exists, the screen half a minute dark and nothing playing, it restarts from flash, quietly
 * (sl_quiet_start), with the paused song where it was. */
#if defined(HIBY_R1) && !defined(SIMULATOR)
static bool flash_move_tried;
static bool flash_move_ready(void)
{
    return flash_copy_made && !flash_move_tried && flash_run_state() == FLASH_RUN_NO_COPY && !access(FLASH_RUN_SRC, X_OK);
}
static void flash_move(void)
{
    flash_move_tried = true;
    sl_log("start: restarting into this build's flash copy, dark and silent (battery %d%%)", battery_level());
    audio_stop();
    status_save(true);
    playlist_shutdown();
    settings_save();
    radio_flush(); hist_flush(); notes_flush(); clicker_flush(); nw_flush(); rd_flush();
    sl_log_flush();
    sync();
    for (int fd = 3; fd < 1024; fd++) close(fd);   /* the sound device, the screen's input: the new start opens them */
    setenv("SLOPPY_QUIET_START", "1", 1);
    char *argv[] = { (char *)FLASH_RUN_SRC, NULL };
    execv(FLASH_RUN_SRC, argv);
    system_reboot();                     /* still here, its files closed: the only way on */
}
#else
static bool test_flash_move_ready, test_flash_moved;
static bool flash_move_ready(void) { return test_flash_move_ready; }
static void flash_move(void) { test_flash_move_ready = false; test_flash_moved = true; }
#endif
static void sl_sleep_tick(void)
{
    static uint32_t usb_check_ms;
    static bool refused;
    static const char *told;
    static char irq_was[4096], irq_now[4096];
    uint32_t now = sl_ms();
#if defined(HIBY_R1) && !defined(SIMULATOR)
    if (usb_check_ms && (int32_t)(now - usb_check_ms) >= 0)
    {
        usb_check_ms = 0;
        const char *was = usb_after_sleep();   /* every wake: the port's side is asked for again */
        if (usb_inserted() || charger_inserted() || strcmp(was, "not attached"))
            sl_log("sleep: after waking, USB was %s; cable %d", was, usb_inserted() || charger_inserted());
    }
#endif
    bool playing = is_playing() || sl_btrx_active || ap_active || st_active || nw_active;
    /* Auto power off, sleep and Bluetooth's rest count from when it is dark and silent. Counted from the
     * dark alone, a pause after a long listen with the screen off turned the player off at once. */
    if (wallpaper_screen_dark && playing) sl_power_dark_ms = now;
#if defined(HAVE_HIBY_BLUETOOTH) || defined(FIIO_M6_LINUX)
    /* Bluetooth rests through a dark stretch with nothing on it, and wakes with the screen */
    sl_bt_rest_tick(wallpaper_screen_dark, now - sl_power_dark_ms, playing);
#endif
    if (!wallpaper_screen_dark) { told = NULL; return; }
    if (sl_sleep_dark_ms != (sl_power_dark_ms | 1)) { sl_sleep_dark_ms = sl_power_dark_ms | 1; sl_sleep_slept_s = 0; }
    bool busy = log_held || bat_empty_ms || sl_ota_busy() || sl_abs_busy() || sl_sub_busy() || sl_pod_busy() || sl_net_scrobble_busy() || db_update_state != DBU_IDLE || lib_state != SL_LIB_READY;
    /* the 13 MB in /tmp ran a long start out of memory (GB-8KDUC); a cable in, it never slept to move */
    if (flash_move_ready() && now - sl_power_dark_ms >= SL_FLASH_MOVE_DARK_MS && !playing && !busy) { flash_move(); return; }
    if (refused || (int32_t)(now - sl_sleep_next_ms) < 0) return;
#if CONFIG_CHARGING
    bool charger = charger_inserted();
#else
    bool charger = false;
#endif
    struct sl_sleep_why w = {
        .dark_ms = now - sl_power_dark_ms,
        .off = !global_settings.sloppy_deep_sleep,
        .cable = charger || usb_inserted(),
        .playing = playing,
        .wifi = global_settings.sloppy_wifi && !wf_resting,
        .bt = sl_bt_state.enabled || sl_bt_busy,   /* resting, it is off: the player may sleep */
        .busy = busy,
    };
    const char *why = sl_sleep_blocker(&w);
    if (why)
    {
        /* said once a dark stretch, past the first minute (a cable in
         * from the start is said then too) */
        if (why != told && w.dark_ms >= SL_SLEEP_AFTER_MS && !w.off) { sl_log("sleep: not sleeping, %s", why); told = why; }
        return;
    }
    long dark_s = (long)(w.dark_ms / 1000) + sl_sleep_slept_s;
    long secs = sl_sleep_secs(global_settings.poweroff, dark_s);
    if (!secs)
    {
        told = NULL;
        sl_log("sleep: auto power off, dark and silent %ld min (%ld of them asleep)", dark_s / 60, sl_sleep_slept_s / 60);
        sl_sleep_next_ms = now + 60000;           /* a refused power off is not asked for every second */
        sl_poweroff();
        return;
    }
    /* Play and the volume keys can't wake it, so a paused song keeps it awake a while */
    static const char *const paused = "a song is paused";
    if ((audio_status() & AUDIO_STATUS_PAUSE) && w.dark_ms < SL_SLEEP_PAUSED_MS)
    {
        if (told != paused) { sl_log("sleep: not sleeping, %s", paused); told = paused; }
        return;
    }
    told = NULL;
    /* test builds say every sleep; a release its first of a dark stretch and what ended it */
#ifdef SL_BATTERY_TRIAL
    bool say = true;
#else
    bool say = !sl_sleep_slept_s;
#endif
    int pct = battery_level(), mv = battery_voltage();
    long gauge = devhud_read_long("/sys/class/power_supply/battery/capacity");
    if (say)
        sl_log("sleep %d: sleeping up to %ld s, %d%% (gauge %ld) %d mV, audio %d, dark %ld s", sl_sleep_n + 1, secs, pct,
               gauge, mv, audio_status(), dark_s);
    if (!sl_sleep_slept_s) { sl_sleep_pct0 = pct; sl_sleep_mv0 = mv; }
    radio_flush(); hist_flush(); notes_flush(); clicker_flush(); nw_flush(); rd_flush();
    bool closed = false, unbound = false;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    extern bool pcm_alsa_sleep(bool sleeping);
    lcd_sleep();                         /* the panel and the touch controller off: woken, the backlight's way back unblanks them */
    if (audio_status() == 0) closed = pcm_alsa_sleep(true);
    unbound = usb_sleep_unbind(true);
#elif defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    extern bool m6_pcm_sleep_close(void);
    if (audio_status() == 0) closed = m6_pcm_sleep_close();
#endif
    if (say)
        sl_log("sleep %d: panel off, sound device %s, USB %s", sl_sleep_n + 1,
               closed ? "closed" : "left open", unbound ? "let go" : "left bound");
    if (!sleep_test_irqs(irq_was, sizeof irq_was)) sl_log("sleep: /proc/interrupts not read");
    long slept = 0;
    /* Going down and coming back is this pass's (the kernel's suspend and resume, the sound device and USB):
     * up to a second of the loop's clock that is no freeze, and the watchdog called it one ("main loop stuck
     * for 1009 ms ... back from Cover Flow", only the last thing done before the screen went dark, GB-3XT2K).
     * Held here; the time is logged as the wake's own. */
    uint32_t down_at = sl_ms();
    sl_beat_ms = 0;
    bool ok = SL_SLEEP_SYSTEM(secs, &slept);
    int err = errno;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    if (closed) pcm_alsa_sleep(false);   /* opened again before anything can play */
    if (unbound) usb_sleep_unbind(false);
#endif
    sl_sleep_down_ms = sl_ms() - down_at;
    sl_pass_slept = true;
    sl_beat_ms = sl_ms() | 1;
    sl_sleep_n++;
    if (!ok)
    {
        sl_log("sleep: the system would not sleep (%s): staying awake this start", strerror(err));
        refused = true;
        return;
    }
    if (slept > 0) sl_sleep_slept_s += slept;
#if defined(HIBY_R1) && !defined(SIMULATOR)
    gauge = devhud_read_long("/sys/class/power_supply/battery/capacity");
    if (sl_sleep_level_late(slept, pct, gauge))
    {
        /* as a cable does, which lets it fall at once; the battery look within the second shows it */
        extern int r1_battery_level(int gauge, int millivolts, bool charging);
        r1_battery_level((int)gauge, battery_voltage(), true);
    }
#endif
    bool alarm = slept >= secs - 2;
    if (say || !alarm)
    {
        sl_log("sleep %d: awake after %ld s (%s), %d%% (gauge %ld) %d mV; asleep %ld min of this dark stretch, from %d%% %d mV",
               sl_sleep_n, slept, alarm ? "the clock" : "something else woke it", battery_level(),
               devhud_read_long("/sys/class/power_supply/battery/capacity"), battery_voltage(), sl_sleep_slept_s / 60,
               sl_sleep_pct0, sl_sleep_mv0);
        sleep_test_irqs(irq_now, sizeof irq_now);
        sleep_test_woke_by(irq_was, irq_now);
        sl_log("sleep %d: going down and back up took %u ms of the player's clock", sl_sleep_n, (unsigned)sl_sleep_down_ms);
    }
    sl_sleep_next_ms = sl_ms() + SL_SLEEP_AGAIN_MS;
#if defined(HAVE_HIBY_LINUX_POWER_CHARGE_LIMIT) && !defined(SIMULATOR)
    if (global_settings.hiby_charge_current) set_charge_current(global_settings.hiby_charge_current);   /* in case waking undid it */
#elif defined(FIIO_M6_LINUX)
    m6_charge_apply(true);
#endif
    usb_check_ms = (sl_ms() + 3000) | 1;   /* a cable put in while it slept: USB looked at once it settled */
    if (!alarm)
    {
        /* not the clock: a key, most likely, and the player never sees the
         * press that woke it: light it now */
        sl_sleep_woke_ms = sl_ms() | 1;
        sl_power_by = "waking from suspend";
        sl_lock_on_wake(sl_ms());
        sl_power_state_set(&sl_power, SL_POWER_LOCKED, sl_ms());
        sl_power_apply();
    }
}

/* Auto power off is overdue: log once what could be holding it. At twice its time, with no cable and
 * nothing streaming to it, turn off anyway so a dark, silent player doesn't run flat. */
static void sl_poweroff_late(void)
{
    static uint32_t told_for;            /* the dark stretch already spoken of */
    if (!wallpaper_screen_dark || is_playing() || global_settings.poweroff <= 0) return;
    uint32_t dark = sl_ms() - sl_power_dark_ms, limit = (uint32_t)global_settings.poweroff * 60000u;
    if (dark < limit + 120000u) return;
#if CONFIG_CHARGING
    int charger = charger_inserted();
#else
    int charger = 0;
#endif
    bool held = charger || usb_inserted() || sl_btrx_active || ap_active || st_active || nw_active ||
                sl_abs_busy() || sl_sub_busy() || sl_pod_busy() || sl_ota_busy() || sl_net_scrobble_busy();   /* a cable, music from elsewhere, or active background sync */
    if (held) return;
    if (told_for != (sl_power_dark_ms | 1))
    {
        told_for = sl_power_dark_ms | 1;
        sl_log("auto power off is late: set to %d min, dark and silent %u min, its timer last put back %ld s ago; "
               "audio %d, charger %d, usb %d, bluetooth receive %d, airplay %d, radio %d, noise %d, sleep timer %d",
               global_settings.poweroff, dark / 60000u, poweroff_idle_ticks() / HZ, audio_status(), charger,
               usb_inserted(), sl_btrx_active, ap_active, st_active, nw_active, get_sleep_timer_active());
    }
    if (dark < 2 * limit) return;
    sl_log("auto power off: turning off anyway, dark and silent %u min, twice the %d min set", dark / 60000u,
           global_settings.poweroff);
    sl_power_dark_ms = sl_ms();          /* once: a refused power off is not asked for every second */
    sl_poweroff();
}

/* Battery empty (0 %: about eight minutes left dark and idle): say so for ten seconds and turn off
 * cleanly before the power goes. A charger stops it; Rockbox's 3400 mV cut stays behind this. */
#define BAT_EMPTY_S 10
static void sl_battery_empty(int level, bool charging)
{
    if (charging || level != 0 || battery_voltage() < 3000)   /* < 3 V: not read yet */
    {
        if (bat_empty_ms) { bat_empty_ms = 0; bye_cancel(); sl_log("battery empty: a charger came, not turning off"); }
        return;
    }
    if (!bat_empty_ms)
    {
        bat_empty_ms = sl_ms() | 1;
        sl_log("battery empty: %d mV, turning off in %d s", battery_voltage(), BAT_EMPTY_S);
        bye_light();
        pv_close();
        bye_show(BYE_EMPTY, true);
        sfx_play(SFX_SYS_BATT_LOW);
    }
    int32_t gone = (int32_t)(sl_ms() - bat_empty_ms);   /* signed: the start's | 1 can be a ms ahead */
    int left = BAT_EMPTY_S - (gone > 0 ? gone / 1000 : 0);
    if (left > 0)
    {
        char b[96];
        snprintf(b, sizeof b, "%s\n%s", sl_tr("Battery empty"), sl_tr("Turning off in %d s"));
        lv_label_set_text_fmt(bye_note, b, left);
        return;
    }
    radio_flush();
    hist_flush();
    notes_flush();
    clicker_flush();
    nw_flush();
    rd_flush();
    sys_poweroff();                      /* its goodbye says "Battery empty" (sloppy_shutdown_screen) */
    bat_empty_ms = 0;                    /* not off (the database was busy): count again */
}

#ifdef FIIO_M6_LINUX
static void m6_charge_apply(bool force)
{
#ifdef SIMULATOR
    (void)force;
#else
#if CONFIG_CHARGING
    bool cable = charger_inserted() || usb_inserted();
#else
    bool cable = false;
#endif
    int soc = battery_level();
    int lim = global_settings.sloppy_charge_limit;
    int gentle = global_settings.sloppy_gentle_charge;
    bool flipped = m6_power_charge_tick(lim, gentle, soc, cable, force);
    if (cable)
        reset_poweroff_timer();   /* keep HAVE_POWEROFF_WHILE_CHARGING from powering off on USB when chg_on=0 or Full */
    if (flipped)
        sl_log("power: charge limit %d%% at %d%% (cable %d) -> charging %s",
               lim, soc, (int)cable, m6_power_charge_enabled() ? "enabled" : "paused");
    if ((flipped || force) && sb_batt)
        statusbar_update();
#endif
}
#endif

/* Low Battery Mode: screen at most half as bright and dark after 30 s, no snow or Santa; dark, the
 * player sleeps after a minute and Wi-Fi rests after 30 s. Turned on by itself at the chosen 10, 20
 * or 30 % off the cable, it says so, and turns off once charged past 80 %. */
static void lowbat_tick(int level, bool cable)
{
    static int last = -1;
    if (level <= 0) return;              /* no reading yet */
    int was = global_settings.sloppy_lowbat, at = global_settings.sloppy_lowbat_auto;
    int clear_at = 80;
#ifdef FIIO_M6_LINUX
    if (global_settings.sloppy_charge_limit > 0 && global_settings.sloppy_charge_limit < clear_at)
        clear_at = global_settings.sloppy_charge_limit;
#endif
    if (!was && at > 0 && !cable && level <= at && (last < 0 || last > at))
        global_settings.sloppy_lowbat = 2;
    else if (was == 2 && cable && level >= clear_at)
        global_settings.sloppy_lowbat = 0;
    last = level;
    if (global_settings.sloppy_lowbat != was)
    {
        sl_log("power: Low Battery Mode %s by itself at %d%%", global_settings.sloppy_lowbat ? "on" : "off", level);
        settings_save();
        if (global_settings.sloppy_lowbat)
            notify_ex(NS_SYSTEM, NOTE_INFO, 0, NA_LOWBAT, "lowbat", "Low Battery Mode is on. Tap to turn it off.");
    }
}

/* A message box Rockbox drew over the screen (splash.c, any thread): once it has had its time, redraw
 * the whole screen, as LVGL only draws what changed and the box would stay */
static volatile long sl_splash_due;
void sl_splash_drawn(int ticks)
{
    long due = current_tick + ticks + HZ;
    sl_splash_due = due ? due : 1;
}
static void sl_splash_tick(void)
{
    long due = sl_splash_due;
    if (!due || TIME_BEFORE(current_tick, due)) return;
    sl_splash_due = 0;
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

/* the slowest step of a periodic pass, for its log line: "slowest timer periodic" alone (170 to 370 ms
 * while playing, GB-8JG2T and GB-KHVEH) didn't say which */
static uint32_t per_at, per_worst_ms;
static const char *per_worst;
static void per_mark(const char *name)
{
    uint32_t now = sl_ms();
    if (now - per_at > per_worst_ms) { per_worst_ms = now - per_at; per_worst = name; }
    per_at = now;
}
static void periodic(lv_timer_t *t)
{
    uint32_t per_start = per_at = sl_ms();
    per_worst_ms = 0;
    per_worst = "nothing";
    /* dark, nobody sees the labels: once a second keeps play counts,
     * album chaining and the battery warning on time */
    if (t) lv_timer_set_period(t, wallpaper_screen_dark ? 1000 : 250);
    bl_tick();
    sm_settle();
    sl_splash_tick();
    sl_kernel_misuse_note();       /* dark too: a screen-off freeze is where it was seen */
    sl_torture_poll();                   /* a run asked for on the card (sloppy_torture.inc) */
    if (sl_abs_busy() || sl_sub_busy() || sl_pod_busy() || sl_ota_busy() || sl_net_scrobble_busy())
        reset_poweroff_timer();          /* active background sync/download: Auto power off waits */
    sl_sleep_tick();                     /* sleep when dark */
    sl_poweroff_late();
    per_mark("sleep");
    if (sl_trouble_start && is_playing())   /* music the user started: car mode plays by itself again */
    {
        sl_trouble_start = false;
        sl_log("trouble: music plays, so car mode may play by itself again");
    }
    home_music_poll();
    per_mark("home music");
#if defined(HIBY_R1) && !defined(SIMULATOR)
    usb_trace_flush();                   /* a plug that did not become USB mode, say: onto the card */
#endif
    rs_tick();                           /* a crash report waiting for Wi-Fi, or one on its way */
    recall_tick();
    sl_saved_song_note();                /* the playing song's words, for after a restart */
    per_mark("reports and saved song");
#if CONFIG_CHARGING
    power_sounds(battery_level(), charger_inserted());
    sl_battery_empty(battery_level(), charger_inserted());
    lowbat_tick(battery_level(), charger_inserted());
#ifdef FIIO_M6_LINUX
    m6_charge_apply(false);
#endif
#if defined(HAVE_GENERAL_PURPOSE_LED) && defined(HIBY_R1) && !defined(SIMULATOR)
    {   /* the charging light: red while it charges, blue when full or held at the limit; switched off, the LED indicator as with no cable */
        static long led_next;
        if (!led_next || TIME_AFTER(current_tick, led_next))
        {
            led_next = current_tick + 2 * HZ;
            led_hw_power(charger_inserted() && global_settings.sloppy_charge_light);
        }
    }
#endif
#else
    power_sounds(battery_level(), false);
    sl_battery_empty(battery_level(), false);
    lowbat_tick(battery_level(), false);
#endif
    per_mark("battery");
    if (!wallpaper_screen_dark)
    {
        periodic_ui();
    }
    per_mark("Settings rows");
    /* dark, the panel is only looked at for taps: nothing redraws, so
     * nothing is presented, and the main loop can let the CPU rest between
     * its own passes instead of spinning at the refresh rate. The wait stays
     * at the pass below this one, where a pass with a frame clears it. */
    if (wallpaper_screen_dark) sl_idle_rest = 1;
    sl_mem_watch();                      /* dark too: the music plays on */
    per_mark("memory");
    static uint32_t per_deferred_since;
    bool defer_bg = false;
    if (!wallpaper_screen_dark && (touch_down_since != 0 || anims_moving()))
    {
        if (!per_deferred_since) per_deferred_since = per_start | 1;
        if ((uint32_t)(per_start - per_deferred_since) < 1500)
            defer_bg = true;
    }
    else
        per_deferred_since = 0;
    if (!defer_bg) { q_poll(); per_mark("queue"); }
    wv_poll();                           /* the waveform hears the song with the screen dark too */
    per_mark("waveform");
    np_ab_poll();                        /* an A-B loop whose song has gone */
    sl_paused_poll();
    sleep_end_poll(wallpaper_screen_dark ? 1000 : 250);
    nw_poll();
    sl_audio_watch();
    sl_bad_track_watch();
    still_poll();
    dry_poll();
    sl_hold_watch();
    per_mark("playback watch");
    if (!defer_bg)
    {
        if (db_update_state != DBU_IDLE) db_update_poll();
        per_mark("library update");
    }
    pet_tick();
    per_mark("pet");
    if (!defer_bg)
    {
        hist_poll();
        per_mark("history");
        scr_poll();
        rx_poll();
        lb_poll();
        per_mark("scrobbles");
        pod_poll();
        sub_poll();
        per_mark("podcasts");
        abs_poll();
        ts_poll();
        up_poll();
        per_mark("updates");
        album_chain_poll();
        sr_poll();
        db_auto_poll();
        per_mark("albums and library");
    }
    vnl_needle_poll();
    if (!defer_bg) cf_art_trim();
    per_mark("covers");
    static uint32_t per_told;
    uint32_t per_ms = sl_ms() - per_start;
    if (!sl_pass_slept && per_ms >= 100 && (!per_told || sl_ms() - per_told > 10000))
    {
        per_told = sl_ms();
        sl_log("periodic: %u ms, most in %s (%u ms)", (unsigned)per_ms, per_worst, (unsigned)per_worst_ms);
    }
}

/* An LVGL timer reads the touch panel every frame; idle a second (no finger, coasting or motion) it
 * pauses (touch_idle) until a key or touch event (touch_wake). Dark, the panel is still read: a tap wakes it. */
static bool touch_paused;
static bool touch_idle(uint32_t now)
{
    int pos;
    lv_timer_t *read = lv_indev_get_read_timer(touch);
    if (touch_paused) return true;
    if (!read || now - last_touch_ms < 1000 || lv_indev_get_scroll_obj(touch) || snake_trail_live() ||
        (button_status_wdata(&pos) & BUTTON_TOUCHSCREEN)) return false;
    lv_timer_pause(read);
    touch_paused = true;
    return true;
}
static void touch_wake(long btn, intptr_t pos)
{
    if (!touch_paused) return;
    touch_paused = false;
    tap_trail_skip = true;
    if ((btn & BUTTON_TOUCHSCREEN) && !(btn & (BUTTON_REL | BUTTON_REPEAT)))
    {
        /* a quick tap can be over before the reader looks: keep where it was.
         * Only a press: replaying a queued release or repeat pressed again
         * where a finger had already been, a phantom contact. */
        tap_x = (int)(pos >> 16) & 0xffff;
        tap_y = (int)pos & 0xffff;
        if (tap_x < W && tap_y < H) tap_replay = 1;
    }
    lv_timer_t *read = lv_indev_get_read_timer(touch);
    lv_timer_resume(read);
    lv_timer_ready(read);                 /* read the finger on this pass */
}

/* Dark, LVGL's reader stays stopped but the driver still holds the contact, so the loop polls it about
 * 20 times a second. Two presses within 400 ms and 60 px wake the lock screen; one tap or a pocket brush
 * doesn't. After the first, 50 polls a second catch the lift. Double tap to wake off: no polling. */
/* A button event restarts the reader, but not a touch on a dark screen: the R1 posts one (Rockbox's
 * timeouts are 0, so its driver thinks the screen is lit) and it would wake on one tap. The look below
 * wakes on two. */
static void touch_wake_event(long btn, intptr_t pos)
{
    if (wallpaper_screen_dark && (btn & BUTTON_TOUCHSCREEN)) return;
    touch_wake(btn, pos);
}
static bool dark_tap_armed, dark_tap_down;
static uint32_t dark_tap_ms;
static int dark_tap_x, dark_tap_y;
static void touch_dark_poll(void)
{
    int pos;
    if (!touch_paused)
    {
        lv_timer_t *read = lv_indev_get_read_timer(touch);
        if (read) { lv_timer_pause(read); touch_paused = true; }
        dark_tap_armed = false;
        dark_tap_down = true;               /* a finger already down is no first tap */
    }
    else if (sl_tap_wake_on())
    {
        bool down = button_status_wdata(&pos) & BUTTON_TOUCHSCREEN;
        uint32_t now = sl_ms();
        int x = (pos >> 16) & 0xffff, y = pos & 0xffff;
        if (dark_tap_armed && now - dark_tap_ms > 400) dark_tap_armed = false;
        if (down && !dark_tap_down)
        {
            if (dark_tap_armed && abs(x - dark_tap_x) <= 60 && abs(y - dark_tap_y) <= 60)
            {
                dark_tap_armed = false;
                touch_wake(BUTTON_TOUCHSCREEN, pos);
            }
            else
            {
                dark_tap_armed = true;
                dark_tap_ms = now;
                dark_tap_x = x;
                dark_tap_y = y;
            }
        }
        dark_tap_down = down;
    }
}

/* Watchdog while Cover Flow is measured: logs when the UI loop hasn't come round for a second, and
 * where (SL_AT). It reads two words and writes with raw syscalls: a raw pthread must not call
 * Rockbox's kernel or file layer. */
const char *volatile sl_at_where = "start";
/* A song whose decoder froze the player: the watchdog writes it here and restarts; from then on playback
 * skips it (apps/playback.c), until the file changes. Its size and time say which copy it was. */
#define STUCK_SONG LOG_DIR "stuck-song"
static char stuck_path[MAX_PATH], stuck_said[MAX_PATH];
static long stuck_size, stuck_time;
static bool stuck_read;
static volatile bool stuck_skipped;      /* said by the UI's periodic pass */
static bool stuck_stat(const char *path, long *size, long *time)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    *size = (long)lseek(fd, 0, SEEK_END);
    *time = 0;
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    struct stat st;
    if (fstat(fd, &st) == 0) *time = (long)st.st_mtime;
#endif
    close(fd);
    return *size >= 0;
}
bool sl_song_froze(const char *path)
{
    if (!stuck_read)
    {
        stuck_read = true;
        char b[MAX_PATH + 48];
        int fd = open(STUCK_SONG, O_RDONLY), n = fd >= 0 ? read(fd, b, sizeof b - 1) : 0;
        if (fd >= 0) close(fd);
        char *nl = n > 0 ? memchr(b, '\n', n) : NULL;
        if (nl && nl - b < (int)sizeof stuck_path)
        {
            b[n] = '\0';
            memcpy(stuck_path, b, nl - b);
            stuck_path[nl - b] = '\0';
            if (sscanf(nl + 1, "%ld %ld", &stuck_size, &stuck_time) != 2)
            {
                /* just written by the watchdog: this copy is the one that froze */
                if (stuck_stat(stuck_path, &stuck_size, &stuck_time) && (fd = open(STUCK_SONG, O_WRONLY | O_TRUNC)) >= 0)
                {
                    n = snprintf(b, sizeof b, "%s\n%ld %ld\n", stuck_path, stuck_size, stuck_time);
                    if (n > 0 && n < (int)sizeof b) write(fd, b, n);
                    close(fd);
                }
                else stuck_path[0] = '\0';
            }
        }
    }
    if (!stuck_path[0] || strcmp(path, stuck_path)) return false;
    long size, time;
    if (!stuck_stat(path, &size, &time) || size != stuck_size || time != stuck_time)
    {
        sl_log("stuck song: %s changed since it froze the player, played again", path);
        stuck_path[0] = '\0';
        remove(STUCK_SONG);
        return false;
    }
    sl_log("stuck song: %s skipped, it froze the player before", path);
    strlcpy(stuck_said, path, sizeof stuck_said);
    stuck_skipped = true;
    return true;
}
static void stuck_song_note(void)
{
    if (!stuck_skipped) return;
    stuck_skipped = false;
    const char *name = strrchr(stuck_said, '/');
    char b[MAX_PATH + 96];
    snprintf(b, sizeof b, sl_tr("Skipped %s: it froze the player last time"), name ? name + 1 : stuck_said);
    toast_warn(b);
}
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
#include <signal.h>
#include <sys/reboot.h>
#include <ucontext.h>
#include "crashlog-linux.h"
/* 3 s into each hang: where the UI thread is, appended to crash.log like a crash; the handler returns.
 * Rockbox threads share this OS thread, so the running one is named (another's pc looks like the UI's). */
static pthread_t sl_ui_thread;
static uintptr_t sl_ui_stack_top;        /* an address in sloppy_run's frame: the UI's frames lie below it */
extern uintptr_t thread_saved_sp(unsigned int thread_id);
extern char __executable_start[], etext[];
/* Every thread at a hang: its state and, when switched out, the return addresses on its saved stack,
 * naming the UI's own calls and what it waits on (the running thread's stack can't). */
extern void thread_stack_bounds(unsigned int thread_id, uintptr_t *lo, uintptr_t *hi);
static void sl_threads_note(void)
{
    for (unsigned int slot = 0; slot < MAXTHREADS; slot++)
    {
        struct thread_debug_info ti;
        if (thread_get_debug_info(slot, &ti) <= 0) continue;
        char b[240];
        uintptr_t sp = thread_saved_sp(slot), lo, hi;
        thread_stack_bounds(slot, &lo, &hi);
        if (lo == hi) { lo = sl_ui_stack_top - 256 * 1024; hi = sl_ui_stack_top; }   /* the main thread: the process stack */
        int n = snprintf(b, sizeof b, "watchdog: thread '%s' %s, stack", ti.name, ti.statusstr);
        if (ti.statusstr[0] != '*' && sp > lo && sp < hi)
        {
            int k = 0;
            for (const unsigned long *w = (const unsigned long *)sp;
                 (uintptr_t)w < hi && k < 12 && n < (int)sizeof b - 10; w++)
                if (*w >= (unsigned long)__executable_start && *w < (unsigned long)etext)
                {
                    n += snprintf(b + n, sizeof b - n, " %08lx", *w);
                    k++;
                }
        }
        else n += snprintf(b + n, sizeof b - n, " (running, or sp %08lx outside its stack %08lx-%08lx)",
                           (unsigned long)sp, (unsigned long)lo, (unsigned long)hi);
        if (n < (int)sizeof b - 1) b[n++] = '\n';
        if (log_fd >= 0) syscall(SYS_write, log_fd, b, (size_t)n);
    }
    if (log_fd >= 0) syscall(SYS_fsync, log_fd);
}
static void sl_stuck_snapshot(int sig, siginfo_t *si, void *context)
{
    (void)si;
    ucontext_t *uc = context;
    unsigned long pc = uc->uc_mcontext.pc, ra = uc->uc_mcontext.gregs[31], sp = uc->uc_mcontext.gregs[29];
    crashlog_write(sig, pc, ra, sp, NULL);
    /* and in sloppy.log, which is known to reach the card */
    unsigned long callers[12];
    int k = crashlog_callers(sp, callers, 12);
    char b[240];
    struct thread_debug_info ti;
    if (thread_get_debug_info(thread_self(), &ti) <= 0) strlcpy(ti.name, "?", sizeof ti.name);
    int n = snprintf(b, sizeof b, "watchdog: stuck in thread '%s' at pc %08lx ra %08lx, stack",
                     ti.name, pc, ra);
    for (int i = 0; i < k && n < (int)sizeof b - 10; i++)
        n += snprintf(b + n, sizeof b - n, " %08lx", callers[i]);
    if (n < (int)sizeof b - 1) b[n++] = '\n';
    if (log_fd >= 0)
    {
        syscall(SYS_write, log_fd, b, (size_t)n);
        syscall(SYS_fsync, log_fd);
    }
    sl_threads_note();
}
/* The log's fsync, off the UI thread (sl_log): as often as sl_log did it,
 * a quarter second later at most. Raw calls, like the rest of this thread. */
static void sl_log_sync(uint32_t now)
{
    static uint32_t synced_at;
    if (!log_unsynced || log_held || (current_tick >= 120 * HZ && now - synced_at < 2000)) return;
    log_unsynced = false;
    int fd = log_fd;
    if (fd >= 0) syscall(SYS_fsync, fd);
    synced_at = now;
}
/* The whole card every 10 s: the log's fsync doesn't cover the files beside it, and a power cut left
 * the exFAT allocation bitmap half written. With nothing waiting this costs nothing. */
static void sl_card_sync(uint32_t now)
{
    static uint32_t synced_at;
    /* Unconditional on purpose: log_unsynced is cleared by sl_log_sync(), which
     * runs just before this in the watchdog, so gating on it (tried in 966ba27)
     * would skip the sync almost always. It also covers the card writes that
     * are not log lines at all — settings, thumbnails, history, playlists.
     * A cheap own counter of writes would be the way to narrow it, not the log
     * flag. */
    if (log_held || now - synced_at < 10000) return;
    synced_at = now;
    int fd = log_fd;
    uint32_t t0 = sl_ms();
#ifdef SYS_syncfs
    if (fd >= 0) syscall(SYS_syncfs, fd);
#else
    if (fd >= 0) sync();
#endif
    card_sync_at = t0;
    card_sync_took = sl_ms() - t0;
}
/* the file a database scan is on, for a crash's log and a freeze's line
 * (firmware/target/hosted/crashlog-linux.c calls this from its handler) */
const char *crashlog_note(void)
{
    const char *cur = (const char *)tagcache_get_stat()->curentry;
    return cur && cur[0] ? cur : NULL;
}
/* firmware/target/hosted/system-hosted.c, in its handler: the system asked us to stop. Its line says
 * "restarting", so the next start counts it a clean end (a reboot from a shell sent a report). */
void sloppy_said_stopped(void)
{
    static const char m[] = "power: restarting, the system asked the player to stop\n";
    if (log_fd >= 0) { syscall(SYS_write, log_fd, m, sizeof m - 1); syscall(SYS_fsync, log_fd); }
}
/* the stuck song's file, from the watchdog's own thread: plain calls on the path found before it
 * started. Only the song: the next start adds its size and time (the R1 is off in between). */
static char stuck_os_path[MAX_PATH];
static bool stuck_write(const char *song)
{
    char b[MAX_PATH + 2];
    int n = snprintf(b, sizeof b, "%s\n", song);
    if (n <= 1 || n >= (int)sizeof b) return false;
    int fd = syscall(SYS_open, stuck_os_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = syscall(SYS_write, fd, b, (size_t)n) == n && syscall(SYS_fsync, fd) == 0;
    syscall(SYS_close, fd);
    return ok;
}
static void *sl_watchdog(void *arg)
{
    (void)arg;
    uint32_t told = 0;
    for (;;)
    {
        /* in a pocket, look rarely: four wakes a second cost battery */
        usleep(wallpaper_screen_dark ? 2000000 : 250000);
        uint32_t beat = sl_beat_ms, now = sl_ms();
        if (probe_log_on())
        {
            static uint32_t at;
            if (now - at >= 5000 || (now < at))
            {
                char b[160];
                int n = snprintf(b, sizeof b, "probe: wd alive, at '%s', loop beat %u ms ago, %ld KiB free\n",
                                 sl_at_where, (unsigned)(beat ? now - beat : 0), sl_mem_available_kb());
                if (n > 0 && log_fd >= 0) { syscall(SYS_write, log_fd, b, (size_t)n); syscall(SYS_fsync, log_fd); }
                at = now;
            }
        }
        sl_log_sync(now);
        sl_card_sync(now);
        static bool snapped;
        static int snaps;
        /* signed: the beat set on waking (sl_ms() | 1) can read a millisecond ahead of the clock read here,
         * and the difference, unsigned, would be 49 days */
        if (!beat || (int32_t)(now - beat) < 1000) { told = 0; snapped = false; continue; }
        if (told && now - told < 2000) continue;
        told = now;
        /* Rockbox's threads share one OS thread: name the one holding
         * it (a database scan or the buffering, not always our UI) */
        struct thread_debug_info ti;
        if (thread_get_debug_info(thread_self(), &ti) <= 0) strcpy(ti.name, "?");
        char b[448];
        /* and the clock's own thread: a stalled tick freezes the R1 */
        extern void (*volatile tick_task_now)(void);
        extern volatile unsigned int tick_skipped;
        /* and what was on screen, with the memory */
        char doing[sizeof sl_doing];
        memcpy(doing, sl_doing, sizeof doing);
        doing[sizeof doing - 1] = '\0';
        /* and the message the audio thread is in: this loop waits for it
         * in a play, a stop or a pause */
        long in = sl_audio_in;
        int n = snprintf(b, sizeof b, "[%7ld.%02ld] watchdog: main loop stuck for %u ms in '%s', thread '%s' running, tick task %p, %u ticks put off, doing %s, %ld KiB free, the audio thread %s #%ld for %ld ms\n",
                         current_tick / HZ, current_tick % HZ, (unsigned)(now - beat), sl_at_where, ti.name,
                         (void *)tick_task_now, tick_skipped, doing, sl_mem_available_kb(),
                         in ? "in" : "waiting since", in, (long)(current_tick - sl_audio_in_at) * (1000 / HZ));
        if (n <= 0 || log_fd < 0) continue;
        syscall(SYS_write, log_fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
        /* a scan holding the loop: on which file */
        const char *scan = crashlog_note();
        if (scan)
        {
            n = snprintf(b, sizeof b, "watchdog: the database scan is on %.300s\n", scan);
            if (n > 0) syscall(SYS_write, log_fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
        }
        syscall(SYS_fsync, log_fd);
        if (!snapped && snaps < 8 && now - beat >= 3000)
        {
            snapped = true;
            snaps++;
            pthread_kill(sl_ui_thread, SIGUSR2);
        }
        /* A decoder or a tag reader holding the player 15 s won't let go: note the song, so it is skipped
         * from now on, and restart. Its line says no "restarting": the freeze sends a report. */
        if (now - beat >= 15000 && stuck_os_path[0] && (!strcmp(ti.name, "codec") || !strcmp(ti.name, "audio") || !strcmp(ti.name, "buffering")))
        {
            extern const char *volatile sl_meta_on;
            extern const char *sl_codec_song(void);
            const char *song = strcmp(ti.name, "codec") ? sl_meta_on : sl_codec_song();
            if (song && song[0] == '/' && !scan && stuck_write(song))
            {
                n = snprintf(b, sizeof b, "watchdog: thread '%s' froze on %.300s: skipped from now on, the R1 starts again\n", ti.name, song);
                if (n > 0) syscall(SYS_write, log_fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
                syscall(SYS_fsync, log_fd);
                int fd = log_fd;
#ifdef SYS_syncfs
                if (fd >= 0) syscall(SYS_syncfs, fd);
#endif
                sync();
                reboot(RB_AUTOBOOT);
            }
        }
        /* Stuck in the wait with a key the UI never took: nothing will answer, and holding power cuts it card
         * and all, so restart with the card synced. Only in the wait: a key during a long step is answered after. */
        if (now - beat >= 20000 && !strcmp(sl_at_where, "waiting") && button_queue_count() > 0)
        {
            static const char m[] = "watchdog: stuck in the wait with a key unanswered: restarting\n";
            if (log_fd >= 0) { syscall(SYS_write, log_fd, m, sizeof m - 1); syscall(SYS_fsync, log_fd); }
            int fd = log_fd;
#ifdef SYS_syncfs
            if (fd >= 0) syscall(SYS_syncfs, fd);
#endif
            sync();
            reboot(RB_AUTOBOOT);
        }
    }
    return NULL;
}
#elif defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
static void sl_log_sync(uint32_t now)
{
    static uint32_t synced_at;
    if (!log_unsynced || log_held || (current_tick >= 120 * HZ && now - synced_at < 2000)) return;
    log_unsynced = false;
    int fd = log_fd;
    if (fd >= 0) syscall(SYS_fsync, fd);
    synced_at = now;
}
static pthread_mutex_t m6_cfg_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t m6_cfg_io_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { char buf[16384]; size_t len; bool pending; } m6_cfg_q[2];

#define M6_FILE_Q_MAX 16
static struct {
    char rb_path[MAX_PATH];
    char *buf;
    size_t len;
    bool pending;
    bool remove;
} m6_file_q[M6_FILE_Q_MAX];

static bool sl_atomic_write_sync(const char *rb_path, const void *data, size_t len)
{
    if (!rb_path || !rb_path[0]) return false;
    if (!data)
    {
        remove(rb_path);
        return true;
    }
    char tmp[MAX_PATH + 8];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", rb_path) >= (int)sizeof tmp) return false;
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0640);
    if (fd < 0) return false;
    const char *p = (const char *)data;
    size_t off = 0;
    bool ok = true;
    while (off < len)
    {
        ssize_t wr = write(fd, p + off, len - off);
        if (wr <= 0) { ok = false; break; }
        off += (size_t)wr;
    }
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) < 0) ok = false;
    if (!ok || rename(tmp, rb_path) < 0) { remove(tmp); return false; }
    return true;
}

static bool sl_atomic_write(const char *rb_path, const void *data, size_t len)
{
    if (!rb_path || rb_path[0] != '/' || strlen(rb_path) >= MAX_PATH)
        return false;
    if (log_held || (data && len > 65536))
        return sl_atomic_write_sync(rb_path, data, len);
    char *copy = NULL;
    if (data && len > 0)
    {
        copy = malloc(len);
        if (!copy)
            return sl_atomic_write_sync(rb_path, data, len);
        memcpy(copy, data, len);
    }
    pthread_mutex_lock(&m6_cfg_lock);
    if (log_held)
    {
        pthread_mutex_unlock(&m6_cfg_lock);
        free(copy);
        return sl_atomic_write_sync(rb_path, data, len);
    }
    int slot = -1;
    for (int i = 0; i < M6_FILE_Q_MAX; i++)
    {
        if (m6_file_q[i].pending && !strcmp(m6_file_q[i].rb_path, rb_path))
        { slot = i; break; }
        if (slot < 0 && !m6_file_q[i].pending)
            slot = i;
    }
    if (slot < 0)
    {
        pthread_mutex_unlock(&m6_cfg_lock);
        free(copy);
        return sl_atomic_write_sync(rb_path, data, len);
    }
    free(m6_file_q[slot].buf);
    strlcpy(m6_file_q[slot].rb_path, rb_path, sizeof m6_file_q[slot].rb_path);
    m6_file_q[slot].buf = copy;
    m6_file_q[slot].len = data ? len : 0;
    m6_file_q[slot].remove = (data == NULL);
    m6_file_q[slot].pending = true;
    pthread_mutex_unlock(&m6_cfg_lock);
    return true;
}

static void m6_async_file_write_one(const char *rb_path, const char *data, size_t len, bool do_remove)
{
    const char *root = sl_net_card_root();
    char target[MAX_PATH], tmp[MAX_PATH + 8], gdir[MAX_PATH];
    if (!root || !rb_path[0]) return;
    if (snprintf(target, sizeof target, "%s%s", root, rb_path) >= (int)sizeof target) return;
    if (do_remove)
    {
        (void)syscall(SYS_unlinkat, AT_FDCWD, target, 0);
        return;
    }
    if (snprintf(tmp, sizeof tmp, "%s.tmp", target) >= (int)sizeof tmp) return;
    if (snprintf(gdir, sizeof gdir, "%s" ROCKBOX_DIR "/gabagool", root) < (int)sizeof gdir)
        (void)syscall(SYS_mkdirat, AT_FDCWD, gdir, 0750);
    int fd = (int)syscall(SYS_openat, AT_FDCWD, tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (fd < 0) return;
    size_t off = 0;
    bool ok = true;
    while (off < len)
    {
        ssize_t wr = (ssize_t)syscall(SYS_write, fd, data + off, len - off);
        if (wr <= 0) { ok = false; break; }
        off += (size_t)wr;
    }
    if (ok && syscall(SYS_fsync, fd) != 0) ok = false;
    if (syscall(SYS_close, fd) != 0) ok = false;
    if (!ok || syscall(SYS_renameat, AT_FDCWD, tmp, AT_FDCWD, target) != 0)
        (void)syscall(SYS_unlinkat, AT_FDCWD, tmp, 0);
}

bool m6_async_cfg_enqueue(int slot, const char *data, size_t len)
{
    if (slot < 0 || slot > 1 || !data || !len || len > sizeof m6_cfg_q[0].buf)
        return false;
    if (log_held)
        return false;
    pthread_mutex_lock(&m6_cfg_lock);
    if (log_held)
    {
        pthread_mutex_unlock(&m6_cfg_lock);
        return false;
    }
    memcpy(m6_cfg_q[slot].buf, data, len);
    m6_cfg_q[slot].len = len;
    m6_cfg_q[slot].pending = true;
    pthread_mutex_unlock(&m6_cfg_lock);
    return true;
}

static void m6_async_cfg_write_slot(int slot, const char *data, size_t len)
{
    const char *root = sl_net_card_root();
    const char *rel = slot == 0 ? CONFIGFILE : RESUMEFILE;
    char target[MAX_PATH], tmp[MAX_PATH], lastgood[MAX_PATH];
    if (!root || !len)
        return;
    if (snprintf(target, sizeof target, "%s%s", root, rel) >= (int)sizeof target)
        return;
    if (snprintf(tmp, sizeof tmp, "%s.tmp", target) >= (int)sizeof tmp)
        return;
    if (slot == 0 && snprintf(lastgood, sizeof lastgood, "%s.lastgood", target) >= (int)sizeof lastgood)
        return;
    int fd = (int)syscall(SYS_openat, AT_FDCWD, tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (fd < 0)
        return;
    size_t off = 0;
    bool ok = true;
    while (off < len)
    {
        ssize_t wr = (ssize_t)syscall(SYS_write, fd, data + off, len - off);
        if (wr <= 0) { ok = false; break; }
        off += (size_t)wr;
    }
    if (ok && syscall(SYS_fsync, fd) != 0)
        ok = false;
    if (syscall(SYS_close, fd) != 0)
        ok = false;
    if (!ok)
    {
        (void)syscall(SYS_unlinkat, AT_FDCWD, tmp, 0);
        return;
    }
    if (slot == 0)
    {
        int efd = (int)syscall(SYS_openat, AT_FDCWD, target, O_RDONLY | O_CLOEXEC, 0);
        if (efd >= 0)
        {
            (void)syscall(SYS_close, efd);
            (void)syscall(SYS_unlinkat, AT_FDCWD, lastgood, 0);
            (void)syscall(SYS_renameat, AT_FDCWD, target, AT_FDCWD, lastgood);
        }
    }
    (void)syscall(SYS_unlinkat, AT_FDCWD, target, 0);
    (void)syscall(SYS_renameat, AT_FDCWD, tmp, AT_FDCWD, target);
}

void m6_async_cfg_flush(void)
{
    static char out[16384];
    pthread_mutex_lock(&m6_cfg_io_lock);
    for (int slot = 0; slot < 2; slot++)
    {
        size_t len = 0;
        pthread_mutex_lock(&m6_cfg_lock);
        if (m6_cfg_q[slot].pending)
        {
            len = m6_cfg_q[slot].len;
            memcpy(out, m6_cfg_q[slot].buf, len);
            m6_cfg_q[slot].pending = false;
        }
        pthread_mutex_unlock(&m6_cfg_lock);
        if (len > 0)
            m6_async_cfg_write_slot(slot, out, len);
    }
    for (int i = 0; i < M6_FILE_Q_MAX; i++)
    {
        char path[MAX_PATH];
        char *buf = NULL;
        size_t len = 0;
        bool do_remove = false, has = false;
        pthread_mutex_lock(&m6_cfg_lock);
        if (m6_file_q[i].pending)
        {
            strlcpy(path, m6_file_q[i].rb_path, sizeof path);
            buf = m6_file_q[i].buf;
            len = m6_file_q[i].len;
            do_remove = m6_file_q[i].remove;
            m6_file_q[i].buf = NULL;
            m6_file_q[i].len = 0;
            m6_file_q[i].pending = false;
            m6_file_q[i].remove = false;
            has = true;
        }
        pthread_mutex_unlock(&m6_cfg_lock);
        if (has)
        {
            m6_async_file_write_one(path, buf ? buf : "", len, do_remove);
            free(buf);
        }
    }
    pthread_mutex_unlock(&m6_cfg_io_lock);
}

static void *m6_log_sync_worker(void *arg)
{
    /* static, never on the 64 KiB thread stack */
    static char drain[65536];
    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 15);
    for (;;)
    {
        usleep(wallpaper_screen_dark ? 2000000 : 250000);
        unsigned dn = 0;
        int fd = -1;
        if (log_lock_take())
        {
            if (!log_held && log_fd >= 0 && m6_log_qn)
            {
                dn = m6_log_qn;
                memcpy(drain, m6_log_q, dn);
                m6_log_qn = 0;
                fd = log_fd;
            }
            pthread_mutex_unlock(&log_lock);
        }
        if (fd >= 0 && dn > 0)
            (void)syscall(SYS_write, fd, drain, dn);
        sl_log_sync(sl_ms());
        if (!log_held)
            m6_async_cfg_flush();
        if (__atomic_exchange_n(&m6_saved_song_unsynced, 0, __ATOMIC_ACQ_REL))
        {
            const char *root = sl_net_card_root();
            char real_saved[MAX_PATH];
            if (root && snprintf(real_saved, sizeof real_saved, "%s%s", root, SAVED_FILE) < (int)sizeof real_saved)
            {
                int sfd = syscall(SYS_openat, AT_FDCWD, real_saved, O_RDONLY | O_CLOEXEC, 0);
                if (sfd >= 0)
                {
                    syscall(SYS_fsync, sfd);
                    syscall(SYS_close, sfd);
                }
            }
        }
        if (__atomic_exchange_n(&m6_pet_unsynced, 0, __ATOMIC_ACQ_REL))
        {
            const char *root = sl_net_card_root();
            char real_pet[MAX_PATH];
            if (root && snprintf(real_pet, sizeof real_pet, "%s%s", root, PET_FILE) < (int)sizeof real_pet)
            {
                int pfd = syscall(SYS_openat, AT_FDCWD, real_pet, O_RDONLY | O_CLOEXEC, 0);
                if (pfd >= 0)
                {
                    syscall(SYS_fsync, pfd);
                    syscall(SYS_close, pfd);
                }
            }
        }
    }
    return NULL;
}
#else
static bool sl_atomic_write(const char *rb_path, const void *data, size_t len)
{
    if (!rb_path || !rb_path[0]) return false;
    if (!data)
    {
        remove(rb_path);
        return true;
    }
    char tmp[MAX_PATH + 8];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", rb_path) >= (int)sizeof tmp) return false;
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0640);
    if (fd < 0) return false;
    const char *p = (const char *)data;
    size_t off = 0;
    bool ok = true;
    while (off < len)
    {
        ssize_t wr = write(fd, p + off, len - off);
        if (wr <= 0) { ok = false; break; }
        off += (size_t)wr;
    }
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) < 0) ok = false;
    if (!ok || rename(tmp, rb_path) < 0) { remove(tmp); return false; }
    return true;
}
#endif

/* A Mac writes its Spotlight index and file-event log to the card on its own; unplugged before those
 * land, the exFAT needs repair. These two keep both off the card; remade at every start if gone. */
/* The card turned read-only: Linux does that to an exFAT it finds damaged,
 * and every save fails after ("Error accessing playlist control file").
 * Said once, in words, from any thread: the UI's periodic pass shows it. */
static volatile int sl_card_err;
static bool sl_card_err_told;
void sloppy_card_error(int err)
{
    if (err == EROFS && !sl_card_err) sl_card_err = err;
}
static void sl_card_error_note(void)
{
    if (!sl_card_err || sl_card_err_told) return;
    sl_card_err_told = true;
    sl_log("card: read-only (errno %d): asking for a check", sl_card_err);
    notify_ex(NS_SYSTEM, NOTE_WARN, 0, NA_NONE, "card",
              sl_tr("Your SD card needs a quick check. Connect it to a computer and run First Aid (Mac) or chkdsk (Windows): see \"Look after your card\" in the guide."));
}
#ifndef SL_CARD_ROOT
#define SL_CARD_ROOT ""   /* the card is the R1's / */
#endif
static void sl_card_guards(void)
{
    /* and the Games folder with its note: the release zip carries no Games
     * folder, so a "Replace" while copying an update over can't take the
     * user's cartridges with it */
    static const char note[] =
        "Super Mario Bros.\n\n"
        "GabagoolOS has a Game Boy Color player built in. Super Mario Bros. Deluxe is the\n"
        "Game Boy Color edition of Super Mario Bros. Put your own cartridge file here, named\n\n"
        "    mario.gbc\n\n"
        "and open Arcade > Super Mario Bros. on the player.\n";
    static const struct { const char *path; const char *text; } files[] = {
        { SL_CARD_ROOT "/.metadata_never_index", "" }, { SL_CARD_ROOT "/.fseventsd/no_log", "" },
        { SL_CARD_ROOT "/Games/Put mario.gbc here.txt", note },
    };
    mkdir(SL_CARD_ROOT "/.fseventsd");
    DIR *gd = opendir(SL_CARD_ROOT "/Games");
    bool games = gd != NULL;
    if (gd) closedir(gd);
    mkdir(SL_CARD_ROOT "/Games");
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++)
    {
        if (file_exists(files[i].path)) continue;
        if (files[i].text[0] && games) continue;   /* the user's own Games folder: the note only once, in a new one */
        int fd = open(files[i].path, O_WRONLY | O_CREAT, 0666);
        if (fd >= 0) { write(fd, files[i].text, strlen(files[i].text)); close(fd); }
        else { sl_log("card: %s not made, errno %d", files[i].path, errno); sloppy_card_error(errno); }
    }
}
/* New players start in Theme 1; an existing config keeps its look. It holds only non-defaults, so each
 * setting it doesn't name gets the old default written now. Settings stays tiles where SL_RELEASE_16
 * wrote the file, a list otherwise. Runs once, so a later default change sticks. */
#define SL_RELEASE_16 "created by rockbox 6508b51e3"
static void sl_looks_keep(void)
{
    static const struct { const char *cfg; void *p; bool is_bool; int old; } was[] = {
        { "sloppy theme:", &global_settings.sloppy_theme, false, 0 },
        { "sloppy accent color:", &global_settings.sloppy_accent_color, false, 0x72d8cd },
        { "sloppy wallpaper color:", &global_settings.sloppy_wall_color, false, 0x053a4f },
        { "sloppy home wallpaper:", &global_settings.sloppy_home_wallpaper, false, 0 },
        { "sloppy lock wallpaper:", &global_settings.sloppy_lock_wallpaper, false, 0 },
        { "sloppy lock player art:", &global_settings.sloppy_lock_player, false, 0 },
        { "sloppy now playing vinyl:", &global_settings.sloppy_np_vinyl, false, 0 },
        { "sloppy now playing style:", &global_settings.sloppy_np_style, false, 0 },
        { "sloppy text size:", &global_settings.sloppy_text_size, false, 0 },
        { "sloppy rounded corners:", &global_settings.sloppy_round_corners, false, 0 },
        { "sloppy skull icon:", &global_settings.sloppy_skull_icon, true, 0 },
        { "sloppy home style:", &global_settings.sloppy_home_style, false, 0 },
        { "sloppy big icons:", &global_settings.sloppy_big_icons, false, 0 },
    };
    static char cfg[16384];
    if (global_settings.sloppy_looks_kept) return;
    int n = 0, fd = open(CONFIGFILE, O_RDONLY);
    if (fd >= 0) { n = read(fd, cfg, sizeof cfg - 1); close(fd); }
    if (n > 0)
    {
        cfg[n] = '\0';
        for (unsigned i = 0; i < ARRAYLEN(was); i++)
            if (!strstr(cfg, was[i].cfg))
            {
                if (was[i].is_bool) *(bool *)was[i].p = was[i].old != 0;
                else *(int *)was[i].p = was[i].old;
            }
        if (!strstr(cfg, "sloppy settings layout:")) global_settings.sloppy_settings_tiles = strstr(cfg, SL_RELEASE_16) ? 1 : 0;
    }
    else global_settings.sloppy_recall_asked = 1;   /* a new player has lost no plays */
    global_settings.sloppy_looks_kept = 1;
    sl_log("looks: %s", n > 0 ? "kept as they were before 1.6.1" : "a new player, Theme 1");
    settings_save();
}

static void sloppy_run(void)
{
    static bool inited;
    want_classic = false;
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    /* first: it syncs the log, so boot's lines cost the UI no fsync. It
     * holds its fire until the main loop beats (sl_beat_ms 0). */
    static bool watching;
    if (!watching)
    {
        watching = true;
        signal(SIGPIPE, SIG_IGN);        /* a closed connection is an error to read, as it is on every other socket */
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sigfillset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sa.sa_sigaction = sl_stuck_snapshot;
        sigaction(SIGUSR2, &sa, NULL);
        sl_ui_thread = pthread_self();
        sl_ui_stack_top = (uintptr_t)&sa;
        const char *os = handle_special_dirs(STUCK_SONG, 0, stuck_os_path, sizeof stuck_os_path);
        if (os != stuck_os_path) strlcpy(stuck_os_path, os, sizeof stuck_os_path);
        pthread_t wd;
        if (pthread_create(&wd, NULL, sl_watchdog, NULL) == 0) { pthread_detach(wd); log_sync_thread = true; }
    }
#elif defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    static bool m6_log_watching;
    if (!m6_log_watching)
    {
        m6_log_watching = true;
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) == 0)
        {
            pthread_attr_setstacksize(&attr, 64 * 1024);
            pthread_t lt;
            if (pthread_create(&lt, &attr, m6_log_sync_worker, NULL) == 0)
            {
                pthread_detach(lt);
                log_sync_thread = true;
            }
            pthread_attr_destroy(&attr);
        }
    }
#endif
    static bool erase_checked;           /* first: an erase asked for happens before anything of ours is read */
    if (!erase_checked)
    {
        erase_checked = true;
        sloppy_boot_trace("run: erase check");
        er_boot();
        sloppy_boot_trace("run: update check");
        sl_ota_boot();          /* then a swap cut short is finished */
        sl_addon_boot();
        sloppy_boot_trace("run: card guards");
        sl_card_guards();
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
        /* Two malloc pools at most, not one per thread that ever allocated: each worker's own pool kept
         * its pages, and a long session left the R1 short of memory. */
        mallopt(M_ARENA_MAX, 2);
#endif
        sloppy_boot_trace("run: lag load");
        lag_load();
        sl_looks_keep();         /* before anything is built in a look */
        picks_start();
        gp.on = file_exists(ROCKBOX_DIR "/gabagool/perf-trace");   /* measuring on a player */
        sloppy_boot_trace("run: log");
    }
    sl_log("GabagoolOS start, Rockbox up for %ld.%02lds", current_tick / HZ, current_tick % HZ);

    touchscreen_set_mode(TOUCHSCREEN_POINT);   /* we do our own gestures */
    FOR_NB_SCREENS(i)
        viewportmanager_theme_enable(i, false, NULL);
    lcd_set_viewport(NULL);

    if (!inited)
    {
        inited = true;
        lv_core_init();

        struct dim d = { W, W };
        aa_slot = playback_claim_aa_slot(&d);
        np_img_buf = malloc(W * W * 2);

        sloppy_boot_mark("rockbox");
        sl_art_init();
        sloppy_boot_mark("covers");
        settings_startup();
#ifdef FIIO_M6_LINUX
        m6_charge_apply(true);
#endif
        sloppy_boot_mark("startup");
        styles_retheme();                /* the settings are read by now */
        sl_lock_init(sl_ms());
        home_intro_ms = sl_lock_enabled() ? 0 : 60;  /* the tiles rush in as the splash dissolves */
        home_page();
        home_intro_ms = 0;
        sloppy_boot_mark("home");
        mini_build();
        np_build();
        statusbar_build();
        statusbar_update();
        devhud_show(global_settings.sloppy_dev_overlay);
        sloppy_boot_mark("players");
        if (sl_lock_enabled() && !sl_quiet_start)
        {
            sl_power_begin();
            if (splash) lv_obj_move_foreground(splash);
        }
        else
            splash_in_front();           /* the status bar was made after it, and stood over your picture for 0.4 s */
        lv_refr_now(disp);
        sloppy_boot_mark("drawn");
        splash_fade_out();
        lv_timer_create(bootlogo_tick, 3000, NULL);   /* once the start has settled */
        lv_timer_create(start_copy_tick, 5000, NULL);
        lv_timer_set_repeat_count(lv_timer_create(sg_start_tick, 8000, NULL), 1);   /* the start GIFs, once each */
        lv_timer_create(usblogo_tick, 3000, NULL);    /* and the USB picture after it */
        lv_timer_create(offlogo_tick, 3000, NULL);    /* and the turn-off screen's */
        lv_timer_create(picks_tick, 5000, NULL);
        sv_pic_prep();                        /* Your pictures, after it */
        if (sl_trouble_start) lv_timer_set_repeat_count(lv_timer_create(trouble_note_tick, 3000, NULL), 1);
        if (!sl_quiet_start) sfx_play(SFX_SYS_BOOT);
        log_boot_times();
        log_start_facts();

        lib_options_apply();
        lib_epoch++;
        lib_state = lib_begin();
        if (lib_state == SL_LIB_FAILED) lib_failed();
        sl_art_reset();
        sl_log("library: %s", lib_state == SL_LIB_LOADING ? (lib_read_db ? "reading database" : "reading library.bin") :
               lib_state == SL_LIB_NO_DB ? "no database yet" : "could not read");
        /* No usable database yet. On hosted builds the tagcache only
         * reports "ready" about a second after init, so wait for its
         * verdict before deciding the card needs a first scan. */
        if (lib_state == SL_LIB_LOADING)
            banner_show();
        if (!sl_timer_off("periodic")) lv_timer_create(periodic, 250, NULL);
        if (!sl_timer_off("wallpaper")) lv_timer_create(wallpaper_tick, 33, NULL);   /* ~30 fps live wallpaper */
        snow_init();
        lv_timer_create(qp_warmup, 1200, NULL);
        if (!sl_timer_off("coin")) lv_timer_create(coin_warm, 100, NULL);       /* Flip a Coin's faces, while idle */
        lv_timer_create(up_boot_scan, 8000, NULL);   /* an update at the card's top, once the start has settled */
    }
    else tone_apply_all();               /* back from Classic, whose menus set the EQ and tone their own way */
    lv_obj_invalidate(lv_screen_active());

    if (!sl_power_running)
        sl_power_begin();
    else if (sl_power.mode == SL_POWER_LOCKED && sl_power_overlay)
    {
        lv_obj_move_to_index(sl_power_overlay, -1);
        if (splash) lv_obj_move_foreground(splash);
    }
    sl_flip_apply(global_settings.sloppy_flip == 1);   /* ours only: classic Rockbox gets the panel upright */
#if defined(HAVE_HIBY_BLUETOOTH) && !defined(SIMULATOR)
    hiby_bt_volume_by_ui = true;         /* sl_bt_volume_follow sends it; classic Rockbox's route does */
#endif
    bool art_pending = true;
    /* A loop pass that holds the UI for half a second, or a wait that
     * oversleeps, is noted with where the time went: touch, drawing and
     * USB all wait on this loop. */
    static const char *const lap_names[] = { "keys", "library", "power", "drawing", "covers" };
    static int stall_lines;
    static uint64_t last_beat;      /* the heartbeat's last line: it never goes quiet */
    static int ui_drawn;            /* the first frame was drawn by this UI */
    /* A temporary probe of where the loop stops: threads, state, timers. */
    static unsigned probe_passes;
    while (!want_classic)
    {
        uint64_t lap_at = sl_perf_now_us(), lap_start = lap_at;
        sl_beat_ms = sl_ms();
        SL_AT("keys");
        if (bl_loops == 2 && !ui_drawn)
        {
            ui_drawn = 1;
            /* The old /m6-ready-ui hook is gone: nothing creates that file, the
             * exec always failed with _exit(127), and the player runs as PID 1
             * of its own pid namespace, so the unreaped child could never be
             * re-parented away and stayed a zombie for the whole session.
             * Readiness is already reported by M6_DISPLAY_READY and
             * M6_PRESENT, which the launcher and the logs actually use. */
        }
        uint32_t lap_us[5] = { 0 };
#define LAP(i) do { uint64_t t_ = sl_perf_now_us(); lap_us[i] += (uint32_t)(t_ - lap_at); lap_at = t_; } while (0)
        long btn;
        /* Phone remote is opt-in on hardware (Settings > Wi-Fi > Remote); in
         * simulator or when M6_REMOTE_AUTOSTART=1 is explicitly set for tests,
         * auto-start it once. */
        if (!m6_remote_once) {
            const char *ra = getenv("M6_REMOTE_AUTOSTART");
            if (ra && !strcmp(ra, "1")) m6_remote_once = true;
        }
        if (m6_remote_once) { m6_remote_once = false; rm_set(1); }
        m6_cmd_poll();
        while ((btn = sl_flip_key(button_get(false))) != BUTTON_NONE)
        {
            touch_wake_event(btn, button_get_data());
            handle_button(btn);
        }
        sl_bt_volume_follow();
        LAP(0);
        SL_AT("library");

        static uint32_t next_lib_step_ms;
        if (lib_state == SL_LIB_LOADING &&
            (!next_lib_step_ms || (int32_t)(sl_ms() - next_lib_step_ms) >= 0))
        {
            static long next_banner;
            /* Bound database I/O to one small batch per display interval.
             * The main loop can otherwise run many batches between LVGL frames. */
            next_lib_step_ms = sl_ms() + LV_DEF_REFR_PERIOD;
            uint64_t step_at = sl_perf_now_us();
            lib_state = sl_lib_step(12);
            uint32_t step_us = (uint32_t)(sl_perf_now_us() - step_at);
            if (step_us > lib_step_max_us) lib_step_max_us = step_us;
            if (sl_lib_scanning()) lib_read_db = true;
            if (TIME_AFTER(current_tick, next_banner))
            {
                next_banner = current_tick + HZ / 4;
                /* library.bin did not hold, so the database is read: that takes a while */
                if (!lib_banner && sl_lib_scanning() && db_update_state != DBU_LOADING) banner_show();
                banner_update();
            }
            if (lib_state != SL_LIB_LOADING)
            {
                lib_epoch++;
                sl_log("library read finished: %d songs, %d albums in %u ms from %s, its longest step %u ms%s%s",
                       sl_lib.n_tracks, sl_lib.n_albums, (unsigned)(sl_ms() - lib_read_at),
                       lib_read_db ? "the database" : "library.bin", (unsigned)(lib_step_max_us / 1000),
                       lib_state == SL_LIB_FAILED && sl_lib_read_why()[0] ? "; failed: " : "",
                       lib_state == SL_LIB_FAILED ? sl_lib_read_why() : "");
                sl_art_reset();
                cf_art_flush();
                /* the library's one entry: "Updating your library" done, or failed */
                if (lib_state == SL_LIB_FAILED) lib_failed();
                else lib_retries = 0;
                if (lib_state != SL_LIB_FAILED && db_update_tell)
                {
                    char b[48];
                    snprintf(b, sizeof b, "Library updated · %d songs", sl_lib.n_tracks);
                    notify_ex(NS_LIBRARY, NOTE_INFO, 0, NA_MUSIC, "library", b);
                }
                db_update_tell = false;
                banner_hide();
            }
        }
        else if (lib_state == SL_LIB_FAILED && lib_retry_ms && (int32_t)(sl_ms() - lib_retry_ms) >= 0)
        {
            lib_retry_ms = 0;
            lib_epoch++;
            lib_state = lib_begin();
            sl_log("library: read again: %s", lib_state == SL_LIB_LOADING ? "reading" : lib_state == SL_LIB_NO_DB ? "no database yet" : "could not read");
            if (lib_state == SL_LIB_LOADING) banner_show();
            else if (lib_state == SL_LIB_FAILED) lib_failed();
        }
        else if (lib_state == SL_LIB_NO_DB)
        {
            static long next_lib_check;
            if (TIME_AFTER(current_tick, next_lib_check))
            {
                static unsigned int rebuild_before;
                static long db_wait_until;
                next_lib_check = current_tick + HZ / 2;
                /* the database's own word first: a start-up commit still
                 * writing must not be wiped by a rebuild; 60 s if it never says */
                if (!db_wait_until) db_wait_until = current_tick + 60 * HZ;
                nolib_update();
                bool tc_usable = tagcache_is_usable();
                /* an empty but valid db also needs the first scan */
                bool tc_empty = tc_usable && tagcache_get_stat()->total_entries == 0;
                if (!lib_first_scan && (!tc_usable || tc_empty) &&
                    (tagcache_is_fully_initialized() || TIME_AFTER(current_tick, db_wait_until)))
                {
                    lib_first_scan = true;
                    rebuild_before = tagcache_rebuilds_done;
                    sl_log("no music database: starting the first scan");
                    if (!nolib) nolib_build();
                    tagcache_rebuild();
                }
#ifdef HAVE_SLOPPY_UI
                fprintf(stderr, "tc: NO_DB clk=%ld usable=%d empty=%d started=%d done=%u\n",
                        (long)current_tick, (int)tc_usable, (int)tc_empty,
                        (int)lib_first_scan, tagcache_rebuilds_done);
#endif
                if (tagcache_is_usable() && (!lib_first_scan || tagcache_rebuilds_done != rebuild_before))
                {
                    lib_epoch++;
                    lib_state = lib_begin();
                    sl_log("database ready: %s", lib_state == SL_LIB_NO_DB ? "still empty" : lib_read_db ? "reading it" : "reading library.bin");
                    if (lib_state != SL_LIB_NO_DB && nolib) { lv_obj_delete(nolib); nolib = nolib_txt = NULL; }
                    if (lib_state == SL_LIB_LOADING) banner_show();
                }
            }
        }

        LAP(1);
        SL_AT("power");
        sl_power_tick();
        sl_power_finish_wake();
        LAP(2);
        SL_AT("lvgl");
        uint64_t handler_started = sl_perf.name || dev_hud.bar || gp.on ? sl_perf_now_us() : 0;
        lv_timer_slowest_ms = 0;
        lv_timer_slowest_cb = NULL;
        uint32_t wait = lv_timer_handler();
        if (handler_started)
        {
            uint32_t took = (uint32_t)(sl_perf_now_us() - handler_started);
            sl_perf_sample(handler_started, took);
            devhud_busy(took);
            gp_pass(touch_down_since != 0, took, sl_doing);
        }
        sl_power_finish_wake();
        LAP(3);
        static uint32_t next_art_ms;
        uint32_t now = sl_ms();
        db_quiet_hold(now);
        /* the artists and genres one by one, made while nothing moves so
         * Music and Artists open without making them first */
        if (!wallpaper_screen_dark && lib_state == SL_LIB_READY && g_state == G_IDLE && !anims_moving() && now - last_touch_ms > 1200
            && !tg_current() && !sl_music_low())
        {
            SL_AT("artists and genres");
            tg_ready();
        }
        /* Covers are made while nothing moves: a second after a touch, or
         * in Cover Flow as soon as the row has come to rest */
        if (!wallpaper_screen_dark && lib_state == SL_LIB_READY && g_state == G_IDLE &&
            !anims_moving() && (now - last_touch_ms > 1200 || cf_settled()) &&
            (!next_art_ms || (int32_t)(now - next_art_ms) >= 0))
        {
            /* A cover can take 1.5 s and the decoder runs only while this loop waits. With music on it goes
             * first: no step under a second buffered, and a gap after each step as long as the step. */
            bool playing = is_playing();
            if (playing && sl_music_low())
                next_art_ms = now + 250;
            else
            {
                uint64_t art_from = cfm.on ? sl_perf_now_us() : 0;
                SL_AT("art step");
                art_pending = sl_art_step();
                if (art_from) cfm_add(&cfm.art_step, (uint32_t)(sl_perf_now_us() - art_from));
                uint32_t took = sl_ms() - now;
                /* an album with the cover thread is collected as soon as it is made */
                if ((sl_abs_busy() || sl_sub_busy() || sl_pod_busy() || sl_ota_busy()) && !sl_art_urgent())
                    next_art_ms = sl_ms() + 1000;
                else
                    next_art_ms = sl_ms() + (sl_art_busy() ? 30 : playing && took > 150 ? took : 150);
            }
        }
        /* Wait in whole kernel ticks for the next LVGL timer or a key. While something moves, a timer due
         * within a tick is yielded for to keep frames on time; idle, round the wait up. Spinning on
         * yield() kept a core busy. */
        LAP(4);
#undef LAP
        if (cfm.on) cfm_add(&cfm.loop_other, lap_us[0] + lap_us[1] + lap_us[2]);
        SL_AT("waiting");
        {
            int worst = 0;
            for (int i = 1; i < 5; i++) if (lap_us[i] > lap_us[worst]) worst = i;
            if (sl_pass_slept) sl_pass_slept = false;   /* the sleep's own time: logged by it */
            else if (lap_at - lap_start >= 500000 && stall_lines < 30)
            {
                stall_lines++;
                sl_log("stall: loop pass %u ms, mostly %s (%u ms); slowest timer %p (%u ms)", (unsigned)((lap_at - lap_start) / 1000),
                       lap_names[worst], (unsigned)(lap_us[worst] / 1000), lv_timer_slowest_cb, (unsigned)lv_timer_slowest_ms);
            }
            else if (lap_start - last_beat >= ((wallpaper_screen_dark && !probe_log_on()) ? 300000000u : 30000000u))
            {
                last_beat = lap_start;
                sl_log("beat: %u ms into the run, state %d, %u loops, %u quits", (unsigned)(lap_start / 1000),
                       (int)g_state, (unsigned)bl_loops, (unsigned)shot_taken);
            }
            else lag_pass((uint32_t)((lap_at - lap_start) / 1000), lap_names[worst], lap_us[worst] / 1000);
        }
        lag_audio();
        heard_poll();
        bool busy = lv_anim_count_running() > 0 || g_state != G_IDLE;
        /* Idle with the screen on and no finger down: stop reading the
         * touch panel 60 times a second. A touch posts a button event,
         * which wakes the wait below and the reading resumes at once. */
        bool deep = !busy && !wallpaper_screen_dark && lib_state == SL_LIB_READY && !art_pending &&
                    touch_idle(now);
        bl_loops++;
        m6_last_wait = wait;
        if (wallpaper_screen_dark) touch_dark_poll();
        /* With the touch reader stopped, a timer still due within two
         * frames is a page drawing its own animation (a canvas, a ticker):
         * keep its frames on time rather than rounded up to whole ticks. */
        if (deep && wait != LV_NO_TIMER_READY && wait < 34) busy = true;
        long cap = deep ? HZ / 10 : HZ / 20;
        m6_cmd_poll();                 /* the touched cmd file, from this loop: the
                                        * classic one below is not the one running */
        if (probe_log_on() && !(++m6_cmd_ticks % 20))
            sl_log("probe: pass %u, g_state %d, wait %u, deep %d, anims %d, %s",
                   (unsigned)bl_loops, (int)g_state, (unsigned)wait, (int)deep,
                   (int)lv_anim_count_running(), sl_at_where);
        if (wallpaper_screen_dark) cap = lib_state == SL_LIB_LOADING ? 1 : !sl_tap_wake_on() ? HZ : dark_tap_armed ? HZ / 50 : HZ / 20;  /* nothing is drawn; the panel is looked at, faster after a first tap, unless Double tap to wake is off */
        long ticks = wait == LV_NO_TIMER_READY ? cap :
                     busy ? (long)wait * HZ / 1000 : ((long)wait * HZ + 999) / 1000;
        if (ticks > cap) ticks = cap;
        if (wallpaper_screen_dark && ticks < cap) ticks = cap;   /* never busier than before */
        /* A start or skip waiting for its sound, a cover being made, or under a second buffered: the
         * decoders run only while this loop waits, so sleep as long as this pass drew, never only yield */
        uint32_t drew_ms = (uint32_t)((lap_at - lap_start) / 1000);
        if (heard_waiting() || playback_cover_owed() || sl_music_low())
        {
            long need = (long)drew_ms * HZ / 1000;
            if (need < 2) need = 2;
            if (need > HZ / 10) need = HZ / 10;
            if (ticks < need) ticks = need;
        }
        if (sl_idle_rest && ticks < 20) ticks = 20;
        /* While building or committing the music database on screen, give the
         * cooperative tagcache thread ~90% of CPU instead of redrawing the
         * spinner 60 times a second (20 FPS stays smooth and scans full speed). */
        if ((nolib || tagcache_committing()) && !wallpaper_screen_dark && ticks < HZ / 20)
            ticks = HZ / 20;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
        {
            extern void m6_tick_set_idle(bool idle);
            /* Coalesce 100 Hz -> 10 Hz while the panel is dark and settled,
             * including wired and Bluetooth playback (pcm-m6.c paces both on
             * its own monotonic thread; fades keep 100 Hz). */
            bool tick_idle = wallpaper_screen_dark && sl_idle_rest &&
                             !dark_tap_armed && !lv_anim_count_running() &&
                             !pcmbuf_fading() && !heard_waiting();
            m6_tick_set_idle(tick_idle);
        }
        /* During active gestures or animations on M6, avoid coarse 10 ms tick
         * quantization (and 100% CPU yield() spinning when wait < 10 ms) by
         * polling the touchscreen fd for the exact millisecond wait.
         * Never block the cooperative OS thread in poll() while tagcache is
         * building or committing, or the scanner is starved to ~1 track/s. */
        if (busy && !wallpaper_screen_dark && !sl_idle_rest &&
            !nolib && db_update_state != DBU_SCANNING && !tagcache_committing() &&
            !heard_waiting() && !(is_playing() && pcmbuf_is_lowdata()) &&
            wait != LV_NO_TIMER_READY && wait > 0 && wait < 25)
        {
            uint64_t wait_from = sl_perf_now_us();
            m6_touch_wait_ms(wait);
            uint64_t waited = sl_perf_now_us() - wait_from;
            heard_pass(drew_ms, (uint32_t)(waited / 1000));
            sl_cmd_tap_release();
        }
        else
#endif
        if (ticks < 1)
        {
            yield();
            heard_pass(drew_ms, 0);
        }
        else
        {
            lag_wait_begin();
            uint64_t wait_from = sl_perf_now_us();
            long btn = sl_flip_key(button_get_w_tmo((int)ticks));
            uint64_t waited = sl_perf_now_us() - wait_from;
            heard_pass(drew_ms, (uint32_t)(waited / 1000));
            if (waited >= (uint64_t)ticks * 1000000u / HZ + 1000000u && stall_lines < 30)
            {
                stall_lines++;
                sl_log("stall: asked to wait %ld ms, slept %u ms", ticks * 1000 / HZ,
                       (unsigned)(waited / 1000));
            }
            else lag_wait((uint32_t)(ticks * 1000 / HZ), (uint32_t)(waited / 1000));
            sl_cmd_tap_release();
            if (btn != BUTTON_NONE) {
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
                extern void m6_tick_set_idle(bool idle);
                m6_tick_set_idle(false);
#endif
                touch_wake_event(btn, button_get_data());
                handle_button(btn);
            }
        }
    }

#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    {
        extern void m6_tick_set_idle(bool idle);
        m6_tick_set_idle(false);
    }
#endif
    sl_power_end();
    tagcache_hold_scan(false);               /* nothing here holds the library check from now on */
    sl_flip_apply(false);
    sl_btrx_shutdown();
#if defined(HAVE_HIBY_BLUETOOTH) && !defined(SIMULATOR)
    hiby_bt_volume_by_ui = false;
#endif
    nw_stop(NULL);
#if defined(HIBY_R1) && !defined(SIMULATOR)
    if (!usb_out_device()) usb_out_sleep();   /* the port's turns end here: open to a computer or a charger, not left looking for earphones */
#endif
    hist_flush();
    notes_flush();
    nw_flush();
    sl_log("leaving for classic Rockbox");
    /* hand the screen back to Rockbox */
    touchscreen_set_mode(global_settings.touch_mode);
    FOR_NB_SCREENS(i)
        viewportmanager_theme_enable(i, true, NULL);
    sl_beat_ms = 0;                      /* the watchdog: nothing of ours runs now, nothing is stuck */
}
/* GabagoolOS, and a classic Rockbox program (Doom) when one is asked for:
 * once it quits, GabagoolOS again, where it was. Classic Rockbox itself
 * ends it (main.c goes on to the classic menus). */
void sloppy_main(void)
{
    if (getenv("SLOPPY_QUIET_START")) { sl_quiet_start = true; unsetenv("SLOPPY_QUIET_START"); }
    for (;;)
    {
        sloppy_run();
        if (!want_plugin) return;
        sl_log("arcade: %s %s", want_plugin, want_plugin_arg ? want_plugin_arg : "");
        touchscreen_set_mode(TOUCHSCREEN_BUTTON);   /* Doom steers by the 3 x 3 grid */
        plugin_load(want_plugin, want_plugin_arg);
        want_plugin = want_plugin_arg = NULL;
        sl_log("arcade: back from the classic program");
    }
}
