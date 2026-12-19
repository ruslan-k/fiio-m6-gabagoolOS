/* Santa crosses the lock screen once on a wake by a person, right to left in every language;
 * tap him and he flies back once. 1 to 26 December with the clock set, first wake of a day then
 * at most every half hour; Happy Holiday mode switches him. Nothing runs outside a flight. */
#include "sloppy_santa_art.h"

#define SANTA_W      (290 + 64)          /* the sleigh and the team ahead of it, and the snow behind */
#define SANTA_H      112
#define SANTA_Y      196                 /* under the clock */
#define SANTA_TICK   40
#define SANTA_MS     3000
#define SANTA_RED    0xb3122e            /* a cool crimson, never an orange red */
static struct
{
    lv_obj_t *obj;
    lv_timer_t *timer;
    unsigned char *flip;                 /* the pictures turned round, when he flies from the right */
    lv_image_dsc_t deer[SANTA_STRIDES], sled, suit;
    uint32_t start;
    bool left;                           /* flying right to left */
    bool back;                           /* this is the flight back: a tap asks for no third */
    int day;                             /* the day of December he last came, and when */
    uint32_t last;
} santa;
static int santa_pretend;                /* tests: this day of December, whatever the clock says */

static int santa_day(void)
{
    if (santa_pretend) return santa_pretend;
    struct tm *tm = get_time();
    if (!tm || tm->tm_year + 1900 < 2026 || tm->tm_mon != 11 || tm->tm_mday > 26) return 0;
    return tm->tm_mday;
}
static bool santa_month(void)
{
    if (santa_pretend) return true;
    struct tm *tm = get_time();
    return tm && tm->tm_year + 1900 >= 2026 && tm->tm_mon == 11;
}
static void santa_dsc(lv_image_dsc_t *d, const unsigned char *px, int w, int h)
{
    lv_image_cache_drop(d);              /* the same address held the picture facing the other way */
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_A8;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w;
    d->data = px;
    d->data_size = (uint32_t)w * h;
}
static void santa_mirror(unsigned char *to, const unsigned char *from, int w, int h)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) to[y * w + x] = from[y * w + w - 1 - x];
}
/* the pictures for this flight: as drawn (he faces right), or turned round */
static bool santa_pictures(bool left)
{
    free(santa.flip);
    santa.flip = NULL;
    if (!left)
    {
        for (int k = 0; k < SANTA_STRIDES; k++) santa_dsc(&santa.deer[k], santa_deer[k], SANTA_DEER_W, SANTA_DEER_H);
        santa_dsc(&santa.sled, santa_sled, SANTA_SLED_W, SANTA_SLED_H);
        santa_dsc(&santa.suit, santa_suit, SANTA_SUIT_W, SANTA_SUIT_H);
        return true;
    }
    const size_t deer = SANTA_DEER_W * SANTA_DEER_H, sled = SANTA_SLED_W * SANTA_SLED_H, suit = SANTA_SUIT_W * SANTA_SUIT_H;
    unsigned char *p = santa.flip = malloc(deer * SANTA_STRIDES + sled + suit);
    if (!p) return false;
    for (int k = 0; k < SANTA_STRIDES; k++, p += deer)
    {
        santa_mirror(p, santa_deer[k], SANTA_DEER_W, SANTA_DEER_H);
        santa_dsc(&santa.deer[k], p, SANTA_DEER_W, SANTA_DEER_H);
    }
    santa_mirror(p, santa_sled, SANTA_SLED_W, SANTA_SLED_H);
    santa_dsc(&santa.sled, p, SANTA_SLED_W, SANTA_SLED_H);
    p += sled;
    santa_mirror(p, santa_suit, SANTA_SUIT_W, SANTA_SUIT_H);
    santa_dsc(&santa.suit, p, SANTA_SUIT_W, SANTA_SUIT_H);
    return true;
}
static void santa_image(lv_layer_t *layer, const lv_image_dsc_t *src, int x, int y, uint32_t ink, lv_opa_t opa)
{
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = src;
    d.recolor = lv_color_hex(ink);
    d.recolor_opa = LV_OPA_COVER;
    d.opa = opa;
    lv_area_t at = { x, y, x + src->header.w - 1, y + src->header.h - 1 };
    lv_draw_image(layer, &d, &at);
}
/* a place in the drawing (he faces right, the snow 64 px behind him) to the screen */
static int santa_x(const lv_area_t *a, int x, int w) { return santa.left ? a->x2 - 64 - x - w + 1 : a->x1 + 64 + x; }
static void santa_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    uint32_t ink = snow_ink(), age = lv_tick_get() - santa.start;
    int stride = (int)(age / 90);
    /* the snow he leaves, thinner the further behind */
    snow_shapes();
    for (int k = 0; k < 7; k++)
    {
        int shape = (k * 5 + 1) % 4, bob = snow_sine[(stride * 5 + k * 11) & 63] * 5 / 127;
        santa_image(layer, &snow_dsc[shape], santa_x(&a, -10 - k * 8, snow_flake_size[shape]), a.y1 + 56 + bob + (k * 7) % 9 - 4, ink,
                    (lv_opa_t)(190 - k * 24));
    }
    /* the team ahead of the sleigh, the second a half stride off the first and a touch lower; the traces; the sleigh */
    for (int k = 0; k < 2; k++)
        santa_image(layer, &santa.deer[(stride + k * 2) % SANTA_STRIDES], santa_x(&a, (k ? 242 : 170) - SANTA_DEER_X, SANTA_DEER_W),
                    a.y1 + 58 + (k ? 2 : -2) - SANTA_DEER_Y, ink, LV_OPA_COVER);
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(ink);
    l.width = 1;
    l.opa = LV_OPA_80;
    l.p1.x = santa_x(&a, 97, 1); l.p1.y = a.y1 + 54; l.p2.x = santa_x(&a, 150, 1); l.p2.y = a.y1 + 54;
    lv_draw_line(layer, &l);
    l.p1.x = santa_x(&a, 184, 1); l.p1.y = a.y1 + 52; l.p2.x = santa_x(&a, 222, 1); l.p2.y = a.y1 + 55;
    lv_draw_line(layer, &l);
    santa_image(layer, &santa.suit, santa_x(&a, SANTA_SUIT_X, SANTA_SUIT_W), a.y1 + SANTA_SLED_Y + SANTA_SUIT_Y, SANTA_RED, LV_OPA_COVER);
    santa_image(layer, &santa.sled, santa_x(&a, 0, SANTA_SLED_W), a.y1 + SANTA_SLED_Y, ink, LV_OPA_COVER);
}
static void santa_end(void)
{
    if (santa.timer) lv_timer_delete(santa.timer);
    santa.timer = NULL;
    if (santa.obj) lv_obj_delete(santa.obj);
    santa.obj = NULL;
    free(santa.flip);
    santa.flip = NULL;
}
static void santa_gone(lv_event_t *e) { (void)e; santa.obj = NULL; }
static void santa_step(lv_timer_t *t)
{
    (void)t;
    uint32_t age = lv_tick_get() - santa.start;
    /* the lock screen left, the screen dark, or across: over */
    if (!santa.obj || age >= SANTA_MS || sl_power.mode != SL_POWER_LOCKED || wallpaper_screen_dark) { santa_end(); return; }
    int travel = W + SANTA_W, at = (int)((uint32_t)travel * age / SANTA_MS);
    int bob = snow_sine[(age / 24) & 63] * 6 / 127;                 /* a slow rise and dip */
    lv_obj_set_pos(santa.obj, santa.left ? W - at : at - SANTA_W, SANTA_Y + bob);
    lv_obj_invalidate(santa.obj);
}
static void santa_fly(bool left, bool back);
static void santa_tapped(lv_event_t *e)
{
    (void)e;
    if (santa.back || !santa.obj) return;
    bool left = !santa.left;
    santa_end();
    santa_fly(left, true);
}
static void santa_fly(bool left, bool back)
{
    santa_end();
    if (!sl_power_overlay || !santa_pictures(left)) return;
    santa.left = left;
    santa.back = back;
    santa.start = lv_tick_get();
    santa.obj = lv_obj_create(sl_power_overlay);
    lv_obj_remove_style_all(santa.obj);
    lv_obj_remove_flag(santa.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(santa.obj, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(santa.obj, SANTA_W, SANTA_H);
    lv_obj_set_pos(santa.obj, left ? W : -SANTA_W, SANTA_Y);
    lv_obj_add_event_cb(santa.obj, santa_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(santa.obj, santa_tapped, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(santa.obj, santa_gone, LV_EVENT_DELETE, NULL);
    santa.timer = lv_timer_create(santa_step, SANTA_TICK, NULL);
}
static void santa_set_off(lv_timer_t *t)
{
    lv_timer_delete(t);
    if (sl_power.mode == SL_POWER_LOCKED && !wallpaper_screen_dark && !santa.obj) santa_fly(true, false);   /* from the right, to the left */
}
/* the screen has just come on to the lock screen, woken by 'by' */
static void santa_wake(const char *by)
{
    if (!global_settings.sloppy_holiday || santa.obj || sl_lowbat()) return;
    if (strcmp(by, "a tap") && strcmp(by, "the power key") && strcmp(by, "a key")) return;   /* a person, not the charger or the clock */
    if (sl_power.saver || cb.root || po_is_open()) return;
    int day = santa_day();
    if (!day) return;
    uint32_t now = sl_ms();
    if (day == santa.day && now - santa.last < 30u * 60 * 1000) return;
    santa.day = day;
    santa.last = now;
    lv_timer_create(santa_set_off, 400, NULL);   /* once the wake's own redraws are done */
}
