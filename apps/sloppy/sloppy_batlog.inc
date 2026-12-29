/* GabagoolOS battery log. GPLv2+. Included by sloppy.c after the status bar and
 * before Settings. One small line a minute, riding on the status tick; the graph
 * reads the file's tail when its page opens, so nothing stays in memory. */

#define BL_FILE ROCKBOX_DIR "/gabagool/battery.csv"
#define BL_PREV ROCKBOX_DIR "/gabagool/battery.prev.csv"
#define BL_EVERY_MS 60000u
#define BL_MAX_BYTES (512 * 1024)        /* about five days; then it starts again, the last kept beside it */
#define BL_SPAN_S (24 * 3600)            /* the graph: the last day */
#define BL_TAIL (BL_SPAN_S / 60 * 80)    /* a day of lines, at most 80 bytes each */

static bool bl_on(void) { return global_settings.sloppy_battery_log != 0; }

struct bl_pt { int32_t t; int8_t level; uint8_t flags; uint16_t mv; };
#define BL_CHARGING 1
#define BL_SCREEN   2
#define BL_PLAYING  4

/* What explains a drain, after the six the graph reads: the main loop's
 * passes and the player's processor time and wake-ups since the last line,
 * Wi-Fi (0 off, 1 resting, 2 on, 3 joined), Bluetooth (0 off, 1 on,
 * 2 linked, 3 carrying music), the brightness, the panel awake, the clock. */
#define BL_HEAD "time,level,mv,charging,screen,playing,loops,cpu_ms,wakes,wifi,bt,bright,lcd,mhz,gauge,ma,gauge_mv\n"
static uint32_t bl_loops;                /* counted by the main loop */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
struct bl_snap { long t; int level, mv, charging, screen, playing, wifi, bt, bright; uint32_t loops; };
static void bl_radios(int *wifi, int *bt);
static int bl_extra_m6(const struct bl_snap *s, char *b, int n);
#else
static int bl_extra(char *b, int n);     /* sloppy.c, where the radios are known */
#endif

static uint32_t bl_writes;               /* lines written this session, for the tests */
/* from the status tick: a minute since the last line? */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
#include <pthread.h>
/* The card took a pass to itself: opening, appending and closing on the SD
 * held the main loop for 105 ms, once a minute, right where the drawing
 * happens. The line is composed here and a thread of its own does the I/O,
 * as the library and podcast jobs do. One mailbox with three states, so a
 * slot is never handed over while it is still being read: EMPTY, READY (the
 * loop wants it written), or BUSY (the writer owns both slots). */
enum { BL_EMPTY, BL_READY, BL_BUSY };
static pthread_cond_t bl_cond = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t bl_lock = PTHREAD_MUTEX_INITIALIZER;
static struct bl_snap bl_box;            /* the writer's own, under bl_lock only */
static int bl_state = BL_EMPTY;          /* under bl_lock, read atomically to skip the lock */
static bool bl_up;
static pthread_t bl_thread;

