/* The Preview button: what it shows is what choosing would give, pixel for pixel, and looking changes nothing.
 * Included by ui_test.c after batch_i.inc. SLOPPY_PREV_SHOTS=<dir>: pictures of each. */
static uint16_t pr_kept[W * H], pr_seen[W * H];
static struct user_settings pr_set;
static lv_obj_t *pr_button(void)
{
    lv_obj_t *hdr = lv_obj_get_child(pages[npages - 1], 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(hdr); i++) if (lv_obj_has_flag(lv_obj_get_child(hdr, i), LV_OBJ_FLAG_USER_4)) return lv_obj_get_child(hdr, i);
    assert(!"a Preview button"); return NULL;
}
static void pr_press(void) { key_tap(pr_button()); assert(pv_shown()); }
static void pr_tap(int x, int y) { touch_at(x, y, true); touch_at(x, y, false); frame(50); }
static void pr_swipe(int dx) { int x = W / 2 - dx / 2; touch_at(x, 300, true); touch_at(x + dx / 2, 302, true); touch_at(x + dx, 303, true); touch_at(x + dx, 303, false); frame(50); }
static void pr_wait(int ms) { for (; ms > 0; ms -= 50) frame(50); }
static void pr_copy(uint16_t *to) { lv_obj_invalidate(lv_screen_active()); lv_obj_invalidate(lv_layer_top()); frame(0); memcpy(to, pixels, sizeof pr_kept); }
static void pr_same(const char *what, const uint16_t *a, const uint16_t *b)
{
    int n = 0, x1 = W, y1 = H, x2 = 0, y2 = 0;
    for (int i = 0; i < W * H; i++) if (a[i] != b[i]) { n++; x1 = LV_MIN(x1, i % W); x2 = LV_MAX(x2, i % W); y1 = LV_MIN(y1, i / W); y2 = LV_MAX(y2, i / W); }
    if (!n) return;
    uint16_t *px = (uint16_t *)pixels; static uint16_t was[W * H]; memcpy(was, pixels, sizeof was);
    memcpy(px, a, sizeof was); shot_now("preview-differs-real.ppm"); memcpy(px, b, sizeof was); shot_now("preview-differs-seen.ppm"); memcpy(px, was, sizeof was);
    fprintf(stderr, "%s: %d pixels differ, %d,%d to %d,%d\n", what, n, x1, y1, x2, y2); assert(0);
}
static void pr_unchanged(const char *what) { if (memcmp(&pr_set, &global_settings, sizeof pr_set)) { printf("%s changed a setting\n", what); assert(0); } }
static lv_obj_t *pr_pill(const char *s) { lv_obj_t *b = pv.card ? find_label(pv.card, sl_tr(s)) : NULL; while (b && !lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE)) b = lv_obj_get_parent(b); return b == pv.card ? NULL : b; }
static void pr_shot(const char *dir, const char *n) { char f[MAX_PATH]; if (!dir) return; snprintf(f, sizeof f, "%s/%s.ppm", dir, n); shot_now(f); }

