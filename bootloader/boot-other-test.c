/* Mac test of the R1 boot menu (the Gabagool Launcher). Run it with
 * bootloader/boot-other-test.sh: that makes the pretend card (TEST_CARD) and
 * the empty Rockbox headers this file stands in for.
 *
 * hibyos_linux.c is compiled into this file whole, so the launcher, the way
 * a choice is kept and the way back from another OS are the real code.
 * Faked: the screen (frames are looked at, not shown), the buttons and the
 * finger (a script of presses and touches, fed through the real touch
 * reader as input events), the clock, and every "become another program"
 * call, which ends the scene and is recorded instead. An OS's start.sh is
 * really run, by /bin/sh. */
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#define SO_QUICK 2                 /* seconds, so a scene can outlast it */
#include "sloppy_boot_other.h"     /* before the fakes: so_run really forks and execs */
static void st_open(void);
static int st_poll(int w, int h, int *x, int *y);
#include "sloppy_boot_touch.h"

/* ---- what the Rockbox headers would have given ---- */
#define HIBY_R1
typedef unsigned short fb_data;
#define FB_RGBPACK(r, g, b) ((fb_data)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define LCD_RGBPACK FB_RGBPACK
#define HZ 100
#define LCD_WIDTH 480
#define LCD_HEIGHT 800
#define PIVOT_ROOT TEST_CARD
#define BOOTFILE "rockbox.r1"
#define MODEL_NAME "HiBy R1"
#define DEFAULT_BRIGHTNESS_SETTING 70
#define BUTTON_NONE   0
#define BUTTON_POWER  0x01
#define BUTTON_RIGHT  0x04
#define BUTTON_LEFT   0x08
#define BUTTON_UP     0x10
#define BUTTON_DOWN   0x20
#define BUTTON_TOUCH  0x40
#define BUTTON_MAIN   0x7d
#define BUTTON_REL    0x02000000
#define BUTTON_REPEAT 0x04000000
#define TIME_BEFORE(a, b) ((long)(b) - (long)(a) > 0)
#define TIME_AFTER(a, b)  ((long)(b) - (long)(a) < 0)
struct bitmap { int unused; };
static const struct bitmap bm_hibyicon, bm_rockboxicon, bm_toolsicon;   /* only other players draw these */
static const char rbversion[] = "test";
static long current_tick;

/* ---- the scene: a script of presses and touches, what was drawn, how it ended ---- */
enum { S_BTN, S_WAIT, S_FRAME, S_DOWN_ROW, S_DOWN_XY, S_MOVE_XY, S_UP };
static struct { int kind, a, b; } script[96];
static int script_n, script_at;
static int held;                   /* button_status() says this, a few times */
static int held_calls;
static jmp_buf scene_end;
static char ended_how[32], ended_path[512], ended_arg[64], ended_arg2[SO_NAME_MAX];
static int frames, frames_other_failed;
static int last_scr = -1, last_n, last_row, last_mode;   /* of the last launcher frame */
static const fb_data *seen_frame;
static bool lit_forever;

static void step(int kind, int a, int b) { script[script_n].kind = kind; script[script_n].a = a; script[script_n++].b = b; }
static void press(int b) { step(S_BTN, b, 0); }
static void wait_ticks(int t) { step(S_WAIT, t, 0); }
/* a finger on row k of the next list drawn, and off again. S_FRAME holds
 * the script until that list is up: a list starts by forgetting touches
 * left over from the screen before, and the lit row a tap leaves behind is
 * drawn on the old one. */
static void tap(int k) { step(S_FRAME, 0, 0); step(S_DOWN_ROW, k, 0); step(S_UP, 0, 0); }