static bool bl_write_line(const char *b, int n)
{
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(BL_FILE, O_WRONLY | O_APPEND | O_CREAT, 0640);
    if (fd < 0) return false;
    off_t size = lseek(fd, 0, SEEK_END);
    if (size == 0) write(fd, BL_HEAD, sizeof BL_HEAD - 1);
    if (size > BL_MAX_BYTES)
    {
        /* a rotation is one line in the new file; no recursion, so a full
         * card cannot turn into a loop that never ends */
        close(fd);
        remove(BL_PREV);
        if (rename(BL_FILE, BL_PREV) != 0) return false;
        return bl_write_line(b, n);
    }
    bool ok = n > 0 && write(fd, b, n) == n;
    close(fd);
    return ok;
}
static void *bl_loop(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&bl_lock);
    for (;;)
    {
        while (bl_state != BL_READY) pthread_cond_wait(&bl_cond, &bl_lock);
        struct bl_snap s = bl_box;
        bl_state = BL_BUSY;
        pthread_mutex_unlock(&bl_lock);  /* sysfs reads and SD I/O run completely off the UI thread */
        char line[192];
        int n = bl_extra_m6(&s, line, (int)sizeof line);
        if (n > 0 && bl_write_line(line, n < (int)sizeof line ? n : (int)sizeof line - 1))
            __atomic_add_fetch(&bl_writes, 1, __ATOMIC_RELAXED);
        pthread_mutex_lock(&bl_lock);
        bl_state = BL_EMPTY;
    }
    return NULL;
}
/* the snapshot is sent as it stands, so the UI thread does zero sysfs/SD I/O */
static void bl_send(const struct bl_snap *snap)
{
    if (!bl_up)
    {
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 96 * 1024);
        bl_up = pthread_create(&bl_thread, &a, bl_loop, NULL) == 0;
        pthread_attr_destroy(&a);
        if (!bl_up) return;
    }
    pthread_mutex_lock(&bl_lock);
    bl_box = *snap;
    bl_state = BL_READY;
    pthread_cond_signal(&bl_cond);
    pthread_mutex_unlock(&bl_lock);
}
static void bl_write(void)
{
    if (log_held) return;                /* USB mode: the card is the computer's */
    if (__atomic_load_n(&bl_state, __ATOMIC_ACQUIRE) == BL_BUSY) return;   /* the last line is still going out */
    int level = battery_level();
    if (level < 0) return;               /* not measured yet */
#if CONFIG_CHARGING
    bool charging = charger_inserted();
#else
    bool charging = false;
#endif
    struct bl_snap snap = {
        .t = (long)time(NULL),
        .level = level,
        .mv = battery_voltage(),
        .charging = charging ? 1 : 0,
        .screen = !wallpaper_screen_dark ? 1 : 0,
        .playing = is_playing() ? 1 : 0,
        .bright = global_settings.brightness,
        .loops = bl_loops,
    };
    bl_radios(&snap.wifi, &snap.bt);
    bl_send(&snap);
}
static void bl_tick(void)
{
    static uint32_t next_ms;
    static bool started;
    uint32_t now = sl_ms();
    if (!bl_on()) { started = false; return; }
    if (!started) { started = true; next_ms = now + 5000; return; }   /* the first a little after boot, when the level has settled */
    if ((int32_t)(now - next_ms) < 0) return;
    next_ms = now + BL_EVERY_MS;
    bl_write();
}
#else
static void bl_write(void)
{
    if (log_held) return;                /* USB mode: the card is the computer's */
    int level = battery_level();
    if (level < 0) return;               /* not measured yet */
#if CONFIG_CHARGING
    bool charging = charger_inserted();
#else
    bool charging = false;
#endif
    char b[128];
    int n = snprintf(b, sizeof b, "%ld,%d,%d,%d,%d,%d", (long)time(NULL), level, battery_voltage(),
                     charging, !wallpaper_screen_dark, is_playing());
    n += bl_extra(b + n, (int)sizeof b - n);
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(BL_FILE, O_WRONLY | O_APPEND | O_CREAT, 0666);
    if (fd < 0) return;
    off_t size = lseek(fd, 0, SEEK_END);
    if (size == 0) write(fd, BL_HEAD, sizeof BL_HEAD - 1);
    bool full = size > BL_MAX_BYTES;
    if (!full && write(fd, b, n) == n) bl_writes++;
    close(fd);
    if (full)
    {
        remove(BL_PREV);
        rename(BL_FILE, BL_PREV);
        bl_write();                      /* this minute, in the new file */
    }
}
/* from the status tick: a minute since the last line? */
static void bl_tick(void)
{
    static uint32_t next_ms;
    static bool started;
    uint32_t now = sl_ms();
    if (!bl_on()) { started = false; return; }
    if (!started) { started = true; next_ms = now + 5000; return; }   /* the first a little after boot, when the level has settled */
    if ((int32_t)(now - next_ms) < 0) return;
    next_ms = now + BL_EVERY_MS;
    bl_write();
}
#endif

/* The last day from the file's tail (and its previous file's, just after
 * a new one began), oldest first. Returns how many, up to max. */