/* the tiles turning by themselves, or not: two pictures of Home are the same only when they do not */
static void pr_tiles(int live) { for (int i = 0; i < mt.n; i++) mt.slot[i].live = live; mt_save(); }
/* Home and the lock screen: the preview, then the same wallpaper chosen for real */
static void pr_walls(bool lock, int style, int look, int lang)
{
    char what[96]; int first, seen = 0;
    au_apply(look, 0, lang); global_settings.sloppy_home_style = style; global_settings.sloppy_home_wallpaper = 5; global_settings.sloppy_lock_wallpaper = 0;
    appearance_reload((void *)2); frame(700); sr_home(); if (style == 1) { pr_tiles(0); appearance_reload((void *)2); frame(700); } wallpaper_page(lock); frame(500); pr_copy(pr_kept); pr_set = global_settings;
    pr_press(); first = pv.at; assert(pv.n >= 10 && pv.ids[first] == wallpaper_id(lock) && pv.card && find_label(pv.card, sl_tr("In use now")) && !pr_pill("Use this wallpaper"));
    do
    {
        int id = pv.ids[pv.at]; snprintf(what, sizeof what, "%s, style %d, look %d, wallpaper %d", lock ? "lock" : "home", style, look, id);
        if (seen) { assert(pv.card && pr_pill("Use this wallpaper")); }
        pr_unchanged(what); pr_wait(4500); assert(!pv.card && pv_shown());
        if (id != 8)     /* it moves */
        {
            pr_copy(pr_seen);
            pr_tap(W / 2, 300); assert(!pv_shown()); pr_unchanged(what); frame(300);
            if (lock) global_settings.sloppy_lock_wallpaper = id; else global_settings.sloppy_home_wallpaper = id;
            if (lock) { sl_power_overlay_show(true); frame(300); }
            else { sr_home(); appearance_reload((void *)2); pr_wait(1500); }
            pr_copy(pr_kept); pr_same(what, pr_kept, pr_seen);
            if (lock) lv_obj_add_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN);
            global_settings = pr_set;
            if (!lock) { appearance_reload((void *)2); frame(700); wallpaper_page(lock); frame(500); }
            pr_press();
            for (int k = 0; k < seen; k++) pr_swipe(-200);
            assert(pv.ids[pv.at] == id);
        }
        pr_swipe(-200); seen++;
    } while (pv.at != first);
    assert(seen == pv.n); pr_swipe(200); assert(pv.at == (first + pv.n - 1) % pv.n); pr_swipe(-200); assert(pv.at == first);
    pr_tap(W / 2, 300); assert(!pv_shown() && wall_peek[0] == -1 && wall_peek[1] == -1); pr_unchanged(what);
    sr_home(); if (style == 1) pr_tiles(1);
}
static void pr_wall_tests(void)
{
    static const struct { bool lock; int style, look, lang; } t[] = { { false, 1, 0, 0 }, { false, 0, 1, 4 }, { false, 2, 3, 0 }, { true, 1, 0, 0 }, { true, 1, 1, 4 } };
    for (int i = 0; i < (int)ARRAYLEN(t); i++) pr_walls(t[i].lock, t[i].style, t[i].look, t[i].lang);
    printf("PASS: Preview of Home and the lock screen: every wallpaper looks just as when it is chosen, on three homes, and looking changes nothing.\n");

    /* the page it came from, as it was; "Use this wallpaper"; the wheel's colour; a page opened over it; locked */
    au_apply(0, 0, 0); global_settings.sloppy_home_style = 1; global_settings.sloppy_home_wallpaper = 0; appearance_reload((void *)2); frame(700); sr_home();
    for (int k = 0; k < 2; k++)
    {
        bool lock = k; int *set = lock ? &global_settings.sloppy_lock_wallpaper : &global_settings.sloppy_home_wallpaper; *set = 0;
        wallpaper_page(lock); frame(500); pr_copy(pr_kept); lv_obj_t *p = pages[npages - 1]; int n = npages;
        pr_press(); pr_swipe(-200); pr_swipe(-200); pr_tap(W / 2, 200); pr_wait(300); assert(npages == n && pages[n - 1] == p); pr_copy(pr_seen); pr_same("the page after a preview", pr_kept, pr_seen);
        pr_press(); pr_swipe(-200); int id = pv.ids[pv.at]; assert(id && *set == 0); key_tap(pr_pill("Use this wallpaper")); assert(!pv_shown()); pr_wait(800); assert(*set == id && npages > 1); sr_home();
        global_settings.sloppy_wall_color = 0x053a4f; accent_page_as(lock ? 2 : 1); frame(500); accent_set_rgb(0xd8c070); frame(50); *set = 0;
        pr_press(); assert(wall_color() != 0x053a4f && pv.n == 1 && pr_pill("Use this color")); pr_swipe(-200); assert(pv_shown() && pv.at == 0); pr_tap(W / 2, 200); assert(!pv_shown() && wall_color() == 0x053a4f && *set == 0);
        pr_press(); key_tap(pr_pill("Use this color")); pr_wait(800); assert(!pv_shown() && *set == WALL_COLOR && global_settings.sloppy_wall_color != 0x053a4f); sr_home(); *set = 0; appearance_reload((void *)2); frame(700);
    }
    wallpaper_page(false); frame(500); pr_press(); home_style_page(); assert(!pv_shown()); frame(500); assert(lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(pages[npages - 1], LV_OBJ_FLAG_HIDDEN)); sr_home();
    wallpaper_page(true); frame(500); pr_press(); sl_power.mode = SL_POWER_LOCKED; frame(100); assert(!pv_shown() && !lv_obj_has_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN)); sl_power.mode = SL_POWER_ACTIVE; lv_obj_add_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN); sr_home();
    printf("PASS: Preview of a wallpaper: back to the page as it was, or used; the color wheel's too; gone when a page opens or the player locks.\n");
}
/* Start picture and Turn-off screen: from the first page the one in use, from the large one the one showing */
static const unsigned char pr_gif[] = { 'G','I','F','8','9','a', 3,0,5,0, 0x80,0,0, 0x10,0x60,0x50, 0xe0,0xc0,0x40,
    0x21,0xf9,4,0,30,0,0,0, 0x2c,0,0,0,0,3,0,5,0,0, 2,4,0x84,0x8f,0x09,0x05,0, 0x21,0xf9,4,0,30,0,0,0, 0x2c,1,0,1,0,1,0,1,0,0, 2,2,0x4c,1,0, 0x3b };