static int button_get_w_tmo(int ticks)
{
    if (current_tick > 20 * 60 * HZ)
    {
        printf("    stuck: twenty minutes of menu and nothing chosen\n");
        exit(1);
    }
    if (script_at < script_n && script[script_at].kind == S_BTN)
        return script[script_at++].a;
    if (script_at < script_n && script[script_at].kind == S_WAIT)
    {
        current_tick += script[script_at++].a;
        return BUTTON_NONE;
    }
    current_tick += ticks;
    return BUTTON_NONE;
}
static int button_get(bool block) { (void)block; return BUTTON_NONE; }
static int button_status(void) { return held_calls-- > 0 ? held : BUTTON_NONE; }
static void button_clear_queue(void) {}
static void button_init(void) {}
static void fake_sleep(int ticks) { current_tick += ticks; }

/* the finger, as the panel's input events through the real reader */
static void row_middle(int k, int *x, int *y);
static bool frame_due;
static void st_open(void) {}
static int st_poll(int w, int h, int *x, int *y)
{
    if (script_at >= script_n)
        return ST_NONE;
    int kind = script[script_at].kind, a = script[script_at].a, b = script[script_at].b;
    if (kind == S_FRAME)
        frame_due = true;          /* asked while it waits: the next list drawn is the one */
    if (kind != S_DOWN_ROW && kind != S_DOWN_XY && kind != S_MOVE_XY && kind != S_UP)
        return ST_NONE;
    script_at++;
    if (kind == S_DOWN_ROW)
        row_middle(a, &a, &b);
    if (kind == S_UP)
    {
        st_feed(ST_EV_ABS, ST_ABS_MT_ID, -1, w, h, x, y);
        st_feed(ST_EV_KEY, ST_BTN_TOUCH, 0, w, h, x, y);
    }
    else
    {
        if (kind != S_MOVE_XY)
            st_feed(ST_EV_ABS, ST_ABS_MT_ID, 7, w, h, x, y);
        st_feed(ST_EV_ABS, ST_ABS_MT_X, a, w, h, x, y);
        st_feed(ST_EV_ABS, ST_ABS_MT_Y, b, w, h, x, y);
        if (kind != S_MOVE_XY)
            st_feed(ST_EV_KEY, ST_BTN_TOUCH, 1, w, h, x, y);
    }
    return st_feed(ST_EV_SYN, 0, 0, w, h, x, y);
}

static void lcd_bitmap(const fb_data *src, int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; seen_frame = src; }
static void lcd_update(void);
static void lcd_clear_display(void) {}
static void lcd_set_foreground(unsigned c) { (void)c; }
static void lcd_getstringsize(const char *s, int *w, int *h) { (void)s; if (w) *w = 8; if (h) *h = 8; }
static void lcd_putsxy(int x, int y, const char *s) { (void)x; (void)y; (void)s; }
static void lcd_putsf(int x, int y, const char *fmt, ...) { (void)x; (void)y; (void)fmt; }
static void lcd_init(void) {}
static void font_init(void) {}
static void system_init(void) {}
static void core_allocator_init(void) {}
static void kernel_init(void) {}
static void paths_init(void) {}
static void backlight_init(void) {}
static void backlight_set_brightness(int b) { (void)b; }
static void backlight_set_timeout(int s) { lit_forever = s == 0; }
static void system_reboot(void) { strcpy(ended_how, "reboot"); longjmp(scene_end, 1); }
static void power_off(void) { strcpy(ended_how, "power off"); longjmp(scene_end, 1); }

/* mount, cp, wifi_down.sh and the like: none of it happens here */
static int fake_system(const char *cmd) { (void)cmd; return 0; }
/* hibyos_linux.c creates its files without saying their mode */
static int fake_open(const char *path, int flags, ...) { return open(path, flags, 0644); }
static bool no_self;               /* pretend the menu can't be started again */
static int fake_execl(const char *path, const char *arg0, ...)
{
    va_list ap;
    if (no_self)
    {
        errno = ENOENT;
        return -1;
    }
    va_start(ap, arg0);
    const char *a1 = va_arg(ap, const char *);
    const char *a2 = a1 ? va_arg(ap, const char *) : NULL;
    va_end(ap);
    strcpy(ended_how, "execl");
    snprintf(ended_path, sizeof ended_path, "%s", path);
    snprintf(ended_arg, sizeof ended_arg, "%s", a1 ? a1 : "");
    snprintf(ended_arg2, sizeof ended_arg2, "%s", a2 ? a2 : "");
    longjmp(scene_end, 1);
}
static int fake_execve(const char *path, char *const argv[], char *const envp[])
{
    (void)argv; (void)envp;
    strcpy(ended_how, "execve");
    snprintf(ended_path, sizeof ended_path, "%s", path);
    longjmp(scene_end, 1);
}
static int fake_execvp(const char *path, char *const argv[])
{
    (void)argv;
    strcpy(ended_how, "execvp");
    snprintf(ended_path, sizeof ended_path, "%s", path);
    longjmp(scene_end, 1);
}

