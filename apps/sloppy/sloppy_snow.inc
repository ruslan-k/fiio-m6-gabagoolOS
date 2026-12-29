/* Snow on Home in December (Happy Holiday mode). Each flake redraws only its own
 * patch (LVGL keeps 32, then redraws everything); a patch costs about 1.5 ms on the
 * R1, so ten ticks a second, and only for half a minute after Home is shown or touched. */
#include "sloppy_snow_art.h"

#define SNOW_N       18
#define SNOW_TICK_MS 100
#define SNOW_SPELL_MS 30000              /* how long it goes on snowing after the home screen shows or is touched */
#define SNOW_CAP_H   10                  /* a tile's snow: 7 rows above its edge, 3 over it */
#define SNOW_CAP_UP  7
#define SNOW_CAPS    12                  /* tile widths kept, with their snow drawn once */
struct snow_flake { int x, y, vy, kick; unsigned char shape, phase, step, opa; };   /* x, y, vy, kick in 1/16 px */
static struct snow_flake snow_f[SNOW_N];
static lv_obj_t *snow_obj;
static lv_timer_t *snow_timer;
static lv_image_dsc_t snow_dsc[SNOW_SHAPES];
static struct { int w, v; unsigned char *px; lv_image_dsc_t dsc; } snow_cap[SNOW_CAPS];
static uint32_t snow_rand_state = 0x5eed1204, snow_tiles_sum, snow_since;
static uint32_t snow_laid;               /* when the layer was made: the tiles' snow settles in once, then stays (it came and went at every unlock) */
static int snow_wind, snow_wind_to, snow_wind_left;
static unsigned snow_ticks;
static int snow_falling;                 /* flakes on their way down */
/* The tiles' places, kept: walking the home page for every patch made Home lag.
 * Found again once a second, and when the page scrolls. */
#define SNOW_TILES_MAX 48
static lv_area_t snow_tile_at[SNOW_TILES_MAX];
static int snow_n_tiles;
static bool snow_tiles_stale = true;
/* Flakes and tiles are kept in home-page places, not screen ones: the page slides
 * aside under every page opened over it, and the snow must stay put on the tiles. */
static void snow_org(int *ox, int *oy)
{
    lv_area_t o;
    lv_obj_get_coords(snow_obj, &o);
    *ox = o.x1;
    *oy = o.y1 - SB_H;
}
static void snow_shift(lv_area_t *a, int dx, int dy) { a->x1 += dx; a->x2 += dx; a->y1 += dy; a->y2 += dy; }

static unsigned snow_rand(void) { snow_rand_state = snow_rand_state * 1664525u + 1013904223u; return snow_rand_state >> 8; }
static uint32_t snow_ink(void) { return sl_theme() == 1 ? 0xa3b6c5 : 0xe8f1f7; }   /* a pale cool blue on the light theme, where white would vanish (a darker grey-blue lay on the cards like dust) */

static void snow_flake_new(struct snow_flake *f, int where)   /* 0 at the top, 1 anywhere on the screen, 2 on its way in from above */
{
    bool anywhere = where == 1;
    static const unsigned char opa[3] = { 128, 190, 240 };      /* far, mid, near */
    static const unsigned char fall[3] = { 15, 25, 38 };        /* px a second */
    int depth = snow_rand() % 9;
    depth = depth < 3 ? 0 : depth < 7 ? 1 : 2;
    f->shape = (unsigned char)(depth * 2 + (snow_rand() & 1));
    f->opa = opa[depth];
    f->vy = fall[depth] * 16 * (80 + (int)(snow_rand() % 41)) / 100;
    f->x = (int)(snow_rand() % (W * 16));
    f->y = anywhere ? (SB_H + (int)(snow_rand() % (H - SB_H))) * 16 : (SB_H - snow_flake_size[f->shape]) * 16;
    f->phase = (unsigned char)(snow_rand() & 63);
    f->step = (unsigned char)(1 + snow_rand() % 2);
    if (where == 2) f->y -= (int)(snow_rand() % 320) * 16;
    f->kick = 0;
}
/* where a flake is drawn: it sways a few pixels about its line */
static void snow_flake_area(const struct snow_flake *f, lv_area_t *a)
{
    int s = snow_flake_size[f->shape];
    int sway = snow_sine[f->phase & 63] * (3 + f->shape) / 127;
    a->x1 = (f->x >> 4) + sway;
    a->y1 = f->y >> 4;
    a->x2 = a->x1 + s - 1;
    a->y2 = a->y1 + s - 1;
}

