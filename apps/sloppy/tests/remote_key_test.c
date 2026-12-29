/* The keys of USB-C earphones and Bluetooth headphones, from the kernel's
 * events to the presses the interface gets (button-devinput.c, button-r1.c),
 * and what a held volume key does (sloppy_volhold.h). The times are those a
 * test R1 wrote down on Dec 26: a press and its release 2 ms apart, held a
 * new press every 172 to 174 ms, read every 10 ms. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>

#define HZ 100
#define BUTTON_NEED_DEV_INPUT_ID
#define TIME_AFTER(a, b) ((long)(b) - (long)(a) < 0)
static long current_tick = 1000;
#include "button-target.h"

static int pipes[8][2];
static int fake_open(const char *path, int flags)
{
    int n = path[strlen(path) - 1] - '0';
    (void)flags;
    if (pipes[n][0] <= 0) return -1;
    fcntl(pipes[n][0], F_SETFL, O_NONBLOCK);
    return dup(pipes[n][0]);
}
/* pulled out: the kernel says there is something to read and that the device is gone, both for good, and every read fails */
static int dead = -1, dead_reads;
static int fake_poll(struct pollfd *p, nfds_t n, int ms);
static ssize_t fake_read(int fd, void *b, size_t n);
#define open fake_open
#define poll(p, n, ms) fake_poll(p, n, ms)
#define read(fd, b, n) fake_read(fd, b, n)
#include "button-devinput.c"
#undef open
#undef poll
#undef read
static int fake_poll(struct pollfd *p, nfds_t n, int ms)
{
    int r = poll(p, n, ms);
    if (dead >= 0 && dead < (int)n && p[dead].fd >= 0)
    {
        if (!p[dead].revents) r++;
        p[dead].revents = POLLIN | POLLHUP | POLLERR;
    }
    return r;
}
static ssize_t fake_read(int fd, void *b, size_t n)
{
    if (dead < 0 || fd != poll_fds[dead].fd) return read(fd, b, n);
    assert(++dead_reads < 100);          /* it goes round for ever: no touch, no keys */
    errno = ENODEV;
    return -1;
}
#include "button-r1.c"
#include "sloppy_volhold.h"

static void key(int dev, int code, int value)
{
    struct input_event e = { 0, 0, EV_KEY, code, value }, syn = { 0, 0, EV_SYN, SYN_REPORT, 0 };
    assert(write(pipes[dev][1], &e, sizeof e) == sizeof e && write(pipes[dev][1], &syn, sizeof syn) == sizeof syn);
}
/* n clicks, every ms, each down for so long; phase: where in the 10 ms between two looks the first one falls.
 * How many presses were seen; the longest one goes to *held, in ms */
static int clicks(int dev, int code, int button, int n, int every, int down, int phase, int *held)
{
    int seen = 0, was = 0, len = 0;
    *held = 0;
    for (int t = 0; t < n * every + 300; t++)
    {
        int at = t - phase;
        if (at >= 0 && at / every < n)
        {
            if (at % every == 0) key(dev, code, 1);
            if (at % every == down) key(dev, code, 0);
        }
        if (t % 10 == 9)
        {
            current_tick++;
            int now = button_read_device() & button;
            if (now && !was) { seen++; len = 0; }
            if (now) { len += 10; if (len > *held) *held = len; }
            was = now;
        }
    }
    assert(!was);
    return seen;
}
#define PASS(s) printf("PASS: %s\n", s)

/* a hold of so many ms: the steps moved, the most in one go to *go */
static int hold(int dir, int ms, int every, bool repeats, int step, int late, int *go)
{
    static struct sl_vol_hold h;
    static uint32_t now = 5000;
    uint32_t seen = 0;
    int sum = 0;
    *go = 0;
    now += 3000;
    for (int t = 0; t < ms; t += t || !repeats ? every : 300)
    {
        uint32_t at = now + t + (t % 3 == 1 ? late : 0);   /* the screen was busy: this one and those behind it come late */
        if (at < seen) at = seen;
        seen = at;
        int n = sl_vol_hold_move(&h, dir, repeats && t, at, step);
        assert(n >= 0 && n % step == 0 && (repeats || n >= step));
        sum += n; if (n > *go) *go = n;
    }
    now += ms;
    return sum;
}