#define system   fake_system
#define open     fake_open
#define execl    fake_execl
#define execve   fake_execve
#define execvp   fake_execvp
#define sleep    fake_sleep
#define main     boot_main
#include "hibyos_linux.c"
#undef main
#undef open
#undef system
#undef sleep

static void row_middle(int k, int *x, int *y)
{
    *x = sb_hits[k].x + sb_hits[k].w / 2;
    *y = sb_hits[k].y + sb_hits[k].h / 2;
}

/* What the frame on screen is: one of the launcher's lists (the drawing
 * code says which, how many rows and the chosen one), or the "couldn't
 * start" screen. */
static void lcd_update(void)
{
    static fb_data failed[SB_W * SB_H];
    static bool have;
    if (seen_frame != sb_frame)
        return;
    frames++;
    if (sb_scr >= 0)
    {
        last_scr = sb_scr;
        last_n = sb_n;
        last_row = sb_sel;
        if (sb_scr == SB_MAIN)
            last_mode = main_sel;
        sb_scr = -1;                          /* until a list is drawn again */
        if (frame_due && script_at < script_n && script[script_at].kind == S_FRAME)
            script_at++;
        frame_due = false;
        return;
    }
    if (!have)
    {
        static fb_data keep[SB_W * SB_H];
        memcpy(keep, sb_frame, sizeof keep);
        sb_draw_other();
        memcpy(failed, sb_frame, sizeof failed);
        memcpy(sb_frame, keep, sizeof keep);
        have = true;
    }
    if (!memcmp(sb_frame, failed, sizeof failed))
        frames_other_failed++;
}

/* ---- the pretend card ---- */
static void put(const char *rel, const char *text)
{
    char path[1024];
    snprintf(path, sizeof path, TEST_CARD "/%s", rel);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}
static bool get(const char *rel, char *buf, size_t n)
{
    char path[1024];
    snprintf(path, sizeof path, TEST_CARD "/%s", rel);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t got = fread(buf, 1, n - 1, f);
    buf[got] = '\0';
    fclose(f);
    return true;
}
/* an OS folder with this start.sh */
static void os(const char *name, const char *start)
{
    char rel[1024];
    mkdir(TEST_CARD "/" SO_FOLDER, 0755);
    snprintf(rel, sizeof rel, TEST_CARD "/" SO_FOLDER "/%s", name);
    mkdir(rel, 0755);
    snprintf(rel, sizeof rel, SO_FOLDER "/%s/" SO_START, name);
    put(rel, start);
}
static void card_reset(int others)
{
    static const char *const names[] = { "Alpha", "beta", "Gamma", "delta", "Epsilon" };
    if (system("rm -rf " TEST_CARD " && mkdir -p " TEST_CARD "/.rockbox/sloppy")) exit(1);
    put(".rockbox/" BOOTFILE, "not a real program");
    for (int i = 0; i < others; i++)
        os(names[i], "exit 0\n");
}
static void saved_mode(int mode)
{
    FILE *f = fopen(TEST_CARD "/.rockbox/rb_bl_mode.txt", "wb");
    fwrite(&mode, sizeof mode, 1, f);
    fclose(f);
}
static int read_saved_mode(void)
{
    int mode = -1;
    FILE *f = fopen(TEST_CARD "/.rockbox/rb_bl_mode.txt", "rb");
    if (f) { if (fread(&mode, sizeof mode, 1, f) != 1) mode = -1; fclose(f); }
    return mode;
}

