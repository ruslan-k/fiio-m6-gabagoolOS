/* Preview: the button at the top right of Start picture, Turn-off screen, Screensaver, USB mode screen and the
 * wallpaper pages. What it shows is the player's own: the start's splash over Home, the goodbye, the screensaver,
 * the lock screen, and Home as it is built, so none of it can look other than it will. Only USB mode's screen is
 * Rockbox's to draw (gui/usb_screen.c): the same pictures here, in the same places. Nothing is chosen by looking: a tap goes back. A wallpaper's preview also has
 * the others a swipe away, and a card with its name and "Use this wallpaper" that slides off after a moment. */
enum { PV_NONE, PV_HOME, PV_LOCK, PV_START, PV_OFF, PV_SAVER, PV_USB };
#define PV_CARD_MS  3500
#define PV_STILL_MS 1300                 /* a still start picture, before Home comes */
#define PV_HOME_MS  900                  /* Home after it */
#define PV_SAVE_MS  900                  /* the goodbye while a real one saves */
#define PV_DARK_MS  700                  /* the screen dark at its end */
static struct
{
    int what, step;
    lv_obj_t *root, *card, *splash;
    lv_timer_t *timer;
    uint32_t t0, card_t0, due;
    uint8_t ids[WALL_LAST + 1];          /* the wallpapers, in the page's order */
    int n, at, home;                     /* home: what the Home under it was built for (pv_home_kind) */
    bool more, wheel;                    /* the goodbye's GIF has frames to come; a colour from the wheel */
    int press_x, press_y;
} pv;
static bool pv_shown(void) { return pv.what != PV_NONE; }
/* Home is what shows, by itself or in a preview */
static bool home_shown(void) { return npages <= 1 || pv.what == PV_HOME || pv.what == PV_START; }

/* its words and cards are made for the wallpaper: dark or not, plain or not */
static int pv_home_kind(void) { int id = wallpaper_id(false); return (wallpaper_dark(id) ? 2 : 0) | (id > 0); }
/* Home built again where it was, under the pages open over it */
static void pv_home_fit(void)
{
    if (pv.home == pv_home_kind()) { lv_obj_invalidate(pages[0]); statusbar_retheme(); return; }
    int n = npages, z = lv_obj_get_index(pages[0]);
    lv_anim_delete(pages[0], NULL);
    lv_obj_delete(pages[0]);
    home_settings_icon = NULL;
    npages = 0;
    home_page();
    npages = n;
    lv_obj_move_to_index(pages[0], z);
    pv.home = pv_home_kind();
    statusbar_retheme();
}
/* Home in place of the page on top, or that page again */
static void pv_home_show(bool on)
{
    lv_obj_t *top = pages[npages - 1], *home = pages[0];
    lv_anim_delete(top, NULL);
    lv_anim_delete(home, NULL);
    lv_obj_set_x(top, 0);
    lv_obj_set_x(home, on ? 0 : -W * 3 / 10);
    lv_obj_update_flag(top, LV_OBJ_FLAG_HIDDEN, on);
    lv_obj_update_flag(home, LV_OBJ_FLAG_HIDDEN, !on);
    statusbar_retheme();
}