static int bl_read_file(const char *path, struct bl_pt *pt, int n, int max, long since)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return n;
    off_t size = lseek(fd, 0, SEEK_END);
    off_t from = size > BL_TAIL ? size - BL_TAIL : 0;
    lseek(fd, from, SEEK_SET);
    char *buf = malloc(BL_TAIL + 1);
    int got = buf ? read(fd, buf, BL_TAIL) : -1;
    close(fd);
    if (got <= 0) { free(buf); return n; }
    buf[got] = '\0';
    char *s = buf;
    if (from > 0) { char *nl = strchr(s, '\n'); s = nl ? nl + 1 : s + got; }   /* a line cut in half */
    while (*s && n < max)
    {
        char *nl = strchr(s, '\n');
        if (nl) *nl = '\0';
        long t; int level, mv, c, sc, pl;
        if (sscanf(s, "%ld,%d,%d,%d,%d,%d", &t, &level, &mv, &c, &sc, &pl) == 6 && t >= since && level >= 0 && level <= 100)
        {
            if (n && t < pt[n - 1].t) n = 0;   /* the clock went back: start from here */
            pt[n++] = (struct bl_pt){ (int32_t)t, (int8_t)level,
                                      (uint8_t)((c ? BL_CHARGING : 0) | (sc ? BL_SCREEN : 0) | (pl ? BL_PLAYING : 0)),
                                      (uint16_t)LV_CLAMP(0, mv, 65535) };
        }
        if (!nl) break;
        s = nl + 1;
    }
    free(buf);
    return n;
}
#define BL_MAX_PTS (BL_SPAN_S / 60 + 64)
static int bl_read(struct bl_pt *pt, long now)
{
    int n = bl_read_file(BL_PREV, pt, 0, BL_MAX_PTS, now - BL_SPAN_S);
    return bl_read_file(BL_FILE, pt, n, BL_MAX_PTS, now - BL_SPAN_S);
}

/* How fast it drains: the latest run off the charger of 20 minutes or
 * more, in tenths of a percent an hour; 0 when there is none yet. */
static int bl_rate_x10(const struct bl_pt *pt, int n, int *run_s, int *run_drop)
{
    int end = n - 1;
    while (end >= 0 && (pt[end].flags & BL_CHARGING)) end--;
    if (end < 0) return 0;
    int start = end;
    while (start > 0 && !(pt[start - 1].flags & BL_CHARGING) && pt[end].t - pt[start - 1].t <= 6 * 3600
           && pt[start].t - pt[start - 1].t <= 15 * 60) start--;   /* a gap of more than 15 min: off, not draining */
    int secs = pt[end].t - pt[start].t, drop = pt[start].level - pt[end].level;
    if (secs < 20 * 60 || drop <= 0) return 0;
    if (run_s) *run_s = secs;
    if (run_drop) *run_drop = drop;
    return (int)((int64_t)drop * 36000 / secs);
}

/* the graph: the level over the last day, the time it charged washed green */
struct bl_graph { struct bl_pt *pt; int n; long now; };
static void bl_graph_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    struct bl_graph *g = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a, full;
    lv_obj_get_content_coords(o, &a);    /* the data: inside, so the stroke's ends and the dot are whole */
    lv_obj_get_coords(o, &full);         /* the guide lines: edge to edge, with the words under them */
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    /* the 0, 50 and 100 % lines */
    for (int k = 0; k <= 2; k++)
    {
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.color = lv_color_hex(C_SUB);
        d.opa = k == 1 ? 40 : 70;
        d.width = 1;
        d.dash_width = k == 1 ? 4 : 0;
        d.dash_gap = k == 1 ? 4 : 0;
        d.p1.x = full.x1; d.p2.x = full.x2;
        d.p1.y = d.p2.y = a.y1 + (h - 1) * k / 2;
        lv_draw_line(layer, &d);
    }
    if (!g || g->n < 1) return;
    long t0 = g->now - BL_SPAN_S;