/* Runs the boot menu program until it becomes something else. other: started
 * again to run that OS folder. */
static void boot(const char *other)
{
    char *argv[] = { "/usr/bin/bootloader.rb", other ? OTHER_ARG : NULL, (char *)other, NULL };
    ended_how[0] = ended_path[0] = ended_arg[0] = ended_arg2[0] = '\0';
    sb_scr = -1;                              /* no list drawn yet */
    if (!setjmp(scene_end))
        boot_main(other ? 3 : 1, argv);
}
static void menu(void) { held = BUTTON_DOWN; held_calls = 1; }   /* Volume Down held at power-on */

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)
#define ROCKBOX_STARTED (!strcmp(ended_how, "execve") && !strcmp(ended_path, "/tmp/" BOOTFILE))
#define HIBY_STARTED (!strcmp(ended_how, "execvp") && strstr(ended_path, "open_hiby_bootloader"))

/* ---- scenes; each runs in its own process, as a boot would ---- */

static void scene_straight_in(void)
{
    card_reset(2);
    boot(NULL);
    CHECK(ROCKBOX_STARTED);
    CHECK(frames == 0);                       /* no menu on an ordinary start */
}

static void scene_three_rows(void)
{
    card_reset(0);
    menu();
    press(BUTTON_DOWN);                       /* HiBy Player */
    press(BUTTON_DOWN);                       /* Tools */
    press(BUTTON_DOWN);                       /* around to GabagoolOS */
    press(BUTTON_UP);                         /* Tools */
    press(BUTTON_UP);                         /* HiBy Player */
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(last_scr == SB_MAIN && last_n == 3);
    CHECK(last_mode == BOOT_OF);
    CHECK(HIBY_STARTED);
    CHECK(read_saved_mode() == BOOT_OF);
    CHECK(lit_forever);                       /* the screen stays on while it waits */
}

static void scene_it_waits(void)              /* nothing starts on its own */
{
    card_reset(0);
    saved_mode(BOOT_ROCKBOX);                 /* the old menu gave this one second */
    menu();
    wait_ticks(100 * HZ);
    press(BUTTON_DOWN);
    press(BUTTON_POWER);
    boot(NULL);
    CHECK(current_tick >= 100 * HZ);
    CHECK(HIBY_STARTED);                      /* still there to be told, after 100 s */
}

static void scene_left_alone(void)
{
    card_reset(1);
    menu();
    boot(NULL);
    CHECK(!strcmp(ended_how, "power off"));
    CHECK(current_tick >= 120 * HZ && current_tick < 130 * HZ);
    CHECK(read_saved_mode() == -1);           /* nothing was chosen */
}

static void scene_tap(void)
{
    card_reset(0);
    menu();
    tap(1);
    boot(NULL);
    CHECK(last_mode == BOOT_OF);              /* the row lit under the finger */
    CHECK(HIBY_STARTED);
    CHECK(read_saved_mode() == BOOT_OF);
}

static void scene_slide_off(void)             /* down on a row, off it, up: nothing starts */
{
    card_reset(0);
    menu();
    step(S_FRAME, 0, 0);
    step(S_DOWN_ROW, 1, 0);
    step(S_MOVE_XY, 240, 790);
    step(S_UP, 0, 0);
    wait_ticks(HZ);
    press(BUTTON_UP);                         /* from HiBy Player, where the finger went down */
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(ROCKBOX_STARTED);
}

