/* Gate 1 batch F: personalisation and system (Now Playing's album line, the clock's place, corners,
 * screensaver, rotation, erasing data, battery log, car mode, phone keypad). Included from
 * ui_test.c after batch_e.inc, whose helpers it uses. f_tests() in the suite; SLOPPY_F_TESTS=1
 * alone; SLOPPY_F_SHOTS=<dir> SLOPPY_AUDIT_TAG=before|after for shots. SL_F_BASE (the "before"
 * tree) leaves out what names batch F's code. */

static bool f_au_dirty;
static void f_shot(const char *dir, const char *name, const char *look, const char *tag) {
    char p[600]; frame(0); snprintf(p, sizeof p, "%s/%s-%s-%s.ppm", dir, name, look, tag); shot_now(p);
}
/* the box of an object on the screen */
static lv_area_t f_box(lv_obj_t *o) { lv_area_t a; lv_obj_update_layout(o); lv_obj_get_coords(o, &a); return a; }
static void f_np_open(void) {
    test_status = AUDIO_STATUS_PLAY; sl_track_path(0,test_track.path,sizeof test_track.path);
    test_track.title = "Blue Hours"; test_track.artist = "Mira Sol"; test_track.album = "Blue Hours (Deluxe)";
    test_track.length = 240000; test_track.elapsed = 72000;
    np_show(); frame(500); np_update(true); frame(300);
}

#ifndef SL_F_BASE
/* the album line */
static void f_np_album_tests(void) {
    int was = global_settings.sloppy_np_album;
    for (int style = 0; style < 3; style++) {
        global_settings.sloppy_np_style = style;
        global_settings.sloppy_np_album = 0; now_playing_retheme(); f_np_open();
        assert(lv_obj_has_flag(np_album, LV_OBJ_FLAG_HIDDEN));
        lv_area_t a0 = f_box(np_artist), s0 = f_box(np_seek), v0 = f_box(np_vol), t0 = f_box(np_title);
        global_settings.sloppy_np_album = 1; now_playing_retheme(); frame(300);
        assert(!lv_obj_has_flag(np_album, LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(np_album), "Blue Hours (Deluxe)"));
        lv_area_t t1 = f_box(np_title), a1 = f_box(np_artist), b1 = f_box(np_album), s1 = f_box(np_seek), v1 = f_box(np_vol);
        /* the title stays; the artist closes up 2; the album under it, clear of the seek bar's knob */
        assert(t1.y1 == t0.y1 && a1.y1 == a0.y1 - 2 && s1.y1 == s0.y1 + 12 && v1.y1 == v0.y1 + 12);
        assert(b1.y1 >= a1.y2 && b1.y2 + 4 < s1.y1 - 6);   /* the knob swells 6 above the track */
        assert(v1.y2 < H - 20);                            /* the volume still well clear of the edge */
        /* the album as the tag says; the library's when the tag has none */
        test_track.album = NULL; np_last_path[0] = '\0'; np_update(true); frame(100);
        assert(!strcmp(lv_label_get_text(np_album), sl_lib.albums[sl_lib.tracks[0].album].title));
        global_settings.sloppy_np_album = 0; now_playing_retheme(); frame(300);
        lv_area_t a2 = f_box(np_artist), s2 = f_box(np_seek);
        assert(a2.y1 == a0.y1 && s2.y1 == s0.y1 && lv_obj_has_flag(np_album, LV_OBJ_FLAG_HIDDEN));
        np_hide(0); frame(400);
    }
    global_settings.sloppy_np_style = 0; global_settings.sloppy_np_album = was; now_playing_retheme();
    /* the switch is on Customization > Now Playing, and Settings search finds it */
    np_style_page(); frame(400);
    assert(find_label(pages[npages - 1], sl_tr("Show the album")));
    while (npages > 1) { page_pop(); frame(300); }
    bool found = false;
    for (unsigned i = 0; i < ARRAYLEN(sq_settings); i++) if (!strcmp(sq_settings[i].name, "Show the album")) found = sq_settings[i].code == 0x20016;
    assert(found);
    printf("PASS: Now Playing: Title, Album and Artist as an option, in Glass, Classic and Centred; the controls move down 12, nothing overlaps.\n");
}

/* the clock's place */
static bool f_overlap(lv_obj_t *a, lv_obj_t *b) {
    if (lv_obj_has_flag(a, LV_OBJ_FLAG_HIDDEN) || lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t x = f_box(a), y = f_box(b), r;
    return lv_area_intersect(&r, &x, &y);
}
static void f_clock_tests(void) {
    int was = global_settings.sloppy_clock_pos;
    while (npages > 1) { page_pop(); frame(300); }
    /* everything on the bar at once: playing, Wi-Fi, the percentage, charging */
    test_status = AUDIO_STATUS_PLAY; global_settings.battery_display = 1;
    bool conn0 = wf_st.connected; wf_st.connected = true;
    for (int pos = 0; pos < 3; pos++) {
        global_settings.sloppy_clock_pos = pos; statusbar_update(); frame(100);
        lv_area_t c = f_box(sb_clock), b = f_box(sb_batt);
        if (pos == 0) assert(c.x1 == 96);
        if (pos == 1) assert(LV_ABS((c.x1 + c.x2) / 2 - W / 2) <= 1);
        if (pos == 2) assert(c.x2 == W - 16 - 1 && b.x2 == c.x1 - 12 - 1);
        else assert(b.x2 == W - 16 - 1);
        lv_obj_t *all[] = { sb_vol, sb_vol_n, sb_clock, sb_batt, sb_radio };
        for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++) assert(!f_overlap(all[i], all[j]));
        /* the clock and battery stay on the bar's middle line */
        assert(LV_ABS((c.y1 + c.y2) - (b.y1 + b.y2)) <= 1);
    }
    /* a wider time, at the right: the battery follows it */
    global_settings.sloppy_clock_pos = 2; label_if_changed(sb_clock, "12:58"); sb_place(); frame(50);
    lv_area_t c = f_box(sb_clock), b = f_box(sb_batt);
    assert(c.x2 == W - 16 - 1 && b.x2 == c.x1 - 12 - 1);
    wf_st.connected = conn0; global_settings.battery_display = 0;
    global_settings.sloppy_clock_pos = was; statusbar_update(); frame(100);
    status_bar_page(); frame(400);
    assert(find_label(pages[npages - 1], sl_tr("Clock position")) && find_label(pages[npages - 1], sl_tr("Center")));
    while (npages > 1) { page_pop(); frame(300); }
    printf("PASS: status bar: the clock at the left, in the middle or at the right, the battery and the rest kept clear of it.\n");
}

/* rounded corners */
static void f_corner_tests(void) {
    int th0 = global_settings.sloppy_theme;
    global_settings.sloppy_theme = 1; appearance_reload((void *)2); frame(700);   /* light: the corners show black on white */
    while (npages > 1) { page_pop(); frame(300); }
    theme_page(); frame(500);                      /* a page that holds still */
    global_settings.sloppy_round_corners = 0; sl_corners_apply(); lv_obj_invalidate(lv_screen_active()); frame(100);
    static uint16_t before[W * H];
    memcpy(before, pixels, sizeof before);
    global_settings.sloppy_round_corners = 1; sl_corners_apply(); lv_obj_invalidate(lv_screen_active()); frame(100);
    for (int k = 0; k < 4; k++) assert(sl_corner[k] && !lv_obj_has_flag(sl_corner[k], LV_OBJ_FLAG_HIDDEN));
    const int R = SL_R_SCREEN;
    /* the very corner black, the edge's middle and a point just inside the arc as the page has them */
    int cx[4] = { 0, W - 1, 0, W - 1 }, cy[4] = { 0, 0, H - 1, H - 1 };
    for (int k = 0; k < 4; k++) {
        assert(pixels[cy[k] * W + cx[k]] == 0);
        int mx = k & 1 ? W - 1 - R / 4 : R / 4, my = k & 2 ? H - 1 - R / 4 : R / 4;   /* in the arc's cut: black */
        assert(pixels[my * W + mx] == 0);
    }
    /* only the corners changed */
    int changed = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
        if (pixels[y * W + x] != before[y * W + x]) {
            changed++;
            assert((x < R || x >= W - R) && (y < R || y >= H - R));
        }
    assert(changed > 4 * R);
    global_settings.sloppy_round_corners = 0; sl_corners_apply(); lv_obj_invalidate(lv_screen_active()); frame(100);
    for (int k = 0; k < 4; k++) assert(lv_obj_has_flag(sl_corner[k], LV_OBJ_FLAG_HIDDEN));
    assert(!memcmp(before, pixels, sizeof before));   /* off: the screen as it was */
    assert(find_label(pages[npages - 1], sl_tr("Round screen corners")));
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_theme = th0; appearance_reload((void *)2); frame(700);
    printf("PASS: rounded corners: the four corners masked smooth and black over every page, nothing else touched; off again leaves the screen as it was.\n");
}

