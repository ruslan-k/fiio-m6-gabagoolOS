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
    sound_page(); frame(300);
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
    page_pop(); frame(300); sound_page(); frame(300);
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
    assert(find_label(pages[npages - 1], "DAC filter"));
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
static void i_splash_gone(void) { splash_fade_out(); for (int i = 0; i < 125; i++) frame(20); assert(!splash); }
static bool i_stamp_has(const char *s) {
    char b[600] = ""; int fd = open(BOOTLOGO_STAMP, O_RDONLY); if (fd < 0) return false;
    ssize_t n = read(fd, b, sizeof b - 1); sim_close(fd); if (n > 0) b[n] = 0; return strstr(b, s) != NULL;
}
#define I_LOGO FAKE_CARD "/Bootlogo"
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
    i_bootlogo_after_boot();
    assert(!strcmp(test_wall_in, I_LOGO "/My logo.png") && i_exists(BOOTLOGO_CACHE) && i_stamp_has(I_LOGO "/My logo.png 3000 "));
    /* the next start: the picture, in the middle, nothing decoded */
    splash_build(); frame(0);
    assert(bootlogo_px && lv_image_get_src(splash_word) == &bootlogo_dsc && bootlogo_dsc.header.w == 300 && bootlogo_dsc.header.h == 150);
    {   lv_area_t a; lv_obj_update_layout(splash_word); lv_obj_get_coords(splash_word, &a);
        assert(a.x1 == (W - 300) / 2 && a.y1 == (H - 150) / 2); }
    i_splash_gone();
    assert(!bootlogo_px);                /* let go with the splash */
    /* the same picture: nothing to make */
    test_wall_in[0] = 0; i_bootlogo_after_boot(); assert(!test_wall_in[0]);
    /* changed (another size): made again, the stamp says which */
    i_put(I_LOGO "/My logo.png", 5000);
    splash_build(); frame(0); assert(!bootlogo_px); i_splash_gone();   /* not this one any more */
    i_bootlogo_after_boot();
    assert(!strcmp(test_wall_in, I_LOGO "/My logo.png") && i_stamp_has(I_LOGO "/My logo.png 5000 "));
    /* Customization > Start picture says which, and when */
    assert(!strcmp(set_v_bootlogo(), "Your picture"));
    bootlogo_page(); frame(300);
    assert(has_text(pages[npages - 1], "My logo.png") && has_text(pages[npages - 1], "Shows from now on"));
    page_pop(); frame(300);
    i_put(I_LOGO "/My logo.png", 6000);
    bootlogo_page(); frame(300);
    assert(has_text(pages[npages - 1], "Shows from the next start"));
    page_pop(); frame(300);
    bootlogo_last = -1;
    bootlogo_page(); frame(300);
    assert(has_text(pages[npages - 1], "Couldn't use it. Try a smaller picture, under 2000 pixels on its longest side"));
    shot("start-picture-refused.ppm");
    page_pop(); frame(300);
    bootlogo_last = 0;
    /* emptied: forgotten, the poster back */
    remove(I_LOGO "/My logo.png"); remove(I_LOGO "/._My logo.png"); remove(I_LOGO "/zz.jpg"); remove(I_LOGO "/notes.txt");
    i_bootlogo_after_boot();
    assert(!i_exists(BOOTLOGO_CACHE) && !i_exists(BOOTLOGO_STAMP));
    splash_build(); frame(0); assert(!bootlogo_px && lv_image_get_src(splash_word) == &splash_art_dsc); i_splash_gone();
    assert(!strcmp(set_v_bootlogo(), "Built-in"));
    bootlogo_page(); frame(300);
    assert(has_text(pages[npages - 1], "Built-in") && has_text(pages[npages - 1], "folder called Bootlogo"));
    page_pop(); frame(300);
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
    usb_screen_page(); frame(300); assert(has_text(pages[npages - 1], "Your picture from the USBlogo folder")); page_pop(); frame(300);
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
            for (int r = 0; r < bd_nrows; r++) { lv_area_t ra; lv_obj_get_transformed_area(bd_rows[r].obj, &ra, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE); assert(!lv_area_is_on(&a, &ra)); }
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
    assert(npages == n0 && !strcmp(lib_state_words(), "Your library could not load. Settings > Library > Update database reads it again."));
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
            sound_page(); au_settle();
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