static void scene_others(void)
{
    card_reset(2);                            /* Alpha, beta */
    os("empty", "");                          /* a start.sh with nothing in it: not an OS */
    mkdir(TEST_CARD "/" SO_FOLDER "/.hidden", 0755);
    put(SO_FOLDER "/.hidden/" SO_START, "exit 0\n");
    put(SO_FOLDER "/" SO_START, "exit 0\n");  /* loose in the folder: not one either */
    menu();
    press(BUTTON_DOWN);                       /* HiBy Player */
    press(BUTTON_DOWN);                       /* Other OSes */
    press(BUTTON_RIGHT);                      /* its list: Alpha, beta, Back */
    press(BUTTON_DOWN);                       /* beta */
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(other_count == 2 && !strcmp(other_names[0], "Alpha") && !strcmp(other_names[1], "beta"));
    CHECK(last_mode == BOOT_OTHER);
    CHECK(last_scr == SB_OTHERS && last_n == 3 && last_row == 1);
    CHECK(!strcmp(ended_how, "execl"));       /* the menu starts itself again... */
    CHECK(!strcmp(ended_path, "/usr/bin/bootloader.rb"));
    CHECK(!strcmp(ended_arg, OTHER_ARG) && !strcmp(ended_arg2, "beta"));   /* ...to run that folder */
    CHECK(read_saved_mode() == BOOT_OTHER);
}

static void scene_others_by_touch(void)       /* into the list, Back, in again, the first one */
{
    card_reset(5);                            /* more than fit: the first three by name */
    menu();
    tap(2);                                   /* Other OSes */
    tap(3);                                   /* Back */
    tap(2);
    tap(0);
    boot(NULL);
    CHECK(other_count == 3);
    CHECK(!strcmp(other_names[0], "Alpha") && !strcmp(other_names[1], "beta") && !strcmp(other_names[2], "delta"));
    CHECK(last_scr == SB_OTHERS && last_n == 4);
    CHECK(!strcmp(ended_how, "execl") && !strcmp(ended_arg2, "Alpha"));
}

static void scene_other_ends_at_once(void)
{
    card_reset(2);
    os("beta", "echo started in $(basename \"$PWD\")\necho oops >&2\nexit 3\n");
    saved_mode(BOOT_OTHER);
    press(BUTTON_TOUCH);                      /* a tap leaves the "couldn't start" screen... */
    step(S_DOWN_XY, 240, 420);                /* ...and isn't a tap on the row that comes up under it */
    step(S_UP, 0, 0);
    wait_ticks(30 * HZ);
    press(BUTTON_RIGHT);
    boot("beta");
    char log[256] = "";
    CHECK(get(SO_FOLDER "/beta/" SO_LOG, log, sizeof log));
    CHECK(strstr(log, "started in beta") && strstr(log, "oops"));
    CHECK(frames_other_failed > 0);
    CHECK(last_scr == SB_MAIN && last_n == 4);
    CHECK(last_mode == BOOT_ROCKBOX);         /* GabagoolOS is offered, and waits to be chosen */
    CHECK(current_tick >= 30 * HZ);
    CHECK(ROCKBOX_STARTED);
}

static void scene_other_ran_a_while(void)
{
    card_reset(1);
    os("Alpha", "sleep 3\n");                 /* longer than SO_QUICK */
    saved_mode(BOOT_OTHER);
    press(BUTTON_RIGHT);
    boot("Alpha");
    CHECK(frames_other_failed == 0);          /* it worked: no complaint */
    CHECK(last_scr == SB_MAIN && last_mode == BOOT_ROCKBOX);
    CHECK(ROCKBOX_STARTED);
}

static void scene_other_gone(void)            /* chosen last time, folder since removed */
{
    card_reset(0);
    saved_mode(BOOT_OTHER);
    menu();
    press(BUTTON_NONE);
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(last_n == 3);
    CHECK(last_mode == BOOT_ROCKBOX);
    CHECK(ROCKBOX_STARTED);
}

static void scene_bad_saved_mode(void)
{
    card_reset(1);
    saved_mode(77);
    menu();
    press(BUTTON_NONE);
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(last_mode == BOOT_ROCKBOX);
    CHECK(ROCKBOX_STARTED);
}

static void scene_cannot_restart(void)        /* the menu can't start itself again */
{
    card_reset(1);
    no_self = true;
    menu();
    tap(2);                                   /* Other OSes */
    tap(0);                                   /* the one there */
    press(BUTTON_RIGHT);                      /* leave the "couldn't start" screen */
    press(BUTTON_RIGHT);
    boot(NULL);
    CHECK(frames_other_failed > 0);
    CHECK(last_mode == BOOT_ROCKBOX);
    CHECK(ROCKBOX_STARTED);
}

