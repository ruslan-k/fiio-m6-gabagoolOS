/* Scrolling by moving the pixels on the screen (sloppy_scrollmove.inc), included by ui_test.c after batch_i.inc.
 * SLOPPY_SPEED_TESTS=1 runs the tests alone (SLOPPY_SPEED_ONLY=<scene> one of them); SLOPPY_SPEED_PERF=1 times each
 * scene instead, moved and drawn whole. */

/* the frame as it stands against the same frame drawn whole: pixels that differ */
static uint16_t spd_was[W * H];
static int spd_lang0;
static int spd_bad_x1, spd_bad_y1, spd_bad_x2, spd_bad_y2;
/* A scaled cover drawn in two parts can come out a shade (one step of a colour) apart from the same drawn in one, as it
 * already does round the mini player; the redraw at rest puts it right. More than a step, or more than a few, is a fault */
static int spd_shades;
static bool spd_near(uint16_t a, uint16_t b) {
    return abs((a >> 11) - (b >> 11)) <= 1 && abs((a >> 5 & 63) - (b >> 5 & 63)) <= 1 && abs((a & 31) - (b & 31)) <= 1;
}
static int spd_check(void) {
    memcpy(spd_was, pixels, sizeof spd_was);
    lv_obj_invalidate(lv_screen_active()); lv_refr_now(disp);   /* the clock stands: nothing animates between the two */
    int bad = 0; spd_bad_x1 = W; spd_bad_y1 = H; spd_bad_x2 = spd_bad_y2 = -1;
    int shades = 0;
    for (int i = 0; i < W * H; i++) if (spd_was[i] != pixels[i]) {
        if (spd_near(spd_was[i], pixels[i]) && ++shades <= 60) { spd_shades = LV_MAX(spd_shades, shades); continue; }
        bad++; int x = i % W, y = i / W;
        spd_bad_x1 = LV_MIN(spd_bad_x1, x); spd_bad_x2 = LV_MAX(spd_bad_x2, x); spd_bad_y1 = LV_MIN(spd_bad_y1, y); spd_bad_y2 = LV_MAX(spd_bad_y2, y);
    }
    return bad;
}
static void spd_home(int style, int wall) {
    while (npages > 1) { page_pop(); frame(400); }
    global_settings.sloppy_home_style = style; global_settings.sloppy_home_wallpaper = wall;
    appearance_reload(NULL); for (int i = 0; i < 30; i++) frame(50);
    while (npages > 1) { page_pop(); frame(400); }
    for (int i = 0; i < 40; i++) frame(50);                    /* the arrival and the wallpaper's picture done */
}
static void spd_page(void (*open)(void)) { while (npages > 1) { page_pop(); frame(400); } open(); for (int i = 0; i < 40; i++) frame(50); }
static void spd_photo(void) { spd_home(1, 7); }
static void spd_drawn(void) { spd_home(1, 3); }
static void spd_plain(void) { spd_home(1, 0); }
static void spd_colour(void) { global_settings.sloppy_wall_color = 0x224466; spd_home(1, WALL_COLOR); }
static void spd_cards_plain(void) { spd_home(0, 0); }
static void spd_cards_photo(void) { spd_home(0, 7); }
static void spd_songs(void) { spd_page(songs_page); }
static void spd_albums(void) { spd_page(albums_page); }
static void spd_artists(void) { spd_page(artists_page); }
static void spd_settings(void) { global_settings.sloppy_settings_tiles = 0; spd_page(system_page); }
static void spd_settings_tiles(void) { global_settings.sloppy_settings_tiles = 1; spd_page(system_page); }
static void spd_colours(void) { spd_page(theme_page); }
static void spd_theme(int theme, int lang) { global_settings.sloppy_theme = theme; global_settings.sloppy_language = lang; appearance_reload(NULL); frame(700); }
static void spd_zule(void) { spd_theme(3, spd_lang0); spd_home(2, 0); }
static void spd_zule_songs(void) { spd_theme(3, spd_lang0); spd_songs(); }
static void spd_comic(void) { spd_theme(5, spd_lang0); spd_settings(); }
static void spd_comic_home(void) { spd_theme(6, spd_lang0); spd_home(0, 0); }
static void spd_hebrew(void) { spd_theme(0, 4); spd_settings(); }
static void spd_hebrew_songs(void) { spd_theme(0, 4); spd_songs(); }
static void spd_arabic(void) { spd_theme(0, 5); spd_songs(); }
static void spd_genres(void) { spd_page(genres_page); }
static void spd_album(void) { while (npages > 1) { page_pop(); frame(400); } album_page(1); for (int i = 0; i < 40; i++) frame(50); }
static void spd_files(void) { while (npages > 1) { page_pop(); frame(400); } sl_files_page("/", 0); for (int i = 0; i < 40; i++) frame(50); }
static void spd_glow(void) { spd_home(1, 1); }
static void spd_nexus(void) { spd_home(1, 8); }
static void spd_round(void) { global_settings.sloppy_corner_shape = 2; global_settings.sloppy_tile_round = 1; spd_home(1, 7); }
static void spd_round_plain(void) { global_settings.sloppy_corner_shape = 2; global_settings.sloppy_tile_round = 1; spd_home(1, 0); }
static void spd_round_cards(void) { global_settings.sloppy_corner_shape = 2; global_settings.sloppy_tile_round = 1; spd_home(0, 0); }
static void spd_round_songs(void) { global_settings.sloppy_corner_shape = 2; global_settings.sloppy_tile_round = 1; spd_home(1, 0); spd_songs(); }
static void spd_square(void) { global_settings.sloppy_corner_shape = 0; spd_home(1, 0); spd_settings(); }
static void spd_snow(void) { spd_home(1, 7); santa_pretend = 10; holiday_apply(1); for (int i = 0; i < 30; i++) frame(50); assert(snow_obj); }
static const struct { const char *name; void (*open)(void); int moves; } spd_scene[] = {   /* moves: 1 must, 0 must not, -1 either */
    { "tiles photo", spd_photo, 1 }, { "tiles drawn wallpaper", spd_drawn, 1 }, { "tiles plain", spd_plain, 1 }, { "tiles colour", spd_colour, 1 },
    { "cards plain", spd_cards_plain, 1 }, { "cards photo", spd_cards_photo, 0 },
    { "songs", spd_songs, 1 }, { "albums", spd_albums, 1 }, { "artists", spd_artists, -1 },
    { "settings", spd_settings, 1 }, { "settings tiles", spd_settings_tiles, 1 }, { "colours", spd_colours, -1 },
    { "zule home", spd_zule, -1 }, { "zule songs", spd_zule_songs, 1 }, { "comic settings", spd_comic, -1 }, { "comic home", spd_comic_home, -1 },
    { "hebrew settings", spd_hebrew, 1 }, { "hebrew songs", spd_hebrew_songs, 1 }, { "tiles snow", spd_snow, 0 },
    { "arabic songs", spd_arabic, 1 }, { "genres", spd_genres, -1 }, { "album", spd_album, -1 }, { "files", spd_files, -1 },
    { "tiles glow", spd_glow, 1 }, { "tiles nexus", spd_nexus, 0 },
    { "round tiles", spd_round, 1 }, { "round plain", spd_round_plain, 1 }, { "round cards", spd_round_cards, 1 }, { "round songs", spd_round_songs, 1 }, { "square settings", spd_square, 1 },
};
/* a frame as the R1's loop makes one, checked every each-th; the redraw at rest kept out, so that it can't hide a fault */
static int spd_n, spd_faults;
static const char *spd_what;
static void spd_frame(int each) {
    test_tick += 16; lv_timer_handler(); if (disp->inv_p) lv_refr_now(disp); sm_rest.owed = false; spd_n++;
    if (each && spd_n % each == 0) {
        int bad = spd_check();
        if (bad && spd_faults++ < 12) {
            fprintf(stderr, "speed: %s: frame %d: %d pixels differ in %d,%d..%d,%d\n", spd_what, spd_n, bad, spd_bad_x1, spd_bad_y1, spd_bad_x2, spd_bad_y2);
            for (int i = 0, m = 0; i < W * H && m < 4 && spd_faults < 4; i++) if (!spd_near(spd_was[i], pixels[i])) { m++; fprintf(stderr, "speed:   %d,%d was %04x whole %04x scroll %d\n", i % W, i / W, spd_was[i], pixels[i], mt.body ? (int)lv_obj_get_scroll_y(mt.body) : -1); }
            if (spd_faults == 1 && getenv("SLOPPY_SPEED_SHOT")) { shot_now("speed-right.ppm"); memcpy(pixels, spd_was, sizeof spd_was); shot_now("speed-wrong.ppm"); }
        }
    }
}
static void spd_swipe(int x, int y0, int y1, int steps, int glide, int each) {
    t_x = x; t_y = y0; t_down = true; spd_frame(each);
    for (int i = 1; i <= steps; i++) { t_y = y0 + (y1 - y0) * i / steps; spd_frame(each); }
    t_down = false; for (int i = 0; i < glide; i++) spd_frame(each);
}
/* Down, a slow drag, a flick, back past the top (the rubber band); with things happening meanwhile */
static void spd_run(int each, bool events) {
    spd_n = 0; int np0 = npages;
    spd_swipe(200, 700, 240, 20, 40, each);
    spd_swipe(200, 600, 420, 45, 12, each);
    if (events) toast("Added to the queue");
    spd_swipe(200, 640, 300, 5, 30, each);
    if (events) { hud_show(); test_track.elapsed += 5000; mini_update(); }
    spd_swipe(200, 300, 660, 14, 45, each);
    if (events) { test_status = test_status == AUDIO_STATUS_PLAY ? AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE : AUDIO_STATUS_PLAY; mini_update(); }
    for (int k = 0; k < 4; k++) spd_swipe(200, 240, 700, 9, 30, each);
    if (events) {   /* a page opened and closed while the one under it still glides, then the Control Center pulled over a glide */
        spd_swipe(200, 640, 300, 5, 3, each); eq_page(); for (int i = 0; i < 40; i++) spd_frame(each);
        page_pop(); for (int i = 0; i < 40; i++) spd_frame(each);
        spd_swipe(200, 640, 300, 5, 3, each); spd_swipe(240, 8, 500, 10, 30, each);
        qp_close(); for (int i = 0; i < 40; i++) spd_frame(each);
        /* a song's sheet opened over a glide and put away; the letter rail rubbed (on a list that has one) */
        spd_swipe(200, 640, 300, 5, 3, each); acts_open(3); for (int i = 0; i < 40; i++) spd_frame(each);
        acts_close(); for (int i = 0; i < 40; i++) spd_frame(each);
        if (npages > 1) spd_swipe(AZ_X + AZ_W / 2, AZ_TOP + 20, AZ_BOTTOM - 40, 25, 40, each);
        while (npages > np0) { page_pop(); for (int i = 0; i < 30; i++) spd_frame(each); }
    }
    for (int i = 0; i < 40; i++) spd_frame(each);
    if (events) {   /* the music ends: the player goes, at rest and in a glide, and nothing of it rides along */
        for (int k = 0; k < 2; k++) {
            test_status = AUDIO_STATUS_PLAY; mini_update(); for (int i = 0; i < 20; i++) spd_frame(each);
            if (k) spd_swipe(200, 640, 300, 5, 3, each);
            test_status = 0; mini_update(); spd_frame(each); spd_swipe(200, k ? 300 : 640, k ? 640 : 300, 8, 25, each);
        }
    }
    test_status = AUDIO_STATUS_PLAY; mini_update(); for (int i = 0; i < 3; i++) spd_frame(0);
}
#include "src/draw/sw/blend/lv_draw_sw_blend_to_rgb565.h"
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "src/misc/lv_timer_private.h"
/* The see-through fill gives what lv_color_16_16_mix does, pixel for pixel, whatever the opacity, width and start */
static void spd_fill(void) {
    static uint16_t a[4][64] __attribute__((aligned(4))), want[4][64]; uint32_t r = 12345;
    for (int opa = 3; opa < LV_OPA_MAX; opa++) for (int t = 0; t < 40; t++) {
        lv_color_t c = lv_color_make((r = r * 1103515245 + 12345) >> 24, (r = r * 1103515245 + 12345) >> 24, (r = r * 1103515245 + 12345) >> 24);
        int x0 = t & 1, w = 1 + t; uint16_t c16 = lv_color_to_u16(c);
        uint16_t *pa = (uint16_t *)a, *pw = (uint16_t *)want;
        for (int i = 0; i < 4 * 64; i++) pa[i] = pw[i] = t % 3 == 0 && (i & 7) ? pa[i - 1] : t % 3 == 1 && !(i & 3) ? c16 : (uint16_t)((r = r * 1103515245 + 12345) >> 16);
        for (int y = 0; y < 4; y++) for (int x = x0; x < x0 + w; x++) want[y][x] = lv_color_16_16_mix(c16, want[y][x], (uint8_t)opa);
        lv_draw_sw_blend_fill_dsc_t d = { .dest_buf = &a[0][x0], .dest_w = w, .dest_h = 4, .dest_stride = sizeof a[0], .color = c, .opa = (lv_opa_t)opa };
        lv_draw_sw_blend_color_to_rgb565(&d);
        assert(!memcmp(a, want, sizeof a));
    }
    puts("PASS: a see-through fill gives the colour mix's own pixels at every opacity.");
}
/* The Now playing tile: play and pause change its sign and word, a new song makes it again, and a still one is left alone */
static void spd_np_tile(void) {
    spd_home(1, 0); int i = mt_find(TL_NOWPLAYING); bool had = i >= 0;
    if (!had) { mt_pin(TL_NOWPLAYING, SZ_WIDE); frame(300); i = mt_find(TL_NOWPLAYING); }
    assert(i >= 0); struct mt_slot *s = &mt.slot[i]; s->live |= 1; test_status = AUDIO_STATUS_PLAY; mt_fill(s); mt_tick(NULL);
    static uint16_t kept[W * H];
    lv_obj_t *first = lv_obj_get_child(s->obj, 0);
    for (int k = 0; k < 2; k++) {   /* paused, then playing: the same tile, as one made afresh */
        test_status = k ? AUDIO_STATUS_PLAY : AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE;
        mt_tick(NULL); assert(mt.np_state == (k ? 1 : 2) && lv_obj_get_child(s->obj, 0) == first);
        lv_obj_scroll_to_view(s->obj, LV_ANIM_OFF); frame(50); memcpy(kept, pixels, sizeof kept);
        struct mt_slot fresh = *s; mt_fill(&fresh); first = lv_obj_get_child(s->obj, 0); lv_refr_now(disp);   /* the clock stands: only the tile may differ */
        int bad = 0; for (int p = 0; p < W * H; p++) if (kept[p] != pixels[p] && !bad++) fprintf(stderr, "speed: tile: %d,%d %04x %04x state %d\n", p % W, p / W, kept[p], pixels[p], mt.np_state);
        assert(!bad);
    }
    s->live &= ~1; mt_fill(s); first = lv_obj_get_child(s->obj, 0);
    for (int k = 0; k < 5; k++) mt_tick(NULL);
    assert(lv_obj_get_child(s->obj, 0) == first);
    s->live |= 1; mt_fill(s);
    /* nothing turns under the finger or while the page glides, and it goes on after */
    int t0 = mt.ticks; t_x = 200; t_y = 500; t_down = true; for (int k = 0; k < 60; k++) frame(50);
    assert(mt.ticks == t0);
    for (int k = 0; k < 8; k++) { t_y -= 30; frame(16); } t_down = false; frame(16);
    assert(mt_gliding()); while (mt_gliding()) { frame(16); if (mt_gliding()) assert(mt.ticks == t0); }
    for (int k = 0; k < 8; k++) frame(50);
    assert(mt.ticks > t0 && mt.timer->period == 1000);
    if (!had) { mt_edit_enter(mt_find(TL_NOWPLAYING)); lv_obj_send_event(mt.ctl_unpin, LV_EVENT_CLICKED, NULL); frame(400); mt_edit_exit(); frame(300); }
    puts("PASS: the Now playing tile changes two words for a pause; no tile turns while the page moves.");
}
/* The home's picture drawn only between the tiles: the same screen, everywhere on the page, on each wallpaper */
static void spd_wall(void) {
    static uint16_t whole[W * H]; int cut = 0;
    for (int w = 0; w <= 8; w++) for (int style = 0; style < 3; style++) {
        spd_home(style, w); lv_obj_t *body = style == 1 ? mt.body : NULL;
        if (w >= 1 && w <= 4) {   /* another drawn wallpaper is really made, not the last one kept under its name */
            struct wallpaper_cache *c = &wallpaper_caches[0]; assert(c->buf && c->id == w && !c->pending);
            memcpy(whole, c->buf->data, sizeof whole); c->accent = ~(uint32_t)0; wallpaper_cache_build(NULL); assert(!memcmp(whole, c->buf->data, sizeof whole));
        }
        for (int y = 0; y <= (body ? 1400 : 0); y += 93) {
            if (y == 0 || y == 744) { global_settings.sloppy_tile_round = y != 0; if (body) { spd_home(style, w); body = mt.body; } }
            if (body) { lv_obj_scroll_to_y(body, y, LV_ANIM_OFF); frame(0); }
            wall_cut_on = false; lv_obj_invalidate(lv_screen_active()); lv_refr_now(disp); memcpy(whole, pixels, sizeof whole);
            memset(pixels, 0x5a, sizeof whole); wall_cut_on = true; lv_obj_invalidate(lv_screen_active()); lv_refr_now(disp);
            assert(!memcmp(whole, pixels, sizeof whole)); cut++;
        }
    }
    printf("PASS: the home's wallpaper is drawn only between the tiles, the screen the same (%d screens).\n", cut);
}
/* A corner choice made while everything is up gives the screens a start with that choice gives: what lives on
 * (the mini player, Now Playing, the Control Center, the volume bar) follows too */
