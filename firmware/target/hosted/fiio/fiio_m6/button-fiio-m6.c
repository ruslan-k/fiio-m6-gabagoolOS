/***************************************************************************
 * FiiO M6 (Exynos 7270 / S2MPW01 / FT5x06), Linux evdev input
 *
 * Three real input nodes, all built in:
 *   event0 s2mpw01-power-keys: KEY_POWER
 *   event1 ft5x0x-ts:          BTN_TOUCH + mt ABS position, 480x800 direct
 *   event2 gpio_keys:          volume/wake/next/play/previous
 *
 * SloppyOS is the only UI; the trail API below is what it turns into taps.
 ****************************************************************************/
#include "config.h"
#include <linux/input.h>
#include <stdint.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <stdbool.h>
#include <pthread.h>
#include <time.h>
#include <sys/ioctl.h>

#include "button.h"
#include "button-target.h"
#include "touchscreen.h"
#include "sysfs.h"
#include "mv.h"

#define NR_POLL_DESC 3
#define TOUCH_TRAIL 64

/* The M6's 32-bit kernel emits 16-byte evdev records; musl's time64
 * struct input_event is larger, so read the kernel wire format directly. */
struct m6_input_event {
    int32_t sec, usec;
    uint16_t type, code;
    int32_t value;
};
_Static_assert(sizeof(struct m6_input_event) == 16, "M6 evdev ABI");

static pthread_mutex_t input_mtx = PTHREAD_MUTEX_INITIALIZER;
static struct pollfd poll_fds[NR_POLL_DESC];
static int button_bitmap;
static int button_latched;
static bool touch_down;
static bool touch_enabled = true;
static int last_x, last_y;
static struct input_absinfo abs_x, abs_y;

#define MT_MAX 4
static bool mt_seen_type_b;
static bool mt_seen_type_a;
static int mt_slot;
static int mt_b_id[MT_MAX] = { -1, -1, -1, -1 };
static int mt_b_x[MT_MAX], mt_b_y[MT_MAX];
static int mt_a_cur_x[MT_MAX], mt_a_cur_y[MT_MAX];
static int mt_a_cur_n;
static bool mt_a_cur_have_xy;
static int mt_a_x[MT_MAX], mt_a_y[MT_MAX];
static int mt_a_n;

static void mt_reset_locked(void)
{
    for (int k = 0; k < MT_MAX; k++)
        mt_b_id[k] = -1;
    mt_a_cur_n = 0;
    mt_a_cur_have_xy = false;
    mt_a_n = 0;
}

static int trail_pos[TOUCH_TRAIL];
static bool trail_down[TOUCH_TRAIL];
static volatile unsigned trail_n;

/* Pre-opened write-only cpufreq boostpulse descriptor inherited from m6-gaba-launch. */
#define M6_BOOSTPULSE_FD 72
static int boost_fd = -2;
static int64_t boost_last_ns;
static void m6_cpu_boost_locked(void)
{
    if (boost_fd == -2)
    {
        int fl = fcntl(M6_BOOSTPULSE_FD, F_GETFL);
        boost_fd = (fl >= 0 && (fl & O_ACCMODE) == O_WRONLY) ? M6_BOOSTPULSE_FD : -1;
    }
    if (boost_fd < 0)
        return;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return;
    int64_t now_ns = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    if (boost_last_ns && now_ns - boost_last_ns < 100000000LL)
        return;
    boost_last_ns = now_ns;
    ssize_t wr = write(boost_fd, "1", 1);
    (void)wr;
}

/* Exported for SloppyOS page transitions, Now Playing, Quick Panel, and dark wake. */
void m6_cpu_boost(void)
{
    pthread_mutex_lock(&input_mtx);
    m6_cpu_boost_locked();
    pthread_mutex_unlock(&input_mtx);
}

static int scale_abs(int raw, const struct input_absinfo *abs, int max)
{
    long span = (long)abs->maximum - abs->minimum;
    long v = span > 0 ? ((long)raw - abs->minimum) * (max - 1) / span : raw;
    if (v < 0) v = 0;
    if (v > max - 1) v = max - 1;
    return (int)v;
}