/* the start */
static void pv_splash_deleted(lv_event_t *e) { if (lv_event_get_target(e) == pv.splash) pv.splash = NULL; }
static void pv_splash_end(void)
{
    if (show_timer) show_end();
    else if (pv.splash)
    {
        splash_gif_stop();
        lv_obj_delete(pv.splash);
        splash = splash_word = NULL;
        bootlogo_free();
    }
}
static uint16_t *pv_copy(const uint16_t *px, int w, int h)
{
    uint16_t *p = px ? malloc((size_t)w * h * 2) : NULL;
    if (p) memcpy(p, px, (size_t)w * h * 2);
    return p;
}
/* the picture the large page shows, as the start's; false: no memory for it */
static bool pv_start_pic(void)
{
    int w = blp.dsc.header.w, h = blp.dsc.header.h;
    char path[MAX_PATH];
    uint16_t *px = NULL;
    bootlogo_free();
    if (blp_is_gif(blp.at) && blp_path(blp.at, path, sizeof path))
    {
        int fd = open(path, O_RDONLY);
        struct sl_gif *g = fd >= 0 ? malloc(sizeof *g) : NULL;
        if (g && sl_gif_open(g, fd) == 0 && g->w == w && g->h == h && (px = calloc((size_t)w * h, 2)) != NULL &&
            sl_gif_next(g, px) < 0) { free(px); px = NULL; }
        free(g);
        if (fd >= 0) close(fd);
        if (!px) return false;
        strlcpy(splash_gif.path, path, sizeof splash_gif.path);
        splash_gif.on = true;
    }
    else if (!(px = pv_copy(blp.px, w, h))) return false;
    bootlogo_px = px;
    bootlogo_dsc_set(&bootlogo_dsc, px, w, h);
    return true;
}
static void pv_start_tick(void)
{
    uint32_t ms = lv_tick_get() - pv.t0;
    if (pv.step == 0 && ms >= (splash_gif.on ? 150u : PV_STILL_MS))
    {
        pv.step = 1;
        splash_fade_out();
        lv_obj_move_foreground(pv.root);     /* the taps stay the preview's */
    }
    else if (pv.step == 1 && !pv.splash) { pv.step = 2; pv.t0 = lv_tick_get(); }
    else if (pv.step == 2 && ms >= PV_HOME_MS) pv_close();
}

/* the goodbye */
static bool pv_off_pic(void)
{
    char path[MAX_PATH];
    int w = blp.dsc.header.w, h = blp.dsc.header.h;
    byo_free();
    if (blp_is_gif(blp.at) && blp_path(blp.at, path, sizeof path)) { if (!byo_gif(path, &w, &h)) return false; }
    else if (!(byo.px = pv_copy(blp.px, w, h))) return false;
    bootlogo_dsc_set(&byo.dsc, byo.px, w, h);
    return true;
}
static void pv_off_tick(void)
{
    uint32_t ms = lv_tick_get() - pv.t0;
    if (pv.step == 0 && ms >= PV_SAVE_MS)
    {
        pv.step = 1;
        pv.t0 = lv_tick_get();
        pv.due = sl_ms() + (uint32_t)byo.delay;
        pv.more = byo.g != NULL && byo.g->frames > 0;
        if (bye_kind == BYE_TAG) bye_shine_at(0);
    }
    else if (pv.step == 1)
    {
        bool over = true;
        if (bye_kind == BYE_TAG) { bye_shine_at(ms); over = ms >= BYE_SHINE_MS; }
        else if (bye_kind == BYE_PICTURE)
        {
            if (pv.more && ms < BYE_GIF_MOST_MS) { pv.more = byo_step(&pv.due); return; }
            over = sl_ms() - byo.t0 >= BYE_STILL_MS;
        }
        if (!over) return;
        lv_obj_add_flag(lv_obj_get_parent(bye_logo), LV_OBJ_FLAG_HIDDEN);   /* and the light goes */
        lv_obj_add_flag(byo.img, LV_OBJ_FLAG_HIDDEN);
        pv.step = 2;
        pv.t0 = lv_tick_get();
    }
    else if (pv.step == 2 && ms >= PV_DARK_MS) pv_close();
}

