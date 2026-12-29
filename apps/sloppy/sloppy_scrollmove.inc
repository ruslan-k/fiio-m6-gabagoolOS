/* Scrolling by moving the rows already on the screen. LVGL redraws a scrolled page whole on every
 * step; upright it draws into the one framebuffer, so the last frame is there to be moved: only the
 * rows that come into view and what doesn't move with the page are drawn. The rule kept: every pixel
 * outside LVGL's waiting areas is what LVGL would draw now. Anything unsure is redrawn as before.
 * Over a still photo the Tiles home moves too: its tiles are opaque, and the photo is copied back
 * into the gaps between them; the rows with round corners in them are drawn. */
#include "src/core/lv_obj_scroll_private.h"

static bool sm_on = true;                  /* the tests turn it off to compare */
static bool sm_moved;                      /* rows moved, the rest of that frame not drawn yet */
static unsigned long sm_px, sm_steps, sm_us;   /* moved so far, and the time it took */
static struct { bool owed; uint32_t at; lv_area_t v; } sm_rest;   /* a page that moved, to draw whole once it rests */

static bool sm_draws(const lv_obj_t *o, bool *wall)
{
    uint32_t n = lv_obj_get_event_count((lv_obj_t *)o);
    for (uint32_t i = 0; i < n; i++)
    {
        lv_event_dsc_t *d = lv_obj_get_event_dsc((lv_obj_t *)o, i);
        uint32_t f = d->filter & ~LV_EVENT_PREPROCESS;
        if (f != LV_EVENT_ALL && (f < LV_EVENT_DRAW_MAIN_BEGIN || f > LV_EVENT_DRAW_TASK_ADDED)) continue;
        if (d->cb == sl_wallpaper_first) continue;   /* the same picture, sooner */
        if (d->cb == sl_wallpaper_draw && !lv_event_dsc_get_user_data(d)) *wall = true;
        else return true;
    }
    return false;
}
/* What stands still at o, cut out of s: the largest part of s beside it is kept. */
static bool sm_trim(lv_obj_t *o, lv_area_t *s)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) || qp_bd_idle(o)) return true;
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_OVERFLOW_VISIBLE) || lv_obj_get_layer_type(o) == LV_LAYER_TYPE_TRANSFORM) return false;
    lv_area_t c, x;
    lv_obj_get_coords(o, &c);
    int32_t ext = lv_obj_get_ext_draw_size(o);
    lv_area_increase(&c, ext, ext);
    if (!lv_area_intersect(&x, &c, s)) return true;
    const lv_area_t part[4] = { { s->x1, s->y1, s->x2, x.y1 - 1 }, { s->x1, x.y2 + 1, s->x2, s->y2 },
                                { s->x1, s->y1, x.x1 - 1, s->y2 }, { x.x2 + 1, s->y1, s->x2, s->y2 } };
    int best = -1;
    uint32_t most = 0;
    for (int k = 0; k < 4; k++)
        if (part[k].x2 >= part[k].x1 && part[k].y2 >= part[k].y1 && lv_area_get_size(&part[k]) > most)
        {
            best = k;
            most = lv_area_get_size(&part[k]);
        }
    if (best < 0) return false;
    *s = part[best];
    return true;
}
static bool sm_trim_children(lv_obj_t *parent, lv_area_t *s, bool photo)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); i++)
    {
        lv_obj_t *o = lv_obj_get_child(parent, i);
        if (o == sl_night_veil && !photo) continue;   /* one even black: the same at every row */
        if (!sm_trim(o, s)) return false;
    }
    return true;
}
/* Home's photo as it lies on the screen, or NULL: none, one that moves, or not ready */
static const uint16_t *sm_photo(void)
{
    int id = wallpaper_id(false);
    const void *px = NULL;
    const lv_image_header_t *h = NULL;
    if (id >= 1 && id <= 4)
    {
        const struct wallpaper_cache *c = &wallpaper_caches[0];
        uint32_t bg = lv_color_to_u32(lv_obj_get_style_bg_color(mt.page, 0)) & 0xffffff;
        if (!c->pending && wallpaper_cache_fits(c, id, W, H, bg)) { px = c->buf->data; h = &c->buf->header; }
    }
    else
    {
        const lv_image_dsc_t *d = id >= 5 && id <= 7 ? wallpaper_image(id, false) :
                                  wall_own_at(id) >= 0 ? wall_own_dsc(id, false) :
                                  id >= WALL_CARD && id <= WALL_LAST ? wallpaper_card(id, false) : NULL;
        if (d) { px = d->data; h = &d->header; }
    }
    return h && h->cf == LV_COLOR_FORMAT_RGB565 && h->w == W && h->h == H && h->stride == W * 2 ? px : NULL;
}
/* What shows between the tiles: the photo, or the page's one colour in flat */
static const uint16_t *home_photo_px(lv_obj_t *page, uint16_t *flat)
{
    int id = wallpaper_id(false);
    lv_color_t c = id == WALL_COLOR ? lv_color_hex(wall_color()) : lv_obj_get_style_bg_color(page, 0);
    *flat = lv_color_to_u16(c);
    return id == 8 ? (const uint16_t *)wallpaper_image(8, false)->data : sm_photo();
}
/* s cut down to where o's rows can be moved: one flat colour behind them, or the photo behind the tiles */
static bool sm_ground(lv_obj_t *o, lv_area_t *s, const uint16_t **photo)
{
    if (lv_obj_get_style_opa_recursive(o, 0) < LV_OPA_MAX) return false;
    bool ground = false;
    lv_obj_t *from = NULL, *c;
    for (c = o; c; from = c, c = lv_obj_get_parent(c))
    {
        bool wall = false;
        if (lv_obj_get_layer_type(c) != LV_LAYER_TYPE_NONE || lv_obj_has_flag(c, LV_OBJ_FLAG_OVERFLOW_VISIBLE) ||
            (lv_obj_get_style_clip_corner(c, 0) && lv_obj_get_style_radius(c, 0)) || (!ground && sm_draws(c, &wall)))
            return false;
        bool after = false;                /* over the ground, what comes before the path is seen too */
        for (uint32_t i = 0; i < lv_obj_get_child_count(c); i++)
        {
            lv_obj_t *k = lv_obj_get_child(c, i);
            if (k == from) after = true;
            else if (c == o ? lv_obj_has_flag(k, LV_OBJ_FLAG_FLOATING) : !ground || after)
                if (!sm_trim(k, s)) return false;
        }
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_SCROLLABLE) && lv_obj_get_scrollbar_mode(c) != LV_SCROLLBAR_MODE_OFF &&
            lv_obj_get_style_width(c, LV_PART_SCROLLBAR) > 0 && lv_obj_get_style_bg_opa(c, LV_PART_SCROLLBAR) > 0)
        {
            /* its whole column, even when LVGL says it isn't shown: the last bar may still be on the screen */
            int32_t w = lv_obj_get_style_width(c, LV_PART_SCROLLBAR);
            if (lv_obj_get_style_base_dir(c, LV_PART_SCROLLBAR) == LV_BASE_DIR_RTL)
                s->x1 = LV_MAX(s->x1, c->coords.x1 + w + lv_obj_get_style_pad_left(c, LV_PART_SCROLLBAR) + 1);
            else
                s->x2 = LV_MIN(s->x2, c->coords.x2 - w - lv_obj_get_style_pad_right(c, LV_PART_SCROLLBAR) - 1);
        }
        if (ground) continue;
        lv_opa_t opa = lv_obj_get_style_bg_opa(c, 0);
        bool line = lv_obj_get_style_border_width(c, 0) > 0 && lv_obj_get_style_border_opa(c, 0) > 0;
        if (opa <= LV_OPA_MIN && !line && !lv_obj_get_style_bg_image_src(c, 0) && !wall) continue;
        if (opa < LV_OPA_MAX || line || lv_obj_get_style_bg_image_src(c, 0) || lv_obj_get_style_radius(c, 0) ||
            lv_obj_get_style_bg_grad_dir(c, 0) != LV_GRAD_DIR_NONE || !lv_area_is_in(s, &c->coords, 0))
            return false;
        ground = true;
        int id = wall ? wallpaper_id(false) : 0;
        if (id && id != WALL_COLOR)
        {
            if (o != mt.body || c != mt.page || mt.edit || mt.dragging || c->coords.x1 || c->coords.y1 ||
                (sl_night_veil && !lv_obj_has_flag(sl_night_veil, LV_OBJ_FLAG_HIDDEN)) || !(*photo = sm_photo()) ||
                !lv_area_intersect(s, s, &mt.grid->coords))   /* the words below the tiles lie on the photo itself */
                return false;
        }
    }
    if (!ground) return false;
    if (from != lv_layer_sys() && from != lv_layer_top() && !sm_trim_children(lv_layer_top(), s, *photo)) return false;
    if (from != lv_layer_sys() && !sm_trim_children(lv_layer_sys(), s, *photo)) return false;
    return s->x2 >= s->x1 && s->y2 >= s->y1;
}
static int sm_tiles(const lv_area_t *s, lv_area_t *t, int max)
{
    int n = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(mt.grid); i++)
    {
        lv_obj_t *o = lv_obj_get_child(mt.grid, i);
        lv_area_t x;
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
        if (!lv_area_intersect(&x, &o->coords, s))
        {
            if (lv_obj_get_ext_draw_size(o)) return -1;
            continue;
        }
        if (n == max || lv_obj_get_style_bg_opa(o, 0) < LV_OPA_MAX || lv_obj_get_style_opa(o, 0) < LV_OPA_MAX ||
            lv_obj_get_style_radius(o, 0) || lv_obj_get_style_bg_grad_dir(o, 0) != LV_GRAD_DIR_NONE ||
            lv_obj_get_ext_draw_size(o) || lv_obj_get_layer_type(o) != LV_LAYER_TYPE_NONE ||
            lv_obj_has_flag(o, LV_OBJ_FLAG_OVERFLOW_VISIBLE))
            return -1;
        int k = n++;
        for (; k > 0 && t[k - 1].x1 > x.x1; k--) t[k] = t[k - 1];   /* left to right */
        t[k] = x;
    }
    return n;
}
/* The rows of s that hold a tile's round corners, top to bottom, near ones as one: how many, -1 for too many */
#define SM_BANDS 8
static int sm_corners(const lv_area_t *s, lv_area_t *b)
{
    int n = 0, r = mt_radius();
    for (uint32_t i = 0; r && i < lv_obj_get_child_count(mt.grid); i++)
    {
        lv_obj_t *o = lv_obj_get_child(mt.grid, i);
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
        for (int k = 0; k < 2; k++)
        {
            lv_area_t a = { s->x1, k ? o->coords.y2 - r + 1 : o->coords.y1, s->x2, k ? o->coords.y2 : o->coords.y1 + r - 1 };
            if (!lv_area_intersect(&a, &a, s)) continue;
            for (int j = 0; j < n; j++)    /* one it meets or nearly: taken into this one */
                if (a.y1 <= b[j].y2 + 16 && b[j].y1 <= a.y2 + 16)
                {
                    lv_area_join(&a, &a, &b[j]);
                    b[j] = b[--n];
                    j = -1;
                }
            if (n == SM_BANDS) return -1;
            b[n++] = a;
        }
    }
    return n;
}
static void sm_strip(int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    lv_area_t a = { x1, y1, x2, y2 };
    if (x2 >= x1 && y2 >= y1) lv_inv_area(disp, &a);
}
/* Called by lv_obj_scroll_by_raw with o's children already in their new places */
static bool sm_move(lv_obj_t *o, int32_t dx, int32_t dy)
{
    if (!sm_on || !sl_direct || dx || !dy || disp->prev_scr || disp->rendering_in_progress ||
        !lv_display_is_invalidation_enabled(disp)) return false;
    lv_area_t v = o->coords, s, tile[TL_COUNT], band[SM_BANDS];
    const lv_area_t screen = { 0, 0, W - 1, H - 1 };
    if (!lv_obj_area_is_visible(o, &v) || !lv_area_intersect(&v, &v, &screen)) return false;
    if (disp->inv_p + 8 > LV_INV_BUF_SIZE) return false;   /* the strips below, one perhaps cut in four round the player */
    for (uint32_t i = 0; i < disp->inv_p; i++)
        if (lv_area_is_in(&v, &disp->inv_areas[i], 0)) return true;   /* all of it is drawn anyway */
    s = v;
    const uint16_t *photo = NULL;
    if (!sm_ground(o, &s, &photo)) return false;
    int far = dy < 0 ? -dy : dy, w = lv_area_get_width(&s), n = 0;
    if (lv_area_get_size(&s) < lv_area_get_size(&v) / 2 || far >= lv_area_get_height(&s) / 2) return false;
    int bands = photo ? sm_corners(&s, band) : 0;
    if (bands < 0 || disp->inv_p + 8 + bands > LV_INV_BUF_SIZE) return false;
    if (photo && (n = sm_tiles(&s, tile, TL_COUNT)) < 0) return false;
    /* what waits to be drawn moves too: each area also takes in where its part of s lands */
    uint32_t waiting = 0;
    for (uint32_t i = 0; i < disp->inv_p; i++)
    {
        lv_area_t *a = &disp->inv_areas[i], x;
        if (!lv_area_intersect(&x, a, &s)) continue;
        lv_area_move(&x, 0, dy);
        if (!lv_area_intersect(&x, &x, &s)) continue;
        lv_area_join(a, a, &x);
        waiting += lv_area_get_size(a);
    }
    if (waiting > lv_area_get_size(&s) / 2) return false;

    uint16_t *fb = (uint16_t *)SL_SCREEN_PIXELS();
    lv_area_t d = s;                       /* the rows written */
    if (dy < 0) d.y2 += dy; else d.y1 += dy;
    uint64_t t0 = sl_perf_now_us();
    for (int k = 0, rows = lv_area_get_height(&d); k < rows; k++)
    {
        int y = dy < 0 ? d.y1 + k : d.y2 - k;   /* a row is read before it is written over */
        uint16_t *to = fb + y * W;
        memcpy(to + s.x1, fb + (y - dy) * W + s.x1, (size_t)w * 2);
        if (!photo) continue;
        int x = s.x1;
        for (int j = 0; j < n; j++)
        {
            if (y < tile[j].y1 || y > tile[j].y2) continue;
            if (tile[j].x1 > x) memcpy(to + x, photo + y * W + x, (size_t)(tile[j].x1 - x) * 2);
            x = LV_MAX(x, tile[j].x2 + 1);
        }
        if (x <= s.x2) memcpy(to + x, photo + y * W + x, (size_t)(s.x2 + 1 - x) * 2);
    }
    sm_us += (unsigned long)(sl_perf_now_us() - t0);
    sm_strip(v.x1, v.y1, v.x2, d.y1 - 1);
    sm_strip(v.x1, d.y2 + 1, v.x2, v.y2);
    sm_strip(v.x1, d.y1, d.x1 - 1, d.y2);
    sm_strip(d.x2 + 1, d.y1, v.x2, d.y2);
    for (int k = 0; k < bands; k++) sm_strip(band[k].x1, band[k].y1, band[k].x2, band[k].y2);
    dirty_x1 = LV_MIN(dirty_x1, d.x1); dirty_y1 = LV_MIN(dirty_y1, d.y1);   /* flush_cb sends the moved rows too */
    dirty_x2 = LV_MAX(dirty_x2, d.x2); dirty_y2 = LV_MAX(dirty_y2, d.y2);
    sl_flushed_px += lv_area_get_size(&d);
    sm_px += lv_area_get_size(&d);
    sm_steps++;
    sm_moved = true;
    sm_rest.owed = true; sm_rest.at = sl_ms(); sm_rest.v = v;
    return true;
}
static void sm_drawn(lv_event_t *e) { (void)e; sm_moved = false; }
/* From the housekeeping pass: a page that moved is drawn whole once, at rest, so nothing a step
 * could have missed stays longer than the glide */
static void sm_settle(void)
{
    if (!sm_rest.owed || sl_ms() - sm_rest.at < 300) return;
    sm_rest.owed = false;
    if (sm_on) lv_inv_area(disp, &sm_rest.v);
}
/* Before the screen's own pixels are read (the glass): the moved frame is finished first */
static bool sm_waiting(void) { return sm_moved; }
static void sm_finish(void)
{
    if (sm_moved && !disp->rendering_in_progress) lv_refr_now(disp);
}
static void sm_init(void)
{
    lv_obj_scroll_move_cb = sm_move;
    lv_display_add_event_cb(disp, sm_drawn, LV_EVENT_REFR_READY, NULL);
}