static void pr_logos(const char *dir)
{
    const char *root0 = bootlogo_root; bool offs[] = { false, true };
    bootlogo_root = FAKE_CARD; mkdir(I_LOGO); mkdir(FAKE_CARD "/Offlogo");
    for (int k = 0; k < 2; k++)
    {
        const char *d = k ? FAKE_CARD "/Offlogo" : I_LOGO; char f[MAX_PATH]; snprintf(f, sizeof f, "%s/b.gif", d);
        int fd = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, pr_gif, sizeof pr_gif) == (ssize_t)sizeof pr_gif); sim_close(fd); snprintf(f, sizeof f, "%s/a.jpg", d); i_put(f, 3000);
    }
    while (npages > 1) { page_pop(); frame(400); }
    bootlogo_settled = false; bootlogo_job = 0; i_bootlogo_after_boot(); assert(bootlogo_settled);
    for (int k = 0; k < 2; k++)
    {
        bool off = offs[k]; char n[64];
        global_settings.sloppy_off_screen = 1; logo_page(off); frame(400); i_small_all(); frame(300); pr_copy(pr_kept); int depth = npages;
        pr_shot(dir, off ? "off-page" : "start-page");
        for (int from = 0; from < 4; from++)     /* the first page's, then the built-in one, the still and the GIF large */
        {
            bool ours = from ? from == 1 : i_ticked() == 0;     /* the built-in one */
            if (from) { i_cell(from - 1); i_opened(); frame(200); assert(blp.state == BLP_SHOWN); snprintf(n, sizeof n, "%s-%d-large", off ? "off" : "start", from); pr_shot(dir, n); }
            pr_set = global_settings; lv_obj_t *top = pages[npages - 1];
            fprintf(stderr, "%s %d: built-in %d, picture shown %d of %d\n", off ? "off" : "start", from, ours, blp.page ? blp.at : -1, blg.n);
            pr_press(); int ms = 0, moved = 0; bool lit = false, home = false; assert(off ? bye && !lv_obj_has_flag(bye, LV_OBJ_FLAG_HIDDEN) : splash != NULL);
            assert(off ? bye_kind == (ours ? BYE_TAG : BYE_PICTURE) : (lv_image_get_src(splash_word) == &splash_art_dsc) == ours);
            snprintf(n, sizeof n, "%s-%d", off ? "off" : "start", from); frame(200); pr_shot(dir, n); memcpy(pr_seen, pixels, sizeof pr_seen);
            for (; pv_shown() && ms < 9000; ms += 40)
            {   /* a GIF and a turn-off picture go by the clock, not by the test's */
                usleep(40000); frame(40); if (memcmp(pr_seen, pixels, sizeof pr_seen)) moved++; memcpy(pr_seen, pixels, sizeof pr_seen);
                if (pv.step == 1 && !lit) { lit = true; frame(260); snprintf(n, sizeof n, "%s-%d-moving", off ? "off" : "start", from); pr_shot(dir, n); }
                if (!off && pv.step == 2 && !home) { home = true; assert(!lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN)); snprintf(n, sizeof n, "start-%d-home", from); pr_shot(dir, n); }
            }
            fprintf(stderr, "  %d ms, %d changes; still up %d step %d; home %d splash %d show %d logo %d off %d gif %d/%d as %d\n", ms, moved, pv_shown(), pv.step, home, splash != NULL, show_timer != NULL, bootlogo_px != NULL, byo.px != NULL, byo.g != NULL, splash_gif.g != NULL, bye_as);
            assert(!pv_shown() && moved > 1 && ms > 1200 && (off || home) && !splash && !show_timer && !bootlogo_px && !byo.px && !byo.g && !splash_gif.g && bye_as == -1);
            pr_unchanged("a start or turn-off preview"); assert(pages[npages - 1] == top && !lv_obj_has_flag(top, LV_OBJ_FLAG_HIDDEN)); if (off) assert(!bye);
            /* a tap ends it wherever it has got to */
            static const int at[] = { 60, 700, 1500, 2100, 2700, 3300 };
            for (int j = 0; j < 6; j++) { pr_press(); pr_wait(at[j]); if (pv_shown()) pr_tap(200, 500); assert(!pv_shown() && !splash && !show_timer && !bootlogo_px && !byo.px); pr_wait(400); assert(npages == depth + (from > 0)); }
            if (from) { page_pop(); frame(400); }
        }
        frame(300); pr_copy(pr_seen); pr_same("the page after its previews", pr_kept, pr_seen);
        if (off) { offlogo_switch(0); pr_press(); assert(bye_kind == BYE_NONE); frame(200); for (int i = 0; i < W * H; i++) assert(!pixels[i]); pr_wait(2500); assert(!pv_shown()); offlogo_switch(1); }
        /* tapped while the picture is still being made: it comes when it is there. USB mode, and a real turning off, end it */
        i_cell(1); if (blp.state == BLP_OPENING) { key_tap(pr_button()); assert(!pv_shown()); for (int i = 0; i < 80 && !pv_shown(); i++) frame(30); } else pr_press();
        assert(pv_shown()); start_picture_usb_release(); assert(!pv_shown()); start_picture_usb_back(); pr_wait(800);
        pr_press(); bye_play(false); assert(!pv_shown() && bye && bye_kind != BYE_NONE && !lv_obj_has_flag(bye, LV_OBJ_FLAG_HIDDEN)); bye_cancel(); frame(100);
        while (npages > 1) { page_pop(); frame(400); }
    }
    for (int k = 0; k < 2; k++) { const char *d = k ? FAKE_CARD "/Offlogo" : I_LOGO; char f[MAX_PATH]; snprintf(f, sizeof f, "%s/b.gif", d); remove(f); snprintf(f, sizeof f, "%s/a.jpg", d); remove(f); }
    rmdir(FAKE_CARD "/Offlogo"); rmdir(I_PICS); bootlogo_root = root0;
    printf("PASS: Preview of the start and of turning off: the one in use or the one showing, whole, then back; ended by a tap at any moment, USB mode or a real turning off.\n");
}
/* the card, in every language at two sizes: all of it on the screen, nothing cut */
static void pr_card_tests(void)
{
    for (int lang = 0; lang <= SL_LANG_LAST; lang++) for (int big = 0; big < 2; big++)
    {
        au_apply(big, big * 3, lang); sr_home(); wallpaper_page(false); frame(500); pr_press();
        for (int k = 0; k < pv.n; k++)
        {
            pr_swipe(-200); lv_area_t c; lv_obj_get_coords(pv.card, &c); assert(c.y1 > H / 3 && c.y2 < H && c.x1 >= 0 && c.x2 < W);
            for (uint32_t i = 0; i < lv_obj_get_child_count(pv.card); i++) { lv_obj_t *o = lv_obj_get_child(pv.card, i); if (!lv_obj_check_type(o, &lv_label_class)) o = lv_obj_get_child(o, 0); lv_area_t a; lv_obj_get_coords(o, &a);
                if (a.x1 < c.x1 || a.x2 > c.x2 || a.y2 > c.y2 || strstr(lv_label_get_text(o), "...")) { printf("language %d: \"%s\" doesn't fit\n", lang, lv_label_get_text(o)); assert(0); } }
        }
        pr_tap(W / 2, 100); sr_home();
    }
    printf("PASS: Preview: its card fits in 14 languages at two text sizes.\n");
}
/* USB mode's screen, against the pictures gui/usb_screen.c draws in the middle: the dog, the plug, your own */
static void pr_usb_read(struct bitmap *b, const char *name)
{
    char f[MAX_PATH]; snprintf(f, sizeof f, "%.*s../../bitmaps/native/%s", (int)(strrchr(__FILE__, '/') + 1 - __FILE__), __FILE__, name);
    FILE *fd = fopen(f, "rb"); unsigned char h[54], row[W * 3]; assert(fd && fread(h, 1, 54, fd) == 54 && h[28] == 24);
    int w = h[18] | h[19] << 8, n = h[22] | h[23] << 8, line = (w * 3 + 3) & ~3; assert(w <= W && n <= H);
    uint16_t *px = malloc((size_t)w * n * 2); fseek(fd, h[10] | h[11] << 8, SEEK_SET);
    for (int y = n - 1; y >= 0; y--) { assert((int)fread(row, 1, line, fd) == line); for (int x = 0; x < w; x++) px[y * w + x] = (uint16_t)((row[x * 3 + 2] >> 3) << 11 | (row[x * 3 + 1] >> 2) << 5 | row[x * 3] >> 3); }
    fclose(fd); b->width = w; b->height = n; b->data = (unsigned char *)px;
}
static void pr_usb_is(const char *what, const uint16_t *px, int w, int h)
{
    int bad = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
    {
        int bx = x - (W - w) / 2, by = y - (H - h) / 2; uint16_t c = bx >= 0 && by >= 0 && bx < w && by < h ? px[by * w + bx] : 0;
        if (((uint16_t *)pixels)[y * W + x] != (c == 0xf81f ? 0 : c)) bad++;
    }
    if (bad) { shot_now("preview-usb-differs.ppm"); printf("%s: %d pixels differ\n", what, bad); assert(0); }
}
static void pr_usb_tests(const char *dir)
{
    if (!bm_usblogo.data) { pr_usb_read(&bm_usblogo, "usblogo.480x800x16.bmp"); pr_usb_read(&bm_usbclassic, "usbclassic.176x48x16.bmp"); }
    const char *root0 = bootlogo_root; int was = global_settings.sloppy_usb_classic; bootlogo_root = FAKE_CARD;
    au_apply(0, 0, 0); sr_home();
    for (int k = 0; k < 3; k++)
    {
        global_settings.sloppy_usb_classic = k == 1;
        if (k == 2)
        {
            char path[MAX_PATH], stamp[MAX_PATH + 64]; mkdir(FAKE_CARD "/USBlogo"); i_put(FAKE_CARD "/USBlogo/mine.jpg", 3000); bootlogo_settled = true;
            lv_timer_create(usblogo_tick, 10, NULL); for (int i = 0; i < 200 && !(usblogo_source(path, sizeof path, stamp, sizeof stamp) && usblogo_stamp_is(stamp)); i++) { frame(30); usleep(5000); }
            assert(usblogo_stamp_is(stamp));
        }
        usb_screen_page(); frame(500); i_small_all(); pr_copy(pr_kept); if (!k) pr_shot(dir, "usb-page"); pr_set = global_settings;
        pr_press(); pr_wait(300); pr_shot(dir, k == 2 ? "usb-own" : k ? "usb-classic" : "usb-gabagool");
        if (k == 2) { assert(sl_usb_picture); pr_usb_is("your own USB picture", sl_usb_picture, sl_usb_picture_w, sl_usb_picture_h); }
        else pr_usb_is(k ? "Classic" : "Gabagool", (const uint16_t *)(k ? &bm_usbclassic : &bm_usblogo)->data, (k ? &bm_usbclassic : &bm_usblogo)->width, (k ? &bm_usbclassic : &bm_usblogo)->height);
        pr_tap(W / 2, 300); assert(!pv_shown() && !sl_usb_picture && !pv_usb_px); pr_unchanged("a USB mode preview"); frame(300); pr_copy(pr_seen); pr_same("the USB mode page after its preview", pr_kept, pr_seen);
        pr_press(); start_picture_usb_release(); assert(!pv_shown() && !sl_usb_picture && !pv_usb_px); start_picture_usb_back(); pr_wait(400); sr_home();
    }
    remove(FAKE_CARD "/USBlogo/mine.jpg"); rmdir(FAKE_CARD "/USBlogo"); remove(USBLOGO_STAMP); remove(USBLOGO_CACHE);
    global_settings.sloppy_usb_classic = was; bootlogo_root = root0;
    printf("PASS: Preview of USB mode's screen: the dog, the plug and your own picture, each pixel where USB mode draws it; let go when the cable goes in.\n");
}
/* The screensaver: with a song as the real one comes up, without one a stand-in; the page's own touch and clock leave it alone */
static void pr_sv_mid(void) { if (sv.style > 1) return; lv_obj_update_layout(sv.group); sv.x = (W - lv_obj_get_width(sv.group)) / 2; sv.y = (H - lv_obj_get_height(sv.group)) / 2; sv_place(); }   /* before it drifts */
static void pr_saver_tests(const char *dir)
{
    int was = global_settings.sloppy_saver, status0 = test_status; bool run0 = sl_power_running; char n[64];
    for (int song = 0; song < 2; song++) for (int st = 0; st <= 4; st++)
    {
        au_apply(st & 1, st == 2 ? 3 : 0, st == 3 ? 4 : 0); sr_home(); f_sv_ready(st, song); if (!song) { test_status = 0; hidden_if_changed(np_art_img, true); }
        char path0[MAX_PATH]; strlcpy(path0, test_track.path, sizeof path0); char *title0 = test_track.title, *artist0 = test_track.artist;
        if (!song && st == 2) { test_status = 1; test_track.path[0] = 0; test_track.title = test_track.artist = NULL; }   /* as after a start: a track, and nothing in it */
        saver_page(); frame(500); pr_copy(pr_kept); if (st == 1 && !song) pr_shot(dir, "saver-page"); pr_set = global_settings;
        key_tap(pr_button()); if (!st) { assert(!pv_shown() && !sv_shown()); pr_wait(4000); sr_home(); continue; }
        assert(pv_shown() && sv_shown() && !sl_power.saver && sl_power.mode == SL_POWER_ACTIVE);
        lv_obj_t *want = st < 3 ? sv.img : sv.clock; assert(!lv_obj_has_flag(want, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(st < 3 ? sv.clock : sv.img, LV_OBJ_FLAG_HIDDEN));
        lv_area_t a; lv_obj_update_layout(sv.group); lv_obj_get_coords(want, &a); assert(a.x2 > a.x1 && a.y1 >= 0 && a.y2 < H); if (st < 3) assert(lv_area_get_width(&a) == (st == 1 ? SV_FLOAT : W)); if (!song) assert(!strcmp(lv_label_get_text(sv.title), sl_tr("Song")));
        pr_sv_mid(); pr_copy(pr_seen); snprintf(n, sizeof n, "saver-%d-%s", st, song ? "song" : "none"); pr_shot(dir, n);
        uint32_t s0 = sv_steps; pr_wait(3200); assert(pv_shown() && sv_shown()); if (st == 1) assert(sv_steps > s0);     /* it drifts */
        pr_tap(W / 2, 300); assert(!pv_shown() && !sv_shown() && !sv.px && !sv_pic_px && !sv_try && sl_power.mode == SL_POWER_ACTIVE); pr_unchanged("a screensaver preview"); frame(300); strlcpy(test_track.path, path0, sizeof test_track.path); test_track.title = title0; test_track.artist = artist0;
        uint16_t *seen = malloc(sizeof pr_seen); memcpy(seen, pr_seen, sizeof pr_seen); pr_copy(pr_seen); pr_same("the Screensaver page after its preview", pr_kept, pr_seen);
        if (song && st < 3)
        {   /* the real one */
            sl_power_state_set(&sl_power, SL_POWER_LOCKED, sl_ms()); sl_power.saver = true; sl_power_apply(); sv_show(); pr_sv_mid(); pr_copy(pr_kept); pr_same(n, pr_kept, seen);
            sv_hide(); sl_power.saver = false; sl_power_state_init(&sl_power, sl_ms()); sl_power_apply(); lv_obj_add_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN); frame(300);
        }
        free(seen); sr_home();
    }
    global_settings.sloppy_saver = was; test_status = status0; sl_power_running = run0; sl_power_state_init(&sl_power, sl_ms()); au_apply(0, 0, 0); sr_home();
    printf("PASS: Preview of the screensaver: each style as it comes up with a song, a stand-in without one, drifting until a tap; the page is as it was.\n");
}
static void pr_shots(const char *dir)
{
    static const struct { int look, step, lang, style; const char *n; } t[] = { { 0, 0, 0, 1, "dark" }, { 1, 3, 4, 0, "light-he" }, { 3, 0, 0, 2, "zule" } };
    for (int i = 0; i < 3; i++) for (int lock = 0; lock < 2; lock++)
    {
        char n[80]; au_apply(t[i].look, t[i].step, t[i].lang); global_settings.sloppy_home_style = t[i].style; global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = 5; appearance_reload((void *)2); frame(700); sr_home();
        wallpaper_page(lock); frame(500); snprintf(n, sizeof n, "%s-%s-page", t[i].n, lock ? "lock" : "home"); pr_shot(dir, n);
        pr_press(); for (int k = 0; k < pv.n; k++) { pr_swipe(-200); int id = pv.ids[pv.at]; if (id != 7 && id != 2 && id != 6) continue; snprintf(n, sizeof n, "%s-%s-%d-card", t[i].n, lock ? "lock" : "home", id); pr_shot(dir, n);
            if (id == 6) { pr_wait(4500); snprintf(n, sizeof n, "%s-%s-%d", t[i].n, lock ? "lock" : "home", id); pr_shot(dir, n); } }
        pr_tap(W / 2, 200); sr_home();
    }
}
static void pr_tests(void)
{
    const char *dir = getenv("SLOPPY_PREV_SHOTS");
    int wall0 = global_settings.sloppy_home_wallpaper, lock0 = global_settings.sloppy_lock_wallpaper;
    if (dir) pr_shots(dir);
    au_apply(0, 0, 0); sr_home(); pr_logos(dir);
    pr_usb_tests(dir);
    if (!dir) { pr_card_tests(); pr_wall_tests(); }
    pr_saver_tests(dir);
    if (dir) return;
    global_settings.sloppy_home_wallpaper = wall0; global_settings.sloppy_lock_wallpaper = lock0;
    au_apply(0, 0, 0); sr_home();
}