#define BL_X(t) (a.x1 + (int)((int64_t)((t) - t0) * (w - 1) / BL_SPAN_S))
#define BL_Y(l) (a.y1 + (h - 1) - (h - 1) * (l) / 100)
    /* charging: a green wash behind the line */
    for (int i = 0; i < g->n; i++)
    {
        if (!(g->pt[i].flags & BL_CHARGING)) continue;
        int j = i;
        while (j + 1 < g->n && (g->pt[j + 1].flags & BL_CHARGING) && g->pt[j + 1].t - g->pt[j].t <= 15 * 60) j++;
        lv_draw_rect_dsc_t r;
        lv_draw_rect_dsc_init(&r);
        r.bg_color = lv_color_hex(0x3aa856);
        r.bg_opa = 46;
        r.radius = SL_R_MINI;
        lv_area_t band = { BL_X(g->pt[i].t), a.y1, LV_MAX(BL_X(g->pt[j].t), BL_X(g->pt[i].t) + 2), a.y2 };
        lv_draw_rect(layer, &r, &band);
        i = j;
    }
    /* the level: one stroke a run, broken where the player was off */
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(C_ACCENT_UI);
    d.width = 3;
    d.round_start = d.round_end = 1;
    for (int i = 1; i < g->n; i++)
    {
        if (g->pt[i].t - g->pt[i - 1].t > 15 * 60) continue;
        d.p1.x = BL_X(g->pt[i - 1].t); d.p1.y = BL_Y(g->pt[i - 1].level);
        d.p2.x = BL_X(g->pt[i].t); d.p2.y = BL_Y(g->pt[i].level);
        if (d.p1.x == d.p2.x && d.p1.y == d.p2.y) continue;
        lv_draw_line(layer, &d);
    }
    /* now: a dot at the last reading */
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_ACCENT_UI);
    r.radius = LV_RADIUS_CIRCLE;
    int x = BL_X(g->pt[g->n - 1].t), y = BL_Y(g->pt[g->n - 1].level);
    lv_area_t dot = { x - 5, y - 5, x + 5, y + 5 };
    lv_draw_rect(layer, &r, &dot);
#undef BL_X
#undef BL_Y
}
static void bl_graph_free(lv_event_t *e)
{
    struct bl_graph *g = lv_event_get_user_data(e);
    if (g) { free(g->pt); free(g); }
}
static void bl_switch(int on) { global_settings.sloppy_battery_log = on; }

/* The battery report: the last day's drain off the charger, by what the player was
 * doing. A gap of more than 15 minutes is sleep (nothing is written then), the drop
 * across it sleep's cost. Shown for anything that lasted 10 minutes. */
enum { BL_ASLEEP, BL_LIT, BL_PLAYING_DARK, BL_AWAKE_DARK, BL_KINDS };
static void bl_report(lv_obj_t *body, const struct bl_pt *pt, int n)
{
    static const char *const names[BL_KINDS] = { "Asleep", "Screen on", "Playing, screen dark", "Awake, screen dark" };
    long secs[BL_KINDS] = { 0 }, drop[BL_KINDS] = { 0 };
    for (int i = 1; i < n; i++)
    {
        const struct bl_pt *a = &pt[i - 1], *z = &pt[i];
        if ((a->flags | z->flags) & BL_CHARGING) continue;
        long dt = z->t - a->t;
        if (dt <= 0 || dt > 48 * 3600) continue;
        int k = dt > 15 * 60 ? BL_ASLEEP : (a->flags & BL_SCREEN) ? BL_LIT : (a->flags & BL_PLAYING) ? BL_PLAYING_DARK : BL_AWAKE_DARK;
        secs[k] += dt;
        drop[k] += a->level - z->level;
    }
    lv_obj_t *g = NULL;
    for (int k = 0; k < BL_KINDS; k++)
    {
        if (secs[k] < 10 * 60) continue;
        if (!g) g = set_group(body, "Battery report");
        long r = drop[k] > 0 ? drop[k] * 36000 / secs[k] : 0;   /* tenths of a percent an hour */
        char rate[16], sub[96];
        snprintf(rate, sizeof rate, "%ld.%ld", r / 10, r % 10);
        snprintf(sub, sizeof sub, sl_tr("%s%% an hour, for %d h %02d min"), rate, (int)(secs[k] / 3600), (int)(secs[k] / 60 % 60));
        set_info(g, NULL, 0, names[k], sub, true);
    }
    if (g) opt_note(body, "The last day off the charger, by what the player was doing. Each line of the log is a minute; sleeping writes none.");
}