/* Same record format as button-devinput.c: an LCD pixel packed x<<16|y. */
static void trail_push(bool down)
{
    unsigned i = trail_n % TOUCH_TRAIL;
    trail_pos[i] = (last_x << 16) | last_y;
    trail_down[i] = down;
    trail_n++;
}

unsigned button_touch_trail_end(void)
{
    pthread_mutex_lock(&input_mtx);
    unsigned n = trail_n;
    pthread_mutex_unlock(&input_mtx);
    return n;
}

int button_touch_trail(unsigned *at, int *pos)
{
    pthread_mutex_lock(&input_mtx);
    unsigned n = trail_n;
    if (n - *at > TOUCH_TRAIL)
        *at = n - TOUCH_TRAIL;
    if (*at == n)
    {
        pthread_mutex_unlock(&input_mtx);
        return -1;
    }
    unsigned i = (*at)++ % TOUCH_TRAIL;
    *pos = trail_pos[i];
    int down = trail_down[i];
    pthread_mutex_unlock(&input_mtx);
    return down;
}

static int phys_map(int code)
{
    switch (code)
    {
    case KEY_VOLUMEUP:      return BUTTON_UP;
    case KEY_VOLUMEDOWN:    return BUTTON_DOWN;
    case KEY_PLAYPAUSE:     return BUTTON_LEFT;
    case KEY_NEXTSONG:      return BUTTON_RIGHT;
    case KEY_PREVIOUSSONG:  return BUTTON_PREV;
    case KEY_POWER:         return BUTTON_POWER;
    case KEY_WAKEUP:        return BUTTON_POWER;
    default:                return 0;
    }
}

int button_map_with_id(int keycode, int id)
{
    (void)id;
    return phys_map(keycode);
}

void touchscreen_enable_device(bool en)
{
    pthread_mutex_lock(&input_mtx);
    if (!en && touch_down)
        trail_push(false);
    touch_enabled = en;
    if (!en)
    {
        touch_down = false;
        mt_reset_locked();
        button_bitmap &= ~BUTTON_TOUCHSCREEN;
    }
    pthread_mutex_unlock(&input_mtx);
}

void button_init_device(void)
{
    pthread_mutex_lock(&input_mtx);
    for (int i = 0; i < NR_POLL_DESC; i++)
    {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        poll_fds[i].fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        poll_fds[i].events = POLLIN;
        poll_fds[i].revents = 0;
    }
    /* An absent node keeps fd -1 and never reports. */
    if (poll_fds[1].fd >= 0)
    {
        ioctl(poll_fds[1].fd, EVIOCGABS(ABS_MT_POSITION_X), &abs_x);
        ioctl(poll_fds[1].fd, EVIOCGABS(ABS_MT_POSITION_Y), &abs_y);
    }
    pthread_mutex_unlock(&input_mtx);
}

void button_close_device(void)
{
    pthread_mutex_lock(&input_mtx);
    for (int i = 0; i < NR_POLL_DESC; i++)
    {
        if (poll_fds[i].fd >= 0)
            close(poll_fds[i].fd);
        poll_fds[i].fd = -1;
    }
    button_bitmap = 0;
    button_latched = 0;
    touch_down = false;
    mt_reset_locked();
    pthread_mutex_unlock(&input_mtx);
}