static void corner_shot(const char *dir, int k, const char *n);
static void spd_shape(void) {
    static uint16_t shots[4][W * H]; static const char *const what[] = { "mini player", "Now Playing", "Control Center", "volume bar" };
    for (int from = 0; from < 3; from++) for (int to = 0; to < 3; to++) {
        if (from == to) continue;
        for (int go = 0; go < 2; go++) {
            global_settings.sloppy_corner_shape = go ? from : to; spd_home(1, 0);
            if (go) { theme_page(); frame(400); theme_shape_set(to); frame(100); for (int i = 0; i < 20; i++) frame(50);
                assert(global_settings.sloppy_corner_shape == to && npages == 4 && find_label(pages[3], sl_tr("Round"))); if (from == 1 && to == 2 && getenv("SLOPPY_SPEED_SHOT")) { lv_obj_scroll_to_y(lv_obj_get_child(pages[3], 1), 2000, LV_ANIM_OFF); frame(100); shot_now("colours-corners.ppm"); }
                while (npages > 1) { page_pop(); frame(400); } }
            for (int i = 0; i < 40; i++) frame(50);
            test_status = AUDIO_STATUS_PLAY; mini_update(); for (int i = 0; i < 20; i++) frame(50);
            for (int k = 0; k < 4; k++) {
                if (k == 0) { spd_page(songs_page); } else if (k == 1) { np_show(); for (int i = 0; i < 20; i++) frame(50); }
                else if (k == 2) { np_hide(0); frame(600); qp_drag_to(700); qp_release(700, 900); for (int i = 0; i < 20; i++) frame(50); }
                else { qp_close(); for (int i = 0; i < 20; i++) frame(50); hud_show(); for (int i = 0; i < 8; i++) frame(30); }
                if (!go) memcpy(shots[k], pixels, sizeof shots[k]);
                else { int bad = 0; for (int i = 0; i < W * H; i++) if (shots[k][i] != pixels[i] && !bad++) fprintf(stderr, "speed: shape %d to %d: %s differs at %d,%d\n", from, to, what[k], i % W, i / W);
                    if (bad) { spd_faults++; fprintf(stderr, "speed:   %d pixels\n", bad); } }
            }
            for (int i = 0; i < 60; i++) frame(50);
        }
    }
    global_settings.sloppy_corner_shape = 1; spd_home(1, 0); assert(!spd_faults);
    puts("PASS: corners Square, Soft or Round: chosen in Colours, everything on the screen follows at once.");
}
/* Home layout > Tiles > Rounded corners: the tiles alone. Corners never touches them, the switch touches nothing else,
 * and the home after the switch is the home a start with that choice gives */