/* Battery and power's history: the graph, what it says, the switch */
static void bl_card(lv_obj_t *body)
{
    lv_obj_t *c = set_group(body, "Battery history");
    struct bl_graph *g = calloc(1, sizeof *g);
    long now = (long)time(NULL);
    if (g) g->pt = malloc(BL_MAX_PTS * sizeof *g->pt);
    if (g && g->pt) { g->now = now; g->n = bl_read(g->pt, now); }
    int n = g && g->pt ? g->n : 0;
    char b[160];
    if (n < 2)
        strlcpy(b, sl_tr(bl_on() ? "No history yet. A reading is kept every minute." : "The battery log is off."), sizeof b);
    else
    {
        const struct bl_pt *last = &g->pt[n - 1];
        int run_s = 0, drop = 0, rate = bl_rate_x10(g->pt, n, &run_s, &drop);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
        if ((last->flags & BL_CHARGING) && !m6_power_charge_enabled() && global_settings.sloppy_charge_limit > 0)
            snprintf(b, sizeof b, "Held at %d%% limit · %d%% now", global_settings.sloppy_charge_limit, last->level);
        else
#endif
        if (last->flags & BL_CHARGING) snprintf(b, sizeof b, sl_tr("Charging, %d%% now"), last->level);
        else if (!rate) snprintf(b, sizeof b, sl_tr("%d%% now; not long enough off the charger to say how fast it drains"), last->level);
        else
        {
            int left_min = (int)((int64_t)last->level * 600 / rate);
            snprintf(b, sizeof b, sl_tr("About %d.%d%% an hour lately: %d h %02d min left at %d%%"),
                     rate / 10, rate % 10, left_min / 60, left_min % 60, last->level);
        }
    }
    /* the graph, with the day's ends under it */
    lv_obj_t *box_ = box(c);
    lv_obj_set_size(box_, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(box_, SL_INSET, 0);
    lv_obj_set_style_pad_top(box_, SET_PAD_V, 0);
    lv_obj_set_flex_flow(box_, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *gr = box(box_);
    lv_obj_set_size(gr, lv_pct(100), 120);
    lv_obj_set_style_pad_all(gr, 6, 0);    /* the stroke's round ends and the dot, inside */
    if (g && !g->pt) { free(g); g = NULL; }
    lv_obj_add_event_cb(gr, bl_graph_draw, LV_EVENT_DRAW_MAIN, g);
    lv_obj_add_event_cb(gr, bl_graph_free, LV_EVENT_DELETE, g);
    lv_obj_t *ends = box(box_);
    lv_obj_set_size(ends, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(ends, SL_SP_XS, 0);
    lv_obj_set_flex_flow(ends, LV_FLEX_FLOW_ROW);   /* as tall as its words, in any script */
    lv_obj_set_flex_align(ends, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_base_dir(ends, LV_BASE_DIR_LTR, 0);   /* time runs left to right, as the graph does */
    /* room under the line for the deepest letters (Arabic's hang lower) */
    lv_obj_set_style_pad_bottom(ends, sl_line_h(&ss_regular_16) - lv_font_get_line_height(&ss_regular_16), 0);
    sl_label_deep(text(ends, "24 h ago", &ss_regular_16, C_SUB));
    sl_label_deep(text(ends, "Now", &ss_regular_16, C_SUB));
    /* what it says, under the graph, in the same row */
    lv_obj_t *say = text(box_, b, &ss_regular_18, C_TEXT);
    lv_obj_set_width(say, lv_pct(100));
    lv_label_set_long_mode(say, LV_LABEL_LONG_WRAP);
    set_align(say);
    sl_label_deep(say);
    lv_obj_set_style_pad_top(say, SL_SP_S, 0);
    lv_obj_set_style_pad_bottom(say, SET_PAD_V, 0);
    opt_switch(c, "Keep a battery log", bl_on(), bl_switch);
    opt_note(body, "The level and voltage every minute, in a file on the card a computer can open.");
    if (g && g->pt) bl_report(body, g->pt, g->n);
}
