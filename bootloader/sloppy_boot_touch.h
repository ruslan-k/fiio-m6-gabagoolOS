/* The R1's touchscreen, for the boot menu.
 *
 * The boot menu is built without Rockbox's touchscreen code, so it reads the
 * panel's input device itself, beside the button driver (each reader of an
 * input device gets every event). The panel reports screen pixels, as the
 * interface it starts relies on too.
 *
 * st_feed() is plain C, so bootloader/boot-other-test.sh runs it on a Mac;
 * only the device reading below it is Linux's. */
#ifndef SLOPPY_BOOT_TOUCH_H
#define SLOPPY_BOOT_TOUCH_H
#include <stdbool.h>

enum { ST_NONE, ST_DOWN, ST_MOVE, ST_UP };

/* the input event numbers used here (linux/input-event-codes.h) */
#define ST_EV_SYN 0
#define ST_EV_KEY 1
#define ST_EV_ABS 3
#define ST_BTN_TOUCH 0x14a
#define ST_ABS_X 0x00
#define ST_ABS_Y 0x01
#define ST_ABS_MT_X 0x35
#define ST_ABS_MT_Y 0x36
#define ST_ABS_MT_ID 0x39

static struct
{
    int fd;
    int x, y;            /* the last place reported */
    bool now, down;      /* touched in the report being read, and as last told */
    bool moved;
} st = { -1, 0, 0, false, false, false };

/* One input event. A finished report gives ST_DOWN, ST_MOVE or ST_UP and
 * the place, kept inside a w by h screen; everything else gives ST_NONE. */
static int st_feed(unsigned type, unsigned code, int value, int w, int h, int *x, int *y)
{
    if (type == ST_EV_ABS && (code == ST_ABS_X || code == ST_ABS_MT_X))
    {
        st.x = value;
        st.moved = true;
    }
    else if (type == ST_EV_ABS && (code == ST_ABS_Y || code == ST_ABS_MT_Y))
    {
        st.y = value;
        st.moved = true;
    }
    else if (type == ST_EV_ABS && code == ST_ABS_MT_ID)
        st.now = value >= 0;
    else if (type == ST_EV_KEY && code == ST_BTN_TOUCH)
        st.now = value != 0;
    else if (type == ST_EV_SYN && code == 0)
    {
        int ev = st.now && !st.down ? ST_DOWN : !st.now && st.down ? ST_UP :
                 st.now && st.moved ? ST_MOVE : ST_NONE;
        st.down = st.now;
        st.moved = false;
        *x = st.x < 0 ? 0 : st.x >= w ? w - 1 : st.x;
        *y = st.y < 0 ? 0 : st.y >= h ? h - 1 : st.y;
        return ev;
    }
    return ST_NONE;
}

#ifdef __linux__
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <linux/input.h>
#include <sys/ioctl.h>

/* Finds the panel: the first input device that reports a touch position. */
static void st_open(void)
{
    for (int i = 0; i < 8 && st.fd < 0; i++)
    {
        char path[32];
        unsigned long bits[ABS_MAX / (8 * sizeof(long)) + 1] = { 0 };
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof bits), bits) >= 0 &&
            (bits[ABS_MT_POSITION_X / (8 * sizeof(long))] >> (ABS_MT_POSITION_X % (8 * sizeof(long))) & 1))
            st.fd = fd;
        else
            close(fd);
    }
}

/* The next thing the finger did, ST_NONE when there is nothing waiting. */
static int st_poll(int w, int h, int *x, int *y)
{
    struct input_event ev;
    while (st.fd >= 0 && read(st.fd, &ev, sizeof ev) == (int)sizeof ev)
    {
        int got = st_feed(ev.type, ev.code, ev.value, w, h, x, y);
        if (got != ST_NONE)
            return got;
    }
    return ST_NONE;
}
#endif

/* Forgets what is waiting and any finger still down, so a tap that left one
 * screen can't choose something on the next. */
static void st_flush(int w, int h)
{
    int x, y;
    while (st_poll(w, h, &x, &y) != ST_NONE) {}
    st.now = st.down = st.moved = false;
}
#endif