static lv_obj_t *spd_tiles_switch(void) { lv_obj_t *l = find_label(pages[npages - 1], sl_tr("Round home tiles")); return l ? lv_obj_get_parent(l) : NULL; }
/* the tiles and nothing over them, none live: which side a live one shows depends on how long the home has been up */
static void spd_tiles_shot(void) {
    for (int i = 0; i < mt.n; i++) { mt.slot[i].live = 0; mt_fill(&mt.slot[i]); }
    for (int i = 0; i < 20; i++) frame(50);
    lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN); if (mini) lv_obj_add_flag(mini, LV_OBJ_FLAG_HIDDEN); lv_obj_invalidate(lv_screen_active()); lv_refr_now(disp);
    lv_obj_remove_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN); if (mini) lv_obj_remove_flag(mini, LV_OBJ_FLAG_HIDDEN);
}
static void spd_tiles(void) {
    static uint16_t was[2][W * H], cards[W * H]; int th = global_settings.sloppy_theme;
    for (int on = 0; on < 2; on++) for (int shape = 0; shape < 3; shape++) {
        global_settings.sloppy_tile_round = on; global_settings.sloppy_corner_shape = shape; spd_home(1, 0);
        spd_tiles_shot();
        if (!shape) memcpy(was[on], pixels, sizeof was[on]); else assert(!memcmp(was[on], pixels, sizeof was[on]));
    }
    assert(memcmp(was[0], was[1], sizeof was[0])); global_settings.sloppy_corner_shape = 2;
    for (int on = 0; on < 2; on++) {   /* the switch pressed on its page: there again, saved, and the home as from a start */
        global_settings.sloppy_tile_round = !on; spd_home(1, 0); theme_page(); frame(400); int saves = settings_save_calls;
        lv_obj_t *row = spd_tiles_switch(); assert(row); lv_obj_send_event(row, LV_EVENT_CLICKED, NULL); frame(100); for (int i = 0; i < 20; i++) frame(50);
        assert(global_settings.sloppy_tile_round == on && settings_save_calls > saves && npages == 4 && spd_tiles_switch());
        const char *d = getenv("SLOPPY_TILES_SHOTS"); if (d) corner_shot(d, on, "home-layout");
        while (npages > 1) { page_pop(); frame(400); } for (int i = 0; i < 20; i++) frame(50); if (d) corner_shot(d, on, "tiles-home");
        spd_tiles_shot();
        assert(!memcmp(was[on], pixels, sizeof was[on]));
    }
    for (int on = 0; on < 2; on++) { global_settings.sloppy_tile_round = on; spd_home(0, 0); if (!on) memcpy(cards, pixels, sizeof cards); else assert(!memcmp(cards, pixels, sizeof cards)); }
    theme_page(); frame(400); assert(!spd_tiles_switch()); page_pop(); frame(400);                  /* cards: no tiles to round */
    spd_theme(3, spd_lang0); spd_home(1, 0); theme_page(); frame(400); assert(!spd_tiles_switch() && !mt_radius()); page_pop(); frame(400);   /* Zule's are square */
    spd_theme(th, spd_lang0); global_settings.sloppy_tile_round = 0; spd_home(1, 0);
    puts("PASS: rounded corners of the home's tiles: their own switch in Colors and corners, apart from the cards.");
}
/* Every icon painted by its shapes (as when the kept ones are full), whole and in strips cut at each row: the same pixels */
static void theme_file_tests(void), theme_keeps_tests(void);
static void spd_icons(void) {
    enum { N = 64 }; static uint16_t whole[N * N]; int bad = 0;
    static uint8_t mem[N * N * 2 + 64]; lv_draw_buf_t db; uint32_t st = lv_draw_buf_width_to_stride(N, LV_COLOR_FORMAT_RGB565);
    lv_draw_buf_init(&db, N, N, LV_COLOR_FORMAT_RGB565, st, lv_draw_buf_align(mem, LV_COLOR_FORMAT_RGB565), st * N);
    lv_obj_t *cv = lv_canvas_create(lv_screen_active()); lv_canvas_set_draw_buf(cv, &db); uint16_t *px = (uint16_t *)db.data;
    static const int size[] = { 22, 24, 30, 36, 44 };
    for (int k = 0; k < (int)ARRAYLEN(size); k++) for (int id = 1; id < IC_N; id++) for (int cut = 0; cut <= size[k]; cut++) {
        lv_canvas_fill_bg(cv, lv_color_hex(0x947da7), LV_OPA_COVER);
        for (int part = cut ? 0 : 1; part < 2; part++) {
            lv_layer_t layer; lv_canvas_init_layer(cv, &layer); lv_area_t a = { 8, 8, 8 + size[k] - 1, 8 + size[k] - 1 };
            if (part) layer._clip_area.y1 = cut ? 8 + cut : 0; else layer._clip_area.y2 = 8 + cut - 1;
            sl_icon_paint(&layer, &a, id, lv_color_white(), lv_color_hex(0x947da7)); lv_canvas_finish_layer(cv, &layer);
        }
        if (!cut) { memcpy(whole, px, sizeof whole); continue; }
        for (int i = 0; i < N * N; i++) if (whole[i] != px[i] && bad++ < 20) fprintf(stderr, "speed: icon %d size %d cut at %d: %d,%d whole %04x cut %04x\n", id, size[k], cut, i % N - 8, i / N - 8, whole[i], px[i]);
    }
    lv_obj_delete(cv); assert(!bad);
    puts("PASS: every icon painted in two strips, cut at any row, is the icon painted whole.");
}
/* a ring that goes all the way round is there in an icon kept as a mask: the clock's and the globe's */
static void spd_rings(void) {
    static const struct { int id; float r; } ring[] = { { IC_CLOCK, 17 }, { IC_GLOBE, 17 } };
    for (int k = 0; k < (int)ARRAYLEN(ring); k++) { static uint8_t m[48 * 48]; memset(m, 0, sizeof m); int on = 0;   /* as icc_get makes one; its own store may be full by now */
        struct ic_pen pen = { NULL, 0, 0, 1, lv_color_white(), lv_color_black(), m, 48, 48, 48, 1.0f }; ic_paint(&pen, ring[k].id);
        for (int d = 0; d < 360; d += 10) { float t = d * 3.14159265f / 180; int x = (int)(24 + ring[k].r * cosf(t)), y = (int)(24 + ring[k].r * sinf(t)); on += m[y * 48 + x] > 90; }
        printf("ring of icon %d: %d of 36 points\n", ring[k].id, on); assert(on == 36); }
    static const char *const word[] = { "Night watch", "Bold panels", "Highlighter", "Larger", "Largest", "Comic: night-sky navy and yellow", "Comic: white panels on sunny yellow",
        "Comic: white paper and a yellow highlighter", "Swipe up to unlock when the screen wakes. Off: straight back to where you were" };
    int was = global_settings.sloppy_language; for (int l = 1; l <= SL_LANG_LAST; l++) { global_settings.sloppy_language = l; for (int i = 0; i < (int)ARRAYLEN(word); i++) if (!strcmp(sl_tr(word[i]), word[i])) { fprintf(stderr, "language %d: %s\n", l, word[i]); assert(0); } }
    global_settings.sloppy_language = was; puts("PASS: a clock's and a globe's ring is whole in an icon made as a mask; the comic themes, the larger text sizes and the lock screen's note are said in every language.");
}
/* a theme's miniature has that theme's corners, whatever the setting is now */
static void spd_theme_pic(int style, int shape, int round, uint16_t *out) {
    memcpy(th_add, th_one, sizeof th_add);
    for (int i = 0; i < TH_NF; i++) { if (!strcmp(th_fields[i].key, "home")) th_add[i] = style; if (!strcmp(th_fields[i].key, "shape")) th_add[i] = shape;
        if (!strcmp(th_fields[i].key, "tileround")) th_add[i] = round; }
    lv_obj_t *o = box(lv_layer_sys()); lv_obj_set_size(o, 213, TH_PV_H); lv_obj_set_pos(o, 20, 100);
    lv_obj_add_event_cb(o, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)TH_ADD);
    lv_obj_invalidate(o); lv_refr_now(disp);
    for (int y = 0; y < TH_PV_H; y++) memcpy(out + y * 213, pixels + (100 + y) * W + 20, 213 * 2);
    lv_obj_delete(o); lv_refr_now(disp);
}
static void spd_previews(void) {
    enum { N = 213 * TH_PV_H }; static uint16_t a[N], b[N], c[N]; int til = global_settings.sloppy_tile_round;
    spd_theme_pic(1, 1, 0, a); spd_theme_pic(1, 1, 1, b); assert(memcmp(a, b, sizeof a));                         /* Tiles: square or rounded */
    global_settings.sloppy_tile_round = !til; spd_theme_pic(1, 1, 0, c); assert(!memcmp(a, c, sizeof a));          /* the theme's, not today's */
    spd_theme_pic(1, 1, 1, c); assert(!memcmp(b, c, sizeof b)); global_settings.sloppy_tile_round = til;
    assert(a[18 * 213 + 8] != b[18 * 213 + 8] && a[30 * 213 + 100] == b[30 * 213 + 100]);                         /* the corner is cut, the middle the same */
    spd_theme_pic(0, 0, 1, a); spd_theme_pic(0, 2, 1, b); assert(memcmp(a, b, sizeof a));                         /* Cards follow Corners */
    spd_theme_pic(0, 2, 0, c); assert(!memcmp(b, c, sizeof b));
    spd_theme_pic(2, 1, 0, a); spd_theme_pic(2, 1, 1, b); assert(!memcmp(a, b, sizeof a));                         /* List has no tiles */
    const char *d = getenv("SLOPPY_ABOUT_SHOTS");
    if (d) {   /* the page of themes: two of your own, alike but for their tiles' corners */
        th_load(); int n0 = th_n;
        for (int i = 0; i < 2 && th_n < TH_MAX; i++) { th_list[th_n] = th_list[0]; th_list[th_n].ours = false; th_list[th_n].addon[0] = 0; strlcpy(th_list[th_n].name, i ? "Rounded" : "Square", 24);
            for (int k = 0; k < TH_NF; k++) if (!strcmp(th_fields[k].key, "tileround")) th_list[th_n].v[k] = i; th_n++; }
        themes_page(); frame(500); char f[300]; snprintf(f, sizeof f, "%s/themes.ppm", d); shot_now(f);
        lv_obj_t *l = find_label(pages[npages - 1], "Rounded"); if (l) { lv_obj_scroll_to_view_recursive(l, LV_ANIM_OFF); frame(300); } snprintf(f, sizeof f, "%s/themes-own.ppm", d); shot_now(f);
        page_pop(); frame(400); th_n = n0;
    }
    puts("PASS: a theme's preview shows its own corners: rounded or square tiles, Cards by Corners, whatever is set now.");
}
/* words in the language set, as a label holds them: Arabic letters joined */
static const char *spd_words(const char *en) {
    static char b[200]; lv_obj_t *l = text(lv_layer_sys(), en, &ss_regular_18, C_TEXT); strlcpy(b, lv_label_get_text(l), sizeof b); lv_obj_delete(l); return b;
}
/* About's facts, from system files of the test's own */
static void ot_sh(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* batch_ota.inc */
static void spd_about(void) {
    char d[200]; snprintf(d, sizeof d, "%s/about-sys", sim_root_dir); about_root = d;
    ot_sh("mkdir -p '%s/proc/sys/kernel' '%s/sys/class/net/wlan0' '%s/sys/class/bluetooth/hci0'", d, d, d);
    ot_sh("cd '%s' && printf 'MemTotal:       56936 kB\nMemFree: 1500 kB\nMemAvailable:  12600 kB\n' > proc/meminfo && printf '/dev/root / ext4 rw 0 0\n/dev/mmcblk0p1 /data/mnt/sd_0 exfat rw 0 0\n' > proc/mounts", d);
    ot_sh("cd '%s' && printf '8045.12 100.0\n' > proc/uptime && printf '4.4.94+\n' > proc/sys/kernel/osrelease && printf '02:00:00:aa:bb:01\n' > sys/class/net/wlan0/address && printf '02:00:00:aa:bb:02\n' > sys/class/bluetooth/hci0/address", d);
    struct sl_wifi_status w0 = wf_st; wf_st.connected = true; strcpy(wf_st.ssid, "Home network"); strcpy(wf_st.ip, "192.168.1.20");
    int soc0 = sl_net_soc_fake, wi0 = global_settings.sloppy_wifi; sl_net_soc_fake = 0x0a00; global_settings.sloppy_wifi = 1;
    int txt0 = global_settings.sloppy_text_size; const char *shots = getenv("SLOPPY_ABOUT_SHOTS");
    about_page(); frame(500); lv_obj_t *p = pages[npages - 1];
    static const char *const want[] = { "HiBy R1", "Ingenic X1600E", "12 MB free of 56 MB", "480 \xc3\x97 800", "Cirrus Logic CS43131", "2 h 14 min", "exFAT", "Broadcom", "4.4.94+", "Tap to show", "GNU GPL 2+", "SIL Open Font License" };
    for (int i = 0; i < (int)ARRAYLEN(want); i++) if (!has_text(p, want[i])) { fprintf(stderr, "about: no %s\n", want[i]); assert(0); }
    assert(!has_text(p, "02:00") && !has_text(p, "192.168") && !has_text(p, "Home network"));                      /* nothing of yours until asked */
    lv_obj_t *l = find_label(p, "Addresses"); assert(l); lv_obj_send_event(lv_obj_get_parent(l), LV_EVENT_CLICKED, NULL); frame(300);
    assert(has_text(p, "02:00:00:AA:BB:01") && has_text(p, "02:00:00:AA:BB:02") && has_text(p, "192.168.1.20") && has_text(p, "Home network"));
    page_pop(); frame(400); about_page(); frame(400); assert(!has_text(pages[npages - 1], "192.168")); page_pop(); frame(400);
    char b[64]; about_on_for(b, sizeof b, 59 * 60); assert(!strcmp(b, "59 min")); about_on_for(b, sizeof b, 3 * 86400 + 5 * 3600); assert(!strcmp(b, "3 d 5 h"));
    /* every language, the smallest and largest text: no row's words cut or meeting */
    for (int lang = 0; lang <= SL_LANG_LAST; lang++) for (int big = 0; big < 2; big++) {
        global_settings.sloppy_language = lang; global_settings.sloppy_text_size = big ? 3 : txt0; appearance_changed(); frame(300);
        about_page(); frame(400); p = pages[npages - 1];
        lv_obj_t *t = find_label(p, spd_words("Addresses")); assert(t); lv_obj_send_event(lv_obj_get_parent(t), LV_EVENT_CLICKED, NULL); frame(200); lv_obj_update_layout(p);
        static const char *const names[] = { "Model", "Processor", "Memory", "Screen", "Sound chip", "Battery", "On for", "Wi-Fi", "Bluetooth", "Wireless chip", "Network name", "IP address", "Wi-Fi address", "Bluetooth address", "Version", "Build", "Linux" };
        for (int i = 0; i < (int)ARRAYLEN(names); i++) {
            lv_obj_t *n = find_label(p, spd_words(names[i])); if (!n) { fprintf(stderr, "about: lang %d big %d: no %s\n", lang, big, names[i]); assert(0); }
            lv_obj_t *v = lv_obj_get_child(lv_obj_get_parent(n), 1); lv_area_t x, y; lv_obj_get_coords(n, &x); lv_obj_get_coords(v, &y);
            if (lang == 4 && i == 2) { char vis[128]; lv_bidi_process(lv_label_get_text(v), vis, lv_obj_get_style_base_dir(v, 0)); assert(strstr(vis, "56 MB") && strstr(vis, "56 MB") < strstr(vis, "12 MB")); }   /* Hebrew: "12 MB" first, at the right */
            int need = set_text_w(lv_label_get_text(n), &ss_semibold_21), need2 = set_text_w(lv_label_get_text(v), lv_obj_get_style_text_font(v, 0));
            if (strstr(lv_label_get_text(n), "...") || strstr(lv_label_get_text(v), "...") || need > lv_area_get_width(&x) || (need2 > lv_area_get_width(&y) && lv_obj_get_height(v) < 2 * lv_font_get_line_height(&ss_regular_16)) || lv_area_is_on(&x, &y)) {
                fprintf(stderr, "about: lang %d big %d: %s cut or met (%d in %d, %d in %d)\n", lang, big, names[i], need, (int)lv_area_get_width(&x), need2, (int)lv_area_get_width(&y)); assert(0); }
        }
        if (shots && (!lang || lang == 3 || lang == 4 || lang == 13 || big)) {
            lv_obj_t *sc = lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(find_label(p, spd_words("Model"))))); int top = lv_obj_get_scroll_bottom(sc);
            for (int s = 0; s * 640 < top + 640 && s < 5; s++) { lv_obj_scroll_to_y(sc, s * 640, LV_ANIM_OFF); frame(200); char f[300]; snprintf(f, sizeof f, "%s/about-%02d-%d-%d.ppm", shots, lang, big, s); shot_now(f); }
        }
        page_pop(); frame(400);
    }
    global_settings.sloppy_language = spd_lang0; global_settings.sloppy_text_size = txt0; appearance_changed(); frame(300);
    ot_sh("rm -rf '%s/proc' '%s/sys'", d, d);   /* nothing to read: those rows are not there */
    wf_st.connected = false; about_page(); frame(400); p = pages[npages - 1];
    assert(!find_label(p, "Memory") && !find_label(p, "On for") && !find_label(p, "Linux") && !find_label(p, "Addresses") && !has_text(p, "exFAT") && find_label(p, "Model") && has_text(p, "Not connected"));
    page_pop(); frame(400); about_root = ""; wf_st = w0; sl_net_soc_fake = soc0; global_settings.sloppy_wifi = wi0;
    puts("PASS: About: the player, the card, the library, the network and the software, only what can be read, addresses on a tap, in 14 languages and the largest text.");
}
/* The Light theme's lock screen: the clock and the song are white on every picture, the card's own ones too; dark on
 * the plain and the light drawn ones, and when a picture's file is gone from the card. */