static void drain_evdev_locked(int first, int last)
{
    struct m6_input_event event;
    int count = last - first + 1;

    while (poll(&poll_fds[first], (nfds_t)count, 0) > 0)
    {
        for (int i = first; i <= last; i++)
        {
            if (poll_fds[i].fd < 0)
                continue;
            if (poll_fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
            {
                close(poll_fds[i].fd);
                poll_fds[i].fd = -1;
                continue;
            }
            if (!(poll_fds[i].revents & POLLIN))
                continue;
            while (read(poll_fds[i].fd, &event, sizeof(event)) == (int)sizeof(event))
            {
                if (event.type == EV_KEY)
                {
                    if (event.code == BTN_TOUCH)
                    {
                        if (!touch_enabled)
                            continue;
                        bool down = event.value != 0;
                        if (!down && touch_down)
                            trail_push(false);
                        if (down != touch_down)
                        {
                            touch_down = down;
                            if (!down)
                                mt_reset_locked();
                            button_bitmap = down ? (button_bitmap | BUTTON_TOUCHSCREEN)
                                                 : (button_bitmap & ~BUTTON_TOUCHSCREEN);
                            /* Boost on BOTH press and release: LVGL dispatches
                             * LV_EVENT_CLICKED and runs page-build + 220 ms slide
                             * animations AFTER finger-up. */
                            m6_cpu_boost_locked();
                        }
                        continue;
                    }
                    int map = phys_map(event.code);
                    if (!map)
                        continue;
                    bool pressed = event.value != 0;
                    if (pressed)
                    {
                        button_bitmap |= map;
                        button_latched |= map;
                        m6_cpu_boost_locked();
                    }
                    else
                        button_bitmap &= ~map;
                }
                else if (event.type == EV_ABS && i == 1 && touch_enabled)
                {
                    if (event.code == ABS_MT_SLOT)
                    {
                        mt_seen_type_b = true;
                        mt_slot = event.value;
                    }
                    else if (event.code == ABS_MT_TRACKING_ID)
                    {
                        mt_seen_type_b = true;
                        if (mt_slot >= 0 && mt_slot < MT_MAX)
                            mt_b_id[mt_slot] = event.value;
                    }
                    else if (event.code == ABS_MT_POSITION_X)
                    {
                        int sx = scale_abs(event.value, &abs_x, LCD_WIDTH);
                        if (mt_seen_type_b)
                        {
                            if (mt_slot >= 0 && mt_slot < MT_MAX)
                                mt_b_x[mt_slot] = sx;
                            if (mt_slot == 0)
                                last_x = sx;
                        }
                        else
                        {
                            if (mt_a_cur_n < MT_MAX)
                            {
                                mt_a_cur_x[mt_a_cur_n] = sx;
                                mt_a_cur_have_xy = true;
                            }
                            if (mt_a_cur_n == 0)
                                last_x = sx;
                        }
                    }
                    else if (event.code == ABS_MT_POSITION_Y)
                    {
                        int sy = scale_abs(event.value, &abs_y, LCD_HEIGHT);
                        if (mt_seen_type_b)
                        {
                            if (mt_slot >= 0 && mt_slot < MT_MAX)
                                mt_b_y[mt_slot] = sy;
                            if (mt_slot == 0)
                                last_y = sy;
                        }
                        else
                        {
                            if (mt_a_cur_n < MT_MAX)
                            {
                                mt_a_cur_y[mt_a_cur_n] = sy;
                                mt_a_cur_have_xy = true;
                            }
                            if (mt_a_cur_n == 0)
                                last_y = sy;
                        }
                    }
                }
                else if (event.type == EV_SYN && i == 1 && touch_enabled)
                {
                    if (event.code == SYN_MT_REPORT && !mt_seen_type_b)
                    {
                        if (mt_a_cur_have_xy && mt_a_cur_n < MT_MAX)
                        {
                            mt_a_cur_n++;
                            mt_a_cur_have_xy = false;
                            mt_seen_type_a = true;
                        }
                    }
                    else if (event.code == SYN_REPORT)
                    {
                        if (mt_seen_type_a && !mt_seen_type_b)
                        {
                            for (int k = 0; k < mt_a_cur_n; k++)
                            {
                                mt_a_x[k] = mt_a_cur_x[k];
                                mt_a_y[k] = mt_a_cur_y[k];
                            }
                            mt_a_n = mt_a_cur_n;
                            mt_a_cur_n = 0;
                            mt_a_cur_have_xy = false;
                        }
                        if (touch_down)
                        {
                            trail_push(true);       /* frame's position is complete */
                            m6_cpu_boost_locked();  /* keep interactive frequency warm during drags (100 ms throttle) */
                        }
                    }
                }
            }
        }
    }
}

#ifdef HAVE_BUTTON_DATA
int button_read_device(int *data)
{
#else
int button_read_device(void)
{
#endif
    pthread_mutex_lock(&input_mtx);
    drain_evdev_locked(0, NR_POLL_DESC - 1);
#ifdef HAVE_BUTTON_DATA
    if (data) *data = (last_x << 16) | last_y;
#endif
    int bm = button_bitmap | button_latched;
    button_latched = 0;
    pthread_mutex_unlock(&input_mtx);
    return bm;
}

/* Immediate touchscreen poll for the UI thread: drains /dev/input/event1 right
 * before LVGL reads pointer state so drags never lag behind the 100 Hz tick. */
int m6_touch_poll_now(int *pos)
{
    pthread_mutex_lock(&input_mtx);
    drain_evdev_locked(1, 1);
    if (pos) *pos = (last_x << 16) | last_y;
    int bm = button_bitmap;
    pthread_mutex_unlock(&input_mtx);
    return bm;
}

/* Return all active touch points packed as (x << 16) | y for Arcade dual-thumb
 * controls (D-pad + O/X simultaneously). Supports MT Protocol B and A, plus
 * single-touch fallback. */
int m6_touch_points(int *xy, int max_pts)
{
    if (!xy || max_pts <= 0)
        return 0;
    pthread_mutex_lock(&input_mtx);
    drain_evdev_locked(1, 1);
    int n = 0;
    if (!touch_enabled)
    {
        pthread_mutex_unlock(&input_mtx);
        return 0;
    }
    if (mt_seen_type_b)
    {
        for (int k = 0; k < MT_MAX && n < max_pts; k++)
            if (mt_b_id[k] >= 0)
                xy[n++] = (mt_b_x[k] << 16) | mt_b_y[k];
    }
    else if (mt_seen_type_a)
    {
        for (int k = 0; k < mt_a_n && n < max_pts; k++)
            xy[n++] = (mt_a_x[k] << 16) | mt_a_y[k];
    }
    else if (touch_down)
    {
        xy[n++] = (last_x << 16) | last_y;
    }
    pthread_mutex_unlock(&input_mtx);
    return n;
}

/* Sub-tick precise wait during active scrolling/animations: sleeps up to ms
 * milliseconds while waking immediately on any touchscreen event. */
void m6_touch_wait_ms(unsigned int ms)
{
    if (ms == 0)
        return;
    pthread_mutex_lock(&input_mtx);
    int fd = poll_fds[1].fd;
    pthread_mutex_unlock(&input_mtx);
    if (fd >= 0)
    {
        struct pollfd p = { .fd = fd, .events = POLLIN, .revents = 0 };
        poll(&p, 1, (int)ms);
    }
    else
    {
        struct timespec ts = { (time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000u) };
        nanosleep(&ts, NULL);
    }
}

/* Test channel ("tap x y" in the cmd file): put a contact where a finger
 * would.  The queue path carries a button id but no position, and
 * button_status_wdata() reads last_x/last_y, which only real evdev events
 * used to fill -- so an injected tap landed wherever the last real touch was.
 * touch_down and button_bitmap are updated together with the position so the
 * LVGL reader sees the same pair it sees from a finger. */
void touchscreen_inject(int x, int y, bool down)
{
    pthread_mutex_lock(&input_mtx);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= LCD_WIDTH) x = LCD_WIDTH - 1;
    if (y >= LCD_HEIGHT) y = LCD_HEIGHT - 1;
    last_x = x;
    last_y = y;
    touch_down = down;
    if (down)
    {
        button_bitmap |= BUTTON_TOUCHSCREEN;
        m6_cpu_boost_locked();
    }
    else
    {
        button_bitmap &= ~BUTTON_TOUCHSCREEN;
        trail_push(false);
        m6_cpu_boost_locked();
    }
    pthread_mutex_unlock(&input_mtx);
}

bool headphones_inserted(void)
{
    int status = 0;
    sysfs_get_int("/sys/class/switch/h2w/state", &status);
    return status != 0;
}

/* Same read, exported for the player's pages: apps/ cannot see button.h's
 * target prototype without pulling the whole button driver header. */
bool m6_headphones_inserted(void) { return headphones_inserted(); }