int main(void)
{
    static const struct { int code, button; } keys[] = {
        { KEY_PLAYPAUSE, BUTTON_PLAY }, { KEY_PLAYCD, BUTTON_PLAY }, { KEY_PAUSECD, BUTTON_PLAY }, { KEY_NEXTSONG, BUTTON_NEXT },
        { KEY_PREVIOUSSONG, BUTTON_PREV }, { KEY_VOLUMEUP, BUTTON_UP }, { KEY_VOLUMEDOWN, BUTTON_DOWN },
    };
    int held, go;
    assert(!pipe(pipes[2]) && !pipe(pipes[4]));
    button_init_device();

    int missed = 0;
    for (unsigned k = 0; k < sizeof keys / sizeof keys[0]; k++)
        for (int phase = 0; phase < 10; phase++)
            missed += 20 - clicks(4, keys[k].code, keys[k].button, 20, 173, 2, phase, &held);
    printf("clicks of 2 ms: %d of %d missed\n", missed, (int)(sizeof keys / sizeof keys[0]) * 200);
    assert(!missed && held <= 80);
    PASS("every click of the earphones counts, once, wherever it falls between two looks");

    for (int phase = 0; phase < 10; phase++)
    {
        assert(clicks(4, KEY_PLAYPAUSE, BUTTON_PLAY, 5, 400, 120, phase, &held) == 5 && held >= 120 && held <= 190);
        assert(clicks(4, KEY_NEXTSONG, BUTTON_NEXT, 1, 1500, 1200, phase, &held) == 1 && held >= 1200 && held <= 1270);
        assert(clicks(2, KEY_VOLUMEUP, BUTTON_UP, 3, 300, 100, phase, &held) == 3 && held <= 110);
    }
    PASS("a key that is really held stays held, and the player's own keys are as they were");

    key(4, KEY_NEXTSONG, 1); key(4, KEY_NEXTSONG, 0); current_tick++; assert(button_read_device() & BUTTON_NEXT);
    key(4, KEY_NEXTSONG, 1);
    for (int i = 0; i < 100; i++) { current_tick++; assert(button_read_device() & BUTTON_NEXT); }
    key(4, KEY_NEXTSONG, 0);
    for (int i = 0; i < 10; i++) { current_tick++; button_read_device(); }
    assert(!button_read_device());
    PASS("a click and then a hold: the click's release does not end the hold");

    static const int pulled[] = { KEY_VOLUMEUP, KEY_VOLUMEDOWN, KEY_PLAYPAUSE, KEY_NEXTSONG };
    for (int k = 0; k < 4; k++)
        for (int how = 0; how < 3; how++)    /* pulled with it down; just let go; closed by the player (Bluetooth switched off) */
        {
            char b[256];
            key(4, pulled[k], 1); current_tick++; assert(button_read_device());
            key(2, KEY_PLAYPAUSE, 1); current_tick++; assert(button_read_device() & BUTTON_LEFT);
            if (how == 1) { key(4, pulled[k], 0); current_tick++; button_read_device(); }
            if (how == 2) button_remove_input_device(4); else dead = 4;
            dead_reads = 0; current_tick++;
            int now = button_read_device();
            assert(!button_input_device_open(4) && (how == 1 || now == BUTTON_LEFT));   /* theirs let go, the player's own still held */
            for (int i = 0; i < 10; i++) { current_tick++; now = button_read_device(); }
            assert(now == BUTTON_LEFT && dead_reads <= 1);
            key(2, KEY_PLAYPAUSE, 0); current_tick++; assert(!button_read_device());
            dead = -1; while (read(pipes[4][0], b, sizeof b) > 0) { }
            assert(button_add_input_device(4) && clicks(4, KEY_PLAYPAUSE, BUTTON_PLAY, 3, 300, 2, 0, &held) == 3);
        }
    PASS("pulled out with a key down: closed at once, the key let go, the player's own keys go on, and back in they work");
    dead = 2; dead_reads = 0; current_tick++; button_read_device();
    assert(!button_input_device_open(2) && dead_reads == 1);
    dead = -1; current_tick += HZ + 2; button_read_device();
    assert(button_input_device_open(2) && clicks(2, KEY_VOLUMEUP, BUTTON_UP, 3, 300, 100, 0, &held) == 3);
    PASS("the player's own keys failing a read are closed and opened again a second later");

    /* volume: in steps of 0.5 dB */
    int phones_up = hold(1, 2000, 173, false, 1, 0, &go);
    assert(go <= SL_VOL_GO_UP);
    int phones_dn = hold(-1, 2000, 173, false, 1, 0, &go);
    assert(go <= SL_VOL_GO_DN);
    int keys_up = hold(1, 2000, 50, true, 1, 0, &go), keys_dn = hold(-1, 2000, 50, true, 1, 0, &go);
    printf("held 2 s: earphones %d up, %d down (12 before); the player's keys %d up, %d down\n", phones_up, phones_dn, keys_up, keys_dn);
    assert(phones_up >= 30 && phones_dn >= 45 && keys_up >= 40 && keys_dn > keys_up);
    PASS("held, the volume goes on faster, down faster than up");

    for (int step = 1; step <= 10; step++)
        for (int late = 0; late <= 900; late += 300)
            for (int rep = 0; rep < 2; rep++)
            {
                int n = hold(1, 1000, rep ? 50 : 173, rep, step, late, &go);
                assert(go <= (step > SL_VOL_GO_UP ? step : SL_VOL_GO_UP));
                assert(n <= (rep ? 26 : 6 * (step > SL_VOL_GO_UP ? step : SL_VOL_GO_UP)) + 2 * step);
            }
    PASS("a second up is never more than 13 dB by the clock, nor more than 3 dB (or the step) in one go, even when the screen lags");

    struct sl_vol_hold h = { 0 };
    int n = 0;
    for (int i = 0; i < 12; i++) n += sl_vol_hold_move(&h, 1, false, 90000 + i * 260, 1);
    assert(n == 12);
    assert(sl_vol_hold_move(&h, 1, false, 100000, 3) == 3 && sl_vol_hold_move(&h, 1, false, 100150, 3) == 3 &&
           sl_vol_hold_move(&h, -1, false, 100200, 3) == 3);
    PASS("single presses are one step each, also two quick ones, and the other way at once");
    return 0;
}