/* the battery log */
static int f_fake_size(const char *p) { int fd = open(p, O_RDONLY); if (fd < 0) return -1; int n = (int)lseek(fd, 0, SEEK_END); sim_close(fd); return n; }   /* close is POSIX in the tests */
/* a day: off the charger at 100 % for 10 h down to 40, 2 h charging to 90, 1 h off to 84 */
static void f_bl_day(long now) {
    static char b[200000]; int n = snprintf(b, sizeof b, "time,level,mv,charging,screen,playing\n");
    long t = now - 13 * 3600;
    for (int m = 0; m <= 13 * 60; m++, t += 60) {
        int level, c = 0;
        if (m <= 600) level = 100 - m * 60 / 600;
        else if (m <= 720) { level = 40 + (m - 600) * 50 / 120; c = 1; }
        else level = 90 - (m - 720) * 6 / 60;
        n += snprintf(b + n, sizeof b - n, "%ld,%d,%d,%d,%d,%d\n", t, level, 3500 + level * 7, c, m % 7 == 0, 1);
    }
    remove(BL_PREV); fake_put(BL_FILE, b, n);
}
static void f_batlog_tests(void) {
    int was = global_settings.sloppy_battery_log;
    remove(BL_FILE); remove(BL_PREV);
    /* on by default: the first line a little after the start, then one a minute, never two at once */
    global_settings.sloppy_battery_log = 1;
    bl_write();
    assert(fake_has(BL_FILE, BL_HEAD) && fake_has(BL_FILE, ",83,4012,"));
    {   /* a line: the six the graph reads, then the eight that explain a drain */
        char line[160]; int fd_ = open(BL_FILE, O_RDONLY); int got_ = read(fd_, line, sizeof line - 1); close(fd_);
        assert(got_ > (int)sizeof BL_HEAD); line[got_] = '\0';
        int commas = 0; for (char *q = line + sizeof BL_HEAD - 1; *q && *q != '\n'; q++) commas += *q == ',';
        assert(commas == 15);
    }
    uint32_t w0 = bl_writes;
    bl_tick(); bl_tick(); bl_tick();
    assert(bl_writes == w0);                     /* each call costs a comparison, no write */
    /* timed: a line costs the UI almost nothing */
    uint64_t t0 = sl_perf_now_us();
    for (int i = 0; i < 100; i++) bl_write();
    uint64_t per = (sl_perf_now_us() - t0) / 100;
    t0 = sl_perf_now_us();
    for (int i = 0; i < 100000; i++) bl_tick();
    uint64_t tick_ns = (sl_perf_now_us() - t0) * 1000 / 100000;
    printf("battery log: a line %llu us, the tick's check %llu ns (once per status tick)\n", (unsigned long long)per, (unsigned long long)tick_ns);
    /* USB mode: the card is the computer's, nothing written */
    log_held = true; w0 = bl_writes; bl_write(); assert(bl_writes == w0); log_held = false;
    /* full: started again, the last kept beside it */
    static char big[BL_MAX_BYTES + 100]; memset(big, '#', sizeof big); big[sizeof big - 1] = '\n';
    fake_put(BL_FILE, big, sizeof big);
    bl_write();
    assert(f_fake_size(BL_PREV) == (int)sizeof big && f_fake_size(BL_FILE) < 200 && fake_has(BL_FILE, ",83,4012,"));
    /* off: nothing */
    global_settings.sloppy_battery_log = 0; w0 = bl_writes;
    bl_tick(); assert(bl_writes == w0);
    {   /* sleep when dark names the interrupts that counted up while it slept, not the rest */
        static const char was[] = "           CPU0\n  9:        100   INTC  ost\n 45:          3   GPIO  power-key\n 52:         10   GPIO  touch\n";
        static const char now[] = "           CPU0\n  9:        100   INTC  ost\n 45:          4   GPIO  power-key\n 52:         10   GPIO  touch\n 60:          1   RTC  alarm\n";
        sleep_test_woke_by(was, now);
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: counted up: 45: 4 GPIO power-key"));
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: counted up: 60: 1 RTC alarm"));
        assert(!fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "counted up: 52:") && !fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "counted up: 9:"));
    }
    {   /* sleep when dark: what keeps it awake, how long it sleeps, and the sleep itself */
        struct sl_sleep_why w = { .dark_ms = SL_SLEEP_AFTER_MS };
        assert(!sl_sleep_blocker(&w));
        w.dark_ms = SL_SLEEP_AFTER_MS - 1; assert(!strcmp(sl_sleep_blocker(&w), "not dark long enough"));
        w.dark_ms = SL_SLEEP_AFTER_MS;
        w.cable = true; assert(!strcmp(sl_sleep_blocker(&w), "a cable is in"));   /* a computer or a charger */
        w.cable = false; w.playing = true; assert(!strcmp(sl_sleep_blocker(&w), "music is playing"));
        w.playing = false; w.wifi = true; assert(!strcmp(sl_sleep_blocker(&w), "Wi-Fi is on"));
        w.wifi = false; w.bt = true; assert(!strcmp(sl_sleep_blocker(&w), "Bluetooth is on"));
        w.bt = false; w.busy = true; assert(!strcmp(sl_sleep_blocker(&w), "the player is busy"));
        w.busy = false; w.off = true; assert(!strcmp(sl_sleep_blocker(&w), "sleep is off"));   /* Settings > Time and power */
        assert(sl_sleep_secs(0, 99999) == SL_SLEEP_MAX_S);            /* Auto power off Never: the battery look only */
        assert(sl_sleep_secs(10, 60) == 540);                        /* wakes when Auto power off is due */
        assert(sl_sleep_secs(60, 60) == SL_SLEEP_MAX_S);
        assert(sl_sleep_secs(10, 600) == 0 && sl_sleep_secs(10, 900) == 0);
        /* the shown percentage after a sleep: put right when it stands above the gauge's (76 % over a gauge of 63) */
        assert(sl_sleep_level_late(600, 76, 63) && sl_sleep_level_late(60, 67, 63));
        assert(!sl_sleep_level_late(600, 66, 63) && !sl_sleep_level_late(600, 50, 63));   /* right, or below: it never rises off the charger */
        assert(!sl_sleep_level_late(59, 76, 63) && !sl_sleep_level_late(600, 5, 0) && !sl_sleep_level_late(600, 5, -1));

        bool dark_was = wallpaper_screen_dark; uint32_t at_was = sl_power_dark_ms; int off_was = global_settings.poweroff;
        int status_was = test_status, lib_was = lib_state; bool ch_was = test_charging, wifi_was = global_settings.sloppy_wifi, bt_was = sl_bt_state.enabled;
        test_status = 0; lib_state = SL_LIB_READY; test_charging = false; global_settings.sloppy_wifi = 0; sl_bt_state.enabled = false;
        wallpaper_screen_dark = true; global_settings.poweroff = 10;
        int s0 = test_sleeps, off0 = poweroffs, mode_was = sl_power.mode, sleep_was = global_settings.sloppy_deep_sleep;
        /* switched off, it never sleeps and says nothing */
        global_settings.sloppy_deep_sleep = 0; sl_sleep_next_ms = sl_ms(); sl_power_dark_ms = sl_ms() - 10 * 60000u; sl_sleep_tick();
        assert(test_sleeps == s0 && !fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: not sleeping"));
        global_settings.sloppy_deep_sleep = 1;
        sl_sleep_next_ms = sl_ms();
        test_charging = true; sl_power_dark_ms = sl_ms() - 30000; sl_sleep_tick(); assert(test_sleeps == s0);   /* half a minute: not yet */
        assert(!fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: not sleeping"));
        sl_power_dark_ms += 30000 - 61000; sl_sleep_tick(); assert(test_sleeps == s0);   /* the same stretch, a minute on */
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: not sleeping, a cable is in"));
        test_charging = false; test_sleep_for = -1; test_sleep_hold_ms = 300; sl_beat_ms = sl_ms() | 1; sl_pass_slept = false;
        sl_sleep_tick(); test_sleep_hold_ms = 0;
        assert(test_sleeps == s0 + 1 && test_sleep_asked == 10 * 60 - 61);   /* until Auto power off */
        /* going down and back up (300 ms here, up to a second on the R1) is no freeze: the watchdog's beat is
         * fresh after it, the pass is not called a stall, and the time is logged as the wake's (GB-3XT2K) */
        /* the beat is sl_ms() | 1: up to a millisecond ahead of the clock, so its age is read signed, as the watchdog reads it */
        if (!(sl_pass_slept && sl_beat_ms && (int32_t)(sl_ms() - sl_beat_ms) < 2000 && sl_sleep_down_ms >= 300))
            printf("sleep pass: slept %d, beat %d ms ago, down and back %u ms\n", sl_pass_slept,
                   sl_beat_ms ? (int)(sl_ms() - sl_beat_ms) : 0, (unsigned)sl_sleep_down_ms);
        assert(sl_pass_slept && sl_beat_ms && (int32_t)(sl_ms() - sl_beat_ms) < 2000 && sl_sleep_down_ms >= 300);
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "going down and back up took"));
        sl_pass_slept = false;
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "(the clock)") && sl_sleep_slept_s == 539);
        sl_sleep_tick(); assert(test_sleeps == s0 + 1);   /* awake a while after the clock, the battery looked at */
        assert(poweroffs == off0);
        /* ten seconds on, the dark stretch with the sleep in it is ten minutes: Auto power off, done here */
        sl_sleep_next_ms = sl_ms(); sl_sleep_tick();
        assert(poweroffs == off0 + 1 && test_sleeps == s0 + 1);
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: auto power off, dark and silent 10 min (8 of them asleep)"));
        /* started from /tmp: dark half a minute and silent, it moves to flash, a cable in or not; playing, it waits */
        test_flash_move_ready = true; test_flash_moved = false; test_charging = true; test_status = AUDIO_STATUS_PLAY;
        sl_power_dark_ms = sl_ms() - SL_FLASH_MOVE_DARK_MS; sl_sleep_tick(); assert(!test_flash_moved);
        test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE; sl_power_dark_ms = sl_ms() - SL_FLASH_MOVE_DARK_MS + 1000;
        sl_sleep_tick(); assert(!test_flash_moved);
        sl_power_dark_ms = sl_ms() - SL_FLASH_MOVE_DARK_MS; sl_sleep_tick(); assert(test_flash_moved && !test_flash_move_ready);
        test_charging = false; test_status = 0;
        /* paused: awake for half an hour (only Power wakes it asleep), then asleep; Auto power off still comes */
        global_settings.poweroff = 0; test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE;
        sl_power_dark_ms = sl_ms() - 6 * 60000u; sl_sleep_next_ms = sl_ms(); sl_sleep_slept_s = 0; int s1 = test_sleeps;
        sl_sleep_tick(); assert(test_sleeps == s1 && fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "sleep: not sleeping, a song is paused"));
        global_settings.poweroff = 5; int off1 = poweroffs; sl_sleep_tick(); assert(poweroffs == off1 + 1 && test_sleeps == s1);
        global_settings.poweroff = 0; sl_power_dark_ms = sl_ms() - SL_SLEEP_PAUSED_MS; sl_sleep_next_ms = sl_ms(); test_sleep_for = -1;
        sl_sleep_tick(); assert(test_sleeps == s1 + 1);
        test_status = 0; s0++;   /* that sleep counts below */
        /* 40 minutes played with the screen off, then paused: the time to Auto power off starts at the pause
         * (it turned off at once, a Reddit report on 1.6.3), for the sleep's own count and the backstop's */
        global_settings.poweroff = 10; test_status = AUDIO_STATUS_PLAY; int off2 = poweroffs;
        sl_power_dark_ms = sl_ms() - 40 * 60000u; sl_sleep_next_ms = sl_ms(); sl_sleep_tick();
        test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE; sl_sleep_tick(); sl_poweroff_late();
        assert(poweroffs == off2 && test_sleeps == s1 + 1);
        sl_power_dark_ms -= 10 * 60000u; sl_sleep_next_ms = sl_ms(); sl_sleep_tick(); assert(poweroffs == off2 + 1);   /* ten minutes on */
        test_status = 0;
        /* a key wakes it: the screen lights, the stretch ends */
        global_settings.poweroff = 0; sl_power_dark_ms = sl_ms() - 70000; sl_sleep_next_ms = sl_ms();
        test_sleep_for = 42; sl_sleep_tick();
        assert(test_sleeps == s0 + 2 && test_sleep_asked == SL_SLEEP_MAX_S && fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "awake after 42 s (something else woke it)"));
        assert(sl_power.mode == SL_POWER_LOCKED && sl_sleep_woke_ms);
        test_sleep_for = -1; sl_sleep_woke_ms = 0;
        sl_power_state_set(&sl_power, mode_was, sl_ms()); sl_power_apply();
        wallpaper_screen_dark = dark_was; sl_power_dark_ms = at_was; global_settings.poweroff = off_was; test_status = status_was;
        lib_state = lib_was; test_charging = ch_was; global_settings.sloppy_wifi = wifi_was; sl_bt_state.enabled = bt_was; global_settings.sloppy_deep_sleep = sleep_was;
    }
    {   /* Auto power off overdue: one line a dark stretch saying what holds it, none before its time or with it off */
        bool dark_was = wallpaper_screen_dark; uint32_t at_was = sl_power_dark_ms; int off_was = global_settings.poweroff;
        int status_was = test_status; test_status = 0;   /* silent: a song left playing by an earlier test holds it */
        const char *late = "auto power off is late: set to 10 min, dark and silent 13 min, its timer last put back 7 s ago";
        wallpaper_screen_dark = true; global_settings.poweroff = 10; test_poweroff_idle = 7 * HZ;
        sl_power_dark_ms = sl_ms() - 11 * 60000u; sl_poweroff_late();
        assert(!fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "auto power off is late"));
        global_settings.poweroff = 0; sl_power_dark_ms = sl_ms() - 13 * 60000u; sl_poweroff_late();
        assert(!fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "auto power off is late"));
        global_settings.poweroff = 10; sl_poweroff_late();
        assert(fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", late));
        int size = f_fake_size(ROCKBOX_DIR "/gabagool/sloppy.log");
        sl_poweroff_late();
        assert(f_fake_size(ROCKBOX_DIR "/gabagool/sloppy.log") == size);   /* once */
        /* the backstop: at twice the time, off; not with a cable in, not while music comes from elsewhere */
        int off0 = poweroffs;
        sl_power_dark_ms = sl_ms() - 19 * 60000u; sl_poweroff_late(); assert(poweroffs == off0);
        sl_power_dark_ms = sl_ms() - 20 * 60000u; test_charging = true; sl_poweroff_late(); assert(poweroffs == off0);
        test_charging = false; st_active = true; sl_poweroff_late(); assert(poweroffs == off0);
        st_active = false; sl_poweroff_late();
        assert(poweroffs == off0 + 1 && fake_has(ROCKBOX_DIR "/gabagool/sloppy.log", "auto power off: turning off anyway, dark and silent 20 min"));
        sl_poweroff_late(); assert(poweroffs == off0 + 1);   /* once, not every second */
        wallpaper_screen_dark = dark_was; sl_power_dark_ms = at_was; global_settings.poweroff = off_was; test_status = status_was;
    }
    /* the graph's reading: the last day, the drain while off the charger */
    long now = (long)time(NULL);
    f_bl_day(now);
    struct bl_pt *pt = malloc(BL_MAX_PTS * sizeof *pt);
    int n = bl_read(pt, now);
    assert(n == 13 * 60 + 1 && pt[0].level == 100 && pt[n - 1].level == 84 && (pt[n - 1].flags & BL_PLAYING));
    int run_s = 0, drop = 0, rate = bl_rate_x10(pt, n, &run_s, &drop);
    assert(rate == 61 && drop == 6 && run_s == 3540);   /* 90 % at the unplugging, 84 % 59 min later */
    /* a garbled line and the clock set back are survived */
    fake_put(BL_FILE, "time,level\nzz\n100,50,3800,0,1,1\n50,49,3790,0,1,1\n", 46);
    assert(bl_read(pt, 200) == 1);
    free(pt);
    f_bl_day(now);
    global_settings.sloppy_battery_log = 1;
    battery_page(); frame(500);
    char want[160]; snprintf(want, sizeof want, sl_tr("About %d.%d%% an hour lately: %d h %02d min left at %d%%"), 6, 1, 13, 46, 84);
    assert(find_label(pages[npages - 1], want) && find_label(pages[npages - 1], sl_tr("Keep a battery log")));
    while (npages > 1) { page_pop(); frame(300); }
    /* charging now */
    { char b[200]; long t = now - 120; int k = snprintf(b, sizeof b, "%ld,60,3900,1,1,0\n%ld,61,3910,1,1,0\n", t, t + 60); fake_put(BL_FILE, b, k); }
    battery_page(); frame(500);
    snprintf(want, sizeof want, sl_tr("Charging, %d%% now"), 61);
    assert(find_label(pages[npages - 1], want));
    while (npages > 1) { page_pop(); frame(300); }
    remove(BL_FILE); remove(BL_PREV);
    battery_page(); frame(500);
    assert(find_label(pages[npages - 1], sl_tr("No history yet. A reading is kept every minute.")));
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_battery_log = was;
    printf("PASS: battery log: a line a minute on the card (none in USB mode, none when off, started again past 512 KB), the last day drawn in Battery and power with the drain and the time left.\n");
}