/* the wallpapers */
static void pv_lock_fit(void)
{
    if (!sl_power_overlay) return;
    lp_theme(sl_power_image_wallpaper());
    lv_obj_invalidate(sl_power_overlay);
}
static void pv_card_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void pv_card_gone(lv_anim_t *a) { if (a->var == pv.card) pv.card = NULL; lv_obj_delete(a->var); }
static void pv_use_cb(lv_event_t *e)
{
    (void)e;
    bool lock = pv.what == PV_LOCK, wheel = pv.wheel;
    int id = pv.ids[pv.at];
    pv_close();
    if (id == WALL_TRY) blp_done_cb(NULL);
    else if (wheel) accent_apply_cb(NULL);
    else wallpaper_use(lock, id);
}
static void pv_card_show(void)
{
    bool lock = pv.what == PV_LOCK;
    int id = pv.ids[pv.at], in = SET_INNER - 2 * SL_INSET;
    if (pv.card) lv_obj_delete(pv.card);
    lv_obj_t *c = pv.card = box(pv.root);
    lv_obj_set_size(c, SET_INNER, LV_SIZE_CONTENT);
    lv_obj_align(c, LV_ALIGN_BOTTOM_MID, 0, -SL_GUTTER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);   /* beside its button is not "go back" */
    lv_obj_remove_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, sl_zune() ? 0 : SL_R_LG, 0);
    hairline(c);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(c, SL_INSET, 0);
    lv_obj_set_style_pad_ver(c, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(c, SL_SP_XS, 0);
    char b[160];
    if (id == WALL_TRY) blp_called(blp.at, b, sizeof b);
    lv_obj_t *l = text(c, id == WALL_TRY ? b : wall_names[id], &ss_semibold_23, C_TEXT);
    lv_obj_set_width(l, in);
    if (id == WALL_TRY) label_lines(l, 1);
    lv_obj_t *h = text(c, pv.n > 1 ? "Swipe for the next one. Tap to go back." : "Tap to go back.", &ss_regular_18, C_SUB);
    lv_obj_set_width(h, in);
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    if (sl_ui_rtl()) { lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0); lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_RIGHT, 0); }
    bool now = id == WALL_TRY ? blp_in_use(blp.at) : !pv.wheel && id == (lock ? global_settings.sloppy_lock_wallpaper : global_settings.sloppy_home_wallpaper);
    if (now) lv_obj_set_width(text(c, "In use now", &ss_semibold_18, C_ACCENT_TXT), in);
    else lv_obj_set_style_margin_top(mn_pill(c, pv.wheel ? "Use this color" : "Use this wallpaper", in, 56, true, pv_use_cb, NULL), SL_SP_S, 0);
    if (now && sl_ui_rtl()) lv_obj_set_style_text_align(lv_obj_get_child(c, 2), LV_TEXT_ALIGN_RIGHT, 0);
    pv.card_t0 = lv_tick_get();
}
static void pv_card_tick(void)
{
    if (!pv.card || !pv.card_t0 || lv_tick_get() - pv.card_t0 < PV_CARD_MS) return;
    pv.card_t0 = 0;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, pv.card);
    lv_anim_set_exec_cb(&a, pv_card_y);
    lv_anim_set_values(&a, 0, lv_obj_get_height(pv.card) + SL_GUTTER);
    lv_anim_set_duration(&a, SL_T_SLOW);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&a, pv_card_gone);
    lv_anim_start(&a);
}
/* the wallpaper at at, on the real thing, without choosing it */
static void pv_wall(int at)
{
    bool lock = pv.what == PV_LOCK;
    pv.at = at;
    wall_peek[lock] = pv.ids[at];
    wallpaper_card_trim();
    wall_own_trim();
    if (!wallpaper_id(lock) && pv.ids[at]) toast_warn("Not enough memory");   /* its picture could not be read: plain */
    if (lock) pv_lock_fit();
    else pv_home_fit();
    pv_card_show();
}