static void scene_its_own_update(void)        /* an OS's updater leaves r1.upt at the card's top */
{
    char buf[64] = "";
    /* it ends normally: the file is in its folder when the launcher is back */
    card_reset(2);
    os("beta", "echo new image > ../../r1.upt\nsleep 3\n");
    put(SO_FOLDER "/beta/" SO_UPT, "old image\n");
    press(BUTTON_RIGHT);
    boot("beta");
    CHECK(ROCKBOX_STARTED);
    CHECK(get(SO_FOLDER "/beta/" SO_UPT, buf, sizeof buf) && !strcmp(buf, "new image\n"));
    CHECK(get(SO_FOLDER "/beta/" SO_UPT_OLD, buf, sizeof buf) && !strcmp(buf, "old image\n"));
    CHECK(!get(SO_UPT, buf, sizeof buf));                 /* nothing left for recovery to flash */
    CHECK(!get(SO_FOLDER "/" SO_MARK, buf, sizeof buf));
}

static void scene_update_then_restart(void)   /* it restarted the player itself: caught at the next start */
{
    char buf[64] = "";
    card_reset(2);
    so_mark(TEST_CARD, OTHER_DIR, "Alpha");               /* as left when Alpha was started */
    put(SO_UPT, "alpha's new image\n");                   /* and what its updater downloaded */
    boot(NULL);                                           /* an ordinary power-on */
    CHECK(ROCKBOX_STARTED && frames == 0);
    CHECK(get(SO_FOLDER "/Alpha/" SO_UPT, buf, sizeof buf) && !strcmp(buf, "alpha's new image\n"));
    CHECK(!get(SO_UPT, buf, sizeof buf));
}

static void scene_not_its_update(void)        /* an r1.upt that isn't an OS's is left where it is */
{
    char buf[64] = "";
    /* there before the OS ran, untouched by it: GabagoolOS's own boot menu update, say */
    card_reset(1);
    put(SO_UPT, "the boot menu update\n");
    os("Alpha", "sleep 3\n");
    press(BUTTON_RIGHT);
    boot("Alpha");
    CHECK(get(SO_UPT, buf, sizeof buf) && !strcmp(buf, "the boot menu update\n"));
    CHECK(!get(SO_FOLDER "/Alpha/" SO_UPT, buf, sizeof buf));
    /* no OS was running at all */
    CHECK(!so_catch(TEST_CARD, OTHER_DIR));
    /* the mark names a folder that isn't an OS any more */
    so_mark(TEST_CARD, OTHER_DIR, "gone");
    put(SO_UPT, "something newer\n\n");
    CHECK(!so_catch(TEST_CARD, OTHER_DIR));
    CHECK(get(SO_UPT, buf, sizeof buf));
    CHECK(!get(SO_FOLDER "/" SO_MARK, buf, sizeof buf));  /* and the mark is used up */
}

static void scene_tools(void)
{
    card_reset(0);
    menu();
    tap(2);                                   /* Tools */
    step(S_FRAME, 0, 0);
    wait_ticks(300 * HZ);                     /* its list never turns the player off */
    press(BUTTON_DOWN);                       /* ADB stop */
    tap(7);                                   /* Back, to the launcher */
    tap(2);
    tap(4);                                   /* Restart */
    boot(NULL);
    CHECK(last_scr == SB_TOOLLIST && last_n == SB_TOOL_ROWS);
    CHECK(current_tick >= 300 * HZ);
    CHECK(!strcmp(ended_how, "reboot"));
}

