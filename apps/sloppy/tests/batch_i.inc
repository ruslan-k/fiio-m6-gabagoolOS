/* Batch I (firmware, codecs and the Arcade), included by ui_test.c after ui_audit.inc.
 * SLOPPY_I_TESTS=1 runs the tests alone; SLOPPY_I_SHOTS=<dir> SLOPPY_AUDIT_TAG=before|after the shots. */

/* RGB565 as the Game Boy core makes it from a palette's 0xRRGGBB (8 bits
 * to 5, green widened to 6 by its top bit) */
static uint16_t i_gb565(uint32_t rgb) {
    unsigned r = (rgb >> 19) & 31, g = (rgb >> 11) & 31, b = (rgb >> 3) & 31;
    return (uint16_t)(r << 11 | ((g << 1) | (g >> 4)) << 5 | b);
}
/* every pixel of the game's picture is one of palette k's colours */
static bool i_picture_in(int k) {
    uint16_t c[16]; int n = 0;
    for (int set = 0; set < 4; set++) for (int s = 0; s < 4; s++) c[n++] = i_gb565(gb_palette_rgb(k, set, s));
    const uint16_t *pic = gb_picture();
    for (int i = 0; i < GB_W * GB_H; i++) {
        bool hit = false;
        for (int j = 0; j < n && !hit; j++) hit = pic[i] == c[j];
        if (!hit) return false;
    }
    return true;
}
static void i_arcade_tests(void) {
    while (npages > 1) { page_pop(); frame(300); }
    int pal0 = arc_opt.pal, fx0 = arc_opt.fx;
    b9_arcade_game(true);
    assert(arc.page && arc.sheet && arc.paused && acts_open_now && !gb_color());
    assert(has_text(acts, "Colours") && has_text(acts, "Screen effect"));
    /* Colours: eighteen swatches, ours then the Game Boy Color's, the one in use ringed */
    lv_obj_t *colours = lv_obj_get_parent(find_label(acts, "Colours: Classic") ? find_label(acts, "Colours: Classic") : find_label(acts, "Colours: Pocket"));
    arc_opt.pal = 0; gb_palette(0);
    lv_obj_send_event(colours, LV_EVENT_CLICKED, NULL); frame(400);
    assert(acts_open_now && arc.paused && find_label(acts, "GABAGOOLOS") && find_label(acts, "GAME BOY COLOR") && find_label(acts, "Reversed"));
    for (int k = 0; k < GB_PALETTES; k++) assert(arc_sw[k] && lv_obj_get_style_border_opa(arc_sw[k], 0) == (k == 0 ? LV_OPA_COVER : LV_OPA_TRANSP));
    {   /* all of the sheet on the screen, its swatches four to a row */
        lv_area_t a, b; lv_obj_get_coords(acts, &a); assert(a.y1 >= 0 && a.y2 < H);
        lv_obj_get_coords(arc_sw[0], &a); lv_obj_get_coords(arc_sw[3], &b); assert(a.y1 == b.y1 && abs(b.x2 - a.x1) > 3 * ARC_SW_W - 8);
        lv_obj_get_coords(arc_sw[4], &b); assert(b.y1 > a.y2);
    }
    /* a Game Boy Color palette: the picture behind the sheet changes at once, still paused */
    uint32_t f0 = arc.frames;
    int up_a = 7;                                   /* Up + A: red, its sprites green and blue */
    assert(!strcmp(arc_pal_names[up_a], "Red") && gb_palette_rgb(up_a, 2, 1) != gb_palette_rgb(up_a, 0, 1));
    lv_obj_send_event(lv_obj_get_parent(arc_sw[up_a]), LV_EVENT_CLICKED, NULL); frame(100);
    assert(arc_opt.pal == up_a && i_picture_in(up_a) && !i_picture_in(0));
    assert(lv_obj_get_style_border_opa(arc_sw[up_a], 0) == LV_OPA_COVER && lv_obj_get_style_border_opa(arc_sw[0], 0) == LV_OPA_TRANSP);
    for (int i = 0; i < 10; i++) frame(17);
    assert(arc.frames == f0 && acts_open_now);
    /* each of the eighteen paints the picture in its own colours */
    for (int k = 0; k < GB_PALETTES; k++) {
        lv_obj_send_event(lv_obj_get_parent(arc_sw[k]), LV_EVENT_CLICKED, NULL);
        assert(i_picture_in(k));
    }
    lv_obj_send_event(lv_obj_get_parent(arc_sw[up_a]), LV_EVENT_CLICKED, NULL); frame(100);
    /* Done: back to the paused menu, which names it */
    arc_sw_done_cb(NULL); frame(400);
    assert(acts_open_now && find_label(acts, "Colours: Red") && find_label(acts, "Screen effect: Off"));
    /* the screen's effect: Off, the LCD's pixel grid, scanlines, and round again */
    lv_obj_t *fx = lv_obj_get_parent(find_label(acts, "Screen effect: Off"));
    uint16_t base = arc.px[1 * ARC_PIC_W + 1];      /* inside the first pixel: never darkened */
    const uint16_t *pic = gb_picture();
    lv_obj_send_event(fx, LV_EVENT_CLICKED, NULL); frame(17);
    assert(arc_opt.fx == ARC_FX_GRID && find_label(acts, "Screen effect: Pixel grid"));
    assert(arc.px[1 * ARC_PIC_W + 1] == base && arc.px[1 * ARC_PIC_W + 2] == arc_dim(pic[0]) && arc.px[2 * ARC_PIC_W] == arc_dim(pic[0]));
    lv_obj_send_event(fx, LV_EVENT_CLICKED, NULL); frame(17);
    assert(arc_opt.fx == ARC_FX_SCAN && find_label(acts, "Screen effect: Scanlines"));
    assert(arc.px[1 * ARC_PIC_W + 2] == pic[0] && arc.px[2 * ARC_PIC_W] == arc_half(pic[0]) && arc.px[2 * ARC_PIC_W + 2] == arc_half(pic[0]));
    /* the choices are kept */
    arc_cfg_save();
    {   char b[256] = ""; int f = open(ARC_CFG, O_RDONLY); assert(f >= 0); ssize_t n = read(f, b, sizeof b - 1); sim_close(f);
        assert(n > 0); b[n] = 0; char want[32]; snprintf(want, sizeof want, "ARCADE1 %d %d ", up_a, ARC_FX_SCAN); assert(!strncmp(b, want, strlen(want))); }
    lv_obj_send_event(fx, LV_EVENT_CLICKED, NULL); frame(17);
    assert(arc_opt.fx == ARC_FX_NONE && arc.px[2 * ARC_PIC_W] == pic[0]);
    /* the blit's cost in each look, at the R1's estimate */
    for (int m = 0; m < ARC_FX_N; m++) {
        arc_opt.fx = m;
        uint64_t t0 = sl_perf_now_us(); for (int i = 0; i < 300; i++) arc_blit();
        double ms = (sl_perf_now_us() - t0) / 300000.0;
        printf("arcade 3x scale, %s: %.3f ms a frame on this Mac (%.1f ms est. on the R1)\n", arc_fx_names[m], ms, ms * PF_K);
    }
    arc_opt.fx = ARC_FX_NONE;
    /* a Game Boy Color cartridge has its own colours: no Colours row */
    arc_menu_close(); frame(400); page_pop(); frame(400);
    arc_play(0); frame(200);
    assert(gb_color()); arc_screen_cb(NULL); frame(400);
    assert(acts_open_now && !has_text(acts, "Colours") && has_text(acts, "Screen effect"));
    arc_menu_close(); frame(400);
    while (npages > 1) { page_pop(); frame(300); }
    arc_opt.pal = pal0; arc_opt.fx = fx0; gb_palette(pal0); arc_cfg_save();
    printf("PASS: Arcade colours and screen effects: eighteen palettes (ours and the Game Boy Color's twelve, sprites coloured apart), "
           "shown at once while paused, the pixel grid and scanlines, kept; none for a Game Boy Color cartridge.\n");
}
/* NOS in Sound > DAC: a switch above the filter, which hides while NOS is on */
static lv_obj_t *i_nos_switch(void) {
    lv_obj_t *l = find_label(pages[npages - 1], "NOS");
    if (!l) return NULL;
    lv_obj_t *r = lv_obj_get_parent(l);
    for (uint32_t i = 0; i < lv_obj_get_child_count(r); i++)
        if (lv_obj_check_type(lv_obj_get_child(r, (int32_t)i), &lv_switch_class)) return lv_obj_get_child(r, (int32_t)i);
    return NULL;
}
static void i_nos_tests(void) {
    while (npages > 1) { page_pop(); frame(300); }
    int nos0 = global_settings.sloppy_dac_nos;
    global_settings.sloppy_dac_nos = 0;
    dac_page(); frame(300);
    lv_obj_t *sw = i_nos_switch();
    assert(sw && !lv_obj_has_state(sw, LV_STATE_CHECKED) && find_label(pages[npages - 1], "Turns off the DAC's oversampling filter"));
#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
    assert(dac_filter_row && !lv_obj_has_flag(dac_filter_row, LV_OBJ_FLAG_HIDDEN) && find_label(dac_filter_row, "Super slow"));
    {   lv_area_t a, b; lv_obj_get_coords(sw, &a); lv_obj_get_coords(dac_filter_row, &b); assert(a.y2 < b.y1); }
#else
    assert(!dac_filter_row);   /* this build's DAC has no filter control: the switch stands alone */
#endif
    {   /* flipping it moves nothing under the finger */
        lv_area_t a, a2; lv_obj_get_coords(sw, &a);
        lv_obj_send_event(lv_obj_get_parent(sw), LV_EVENT_CLICKED, NULL); frame(100);
        lv_obj_get_coords(sw, &a2); assert(a2.y1 == a.y1);
    }
    assert(global_settings.sloppy_dac_nos == 1 && lv_obj_has_state(sw, LV_STATE_CHECKED));
#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
    assert(lv_obj_has_flag(dac_filter_row, LV_OBJ_FLAG_HIDDEN));
#endif
    /* kept: the page again says so */
    page_pop(); frame(300); dac_page(); frame(300);
    sw = i_nos_switch();
    assert(sw && lv_obj_has_state(sw, LV_STATE_CHECKED));
    lv_obj_send_event(lv_obj_get_parent(sw), LV_EVENT_CLICKED, NULL); frame(100);
    assert(global_settings.sloppy_dac_nos == 0 && !lv_obj_has_state(sw, LV_STATE_CHECKED));
#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
    assert(!lv_obj_has_flag(dac_filter_row, LV_OBJ_FLAG_HIDDEN));
#endif
    /* the settings search finds it under the DAC's filter */
    while (npages > 1) { page_pop(); frame(300); }
    settings_search_page(); frame(300); sq_add("N"); sq_add("O"); sq_add("S"); frame(300);
    assert(find_label(pages[npages - 1], "DAC"));
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_dac_nos = nos0;
    printf("PASS: NOS in Sound > DAC: a switch where the driver has NOS_EN (the filter hidden while it is on, where there is one), kept, found by search.\n");
}
/* Your boot logo: a picture in Bootlogo, fitted once after a boot, then on the splash */
static void i_put(const char *path, int bytes) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0);
    static char junk[4096]; memset(junk, 0x5a, sizeof junk);
    while (bytes > 0) { int n = bytes < (int)sizeof junk ? bytes : (int)sizeof junk; assert(write(fd, junk, n) == n); bytes -= n; }
    sim_close(fd);
}
static bool i_exists(const char *p) { int fd = open(p, O_RDONLY); if (fd < 0) return false; sim_close(fd); return true; }
static void i_bootlogo_after_boot(void) {
    lv_timer_create(bootlogo_tick, 10, NULL);
    for (int i = 0; i < 40; i++) frame(20);
}
static void i_splash_gone(void) { splash_fade_out(); if (splash_gif.play) splash_gif_done(); /* a GIF: as a tap would */ for (int i = 0; i < 125; i++) frame(20); assert(!splash); }
static bool i_stamp_has(const char *s) {
    char b[600] = ""; int fd = open(BOOTLOGO_STAMP, O_RDONLY); if (fd < 0) return false;
    ssize_t n = read(fd, b, sizeof b - 1); sim_close(fd); if (n > 0) b[n] = 0; return strstr(b, s) != NULL;
}
#define I_LOGO FAKE_CARD "/Bootlogo"
#define I_PICS FAKE_CARD "/" PIC_SHARED
/* Start picture > Show my picture sooner: a switch, and it says what is so */
/* a tap on one of the small ones, by its place; the large page opens on it */
static void i_cell(int i) { assert(blg.page == pages[npages - 1] && i < blg.n); lv_obj_send_event(blg.cell[i].box, LV_EVENT_CLICKED, NULL); frame(300); assert(blp.page == pages[npages - 1] && blp.at == i); }
static void i_opened(void) { for (int k = 0; k < 60 && blp.state == BLP_OPENING; k++) frame(30); }
static void i_small_all(void) { for (int k = 0; k < 600; k++) { int left = 0; for (int i = blp.lo; i < blg.n; i++) left += blg.cell[i].state == BLG_NEED && blg_near(i); if (!left && blg.job < 0) return; frame(30); } assert(0); }
static void i_done(void) { lv_obj_t *b = find_label(blp.foot, "Done"); while (b && !lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE)) b = lv_obj_get_parent(b); assert(b); lv_obj_send_event(b, LV_EVENT_CLICKED, NULL); }
static int i_ticked(void) { int at = -1; for (int i = blp.lo; i < blg.n; i++) if (!lv_obj_has_flag(blg.cell[i].tick, LV_OBJ_FLAG_HIDDEN)) { assert(at < 0); at = i; } return at; }
static bool i_early_checked(void) { return blg.early_sw && lv_obj_has_state(blg.early_sw, LV_STATE_CHECKED); }
static void i_early_tap(void) { lv_obj_send_event(lv_obj_get_parent(blg.early_sw), LV_EVENT_CLICKED, NULL); frame(400); }
static void i_early_sheet_tap(const char *label) {
    lv_obj_t *r = find_label(acts, label); assert(r);
    while (r && !lv_obj_has_flag(r, LV_OBJ_FLAG_CLICKABLE)) r = lv_obj_get_parent(r);
    assert(r); lv_obj_send_event(r, LV_EVENT_CLICKED, NULL); frame(400);
}
static const char *ot_lib(void);         /* batch_ota.inc */
/* the switch's words in every language, at the usual and the largest text: inside their row, clear of the switch, and
 * the words after a tap inside their pill. The page is open, on a picture, with the new boot menu running */