static void spd_lockwall(void) {
    int w0 = global_settings.sloppy_lock_wallpaper, th0 = global_settings.sloppy_theme, m0 = sl_power.mode; bool run0 = sl_power_running; const char *shots = getenv("SLOPPY_LOCK_SHOTS");
    int light = 0; while (light < 3 && (spd_theme(light, spd_lang0), lv_color_brightness(lv_color_hex(C_TEXT)) > 128)) light++;
    assert(lv_color_brightness(lv_color_hex(C_TEXT)) <= 128);
    if (!run0) sl_power_begin();
    for (int id = 0; id <= WALL_LAST + 1; id++) {
        if (id == WALL_CUSTOM || id == WALL_COLOR) continue;
        bool gone = id > WALL_LAST; global_settings.sloppy_lock_wallpaper = gone ? WALL_CARD + 9 : id; int fh = -1;
        if (gone) { fh = fake_find(WALL_CARD_DIR "hedgehog.rgb565"); assert(fh >= 0); fake_hide(fh, true); global_settings.sloppy_lock_wallpaper = 0; wallpaper_card_trim(); global_settings.sloppy_lock_wallpaper = WALL_CARD + 9; }
        sl_power_state_set(&sl_power, SL_POWER_ACTIVE, sl_ms()); sl_power_apply(); frame(600);
        sl_power_state_set(&sl_power, SL_POWER_LOCKED, sl_ms()); sl_power_apply(); frame(600);
        assert(lp_clock && !lv_obj_has_flag(sl_power_overlay, LV_OBJ_FLAG_HIDDEN));
        bool white = lv_color_brightness(lv_obj_get_style_text_color(lp_clock, 0)) > 200;
        if (shots) { char f[300]; snprintf(f, sizeof f, "%s/lock-%02d.ppm", shots, id); shot_now(f); }
        if (white != (!gone && id >= 5)) { fprintf(stderr, "lock screen: wallpaper %d%s: the clock is %s\n", id, gone ? " (gone)" : "", white ? "white" : "dark"); if (!shots) assert(0); }
        if (gone) { fake_hide(fh, false); wall_card_missing = 0; }
    }
    sl_power_state_set(&sl_power, m0, sl_ms()); sl_power_apply(); if (!run0) sl_power_end();
    global_settings.sloppy_lock_wallpaper = w0; wallpaper_card_trim(); spd_theme(th0, spd_lang0);
    puts("PASS: the Light theme's lock screen: white words on every picture, dark ones on the plain and drawn ones and when a picture is gone.");
}
static void speed_tests(void) {
    spd_fill(); spd_icons(); spd_rings();
    int th = global_settings.sloppy_theme, shp = global_settings.sloppy_corner_shape, til = global_settings.sloppy_tile_round; spd_lang0 = global_settings.sloppy_language;
    int style = global_settings.sloppy_home_style, wall = global_settings.sloppy_home_wallpaper, col = global_settings.sloppy_wall_color;
    int st = global_settings.sloppy_settings_tiles, hol = global_settings.sloppy_holiday, cor = global_settings.sloppy_round_corners, nd = global_settings.sloppy_night_dim;
    bool was_ok = sl_direct_ok; const char *only = getenv("SLOPPY_SPEED_ONLY"); int missed = 0;
    sl_direct_ok = true; sl_set_rotation(LV_DISPLAY_ROTATION_0); global_settings.sloppy_holiday = 0;
    for (int32_t i = (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1; i >= 0; i--) {   /* backdrops left by the suite's own qp_build() calls: the R1 has one */
        lv_obj_t *o = lv_obj_get_child(lv_layer_top(), i);
        if (o != qp_bd && lv_obj_get_event_count(o) && lv_event_dsc_get_cb(lv_obj_get_event_dsc(o, 0)) == qp_bd_draw) lv_obj_delete(o);
    }
    for (unsigned k = 0; k < ARRAYLEN(spd_scene); k++) {
        if (only && strcmp(only, spd_scene[k].name)) continue;
        spd_what = spd_scene[k].name;
        if (getenv("SLOPPY_SPEED_PERF")) {
            spd_scene[k].open();
            for (int on = 0; on < 3; on++) {
                static char nm[3][64]; snprintf(nm[on], sizeof nm[on], "%s%s", spd_what, on == 2 ? ", moved" : on ? ", no picture under tiles" : ", as before");
                wall_cut_on = on > 0; sm_on = on == 2; pf_begin(nm[on]);
                for (int r = 0; r < 4; r++) for (int dir = 0; dir < 2; dir++) {
                    int y0 = dir ? 220 : 700; t_x = 200; t_y = y0; t_down = true; pf_frame(16);
                    for (int i = 1; i <= 20; i++) { t_y = y0 + (dir ? 24 : -24) * i; pf_frame(16); }
                    t_down = false; pf_frame(16); for (int i = 0; i < 60; i++) { pf_frame(16); sm_rest.owed = false; }
                }
                pf_end();
            }
            sm_on = wall_cut_on = true; continue;
        }
        /* every frame; every tenth, so that an error has time to add up; once at the end; with rounded corners and the veil */
        for (int pass = 0; pass < 5; pass++) {
            static const int each[5] = { 1, 10, 0, 7, 9 };
            if (!getenv("SLOPPY_SPEED_TESTS") && pass != 1 && pass != 3) continue;   /* in the whole suite two are enough */
            qp_close(); if (global_settings.sloppy_theme != 0 || global_settings.sloppy_language != spd_lang0) spd_theme(0, spd_lang0);
            if (santa_pretend) { santa_pretend = 0; holiday_apply(0); frame(50); }
            if (global_settings.sloppy_corner_shape != 1 || global_settings.sloppy_tile_round) { global_settings.sloppy_corner_shape = 1; global_settings.sloppy_tile_round = 0; spd_home(1, 0); }
            global_settings.sloppy_holiday = 0; spd_scene[k].open();
            global_settings.sloppy_round_corners = pass == 3; sl_corners_apply();
            global_settings.sloppy_night_dim = pass == 4 ? 3 : 0; sl_night_apply(); frame(50);
            unsigned long px = sm_px; int f0 = spd_faults; char what[80];
            snprintf(what, sizeof what, "%s, pass %d", spd_scene[k].name, pass); spd_what = what;
            spd_run(each[pass], pass != 2);
            int bad = spd_check(); if (bad) { spd_faults++; fprintf(stderr, "speed: %s: at rest %d pixels differ in %d,%d..%d,%d\n", what, bad, spd_bad_x1, spd_bad_y1, spd_bad_x2, spd_bad_y2); }
            unsigned long mv = sm_px - px;
            if (pass == 0 || (pass == 1 && !getenv("SLOPPY_SPEED_TESTS"))) printf("speed: %-22s %5lu screens moved, %d bad frames, at most %d pixels a shade off\n", spd_scene[k].name, mv / (W * H), spd_faults - f0, spd_shades);
            int wid = global_settings.sloppy_home_wallpaper;
            bool must = spd_scene[k].moves == 1 && !(pass == 4 && npages < 2 && wid && wid != WALL_COLOR);   /* the veil over a picture: drawn as before */
            if ((must && !mv) || (spd_scene[k].moves == 0 && mv)) { missed++; fprintf(stderr, "speed: %s: moved %lu px\n", what, mv); }
        }
        fflush(stdout);
    }
    if (!getenv("SLOPPY_SPEED_PERF")) {
        if (global_settings.sloppy_theme != 0 || global_settings.sloppy_language != spd_lang0) spd_theme(0, spd_lang0);
        if (!only || !strcmp(only, "shape")) spd_shape();
        if (!only || !strcmp(only, "lockwall")) spd_lockwall();
        if (!only || !strcmp(only, "tiles")) spd_tiles();
        if (!only || !strcmp(only, "tile")) spd_np_tile();
        if (!only || !strcmp(only, "wall")) spd_wall();
        if (!only || !strcmp(only, "previews")) spd_previews();
        if (!only || !strcmp(only, "about")) spd_about();
        if (only && !strcmp(only, "themes")) { theme_file_tests(); theme_keeps_tests(); }   /* the suite runs them by themselves */
    }
    t_down = false; while (npages > 1) { page_pop(); frame(400); }
    global_settings.sloppy_corner_shape = shp; global_settings.sloppy_tile_round = til; global_settings.sloppy_theme = th; global_settings.sloppy_language = spd_lang0;
    global_settings.sloppy_home_style = style; global_settings.sloppy_home_wallpaper = wall; global_settings.sloppy_wall_color = col;
    global_settings.sloppy_settings_tiles = st; global_settings.sloppy_holiday = hol; global_settings.sloppy_round_corners = cor; global_settings.sloppy_night_dim = nd;
    sl_corners_apply(); sl_night_apply(); appearance_reload(NULL); frame(700); while (npages > 1) { page_pop(); frame(400); }
    sl_direct_ok = was_ok; sl_set_rotation(LV_DISPLAY_ROTATION_0); lv_obj_invalidate(lv_screen_active()); frame(50);
    if (getenv("SLOPPY_SPEED_PERF")) return;
    assert(!spd_faults && !missed);
    puts("PASS: scrolling moves the pixels on the screen: every frame as drawn whole, on the homes, the lists and Settings.");
}

/* SLOPPY_CORNER_SHOTS=<dir>: the same six screens in each corner set */
static void corner_shot(const char *dir, int k, const char *n) { char p[256]; snprintf(p, sizeof p, "%s/%s-%d.ppm", dir, n, k); shot_now(p); }
static void corner_shots(const char *dir) {
    for (int k = 0; k < (int)ARRAYLEN(sl_radii_sets); k++) {
        global_settings.sloppy_corner_shape = k; global_settings.sloppy_tile_round = k == 2; test_art = true;
        spd_home(1, 7); corner_shot(dir, k, "tiles");
        spd_home(0, 7); corner_shot(dir, k, "cards");
        qp_drag_to(700); qp_release(700, 900); for (int i = 0; i < 30; i++) frame(33); corner_shot(dir, k, "panel"); qp_close(); for (int i = 0; i < 20; i++) frame(33);
        global_settings.sloppy_settings_tiles = 0; spd_page(system_page); corner_shot(dir, k, "settings");
        spd_page(songs_page); acts_open(3); for (int i = 0; i < 30; i++) frame(33); corner_shot(dir, k, "sheet"); acts_close(); for (int i = 0; i < 20; i++) frame(33);
        spd_page(albums_page); corner_shot(dir, k, "albums");
    }
}

/* Now Playing from the right, and away to the right; the panel's card with nothing loaded */
static void nsw_settle(void) { for (int i = 0; i < 30; i++) frame(33); }
static void nsw_swipe(int x, int y, int to) { touch_at(x, y, true); for (int k = 1; k <= 8; k++) touch_at(x + (to - x) * k / 8, y, true); }
static void nsw_shut(void) { np_hide(0); nsw_settle(); assert(!np_open && lv_obj_has_flag(np, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_x(np, 0) == 0); }
static void np_swipe_tests(void) {
    int st0 = test_status, ri = global_status.resume_index, rr = resume_ret, side = global_settings.sloppy_np_side, pan = global_settings.sloppy_panel;
    resume_ret = 0; test_status = AUDIO_STATUS_PLAY; global_settings.sloppy_np_side = 1;
    for (int style = 0; style < 3; style++) {
        spd_home(style, 0); mini_update(); frame(100);
        /* from the middle, under the finger all the way, then in */
        nsw_swipe(400, 300, 200); assert(g_state == G_NP && np_open && lv_obj_get_style_x(np, 0) == W - 200 && lv_obj_get_style_y(np, 0) == 0);
        touch_at(200, 300, false); nsw_settle(); assert(np_open && lv_obj_get_style_x(np, 0) == 0 && lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN));
        /* no tile left dark under it, by this swipe or by the panel pulled from the top of the home */
        assert(!mt_veil_obj); if (style == 1) { nsw_shut(); touch_at(120, 300, true); for (int k = 0; k < 4; k++) touch_at(120, 300, true); assert(mt_veil_obj); for (int k = 1; k <= 8; k++) touch_at(120, 300 + k * 40, true); assert(g_state == G_PULL && !mt_veil_obj); touch_at(120, 620, false); nsw_settle(); if (qp_open) qp_close(); nsw_settle(); assert(!mt_veil_obj); np_show(); nsw_settle(); }
        /* a little from the left edge comes back; further takes it out; the home under it was never pressed */
        nsw_swipe(10, 700, 70); assert(g_state == G_NP); frame(400); touch_at(70, 700, false); nsw_settle(); assert(np_open && lv_obj_get_style_x(np, 0) == 0);
        nsw_swipe(10, 300, 300); touch_at(300, 300, false); nsw_settle();
        assert(!np_open && npages == 1 && lv_obj_has_flag(np, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_x(np, 0) == 0 && !lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN));
        /* not far enough, held: nothing opened */
        nsw_swipe(470, 300, 400); assert(g_state == G_NP); for (int i = 0; i < 20; i++) touch_at(400, 300, true); touch_at(400, 300, false); nsw_settle(); assert(!np_open && !lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN));
        /* up and down, or slanted, still scrolls; the tap after works */
        touch_at(300, 500, true); touch_at(280, 440, true); touch_at(260, 380, true); assert(g_state != G_NP); touch_at(260, 380, false); nsw_settle();
        np_show(); nsw_settle(); assert(np_open && lv_obj_get_style_x(np, 0) == 0 && lv_obj_get_style_y(np, 0) == 0); nsw_shut();
        /* tapped open again while it is still leaving to the right */
        np_show(); nsw_settle(); nsw_swipe(10, 300, 300); touch_at(300, 300, false); frame(60); np_show(); nsw_settle();
        assert(np_open && !lv_obj_has_flag(np, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_x(np, 0) == 0 && lv_obj_get_style_y(np, 0) == 0); nsw_shut();
    }
    /* the screen locked under the finger: not left half way */
    nsw_swipe(400, 300, 250); assert(g_state == G_NP); nav_contact_blocked = true; touch_at(240, 300, true); assert(g_state == G_IDLE); touch_at(240, 300, false); nsw_settle(); assert(!np_open && lv_obj_get_style_x(np, 0) == 0);
    /* the song ends under the finger */
    nsw_swipe(400, 300, 250); test_status = 0; periodic_ui(); assert(!np_open); touch_at(200, 300, true); touch_at(200, 300, false); nsw_settle(); assert(!np_open && lv_obj_has_flag(np, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_x(np, 0) == 0);
    test_status = AUDIO_STATUS_PLAY; mini_update();
    /* what moves sideways itself keeps its swipe: a song's row (it queues), the A-Z letters, a slider, the mini player */
    spd_page(songs_page); nsw_swipe(300, 300, 120); assert(g_state != G_NP && !np_open); touch_at(300, 300, true); touch_at(300, 300, false); nsw_settle();
    nsw_swipe(470, 400, 300); assert(g_state != G_NP); touch_at(300, 400, false); nsw_settle();
    nsw_swipe(200, H - 50, 60); assert(g_state == G_MINI); touch_at(190, H - 50, true); touch_at(190, H - 50, false); nsw_settle();
    spd_page(system_page); nsw_swipe(400, 400, 100); assert(g_state == G_NP); touch_at(100, 400, false); nsw_settle(); assert(np_open && npages == 2); nsw_shut();
    spd_page(snake_page); nsw_swipe(400, 400, 100); assert(g_state != G_NP); touch_at(100, 400, false); nsw_settle(); assert(!np_open);
    while (npages > 1) { page_pop(); frame(400); }
    spd_home(1, 0); mt_edit_enter(0); nsw_settle(); nsw_swipe(400, 300, 100); assert(g_state != G_NP); touch_at(100, 300, false); mt_edit_exit(); nsw_settle(); assert(!np_open);
    /* the panel open: its own swipes */
    qp_drag_to(700); qp_release(700, 900); nsw_settle(); nsw_swipe(400, 720, 100); assert(g_state != G_NP); touch_at(100, 720, false); nsw_settle(); if (qp_open) qp_close(); nsw_settle(); if (np_open) nsw_shut();
    /* switched off */
    global_settings.sloppy_np_side = 0; nsw_swipe(400, 300, 100); assert(g_state != G_NP); touch_at(100, 300, false); nsw_settle();
    np_show(); nsw_settle(); nsw_swipe(10, 300, 300); assert(g_state != G_NP); touch_at(300, 300, false); nsw_settle(); if (np_open) nsw_shut(); global_settings.sloppy_np_side = 1;   /* both ways are the one switch */
    /* the edge is no exception: a book's page and a song's row turn and queue from there too; the equalizer's graph never opens it */
    spd_page(system_page); lv_obj_t *own = lv_obj_create(pages[1]); lv_obj_add_flag(own, LV_OBJ_FLAG_USER_3 | LV_OBJ_FLAG_IGNORE_LAYOUT); lv_obj_set_size(own, W, H - SB_H); lv_obj_set_pos(own, 0, 0); frame(100);
    nsw_swipe(470, 400, 300); assert(g_state != G_NP); touch_at(300, 400, false); nsw_settle(); lv_obj_delete(own); assert(!np_open);
    spd_page(eq_page); lv_area_t ea; lv_obj_scroll_to_view_recursive(eq_graph, LV_ANIM_OFF); frame(100); lv_obj_get_coords(eq_graph, &ea); nsw_swipe(400, (ea.y1 + ea.y2) / 2, 100); assert(g_state != G_NP); touch_at(100, (ea.y1 + ea.y2) / 2, false); nsw_settle(); assert(!np_open);
    while (npages > 1) { page_pop(); frame(400); }
    /* under the Gabagool clip, or the car's screen, nothing opens unseen */
    gbv.scrim = lv_layer_top(); nsw_swipe(400, 300, 100); gbv.scrim = NULL; assert(g_state != G_NP); touch_at(100, 300, false); nsw_settle(); assert(!np_open);
    /* nothing loaded: the last song, held where it stopped, by the swipe and by the card; never a song: the card opens Music */
    for (int cov = 0; cov < 2; cov++) {
        global_settings.sloppy_panel = cov; quick_panel_rebuild();
        test_status = 0; global_status.resume_index = 0; mini_update();
        nsw_swipe(400, 300, 100); assert(g_state == G_NP && !np_open && !test_status); touch_at(100, 300, false); nsw_settle();
        assert(np_open && test_status == (AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE)); nsw_shut();
        test_status = 0; qp_drag_to(700); qp_release(700, 900); nsw_settle(); assert(qp_open); key_tap(qp_np_t); nsw_settle();
        assert(np_open && !qp_open && test_status == (AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE)); nsw_shut();
        test_status = 0; global_status.resume_index = -1; nsw_swipe(400, 300, 100); assert(g_state != G_NP); touch_at(100, 300, false); nsw_settle(); assert(!np_open && !test_status);
        qp_drag_to(700); qp_release(700, 900); nsw_settle(); key_tap(qp_np_t); nsw_settle(); assert(!qp_open && !np_open && npages == 2 && !test_status);
        page_pop(); nsw_settle();
        test_status = AUDIO_STATUS_PLAY; global_status.resume_index = 0;
        qp_drag_to(700); qp_release(700, 900); nsw_settle(); key_tap(qp_np_btn[1]); assert(qp_open && !np_open); key_tap(qp_np_btn[1]); nsw_settle(); qp_close(); nsw_settle();
    }
    /* a phone's music, or AirPlay's, is what plays: the last song isn't loaded over it, the card only closes the panel */
    test_status = 0; global_status.resume_index = 0; ap_active = true;
    nsw_swipe(400, 300, 100); touch_at(100, 300, false); nsw_settle(); assert(!np_open && !test_status);
    qp_drag_to(700); qp_release(700, 900); nsw_settle(); key_tap(qp_np_t); nsw_settle(); assert(!qp_open && !np_open && npages == 1 && !test_status);
    ap_active = false; test_status = AUDIO_STATUS_PLAY;
    /* the library read again: the panel's cover is looked up again, whatever number the album has now */
    qp_drag_to(700); qp_release(700, 900); nsw_settle(); assert(!qp_cv || qp_cv_epoch == lib_epoch); lib_epoch++; qp_close(); nsw_settle(); qp_drag_to(700); qp_release(700, 900); nsw_settle(); assert(!qp_cv || qp_cv_epoch == lib_epoch); qp_close(); nsw_settle();
    /* the choice, on its page: the panel and the note follow at once */
    spd_page(shortcuts_page); lv_obj_t *l = find_label(pages[1], sl_tr("Compact")); assert(l && qp_cv && find_label(pages[1], sl_tr(scc_note_text())));
    key_tap(l); nsw_settle(); assert(!global_settings.sloppy_panel && !qp_cv && npages == 2 && find_label(pages[1], sl_tr(scc_note_text())));
    while (npages > 1) { page_pop(); frame(400); }
    test_status = st0; global_status.resume_index = ri; resume_ret = rr; global_settings.sloppy_np_side = side; global_settings.sloppy_panel = pan; quick_panel_rebuild(); mini_update(); nsw_settle();
    puts("PASS: a swipe from right to left opens Now Playing and one from the left edge puts it away; the panel's card always opens it, the last song ready.");
}

/* SLOPPY_PANEL_SHOTS=<dir>: the pull-down panel, Compact and Cover, in every look */
/* the power menu as a sheet */
static void pws_open(void) { po_offer(); for (int i = 0; i < 30; i++) frame(16); assert(po_is_open() && po.sheet && lv_obj_get_style_translate_y(po.sheet, 0) == 0); }
static void pws_wait(void) { for (int i = 0; i < 40; i++) frame(16); }
static void power_sheet_tests(void) {
    bool run = sl_power_running; int keep = global_settings.sloppy_power_sheet, offs = poweroffs, rb = test_reboots, lang = global_settings.sloppy_language, step = global_settings.sloppy_text_size;
    sl_power_running = true; sl_power_suspended = false; sl_power_state_init(&sl_power, sl_ms()); sl_power_apply(); frame(100);
    global_settings.sloppy_power_sheet = 1; spd_home(1, 0); sleep_set(0);
    uint32_t ev0 = lv_display_get_event_count(disp); int t0 = 0; for (lv_timer_t *t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t)) t0++;
    /* pulled down a little it comes back, a real pull or a flick puts it away, up it only gives a little */
    pws_open(); int gx = W / 2, gy = po.sy + 14;
    touch_at(gx, gy, true); for (int i = 1; i <= 8; i++) touch_at(gx, gy + i * 8, true); assert(po.pulled && lv_obj_get_style_translate_y(po.sheet, 0) > 30 && po.fade < 255); frame(400); touch_at(gx, gy + 64, false); pws_wait(); assert(po_is_open() && lv_obj_get_style_translate_y(po.sheet, 0) == 0 && po.fade == 255);
    touch_at(gx, gy, true); for (int i = 1; i <= 8; i++) touch_at(gx, gy - i * 20, true); assert(lv_obj_get_style_translate_y(po.sheet, 0) > -30); touch_at(gx, gy - 160, false); pws_wait(); assert(po_is_open() && lv_obj_get_style_translate_y(po.sheet, 0) == 0);
    touch_at(gx, gy, true); for (int i = 1; i <= 10; i++) touch_at(gx, gy + i * 20, true); touch_at(gx, gy + 200, false); pws_wait(); assert(!po_is_open());
    /* a pull that starts on Restart, and a tap beside the sheet */
    lv_area_t a; pws_open(); lv_obj_get_coords(po.restart, &a); int rx = (a.x1 + a.x2) / 2, ry = (a.y1 + a.y2) / 2;
    touch_at(rx, ry, true); for (int i = 1; i <= 5; i++) touch_at(rx, ry + i * 6, true); frame(400); touch_at(rx, ry + 30, false); pws_wait(); assert(po_is_open() && !po_restart);
    touch_at(gx, 100, true); touch_at(gx, 100, false); pws_wait(); assert(!po_is_open() && npages == 1);
    /* the slider turns off only from its end, and a slide is not a pull */
    pws_open(); lv_obj_get_coords(po.knob, &a); int kx = (a.x1 + a.x2) / 2, ky = (a.y1 + a.y2) / 2;
    touch_at(kx, ky, true); for (int i = 1; i <= 10; i++) touch_at(kx + i * 15, ky + i * 10, true); assert(po.dragging && !po.pulled && po.x > 100 && lv_obj_get_style_opa(po.cancel, 0) < 255); touch_at(kx + 150, ky + 100, false); pws_wait(); for (int i = 0; i < 120; i++) frame(16);
    assert(po_is_open() && !po.x && !po.dark && lv_obj_get_style_opa(po.cancel, 0) == 255 && poweroffs == offs);
    /* Sleep timer: its lengths, one chosen, said on its button; off again */
    key_tap(po.sleep); assert(po.times && lv_obj_has_flag(po.acts, LV_OBJ_FLAG_HIDDEN)); key_tap(po.time[2]); assert(sleep_choice == 2 && !lv_obj_has_flag(po.acts, LV_OBJ_FLAG_HIDDEN) && !strcmp(lv_label_get_text(po.sleep_word), "30 min"));
    key_tap(po.sleep); key_tap(po.time[0]); assert(!sleep_choice && !strcmp(lv_label_get_text(po.sleep_word), "Sleep timer") && po_is_open());
    /* Screen off, from the main loop; the sheet is gone when it lights again */
    key_tap(po.screen); assert(po_screen_off); sl_power_tick(); assert(!po_is_open() && sl_power.mode == SL_POWER_DARK); sl_power_state_init(&sl_power, sl_ms()); sl_power_apply(); frame(300);
    /* Restart, Cancel, the power button */
    pws_open(); key_tap(po.restart); assert(po_restart); sl_power_tick(); assert(test_reboots == rb + 1 && !po_is_open()); bye_cancel();   /* the goodbye, which a real restart ends */ 
    pws_open(); key_tap(po.cancel); pws_wait(); assert(!po_is_open());
    pws_open(); sl_power_filter_button(BUTTON_POWER); frame(50); sl_power_filter_button(BUTTON_POWER | BUTTON_REL); pws_wait(); assert(!po_is_open() && sl_power.mode < SL_POWER_LOCKED);
    int t1 = 0; for (lv_timer_t *t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t)) t1++;
    assert(lv_display_get_event_count(disp) == ev0 && t1 == t0);
    /* every word whole, in every language and text size, inside the screen */
    for (int s = 0; s < SL_TEXT_STEPS; s++) for (int l = 0; l <= SL_LANG_LAST; l++) {
        global_settings.sloppy_language = l; global_settings.sloppy_text_size = sl_text_step = s; po_offer(); frame(400); assert(po.sy > 200);
        for (uint32_t i = 0; i < lv_obj_get_child_count(po.acts); i++) { lv_obj_t *o = lv_obj_get_child(po.acts, i); if (!lv_obj_check_type(o, &lv_label_class)) continue;
            const char *w = lv_label_get_text(o); if (lv_text_get_width(w, strlen(w), lv_obj_get_style_text_font(o, 0), 0) > lv_obj_get_width(o)) { fprintf(stderr, "power sheet: too long in %d, size %d: %s\n", l, s, w); assert(0); } }
        const char *w = lv_label_get_text(po.words); if (lv_text_get_width(w, strlen(w), lv_obj_get_style_text_font(po.words, 0), 0) > lv_obj_get_width(po.words)) { fprintf(stderr, "power slider: too long in %d, size %d: %s\n", l, s, w); assert(0); }
        po_close_now(); }
    global_settings.sloppy_language = lang; global_settings.sloppy_text_size = sl_text_step = step;
    /* the choice, in Customization > Turn-off screen */
    spd_page(turn_off_page); lv_obj_t *o = find_label(pages[1], sl_tr("Full screen")); assert(o); lv_obj_scroll_to_view_recursive(lv_obj_get_parent(o), LV_ANIM_OFF); frame(100); key_tap(o); assert(!global_settings.sloppy_power_sheet); po_offer(); frame(300); assert(!po.sheet && po.frost); po_close_now(); frame(100);
    while (npages > 1) { page_pop(); frame(400); }
    assert(poweroffs == offs); global_settings.sloppy_power_sheet = keep; sl_power_state_init(&sl_power, sl_ms()); sl_power_running = run; frame(100);
    puts("PASS: hold Power for a sheet from the bottom: slide to power off, Restart, Screen off, Sleep timer and Cancel; pulled down it goes.");
}
/* the Now playing and Themes tiles */
static struct mt_slot *tl_put(int id, int size) {   /* at the top of the home, this size */
    int i = mt_find(id); if (i < 0) { mt_pin(id, size); for (int k = 0; k < 40; k++) frame(33); i = mt_find(id); }
    struct mt_slot s = mt.slot[i]; memmove(&mt.slot[1], &mt.slot[0], (size_t)i * sizeof s); mt.slot[0] = s; mt.slot[0].size = (uint8_t)size; mt.slot[0].live |= 1;
    mt_fill(&mt.slot[0]); mt_layout(false); lv_obj_scroll_to_y(mt.body, 0, LV_ANIM_OFF); for (int k = 0; k < 20; k++) frame(33);
    return &mt.slot[0];
}
static void tile_tests(void) {
    int st0 = test_status, ri = global_status.resume_index, rr = resume_ret, vol = global_status.volume; resume_ret = 0; global_status.resume_index = 0; test_status = AUDIO_STATUS_PLAY;
    spd_home(1, 0); lv_area_t a;
    char keep[4096]; int kn = 0, fd = open(MT_FILE, O_RDONLY); if (fd >= 0) { kn = (int)read(fd, keep, sizeof keep); close(fd); }
    for (int size = SZ_MED; size <= SZ_WIDE; size++) {
        test_status = AUDIO_STATUS_PLAY; struct mt_slot *s = tl_put(TL_NOWPLAYING, size); lv_obj_t *play = lv_obj_get_parent(mt.np_glyph); assert(mt.np_state == 1 && (size == SZ_WIDE) == (mt.np_vol != NULL));
        /* the buttons do their own thing, and never open anything */
        key_tap(play); frame(500); frame(500); assert(!np_open && npages == 1 && (test_status & AUDIO_STATUS_PAUSE) && mt.np_state == 2 && !strcmp(lv_label_get_text(mt.np_glyph), LV_SYMBOL_PLAY));
        key_tap(play); frame(500); frame(500); assert(!np_open && !(test_status & AUDIO_STATUS_PAUSE) && mt.np_state == 1);
        /* the next song while a finger is down again: the tile waits for it to lift; a library that arrives late brings the cover */
        lv_obj_add_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4); lv_obj_get_coords(s->obj, &a); touch_at(a.x1 + 40, a.y1 + 30, true); strlcpy(mt.music_path, "/another.flac", sizeof mt.music_path); mt_np_soon(NULL); assert(lv_obj_has_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4));
        touch_at(a.x1 + 40, a.y1 + 30, false); nsw_settle(); if (np_open) nsw_shut(); strlcpy(mt.music_path, "/another.flac", sizeof mt.music_path); mt_tick(NULL); assert(!lv_obj_has_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4));
        lv_obj_add_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4); mt_tick(NULL); assert(lv_obj_has_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4)); mt.had_albums = false; mt_tick(NULL); assert(mt.had_albums && !lv_obj_has_flag(mt.np_glyph, LV_OBJ_FLAG_USER_4)); play = lv_obj_get_parent(mt.np_glyph);
        /* a tap on the cover opens Now Playing */
        lv_obj_get_coords(s->obj, &a); touch_at(a.x1 + 40, a.y1 + 30, true); touch_at(a.x1 + 40, a.y1 + 30, false); nsw_settle(); assert(np_open); nsw_shut();
        /* a scroll that starts on a button presses nothing */
        lv_obj_get_coords(play, &a); int px = (a.x1 + a.x2) / 2, py = (a.y1 + a.y2) / 2, was = test_status; touch_at(px, py, true); for (int k = 1; k <= 8; k++) touch_at(px, py - k * 12, true); touch_at(px, py - 96, false); nsw_settle();
        assert(lv_obj_get_scroll_y(mt.body) > 40 && test_status == was && !np_open); lv_obj_scroll_to_y(mt.body, 0, LV_ANIM_OFF); frame(100);
        /* held, it arranges the tiles; while they are arranged the buttons are off */
        touch_at(px, py, true); for (int k = 0; k < 30; k++) frame(33); assert(mt.edit); touch_at(px, py, false); frame(100); play = lv_obj_get_parent(mt.np_glyph); lv_obj_get_coords(play, &a); px = (a.x1 + a.x2) / 2; py = (a.y1 + a.y2) / 2; was = test_status; touch_at(px, py, true); touch_at(px, py, false); frame(400); assert(test_status == was && mt.edit && !np_open); mt_edit_exit(); nsw_settle();
    }
    /* the wide one's volume: sideways only, from where it is, no jump, no swipe of the screen's */
    tl_put(TL_NOWPLAYING, SZ_WIDE); global_status.volume = volume_from_pct(50); mt_tick(NULL); int v0 = volume_pct(); assert(abs(mt.np_pct - v0) <= 1);
    lv_obj_get_coords(mt.np_vol, &a); int vx = a.x1 + 150, vy = (a.y1 + a.y2) / 2;
    touch_at(vx, vy, true); touch_at(vx, vy, false); nsw_settle(); assert(volume_pct() == v0 && !np_open);
    touch_at(vx, vy, true); for (int k = 1; k <= 8; k++) touch_at(vx - k * 8, vy, true); assert(g_state == G_LVGL && volume_pct() < v0 - 15 && volume_pct() > 5); int v1 = volume_pct(); touch_at(vx - 64, vy + 40, true); touch_at(vx - 64, vy + 90, true); assert(lv_obj_get_scroll_y(mt.body) == 0); touch_at(vx - 64, vy + 90, false); nsw_settle(); assert(abs(volume_pct() - v1) <= 1 && !np_open && npages == 1);
    touch_at(vx, vy, true); for (int k = 1; k <= 8; k++) touch_at(vx, vy - k * 12, true); touch_at(vx, vy - 96, false); nsw_settle(); assert(lv_obj_get_scroll_y(mt.body) > 40 && abs(volume_pct() - v1) <= 1); lv_obj_scroll_to_y(mt.body, 0, LV_ANIM_OFF); frame(100);
    global_status.volume = volume_from_pct(80); mt_tick(NULL); assert(abs(mt.np_pct - volume_pct()) <= 1);   /* turned by the keys: it follows */
    /* nothing loaded: the last song, there to play; none ever: the plain tile */
    uint32_t crc0 = global_status.resume_crc32; saved_seen[0] = '\0'; sl_saved_song_note(); global_status.resume_crc32 = saved_path_crc(audio_current_track()->path); test_status = 0; mt_tick(NULL); frame(100); const char *t, *ar; assert(sl_saved_song(&t, &ar)); { assert(mt.np_state == 3 && mt.np_glyph); key_tap(lv_obj_get_parent(mt.np_glyph)); frame(500); assert(test_status & AUDIO_STATUS_PLAY); }
    global_status.resume_crc32 = crc0; test_status = 0; global_status.resume_index = -1; mt_tick(NULL); frame(100); assert(!mt.np_state && !mt.np_glyph && !mt.np_vol); global_status.resume_index = 0; test_status = AUDIO_STATUS_PLAY; mt_tick(NULL); frame(100);
    /* live off: the plain tile */
    mt.slot[0].live = 0; mt_fill(&mt.slot[0]); frame(100); assert(!mt.np_glyph && !mt.np_vol); mt.slot[0].live = 1; mt_fill(&mt.slot[0]);
    /* Themes: a tap opens the page; on the wide one a tap on a look puts it on, back on the home */
    int look[TH_NF]; for (int k = 0; k < TH_NF; k++) look[k] = th_get(k);
    for (int size = SZ_SMALL; size <= SZ_MED; size++) { struct mt_slot *s = tl_put(TL_THEMES, size); key_tap(s->obj); nsw_settle(); assert(npages == 2 && th_page_obj); page_pop(); nsw_settle(); }
    struct mt_slot *s = tl_put(TL_THEMES, SZ_WIDE); lv_obj_t *second = lv_obj_get_child(s->obj, 1); mt_save(); key_tap(second); nsw_settle(); nsw_settle(); int on = th_now(); assert(on >= 0 && npages == 1 && !th_page_obj);
    for (int k = 0; k < TH_NF; k++) th_set(k, look[k]);
    sl_text_step = global_settings.sloppy_text_size; sl_corners_apply(); fd = open(MT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (kn > 0) assert(write(fd, keep, kn) == kn); close(fd); if (kn <= 0) remove(MT_FILE);
    spd_home(1, 0); test_status = st0; global_status.resume_index = ri; resume_ret = rr; global_status.volume = vol; mini_update();
    puts("PASS: the Now playing tile plays, pauses, skips and turns the volume by itself and opens Now Playing beside them; the Themes tile puts a look on.");
}
static int tf_size(void) { char b[4096]; int fd = open(MT_FILE, O_RDONLY), n = -1; if (fd >= 0) { n = (int)read(fd, b, sizeof b); close(fd); } return n; }
static void theme_file_tests(void) {   /* a theme file anyone may have written: numbers no setting takes, a layout longer than there is room for */
    static struct th_theme bad; char l[8192], keep[4096], *copy, no[] = "no tab here"; int wn = -1, fd = open(MT_FILE, O_RDONLY); if (fd >= 0) { wn = (int)read(fd, keep, sizeof keep); close(fd); }
    int n = snprintf(l, sizeof l, "Odd\tcolours=99,home=-4,accent=99999999999,corners=,shape=1,text=3,homewall=22,tiles=");
    for (int k = 0; k < 100; k++) n += snprintf(l + n, sizeof l - n, "%s-9000000000000000000.-9000000000000000000.9000000000000000000", k ? ";" : "");
    copy = strdup(l); assert(th_line(copy, &bad) && !strcmp(bad.name, "Odd")); free(copy);
    for (int k = 0; k < TH_NF; k++) assert(bad.v[k] == (!strcmp(th_fields[k].key, "shape") ? 1 : !strcmp(th_fields[k].key, "text") ? 3 : th_one[k]));
    for (int k = 0; k < TH_NF; k++) assert(th_one[k] <= th_fields[k].max && th_zule[k] <= th_fields[k].max && th_get(k) <= th_fields[k].max);
    th_layout_put(&bad); assert(tf_size() == 5);                              /* the head alone */
    strlcpy(bad.tiles, "0.2.1;150.1.1;3.77.1;2.1.0", sizeof bad.tiles); th_layout_put(&bad); assert(tf_size() == 5 + 6 + 6);   /* the two that make sense */
    bad.tiles[0] = '\0'; for (int k = 0; k < 400; k++) strlcat(bad.tiles, "99.9.99;", sizeof bad.tiles); th_layout_put(&bad); n = tf_size(); assert(n > 100 && n < 16 + TL_COUNT * 12 && (n - 5) % 8 == 0);
    assert(!th_line(no, &bad));
    /* a theme kept before an app was added is still the one in use */
    th_layout_now(&bad); strlcpy(l, bad.apps, sizeof l); char *last = strrchr(l, '.'); assert(last && th_order_is(l, bad.apps)); *last = '\0'; assert(th_order_is(l, bad.apps) && !th_order_is(bad.apps, l) && !th_order_is("1.2", "1.23") && !th_order_is("2.1", "1.2.3"));
    if (wn >= 0) { fd = open(MT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, keep, wn) == wn); close(fd); } else remove(MT_FILE);
    puts("PASS: a theme file with nonsense in it changes nothing it should not.");
}
#define I_OFF FAKE_CARD "/Offlogo"
static int th_ix(const char *key) { for (int i = 0; i < TH_NF; i++) if (!strcmp(th_fields[i].key, key)) return i; assert(0); return -1; }
static void theme_keeps_tests(void) {   /* a theme of yours keeps what Customization sets, the pictures too; ours and older ones leave what they don't name */
    static const char *const key[] = { "panel", "powermenu", "npswipe", "saver", "appsfolder", "star", "nolock", "offscreen", "tileround" };
    int look[TH_NF], other[ARRAYLEN(key)]; char word[TH_NW][TH_WORD]; struct user_settings set0 = global_settings; while (npages > 1) { page_pop(); frame(300); }
    const char *root0 = bootlogo_root; bool settled0 = bootlogo_settled; bootlogo_root = FAKE_CARD; bootlogo_settled = true; mkdir(FAKE_CARD); mkdir(FAKE_CARD "/Bootlogo"); mkdir(I_OFF); i_put(FAKE_CARD "/Bootlogo/One, 50%.jpg", 900); i_put(I_OFF "/Sea = blue.jpg", 900);
    char keep[4096]; int kn = -1, fd = open(MT_FILE, O_RDONLY); if (fd >= 0) { kn = (int)read(fd, keep, sizeof keep); close(fd); }
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); int was_n = th_n; for (int i = 0; i < TH_NF; i++) assert((th_one[i] < 0) == (th_zule[i] < 0) && (th_one[i] < 0) == (i > th_ix("tileround") && i != th_ix("choices")));
    for (int k = 0; k < (int)ARRAYLEN(key); k++) { int i = th_ix(key[k]); other[k] = !strcmp(key[k], "saver") ? 3 : !strcmp(key[k], "panel") || !strcmp(key[k], "powermenu") || !strcmp(key[k], "npswipe") || !strcmp(key[k], "tileround") || !strcmp(key[k], "offscreen") ? 0 : 1; th_set(i, other[k]); }
    global_settings.sloppy_off_screen = 1; strcpy((char *)global_settings.sloppy_bootlogo, "One, 50%.jpg"); strcpy((char *)global_settings.sloppy_offlogo, "Sea = blue.jpg"); strcpy((char *)global_settings.sloppy_qp_tiles, "3210.");
    for (int i = 0; i < TH_NF; i++) look[i] = th_get(i); for (int i = 0; i < TH_NW; i++) strlcpy(word[i], (char *)th_words[i].p, TH_WORD);
    th_add_cb(NULL); assert(th_n == was_n + 1); int mine = th_n - 1; th_add_cb(NULL); assert(th_n == mine + 1); th_read = false; th_load(); assert(th_n == mine + 1 && th_now_as(true, false) == mine);   /* read back from the card, the same */
    for (int i = 0; i < TH_NW; i++) assert(th_list[mine].named[i] && !strcmp(th_list[mine].word[i], word[i]));
    /* one of ours: none of these moves; the plus still sees yours as another */
    global_settings.sloppy_panel = 1; global_settings.sloppy_saver = 2; strcpy((char *)global_settings.sloppy_bootlogo, "*"); strcpy((char *)global_settings.sloppy_offlogo, "*"); strcpy((char *)global_settings.sloppy_qp_tiles, "01234567"); global_settings.sloppy_off_screen = 0;
    th_apply(0, false); frame(600); assert(global_settings.sloppy_panel == 1 && global_settings.sloppy_saver == 2 && !strcmp((char *)global_settings.sloppy_bootlogo, "*") && !global_settings.sloppy_off_screen && global_settings.sloppy_tile_round == 1 && !strcmp((char *)global_settings.sloppy_qp_tiles, "01234567"));
    assert(th_now() == 0);
    /* yours on again: all of it is back, both pictures are fitted, nothing asks and the boot menu's file is as it was */
    remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP); remove(OFFLOGO_CACHE); remove(OFFLOGO_STAMP); bool off0 = i_exists(BOOTPIC_OFF);
    th_apply(mine, false); th_test_no_before(); for (int i = 0; i < 160; i++) frame(20);
    for (int i = 0; i < TH_NF; i++) assert(th_get(i) == look[i]); for (int i = 0; i < TH_NW; i++) assert(!strcmp((char *)th_words[i].p, word[i])); assert(th_now_as(true, false) == mine);
    assert(bootlogo_settled && i_exists(BOOTLOGO_STAMP) && i_exists(BOOTLOGO_CACHE) && i_exists(OFFLOGO_STAMP) && i_exists(OFFLOGO_CACHE) && i_exists(BOOTPIC_OFF) == off0 && npages == 1);
    /* its pictures gone from the card: the ones chosen now stay, the rest of it goes on; put back, they come back */
    remove(FAKE_CARD "/Bootlogo/One, 50%.jpg"); remove(I_OFF "/Sea = blue.jpg"); i_put(FAKE_CARD "/Bootlogo/Aaa.jpg", 700); strcpy((char *)global_settings.sloppy_bootlogo, "*"); strcpy((char *)global_settings.sloppy_offlogo, "Mine.jpg"); global_settings.sloppy_panel = 1;
    th_apply(mine, false); th_test_no_before(); frame(600); assert(!global_settings.sloppy_panel && !strcmp((char *)global_settings.sloppy_bootlogo, "*") && !strcmp((char *)global_settings.sloppy_offlogo, "Mine.jpg"));
    i_put(FAKE_CARD "/Bootlogo/One, 50%.jpg", 900); i_put(I_OFF "/Sea = blue.jpg", 900); th_apply(mine, false); th_test_no_before(); for (int i = 0; i < 100; i++) frame(20); assert(!strcmp((char *)global_settings.sloppy_bootlogo, word[0]) && !strcmp((char *)global_settings.sloppy_offlogo, word[1])); remove(FAKE_CARD "/Bootlogo/Aaa.jpg");
    /* back to 1.6.5 and up again. It reads 27 numbers and the home, at most 640 bytes a theme beside the home's, and writes only those when it saves */
    { static char f165[8192]; int n = 0; fd = open(TH_FILE, O_RDONLY); assert(fd >= 0); n = (int)read(fd, f165, sizeof f165 - 1); close(fd); assert(n > 0); f165[n] = 0; assert(!strstr(f165, "panel=") && !strstr(f165, "startpic=") && strstr(f165, "tileround=0"));
      char *c = strstr(f165, ",shape="), *e = strstr(f165, ",tiles="); if (!e) e = strstr(f165, ",apps="); assert(c && e && c < e && e - f165 < 640); memmove(c, e, strlen(e) + 1);
      fd = open(TH_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, f165, strlen(f165)) == (ssize_t)strlen(f165)); close(fd); th_read = false; th_load(); assert(th_n == mine + 1 && th_now_as(true, false) == mine && th_list[mine].v[th_ix("tileround")] == 0 && !strcmp(th_list[mine].word[0], word[0]));
      /* another one made there under the same name: nothing of the old one's */
      c = strstr(f165, "accent="); assert(c); c[7] = c[7] == '1' ? '2' : '1'; fd = open(TH_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, f165, strlen(f165)) == (ssize_t)strlen(f165)); close(fd); th_read = false; th_load(); assert(th_n == mine + 1 && !th_list[mine].named[0] && th_list[mine].v[th_ix("panel")] == TH_ASIS);
      /* twelve with the longest names: both files hold them, and 1.6.5's room is enough */
      th_n = mine; for (int k = 0; k < 12; k++) { struct th_theme *q = &th_list[th_n++]; memset(q, 0, sizeof *q); snprintf(q->name, sizeof q->name, "Theme number %d", k + 2); for (int i = 0; i < TH_NF; i++) q->v[i] = th_fields[i].max; for (int i = 0; i < TH_NW; i++) { q->named[i] = true; memset(q->word[i], '%', th_words[i].size - 1); }
          memset(q->tiles, '9', sizeof q->tiles - 1); memset(q->apps, '9', sizeof q->apps - 1); memset(q->zule, '9', sizeof q->zule - 1); }
      assert(th_save()); fd = open(TH_FILE, O_RDONLY); n = (int)lseek(fd, 0, SEEK_END); close(fd); assert(n < 17 * (640 + 300)); th_read = false; th_load(); assert(th_n == mine + 12); for (int k = mine; k < th_n; k++) for (int i = 0; i < TH_NW; i++) assert(th_list[k].named[i] && (int)strlen(th_list[k].word[i]) == th_words[i].size - 1); }
    /* one kept by 1.6.5: what it doesn't name stays; and it is not the look with these, so the plus keeps yours */
    char old[] = "Old\tcolours=0,home=1,shape=1"; static struct th_theme t; assert(th_line(old, &t) && t.v[th_ix("shape")] == 1 && !t.named[0] && !t.named[1] && !t.named[2]); for (int k = 0; k < 8; k++) assert(t.v[th_ix(key[k])] == TH_ASIS);
    char odd[] = "Odd\tpanel=7,saver=-1,startpic=a%2Cb%zz%,offpic="; assert(th_line(odd, &t) && t.v[th_ix("panel")] == TH_ASIS && t.v[th_ix("saver")] == TH_ASIS && !strcmp(t.word[0], "a,b%zz%") && t.named[1] && !t.word[1][0]);
    remove(FAKE_CARD "/Bootlogo/One, 50%.jpg"); remove(I_OFF "/Sea = blue.jpg"); remove(I_OFF); rmdir(FAKE_CARD "/" PIC_SHARED); remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP); remove(OFFLOGO_CACHE); remove(OFFLOGO_STAMP); remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false;
    if (kn > 0) { fd = open(MT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, keep, kn) == kn); close(fd); } else remove(MT_FILE);
    global_settings = set0; bootlogo_root = root0; bootlogo_settled = settled0; sl_text_step = global_settings.sloppy_text_size; sl_corners_apply(); appearance_reload(NULL); frame(600);
    puts("PASS: a theme of yours keeps the panel, the power menu, the screensaver, the shortcuts and both pictures, and puts them back; ours and older ones leave them alone, none touches the boot menu, and going back to 1.6.5 and up again loses nothing.");
}
static void tile_cost(const char *n, int id, int size) {   /* one full redraw of it, on this machine */
    struct mt_slot *s = tl_put(id, size); for (int i = 0; i < 40; i++) frame(50);
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a); for (int k = 0; k < 400; k++) { lv_obj_invalidate(s->obj); lv_refr_now(NULL); } clock_gettime(CLOCK_MONOTONIC, &b);
    printf("cost %s: %.3f ms\n", n, ((b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6) / 400);
}
static void tile_shots(const char *dir) {
    static const struct { const char *n; int th, shape, step, lang, st; } v[] = { { "dark", 0, 2, 0, 0, 1 }, { "light", 1, 1, 0, 0, 1 }, { "square", 0, 0, 0, 0, 1 }, { "big", 0, 2, 3, 2, 1 }, { "hebrew", 0, 2, 0, 4, 1 }, { "saved", 0, 2, 0, 0, 0 } };
    test_real_art = true; global_status.resume_index = 0; resume_ret = 0; test_status = AUDIO_STATUS_PLAY;
    global_settings.sloppy_theme = 0; global_settings.sloppy_corner_shape = 2; spd_home(1, 7);
    tile_cost("albums wide", TL_ALBUMS, SZ_WIDE); tile_cost("now playing medium", TL_NOWPLAYING, SZ_MED); tile_cost("now playing wide", TL_NOWPLAYING, SZ_WIDE); tile_cost("themes medium", TL_THEMES, SZ_MED); tile_cost("themes wide", TL_THEMES, SZ_WIDE);
    for (int k = 0; k < (int)ARRAYLEN(v); k++) {
        global_settings.sloppy_theme = v[k].th; global_settings.sloppy_corner_shape = v[k].shape; global_settings.sloppy_tile_round = v[k].shape == 2; global_settings.sloppy_text_size = sl_text_step = v[k].step; global_settings.sloppy_language = v[k].lang; test_status = v[k].st;
        spd_home(1, 7); tl_put(TL_THEMES, SZ_MED); tl_put(TL_NOWPLAYING, SZ_MED); for (int i = 0; i < 40; i++) frame(50); corner_shot(dir, k, v[k].n);
        tl_put(TL_THEMES, SZ_WIDE); tl_put(TL_NOWPLAYING, SZ_WIDE); for (int i = 0; i < 40; i++) frame(50); corner_shot(dir, k, "wide");
    }
}
static void power_shots(const char *dir) {
    global_settings.sloppy_power_sheet = 1;
    static const struct { const char *n; int th, shape, step, lang; } v[] = {
        { "dark", 0, 2, 0, 0 }, { "german", 0, 2, 2, 3 }, { "arabic", 0, 2, 0, 5 }, { "light", 1, 2, 0, 0 }, { "zule", 3, 2, 0, 0 },
        { "square", 0, 0, 0, 0 }, { "big", 0, 2, 3, 2 }, { "hebrew", 0, 2, 0, 4 }, { "russian", 1, 2, 3, 12 } };
    test_real_art = true;
    for (int k = 0; k < (int)ARRAYLEN(v); k++) {
        global_settings.sloppy_theme = v[k].th; global_settings.sloppy_corner_shape = v[k].shape; global_settings.sloppy_tile_round = v[k].shape == 2;
        global_settings.sloppy_text_size = sl_text_step = v[k].step; global_settings.sloppy_language = v[k].lang; test_status = AUDIO_STATUS_PLAY;
        spd_home(1, 7); mini_update(); frame(400); po_offer(); for (int i = 0; i < 40; i++) frame(16); corner_shot(dir, k, v[k].n);
        lv_obj_send_event(po.sleep, LV_EVENT_CLICKED, NULL); frame(300); corner_shot(dir, k, "times"); po_close_now(); frame(100);
        spd_page(turn_off_page); lv_obj_scroll_to_y(lv_obj_get_child(pages[1], 1), 1200, LV_ANIM_OFF); frame(200); corner_shot(dir, k, "page"); while (npages > 1) { page_pop(); frame(400); }
    }
}
static void panel_shots(const char *dir) {
    static const struct { const char *n; int cov, th, shape, step, lang, st; } v[] = {
        { "compact", 0, 0, 2, 0, 0, 1 }, { "cover", 1, 0, 2, 0, 0, 1 }, { "light", 1, 1, 2, 0, 0, 1 }, { "zule", 1, 3, 2, 0, 0, 1 }, { "square", 1, 0, 0, 0, 0, 1 },
        { "big", 1, 0, 2, 3, 0, 1 }, { "hebrew", 1, 0, 2, 0, 4, 1 }, { "idle", 1, 0, 2, 0, 0, 0 } };
    test_real_art = true; global_settings.sloppy_np_side = 1;
    for (int k = 0; k < (int)ARRAYLEN(v); k++) {
        global_settings.sloppy_panel = v[k].cov; global_settings.sloppy_theme = v[k].th; global_settings.sloppy_corner_shape = v[k].shape; global_settings.sloppy_tile_round = v[k].shape == 2;
        global_settings.sloppy_text_size = sl_text_step = v[k].step; global_settings.sloppy_language = v[k].lang; test_status = v[k].st ? AUDIO_STATUS_PLAY : 0;
        if (!v[k].st) global_status.resume_index = -1;
        spd_home(1, 7); quick_panel_rebuild();
        qp_drag_to(700); qp_release(700, 900); for (int i = 0; i < 40; i++) frame(33); corner_shot(dir, k, v[k].n); if (k == 1) { qx_set(qx_grow); for (int i = 0; i < 10; i++) frame(33); corner_shot(dir, k, "grown"); qx_set(0); }
        qp_close(); for (int i = 0; i < 20; i++) frame(33);
        spd_page(shortcuts_page); corner_shot(dir, k, "page");
        while (npages > 1) { page_pop(); frame(400); }
    }
    test_status = AUDIO_STATUS_PLAY; global_settings.sloppy_language = 0; global_settings.sloppy_text_size = sl_text_step = 0; spd_home(1, 7); mini_update(); nsw_swipe(400, 300, 220); corner_shot(dir, 0, "swipe"); touch_at(220, 300, false); nsw_settle(); nsw_shut();
    spd_page(np_style_page); lv_obj_scroll_to_view_recursive(find_label(pages[1], sl_tr("Status bar")), LV_ANIM_OFF); frame(200); corner_shot(dir, 0, "nppage");
}