/* USB mode's: your own picture, the dog, or the plug, in the middle on black: the one chosen, or the large page's */
static lv_image_dsc_t pv_usb_dsc;
static uint16_t *pv_usb_px;
static bool pv_usb_pic(void)
{
    int w = blp.dsc.header.w, h = blp.dsc.header.h;
    if (!blp.page) usblogo_take();
    if (sl_usb_picture) { bootlogo_dsc_set(&pv_usb_dsc, sl_usb_picture, sl_usb_picture_w, sl_usb_picture_h); return true; }
    pv_usb_px = blp.page ? pv_copy(blp.px, w, h) : usb_builtin(global_settings.sloppy_usb_classic, &w, &h);
    if (!pv_usb_px) return false;
    bootlogo_dsc_set(&pv_usb_dsc, pv_usb_px, w, h);
    return true;
}
static void pv_usb_end(void)
{
    lv_image_set_src(lv_obj_get_child(pv.root, 0), NULL);
    lv_image_cache_drop(&pv_usb_dsc);
    free(pv_usb_px);
    pv_usb_px = NULL;
    usblogo_let_go();
}

static void pv_touch_cb(lv_event_t *e)
{
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) { pv.press_x = p.x; pv.press_y = p.y; return; }
    int dx = p.x - pv.press_x, dy = p.y - pv.press_y;
    if (pv.n > 1 && LV_ABS(dx) >= BLP_TURN && LV_ABS(dx) > LV_ABS(dy))
    {
        sfx_play(SFX_UI_TICK);
        pv_wall((pv.at + (dx < 0 ? 1 : pv.n - 1)) % pv.n);
    }
    else if (LV_ABS(dx) < BLP_TURN && LV_ABS(dy) < BLP_TURN) { sfx_play(SFX_UI_BACK); pv_close(); }
}
static void pv_tick(lv_timer_t *t)
{
    (void)t;
    if (sl_power_is_locked() || po_is_open() || np_open || qp_is_visible()) { pv_close(); return; }
    if (pv.what == PV_START) pv_start_tick();
    else if (pv.what == PV_OFF) pv_off_tick();
    else pv_card_tick();
}
/* everything as it was: the page the button is on, and what was chosen */
static void pv_close(void)
{
    if (!pv.what) return;
    int what = pv.what;
    if (what == PV_START) pv_splash_end();
    if (what == PV_SAVER) { sv_hide(); sv_try = false; }
    if (what == PV_USB) pv_usb_end();
    pv.what = PV_NONE;
    lv_timer_delete(pv.timer);
    pv.card = NULL;
    lv_obj_add_flag(pv.root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(pv.root);            /* its own press may be what closed it */
    wall_peek[0] = wall_peek[1] = wall_peek_color = -1;
    if (what == PV_OFF) { bye_away(); bye_as = -1; bye_forget(); }
    if (what == PV_LOCK)
    {
        if (!sl_power_is_locked())
        {
            lv_anim_delete(sl_power_overlay, sl_power_overlay_set_y);
            lv_obj_add_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN);
        }
        pv_lock_fit();
    }
    if (what == PV_HOME) pv_home_fit();
    if (what == PV_HOME || what == PV_START) pv_home_show(false);
    wallpaper_card_trim();
    wall_own_trim();
}
static bool pv_open(int what)
{
    if (pv.what || npages < 2 || sl_power_is_locked() || po_is_open()) return false;
    ps_end();
    memset(&pv, 0, sizeof pv);
    if (what == PV_START && !splash)
    {
        bool own = !blp.page ? bootlogo_load() : blp.at > 0 && pv_start_pic();
        if (blp.page && blp.at > 0 && !own) { toast_warn("Not enough memory"); return false; }
        splash_build_as(own);
        pv.splash = splash;
        lv_obj_add_event_cb(splash, pv_splash_deleted, LV_EVENT_DELETE, NULL);
    }
    else if (what == PV_START) return false;
    if (what == PV_OFF)
    {
        if (blp.page && blp.at > 0 && !pv_off_pic()) { toast_warn("Not enough memory"); return false; }
        bye_as = !blp.page ? -1 : blp.at > 0 ? BYE_PICTURE : BYE_TAG;
        bye_saving = bye_shone = false;
        bye_show(BYE_OFF, true);
    }
    if (what == PV_LOCK) sl_power_overlay_show(true);
    if (what == PV_SAVER) { sv_try = true; sv_show(); }
    if (what == PV_USB && !pv_usb_pic()) { toast_warn("Not enough memory"); return false; }
    pv.what = what;
    pv.home = pv_home_kind();
    if (what == PV_HOME || what == PV_START) pv_home_show(true);
    pv.root = box(lv_layer_top());
    lv_obj_set_size(pv.root, W, H);
    lv_obj_add_flag(pv.root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pv.root, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(pv.root, pv_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(pv.root, pv_touch_cb, LV_EVENT_RELEASED, NULL);
    if (what == PV_USB)
    {
        lv_obj_set_style_bg_color(pv.root, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(pv.root, LV_OPA_COVER, 0);
        lv_obj_t *i = lv_image_create(pv.root);
        lv_image_set_src(i, &pv_usb_dsc);
        lv_obj_set_pos(i, (W - (int)pv_usb_dsc.header.w) / 2, (H - (int)pv_usb_dsc.header.h) / 2);
    }
    pv.t0 = lv_tick_get();
    pv.timer = lv_timer_create(pv_tick, 20, NULL);
    return true;
}
/* the large page's picture, as a wallpaper */
static void pv_try(void)
{
    bool lock = blp.wall == 2;
    int id = blp_wall_id(blp.at);
    if (id >= 0)                         /* the player's own: itself, moving if it does */
    {
        if (!pv_open(lock ? PV_LOCK : PV_HOME)) return;
        pv.n = 1;
        pv.ids[0] = (uint8_t)id;
        pv_wall(0);
        return;
    }
    uint16_t *px = blp.px ? wall_own_room() : NULL;
    if (!px) { toast_warn("Not enough memory"); return; }
    if (!pv_open(lock ? PV_LOCK : PV_HOME)) { free(px); return; }
    memcpy(px, blp.px, WALL_PX * 2);
    wall_own_free(2);
    wall_own_set(2, px);
    pv.n = 1;
    pv.ids[0] = WALL_TRY;
    pv_wall(0);
}
static void pv_logo_cb(lv_event_t *e)
{
    (void)e;
    if (blp.page && blp.state == BLP_OPENING) { blp.peek = true; return; }   /* blp_tick comes back here with it */
    blp.peek = false;
    if (blp.wall) { if (blp.page && blp.state == BLP_SHOWN) pv_try(); return; }
    if (!blp.page || blp.state == BLP_SHOWN) pv_open(blp.usb ? PV_USB : blp.off ? PV_OFF : PV_START);
}
static void pv_saver_cb(lv_event_t *e)
{
    (void)e;
    if (sv_style()) pv_open(PV_SAVER);
    else toast("The screen goes dark as usual");
}
static void pv_usb_cb(lv_event_t *e) { (void)e; pv_open(PV_USB); }
static void pv_wall_cb(lv_event_t *e)
{
    bool lock = (intptr_t)lv_event_get_user_data(e) != 0;
    int now = wallpaper_id(lock) ? wall_set_id(lock) : 0, at = 0;
    if (!pv_open(lock ? PV_LOCK : PV_HOME)) return;
    for (int i = 0; i <= WALL_LAST; i++)
    {
        if (!wall_offered(i, lock)) continue;
        if (i == now) at = pv.n;
        pv.ids[pv.n++] = (uint8_t)i;
    }
    pv_wall(at);
}
/* the colour the wheel shows now */
static void pv_color_cb(lv_event_t *e)
{
    (void)e;
    uint32_t c = accent_pick_rgb();
    if (!pv_open(accent_for_wall == 2 ? PV_LOCK : PV_HOME)) return;
    wall_peek_color = (int)(c & 0xffffff);
    pv.wheel = true;
    pv.n = 1;
    pv.ids[0] = WALL_COLOR;
    pv_wall(0);
}