static int i_add_cut;
static void i_early_words_tests(void) {
    int step0 = sl_text_step, size0 = global_settings.sloppy_text_size, lang0 = global_settings.sloppy_language;
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    frame(5000);
    for (int big = 0; big < 2; big++) for (int lang = 0; lang <= SL_LANG_LAST; lang++) {
        global_settings.sloppy_language = lang; sl_text_step = global_settings.sloppy_text_size = big ? 3 : size0;
        appearance_reload((void *)2); frame(700); while (npages > 1) { page_pop(); frame(400); }
        bootlogo_page(); frame(400);
        lv_obj_t *row = lv_obj_get_parent(blg.early_sw), *name = lv_obj_get_child(row, 0), *line = lv_obj_get_child(row, 1);
        lv_area_t ra, na, la, sa;
        lv_obj_get_coords(row, &ra); lv_obj_get_coords(name, &na); lv_obj_get_coords(line, &la); lv_obj_get_coords(blg.early_sw, &sa);
        if (!(na.y1 >= ra.y1 && na.y2 < la.y1 && la.y2 <= ra.y2 &&
              (sl_ui_rtl() ? sa.x2 < na.x1 && sa.x2 < la.x1 : sa.x1 > na.x2 && sa.x1 > la.x2)))
            { printf("Show my picture sooner, language %d, text %d: the words do not fit\n", lang, sl_text_step); assert(0); }
        if (lang) assert(strcmp(lv_label_get_text(name), "Show my picture sooner"));
        {   /* the tick stands on its picture, whichever way the language runs; the row that adds pictures says all of it */
            int at = i_ticked(); lv_area_t ca, ta; assert(at >= 0);
            lv_obj_get_coords(blg.cell[at].box, &ca); lv_obj_get_coords(blg.cell[at].tick, &ta);
            if (ta.x1 < ca.x1 || ta.x2 > ca.x2 || ta.y1 < ca.y1 || ta.y2 > ca.y2) { printf("start picture, language %d: the tick is off its picture\n", lang); assert(0); }
            /* Arabic is drawn from joined letters: looked at in its picture instead */
            if (lang != 5 && !find_label(pages[npages - 1], sl_tr("Add your own pictures"))) { printf("start picture, language %d, text %d: \"%s\" is cut off\n", lang, sl_text_step, sl_tr("Add your own pictures")); i_add_cut++; } }
        au_check("start picture, its switch"); assert(!au_screen_findings);
        char f[64]; snprintf(f, sizeof f, "sooner-%02d-%s.ppm", lang, big ? "largest" : "usual");
        if (!big && !lang) shot_now("sooner-on.ppm");
        i_early_tap(); assert(!i_early_checked()); shot_now(f);
        au_check("start picture, its switch turned off"); assert(!au_screen_findings);
        i_early_tap(); assert(i_early_checked());
        /* the page to its end, what its row opens, and the large one */
        frame(5000); i_small_all(); lv_obj_scroll_to_y(lv_obj_get_parent(blg.grid), LV_COORD_MAX, LV_ANIM_OFF); frame(300);
        snprintf(f, sizeof f, "grid-end-%02d-%s.ppm", lang, big ? "largest" : "usual"); shot_now(f);
        au_check("start picture, its end"); assert(!au_screen_findings);
        blg_help_cb(NULL); frame(400); snprintf(f, sizeof f, "grid-help-%02d-%s.ppm", lang, big ? "largest" : "usual"); shot_now(f);
        au_check("start picture, your own"); assert(!au_screen_findings); page_pop(); frame(400);
        i_cell(1); i_opened(); snprintf(f, sizeof f, "large-%02d-%s.ppm", lang, big ? "largest" : "usual"); shot_now(f);
        {   lv_area_t fa; lv_obj_update_layout(blp.page); lv_obj_get_coords(blp.foot, &fa); assert(fa.y2 < H && lv_obj_get_scroll_bottom(lv_obj_get_parent(blp.foot)) <= 110); }
        au_check("start picture, large"); assert(!au_screen_findings); page_pop(); frame(400);
        page_pop(); for (int k = 0; k < 40; k++) frame(30);
        frame(5000);
    }
    assert(!i_add_cut);
    global_settings.sloppy_language = lang0; sl_text_step = step0; global_settings.sloppy_text_size = size0;
    appearance_reload((void *)2); frame(700); while (npages > 1) { page_pop(); frame(400); }
    bootlogo_page(); frame(300);
    printf("PASS: Show my picture sooner: its words fit in every language, at the usual and the largest text\n");
    /* every theme, and their tiles homes: all of them small, one large, both for the start and for turning off */
    int th0 = global_settings.sloppy_theme, hs0 = global_settings.sloppy_home_style, looks = (int)(sizeof au_looks / sizeof au_looks[0]);
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    mkdir(FAKE_CARD "/Offlogo"); i_put(FAKE_CARD "/Offlogo/Good night.jpg", 900); i_put(I_LOGO "/broken.jpg", 700); i_put(I_LOGO "/A very long name of a picture from the summer of 2026.jpg", 700);
    for (int look = 0; look < looks; look++) {
        au_apply(look, look % 4, look % 3 == 2 ? 4 : 0);
        for (int off = 0; off < 2; off++) {
            logo_page(off); frame(400); i_small_all(); frame(300);
            char f[80], n[48]; snprintf(n, sizeof n, "%s, %s", off ? "turn-off screen" : "start picture", au_looks[look].name);
            snprintf(f, sizeof f, "look-%02d-%s-grid.ppm", look, off ? "off" : "start"); shot_now(f);
            au_check(n); assert(!au_screen_findings);
            i_cell(1); i_opened(); frame(300); snprintf(f, sizeof f, "look-%02d-%s-large.ppm", look, off ? "off" : "start"); shot_now(f);
            au_check(n); assert(!au_screen_findings);
            page_pop(); frame(400); page_pop(); for (int k = 0; k < 40; k++) frame(30);
        }
    }
    remove(FAKE_CARD "/Offlogo/Good night.jpg"); rmdir(FAKE_CARD "/Offlogo"); remove(I_LOGO "/broken.jpg"); remove(I_LOGO "/A very long name of a picture from the summer of 2026.jpg");
    global_settings.sloppy_theme = th0; global_settings.sloppy_home_style = hs0; global_settings.sloppy_language = lang0; sl_text_step = step0; global_settings.sloppy_text_size = size0;
    appearance_reload((void *)2); frame(700); while (npages > 1) { page_pop(); frame(400); }
    bootlogo_page(); frame(300);
    printf("PASS: Start picture and Turn-off screen in %d looks: nothing cut off, covered or hard to read\n", looks);
}
/* The copy inside the player, with the boot menu that shows it as the screen lights: there while the switch is on
 * and a picture is chosen, and that picture; the page says what each boot menu does */