/* A long list opens with the rows in view (and one more); the rest come one at a time once it stands, and after a jump */
static int sr_made(const struct song_list_view *v, bool seen) {
    int y = lv_obj_get_scroll_y(v->body) - lv_obj_get_y(v->host), h = lv_obj_get_height(v->body), n = 0;
    for (int k = 0; k < v->count; k++) {
        bool in = song_row_y(v, k) + SL_ROW_PITCH > y && song_row_y(v, k) < y + h, there = v->indexes[k % 14] == k && v->rows[k % 14];
        if (seen && in && !there) return -1;
        if (there) n++;
    }
    return n;
}
static void songs_rest_tests(void) {
    static int many[60];
    for (int i = 0; i < 60; i++) many[i] = i % sl_lib.n_tracks;
    for (int round = 0; round < 2; round++) {
        lv_obj_t *p, *body = page_new("Songs", &p);
        struct song_list_view *v = song_list(body, many, 60, SL_LIST_CUSTOM);
        assert(v && v->rest);
        int first = sr_made(v, true), view = lv_obj_get_height(body) / SL_ROW_PITCH + 2;
        assert(first > 0 && first <= view + 1 && first < 14);
        page_push(p);
        if (round) { page_pop(); for (int i = 0; i < 30; i++) frame(30); break; }   /* gone with rows still owed */
        for (int i = 0; i < 60; i++) frame(30);
        assert(sr_made(v, true) == 14 && !v->rest);
        lv_obj_scroll_to_y(body, lv_obj_get_y(v->host) + 40 * SL_ROW_PITCH, LV_ANIM_OFF);
        assert(sr_made(v, true) > 0 && v->rest);            /* a jump along the letters: what is seen is there at once */
        for (int i = 0; i < 40; i++) frame(30);
        assert(sr_made(v, true) == 14 && !v->rest);
        for (int y = 0; y < 12; y++) { lv_obj_scroll_by(body, 0, 70, LV_ANIM_OFF); assert(sr_made(v, true) > 0); frame(16); }
        page_pop(); for (int i = 0; i < 30; i++) frame(30);
    }
    /* Search: the keyboard put away by a drag, rows still owed: those that were under it are there at once */
    search_page(); frame(500);
    struct song_list_view *found = NULL;
    for (char c = 'a'; c <= 'z' && !found; c++) {
        sq_backspace(); char q[2] = { c, 0 }; sq_add(q);
        for (int i = 0; i < 40 && !found; i++) { frame(10); for (int k = 0; k < 8; k++) if (song_views[k] && song_views[k]->body == sq_body && song_views[k]->count > 9) found = song_views[k]; }
    }
    printf("search: %d songs listed\n", found ? found->count : 0);
    if (found) {
        assert(sq_kb_shown);
        for (int i = 0; i < 14; i++) { if (found->rows[i] && found->indexes[i] > 3) { lv_obj_delete(found->rows[i]); found->rows[i] = NULL; found->indexes[i] = -1; } }
        sq_show_kb(false); assert(sr_made(found, true) > 0);
    }
    page_pop(); for (int i = 0; i < 30; i++) frame(30);
    puts("PASS: a long list of songs opens with the rows in view, the others come after it, none is missing after a jump or a scroll.");
}