/* The tiles: what a person sees as one on any home layout, a pressable
 * box with a colour of its own, narrower than the screen. Not looked into. */
static bool snow_is_tile(lv_obj_t *o)
{
    int w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    if (w < 56 || w >= W - 8 || h < 40 || !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return false;
    if (lv_obj_get_style_bg_opa(o, 0) >= 20) return true;
    /* a row of a bordered panel (Apps & games) has no colour until pressed:
     * snow it always, or the snow comes and goes with the press */
    lv_obj_t *panel = lv_obj_get_parent(o);
    return panel && lv_obj_get_width(panel) < W - 8 && lv_obj_get_style_border_width(panel, 0) > 0;
}
static void snow_tiles(lv_obj_t *o, int depth, void (*each)(const lv_area_t *, void *), void *ud)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    {
        lv_obj_t *c = lv_obj_get_child(o, i);
        if (c == snow_obj || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        if (snow_is_tile(c))
        {
            lv_area_t a;
            int ox = 0, oy = 0;
            lv_obj_get_coords(c, &a);
            if (snow_obj) snow_org(&ox, &oy);
            snow_shift(&a, -ox, -oy);                           /* on the page */
            each(&a, ud);
        }
        else if (depth < 4) snow_tiles(c, depth + 1, each, ud);
    }
}
/* the snow along a tile w wide, drawn once and kept: its line is a part
 * of the long one, thinner towards both ends, never ruler-straight */
static int snow_cap_get(int w, int v)
{
    int free_at = -1;
    for (int i = 0; i < SNOW_CAPS; i++)
    {
        if (snow_cap[i].px && snow_cap[i].w == w && snow_cap[i].v == v) return i;
        if (!snow_cap[i].px && free_at < 0) free_at = i;
    }
    if (free_at < 0 || w < 24) return -1;
    int stride = (w + 3) & ~3;                                 /* LVGL reads an alpha picture's rows at a multiple of four */
    unsigned char *px = calloc((size_t)stride * SNOW_CAP_H, 1);
    if (!px) return -1;
    int lo = 3 + v, hi = w - 4 - (v * 2) % 4, off = v * 149 + w;
    for (int x = lo; x < hi; x++)
    {
        int high = snow_line_high[(x + off) % SNOW_LINE], over = snow_line_over[(x * 2 + off) % SNOW_LINE];
        int end = LV_MIN(x - lo, hi - 1 - x);                      /* the ends thin out over 10 px */
        if (end < 10) high = high * (4 + end * 12 / 10) / 16;
        int top = SNOW_CAP_UP * 16 - high, bottom = SNOW_CAP_UP * 16 + over;   /* 1/16 px, from the picture's top */
        for (int y = 0; y < SNOW_CAP_H; y++)
        {
            int a = LV_MIN((y + 1) * 16 - top, bottom - y * 16 + 8);
            a = LV_CLAMP(0, a, 16);
            px[y * stride + x] = (unsigned char)(a * 240 / 16);
        }
    }
    snow_cap[free_at].px = px;
    snow_cap[free_at].w = w;
    snow_cap[free_at].v = v;
    lv_image_dsc_t *d = &snow_cap[free_at].dsc;
    lv_image_cache_drop(d);
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_A8;
    d->header.w = w;
    d->header.h = SNOW_CAP_H;
    d->header.stride = stride;
    d->data = px;
    d->data_size = (uint32_t)stride * SNOW_CAP_H;
    return free_at;
}
static int snow_cap_kind(const lv_area_t *a) { return (a->x1 / 16 + lv_area_get_width(a)) % 3; }
static void snow_caps_free(void)
{
    for (int i = 0; i < SNOW_CAPS; i++)
    {
        if (snow_cap[i].px) lv_image_cache_drop(&snow_cap[i].dsc);   /* LVGL keeps pictures by their address: the next one here is another width */
        free(snow_cap[i].px);
        snow_cap[i].px = NULL;
    }
}
static void snow_tile_sum(const lv_area_t *a, void *ud)
{
    uint32_t *sum = ud;
    *sum = *sum * 31 + (uint32_t)(a->x1 * 7 + a->y1 * 13 + a->x2 * 3);
    snow_cap_get(lv_area_get_width(a), snow_cap_kind(a));
}
static void snow_image(lv_layer_t *layer, const lv_image_dsc_t *src, int x, int y, lv_opa_t opa)
{
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = src;
    d.recolor = lv_color_hex(snow_ink());
    d.recolor_opa = LV_OPA_COVER;
    d.opa = opa;
    lv_area_t at = { x, y, x + src->header.w - 1, y + src->header.h - 1 };
    lv_draw_image(layer, &d, &at);
}
static void snow_tile_draw(const lv_area_t *on_page, void *ud)
{
    lv_layer_t *layer = ud;
    lv_area_t at = *on_page;
    int ox, oy;
    snow_org(&ox, &oy);
    snow_shift(&at, ox, oy);
    const lv_area_t *a = &at;
    if (a->y1 - SNOW_CAP_UP > layer->_clip_area.y2 || a->y1 + SNOW_CAP_H < layer->_clip_area.y1 ||
        a->x1 > layer->_clip_area.x2 || a->x2 < layer->_clip_area.x1) return;
    int i = snow_cap_get(lv_area_get_width(a), snow_cap_kind(on_page));
    if (i < 0) return;
    /* there at once, as the tiles are, not settling in each time Home comes back */
    snow_image(layer, &snow_cap[i].dsc, a->x1, a->y1 - SNOW_CAP_UP, LV_OPA_COVER);
}
static void snow_tile_keep(const lv_area_t *a, void *ud)
{
    (void)ud;
    if (snow_n_tiles < SNOW_TILES_MAX) snow_tile_at[snow_n_tiles++] = *a;
}
static void snow_tiles_find(void)
{
    snow_n_tiles = 0;
    if (npages > 0) snow_tiles(pages[0], 0, snow_tile_keep, NULL);
    snow_tiles_stale = false;
}
static void snow_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    int ox, oy;
    snow_org(&ox, &oy);
    if (snow_tiles_stale) snow_tiles_find();
    for (int i = 0; i < snow_n_tiles; i++) snow_tile_draw(&snow_tile_at[i], layer);
    for (int i = 0; i < SNOW_N; i++)
    {
        lv_area_t a;
        if (!snow_f[i].opa) continue;                        /* fallen out, the spell over */
        snow_flake_area(&snow_f[i], &a);
        snow_shift(&a, ox, oy);
        if (a.y1 > layer->_clip_area.y2 || a.y2 < layer->_clip_area.y1 || a.x1 > layer->_clip_area.x2 || a.x2 < layer->_clip_area.x1) continue;
        snow_image(layer, &snow_dsc[snow_f[i].shape], a.x1, a.y1, snow_f[i].opa);
    }
}
static void snow_gone(lv_event_t *e) { (void)e; snow_obj = NULL; }
static void snow_scrolled(lv_event_t *e) { (void)e; snow_tiles_stale = true; if (snow_obj) lv_obj_invalidate(snow_obj); }
/* the layer, on the home page of the day (a theme or layout change makes a new one) */
static void snow_shapes(void)
{
    if (snow_dsc[0].data) return;
    for (int k = 0; k < SNOW_SHAPES; k++)
    {
        lv_image_dsc_t *d = &snow_dsc[k];
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_A8;
        d->header.w = d->header.h = d->header.stride = snow_flake_size[k];
        d->data = snow_flake_px[k];
        d->data_size = (uint32_t)snow_flake_size[k] * snow_flake_size[k];
    }
}
static void snow_attach(void)
{
    if (snow_obj && lv_obj_get_parent(snow_obj) == pages[0]) return;
    if (snow_obj) lv_obj_delete(snow_obj);
    snow_shapes();
    snow_obj = lv_obj_create(pages[0]);
    lv_obj_remove_style_all(snow_obj);
    lv_obj_remove_flag(snow_obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(snow_obj, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_pos(snow_obj, 0, SB_H);
    lv_obj_set_size(snow_obj, W, H - SB_H);
    lv_obj_add_event_cb(snow_obj, snow_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(snow_obj, snow_gone, LV_EVENT_DELETE, NULL);
    /* the tiles move under it as the page scrolls: their snow is drawn again where they are */
    for (uint32_t i = 0; i < lv_obj_get_child_count(pages[0]); i++)
    {
        lv_obj_t *c = lv_obj_get_child(pages[0], i);
        if (c != snow_obj && lv_obj_has_flag(c, LV_OBJ_FLAG_SCROLLABLE)) lv_obj_add_event_cb(c, snow_scrolled, LV_EVENT_SCROLL, NULL);
    }
    /* a home page made again (a theme, a layout) keeps the flakes where they were */
    if (!snow_laid)
    {
        for (int i = 0; i < SNOW_N; i++) snow_flake_new(&snow_f[i], 1);
        snow_falling = SNOW_N;
    }
    snow_since = snow_laid = lv_tick_get() | 1;
    snow_tiles_sum = 0;
    snow_tiles_stale = true;
}
static void snow_detach(void)
{
    if (snow_obj) lv_obj_delete(snow_obj);
    snow_obj = NULL;
    snow_laid = 0;
    snow_caps_free();
}
/* home in front, lit, nothing over it, and battery to spare */
static bool snow_may_fall(void)
{
    return home_shown() && !lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN) && !wallpaper_screen_dark &&
           !sl_power_hides_ui() && !overlay_visible() && !qp_is_visible() && !cf_is_open() && battery_level() > 15 && !sl_lowbat();
}
static void snow_tick(lv_timer_t *t)
{
    if (!global_settings.sloppy_holiday || !santa_month())
    {
        if (snow_obj || snow_cap[0].px) snow_detach();
        lv_timer_set_period(t, 1000);
        return;
    }
    static bool was;
    bool on = npages > 0 && snow_may_fall();
    if (!on)
    {
        /* low battery with the home screen showing: no still flakes left hanging */
        if (snow_obj && npages == 1 && battery_level() <= 15) lv_obj_add_flag(snow_obj, LV_OBJ_FLAG_HIDDEN);
        was = false;
        lv_timer_set_period(t, 400);
        return;
    }
    lv_timer_set_period(t, SNOW_TICK_MS);
    snow_attach();
    if (!snow_obj) return;
    if (lv_obj_get_index(snow_obj) != (int32_t)lv_obj_get_child_count(pages[0]) - 1) lv_obj_move_foreground(snow_obj);
    if (!was) { was = true; snow_since = lv_tick_get(); }   /* the page coming back redraws it all anyway */
    if (lv_obj_has_flag(snow_obj, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(snow_obj, LV_OBJ_FLAG_HIDDEN);
    snow_ticks++;
    /* the tiles: moved, added or gone, their snow goes with them (looked at once a second) */
    if (snow_ticks % (1000 / SNOW_TICK_MS) == 0 || snow_tiles_stale)
    {
        uint32_t sum = 1;
        snow_tiles(pages[0], 0, snow_tile_sum, &sum);
        if (sum != snow_tiles_sum) { snow_tiles_sum = sum; snow_tiles_stale = true; lv_obj_invalidate(snow_obj); }
    }
    /* a slow wind that changes its mind every 20 to 30 s */
    if (--snow_wind_left <= 0)
    {
        snow_wind_to = (int)(snow_rand() % 321) - 160;           /* up to 10 px a second either way */
        snow_wind_left = (20000 + (int)(snow_rand() % 10000)) / SNOW_TICK_MS;
    }
    snow_wind += (snow_wind_to - snow_wind) / 16;
    /* a finger down or the page still gliding: the flakes hold where they are, the swipe has the processor */
    if (touch_down_since || lv_indev_get_scroll_obj(touch)) return;
    /* it snows on for a while after the screen showed or a finger was on it; then the sky empties */
    uint32_t ms = sl_ms();
    bool spell = lv_tick_get() - snow_since < SNOW_SPELL_MS || ms - last_touch_ms < SNOW_SPELL_MS;
    if (!spell && !snow_falling) { lv_timer_set_period(t, 400); return; }
    int ox, oy;
    snow_org(&ox, &oy);
    for (int i = 0; i < SNOW_N; i++)
    {
        struct snow_flake *f = &snow_f[i];
        if (!f->opa)
        {
            if (!spell) continue;
            snow_flake_new(f, 2);                                 /* it starts again, the flakes coming in from above */
            snow_falling++;
        }
        if (f->shape < 2 && ((snow_ticks + i) & 1)) continue;     /* the far ones every other tick: fewer patches a frame */
        int ticks = f->shape < 2 ? 2 : 1;
        lv_area_t before, after;
        snow_flake_area(f, &before);
        snow_shift(&before, ox, oy);
        f->y += f->vy * SNOW_TICK_MS * ticks / 1000;
        f->x += (snow_wind * (2 + f->shape) / 6 + f->kick) * SNOW_TICK_MS * ticks / 1000;
        f->kick -= f->kick / 6;
        f->phase = (unsigned char)((f->phase + f->step * ticks * 2) & 63);
        if (f->x < -16 * 16) f->x += (W + 16) * 16;
        if (f->x > W * 16) f->x -= (W + 16) * 16;
        if ((f->y >> 4) > H)
        {
            if (spell) snow_flake_new(f, 0);
            else { f->opa = 0; snow_falling--; lv_obj_invalidate_area(snow_obj, &before); continue; }
        }
        snow_flake_area(f, &after);
        snow_shift(&after, ox, oy);
        if (after.x1 == before.x1 && after.y1 == before.y1) continue;
        if (LV_ABS(after.x1 - before.x1) < 24 && LV_ABS(after.y1 - before.y1) < 24) _lv_area_join(&before, &before, &after);
        else lv_obj_invalidate_area(snow_obj, &after);            /* it went round the edge or back to the top */
        lv_obj_invalidate_area(snow_obj, &before);
    }
}
/* a tap on the home screen's own background blows the flakes near it aside */
static void snow_puff(int x, int y)
{
    if (!snow_obj) return;
    for (int i = 0; i < SNOW_N; i++)
    {
        lv_area_t a;
        if (!snow_f[i].opa) continue;
        snow_flake_area(&snow_f[i], &a);
        int ox, oy;
        snow_org(&ox, &oy);
        snow_shift(&a, ox, oy);
        int dx = (a.x1 + a.x2) / 2 - x, dy = (a.y1 + a.y2) / 2 - y;
        int d = LV_ABS(dx) + LV_ABS(dy);
        if (d < 90) snow_f[i].kick = (dx < 0 ? -1 : 1) * (90 - d) * 16 * 3;
    }
}
static void snow_init(void) { if (!snow_timer) snow_timer = lv_timer_create(snow_tick, 1000, NULL); }
/* Happy Holiday mode: the snow and Santa, on or off together */
static void holiday_apply(int on)
{
    global_settings.sloppy_holiday = on ? 1 : 0;
    settings_save();
    if (!on) santa_end();
    snow_init();
    lv_timer_set_period(snow_timer, SNOW_TICK_MS);
    lv_timer_ready(snow_timer);
}