static char i_first_dir[300];
static void i_first_wait(void) { for (int k = 0; k < 400 && (start_copy_going || start_copy_due); k++) { frame(100); start_copy_tick(NULL); usleep(2000); } assert(!start_copy_going && !start_copy_due); }
static bool i_first_is(int *w, int *h) {
    static unsigned char b[SP_HEAD + SP_W * SP_H * 2 + 1], c[SP_HEAD + SP_W * SP_H * 2 + 1];
    struct sp_head hd; char p[400], stamp[600] = "";
    snprintf(p, sizeof p, "%s/" SP_FILE, i_first_dir);
    ssize_t n = sp_read_all(p, b, sizeof b);
    if (n < 0) return false;
    assert(sp_whole(b, (size_t)n, &hd));
    int cw = 0, ch = 0; uint16_t *px = bootlogo_read(BOOTLOGO_CACHE, &cw, &ch); assert(px && cw == hd.w && ch == hd.h);
    memcpy(c, px, (size_t)cw * ch * 2); free(px);
    int fd = open(BOOTLOGO_STAMP, O_RDONLY); assert(fd >= 0); ssize_t k = read(fd, stamp, sizeof stamp - 1); sim_close(fd); stamp[k > 0 ? k : 0] = 0;
    assert(!memcmp(b + SP_HEAD, c, (size_t)cw * ch * 2) && hd.src == sp_source(stamp));
    *w = cw; *h = ch;
    return true;
}
static int i_first_at(const char *name) { for (int k = 1; k <= blp.n; k++) if (!strcmp(blp.names[k - 1], name)) return k; assert(!"in the folder"); return 0; }
static void i_first_tests(void) {
    int w = 0, h = 0;
    {   /* red, then blue, a tenth of a second each */
        static const unsigned char two[] = { 'G','I','F','8','9','a', 1,0,1,0, 0x80,0,0, 0xff,0,0, 0,0,0xff,
            0x21,0xf9,4,0,10,0,0,0, 0x2c,0,0,0,0,1,0,1,0,0, 2,2,0x44,1,0, 0x21,0xf9,4,0,10,0,0,0, 0x2c,0,0,0,0,1,0,1,0,0, 2,2,0x4c,1,0, 0x3b };
        int gf = open(I_LOGO "/two.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(gf >= 0 && write(gf, two, sizeof two) == (ssize_t)sizeof two); sim_close(gf);
        /* the test's card is in memory, and the copy is made by the C library's own files: there too */
        char real[400]; snprintf(real, sizeof real, "%s-card" FAKE_CARD "/Bootlogo", i_first_dir); char c[500]; snprintf(c, sizeof c, "mkdir -p '%s'", real); assert(!system(c));
        assert(sp_put(real, "two.gif", two, sizeof two, NULL, 0)); }
    static char card[400]; snprintf(card, sizeof card, "%s-card", i_first_dir);
    int zz;
    page_pop(); for (int k = 0; k < 40; k++) frame(30);   /* the page again: it lists what is there now */
    bootlogo_page(); frame(300); zz = i_first_at("zz.jpg"); i_first_wait();
    i_cell(zz); i_opened(); i_done(); i_first_wait(); assert(i_first_is(&w, &h) && w > 0);
    i_early_tap(); assert(!i_early_checked()); i_first_wait(); assert(!i_first_is(&w, &h));      /* off: gone */
    i_early_tap(); assert(i_early_checked()); i_first_wait(); assert(i_first_is(&w, &h));        /* on: back */
    early_file(false); i_first_wait(); assert(!i_first_is(&w, &h)); early_file(true); i_first_wait(); assert(i_first_is(&w, &h));   /* a theme turns it off, and on */
    i_cell(0); i_opened(); i_done(); i_first_wait(); assert(!i_first_is(&w, &h));                  /* the poster: none */
    i_cell(zz); i_opened(); i_done(); i_first_wait(); assert(i_first_is(&w, &h));
    /* a GIF: its first frame and the whole of it, byte for byte; another picture, and only that */
    {   int gi = i_first_at("two.gif"); start_copy_card = card;
        i_cell(gi); i_opened(); i_done(); i_first_wait(); assert(i_first_is(&w, &h) && w == 1 && h == 1);
        static unsigned char g[4096], c[4096]; struct sp_head hd; char p[400];
        snprintf(p, sizeof p, "%s/" SP_GIF, i_first_dir); ssize_t n = sp_read_all(p, g, sizeof g);
        char src[600]; snprintf(src, sizeof src, "%s" I_LOGO "/two.gif", card); ssize_t m = sp_read_all(src, c, sizeof c); assert(m > 13);
        assert(n > SP_HEAD && sp_head_read(g, &hd) && hd.gif && hd.w == 1 && n == SP_HEAD + m && !memcmp(g + SP_HEAD, c, (size_t)m) && hd.px_crc == sp_crc(0, c, (size_t)m) && sp_copy_is(i_first_dir, hd.src));
        start_copy_now(); assert(!start_copy_going);                       /* the next start: nothing to do */
        i_cell(zz); i_opened(); i_done(); i_first_wait(); assert(i_first_is(&w, &h) && w > 1 && sp_read_all(p, g, sizeof g) < 0); }
    /* chosen and turned off at once: the copy is done before the power goes; one that never ends holds nothing up for long */
    {   i_cell(0); i_opened(); i_done(); i_first_wait(); assert(!i_first_is(&w, &h));
        i_cell(zz); i_opened(); i_done(); bool ran = sl_power_running; sl_power_running = true; assert(sloppy_shutdown_screen(0)); sl_power_running = ran; assert(!start_copy_going && !start_copy_due && i_first_is(&w, &h) && w > 1); bye_cancel();
        start_copy_going = true; uint32_t t0 = sl_ms(); start_copy_finish(300); t0 = sl_ms() - t0; assert(t0 >= 300 && t0 < 2500); start_copy_going = false; }   /* sleep(1) is a whole second here, a tick on the player */
    /* chosen in other ways than on this page: the copy is the new one all the same, and the old GIF is gone */
    {   char p[400]; snprintf(p, sizeof p, "%s/" SP_GIF, i_first_dir);
        uint32_t src = 0; struct sp_head hd; unsigned char b[SP_HEAD]; char f[400]; snprintf(f, sizeof f, "%s/" SP_FILE, i_first_dir);
#define I_SRC() (sp_read_all(f, b, sizeof b) == SP_HEAD && sp_head_read(b, &hd) ? hd.src : 0)
#define I_AGAIN(what) do { for (int k = 0; k < 400 && (logo_again_due || !bootlogo_settled || start_copy_due || start_copy_going); k++) { frame(100); start_copy_tick(NULL); usleep(2000); } \
        assert(!logo_again_due && bootlogo_settled && !start_copy_going); uint32_t now = I_SRC(); if (now == src) { printf("%s: the copy is still the old one\n", what); assert(0); } src = now; } while (0)
        int gi = i_first_at("two.gif"); i_cell(gi); i_opened(); i_done(); i_first_wait(); src = I_SRC(); assert(src && !access(p, F_OK));
        strcpy((char *)global_settings.sloppy_bootlogo, "zz.jpg"); logo_again(); I_AGAIN("a theme"); assert(i_first_is(&w, &h) && w > 1 && access(p, F_OK));
        strcpy((char *)global_settings.sloppy_bootlogo, "two.gif"); start_copy_tick(NULL); I_AGAIN("the setting alone"); assert(i_first_is(&w, &h) && w == 1 && !access(p, F_OK));
        strcpy((char *)global_settings.sloppy_bootlogo, "zz.jpg"); start_copy_tick(NULL); I_AGAIN("and back"); assert(i_first_is(&w, &h) && access(p, F_OK));
        i_put(I_LOGO "/zz.jpg", 640); start_picture_usb_release(); start_picture_usb_back(); I_AGAIN("another file of the same name, put there by a computer"); assert(i_first_is(&w, &h));
        rename(I_LOGO "/zz.jpg", I_LOGO "/zz-away.jpg"); logo_file_changed(I_LOGO "/zz.jpg"); I_AGAIN("moved away in Files"); i_first_is(&w, &h);
        rename(I_LOGO "/zz-away.jpg", I_LOGO "/zz.jpg"); logo_file_changed("/Music/song.mp3"); assert(!logo_again_due); logo_file_changed(I_LOGO "/zz.jpg"); I_AGAIN("and put back"); assert(i_first_is(&w, &h)); }
    /* the light: once it has stayed where it is, not on the way there */
    {   char p[400], b[8]; int was = global_settings.brightness; snprintf(p, sizeof p, "%s/" SP_LIGHT, i_first_dir);
        for (int k = 0; k < 3; k++) { start_copy_tick(NULL); usleep(20000); }
        global_settings.brightness = 41; start_copy_tick(NULL); usleep(20000);
        ssize_t n = sp_read_all(p, (unsigned char *)b, sizeof b); assert(n > 0 && sp_light_read(b, (size_t)n) == LV_CLAMP(1, was, SP_LIGHT_MAX));
        global_settings.brightness = 23; start_copy_tick(NULL); start_copy_tick(NULL); usleep(20000); for (int k = 0; k < 50 && start_copy_going; k++) usleep(2000);
        n = sp_read_all(p, (unsigned char *)b, sizeof b); assert(n > 0 && sp_light_read(b, (size_t)n) == 23);
        global_settings.brightness = was; test_real_remove(p); }
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    remove(I_LOGO "/two.gif"); start_copy_card = "";
    {   char c[500]; snprintf(c, sizeof c, "rm -r '%s'", card); assert(!system(c)); }
    printf("PASS: the picture as the screen lights: kept inside the player while the switch is on, always the one chosen, a GIF whole; gone with the switch or the poster\n");
}
static void i_early_tests(void) {
    struct sl_ota_status s0, s;
    sl_ota_crypto_lib = ot_lib();        /* the check below loads it, once for the whole run: the Mac's, or no update could be checked after */
    int lvl = test_level, fw = 0, fh = 0;
    const char *tmp = getenv("TMPDIR"), *dir0 = start_copy_dir, *tool0 = start_copy_tool;
    static char tool[340];
    snprintf(i_first_dir, sizeof i_first_dir, "%s/start-first-%d", tmp ? tmp : "/tmp", (int)getpid());
    snprintf(tool, sizeof tool, "%s-tool", i_first_dir);
    start_copy_dir = i_first_dir; start_copy_tool = tool;      /* no such program yet: the boot menu running is an older one */
    sl_ota_status(&s0); s = s0;
    remove(BOOTPIC_OFF);
    test_level = 80;
    /* the boot menu running does not show pictures, the new one is on the card: off, and what it takes is said */
    /* neither the boot menu running nor the card's can: no switch at all, whatever else the card's is for */
    s.bm_picture = false; s.bm_brings_picture = false;
    for (int k = 0; k < 2; k++) {
        s.bm = k ? SL_OTA_BM_DUE : SL_OTA_BM_NONE; sl_ota_test_force(&s);
        bootlogo_page(); frame(300); assert(!blp_in_use(0) && blg.early && lv_obj_has_flag(blg.early, LV_OBJ_FLAG_HIDDEN));
        start_copy_now(); assert(start_copy_due && !start_copy_going);      /* and nothing is kept for one */
        page_pop(); for (int j = 0; j < 40; j++) frame(30); }
    s.bm = SL_OTA_BM_DUE; s.bm_brings_picture = true; sl_ota_test_force(&s);
    bootlogo_page(); frame(300);
    lv_obj_t *pg = pages[npages - 1];
    assert(blg.early && !lv_obj_has_flag(blg.early, LV_OBJ_FLAG_HIDDEN) && !i_early_checked() && has_text(pg, "Show my picture sooner") && has_text(pg, "Needs the new boot menu"));
    /* choosing a picture asks nothing */
    i_cell(0); i_done(); frame(400); assert(!blp.page && i_ticked() == 0);
    assert(!acts_open_now && lv_obj_has_flag(blg.early, LV_OBJ_FLAG_HIDDEN));   /* the poster: nothing to show earlier */
    int zz = 0; for (int k = 1; k <= blp.n; k++) if (!strcmp(blp.names[k - 1], "zz.jpg")) zz = k;
    assert(zz); i_cell(zz); i_opened(); i_done(); frame(400); assert(!blp.page && i_ticked() == zz);
    assert(!acts_open_now && !lv_obj_has_flag(blg.early, LV_OBJ_FLAG_HIDDEN));
    i_first_wait(); assert(i_first_is(&fw, &fh));   /* ready for the first start after the install */
    /* turned on: asked first, and off until it is so; Not now, and a tap beside the sheet, leave it off */
    i_early_tap();
    assert(acts_open_now && !i_early_checked() && has_text(acts, "Keep the card in and don't turn it off."));
    i_early_sheet_tap("Not now"); assert(!acts_open_now && !i_early_checked() && !up_leaving && !up_bm_cover);
    i_early_tap(); assert(acts_open_now);
    lv_obj_send_event(acts_scrim, LV_EVENT_CLICKED, NULL); frame(400); assert(!acts_open_now && !i_early_checked() && !up_leaving);
    /* under half a battery it says so and asks nothing */
    test_level = SL_OTA_BM_BATTERY - 1; i_early_tap();
    assert(!acts_open_now && !i_early_checked() && !up_leaving && has_text(lv_layer_top(), "Charge to 50% first."));
    test_level = 80; frame(5000);
    /* yes: the whole screen says to leave it be; the check fails here (no HiBy tool), and it is all as it was, with a word */
    i_early_tap(); i_early_sheet_tap("Install and restart");
    assert(up_leaving && up_bm_cover && has_text(up_bm_cover, "don't turn the player off") && lv_obj_get_width(up_bm_cover) == W && lv_obj_get_height(up_bm_cover) == H);
    {   /* its words can be read in this theme: far from the screen's own colour */
        lv_color_t bg = lv_obj_get_style_bg_color(up_bm_cover, 0);
        for (uint32_t i = 0; i < lv_obj_get_child_count(up_bm_cover); i++) {
            lv_color_t tc = lv_obj_get_style_text_color(lv_obj_get_child(up_bm_cover, (int32_t)i), 0);
            assert(LV_ABS((int)lv_color_luminance(tc) - (int)lv_color_luminance(bg)) > 120); } }
    for (int k = 0; k < 20 && up_leaving; k++) frame(100);
    assert(!up_leaving && !up_restarting && !up_bm_cover && !i_early_checked());
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    /* an install that did not take: off, and it says so; nothing on the card to install: said, not asked */
    s.bm = SL_OTA_BM_FAILED; sl_ota_test_force(&s);
    bootlogo_page(); frame(300); assert(!i_early_checked() && has_text(pages[npages - 1], "The player still has the old one."));
    s.bm = SL_OTA_BM_NONE; sl_ota_test_force(&s);
    i_early_tap(); assert(!acts_open_now && !i_early_checked() && has_text(lv_layer_top(), "Install the update again."));
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    frame(5000);
    /* the boot menu that shows pictures is running: on, and off and on again at once, nothing asked */
    s.bm_picture = true; s.bm_brings_picture = true; s.bm = SL_OTA_BM_DUE; sl_ota_test_force(&s);
    bootlogo_page(); frame(300);         /* one that shows it, but only after the logo: the card's is still to be installed */
    assert(!i_early_checked() && has_text(pages[npages - 1], "Needs the new boot menu"));
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    test_real_touch(tool); s.bm_brings_picture = false; s.bm = SL_OTA_BM_NONE; sl_ota_test_force(&s);
    bootlogo_page(); frame(300);
    assert(i_early_checked() && has_text(pages[npages - 1], "There as soon as the screen lights up"));
    i_early_tap(); assert(!i_early_checked() && i_exists(BOOTPIC_OFF) && !acts_open_now && !up_leaving && has_text(lv_layer_top(), "You'll see this at the next restart"));
    shot_now("sooner-turned-off.ppm");
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    bootlogo_page(); frame(300); assert(!i_early_checked());              /* kept */
    i_early_tap(); assert(i_early_checked() && !i_exists(BOOTPIC_OFF) && has_text(lv_layer_top(), "You'll see this at the next restart"));
    i_early_words_tests();
    page_pop(); for (int k = 0; k < 40; k++) frame(30);
    i_first_tests();
    sp_copy_remove(i_first_dir); test_real_remove(i_first_dir); test_real_remove(tool);
    start_copy_dir = dir0; start_copy_tool = tool0; start_copy_due = false;
    for (int k = 0; k < 10; k++) (void)sl_wall_poll();
    test_level = lvl; sl_ota_test_force(&s0);
    global_settings.sloppy_bootlogo[0] = 0;
    printf("PASS: Show my picture sooner: a switch that says what is so; choosing a picture asks nothing; without the new boot menu it asks before it installs and stays off on Not now, under half a battery, with nothing to install or a failed check; with it, on and off at once\n");
}
static void sg_tests(void);               /* batch_startgifs.inc */
static void i_bootlogo_tests(void) {
    bootlogo_root = FAKE_CARD;
    remove(I_LOGO "/My logo.png"); remove(I_LOGO "/._My logo.png"); remove(I_LOGO "/zz.jpg"); remove(I_LOGO "/notes.txt");
    remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP);
    /* none: the logo poster, and its send-off over home: shine, the pistol fires, smoke; home takes taps under it */
    splash_build(); frame(0);
    assert(!bootlogo_px && splash_word && lv_image_get_src(splash_word) == &splash_art_dsc);
    splash_fade_out();
    for (int i = 0; i < 22; i++) frame(20);
    shot_now("boot-sendoff-shine.ppm");
    for (int i = 0; i < 40; i++) frame(20);
    assert(splash && show_gun && !lv_obj_has_flag(show_gun, LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(show_flash, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(splash, LV_OBJ_FLAG_CLICKABLE));
    shot_now("boot-sendoff-bang.ppm");
    for (int i = 0; i < 13; i++) frame(20);
    shot_now("boot-sendoff-smoke.ppm");
    for (int i = 0; i < 60; i++) frame(20);
    assert(!splash && !show_timer);
    printf("PASS: boot: the poster's send-off over home (shine, the pistol fires, smoke), gone by 2.3 s, home takes taps under it\n");
    /* a picture: fitted after the boot, the first by name (a Mac's ._ shadow and other files passed by) */
    mkdir(I_LOGO);
    i_put(I_LOGO "/zz.jpg", 2000); i_put(I_LOGO "/My logo.png", 3000); i_put(I_LOGO "/._My logo.png", 400); i_put(I_LOGO "/notes.txt", 10);
    splash_build(); frame(0);
    assert(!bootlogo_px && lv_image_get_src(splash_word) == &splash_art_dsc);   /* not fitted yet: the poster this time */
    i_splash_gone();
    remove(BOOTPOSTER);
    i_bootlogo_after_boot();
    {   /* the poster is kept on the card as a fitted picture, for the boot menu to show before GabagoolOS runs; once */
        int w = 0, h = 0; uint16_t *c = bootlogo_read(BOOTPOSTER, &w, &h);
        assert(c && w == W && h == H && !memcmp(c, splash_art, sizeof splash_art) && lbf_log_has("boot logo: the poster kept on the card for the boot menu"));
        free(c); }
    assert(!strcmp(test_wall_in, I_LOGO "/My logo.png") && i_exists(BOOTLOGO_CACHE) && i_stamp_has(I_LOGO "/My logo.png 3000 "));
    /* the next start: the picture, in the middle, nothing decoded */
    splash_build(); frame(0);
    assert(bootlogo_px && lv_image_get_src(splash_word) == &bootlogo_dsc && bootlogo_dsc.header.w == 300 && bootlogo_dsc.header.h == 150);
    {   lv_area_t a; lv_obj_update_layout(splash_word); lv_obj_get_coords(splash_word, &a);
        assert(a.x1 == (W - 300) / 2 && a.y1 == (H - 150) / 2);
        /* smaller than the screen both ways: enlarged to its width, its shape kept (300 wide: 1.6 times) */
        assert(lv_image_get_scale(splash_word) == 256 * W / 300 && bootlogo_zoom(300, 150) == 409 && bootlogo_zoom(W, H) == 256 && bootlogo_zoom(240, 400) == 512 &&
               bootlogo_zoom(100, 700) == 256 * H / 700 && bootlogo_zoom(W, 100) == 256 && bootlogo_zoom(350, 252) == 256 * W / 350); }
    i_splash_gone();
    assert(!bootlogo_px);                /* let go with the splash */
    /* the same picture: nothing to make */
    test_wall_in[0] = 0; i_bootlogo_after_boot(); assert(!test_wall_in[0]);
    /* changed (another size): made again, the stamp says which */
    i_put(I_LOGO "/My logo.png", 5000);
    splash_build(); frame(0); assert(!bootlogo_px); i_splash_gone();   /* not this one any more */
    i_bootlogo_after_boot();
    assert(!strcmp(test_wall_in, I_LOGO "/My logo.png") && i_stamp_has(I_LOGO "/My logo.png 5000 "));
    {   /* the one chosen in Settings, by its name; one that is gone: the first again; the built-in
         * poster chosen: no picture, whatever the folder holds; a GIF: its first frame as it is, read
         * here; a GIF larger than the screen is not used and says so */
        char path[MAX_PATH], stamp[MAX_PATH + 64];
        strlcpy((char *)global_settings.sloppy_bootlogo, "zz.jpg", sizeof global_settings.sloppy_bootlogo);
        assert(bootlogo_source(path, sizeof path, stamp, sizeof stamp) && !strcmp(path, I_LOGO "/zz.jpg"));
        i_bootlogo_after_boot();
        assert(!strcmp(test_wall_in, I_LOGO "/zz.jpg") && i_stamp_has(I_LOGO "/zz.jpg 2000 "));
        strlcpy((char *)global_settings.sloppy_bootlogo, "gone.png", sizeof global_settings.sloppy_bootlogo);
        assert(bootlogo_source(path, sizeof path, stamp, sizeof stamp) && !strcmp(path, I_LOGO "/My logo.png"));
        strlcpy((char *)global_settings.sloppy_bootlogo, "notes.txt", sizeof global_settings.sloppy_bootlogo);   /* not a picture: never it */
        assert(bootlogo_source(path, sizeof path, stamp, sizeof stamp) && !strcmp(path, I_LOGO "/My logo.png"));
        strlcpy((char *)global_settings.sloppy_bootlogo, "*", sizeof global_settings.sloppy_bootlogo);
        assert(!bootlogo_source(path, sizeof path, stamp, sizeof stamp) && !strcmp(set_v_bootlogo(), "Built-in"));
        i_bootlogo_after_boot();
        assert(!i_exists(BOOTLOGO_CACHE) && !i_exists(BOOTLOGO_STAMP));
        splash_build(); frame(0); assert(!bootlogo_px && lv_image_get_src(splash_word) == &splash_art_dsc); i_splash_gone();
        /* a one-pixel red GIF */
        static const unsigned char gif1[] = { 'G','I','F','8','9','a', 1,0, 1,0, 0x80,0,0, 0xff,0,0, 0,0,0, 0x2c, 0,0, 0,0, 1,0, 1,0, 0, 2, 2, 0x44, 1, 0, 0x3b };
        int fd = open(I_LOGO "/anim.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, gif1, sizeof gif1) == (ssize_t)sizeof gif1); sim_close(fd);
        strlcpy((char *)global_settings.sloppy_bootlogo, "anim.gif", sizeof global_settings.sloppy_bootlogo);
        test_wall_in[0] = 0; bootlogo_last = 0;
        i_bootlogo_after_boot();
        assert(!test_wall_in[0] && bootlogo_last == 1 && i_exists(BOOTLOGO_CACHE) && i_stamp_has(I_LOGO "/anim.gif "));   /* not the picture worker's */
        splash_build(); frame(0);
        assert(bootlogo_px && lv_image_get_src(splash_word) == &bootlogo_dsc && bootlogo_dsc.header.w == 1 && bootlogo_dsc.header.h == 1 && bootlogo_px[0] == 0xf800);
        i_splash_gone();
        unsigned char big[sizeof gif1]; memcpy(big, gif1, sizeof big); big[6] = (unsigned char)((W + 1) & 255); big[7] = (unsigned char)((W + 1) >> 8);
        fd = open(I_LOGO "/anim.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, big, sizeof big) == (ssize_t)sizeof big && write(fd, "x", 1) == 1); sim_close(fd);
        i_bootlogo_after_boot();
        assert(bootlogo_last == -2 && !i_exists(BOOTLOGO_STAMP) && lbf_log_has("is larger than the screen"));
        fd = open(I_LOGO "/anim.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, "GIF89a not one", 14) == 14); sim_close(fd);
        i_bootlogo_after_boot();
        assert(bootlogo_last == -1 && !i_exists(BOOTLOGO_STAMP));
        remove(I_LOGO "/anim.gif");
        global_settings.sloppy_bootlogo[0] = 0; bootlogo_last = 0;
        i_bootlogo_after_boot();                 /* back to the first by name, as before */
        assert(!strcmp(test_wall_in, I_LOGO "/My logo.png") && i_stamp_has(I_LOGO "/My logo.png 5000 "));
        printf("PASS: start picture: the one chosen by name, the first when it is gone, the poster when that is chosen; a GIF's first frame, and one too large or damaged refused\n");
    }
    /* Customization > Start picture: all of them, small, the poster first, then every picture in the folder by
     * name (a text file and a Mac's shadow are not pictures), a tick on the one in use; a tap opens it large */
    assert(!strcmp(set_v_bootlogo(), "Your picture"));
    {
        /* a GIF of two frames, red then black, a tenth of a second each; one too large; a picture that can't be read */
        static const unsigned char gif2[] = { 'G','I','F','8','9','a', 1,0, 1,0, 0x80,0,0, 0xff,0,0, 0,0,0,
            0x21,0xf9,4, 0,10,0,0, 0,  0x2c, 0,0, 0,0, 1,0, 1,0, 0, 2, 2, 0x44, 1, 0,
            0x21,0xf9,4, 0,10,0,0, 0,  0x2c, 0,0, 0,0, 1,0, 1,0, 0, 2, 2, 0x4c, 1, 0, 0x3b };
        int fd = open(I_LOGO "/anim.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, gif2, sizeof gif2) == (ssize_t)sizeof gif2); sim_close(fd);
        unsigned char big[sizeof gif2]; memcpy(big, gif2, sizeof big); big[8] = (unsigned char)((H + 1) & 255); big[9] = (unsigned char)((H + 1) >> 8);
        fd = open(I_LOGO "/huge.gif", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, big, sizeof big) == (ssize_t)sizeof big); sim_close(fd);
        i_put(I_LOGO "/broken.jpg", 700);
        int np0 = npages;
        strlcpy((char *)global_settings.sloppy_bootlogo, "My logo.png", sizeof global_settings.sloppy_bootlogo);   /* the one in use, by name now that others come before it */
        bootlogo_page(); frame(300);
        lv_obj_t *pg = pages[npages - 1];
        assert(blp.n == 5 && !strcmp(blp.names[0], "anim.gif") && !strcmp(blp.names[1], "broken.jpg") && !strcmp(blp.names[2], "huge.gif") &&
               !strcmp(blp.names[3], "My logo.png") && !strcmp(blp.names[4], "zz.jpg"));
        assert(blg.n == 6 && i_ticked() == 4 && has_text(pg, "GabagoolOS") && has_text(pg, "My logo") && !has_text(pg, "My logo.png"));
        i_small_all();
        {   /* every one made once and kept; the damaged and the too large ones say so and are not tried again meanwhile */
            static const int want[] = { BLG_READY, BLG_READY, BLG_BAD, BLG_BAD, BLG_READY, BLG_READY };
            for (int i = 0; i < 6; i++) { char f[MAX_PATH]; if (i) blg_file(i, f, sizeof f);
                assert(blg.cell[i].state == want[i] && lv_obj_has_flag(blg.cell[i].why, LV_OBJ_FLAG_HIDDEN) == (want[i] != BLG_BAD));
                assert(lv_image_get_src(blg.cell[i].img) == (want[i] == BLG_BAD ? &blg.blank_dsc : &blg.cell[i].dsc) && (!i || i_exists(f) == (want[i] == BLG_READY))); }
            int t0 = test_thumbs; frame(1000); assert(test_thumbs == t0 && sl_wall_idle());
            /* three to a row, inside the page, none over another */
            for (int i = 0; i < 6; i++) { lv_area_t a; lv_obj_get_coords(blg.cell[i].img, &a); assert(lv_area_get_width(&a) == BLG_W && a.x1 >= SL_GUTTER - 1 && a.x2 <= W - SL_GUTTER + 1);
                if (i % 3) { lv_area_t b; lv_obj_get_coords(blg.cell[i - 1].img, &b); assert(b.y1 == a.y1 && b.x2 < a.x1); } }
            /* a corner is the page's own colour, the middle of the poster is the poster's */
            assert(blg.cell[0].px[0] == lv_color_to_u16(lv_obj_get_style_bg_color(blg.page, 0)) || !SL_R_MD); }
        /* USB mode while one is being made: that one is finished first, no other is begun, and the rest come after */
        {   char f[MAX_PATH]; for (int i = 4; i < 6; i++) { blg_file(i, f, sizeof f); remove(f); blg.cell[i].state = BLG_NEED; }
            for (int k = 0; k < 50 && blg.job < 0; k++) frame(30); assert(blg.job == 4);
            start_picture_usb_release(); assert(blg.job < 0 && sl_wall_idle());
            int t1 = test_thumbs; frame(600); assert(test_thumbs == t1 && blg.cell[5].state == BLG_NEED);
            start_picture_usb_back(); i_small_all(); assert(blg.cell[4].state == BLG_READY && blg.cell[5].state == BLG_READY && test_thumbs == t1 + 1); }
        shot("start-picture-grid.ppm");
        blg_help_cb(NULL); frame(400);
        {   lv_obj_t *hp = pages[npages - 1];
            assert(has_text(hp, "JPG, PNG and BMP work, and GIF up to 480\xc2\xa0x\xc2\xa0" "800. Other files are not shown.") && has_text(hp, "A GIF plays when the player starts.") &&
                   has_text(hp, "Best is a picture exactly 480\xc2\xa0x\xc2\xa0" "800") && has_text(hp, "never installs anything")); }
        page_pop(); frame(400);
        i_cell(4); pg = pages[npages - 1];
        assert(has_text(pg, "My logo") && lv_obj_get_child_count(blp.dots) == 6);
        i_opened();
        assert(blp.state == BLP_SHOWN && blp.px && blp.dsc.header.w == 300 && lv_image_get_src(blp.img) == &blp.dsc && !strcmp(test_wall_in, I_LOGO "/My logo.png"));
        assert(find_label(pg, "Done") && lv_image_get_src(blp.side[1]) == &blg.cell[5].dsc && lv_image_get_src(blp.side[0]) == &blg.blank_dsc);
        {   /* the picture sits in its frame as a start draws it: in the middle, at the frame's scale */
            lv_area_t sc; lv_obj_update_layout(pg); lv_obj_get_coords(blp.screen, &sc);
            assert(lv_area_get_width(&sc) == BLP_W && lv_area_get_height(&sc) == BLP_H && lv_image_get_scale(blp.img) == bootlogo_zoom(300, 150) * BLP_W / W);   /* enlarged here as a start enlarges it */
            assert(sc.x1 >= 0 && sc.x2 < W && (sc.x1 + sc.x2) / 2 >= W / 2 - 2 && (sc.x1 + sc.x2) / 2 <= W / 2 + 2); }
        shot("start-picture-yours.ppm");
        /* a drag to the left: the next one */
        {   lv_area_t st; lv_obj_get_coords(blp.stage, &st); int cx = (st.x1 + st.x2) / 2, cy = (st.y1 + st.y2) / 2;
            touch_at(cx + 70, cy, true); touch_at(cx - 70, cy, true); touch_at(cx - 70, cy, false); frame(300); }
        assert(blp.at == 5 && has_text(pg, "zz"));
        {   /* however the thumb goes: the next one, one step only, and the page stays put; the picture follows it */
            static const struct { const char *n; int x0, y0, d[5][2], to; } T[] = {
                { "level", 70, 0, {{-20,0},{-60,0},{-100,0},{-140,0},{-140,0}}, 3 },
                { "slanting", 70, 0, {{-14,8},{-50,30},{-90,55},{-130,80},{-140,85}}, 3 },
                { "short flick", 20, 0, {{-12,0},{-24,0},{-34,0},{-36,0},{-36,0}}, 3 },
                { "back", -70, 0, {{20,0},{60,0},{100,0},{140,0},{140,0}}, 1 },
                { "from the one peeking", 190, 0, {{-20,0},{-60,0},{-100,0},{-140,0},{-140,0}}, 3 },
                { "on its name", 70, 230, {{-20,0},{-60,0},{-100,0},{-140,0},{-140,0}}, 3 },
                { "a slip", 20, 0, {{-4,0},{-12,0},{-16,0},{-16,0},{-16,0}}, 2 },
                { "down the page", 0, 100, {{0,-20},{-4,-60},{-6,-100},{-8,-130},{-8,-130}}, 2 },
            };
            for (unsigned t = 0; t < ARRAYLEN(T); t++) {
                blp_show(2); frame(500);
                lv_area_t st; lv_obj_get_coords(blp.stage, &st); int cx = (st.x1 + st.x2) / 2 + T[t].x0, cy = (st.y1 + st.y2) / 2 + T[t].y0;
                touch_at(cx, cy, true);
                for (int j = 0; j < 5; j++) touch_at(cx + T[t].d[j][0], cy + T[t].d[j][1], true);
                if (strcmp(T[t].n, "down the page")) assert(lv_obj_get_style_translate_x(blp.screen, 0) == T[t].d[4][0]);
                touch_at(cx + T[t].d[4][0], cy + T[t].d[4][1], false); frame(500);
                if (blp.at != T[t].to) printf("swipe, %s: at %d\n", T[t].n, blp.at);
                assert(blp.page == pages[npages - 1] && blp.at == T[t].to && lv_obj_get_style_translate_x(blp.screen, 0) == 0); }
            frame(800); blp_show(5); frame(300); }
        for (int k = 0; k < 60 && blp.state == BLP_OPENING; k++) frame(30);
        assert(blp.state == BLP_SHOWN && !strcmp(test_wall_in, I_LOGO "/zz.jpg") && i_exists(BLP_PREVIEW));
        /* going back without Done changes nothing; Done, tapped even before the picture has opened, makes it the start's
         * and goes back, where the tick is on it */
        page_pop(); for (int k = 0; k < 20; k++) frame(30);
        assert(!blp.page && blg.page == pages[npages - 1] && i_ticked() == 4 && !strcmp((const char *)global_settings.sloppy_bootlogo, "My logo.png"));
        i_cell(4); i_opened(); blp_step(1); assert(blp.state == BLP_OPENING && lv_image_get_src(blp.img) == &blg.cell[5].dsc);   /* its small one meanwhile */
        i_done(); assert(blp.want && blp.page); for (int k = 0; k < 60 && blp.page; k++) frame(30);
        assert(!blp.page && blg.page == pages[npages - 1] && i_ticked() == 5);
        assert(!strcmp((const char *)global_settings.sloppy_bootlogo, "zz.jpg") && i_exists(BOOTLOGO_CACHE) && !i_exists(BLP_PREVIEW) && i_stamp_has(I_LOGO "/zz.jpg 2000 "));
        /* Done on the one in use already: only back */
        i_cell(5); pg = pages[npages - 1]; i_opened(); i_done(); frame(500); assert(!blp.page && i_ticked() == 5);
        i_cell(5); pg = pages[npages - 1]; i_opened();
        /* a drag past the last goes nowhere; the one peeking on the left is tapped: back one */
        blp_step(1); assert(blp.at == 5);
        lv_obj_send_event(blp.side[0], LV_EVENT_CLICKED, NULL); frame(300); assert(blp.at == 4);
        assert(lv_obj_has_flag(blp.side[0], LV_OBJ_FLAG_HIDDEN) == false && !lv_obj_has_flag(blp.side[1], LV_OBJ_FLAG_HIDDEN));
        for (int k = 0; k < 60 && blp.state == BLP_OPENING; k++) frame(30);
        assert(blp.state == BLP_SHOWN && find_label(pg, "Done"));
        /* a GIF larger than the screen says so and offers nothing; a picture that can't be read the same */
        blp_step(-1); frame(100);
        assert(blp.at == 3 && blp.state == BLP_TOO_BIG && has_text(pg, "larger than the screen (480 x 800)") && !find_label(pg, "Done") && !blp.px && blp.gif_fd < 0);
        blp_step(-1); for (int k = 0; k < 60 && blp.state == BLP_OPENING; k++) frame(30);
        assert(blp.at == 2 && blp.state == BLP_UNREADABLE && has_text(pg, "Couldn't use it.") && !find_label(pg, "Done"));
        /* the GIF: shown at once, and it moves, round and round */
        blp_step(-1); frame(60);
        assert(blp.at == 1 && blp.state == BLP_SHOWN && blp.moving && blp.px && blp.dsc.header.w == 1);
        {   int red = 0, black = 0; for (int k = 0; k < 40; k++) { frame(40); if (blp.px[0] == 0xf800) red++; else if (blp.px[0] == 0) black++; else assert(0); }
            assert(red >= 5 && black >= 5 && blp.moving); }
        i_put(BLP_PREVIEW, 77);              /* the worker still at the one swiped away from: its file is not touched */
        assert(find_label(pg, "Done") && blp_use()); frame(200);
        assert(i_exists(BLP_PREVIEW) && !i_exists(BLP_GIF_FIT)); remove(BLP_PREVIEW);
        assert(!strcmp((const char *)global_settings.sloppy_bootlogo, "anim.gif") && i_stamp_has(I_LOGO "/anim.gif "));
        {   /* the note has the time a card keeps, every other second */
            char st[MAX_PATH + 64], pth[MAX_PATH]; assert(bootlogo_source(pth, sizeof pth, st, sizeof st));
            assert(atoll(strrchr(st, ' ') + 1) % 2 == 0 && sp_second(1766683201) == 1766683200 && sp_second(1766683200) == 1766683200); }
        {   int w, h; uint16_t *c = bootlogo_read(BOOTLOGO_CACHE, &w, &h); assert(c && w == 1 && h == 1 && c[0] == 0xf800); free(c); }   /* its first frame, whichever was showing */
        {   /* at a start the settings are not read yet when the splash is drawn: the picture is still the one
             * chosen (anim.gif is not... it is the first by name here, so zz.jpg is chosen for this, then back) */
            char keep[sizeof global_settings.sloppy_bootlogo];
            strlcpy(keep, (const char *)global_settings.sloppy_bootlogo, sizeof keep);
            global_settings.sloppy_bootlogo[0] = 0;          /* as at the splash: nothing read yet */
            splash_build(); frame(0);
            assert(bootlogo_px && lv_image_get_src(splash_word) == &bootlogo_dsc && bootlogo_dsc.header.w == 1 && splash_gif.on);
            /* it stands on its first frame while the player starts */
            assert(bootlogo_px[0] == 0xf800 && !splash_gif.g);
            usleep(105000); sloppy_boot_trace("test"); frame(0); assert(bootlogo_px[0] == 0xf800 && !splash_gif.g);
            /* already before that, when home is first drawn under it, nothing made later stands over it */
            splash_in_front(); assert(lv_obj_get_index(splash) == (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1);
            /* home is ready: the splash stays, over the status bar, what is under it not drawn, and the GIF
             * plays whole passes from its first frame to its own clock (red and black, 100 ms each) for 1.5 s */
            lv_obj_t *under = lv_screen_active();
            splash_fade_out();
            assert(splash && splash_gif.play && !show_timer && !splash_gif.t0 && lv_obj_has_flag(splash, LV_OBJ_FLAG_CLICKABLE));
            assert(lv_obj_has_flag(under, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_index(splash) == (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1);
            splash_fade_out(); assert(splash && splash_gif.play);                 /* asked twice: nothing more */
            {   int seen = 0; uint16_t was = bootlogo_px[0]; uint32_t t0 = sl_ms(), took;
                while (splash_gif.play && sl_ms() - t0 < 6000) { frame(5); usleep(4000); if (splash_gif.play && bootlogo_px && bootlogo_px[0] != was) { seen++; was = bootlogo_px[0]; } }
                took = sl_ms() - t0;
                assert(!splash_gif.play && !splash_gif.g && seen >= 2 && splash_gif.shown >= seen && splash_gif.passes >= 1 && took >= 1400 && took < 5000); }
            assert(!lv_obj_has_flag(under, LV_OBJ_FLAG_HIDDEN));
            for (int i = 0; i < 125; i++) frame(20);
            assert(!splash && !bootlogo_px && lbf_log_has("boot: the start picture (a GIF) played ") && lbf_log_has("whole passes, then home") &&
                   lbf_log_has("boot: the start picture was " I_LOGO "/anim.gif, 1 x 1"));
            /* a tap while it plays sends it off at once */
            splash_build(); frame(0); splash_fade_out(); frame(5); assert(splash_gif.play);
            lv_obj_send_event(splash, LV_EVENT_CLICKED, NULL); assert(!splash_gif.play && !splash_gif.g && !lv_obj_has_flag(under, LV_OBJ_FLAG_HIDDEN));
            for (int i = 0; i < 125; i++) frame(20);
            assert(!splash && !bootlogo_px);
            /* USB mode while it plays: it goes, and its file with it */
            splash_build(); frame(0); splash_fade_out(); frame(5); assert(splash_gif.play && splash_gif.g);
            start_picture_usb_release(); assert(!splash_gif.play && !splash_gif.g && !splash_gif.fd && !lv_obj_has_flag(under, LV_OBJ_FLAG_HIDDEN));
            for (int i = 0; i < 125; i++) frame(20);
            assert(!splash && !bootlogo_px);
            /* moving since the screen lit up, by the process of its own: home waits for its pass to end, and goes on from its last frame */
            for (int k = 0; k < 4; k++) {
                uint32_t layers = lv_obj_get_child_count(lv_layer_top());
                int fin = test_start_finished, taken = test_start_taken;
                splash_build(); frame(0); test_start_held = true; test_start_last = malloc(2); test_start_last[0] = 0x1234; test_start_w = k == 3 ? 2 : 1; test_start_h = 1;
                splash_fade_out(); frame(5);
                assert(splash && splash_gif.play && !splash_gif.g && !show_timer && test_start_finished == fin + 1 && test_start_taken == taken && bootlogo_px[0] == 0xf800);
                splash_fade_out(); assert(test_start_finished == fin + 1);                       /* asked twice: nothing more */
                if (k == 0) { for (int j = 0; j < 10; j++) frame(20); assert(splash_gif.play && test_start_taken == taken); test_start_held = false; frame(20); }   /* it ended */
                else if (k == 1) lv_obj_send_event(splash, LV_EVENT_CLICKED, NULL);              /* a tap */
                else if (k == 2) start_picture_usb_release();                                    /* the cable */
                else { uint32_t t0 = sl_ms(); while (splash_gif.play && sl_ms() - t0 < 4000) { frame(5); usleep(4000); } assert(sl_ms() - t0 >= 1500 && sl_ms() - t0 < 3500); }   /* it hangs */
                assert(!splash_gif.play && !test_start_held && test_start_taken == taken + 1 && !test_start_last && (!bootlogo_px || bootlogo_px[0] == (k == 3 ? 0xf800 : 0x1234)));
                for (int j = 0; j < 125; j++) frame(20); assert(!splash && !bootlogo_px && lv_obj_get_child_count(lv_layer_top()) == layers); }   /* nothing left over home */
            /* a start nobody is to see never waits for it */
            splash_build(); frame(0);
            sl_quiet_start = true; splash_fade_out(); assert(!splash_gif.play); i_splash_gone(); sl_quiet_start = false; assert(!splash_gif.g && !splash_gif.on && !splash_gif.under && !bootlogo_px);
            /* a GIF that is not the one the fitted picture was made from any more (another size now): the still, or the poster; never a wrong frame */
            {   int w, h; uint16_t *c = bootlogo_read(BOOTLOGO_CACHE, &w, &h); assert(c); free(c); }
            strlcpy((char *)global_settings.sloppy_bootlogo, keep, sizeof global_settings.sloppy_bootlogo);
            /* chosen but not the first by name: shown at the splash all the same */
            {   char st[MAX_PATH + 64], pth[MAX_PATH];
                strlcpy((char *)global_settings.sloppy_bootlogo, "zz.jpg", sizeof global_settings.sloppy_bootlogo);
                test_wall_in[0] = 0; i_bootlogo_after_boot(); assert(!strcmp(test_wall_in, I_LOGO "/zz.jpg") && i_stamp_has(I_LOGO "/zz.jpg 2000 "));
                global_settings.sloppy_bootlogo[0] = 0;
                assert(bootlogo_stamped(pth, sizeof pth) && !strcmp(pth, I_LOGO "/zz.jpg") && bootlogo_named("Bootlogo", "", pth, sizeof pth, st, sizeof st) && strcmp(pth, I_LOGO "/zz.jpg"));
                splash_build(); frame(0);
                assert(bootlogo_px && bootlogo_dsc.header.w == 300 && !splash_gif.on);   /* zz.jpg, and a picture that is no GIF does not move */
                sloppy_boot_trace("test"); assert(!splash_gif.g);
                i_splash_gone();
                i_put(I_LOGO "/zz.jpg", 2100);                  /* changed since it was fitted: not shown as it was */
                splash_build(); frame(0); assert(!bootlogo_px && lv_image_get_src(splash_word) == &splash_art_dsc); i_splash_gone();
                sl_trouble_start = true; test_wall_in[0] = 0; i_bootlogo_after_boot();   /* after two quick restarts: not opened, the note as it was */
                assert(!test_wall_in[0] && bootlogo_settled && i_stamp_has(I_LOGO "/zz.jpg 2000 ") && lbf_log_has("left for another start, after two quick restarts"));
                sl_trouble_start = false;
                i_put(I_LOGO "/zz.jpg", 2000);
                strlcpy((char *)global_settings.sloppy_bootlogo, "anim.gif", sizeof global_settings.sloppy_bootlogo);
                i_bootlogo_after_boot(); assert(i_stamp_has(I_LOGO "/anim.gif ")); }
            printf("PASS: start: the chosen picture shows before the settings are read; a GIF stands on its first frame while the player starts, then plays whole passes for 1.5 s with nothing drawn under it, a tap sends it off, a start nobody is to see never waits\n");
        }
        /* the poster: first, built in; chosen, no picture is kept and the folder is left alone */
        blp_step(-1); frame(100);
        assert(blp.at == 0 && has_text(pg, "GabagoolOS poster") && lv_image_get_src(blp.img) == &splash_art_dsc && !blp.gif && blp.gif_fd < 0);
        assert(lv_obj_has_flag(blp.side[0], LV_OBJ_FLAG_HIDDEN));   /* nothing before the first */
        shot("start-picture-poster.ppm");
        assert(find_label(pg, "Done") && blp_use()); frame(200);
        assert(!strcmp((const char *)global_settings.sloppy_bootlogo, "*") && !i_exists(BOOTLOGO_CACHE) && !i_exists(BOOTLOGO_STAMP) && i_exists(I_LOGO "/zz.jpg"));
        assert(!strcmp(set_v_bootlogo(), "Built-in"));
        /* USB mode asked from the page: the GIF's file is let go, or the card could not be handed over; the
         * frame it shows stays */
        blp_show(1); frame(30);
        assert(blp_is_gif(1) && blp.gif && blp.gif_fd >= 0 && blp.px);
        start_picture_usb_release(); frame(30);
        assert(!blp.gif && blp.gif_fd < 0 && !blp.moving && blp.px && blp.state == BLP_SHOWN);
        assert(blg.hold); start_picture_usb_back();
        /* Done that fails leaves the one in use as it was, note and all */
        {   int zz = 0; for (int k = 1; k <= blp.n; k++) if (!strcmp(blp.names[k - 1], "zz.jpg")) zz = k;
            assert(zz); blp_show(zz); for (int k = 0; k < 40 && blp.state == BLP_OPENING; k++) frame(30);
            assert(blp.state == BLP_SHOWN);
            blp_use(); frame(30); assert(i_stamp_has("/zz.jpg ") && i_exists(BOOTLOGO_CACHE));
            int logo = 0; for (int k = 1; k <= blp.n; k++) if (!strcmp(blp.names[k - 1], "My logo.png")) logo = k;
            assert(logo); blp_show(logo); for (int k = 0; k < 40 && blp.state == BLP_OPENING; k++) frame(30);
            assert(blp.state == BLP_SHOWN);
            remove(BLP_PREVIEW); blp_use(); frame(30);
            assert(i_stamp_has("/zz.jpg ") && i_exists(BOOTLOGO_CACHE) && !strcmp((const char *)global_settings.sloppy_bootlogo, "zz.jpg"));
            blp_show(0); blp_use(); frame(30); assert(!i_exists(BOOTLOGO_STAMP)); }
        /* put away: nothing of it left running or in memory, and its working file gone */
        blp_step(1); blp_step(1); frame(30);   /* leaving while a picture is being opened */
        page_pop(); page_pop(); for (int k = 0; k < 40; k++) frame(30);
        assert(sl_wall_idle());              /* what the worker was making for it was collected: the screensaver's pictures wait for that */
        assert(npages == np0 && !blp.page && !blp.timer && !blp.px && !blp.gif && !blg.page && !blg.timer && !blg.blank && !blp_orphan && !i_exists(BLP_PREVIEW));
        for (int k = 0; k < 10; k++) (void)sl_wall_poll();   /* the worker's last picture, let finish */
        /* opened twice quickly: the first one's going does not take the second's things */
        bootlogo_page(); frame(30); page_pop(); bootlogo_page(); for (int k = 0; k < 40; k++) frame(30);
        assert(blg.page == pages[npages - 1] && blg.timer && i_ticked() == 0);
        page_pop(); for (int k = 0; k < 40; k++) frame(30);
        assert(!blg.page && !blg.timer);
        for (int k = 0; k < 10; k++) (void)sl_wall_poll();
        remove(I_LOGO "/anim.gif"); remove(I_LOGO "/huge.gif"); remove(I_LOGO "/broken.jpg");
        global_settings.sloppy_bootlogo[0] = 0; bootlogo_last = 0;
        printf("PASS: Start picture: all of them small, the poster then the folder's by name, a tick on the one in use; a tap opens one large, drag or tap to the next, a GIF plays; Done makes it the start's and goes back, back changes nothing; too large or unreadable says why\n");
    }
    i_early_tests();
    /* more pictures than are listed: the first BLP_MAX by name, whatever order the card gives them in, and a word about it */
    {   char f[MAX_PATH];
        for (int i = 65; i >= 0; i--) { snprintf(f, sizeof f, I_LOGO "/a%02d.jpg", (i * 7) % 66); i_put(f, 100); }
        bootlogo_page(); frame(100);
        assert(blp.n == BLP_MAX && blp.more && has_text(pages[npages - 1], "Only the first 60 by name are listed here."));
        for (int i = 0; i < BLP_MAX; i++) { snprintf(f, sizeof f, "a%02d.jpg", i); assert(!strcmp(blp.names[i], f)); }
        /* scrolled while they are being made: every frame drawn in time, and each is there in the end; opened again,
         * they are read back and none is made anew */
        {   i_small_all(); assert(blg.n == BLP_MAX + 1); lv_obj_t *all = lv_obj_get_parent(blg.grid);
            for (int y = 0; ; y += 300)      /* only those near the screen are in memory */
            {   lv_obj_scroll_to_y(all, y, LV_ANIM_OFF); frame(100); i_small_all(); int held = 0; for (int i = 0; i < blg.n; i++) { held += blg.cell[i].px != NULL; assert(blg_near(i) == (blg.cell[i].state == BLG_READY)); }
                assert(held >= 7 && held <= 21); if (lv_obj_get_scroll_bottom(all) <= 0) break; }
            page_pop(); for (int k = 0; k < 40; k++) frame(30);
            int t0 = test_thumbs; bootlogo_page(); frame(20); for (int i = 0; i < 6; i++) assert(blg.cell[i].state == BLG_READY);   /* there as the page slides in */
            i_small_all(); assert(test_thumbs == t0);
            lv_obj_t *bd = lv_obj_get_parent(blg.grid); int end = lv_obj_get_scroll_bottom(bd); assert(end > 1000);
            uint64_t t1 = sl_perf_now_us(); int n = 0; for (int y = 0; y < end; y += 24, n++) { lv_obj_scroll_to_y(bd, y, LV_ANIM_OFF); lv_refr_now(disp); }
            printf("start picture, 61 small ones: %d frames of a scroll, %u us each on the Mac\n", n, (unsigned)((sl_perf_now_us() - t1) / (unsigned)n)); shot("start-picture-many.ppm"); }
        page_pop(); for (int k = 0; k < 40; k++) frame(30);
        for (int i = 0; i < 66; i++) { snprintf(f, sizeof f, I_LOGO "/a%02d.jpg", i); remove(f); }
        bootlogo_page(); frame(100); for (int i = 0; i < 10; i++) blg_prune();   /* the small ones of pictures gone go, eight a time */
        {   DIR *q = opendir(BLG_DIR); int left = 0; struct dirent *e; while (q && (e = readdir(q))) left += e->d_name[0] == 'b'; if (q) closedir(q); assert(left <= blp.n); }
        page_pop(); for (int k = 0; k < 40; k++) frame(30);
    }
    /* emptied: forgotten, the poster back */
    remove(I_LOGO "/My logo.png"); remove(I_LOGO "/._My logo.png"); remove(I_LOGO "/zz.jpg"); remove(I_LOGO "/notes.txt");
    i_bootlogo_after_boot();
    assert(!i_exists(BOOTLOGO_CACHE) && !i_exists(BOOTLOGO_STAMP));
    splash_build(); frame(0); assert(!bootlogo_px && lv_image_get_src(splash_word) == &splash_art_dsc); i_splash_gone();
    assert(!strcmp(set_v_bootlogo(), "Built-in"));
    rmdir(I_LOGO); rmdir(I_PICS);        /* a card that never had the folder: opening the page makes it, empty, and not the one from before */
    { DIR *d0 = opendir(I_PICS); assert(!d0); }
    bootlogo_page(); frame(300);
    { DIR *d1 = opendir(I_PICS); assert(d1); closedir(d1); assert(!opendir(I_LOGO) && lbf_log_has("boot logo: made the " PIC_SHARED " folder")); } mkdir(I_LOGO);
    assert(blp.n == 0 && has_text(pages[npages - 1], "GabagoolOS") && i_ticked() == 0 && has_text(pages[npages - 1], "folder called " PIC_SHARED));
    i_cell(0);
    assert(lv_obj_has_flag(blp.side[0], LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(blp.side[1], LV_OBJ_FLAG_HIDDEN));
    page_pop(); frame(400); page_pop(); for (int k = 0; k < 40; k++) frame(30);
    /* your USB picture: fitted after the start picture, taken into memory as USB mode begins, let go after */
    #define I_USB FAKE_CARD "/USBlogo"
    remove(USBLOGO_CACHE); remove(USBLOGO_STAMP);
    assert(!usblogo_have() && !strcmp(set_v_usb(), global_settings.sloppy_usb_classic ? "Classic" : "Gabagool"));
    mkdir(I_USB); i_put(I_USB "/Dog in a hat.png", 3000);
    bootlogo_settled = true;
    lv_timer_create(usblogo_tick, 10, NULL);
    for (int i = 0; i < 40; i++) frame(20);
    assert(!strcmp(test_wall_in, I_USB "/Dog in a hat.png") && i_exists(USBLOGO_CACHE) && i_exists(USBLOGO_STAMP));
    assert(usblogo_have() && !strcmp(set_v_usb(), "Your picture"));
    usblogo_take();
    assert(sl_usb_picture && sl_usb_picture_w == 300 && sl_usb_picture_h == 150);
    usblogo_let_go(); assert(!sl_usb_picture);
    usb_screen_page(); frame(300); assert(has_text(pages[npages - 1], "first picture in USBlogo") && i_ticked() == 2); page_pop(); frame(300);
    remove(I_USB "/Dog in a hat.png");
    lv_timer_create(usblogo_tick, 10, NULL);
    for (int i = 0; i < 40; i++) frame(20);
    assert(!i_exists(USBLOGO_CACHE) && !usblogo_have());
    usblogo_take(); assert(!sl_usb_picture);
    bootlogo_root = "";
    printf("PASS: USB picture: the first picture in USBlogo fitted after a start, in memory for USB mode and let go after, forgotten when the folder empties.\n");
    printf("PASS: boot logo: the first picture in Bootlogo fitted after a boot, on the next splash in the middle, made again when it changes, the poster back when the folder empties; Start picture says which and when.\n");
}
/* Games/mario.gb, at the top of Games, is in the Arcade's list and plays here */
static void i_mario_tests(void) {
    while (npages > 1) { page_pop(); frame(300); }
    b9_arcade_card(true);
    static uint8_t rom[32768];
    gbt_make(rom, "MARIO", 0);
    int fd = open(FAKE_CARD "/Games/mario.gb", O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0);
    assert(write(fd, rom, sizeof rom) == (ssize_t)sizeof rom); sim_close(fd);
    arcade_page(); frame(300);
    int k = -1;
    for (int i = 0; i < arc_n; i++) if (!strcmp(arc_roms[i].path, FAKE_CARD "/Games/mario.gb")) k = i;
    assert(k >= 0 && find_label(pages[npages - 1], arc_roms[k].name));
    arc_play(k); frame(100);
    for (int i = 0; i < 20; i++) frame(17);
    assert(arc.page && gb_running() && !gb_color() && arc.frames > 10);
    while (npages > 1) { page_pop(); frame(300); }
    remove(FAKE_CARD "/Games/mario.gb");
    printf("PASS: Games/mario.gb, where the old Playroom looked for Super Mario Land, is in the Arcade's list and plays there.\n");
}
/* Now Playing as a cassette (TyElam's art): built from the card, the stock page put away under it,
 * the gears turning, the tape and the ten lines where the song is, its keys, a seek, and gone again */
static void i_tape_tests(void) {
    np_hide(0); frame(500);
    test_status = AUDIO_STATUS_PLAY; test_track.elapsed = 60000; test_track.length = 240000;
    global_settings.sloppy_np_button = 0; global_settings.sloppy_np_vinyl = 1; vnl_btn_icon(); np_show();   /* the round button: the tape, on */
    for (int i = 0; i < 40; i++) frame(16);
    assert(tape && np_open && !lv_obj_has_flag(tape, LV_OBJ_FLAG_HIDDEN) && tape_stock_n > 0);
    assert(lv_obj_has_flag(np_title, LV_OBJ_FLAG_HIDDEN));
    int lit = 0;
    for (int i = 0; i < TAPE_LINES; i++) lit += lv_obj_get_style_bg_color(tape_line[i], 0).red == 255;
    assert(lit == 3 && lv_obj_get_style_bg_color(tape_line[TAPE_LINES - 1], 0).red == 255);   /* a quarter in: three, from the bottom */
    assert(tape_r[0] > tape_r[1] + 10);           /* most of the tape still on the top reel */
    int32_t a0 = tape_angle; tape_last_ms = sl_ms() - 500; frame(60);
    assert(tape_angle != a0);                     /* the gears turn while it plays */
    shot_now("tape-np.ppm");
    int x = (int)lroundf(tape_hub_x());
    int nexts = audio_nexts; touch_at(x, (int)lroundf(tape_hub_y(0)), true); touch_at(x, (int)lroundf(tape_hub_y(0)), false);
    for (int i = 0; i < 20; i++) frame(50);
    assert(audio_nexts == nexts + 1);             /* the top reel skips on */
    test_track.elapsed = 60000; np_update(true); frame(100);
    int seeks = audio_seeks;                      /* the lines take a finger: half way up, half the song */
    touch_at(x, (int)lroundf(tape_line_y(5)), true); touch_at(x, (int)lroundf(tape_line_y(5)), false); frame(100);
    assert(audio_seeks == seeks + 1 && test_track.elapsed > 100000 && test_track.elapsed < 140000);
    touch_at(96, 400, true); touch_at(96, 400, false); frame(100);
    assert(test_status & AUDIO_STATUS_PAUSE);     /* the title strip pauses */
    test_status = AUDIO_STATUS_PLAY;
    lv_obj_send_event(vnl_btn, LV_EVENT_CLICKED, NULL); frame(100);   /* pressed again: the cover back */
    assert(global_settings.sloppy_np_vinyl == 0);
    for (int i = 0; i < 20; i++) frame(30);
    shot_now("np-cover-button.ppm");              /* the stock page, the cassette on the round button */
    np_style_page(); for (int i = 0; i < 20; i++) frame(30);
    shot_now("np-settings-cover-button.ppm");
    page_pop(); frame(300);
    assert(!tape && !tape_base_buf && !tape_label_buf && tape_stock_n == 0 && !lv_obj_has_flag(np_title, LV_OBJ_FLAG_HIDDEN));
    np_hide(0); frame(500);
    printf("PASS: Tape Now Playing: TyElam's cassette from the card, the stock page put away under it, gears turning, the tape and the "
           "lines where the song is, the top reel skips, the lines seek, the title strip pauses; the button over it puts it away and gives its memory back.\n");
}
/* The wired in-line remote: listening while a plug is in and its keys are wanted, not on Line out;
 * a press skips, a hold seeks and its release skips nothing */
static void i_remote_tests(void) {
    int rk = global_settings.sloppy_remote_keys, lo = global_settings.sloppy_line_out;
    global_settings.sloppy_remote_keys = 1; global_settings.sloppy_line_out = 0;
    test_phones = true; handle_button(SYS_PHONE_PLUGGED); frame(50);
    assert(remote_wanted);
    test_phones = false; handle_button(SYS_PHONE_UNPLUGGED); frame(50);
    assert(!remote_wanted);
    test_phones = true; handle_button(SYS_PHONE_PLUGGED); frame(50);
    btn_remote(0); assert(!remote_wanted);
    btn_remote(1); assert(remote_wanted);
    line_out_set(true); assert(!remote_wanted);
    line_out_set(false); assert(remote_wanted);
    test_status = AUDIO_STATUS_PLAY; test_track.elapsed = 60000; test_track.length = 240000;
    int nexts = audio_nexts, seeks = audio_seeks;
    handle_button(BUTTON_NEXT); handle_button(BUTTON_NEXT | BUTTON_REL); frame(50);
    assert(audio_nexts == nexts + 1);            /* two clicks: the next song */
    nexts = audio_nexts;
    handle_button(BUTTON_NEXT); key_rnext.down_at -= KEY_HOLD_MS + 50; handle_button(BUTTON_NEXT | BUTTON_REPEAT); frame(50);
    handle_button(BUTTON_NEXT | BUTTON_REL); frame(50);
    assert(audio_seeks == seeks + 1 && test_track.elapsed == 65000 && audio_nexts == nexts);   /* held: on 5 s, no skip */
    global_settings.sloppy_remote_keys = rk; global_settings.sloppy_line_out = lo; test_status = 0;
    printf("PASS: wired remote: listening while a plug is in and the keys are wanted, never on Line out; a press skips, a hold seeks and skips nothing on release.\n");
}
/* The battery report: a day of the log, an hour lit, seven hours asleep (no lines), an hour playing dark */
static void i_batreport_tests(void) {
    static char b[60000]; long now = (long)time(NULL), t = now - 9 * 3600 - 60;
    int n = snprintf(b, sizeof b, "time,level,mv,charging,screen,playing\n"), level = 90;
    for (int m = 0; m <= 60; m++, t += 60) n += snprintf(b + n, sizeof b - n, "%ld,%d,4000,0,1,0\n", t, 90 - m * 9 / 60);   /* lit: 9 % an hour */
    level = 81; t += 7 * 3600 - 60;                                         /* asleep 7 h: 3 % */
    for (int m = 0; m <= 60; m++, t += 60) n += snprintf(b + n, sizeof b - n, "%ld,%d,3900,0,0,1\n", t, 78 - m * 4 / 60);   /* playing dark: 4 % an hour */
    (void)level;
    remove(BL_PREV); fake_put(BL_FILE, b, n);
    lv_obj_t *p, *body = page_new("Battery", &p);
    bl_card(body); page_push(p); for (int i = 0; i < 10; i++) frame(30);
    assert(find_label(p, "Battery report") || find_label(p, "BATTERY REPORT"));
    assert(find_label(p, "Asleep") && find_label(p, "Screen on") && find_label(p, "Playing, screen dark"));
    assert(find_label(p, "0.4% an hour, for 7 h 00 min") && find_label(p, "9.0% an hour, for 1 h 00 min") && find_label(p, "4.0% an hour, for 1 h 00 min"));
    shot_now("battery-report.ppm");
    page_pop(); frame(300);
    remove(BL_FILE);
    printf("PASS: battery report: where the last day off the charger went, asleep (the gaps), lit, playing dark, each an hour's rate and how long.\n");
}
/* Screensaver: Your pictures from the Screensavers folder, made one at a time, shown under the clock, let go when it goes */
static void i_saver_pics_tests(void) {
    bootlogo_root = FAKE_CARD; bootlogo_settled = true;
    mkdir(FAKE_CARD "/Screensavers");
    i_put(FAKE_CARD "/Screensavers/b beach.jpg", 5000); i_put(FAKE_CARD "/Screensavers/a hills.png", 4000);
    i_put(FAKE_CARD "/Screensavers/._a hills.png", 100); i_put(FAKE_CARD "/Screensavers/notes.txt", 50);
    int sv0 = global_settings.sloppy_saver; global_settings.sloppy_saver = 4;
    for (int i = 0; i < 12; i++) { sv_pic_tick(NULL); frame(20); }
    assert(i_exists(SV_PIC_DIR "/00.rgb565") && i_exists(SV_PIC_DIR "/01.rgb565") && !i_exists(SV_PIC_DIR "/02.rgb565"));
    assert(fake_has(SV_PIC_DIR "/00.src", "a hills.png") && fake_has(SV_PIC_DIR "/01.src", "b beach.jpg"));   /* by name */
    test_status = AUDIO_STATUS_PLAY;
    sv_show(); frame(100);
    assert(sv_pic_px && !lv_obj_has_flag(sv_pic, LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(sv.clock, LV_OBJ_FLAG_HIDDEN));
    shot_now("saver-your-pictures.ppm");
    int at = sv_pic_at; sv.min = -1; sv_timer_cb(NULL); frame(50);
    assert(sv_pic_at != at);                      /* the minute turned: the other picture */
    sv_hide(); frame(50);
    assert(!sv_pic_px && lv_obj_has_flag(sv_pic, LV_OBJ_FLAG_HIDDEN));
    global_settings.sloppy_saver = sv0; test_status = 0;
    remove(FAKE_CARD "/Screensavers/b beach.jpg"); remove(FAKE_CARD "/Screensavers/a hills.png");
    remove(FAKE_CARD "/Screensavers/._a hills.png"); remove(FAKE_CARD "/Screensavers/notes.txt");
    printf("PASS: screensaver Your pictures: the Screensavers folder's pictures made one at a time (._ shadows and other files passed by), shown under the clock, the next with the minute, let go when it goes.\n");
}
/* The Departures board from the round button: the song clatters onto the flaps, the button puts it away */
static void i_board_tests(void) {
    np_hide(0); frame(500);
    test_status = AUDIO_STATUS_PLAY; test_track.elapsed = 120000; test_track.length = 240000;
    int q0 = queued, s0 = started; queued = 6; started = 0; for (int i = 0; i < 6; i++) queue_tracks[i] = i + 1;   /* five to come */
    int look0 = global_settings.sloppy_board_look;
    char want[32]; sl_upper(test_track.title, want, sizeof want); want[10] = '\0';
    for (int look = 0; look < 3; look++) {
        global_settings.sloppy_board_look = look;
        global_settings.sloppy_np_button = 3; global_settings.sloppy_np_vinyl = 1; vnl_btn_icon(); np_show();
        for (int i = 0; i < 400 && bd_timer && !lv_timer_get_paused(bd_timer); i++) frame(15);
        for (int i = 0; i < 10; i++) frame(30);
        assert(bd && !lv_obj_has_flag(bd, LV_OBJ_FLAG_HIDDEN) && bd_stock_n > 0 && !lv_obj_has_flag(vnl_btn, LV_OBJ_FLAG_HIDDEN));
        int first = look == 2 ? bd_s_song[0] : bd_r_title, next = look == 2 ? bd_s_song[1] : bd_r_next[0];
        char got[16] = ""; for (int i = 0; i < 10; i++) strlcat(got, bd_cells[first + i].now, sizeof got);
        assert(!strcmp(got, want));               /* the title landed on the flaps */
        int lit = 0; for (int k = 0; k < bd_nprog; k++) lit += lv_obj_get_style_bg_color(bd_prog[k], 0).red == 0xf5 || lv_obj_get_style_bg_color(bd_prog[k], 0).red == 0x14;
        assert(lit == bd_nprog / 2);              /* half way: half the cells */
        assert(strcmp(bd_cells[next].now, " "));  /* the next song on the first departure row */
        if (look == 2) {                          /* the time it left at, and the next one's after it */
            struct tm *tm = get_time(); long now = tm->tm_hour * 3600L + tm->tm_min * 60 + tm->tm_sec, d = ((now - 120) % 86400 + 86400) % 86400;
            struct tm t = { 0 }; t.tm_hour = (int)(d / 3600); t.tm_min = (int)(d / 60 % 60); char b[16], at[8]; clock_text(b, sizeof b, &t); snprintf(at, sizeof at, "%5s", b);
            char row[16] = ""; for (int i = 0; i < 5; i++) strlcat(row, bd_cells[bd_s_at[0] + i].now, sizeof row);
            assert(!strcmp(row, at));
            assert(strcmp(bd_cells[bd_s_at[1] + 4].now, " ") && strcmp(bd_cells[bd_s_len[1] + 4].now, " "));
            lv_area_t a; lv_obj_get_coords(vnl_btn, &a);   /* the round button clear of every row */
            for (int r = 0; r < bd_nrows; r++) { lv_area_t ra; lv_obj_get_coords(bd_rows[r].obj, &ra); lv_obj_get_transformed_area(bd_rows[r].obj, &ra, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE); assert(!lv_area_is_on(&a, &ra)); }
        }
        static const char *const nm[3] = { "np-departures.ppm", "np-departures-white.ppm", "np-departures-side.ppm" };
        shot_now(nm[look]);
        lv_obj_send_event(vnl_btn, LV_EVENT_CLICKED, NULL); frame(100);
        assert(!bd && !bd_cells && !lv_obj_has_flag(np_title, LV_OBJ_FLAG_HIDDEN));
        np_hide(0); frame(500);
    }
    /* Hebrew from the right, a number inside it the right way round */
    global_settings.sloppy_board_look = 0; global_settings.sloppy_np_vinyl = 1; np_show(); frame(100); assert(bd);
    bd_set(bd_r_next[3], 15, "\xd7\xa9\xd7\x99\xd7\xa8 12", 0);   /* shir 12 */
    for (int i = 0; i < 100 && !lv_timer_get_paused(bd_timer); i++) frame(15);
    const char *c = bd_cells[bd_r_next[3]].now;
    assert(!strcmp(bd_cells[bd_r_next[3] + 14].now, "\xd7\xa9") && !strcmp(bd_cells[bd_r_next[3] + 9].now, "1")
           && !strcmp(bd_cells[bd_r_next[3] + 10].now, "2") && !strcmp(c, " "));
    lv_obj_send_event(vnl_btn, LV_EVENT_CLICKED, NULL); frame(100);
    global_settings.sloppy_board_look = look0;
    global_settings.sloppy_np_button = 0; vnl_btn_icon(); np_hide(0); frame(500); test_status = 0; queued = q0; started = s0;
    printf("PASS: Departures board: all three looks from the round button, the song on the flaps, half the cells lit half way, on its side the times songs leave at and the button clear of the rows, Hebrew from the right; the button puts it away and lets go.\n");
}
/* "still loading" through restarts: each state says what it is, and a failed read is tried again */
static void i_lib_state_tests(void) {
    int s0 = lib_state, r0 = lib_retries; uint32_t m0 = lib_retry_ms;
    int n0 = npages;
    lib_state = SL_LIB_FAILED; action(ACT_ALBUMS); frame(100);
    assert(npages == n0 && !strcmp(lib_state_words(), "Your library could not load. Settings > Library > Update library reads it again."));
    lib_state = SL_LIB_NO_DB; action(ACT_ALBUMS); frame(100);
    assert(npages == n0 && !strcmp(lib_state_words(), "Your music is still being found. The first look through a card takes a few minutes."));
    lib_state = SL_LIB_LOADING; assert(!strcmp(lib_state_words(), "Your library is still loading"));
    lib_retries = 0; lib_retry_ms = 0; lib_failed();
    assert(lib_retries == 1 && lib_retry_ms); lib_failed(); lib_failed();
    assert(lib_retries == 2);                     /* twice, then it says so and stops */
    lib_state = s0; lib_retries = r0; lib_retry_ms = m0;
    for (int i = 0; i < 20; i++) frame(200);
    printf("PASS: library not ready: could not load, first scan and loading each say so; a failed read is tried twice more.\n");
}
/* hidden games stay out of the Playroom */
static void i_playroom_hidden_tests(void) {
    bool h0 = ha_hidden[3]; assert(!strcmp(ha_defs[3].name, "Snake"));
    ha_hidden[3] = true; sl_games_page(); frame(300);
    assert(!find_label(top_body(), "Snake") && find_label(top_body(), "2048"));
    page_pop(); frame(300);
    ha_hidden[3] = false; sl_games_page(); frame(300);
    assert(find_label(top_body(), "Snake"));
    page_pop(); frame(300); ha_hidden[3] = h0;
    printf("PASS: Playroom: a game hidden in Arrange apps and games isn't there; shown again, it is.\n");
}
/* Audiobooks and Podcasts on the home, the List home's places hidden, swapped
 * and moved, and the apps in one folder */
static void i_home_places_tests(void) {
    t_down = false;                      /* no finger left down by a test before: the home is built again only without one */
    while (npages > 1) { page_pop(); frame(300); }
    int st0 = global_settings.sloppy_home_style;
    ha_read = false; ha_load();
    uint8_t ho[HA_N]; bool hh[HA_N]; memcpy(ho, ha_order, sizeof ho); memcpy(hh, ha_hidden, sizeof hh);
    int ab = -1, pc = -1;
    for (int i = 0; i < HA_N; i++) { if (ha_defs[i].act == ACT_BOOKS) ab = i; if (ha_defs[i].act == ACT_PODCASTS) pc = i; }
    assert(ab >= 0 && pc >= 0);
    {   /* an older apps.txt, without them: they come at the end, off */
        const char *old = "SLA1\n3\n2\n1\n0\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n-\n7\n";
        int fd = open(HA_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0);
        assert(write(fd, old, strlen(old)) == (ssize_t)strlen(old)); close(fd);
        ha_read = false; ha_load();
        assert(ha_order[0] == 3 && ha_order[20] == ab && ha_order[21] == pc && ha_hidden[ab] && ha_hidden[pc] && ha_hidden[7] && !ha_hidden[3]);
    }
    ha_hidden[ab] = false; ha_save();
    global_settings.sloppy_home_style = 0; appearance_reload(NULL); frame(800);
    while (npages > 1) { page_pop(); frame(300); }
    assert(has_text(pages[0], "Audiobooks") && !has_text(pages[0], "Podcasts"));
    ha_read = false; ha_load(); assert(!ha_hidden[ab] && ha_hidden[pc]);   /* kept */
    {   /* the List home: its six, then Audiobooks shown, moved to the top, Bluetooth hidden */
        zp_read = false; zp_load();
        uint8_t zo[ZP_N]; bool zh[ZP_N]; memcpy(zo, zp_order, sizeof zo); memcpy(zh, zp_hidden, sizeof zh);
        global_settings.sloppy_home_style = 2; appearance_reload(NULL); frame(800);
        while (npages > 1) { page_pop(); frame(300); }
        char low[64];
        assert(has_text(pages[0], sl_lower("Bluetooth", low, sizeof low)) && has_text(pages[0], "arrange"));
        action(ACT_ARRANGE); frame(400);
        assert(find_label(pages[npages - 1], "Arrange the home") && zpa.n == ZP_N && haa.n == HA_N);
        int zab = -1; for (int i = 0; i < ZP_N; i++) if (zp_defs[zp_order[i]].act == ACT_BOOKS) zab = i;
        assert(zab >= 6 && zp_hidden[zp_order[zab]]);
        lv_obj_send_event(zpa.rows[zab], LV_EVENT_CLICKED, NULL); frame(200);   /* shown */
        zpa.moved(&zpa, zab, 0); zpa_fill(); frame(200);                      /* to the top */
        lv_obj_send_event(zpa.rows[5], LV_EVENT_CLICKED, NULL); frame(200);    /* Bluetooth (fifth of six, one down) hidden */
        assert(zp_defs[zp_order[0]].act == ACT_BOOKS && !zp_hidden[zp_order[0]] && zp_defs[zp_order[5]].act == ACT_BLUETOOTH && zp_hidden[zp_order[5]]);
        shot("arrange-home-places.ppm");
        page_pop(); frame(800);
        assert(appearance_reload_pending && appearance_reload_settings_only == 2);   /* the home alone, no Customization on top */
        appearance_reload((void *)2); frame(800); assert(npages == 1);
        bool ab_on = has_text(pages[0], sl_lower(sl_tr("Audiobooks"), low, sizeof low)), bt_on = has_text(pages[0], sl_lower(sl_tr("Bluetooth"), low, sizeof low));
        if (!ab_on || bt_on) printf("list home places: audiobooks %d, bluetooth %d, npages %d, reload pending %d, finger %d\n", ab_on, bt_on, npages, appearance_reload_pending, t_down);
        assert(ab_on && !bt_on);
        shot("home-list-places.ppm");
        zp_read = false; memset(zp_order, 0, sizeof zp_order); zp_load();
        assert(zp_defs[zp_order[0]].act == ACT_BOOKS && zp_hidden[zp_order[5]]);   /* kept in zule.txt */
        memcpy(zp_order, zo, sizeof zo); memcpy(zp_hidden, zh, sizeof zh); zp_save();
    }
    {   /* apps in one folder: Playroom is Apps on every home, the home only its places */
        global_settings.sloppy_apps_folder = 1;
        global_settings.sloppy_home_style = 0; appearance_reload(NULL); frame(800);
        while (npages > 1) { page_pop(); frame(300); }
        assert(has_text(pages[0], "Apps") && !has_text(pages[0], "Playroom") && !has_text(pages[0], "APPS & GAMES") && !has_text(pages[0], "Snake"));
        shot("home-cards-apps-folder.ppm");
        action(ACT_GAMES); frame(400);
        assert(find_label(pages[npages - 1], "Apps") && find_label(top_body(), "Snake") && find_label(top_body(), "Audiobooks")
               && find_label(top_body(), "Arrange apps and games") && sl_apps_obj == pages[npages - 1]);
        shot("apps-folder.ppm");
        ha_hidden[3] = true; ha_save(); ha_dirty = true; ha_refresh_async(NULL); frame(300);   /* back from Arrange: drawn again */
        assert(sl_apps_obj == pages[npages - 1] && !find_label(top_body(), "Snake"));
        page_pop(); frame(400);
        global_settings.sloppy_home_style = 2; appearance_reload(NULL); frame(800);
        while (npages > 1) { page_pop(); frame(300); }
        char low[64];
        assert(has_text(pages[0], sl_lower(sl_tr("Apps"), low, sizeof low)) && !has_text(pages[0], sl_lower(sl_tr("Playroom"), low, sizeof low)));
        action(ACT_GAMES); frame(400); assert(find_label(top_body(), "Cover Flow")); page_pop(); frame(400);
        global_settings.sloppy_home_style = 1; appearance_reload(NULL); frame(800);
        while (npages > 1) { page_pop(); frame(300); }
        assert(!strcmp(mt_name(TL_PLAYROOM), "Apps"));
        global_settings.sloppy_apps_folder = 0;
        assert(!strcmp(mt_name(TL_PLAYROOM), "Playroom"));
    }
    memcpy(ha_order, ho, sizeof ho); memcpy(ha_hidden, hh, sizeof hh); ha_save();
    global_settings.sloppy_home_style = st0; appearance_reload(NULL); frame(800);
    while (npages > 1) { page_pop(); frame(300); }
    {   /* the playlist editor, for the look check (its own test is in batch_f) */
        const char *pl = "/playlist_data/Zz look.m3u8"; char b[4 * MAX_PATH] = "", t[MAX_PATH];
        for (int i = 0; i < 6 && i < sl_lib.n_tracks; i++) { sl_track_path(i, t, sizeof t); strlcat(b, t, sizeof b); strlcat(b, "\n", sizeof b); }
        strlcat(b, "Music/A song that isn't in the library, with a name far too long for one line.flac\n", sizeof b);
        int fd = open(pl, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0); assert(write(fd, b, strlen(b)) == (ssize_t)strlen(b)); close(fd);
        pls_page(pl); frame(300); pls_edit_page(NULL); frame(400);
        for (int i = 0; i < pe.d.n; i++)   /* a long title cut on one line, not wrapped over its artist */
            assert(lv_obj_get_height(lv_obj_get_child(pe.d.rows[i], 0)) <= lv_font_get_line_height(&ss_semibold_21) + 2);
        shot("playlist-edit.ppm");
        page_pop(); frame(400); page_pop(); frame(300); assert(!remove(pl));
    }
    printf("PASS: home: Audiobooks and Podcasts can join the apps (off at first, an older apps.txt read); the List home's places shown, hidden and moved and kept; apps in one folder on Cards, List and Tiles.\n");
}
static void i_tests(void) {
    i_home_places_tests();
    i_playroom_hidden_tests();
    i_lib_state_tests();
    i_arcade_tests();
    i_board_tests();
    i_saver_pics_tests();
    i_batreport_tests();
    i_remote_tests();
    i_mario_tests();
    i_nos_tests();
    sg_tests();
    i_bootlogo_tests();
    i_tape_tests();
}

/* screenshots */
static void i_shot(const char *dir, const char *name, const char *look, const char *tag) {
    char p[600]; frame(0); snprintf(p, sizeof p, "%s/%s-%s-%s.ppm", dir, name, look, tag); shot_now(p);
}
static void i_shots(const char *dir, const char *tag) {
    char p[600]; snprintf(p, sizeof p, "mkdir -p '%s'", dir); system(p);
    au_library();
    for (int look = 0; look < 2; look++) {
        const char *lk = look ? "light" : "dark";
        au_apply(look, 0, 0);
        int pal0 = arc_opt.pal, fx0 = arc_opt.fx;
        arc_opt.pal = 0; arc_opt.fx = ARC_FX_NONE;
        b9_arcade_game(true); au_settle();
        i_shot(dir, "arcade-menu", lk, tag);
        arc_pal_cb(NULL); au_settle();
        i_shot(dir, "arcade-colours", lk, tag);
        lv_obj_send_event(lv_obj_get_parent(arc_sw[7]), LV_EVENT_CLICKED, NULL); au_settle();
        i_shot(dir, "arcade-colours-red", lk, tag);
        arc_menu_close(); au_settle();
        static const char *const fxn[ARC_FX_N] = { "sharp", "grid", "scanlines" };
        for (int m = 0; m < ARC_FX_N; m++) {
            arc_opt.fx = m; arc_blit(); frame(17);
            snprintf(p, sizeof p, "arcade-game-red-%s", fxn[m]); i_shot(dir, p, lk, tag);
        }
        arc_opt.pal = 11; gb_palette(11); gb_frame(0, true); arc_opt.fx = ARC_FX_NONE; arc_blit(); frame(17);
        i_shot(dir, "arcade-game-grey", lk, tag);
        while (npages > 1) { page_pop(); frame(300); }
        arc_opt.pal = pal0; arc_opt.fx = fx0; gb_palette(pal0);
        au_reset();
        /* Sound > DAC, NOS off then on */
        au_apply(look, 0, 0);
        int nos0 = global_settings.sloppy_dac_nos;
        for (int on = 0; on < 2; on++) {
            global_settings.sloppy_dac_nos = on;
            dac_page(); au_settle();
            lv_obj_t *dac = find_label(pages[npages - 1], "NOS");
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            lv_obj_update_layout(b); lv_area_t la, ba; lv_obj_get_coords(dac, &la); lv_obj_get_coords(b, &ba);
            lv_obj_scroll_to_y(b, lv_obj_get_scroll_y(b) + la.y1 - ba.y1 - 120, LV_ANIM_OFF); frame(300);
            i_shot(dir, on ? "settings-sound-dac-nos-on" : "settings-sound-dac", lk, tag);
            while (npages > 1) { page_pop(); frame(300); }
        }
        global_settings.sloppy_dac_nos = nos0;
        au_reset();
        /* the splash: the poster, then your boot logo */
        au_apply(look, 0, 0);
        remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP);
        splash_build(); frame(0); i_shot(dir, "splash-wordmark", lk, tag); i_splash_gone();
        bootlogo_root = FAKE_CARD; mkdir(I_LOGO); i_put(I_LOGO "/My logo.png", 3000); i_bootlogo_after_boot();
        splash_build(); frame(0); i_shot(dir, "splash-bootlogo", lk, tag); i_splash_gone();
        remove(I_LOGO "/My logo.png"); i_bootlogo_after_boot(); bootlogo_root = "";
        au_reset();
    }
    au_library_done();
}