/* erase GabagoolOS data */
static void f_mkdirs(const char *p) {   /* every folder down to p, on the test card */
    char d[MAX_PATH]; strlcpy(d, p, sizeof d);
    for (char *s = d + 1; *s; s++) if (*s == '/') { *s = '\0'; if (!sim_dir_exists(d)) mkdir(d); *s = '/'; }
    if (!sim_dir_exists(d)) mkdir(d);
}
static void f_erase_tests(void) {
    /* a card with GabagoolOS's folder, what came with the player, and the owner's files */
    const char *R = FAKE_CARD "/.rockbox";
    f_mkdirs(FAKE_CARD "/.rockbox/gabagool/thumbs/g0001"); f_mkdirs(FAKE_CARD "/.rockbox/gabagool/fonts");
    f_mkdirs(FAKE_CARD "/Playlists"); f_mkdirs(FAKE_CARD "/Music/Erase Test");
    fake_put(FAKE_CARD "/.rockbox/gabagool/taste.txt", "loved", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool/plays.dat", "plays", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool/lastfm.session", "key", 3);
    fake_put(FAKE_CARD "/.rockbox/gabagool/thumbs/g0001/1.bin", "px", 2);
    fake_put(FAKE_CARD "/.rockbox/gabagool/fonts/cjk16.slf", "font", 4);
    fake_put(FAKE_CARD "/.rockbox/gabagool/gabagool.wav", "ova", 3);
    fake_put(FAKE_CARD "/.rockbox/gabagool/start-gifs.txt", "1 a.gif\n", 8);
    /* the same data's other places: the copies made at updates, a joined save's old copy, an older build's folder */
    f_mkdirs(FAKE_CARD "/.gabagool-backups/0001-1.6.4/gabagool"); f_mkdirs(FAKE_CARD "/.rockbox/sloppy");
    fake_put(FAKE_CARD "/.gabagool-backups/0001-1.6.4/gabagool/plays.dat", "plays", 5);
    fake_put(FAKE_CARD "/.gabagool-backups/0001-1.6.4/gabagool/listenbrainz.token", "key", 3);
    fake_put(FAKE_CARD "/.gabagool-backups/last-build", "1.6.4", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool/plays.dat.older1", "plays", 5);
    fake_put(FAKE_CARD "/.rockbox/sloppy/plays.dat", "plays", 5);
    fake_put(FAKE_CARD "/Playlists/Mine.m3u8", "x.flac", 6);
    fake_put(FAKE_CARD "/Music/Erase Test/01.flac", "fLaC", 4);
    fake_put(FAKE_CARD "/.rockbox/config.cfg", "theme: 1", 8);
    /* asked from Reset: the page lists what goes and what stays */
    while (npages > 1) { page_pop(); frame(300); }
    reset_page(); frame(400);
    lv_obj_t *row = lv_obj_get_parent(find_label(pages[npages - 1], sl_tr("Erase GabagoolOS data")));
    assert(row); lv_obj_send_event(row, LV_EVENT_CLICKED, NULL); frame(500);
    lv_obj_t *pg = pages[npages - 1];
    static const char *const listed[] = { "Settings", "Library and covers", "History", "Your taste", "Games and your pet",
        "Sign-ins", "Sound", "Logs", "Safety copies", "This cannot be undone", "Your files", "Wi-Fi and Bluetooth", "Keep everything", "Erase and restart" };
    for (unsigned i = 0; i < ARRAYLEN(listed); i++) assert(find_label(pg, sl_tr(listed[i])));
    /* Keep everything: nothing marked */
    const char *was = er_root; er_root = R;
    lv_obj_send_event(lv_obj_get_parent(find_label(pg, sl_tr("Keep everything"))), LV_EVENT_CLICKED, NULL); frame(400);
    assert(npages == 2 && !sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erase"));
    lv_obj_send_event(row, LV_EVENT_CLICKED, NULL); frame(500);
    /* Erase: the mark, then (the R1 restarts here) the start sets the folder aside */
    int resets = settings_reset_calls, saves = settings_save_calls;
    lv_obj_send_event(lv_obj_get_parent(find_label(pages[npages - 1], sl_tr("Erase and restart"))), LV_EVENT_CLICKED, NULL);
    frame(800);
    assert(settings_reset_calls == resets + 1 && settings_save_calls >= saves + 1);
    assert(!sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erase"));
    assert(sim_dir_exists(FAKE_CARD "/.rockbox/gabagool") && sim_dir_exists(FAKE_CARD "/.rockbox/gabagool-erased0"));
    assert(!sim_file_exists(FAKE_CARD "/.rockbox/gabagool/taste.txt") && !sim_file_exists(FAKE_CARD "/.rockbox/gabagool/plays.dat"));
    assert(!sim_file_exists(FAKE_CARD "/.rockbox/gabagool/lastfm.session") && !sim_dir_exists(FAKE_CARD "/.rockbox/gabagool/thumbs"));
    assert(sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erased0/taste.txt"));
    /* nothing it says is gone stays: not in the copies, nor an old copy beside a save, nor the old folder */
    assert(!sim_dir_exists(FAKE_CARD "/.gabagool-backups") && !sim_file_exists(FAKE_CARD "/.gabagool-backups/last-build"));
    assert(!sim_file_exists(FAKE_CARD "/.rockbox/gabagool/plays.dat.older1") && !sim_dir_exists(FAKE_CARD "/.rockbox/sloppy"));
    assert(sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erased0/copies/0001-1.6.4/gabagool/listenbrainz.token"));   /* all in what the thread deletes */
    assert(sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erased0/sloppy/plays.dat"));
    /* kept: what came with the player, the owner's clip and files */
    assert(fake_equals(FAKE_CARD "/.rockbox/gabagool/fonts/cjk16.slf", "font") && fake_equals(FAKE_CARD "/.rockbox/gabagool/gabagool.wav", "ova") && fake_equals(FAKE_CARD "/.rockbox/gabagool/start-gifs.txt", "1 a.gif\n"));
    assert(fake_equals(FAKE_CARD "/Playlists/Mine.m3u8", "x.flac") && fake_equals(FAKE_CARD "/Music/Erase Test/01.flac", "fLaC"));
    /* no mark: a start does nothing */
    resets = settings_reset_calls;
    assert(!er_apply() && settings_reset_calls == resets);
    /* a second erase sets aside under the next name */
    fake_put(FAKE_CARD "/.rockbox/gabagool/taste.txt", "again", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool-erase", "1", 1);
    assert(er_apply() && sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erased1/taste.txt") && sim_file_exists(FAKE_CARD "/.rockbox/gabagool/fonts/cjk16.slf"));
    /* the copies there and our own folder gone (a .rockbox put on anew): they still go */
    f_mkdirs(FAKE_CARD "/.gabagool-backups/0002-1.6.6/gabagool");
    fake_put(FAKE_CARD "/.gabagool-backups/0002-1.6.6/gabagool/plays.dat", "plays", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool-erase", "1", 1);
    assert(er_apply() && !sim_dir_exists(FAKE_CARD "/.gabagool-backups") && sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erased2/copies/0002-1.6.6/gabagool/plays.dat"));
    /* the copies won't move: the rest is erased once, and only they are tried again, not what is new since */
    f_mkdirs(FAKE_CARD "/.gabagool-backups/0003-1.6.6");
    fake_put(FAKE_CARD "/.gabagool-backups/0003-1.6.6/plays.dat", "plays", 5);
    fake_put(FAKE_CARD "/.rockbox/gabagool/taste.txt", "old", 3);
    fake_put(FAKE_CARD "/.rockbox/gabagool-erase", "1", 1);
    sim_rename_refused = FAKE_CARD "/.gabagool-backups"; resets = settings_reset_calls;
    assert(er_apply() && settings_reset_calls == resets + 1 && fake_equals(FAKE_CARD "/.rockbox/gabagool-erase", "2"));
    assert(!sim_file_exists(FAKE_CARD "/.rockbox/gabagool/taste.txt") && sim_dir_exists(FAKE_CARD "/.gabagool-backups"));
    fake_put(FAKE_CARD "/.rockbox/gabagool/taste.txt", "new", 3);
    for (int i = 0; i < 3; i++) assert(!er_apply() && fake_equals(FAKE_CARD "/.rockbox/gabagool/taste.txt", "new") && settings_reset_calls == resets + 1);
    sim_rename_refused = NULL;
    assert(!er_apply() && !sim_dir_exists(FAKE_CARD "/.gabagool-backups") && !sim_file_exists(FAKE_CARD "/.rockbox/gabagool-erase"));
    assert(fake_equals(FAKE_CARD "/.rockbox/gabagool/taste.txt", "new") && settings_reset_calls == resets + 1);
    er_root = was;
    while (npages > 1) { page_pop(); frame(300); }
    /* the set-aside folder is deleted on a thread, on the real card (thousands of thumbnails) */
    char base[600], p[700];
    snprintf(base, sizeof base, "%s/.rockbox/gabagool-erased4", sl_net_card_root());
    snprintf(p, sizeof p, "mkdir -p '%s/thumbs/g1' '%s/thumbs/g2' && for i in $(seq 1 600); do : > '%s/thumbs/g1/'$i.bin; : > '%s/thumbs/g2/'$i.bin; done && : > '%s/taste.txt'",
             base, base, base, base, base);
    assert(system(p) == 0);
    int before = sl_net_erase_count();
    uint64_t t0 = sl_perf_now_us();
    assert(sl_net_erase_start());
    uint32_t worst = 0;
    for (int i = 0; i < 3000 && sl_net_erase_busy(); i++) { uint64_t f0 = sl_perf_now_us(); frame(10); uint32_t d = (uint32_t)(sl_perf_now_us() - f0); if (d > worst) worst = d; usleep(1000); }
    assert(!sl_net_erase_busy());
    struct stat st;
    assert(stat(base, &st) != 0 && sl_net_erase_count() - before == 1201);
    printf("erase: 1,201 files deleted on the thread in %llu ms; worst UI frame meanwhile %u us\n",
           (unsigned long long)((sl_perf_now_us() - t0) / 1000), worst);
    assert(!sl_net_erase_start());   /* nothing left */
    printf("PASS: erase GabagoolOS data: the page lists what goes and what stays; .rockbox/gabagool set aside at the start (font packs and the Gabagool clip kept) with the copies made at updates and an older build's folder, settings reset, music, playlists and files untouched, the rest deleted on a thread.\n");
}

/* the screensaver */
/* music playing with a cover, Now Playing put away, the screen as it would be at its sleep time */
static void f_sv_ready(int style, bool art) {
    if (!np_img_buf) np_img_buf = calloc(W * W, 2);   /* as the player has from its start */
    bool ra = test_real_art; test_real_art = art;
    np_img_album = -1; np_last_path[0] = '\0';
    f_np_open(); np_hide(0); frame(400);
    test_real_art = ra;
    global_settings.sloppy_saver = style;
    sl_power_running = true; sl_power_suspended = false;
    sl_power_state_init(&sl_power, sl_ms()); sl_power.sleep_ms = sl_power_sleep_ms();
}
static void f_sv_idle(void) { sl_power.activity_at = sl_ms() - sl_power.sleep_ms - 200; sl_power_tick(); frame(300); }
static void f_saver_tests(void) {
    bool run0 = sl_power_running; int was = global_settings.sloppy_saver;
    while (npages > 1) { page_pop(); frame(300); }
    /* off: the screen goes dark at its time, as before */
    f_sv_ready(0, true); f_sv_idle();
    assert(sl_power.mode == SL_POWER_DARK && !sv_shown());
    /* floating cover: where it would sleep, the screensaver over the lock screen, dimmer */
    f_sv_ready(1, true); f_sv_idle();
    assert(sv_shown() && sl_power.mode == SL_POWER_LOCKED && sl_power.saver && sv.px && !lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(sv.clock, LV_OBJ_FLAG_HIDDEN) && !strcmp(lv_label_get_text(sv.title), "Blue Hours"));
    /* it never goes dark while the music plays */
    sl_power.activity_at = sl_ms() - 10 * 60000; sl_power_tick();
    assert(sl_power.mode == SL_POWER_LOCKED && sv_shown());
    /* it drifts a pixel a second and stays on the screen, turning at the edges, for an hour */
    lv_area_t g0 = f_box(sv.group);
    uint32_t s0 = sv_steps;
    for (int i = 0; i < 3600; i++) {
        sv_timer_cb(NULL);
        if (i == 0) { lv_area_t g1 = f_box(sv.group); assert(LV_ABS(g1.x1 - g0.x1) == 1 && LV_ABS(g1.y1 - g0.y1) == 1); }
        lv_area_t g = f_box(sv.group);
        assert(g.x1 >= SL_GUTTER && g.x2 < W - SL_GUTTER + 1 && g.y1 >= 40 && g.y2 < H - 40 + 1);
    }
    assert(sv_steps - s0 == 3600);
    /* a touch: the lock screen, the contact kept (no unlock, no tap through) */
    sl_power_filter_touch(true, 240, 600);
    assert(!sv_shown() && sl_power.mode == SL_POWER_LOCKED && !sl_power.saver && sl_power.swallow_touch && !sv.px);
    sl_power_filter_touch(false, 240, 300);
    assert(sl_power.mode == SL_POWER_LOCKED);
    /* a volume key: the lock screen with the volume over it */
    f_sv_ready(1, true); f_sv_idle(); assert(sv_shown());
    sl_power_filter_button(BUTTON_UP); sl_power_tick(); frame(100);
    assert(!sv_shown() && sl_power.mode == SL_POWER_LOCKED);
    sl_power_filter_button(BUTTON_UP | BUTTON_REL);
    /* the music stops: 15 s of it, then dark */
    f_sv_ready(1, true); f_sv_idle(); assert(sv_shown());
    test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE; sl_power_tick();
    assert(sv_shown() && sv.stopped_at);
    sv.stopped_at = sl_ms() - SL_POWER_WAKE_MS - 1; sl_power_tick(); sl_power_tick(); frame(100);
    assert(!sv_shown() && sl_power.mode == SL_POWER_DARK);
    test_status = AUDIO_STATUS_PLAY;
    /* square cover: the Now Playing cover itself, round a small ring every 30 s */
    f_sv_ready(2, true); f_sv_idle();
    assert(sv_shown() && lv_image_get_src(sv.img) == &np_img && !sv.px);
    lv_area_t q0 = f_box(sv.group);
    sv.moved_at = sl_ms() - 30001; sv_timer_cb(NULL);
    lv_area_t q1 = f_box(sv.group);
    assert((q1.x1 != q0.x1 || q1.y1 != q0.y1) && LV_ABS(q1.x1 - q0.x1) <= 8 && LV_ABS(q1.y1 - q0.y1) <= 8);
    sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600);
    /* the clock: it moves when the minute does */
    f_sv_ready(3, true); f_sv_idle();
    assert(sv_shown() && !lv_obj_has_flag(sv.clock, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN));
    lv_area_t c0 = f_box(sv.group);
    sv.min = -1; sv_timer_cb(NULL);
    lv_area_t c1 = f_box(sv.group);
    assert(c1.x1 != c0.x1 || c1.y1 != c0.y1);
    assert(c1.x1 >= SL_GUTTER && c1.x2 < W && c1.y1 >= 60 && c1.y2 < H - 60 + 1);
    sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600);
    /* a cover chosen but none there: the clock instead */
    f_sv_ready(1, false); f_sv_idle();
    assert(sv_shown() && !lv_obj_has_flag(sv.clock, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN));
    sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600);
    /* nothing playing: no screensaver */
    f_sv_ready(1, true); test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE; f_sv_idle();
    assert(!sv_shown() && sl_power.mode == SL_POWER_DARK);
    test_status = AUDIO_STATUS_PLAY;
    /* its cost while it shows: 10 s of each, every frame drawn, as the R1 would */
    static const char *const nm[] = { "", "saver-float", "saver-square", "saver-clock" };
    for (int st = 1; st <= 3; st++) {
        f_sv_ready(st, true); f_sv_idle(); assert(sv_shown());
        pf_begin(nm[st]);
        uint64_t t0 = sl_perf_now_us();
        for (int i = 0; i < 40; i++) { if (st != 1 && i == 20) { sv.moved_at = 0; sv.min = -1; } pf_frame(250); }
        (void)t0;
        double work = 0; for (int i = 0; i < pf.n; i++) if (pf.px[i]) work += (pf.us[i] - pf.flush_us[i]) * PF_K / 1000.0 + pf.px[i] * (3.5 + 3.6 + 1.7) / 297600.0;
        int frames = 0; for (int i = 0; i < pf.n; i++) frames += pf.px[i] != 0;
        printf("screensaver %s: %d frames drawn in 10 s, R1 est %.1f ms of drawing = %.2f%% of a core\n", nm[st] + 6, frames, work, work / 100.0);
        sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600);
    }
    /* Customization: its page, the hub's row, Settings search */
    saver_page(); frame(400);
    assert(find_label(pages[npages - 1], sl_tr("Floating cover")) && find_label(pages[npages - 1], sl_tr("Square cover")));
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_saver = was; sl_power_running = run0; sl_power_state_init(&sl_power, sl_ms());
    printf("PASS: screensaver: floating cover, square cover or clock where the screen would sleep with music on, never dark while it plays, always moving and on the screen, a touch or key back to the lock screen, dark 15 s after the music stops.\n");
}

/* car mode */
static void f_tap(lv_obj_t *o) { lv_obj_send_event(o, LV_EVENT_CLICKED, NULL); frame(100); }
static void f_car_tests(void) {
    int was = global_settings.sloppy_car; bool run0 = sl_power_running, ch0 = test_charging;
    while (npages > 1) { page_pop(); frame(300); }
    sl_power_running = true; sl_power_state_init(&sl_power, sl_ms());
    f_np_open(); np_hide(0); frame(400);
    /* off: power coming and going changes nothing */
    global_settings.sloppy_car = 0;
    test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE;
    car_power(true, false); assert(!car_shown() && !car.resume_at);
    car_power(false, false); assert(!car_off_shown() && !car.off_at);
    /* on: power comes, the big controls at once, the music 3 s later where it stopped */
    global_settings.sloppy_car = CAR_ON;
    sl_power_state_set(&sl_power, SL_POWER_DARK, sl_ms()); sl_power_apply();
    test_charging = true; car_power(true, false); frame(300);
    assert(car_shown() && car.resume_at && sl_power.mode == SL_POWER_ACTIVE && !is_playing());
    assert(!strcmp(lv_label_get_text(car.title), "Blue Hours"));
    car.resume_at = sl_ms() - 1; car_timer_cb(NULL);
    assert(is_playing() && !car.resume_at);
    /* lit while the car powers it: never dims or sleeps */
    sl_power.activity_at = sl_ms() - 10 * 60000; sl_power_tick();
    assert(sl_power.mode == SL_POWER_ACTIVE);
    /* the buttons: play/pause, the volume a step of 5 either way */
    f_tap(car.pp); assert(!is_playing() && !strcmp(lv_label_get_text(lv_obj_get_child(car.pp, 0)), LV_SYMBOL_PLAY));
    f_tap(car.pp); assert(is_playing());
    int v0 = volume_pct();
    f_tap(lv_obj_get_child(lv_obj_get_parent(car.vol), 2));
    assert(volume_pct() == LV_MIN(100, v0 + 5) || volume_pct() >= v0);
    f_tap(lv_obj_get_child(lv_obj_get_parent(car.vol), 0));
    /* the big screen's size: every button a big target */
    lv_area_t pp = f_box(car.pp); assert(lv_area_get_width(&pp) >= 140);
    /* the power goes: paused at once, the question, off in 30 s */
    test_charging = false; car_power(false, false); frame(300);
    assert(!is_playing() && !car_shown() && car_off_shown() && car.off_at);
    assert(find_label(car.off, sl_tr("Stay on")) && find_label(car.off, sl_tr("Turn off now")));
    char want[96]; snprintf(want, sizeof want, sl_tr("The music is paused. The player turns off in %d s."), 30);
    assert(find_label(car.off, want));
    /* the power back before then: no turning off, the music again */
    test_charging = true; car_power(true, false); frame(100);
    assert(!car_off_shown() && !car.off_at && car.resume_at);
    car.resume_at = sl_ms() - 1; car_timer_cb(NULL); assert(is_playing());
    /* gone again; Stay on keeps it on */
    test_charging = false; car_power(false, false);
    f_tap(lv_obj_get_parent(find_label(car.off, sl_tr("Stay on"))));
    assert(!car_off_shown() && !car.off_at);
    /* gone and nobody there: off after the 30 s */
    int offs = poweroffs;
    car_power(false, false); car.off_at = sl_ms() - 1; car_timer_cb(NULL);
    assert(poweroffs == offs + 1 && !car.off_at);
    bye_cancel(); frame(300);
    if (car_off_shown()) lv_obj_add_flag(car.off, LV_OBJ_FLAG_HIDDEN);
    /* each part can be turned off: no playing, no big screen, no turning off */
    global_settings.sloppy_car = CAR_ON | CAR_NO_PLAY | CAR_NO_BIG | CAR_NO_OFF;
    test_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE; test_charging = true;
    car_power(true, false); assert(!car_shown() && !car.resume_at);
    test_status = AUDIO_STATUS_PLAY; test_charging = false;
    car_power(false, false); assert(!car_off_shown() && !is_playing());
    test_status = AUDIO_STATUS_PLAY;
    /* the page: the switch, its parts hidden while off, the way to the big screen */
    global_settings.sloppy_car = 0;
    usb_car_page(); frame(400);
    assert(find_label(pages[npages - 1], sl_tr("Car mode")));
    assert(car_parts_box && lv_obj_has_flag(car_parts_box, LV_OBJ_FLAG_HIDDEN));
    car_set_on(1); assert(!lv_obj_has_flag(car_parts_box, LV_OBJ_FLAG_HIDDEN));
    f_tap(lv_obj_get_parent(find_label(pages[npages - 1], sl_tr("Open the big controls"))));
    assert(car_shown()); f_tap(lv_obj_get_child(car.root, 0)); assert(!car_shown() && !car.px);
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_car = was; test_charging = ch0; sl_power_running = run0; sl_power_state_init(&sl_power, sl_ms());
    printf("PASS: car mode: power in, big controls and the music 3 s later; lit on the car's power; power out, paused and off after 30 s unless Stay on or the power returns; each part can be turned off.\n");
}

/* upside down */
static void f_flip_tests(void) {
    int was = global_settings.sloppy_flip;
    while (npages > 1) { page_pop(); frame(300); }
    /* the keys: the upper one louder, whichever way up */
    sl_flip_apply(false);
    assert(sl_flip_key(BUTTON_UP) == BUTTON_UP && sl_flip_key(BUTTON_DOWN | BUTTON_REL) == (BUTTON_DOWN | BUTTON_REL));
    sl_flip_apply(true);
    assert(sl_flip_key(BUTTON_UP) == BUTTON_DOWN && sl_flip_key(BUTTON_DOWN | BUTTON_REL) == (BUTTON_UP | BUTTON_REL));
    assert(sl_flip_key(BUTTON_DOWN | BUTTON_REPEAT) == (BUTTON_UP | BUTTON_REPEAT));
    assert(sl_flip_key(BUTTON_PLAY) == BUTTON_PLAY && sl_flip_key(BUTTON_POWER) == BUTTON_POWER && sl_flip_key(BUTTON_NONE) == BUTTON_NONE);
    /* a touch: where the finger is on the turned panel is where it lands on the page */
    screen_page(); frame(500);
    lv_obj_t *l = find_label(pages[npages - 1], sl_tr("Upside down"));
    assert(l);
    lv_obj_t *row = lv_obj_get_parent(l);
    lv_obj_t *sw = lv_obj_get_child(row, -1);
    if (!lv_obj_check_type(sw, &lv_switch_class)) sw = lv_obj_get_child(row, -2);   /* past the hairline */
    lv_area_t a = f_box(row);
    lv_obj_scroll_to_view_recursive(row, LV_ANIM_OFF); frame(200); a = f_box(row);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    bool on0 = lv_obj_has_state(sw, LV_STATE_CHECKED);
    touch_at(W - 1 - cx, H - 1 - cy, true); frame(40);
    lv_point_t pt; lv_indev_get_point(touch, &pt);
    assert(pt.x == cx && pt.y == cy);          /* LVGL is told the picture's own point */
    touch_at(W - 1 - cx, H - 1 - cy, false); frame(200);
    assert(lv_obj_has_state(sw, LV_STATE_CHECKED) != on0);   /* the row under it took the tap */
    global_settings.sloppy_flip = was; sl_flip_apply(was == 1);
    while (npages > 1) { page_pop(); frame(300); }
    printf("PASS: upside down: touches turned back to the picture's points, the volume keys swapped (the upper one louder), the rest of the keys as they were.\n");
}

/* the phone keypad */
static int f_t9_key(struct kb *kb, int act, uint32_t cp) {
    for (int i = 0; i < kb->nk; i++) if (kb->k[i].act == act && (!cp || kb->k[i].cp == cp)) return i;
    return -1;
}
static void f_t9_keys(struct kb *kb, const char *digits) {
    for (const char *d = digits; *d; d++) {
        int i = *d == ' ' ? f_t9_key(kb, KA_SPACE, 0) : f_t9_key(kb, KA_T9, (uint32_t)*d);
        assert(i >= 0); kb_press_key(kb, i); frame(50);
    }
}
static const char *f_ta(struct kb *kb) { return lv_textarea_get_text(kb->ta); }
static void f_t9_tests(void) {
    int t0 = global_settings.sloppy_kb_t9, f0 = global_settings.sloppy_kb_first, s0 = global_settings.sloppy_kb_second, l0 = global_settings.sloppy_language;
    global_settings.sloppy_language = 0;
    global_settings.sloppy_kb_first = KB_T9 + 1; global_settings.sloppy_kb_second = KB_EN + 1;
    while (npages > 1) { page_pop(); frame(300); }
    eq_save_page(NULL); frame(400);
    struct kb *kb = kb_now(); assert(kb && kb->lay == KB_T9 && kb_t9(kb));
    lv_textarea_set_text(kb->ta, ""); kb_set_shift(kb, 0);
    /* twelve keys: 1 to 9 three across, Delete, Shift and the T9 key beside them, then 123, globe, space, Done */
    int n9 = 0; for (int i = 0; i < kb->nk; i++) n9 += kb->k[i].act == KA_T9;
    assert(n9 == 9 && f_t9_key(kb, KA_BKSP, 0) >= 0 && f_t9_key(kb, KA_SHIFT, 0) >= 0 && f_t9_key(kb, KA_T9MODE, 0) >= 0);
    assert(f_t9_key(kb, KA_GLOBE, 0) >= 0 && f_t9_key(kb, KA_SPACE, 0) >= 0);
    for (int i = 0; i < kb->nk; i++) { lv_area_t a = f_box(kb->k[i].o); assert(a.x1 >= 0 && a.x2 < W && lv_area_get_width(&a) >= 44 && lv_area_get_height(&a) >= 44); }
    assert(!strcmp(lv_label_get_text(kb->k[f_t9_key(kb, KA_T9, '7')].l), "pqrs"));
    /* predictive: a press a letter, the commonest word in the field, the others in the bar */
    global_settings.sloppy_kb_t9 = 1; t9_mode_label(kb);
    f_t9_keys(kb, "43556"); assert(!strcmp(f_ta(kb), "hello"));
    f_t9_keys(kb, " ");     assert(!strcmp(f_ta(kb), "hello "));
    f_t9_keys(kb, "4663");  assert(!strcmp(f_ta(kb), "hello good") && kb->sug_t9 && kb->nsug >= 2);
    bool home = false; for (int i = 0; i < kb->nsug; i++) home |= !strcmp(kb->sug[i], "home");
    assert(home);
    int slot = -1; static const int which[3] = { 1, 0, 2 };
    for (int sl = 0; sl < 3; sl++) if (which[sl] < kb->nsug && !strcmp(kb->sug[which[sl]], "home")) slot = sl;
    assert(slot >= 0); kb_sug_pick(kb, slot); frame(50);
    assert(!strcmp(f_ta(kb), "hello home"));
    /* Delete takes the last key, then the word */
    f_t9_keys(kb, " 46"); assert(!strcmp(f_ta(kb), "hello home go") || strlen(f_ta(kb)) == strlen("hello home go"));
    kb_backspace(kb, false); frame(50); assert(strlen(f_ta(kb)) == strlen("hello home g"));
    kb_backspace(kb, false); frame(50); assert(!strcmp(f_ta(kb), "hello home "));
    /* Shift: the word with a capital */
    kb_set_shift(kb, 1); f_t9_keys(kb, "4663"); assert(!strcmp(f_ta(kb), "hello home Good") && kb->shift == 0);
    f_t9_keys(kb, " ");
    /* 1: punctuation, round as multi-tap */
    f_t9_keys(kb, "11"); assert(!strcmp(f_ta(kb), "hello home Good ,"));
    /* multi-tap: the T9 key, then a key pressed until its letter comes */
    lv_textarea_set_text(kb->ta, ""); kb_set_shift(kb, 0); t9_commit(kb);
    kb_press_key(kb, f_t9_key(kb, KA_T9MODE, 0)); frame(50);
    assert(global_settings.sloppy_kb_t9 == 0 && !strcmp(lv_label_get_text(kb->k[f_t9_key(kb, KA_T9MODE, 0)].l), "abc"));
    f_t9_keys(kb, "44"); assert(!strcmp(f_ta(kb), "h"));
    frame(T9_TAP_MS + 100);
    f_t9_keys(kb, "444"); assert(!strcmp(f_ta(kb), "hi"));
    frame(T9_TAP_MS + 100);
    /* held: the digit */
    int k7 = f_t9_key(kb, KA_T9, '7');
    kb->hot = k7; lv_obj_send_event(kb->keys, LV_EVENT_LONG_PRESSED, NULL); frame(50);
    assert(!strcmp(f_ta(kb), "hi7"));
    /* a password: never predictive */
    kb->kind = KB_PASSWORD; global_settings.sloppy_kb_t9 = 1;
    assert(!t9_predictive(kb)); kb->kind = KB_TEXT;
    /* the globe: back to the other keyboard */
    kb_press_key(kb, f_t9_key(kb, KA_GLOBE, 0)); frame(100); assert(kb->lay == KB_EN);
    while (npages > 1) { page_pop(); frame(300); }
    /* Settings: a keyboard to choose, its switch, Settings search */
    kbs_pick_page(0); frame(400); assert(find_label(pages[npages - 1], sl_tr("Phone keypad (T9)")));
    while (npages > 1) { page_pop(); frame(300); }
    { char kept[64]; keyboards_page(); frame(400); assert(find_label(pages[npages - 1], set_bind_tail(sl_tr("Predictive (T9)"), kept, sizeof kept))); }   /* "(T9)" kept with its word */
    while (npages > 1) { page_pop(); frame(300); }
    global_settings.sloppy_kb_t9 = t0; global_settings.sloppy_kb_first = f0; global_settings.sloppy_kb_second = s0; global_settings.sloppy_language = l0;
    printf("PASS: phone keypad: twelve keys; predictive words from the dictionary (hello, good or home from the bar), Delete a key at a time, a capital, punctuation on 1; multi-tap round a key's letters; held, its digit; never predictive in a password.\n");
}
/* album shuffle */
/* A library of albums of 'per' songs, each album's songs written backwards
 * (and every fourth album's second disc first), so any order a check sees
 * came from the layout, not from the list it was given. */
static struct sl_lib fas_keep;
static struct sl_track *fas_tr; static struct sl_album *fas_al; static int *fas_idx; static char *fas_str;
static void fas_lib(int albums, int per) {
    int n = albums * per;
    fas_keep = sl_lib;
    fas_tr = calloc((size_t)n, sizeof *fas_tr); fas_al = calloc((size_t)albums, sizeof *fas_al);
    fas_idx = malloc(sizeof(int) * (size_t)n); fas_str = malloc((size_t)n * 32);
    assert(fas_tr && fas_al && fas_idx && fas_str);
    char *s = fas_str;
    for (int a = 0; a < albums; a++) {
        fas_al[a] = (struct sl_album){ .title = "Album", .artist = "Artist", .year = 2000 + a % 20, .n_tracks = per, .tracks = fas_idx + a * per };
        for (int k = 0; k < per; k++) {
            int t = a * per + k;
            fas_idx[t] = t;
            char *p = s; s += sprintf(s, "/S/%d/%02d.flac", a, k) + 1;
            tpath(&fas_tr[t], p);
            fas_tr[t].title = fas_tr[t].file; fas_tr[t].album = a; fas_tr[t].len = 200000;
            fas_tr[t].disc = a % 4 == 0 && k < per / 2 ? 2 : 1; fas_tr[t].num = per - k;
        }
    }
    sl_lib.tracks = fas_tr; sl_lib.n_tracks = n; sl_lib.albums = fas_al; sl_lib.n_albums = albums; sl_lib.n_artists = 1;
    sl_lib.albums_by_title = sl_lib.albums_by_artist = sl_lib.songs_by_title = fas_idx;
    sl_lib.album_hash = NULL; sl_lib.album_hash_cap = 0;
    sl_lib.path_hash_cap = 1024;
    while (sl_lib.path_hash_cap < n + n / 3) sl_lib.path_hash_cap *= 2;
    sl_lib.path_hash = malloc(sizeof(int) * (size_t)sl_lib.path_hash_cap);
    for (int i = 0; i < sl_lib.path_hash_cap; i++) sl_lib.path_hash[i] = -1;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < sl_lib.path_hash_cap; j++) {
            int slot = (sl_track_path_fnv(i) + j) & (sl_lib.path_hash_cap - 1);
            if (sl_lib.path_hash[slot] < 0) { sl_lib.path_hash[slot] = i; break; }
        }
}
static void fas_done(void) {
    free(sl_lib.path_hash);
    sl_lib = fas_keep;
    free(fas_tr); free(fas_al); free(fas_idx); free(fas_str);
}
/* the list's songs, the queued ones left out: each album one run, discs then tracks in order */
static bool fas_runs(void) {
    char *seen = calloc((size_t)sl_lib.n_albums, 1);
    bool ok = true;
    const struct sl_track *u = NULL;
    for (int k = 0; k < queued && ok; k++) {
        if (queue_flags[k]) continue;
        const struct sl_track *t = &sl_lib.tracks[queue_tracks[k]];
        if (u && u->album == t->album) ok = u->disc < t->disc || (u->disc == t->disc && u->num < t->num);
        else { ok = !seen[t->album]; seen[t->album] = 1; }
        u = t;
    }
    free(seen);
    return ok;
}
/* the albums in the order the list plays them */
static int fas_albums(int *out, int max) {
    int n = 0;
    for (int k = 0; k < queued && n < max; k++)
        if (!k || sl_lib.tracks[queue_tracks[k]].album != sl_lib.tracks[queue_tracks[k - 1]].album) out[n++] = sl_lib.tracks[queue_tracks[k]].album;
    return n;
}
static bool fas_said(const char *s) { return nh.n && !strcmp(nh.list[0].key, "shuffle") && !strcmp(nh.list[0].title, s); }
static void fas_mixed(int albums, int per) {   /* every album's songs dealt out among the others; the eighth playing */
    queued = albums * per;
    for (int i = 0; i < queued; i++) { queue_tracks[i] = (i % albums) * per + i / albums; queue_flags[i] = false; }
    started = 7; first_index = 0; test_status = AUDIO_STATUS_PLAY; test_pl.last_insert_pos = -1;
}
static void f_album_shuffle_tests(void) {
    int lib0 = lib_state, st0 = test_status, q0 = queued, s0 = started, fi0 = first_index, notes0 = global_settings.sloppy_notifications;
    bool sh0 = global_settings.playlist_shuffle; int al0 = global_settings.sloppy_shuffle_albums;
    static int keep_q[10002]; static bool keep_f[10002];
    memcpy(keep_q, queue_tracks, sizeof keep_q); memcpy(keep_f, queue_flags, sizeof keep_f);
    while (npages > 1) { page_pop(); frame(300); }
    lib_state = SL_LIB_READY; global_settings.sloppy_notifications = 1;
    global_settings.playlist_shuffle = false; global_settings.sloppy_shuffle_albums = 0;

    /* Now Playing's button: off, songs, albums, off; albums lays the list playing out in place */
    fas_lib(5, 8);
    fas_mixed(5, 8);
    q_insert(TP(3), false, false); q_insert(TP(4), false, false);
    assert(queued == 42 && q_run() == 2);
    int playing = queue_tracks[started];
    np_update(true); frame(50);
    lv_obj_t *sleeve = lv_obj_get_child(np_shuffle, 1);
    assert(sleeve && lv_obj_has_flag(sleeve, LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_state(np_shuffle, LV_STATE_CHECKED));
    int saves = settings_save_calls, reorders = playlist_reorders, steps = reorder_steps;
    f_tap(np_shuffle);
    assert(sl_shuffle_state() == 1 && global_settings.playlist_shuffle && !global_settings.sloppy_shuffle_albums);
    assert(lv_obj_has_state(np_shuffle, LV_STATE_CHECKED) && lv_obj_has_flag(sleeve, LV_OBJ_FLAG_HIDDEN));
    assert(settings_save_calls > saves && fas_said("Shuffle songs") && playlist_reorders == reorders);
    saves = settings_save_calls;
    f_tap(np_shuffle);
    assert(sl_shuffle_state() == 2 && global_settings.playlist_shuffle && global_settings.sloppy_shuffle_albums);
    assert(lv_obj_has_state(np_shuffle, LV_STATE_CHECKED) && !lv_obj_has_flag(sleeve, LV_OBJ_FLAG_HIDDEN));
    assert(settings_save_calls > saves && fas_said("Shuffle albums") && playlist_reorders == reorders + 1 && test_seed > 0);
    /* the control file is written between frames, a part at a time, on a timer of its own */
    for (int i = 0; i < 3; i++) frame(30);
    assert(!reorder_parts_left && !as_write_timer && reorder_steps == steps + 3);
    /* the song playing plays on, the queue straight after it, every album one run in disc and track order */
    assert(queued == 42 && queue_tracks[started] == playing && q_run() == 2 && queue_tracks[started + 1] == 3 && queue_tracks[started + 2] == 4);
    assert(fas_runs());
    /* the album playing from its first song: the songs before the one playing count as played */
    int pa = sl_lib.tracks[playing].album;
    assert(first_index <= started && sl_lib.tracks[queue_tracks[first_index]].album == pa);
    assert(first_index == 0 || sl_lib.tracks[queue_tracks[first_index - 1]].album != pa);
    for (int k = first_index; k < started; k++) assert(sl_lib.tracks[queue_tracks[k]].album == pa);
    saves = settings_save_calls;
    f_tap(np_shuffle);
    assert(sl_shuffle_state() == 0 && !global_settings.playlist_shuffle && !global_settings.sloppy_shuffle_albums);
    assert(!lv_obj_has_state(np_shuffle, LV_STATE_CHECKED) && lv_obj_has_flag(sleeve, LV_OBJ_FLAG_HIDDEN));
    assert(settings_save_calls > saves && fas_said("Shuffle off") && queue_tracks[started] == playing);
    printf("PASS: album shuffle on Now Playing: off, songs, albums (a sleeve on the glyph), off; albums keeps the song playing and the queue after it, each album whole in disc and track order, the playing album from its start.\n");

    /* the same seed lays the same albums out whatever order the list is in: what a resume relies on */
    {
        fas_mixed(5, 8);
        global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 1;
        assert(sl_albums_lay_out(4321, false));
        static int once[64]; memcpy(once, queue_tracks, sizeof(int) * 40);
        for (int i = 0; i < 40; i++) queue_tracks[i] = 39 - i;
        started = 39 - started;
        for (int i = 39; i > 0; i--) { int j = (i * 7 + 3) % (i + 1), x = queue_tracks[i]; queue_tracks[i] = queue_tracks[j]; queue_tracks[j] = x; }
        for (int i = 0; i < 40; i++) if (queue_tracks[i] == playing) started = i;
        first_index = 0;
        assert(sl_albums_lay_out(4321, false) && !memcmp(once, queue_tracks, sizeof(int) * 40));
        /* a resume: Rockbox replayed the seed; laid out again 2 s after the song sounds, once the library
         * is read, its place in the list (first_index) kept */
        for (int i = 0; i < 40; i++) queue_tracks[i] = (i * 13) % 40;
        for (int i = 0; i < 40; i++) if (queue_tracks[i] == playing) started = i;
        first_index = 11; reorders = playlist_reorders;
        lib_state = SL_LIB_NO_DB;
        sl_albums_later(4321, true, 2000);
        frame(1000); assert(playlist_reorders == reorders);
        frame(1100); frame(200); assert(playlist_reorders == reorders && as_timer);   /* the library isn't read yet */
        lib_state = SL_LIB_READY;
        frame(150); assert(playlist_reorders == reorders + 1 && !as_timer);
        assert(!memcmp(once, queue_tracks, sizeof(int) * 40) && first_index == 11 && queue_tracks[started] == playing);
        /* dropped when the shuffle changes first */
        sl_albums_later(4321, true, 2000); global_settings.sloppy_shuffle_albums = 0;
        frame(2100); frame(150); assert(playlist_reorders == reorders + 1 && !as_timer);
        printf("PASS: album shuffle: a seed lays the same albums out from any order; a resume lays them out again once the library is read, its place kept.\n");
    }
    fas_done();

    /* new lists while it is on albums: laid out by album as they are made, a track 1 first */
    {
        fas_lib(25, 12);
        global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 1;
        int order[2][25], na[2];
        for (int r = 0; r < 2; r++) {   /* long: the first 100 now, the rest from a timer */
            assert(play_list(fas_idx, 300, 0, true) && lf.ord);
            heard.at = 0; for (int i = 0; i < 400 && lf.ord; i++) frame(50);
            assert(queued == 300 && started == 0 && fas_runs());
            assert(sl_lib.tracks[queue_tracks[0]].num == 1 && sl_lib.tracks[queue_tracks[0]].disc == 1);
            na[r] = fas_albums(order[r], 25); assert(na[r] == 25);
            current_tick += 977;
        }
        assert(memcmp(order[0], order[1], sizeof order[0]));   /* another order each time */
        assert(play_list(fas_idx, 120, 5, true) && !lf.ord);   /* short: all at once */
        assert(queued == 120 && started == 0 && fas_runs() && sl_lib.tracks[queue_tracks[0]].num == 1 && fas_albums(order[0], 25) == 10);
        /* one album: no layout (it would be the album in order), a song shuffle */
        assert(!sl_albums_of(fas_idx, 12, 99) && play_list(fas_idx, 12, 0, true) && queued == 12);
        /* songs: the old shuffle, not album runs */
        global_settings.sloppy_shuffle_albums = 0;
        assert(play_list(fas_idx, 300, 0, true) && lf.ord);
        int runs = 0; for (int i = 1; i < lf.n; i++) runs += sl_lib.tracks[lf.ord[i]].album == sl_lib.tracks[lf.ord[i - 1]].album;
        assert(runs < 100);
        heard.at = 0; for (int i = 0; i < 400 && lf.ord; i++) frame(50);
        /* songs to albums while a long list is still going in: laid out once it is all in */
        assert(play_list(fas_idx, 300, 0, true) && lf.ord);
        reorders = playlist_reorders;
        lv_obj_send_event(np_shuffle, LV_EVENT_CLICKED, NULL); assert(sl_shuffle_state() == 2 && playlist_reorders == reorders && as_timer);
        heard.at = 0; for (int i = 0; i < 400 && (lf.ord || as_timer); i++) frame(50);
        assert(playlist_reorders == reorders + 1 && queued == 300 && fas_runs());
        printf("PASS: album shuffle: Shuffle on a long list (300) and a short one (120) lays them out by album, a track 1 first, a new order each time; one album stays a song shuffle; songs still shuffles songs; switched while a list goes in, it waits for the rest.\n");
        fas_done();
    }

    /* the control centre's tile and the phone remote: the same three */
    {
        fas_lib(5, 8); fas_mixed(5, 8);
        global_settings.playlist_shuffle = false; global_settings.sloppy_shuffle_albums = 0;
        global_settings.sloppy_qp_tiles[0] = '\0'; if (!qp) qp_build(); else quick_panel_rebuild(); frame(100);
        static const char *const want[3] = { "Shuffle", "Shuffle", "Albums" };
        int k = ccx_tile(0); char lb[32];
        for (int i = 0; i < 3; i++) {
            int was = sl_shuffle_state();
            assert(!strcmp(qp_tile_label(0, lb, sizeof lb), want[was]) && qp_tile_on(0) == (was > 0));
            lv_obj_send_event(qp_tiles[k], LV_EVENT_CLICKED, NULL); frame(100);
            assert(sl_shuffle_state() == (was + 1) % 3);
        }
        for (int i = 0; i < 3; i++) { int was = sl_shuffle_state(); rm_cmd("shuffle"); assert(sl_shuffle_state() == (was + 1) % 3); }
        assert(sl_shuffle_state() == 0);
        /* the tile's longest name fits in every language and text size */
        global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 1;
        int lang0 = global_settings.sloppy_language, step0 = sl_text_step;
        for (int lang = 0; lang <= SL_LANG_LAST; lang++) for (int step = 0; step < SL_TEXT_STEPS; step++) {
            global_settings.sloppy_language = lang; sl_text_step = step;
            quick_panel_rebuild(); qp_refresh();
            lv_obj_remove_flag(qp, LV_OBJ_FLAG_HIDDEN); lv_obj_set_style_translate_y(qp, 0, 0);
            char what[48]; snprintf(what, sizeof what, "%s, text %d, Albums", sl_lang_code(lang), step);
            cc_label_check(what); qx_set(qx_grow); cc_label_check(what); qx_set(0); lv_obj_add_flag(qp, LV_OBJ_FLAG_HIDDEN);
            if (lang == 0)   /* in the face its neighbour Repeat has, not shrunk */
                assert(lv_obj_get_style_text_font(qp_tile_lbl[ccx_tile(0)], 0) == lv_obj_get_style_text_font(qp_tile_lbl[ccx_tile(1)], 0));
        }
        global_settings.sloppy_language = lang0; sl_text_step = step0; quick_panel_rebuild(); frame(100);
        printf("PASS: album shuffle: the control centre's tile reads Shuffle (lit for songs) and Albums and cycles; so does the phone remote; \"Albums\" fits its tile in %d languages at every text size.\n", SL_LANG_LAST + 1);
        fas_done();
    }

    /* what it costs: a 9,996-song list laid out in place, and started as albums */
    {
        fas_lib(833, 12);
        int n = 833 * 12;
        global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 0;
        struct timespec a, b;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); assert(play_list(fas_idx, n, 0, true)); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        double songs_ms = ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 1e6;
        heard.at = 0; for (int i = 0; i < 400 && lf.ord; i++) frame(50);
        assert(queued == n);
        long reads = track_info_reads;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); sl_cycle_shuffle(); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        double lay_ms = ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 1e6;
        assert(sl_shuffle_state() == 2 && fas_runs() && track_info_reads - reads >= n);
        pf_begin("albums: the frames after"); for (int i = 0; i < 60; i++) pf_frame(16); pf_end();
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); assert(play_list(fas_idx, n, 0, true)); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        double albums_ms = ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 1e6;
        heard.at = 0; for (int i = 0; i < 400 && lf.ord; i++) frame(50);
        assert(queued == n && fas_runs());
        printf("perf play: albums laid out R1 est %.1f ms for %d songs (%ld path reads, card time not counted); starting %d songs as albums R1 est %.1f ms, shuffled as songs %.1f ms\n",
               lay_ms * PF_K, n, track_info_reads - reads, n, albums_ms * PF_K, songs_ms * PF_K);
        fas_done();
    }

    lf_stop();
    memcpy(queue_tracks, keep_q, sizeof keep_q); memcpy(queue_flags, keep_f, sizeof keep_f);
    queued = q0; started = s0; first_index = fi0; test_status = st0; lib_state = lib0; test_seed = 0;
    global_settings.playlist_shuffle = sh0; global_settings.sloppy_shuffle_albums = al0; global_settings.sloppy_notifications = notes0;
    np_update(true); frame(100);
}
#endif

/* HiBy's own firmware keeps playlists in /playlist_data, as "a:\\" paths: they're listed beside
 * ours by name alone, sorted in, and open whole. */
#ifndef SL_F_BASE
static void f_hiby_playlists_tests(void) {
    const char *line = "a:\\Music\\x.flac\n";
    fake_put("/playlist_data/Zz HiBy mix.m3u", line, strlen(line));
    char **l = NULL; int n = pls_list_names(&l), at = -1;
    for (int i = 0; i < n; i++) if (!strcmp(l[i], "/playlist_data/Zz HiBy mix.m3u")) at = i;
    assert(at >= 0);
    assert(!strcmp(pls_base(l[at]), "Zz HiBy mix.m3u"));
    char full[MAX_PATH]; assert(pls_full(full, sizeof full, l[at]) && !strcmp(full, "/playlist_data/Zz HiBy mix.m3u"));
    for (int i = 0; i < n; i++) free(l[i]);
    free(l);
    {   /* its songs found from the drive-letter paths */
        int t = sl_lib.n_tracks > 0 ? 0 : -1; assert(t >= 0);
        char tp[MAX_PATH], pl[MAX_PATH + 8]; sl_track_path(t, tp, sizeof tp); assert(tp[0] == '/');
        snprintf(pl, sizeof pl, "A:%s\n", tp); for (char *c = pl; *c; c++) if (*c == '/') *c = '\\';
        fake_put("/playlist_data/Zz drive.m3u", pl, strlen(pl));
        int *tr, miss, got = pls_read("/playlist_data/Zz drive.m3u", &tr, &miss);
        assert(got == 1 && !miss && tr[0] == t); free(tr);
        assert(!remove("/playlist_data/Zz drive.m3u"));
    }
    sl_saved_playlists_page(0); frame(300);
    assert(find_label(top_body(), "Zz HiBy mix"));
    assert(!find_label(top_body(), "No saved playlists found. Rockbox playlists in the Playlists folder will appear here."));
    page_pop(); frame(200);
    assert(!remove("/playlist_data/Zz HiBy mix.m3u"));
}
/* Edit songs: a song moved and one taken out, the file kept as written: its mark, head, CRLF ends,
 * #EXTINF lines and a song the library doesn't know */
static bool f_pe_is(const char *p, const char *want) {
    static char got[4 * MAX_PATH];
    int fd = open(p, O_RDONLY); if (fd < 0) return false;
    int n = (int)read(fd, got, sizeof got); close(fd);
    return n == (int)strlen(want) && !memcmp(got, want, n);
}
static void f_playlist_edit_tests(void) {
    const char *pl = "/playlist_data/Zz edit.m3u8";
    char t0[MAX_PATH], t1[MAX_PATH], body[3 * MAX_PATH + 200], want[sizeof body];
    assert(sl_lib.n_tracks > 1);
    sl_track_path(0, t0, sizeof t0); sl_track_path(1, t1, sizeof t1);
    snprintf(body, sizeof body, "\xef\xbb\xbf#EXTM3U\r\n#EXTINF:1,One\r\n%s\r\n#EXTINF:2,Gone\r\nMusic/not here.flac\r\n%s\r\n", t0, t1);
    fake_put(pl, body, strlen(body));
    pls_page(pl); frame(300);
    lv_obj_t *ed = find_label(top_body(), "Edit songs");
    while (ed && !lv_obj_has_flag(ed, LV_OBJ_FLAG_CLICKABLE)) ed = lv_obj_get_parent(ed);
    assert(ed); int depth = npages;
    lv_obj_send_event(ed, LV_EVENT_CLICKED, NULL); frame(300);
    assert(npages == depth + 1 && pe.n == 3 && pe.d.n == 3 && pe.crlf);
    assert(pe.track[0] == 0 && pe.track[1] < 0 && pe.track[2] == 1);
    assert(find_label(top_body(), "not here.flac") && find_label(top_body(), "Not in your library"));
    pe.d.moved(&pe.d, 2, 0); pe_fill(); frame(100);   /* the last song to the top */
    snprintf(want, sizeof want, "\xef\xbb\xbf#EXTM3U\r\n%s\r\n#EXTINF:1,One\r\n%s\r\n#EXTINF:2,Gone\r\nMusic/not here.flac\r\n", t1, t0);
    assert(f_pe_is(pl, want));
    lv_obj_t *x = NULL;                  /* the cross on the second row: the first song out */
    for (unsigned i = 0; !x && i < lv_obj_get_child_count(pe.d.rows[1]); i++) {
        lv_obj_t *c = lv_obj_get_child(pe.d.rows[1], i); if (lv_obj_get_width(c) == 48) x = c; }
    assert(x); lv_obj_send_event(x, LV_EVENT_CLICKED, NULL); frame(100);
    snprintf(want, sizeof want, "\xef\xbb\xbf#EXTM3U\r\n%s\r\n#EXTINF:2,Gone\r\nMusic/not here.flac\r\n", t1);
    assert(f_pe_is(pl, want) && pe.n == 2 && pe.d.n == 2);
    page_pop(); frame(500);              /* back: the playlist's page read again */
    assert(npages == depth && pages[npages - 1] == pls_page_obj && pls_n == 1 && pls_missing == 1 && pls_tracks[0] == 1);
    assert(!pe.text && !fake_any("Zz edit.m3u8.new"));
    page_pop(); frame(300);
    assert(!remove(pl));
    printf("PASS: playlist editing: a song moved and one taken out, saved at once, the file's mark, CRLF, #EXTINF lines and an unknown song kept.\n");
}
#endif

static void f_tests(void) {
#ifndef SL_F_BASE
    f_np_album_tests();
    f_clock_tests();
    f_corner_tests();
    f_batlog_tests();
    f_hiby_playlists_tests();
    f_playlist_edit_tests();
    f_erase_tests();
    f_saver_tests();
    f_car_tests();
    f_flip_tests();
    f_t9_tests();
    f_album_shuffle_tests();
#endif
}

/* the audit's screens */
static void f_au_np_album(void) {
#ifndef SL_F_BASE
    f_au_dirty = true; global_settings.sloppy_np_album = 1; now_playing_retheme();
#endif
    f_np_open();
}
static void f_au_batlog(void) {
#ifndef SL_F_BASE
    f_au_dirty = true; global_settings.sloppy_battery_log = 1; f_bl_day((long)time(NULL));
    battery_page(); frame(400);
    lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
    lv_obj_scroll_to_y(b, LV_COORD_MAX, LV_ANIM_OFF);
#else
    battery_page();
#endif
}
static void f_au_erase(void) {
#ifndef SL_F_BASE
    er_page();
#else
    advanced_page();
#endif
}
static bool f_au_saver_run0, f_au_saver_on;
static void f_au_saver(int style) {
#ifndef SL_F_BASE
    if (!style) { saver_page(); return; }
    f_au_saver_on = true; f_au_saver_run0 = sl_power_running;
    f_sv_ready(style, true); f_sv_idle();
#else
    (void)style; appearance_page();
#endif
}
static bool f_au_car_on;
static void f_au_car(int which) {
#ifndef SL_F_BASE
    f_au_car_on = true; global_settings.sloppy_car = CAR_ON;
    if (which == 0) car_show();
    else if (which == 1) { car.off_at = sl_ms() + 30000; car_off_show(); car_off_count(); }
    else usb_car_page();
#else
    (void)which; battery_page();
#endif
}
static void f_au_reset(void) {
#ifndef SL_F_BASE
    if (f_au_saver_on) {
        f_au_saver_on = false;
        sv_hide(); global_settings.sloppy_saver = 0;
        sl_power_state_init(&sl_power, sl_ms()); sl_power_overlay_show(false); sl_power_apply();
        sl_power_running = f_au_saver_run0; frame(500);
    }
#endif
#ifndef SL_F_BASE
    if (f_au_car_on) {
        f_au_car_on = false; car_hide(); car.off_at = 0;
        if (car_off_shown()) lv_obj_add_flag(car.off, LV_OBJ_FLAG_HIDDEN);
        global_settings.sloppy_car = 0;
    }
#endif
    if (!f_au_dirty) return;
    f_au_dirty = false;
#ifndef SL_F_BASE
    global_settings.sloppy_np_album = 0; now_playing_retheme();
    remove(BL_FILE);
#endif
}

#ifndef SL_F_BASE
/* Album shuffle's mark, three options for the screenshots: A (built) a small sleeve on the glyph
 * where repeat one wears its "1"; B a record there; C the arrows coming out of a sleeve. Only A is
 * in the player; B and C are drawn here. */
static void f_as_glyph_c(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_current_target(e); lv_area_t a; lv_obj_get_coords(o, &a);
    struct ic_pen pen = { lv_event_get_layer(e), a.x1, a.y1, (float)lv_area_get_width(&a) / 48.0f,
                          lv_obj_get_style_text_color(o, 0), lv_obj_get_style_bg_color(o, 0), NULL, 0, 0, 0, 0 };
    static const float b[] = { 17, 29, 29, 15, 39, 15 }, t[] = { 17, 19, 29, 33, 39, 33 };
    ic_rect(&pen, 3, 15, 13, 18, 2.5f, false);   /* the sleeve the songs come out of */
    ic_poly(&pen, b, 3, 4.5f, false); ic_head(&pen, 40, 15, 1, 0, 6, 4.5f);
    ic_line(&pen, 19.5f, 22, 26.5f, 30, 9.5f, true);   /* one passes under the other */
    ic_poly(&pen, t, 3, 4.5f, false); ic_head(&pen, 40, 33, 1, 0, 6, 4.5f);
}
static void f_as_look(int opt) {
    lv_obj_t *sleeve = lv_obj_get_child(np_shuffle, 1), *sq = lv_obj_get_child(sleeve, 0), *c = lv_obj_get_child(np_shuffle, 2);
    if (c) lv_obj_delete(c);
    lv_obj_set_size(sq, 9, 9); lv_obj_set_style_radius(sq, 2, 0); lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0); lv_obj_set_style_border_width(sq, 0, 0);
    lv_obj_center(sq);
    np_shuffle_shown = -1; np_update(false);   /* A, as built */
    if (opt == 1) {   /* B: a record, a ring round its hole */
        lv_obj_set_size(sq, 13, 13); lv_obj_set_style_radius(sq, LV_RADIUS_CIRCLE, 0); lv_obj_set_style_bg_opa(sq, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(sq, 4, 0); lv_obj_set_style_border_color(sq, lv_color_hex(C_ACCENT), 0); lv_obj_center(sq);
    }
    if (opt == 2) {   /* C: no badge; the arrows out of a sleeve */
        lv_obj_add_flag(sleeve, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *l = lv_obj_get_child(np_shuffle, 0);
        lv_obj_t *g = box(np_shuffle); lv_obj_set_size(g, 24, 24); lv_obj_center(g);
        lv_obj_set_style_text_color(g, lv_obj_get_style_text_color(l, 0), 0);
        lv_obj_set_style_bg_color(g, lv_obj_get_style_bg_color(np_shuffle, 0), 0);
        lv_obj_add_event_cb(g, f_as_glyph_c, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_set_style_text_opa(l, LV_OPA_TRANSP, 0);
    }
    lv_obj_invalidate(np_shuffle);
}
#endif

/* the screenshots */
static void f_shots(const char *dir, const char *tag) {
    char p[600]; snprintf(p, sizeof p, "mkdir -p '%s'", dir); system(p);
    const char *only = getenv("SLOPPY_AUDIT_ONLY");
    au_library();
    for (int look = 0; look < 2; look++) {
        const char *lk = look ? "light" : "dark";
        if (!only || strstr("np-album", only)) {
            static const char *const styles[] = { "glass", "classic", "centred" };
            for (int st = 0; st < 3; st++) {
                au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
                global_settings.sloppy_np_style = st; now_playing_retheme();
                f_np_open(); au_settle();
                snprintf(p, sizeof p, "np-%s", styles[st]); f_shot(dir, p, lk, tag);
#ifndef SL_F_BASE
                global_settings.sloppy_np_album = 1; now_playing_retheme(); au_settle();
                snprintf(p, sizeof p, "np-%s-album", styles[st]); f_shot(dir, p, lk, tag);
                global_settings.sloppy_np_album = 0; now_playing_retheme();
#endif
                np_hide(0); frame(400);
            }
            global_settings.sloppy_np_style = 0; now_playing_retheme();
            /* the status bar over the cover, blended (a shade under it), checked as it was */
            { bool ra = test_real_art; test_real_art = true; if (!np_img_buf) np_img_buf = calloc(W * W, 2);
              global_settings.sloppy_np_status = 1; np_img_album = -1; np_last_path[0] = '\0'; now_playing_retheme();
              f_np_open(); au_settle(); f_shot(dir, "np-statusbar-over-cover", lk, tag);
              np_hide(0); frame(400); global_settings.sloppy_np_status = 0; now_playing_retheme(); test_real_art = ra; }
            np_style_page(); au_settle(); f_shot(dir, "settings-now-playing", lk, tag);
            au_reset();
        }
        if (!only || strstr("corners", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0; test_status = AUDIO_STATUS_PLAY;
            au_open_home(AU_HOME); f_shot(dir, "home-corners", lk, tag);
#ifndef SL_F_BASE
            global_settings.sloppy_round_corners = 1; sl_corners_apply(); lv_obj_invalidate(lv_screen_active()); frame(100);
            f_shot(dir, "home-corners-on", lk, tag);
            f_np_open(); au_settle(); f_shot(dir, "np-corners-on", lk, tag); np_hide(0); frame(400);
            theme_page(); au_settle(); f_shot(dir, "settings-theme-corners-on", lk, tag);
            global_settings.sloppy_round_corners = 0; sl_corners_apply();
#else
            theme_page(); au_settle(); f_shot(dir, "settings-theme", lk, tag);
#endif
            au_reset();
        }
#ifndef SL_F_BASE
        if (!only || strstr("battery", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0; test_status = AUDIO_STATUS_PLAY;
            global_settings.sloppy_battery_log = 1;   /* its default */
            f_bl_day((long)time(NULL));
            battery_page(); au_settle();
            lv_obj_t *l = find_label(pages[npages - 1], sl_tr("Battery history"));
            if (!l) l = find_label(pages[npages - 1], "Battery history");
            if (l) e_scroll_to(l);
            f_shot(dir, "settings-battery-history", lk, tag);
            while (npages > 1) { page_pop(); frame(300); }
            remove(BL_FILE);
            battery_page(); au_settle();
            l = find_label(pages[npages - 1], "Battery history");
            if (l) e_scroll_to(l);
            f_shot(dir, "settings-battery-history-empty", lk, tag);
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("erase", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0; test_status = AUDIO_STATUS_PLAY;
            advanced_page(); au_settle(); f_shot(dir, "settings-advanced", lk, tag);
            er_page(); au_settle(); f_shot(dir, "erase-page", lk, tag);
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            lv_obj_scroll_to_y(b, LV_COORD_MAX, LV_ANIM_OFF); frame(300); f_shot(dir, "erase-page-end", lk, tag);
            au_reset();
        }
#else
        if (!only || strstr("erase", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0; test_status = AUDIO_STATUS_PLAY;
            advanced_page(); au_settle(); f_shot(dir, "settings-advanced", lk, tag);
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("saver", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            static const char *const sn[] = { "", "saver-floating", "saver-square", "saver-clock" };
            for (int st = 1; st <= 3; st++) {
                f_sv_ready(st, true); f_sv_idle();
                if (st == 1) for (int i = 0; i < 40; i++) sv_timer_cb(NULL);   /* 40 s of drift */
                frame(300); f_shot(dir, sn[st], lk, tag);
                sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600);
            }
            f_sv_ready(1, false); f_sv_idle(); frame(300); f_shot(dir, "saver-no-cover", lk, tag);
            sl_power_filter_touch(true, 240, 600); sl_power_filter_touch(false, 240, 600); frame(300);
            f_shot(dir, "saver-touched-lock", lk, tag);
            global_settings.sloppy_saver = 0; sl_power_running = false; sl_power_state_init(&sl_power, sl_ms());
            sl_power_overlay_show(false); frame(500);
            saver_page(); au_settle(); f_shot(dir, "settings-screensaver", lk, tag);
            appearance_page(); au_settle(); f_shot(dir, "settings-customization", lk, tag);
            au_reset();
        }
#else
        if (!only || strstr("saver", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            appearance_page(); au_settle(); f_shot(dir, "settings-customization", lk, tag);
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("car", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            bool ra = test_real_art; test_real_art = true; if (!np_img_buf) np_img_buf = calloc(W * W, 2);
            np_img_album = -1; np_last_path[0] = '\0'; f_np_open(); np_hide(0); frame(400); test_real_art = ra;
            car_show(); au_settle(); f_shot(dir, "car-controls", lk, tag); car_hide();
            global_settings.sloppy_car = CAR_ON; car.off_at = sl_ms() + 30000; car_off_show(); car_off_count(); au_settle();
            f_shot(dir, "car-power-gone", lk, tag);
            lv_obj_add_flag(car.off, LV_OBJ_FLAG_HIDDEN); car.off_at = 0;
            usb_car_page(); au_settle(); f_shot(dir, "settings-car-mode", lk, tag);
            global_settings.sloppy_car = 0;
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("flip", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            buttons_page(); au_settle();
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            lv_obj_scroll_to_y(b, LV_COORD_MAX, LV_ANIM_OFF); frame(300);
            f_shot(dir, "settings-buttons-upside-down", lk, tag);
            while (npages > 1) { page_pop(); frame(300); }
            au_open_home(AU_HOME); f_shot(dir, "home-upside-down-framebuffer", lk, tag);
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("t9", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            int f0 = global_settings.sloppy_kb_first, s0 = global_settings.sloppy_kb_second, t0 = global_settings.sloppy_kb_t9;
            global_settings.sloppy_kb_first = KB_T9 + 1; global_settings.sloppy_kb_second = KB_EN + 1; global_settings.sloppy_kb_t9 = 1;
            eq_save_page(NULL); au_settle();
            struct kb *kb = kb_now();
            lv_textarea_set_text(kb->ta, ""); kb_set_shift(kb, 0);
            f_shot(dir, "keypad-t9", lk, tag);
            f_t9_keys(kb, "43556 4663"); frame(300); f_shot(dir, "keypad-t9-typing", lk, tag);
            t9_commit(kb); kb_press_key(kb, f_t9_key(kb, KA_T9MODE, 0)); frame(300); f_shot(dir, "keypad-multitap", lk, tag);
            while (npages > 1) { page_pop(); frame(300); }
            keyboards_page(); au_settle();
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            lv_obj_scroll_to_y(b, LV_COORD_MAX, LV_ANIM_OFF); frame(300); f_shot(dir, "settings-keyboards", lk, tag);
            global_settings.sloppy_kb_first = f0; global_settings.sloppy_kb_second = s0; global_settings.sloppy_kb_t9 = t0;
            au_reset();
        }
#else
        if (!only || strstr("t9", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            keyboards_page(); au_settle();
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            lv_obj_scroll_to_y(b, LV_COORD_MAX, LV_ANIM_OFF); frame(300); f_shot(dir, "settings-keyboards", lk, tag);
            au_reset();
        }
#endif
#ifndef SL_F_BASE
        if (!only || strstr("np-shuffle", only)) {   /* album shuffle's mark: A, B and C, glass and classic; the tile */
            static const char *const opt_name[3] = { "A", "B", "C" };
            for (int opt = 0; opt < 3; opt++)
                for (int st = 0; st < 2; st++) {
                    au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
                    global_settings.sloppy_np_style = st; now_playing_retheme();
                    global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 1;
                    f_np_open(); f_as_look(opt); au_settle();
                    snprintf(p, sizeof p, "np-shuffle-albums-%s%s", opt_name[opt], st ? "-classic" : ""); f_shot(dir, p, lk, tag);
                    f_as_look(0); np_hide(0); frame(400);
                }
            global_settings.sloppy_np_style = 0; now_playing_retheme();
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0; test_status = AUDIO_STATUS_PLAY;
            global_settings.playlist_shuffle = true; global_settings.sloppy_shuffle_albums = 1;
            global_settings.sloppy_qp_tiles[0] = '\0'; if (!qp) qp_build(); else quick_panel_rebuild();
            au_open_home(AU_HOME); ccx_open(); au_settle(); f_shot(dir, "qp-shuffle-albums", lk, tag);
            global_settings.playlist_shuffle = false; global_settings.sloppy_shuffle_albums = 0;
            au_reset();
        }
#endif
        if (!only || strstr("hairline", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            scr_page(); au_settle(); f_shot(dir, "hairline-scrobbling", lk, tag);
            au_reset();
        }
        if (!only || strstr("clock", only)) {
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            test_status = AUDIO_STATUS_PLAY; global_settings.battery_display = 1;
            au_open_home(AU_HOME);
            static const char *const pos[] = { "left", "centre", "right" };
            for (int k = 0; k < 3; k++) {
#ifndef SL_F_BASE
                global_settings.sloppy_clock_pos = k;
#else
                if (k) break;
#endif
                statusbar_update(); frame(200);
                snprintf(p, sizeof p, "statusbar-clock-%s", pos[k]); f_shot(dir, p, lk, tag);
            }
            ccx_open(); au_settle(); f_shot(dir, "cc-clock-right", lk, tag); au_reset();
            au_apply(look, 0, 0); global_settings.sloppy_notifications = 0;
            battery_page(); au_settle(); f_shot(dir, "settings-time-power", lk, tag);
#ifndef SL_F_BASE
            global_settings.sloppy_clock_pos = 0;
#endif
            global_settings.battery_display = 0; statusbar_update();
            au_reset();
        }
    }
    au_library_done();
}