static void scene_folders(void)
{
    char names[SO_MAX][SO_NAME_MAX];
    card_reset(0);
    CHECK(so_list(OTHER_DIR, names) == 0);    /* no folder at all */
    mkdir(OTHER_DIR, 0755);
    CHECK(so_list(OTHER_DIR, names) == 0);
    os("Cr\xc3\xa8me br\xc3\xbbl\xc3\xa9" "e", "exit 0\n");
    os("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d", "exit 0\n");       /* letters the menu has no glyphs for */
    mkdir(OTHER_DIR "/dir-for-a-script", 0755);
    mkdir(OTHER_DIR "/dir-for-a-script/" SO_START, 0755);      /* start.sh must be a file */
    char longname[80] = "";
    for (int i = 0; i < 70; i++) strcat(longname, "x");        /* longer than a name may be */
    os(longname, "exit 0\n");
    CHECK(so_list(OTHER_DIR, names) == 2);
    other_find();
    CHECK(other_count == 1 && !strcmp(other_names[0], "Cr\xc3\xa8me br\xc3\xbbl\xc3\xa9" "e"));
    CHECK(!so_has(OTHER_DIR, "") && !so_has(OTHER_DIR, ".") && !so_has(OTHER_DIR, "..") && !so_has(OTHER_DIR, "a/b"));
    CHECK(so_run(OTHER_DIR, "no-such-folder") < SO_QUICK);
    CHECK(so_run(OTHER_DIR, "../.rockbox") < SO_QUICK);
    CHECK(so_run(OTHER_DIR, "") < SO_QUICK);
}

static void scene_finger(void)                /* the touch reader, event by event */
{
    int x = -1, y = -1;
#define FEED(t, c, v) st_feed(t, c, v, SB_W, SB_H, &x, &y)
    /* a panel that says touched with a key */
    CHECK(FEED(ST_EV_ABS, ST_ABS_MT_X, 100) == ST_NONE);
    CHECK(FEED(ST_EV_ABS, ST_ABS_MT_Y, 300) == ST_NONE);
    CHECK(FEED(ST_EV_KEY, ST_BTN_TOUCH, 1) == ST_NONE);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_DOWN && x == 100 && y == 300);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_NONE);                  /* nothing new */
    CHECK(FEED(ST_EV_ABS, ST_ABS_MT_Y, 340) == ST_NONE);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_MOVE && x == 100 && y == 340);
    CHECK(FEED(ST_EV_KEY, ST_BTN_TOUCH, 0) == ST_NONE);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_UP && y == 340);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_NONE);
    /* one that only gives the contact a number, and takes it away */
    FEED(ST_EV_ABS, ST_ABS_MT_ID, 12);
    FEED(ST_EV_ABS, ST_ABS_X, 9999);                          /* off the glass: kept on it */
    FEED(ST_EV_ABS, ST_ABS_Y, -5);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_DOWN && x == SB_W - 1 && y == 0);
    FEED(ST_EV_ABS, ST_ABS_MT_ID, -1);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_UP);
    /* lifted before it was ever read: no tap is left over after a flush */
    FEED(ST_EV_KEY, ST_BTN_TOUCH, 1);
    FEED(ST_EV_SYN, 0, 0);
    st_flush(SB_W, SB_H);
    FEED(ST_EV_ABS, ST_ABS_MT_X, 50);
    CHECK(FEED(ST_EV_SYN, 0, 0) == ST_NONE);
#undef FEED
}