/* The slide's picture of the page being left, copied from the screen, against the same page drawn whole */
static int pst_differ(lv_draw_buf_t *got, lv_obj_t *o) {
    lv_draw_buf_t *want = lv_snapshot_take(o, LV_COLOR_FORMAT_RGB565); int bad = 0, near = 0;
    assert(got && want && got->header.stride == want->header.stride);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint16_t a = ((uint16_t *)(got->data + y * got->header.stride))[x], b = ((uint16_t *)(want->data + y * want->header.stride))[x];
        if (a != b) { if (spd_near(a, b)) near++; else { if (!bad) printf("  first at %d,%d: %04x for %04x\n", x, y, a, b); bad++; } }
    }
    lv_draw_buf_destroy(want);
    if (near) printf("  %d a shade apart\n", near);
    return bad;
}
static void slide_picture_tests(void) {
    bool direct = sl_direct_ok; int style0 = global_settings.sloppy_home_style, wall0 = global_settings.sloppy_home_wallpaper, cor0 = global_settings.sloppy_round_corners, st0 = test_status;
    global_settings.sloppy_round_corners = 1; sl_corners_apply();
    sl_direct_ok = true; sl_set_rotation(LV_DISPLAY_ROTATION_0); frame(100); assert(sl_direct);
    static void (*const open[])(void) = { songs_page, albums_page, language_page };
    int copied = 0, tried = 0, player = 0, corners = 0;
    for (int home = 0; home < 4; home++) {
        test_status = home == 1 ? 0 : AUDIO_STATUS_PLAY;
        spd_home(home & 1, home & 2 ? 7 : 0); mini_update(); for (int i = 0; i < 20; i++) frame(30);
        for (unsigned k = 0; k < sizeof open / sizeof open[0]; k++) {
            int was = ps_copied; lv_obj_t *left = pages[npages - 1];
            if (mini && !lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN)) player++;
            if (sl_corners_shown()) corners++;
            open[k](); tried++;
            if (ps.page) { int bad = pst_differ(ps.buf[0], left); if (bad) printf("  home %d, page %u: %d pixels\n", home, k, bad); assert(!bad); bad = pst_differ(ps.buf[1], ps.page); assert(!bad); }
            copied += ps_copied - was;
            for (int i = 0; i < 40; i++) frame(30);
            was = ps_copied; lv_obj_t *top = pages[npages - 1]; page_pop(); tried++;
            if (ps.page) { int bad = pst_differ(ps.buf[1], top); if (bad) printf("  home %d, back from %u: %d pixels\n", home, k, bad); assert(!bad); }
            copied += ps_copied - was;
            for (int i = 0; i < 40; i++) frame(30);
        }
    }
    printf("slide pictures: %d of %d copied from the screen; the player over %d, round corners over %d\n", copied, tried, player, corners);
    assert(player && corners);
    assert(copied > tried / 2);
    /* a tile pressed on the way to the panel: not dark in the panel's picture of the home */
    test_status = 0; spd_home(1, 0); for (int i = 0; i < 40; i++) frame(30);
    { touch_at(26, 300, true); for (int k = 0; k < 5; k++) touch_at(26, 300, true);
      assert(mt_veil_obj); lv_obj_t *veil = mt_veil_obj, *tile = lv_obj_get_parent(veil); lv_area_t c; lv_obj_get_coords(tile, &c);
      lv_draw_buf_t *pressed = lv_snapshot_take(pages[0], LV_COLOR_FORMAT_RGB565), *lit = NULL;
      for (int k = 1; k <= 12 && g_state != G_PULL; k++) touch_at(26, 300 + k * 5, true);
      assert(g_state == G_PULL && qp_sharp_px); if (mt_veil_obj) lv_obj_delete(mt_veil_obj); lit = lv_snapshot_take(pages[0], LV_COLOR_FORMAT_RGB565);
      int as_lit = 0, as_pressed = 0, all = 0;
      for (int y = LV_MAX(c.y1, SB_H) + 30; y < c.y2 - 30; y += 3) for (int x = c.x1 + 30; x < c.x2 - 30; x += 3) {
          uint16_t got = qp_sharp_px[y * W + x]; all++;
          as_lit += spd_near(got, ((uint16_t *)(lit->data + y * lit->header.stride))[x]); as_pressed += spd_near(got, ((uint16_t *)(pressed->data + y * pressed->header.stride))[x]); }
      printf("the pressed tile under the panel: %d of %d as lit, %d as pressed\n", as_lit, all, as_pressed); assert(all && as_lit * 10 > all * 9);
      lv_draw_buf_destroy(lit); lv_draw_buf_destroy(pressed);
      touch_at(26, 540, false); nsw_settle(); if (qp_open) qp_close(); nsw_settle(); }
    /* a page that opens by itself over Cover Flow standing up: the home's picture, not the covers */
    { int v = global_settings.sloppy_cf_vertical; global_settings.sloppy_cf_vertical = 1; cf_open(); for (int i = 0; i < 60; i++) frame(30); assert(sl_direct);
      lv_obj_t *home = pages[npages - 1]; language_page(); assert(ps.page && !pst_differ(ps.buf[0], home)); for (int i = 0; i < 40; i++) frame(30); page_pop(); for (int i = 0; i < 40; i++) frame(30); global_settings.sloppy_cf_vertical = v; }
    /* something over the page: drawn whole, never with that in it */
    songs_page(); for (int i = 0; i < 40; i++) frame(30);
    songs_sort_cb(NULL); for (int i = 0; i < 40; i++) frame(30);
    int was = ps_copied; lv_obj_t *left = pages[npages - 1]; albums_page();
    if (ps.page) assert(!pst_differ(ps.buf[0], left));
    assert(ps_copied == was && acts_open_now);
    for (int i = 0; i < 40; i++) frame(30);
    acts_close(); for (int i = 0; i < 20; i++) frame(30);
    while (npages > 1) { page_pop(); frame(400); }
    test_status = st0; global_settings.sloppy_round_corners = cor0; sl_corners_apply();
    global_settings.sloppy_home_style = style0; global_settings.sloppy_home_wallpaper = wall0; appearance_reload(NULL);
    sl_direct_ok = direct; sl_set_rotation(LV_DISPLAY_ROTATION_0); for (int i = 0; i < 30; i++) frame(30);
    puts("PASS: a page slides away as the picture that was on the screen, the same as drawn whole, and is drawn when anything lies over it.");
}