static void scene_text(void)
{
    /* every width asked for is kept, whatever the bytes */
    static const char *lines[] = {
        "Other firmware", "A name far too long for the card it has to fit on, by a lot",
        "\xc3", "\xe2\x80", "\xf0\x9f\x8e\xb5 notes", "\x80\x80\x80", "", " ", "\xc3\xa9\xc3\xa9\xc3\xa9",
    };
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++)
        for (int maxw = 0; maxw <= 320; maxw += 40)
        {
            int w = sb_text(&sb_f_title, lines[i], 100, 300, maxw, sb_white, sb_bg, true);
            int dots = (sb_glyph_of(&sb_f_title, 0x2026)->adv16 + 15) / 16;
            if (w > (maxw > dots ? maxw : dots)) printf("    line %zu at %d: %d wide\n", i, maxw, w);
            CHECK(w <= (maxw > dots ? maxw : dots));
            CHECK(sb_text(&sb_f_small, lines[i], 470, 790, maxw, sb_white, sb_bg, true) >= 0);   /* off the edges */
        }
    CHECK(sb_text(&sb_f_title, "ab", 0, 0, 999, sb_white, sb_bg, false) ==
          (sb_glyph_of(&sb_f_title, 'a')->adv16 + sb_glyph_of(&sb_f_title, 'b')->adv16 + 15) / 16);
    /* every list: a finger anywhere on a row finds it, rows don't share a
     * point, and nothing above or below the list is a row */
    const char *names[3] = { lines[0], lines[1], lines[4] };
    for (int scr = 0; scr < 5; scr++)
    {
        if (scr == 0) sb_draw_main(BOOT_ROCKBOX, 0);
        else if (scr == 1) sb_draw_main(BOOT_OTHER, 3);
        else if (scr == 2) sb_draw_others(names, 3, 1);
        else if (scr == 3) sb_draw_others(names, 1, 0);
        else sb_draw_tools(3, "HiBy R1  a version line far too long to fit under the list of tools, cut short");
        for (int k = 0; k < sb_n; k++)
        {
            CHECK(sb_hits[k].h >= 44 && sb_hits[k].w >= 400);              /* a finger's worth */
            CHECK(sb_hit_at(sb_hits[k].x, sb_hits[k].y) == k);
            CHECK(sb_hit_at(sb_hits[k].x + sb_hits[k].w - 1, sb_hits[k].y + sb_hits[k].h - 1) == k);
        }
        CHECK(sb_hit_at(240, sb_hits[0].y - 1) == -1 && sb_hit_at(240, 0) == -1);
        CHECK(sb_hit_at(240, sb_hits[sb_n - 1].y + sb_hits[sb_n - 1].h) == -1 && sb_hit_at(240, SB_H - 1) == -1);
        CHECK(sb_hits[sb_n - 1].y + sb_hits[sb_n - 1].h <= 752);           /* clear of the line at the foot */
    }
}

static const struct { const char *name; void (*run)(void); } scenes[] = {
    { "an ordinary start goes straight to GabagoolOS", scene_straight_in },
    { "no other OS: three rows, walked with Volume, started with Next", scene_three_rows },
    { "it waits: 100 s on, nothing has started by itself", scene_it_waits },
    { "left alone for two minutes, the player turns off", scene_left_alone },
    { "a tap on a row starts it", scene_tap },
    { "a finger that slides off a row starts nothing", scene_slide_off },
    { "other OSes: a fourth row, their list by name, and the one chosen is run", scene_others },
    { "by touch: into the list, Back, in again; only three are listed", scene_others_by_touch },
    { "it ends at once: told so, then GabagoolOS offered, and the tap isn't reused", scene_other_ends_at_once },
    { "it ran a while: back to the launcher, GabagoolOS offered", scene_other_ran_a_while },
    { "chosen last time but the folder is gone", scene_other_gone },
    { "a nonsense saved choice", scene_bad_saved_mode },
    { "the menu can't start itself again", scene_cannot_restart },
    { "an OS's own update file goes into its folder, the old one kept", scene_its_own_update },
    { "the OS restarted the player itself: its update is taken in at the next start", scene_update_then_restart },
    { "an update file that isn't an OS's stays where it is", scene_not_its_update },
    { "Tools: its list by touch, no turning off while it is up", scene_tools },
    { "what counts as an OS folder", scene_folders },
    { "the touch reader, event by event", scene_finger },
    { "text cut to width, odd bytes, and where a finger lands on every list", scene_text },
};

int main(void)
{
    int bad = 0;
    for (size_t i = 0; i < sizeof scenes / sizeof *scenes; i++)
    {
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0)
        {
            scenes[i].run();
            fflush(stdout);
            _exit(failures ? 1 : 0);
        }
        int st;
        waitpid(pid, &st, 0);
        bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        printf("%s  %s\n", ok ? "PASS" : "FAIL", scenes[i].name);
        bad += !ok;
    }
    printf("%d of %zu passed\n", (int)(sizeof scenes / sizeof *scenes) - bad, sizeof scenes / sizeof *scenes);
    return bad ? 1 : 0;
}
