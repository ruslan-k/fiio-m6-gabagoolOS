/* A-B repeat on Now Playing's seek bar. Included from ui_test.c after
 * batch_taste.inc. SLOPPY_AB_SHOTS=1 runs these tests and their ab-* screens
 * alone, then exits. */

static bool ab_toast_has(const char *w)
{
    return has_text(lv_layer_top(), w) || (notes_on() && nh.n && strstr(nh.list[0].title, w));
}
/* a finger on the bar at x, still for ms, then up */
static void ab_hold(int x, int y, int ms)
{
    touch_at(x, y, true);
    for (int t = 40; t < ms; t += 40) touch_at(x, y, true);
    touch_at(x, y, false);
    frame(100);
}
/* the knob somewhere else: the song at ms, Now Playing told */
static void ab_song_at(unsigned long ms) { test_track.elapsed = ms; np_update(false); frame(100); }
static unsigned ab_px(int x, int y) { return pixels[y * W + x]; }

static void abr_tests(void)
{
    struct mp3entry t0 = test_track;
    int st0 = test_status, rep0 = global_settings.repeat_mode, style0 = global_settings.sloppy_np_style;
    int theme0 = global_settings.sloppy_theme;
    unsigned lat0 = sl_test_out_latency_ms;
    bool open0 = np_open;
    /* "another song" below tidies Up Next as a song change does: the queue goes back as it was after */
    int q00 = queued, st00 = started, fi00 = first_index;
    static int qt00[sizeof queue_tracks / sizeof queue_tracks[0]];
    static bool qf00[sizeof queue_flags / sizeof queue_flags[0]];
    memcpy(qt00, queue_tracks, sizeof qt00); memcpy(qf00, queue_flags, sizeof qf00);
    unsigned a, b;
    sl_test_out_latency_ms = 0;
    test_status = AUDIO_STATUS_PLAY;
    sl_track_path(0, test_track.path, sizeof test_track.path);
    test_track.title = "Blue Hours"; test_track.artist = "Mira Sol"; test_track.album = "Blue Hours";
    test_track.length = 240000; test_track.elapsed = 60000;
    global_settings.repeat_mode = REPEAT_ALL;
    global_settings.sloppy_np_style = 0; global_settings.sloppy_theme = 0; now_playing_retheme();
    np_show(); frame(500); np_update(true); frame(100);
    lv_area_t sk; lv_obj_get_coords(np_seek, &sk);
    int sy = (sk.y1 + sk.y2) / 2, sw = sk.x2 - sk.x1 + 1, hx = sk.x1 + sw / 2;
    int xa = sk.x1 + 249 * sw / 1000, xb = sk.x1 + 374 * sw / 1000;   /* 59.8 s and 89.8 s of 240 */
    assert(global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));

    {   /* a tap, a short still press: neither seeks nor marks */
        int s0 = audio_seeks;
        touch_at(hx, sy, true); touch_at(hx, sy, false); frame(100);
        for (int i = 0; i < 8; i++) touch_at(hx, sy, true);   /* 320 ms */
        touch_at(hx, sy, false); frame(100);
        assert(audio_seeks == s0 && global_settings.repeat_mode == REPEAT_ALL && !np_ab_armed && np_ab_pin_pm < 0);
        /* a drag: one seek, on release, and no mark */
        touch_at(hx, sy, true);
        for (int i = 1; i <= 6; i++) touch_at(hx + i * sw / 30, sy, true);
        touch_at(hx + sw / 5, sy, false); frame(100);
        assert(audio_seeks == s0 + 1 && global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        /* held long enough to arm, then dragged after all: a seek, no mark */
        ab_song_at(60000); s0 = audio_seeks;
        touch_at(hx, sy, true);
        for (int i = 0; i < 17; i++) touch_at(hx, sy, true);
        assert(np_ab_armed && np_ab_pin_pm >= 0);
        for (int i = 1; i <= 6; i++) touch_at(hx - i * sw / 30, sy, true);
        assert(!np_ab_armed && np_ab_pin_pm < 0);
        touch_at(hx - sw / 5, sy, false); frame(100);
        assert(audio_seeks == s0 + 1 && global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        printf("PASS: A-B: a tap, a short press and a drag on the seek bar are as before; a hold that moves is a drag.\n");
    }

    /* the column where A and B will be, with no loop on: the plain bar */
    ab_song_at(150000); shot("ab-none.ppm");
    unsigned base_a = ab_px(xa, sk.y1 - 3), base_b = ab_px(xb, sk.y1 - 3);
    ab_song_at(60000);

    {   /* the first hold: a preview at 600 ms, A on release, where the song was at the touch */
        int s0 = audio_seeks;
        touch_at(hx, sy, true);
        for (int i = 0; i < 12; i++) touch_at(hx, sy, true);   /* 520 ms */
        assert(!np_ab_armed);
        for (int i = 0; i < 3; i++) touch_at(hx, sy, true);    /* 640 ms */
        assert(np_ab_armed && np_ab_pin_pm == 249);
        test_track.elapsed = 60700;          /* the song moved on under the finger: the mark is the touch's */
        touch_at(hx, sy, true); touch_at(hx, sy, false); frame(100);
        assert(global_settings.repeat_mode == REPEAT_AB && np_ab_prev == REPEAT_ALL);
        assert(ab_get_A_marker(&a) && a == 59800 && !ab_get_B_marker(&b) && np_ab_a == 59800 && np_ab_a_pm == 249);
        assert(audio_seeks == s0 && ab_toast_has("A set at 0:59") && !np_ab_armed && np_ab_pin_pm < 0);
        assert(lv_obj_has_state(np_repeat, LV_STATE_CHECKED) && np_repeat_shown == 3);
        lv_obj_t *badge = lv_obj_get_child(np_repeat, 1);
        assert(!lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN) && !strcmp(lv_label_get_text(lv_obj_get_child(badge, 0)), "AB"));
        char lb[24]; assert(!strcmp(qp_tile_label(1, lb, sizeof lb), "A-B repeat"));
        assert(np_repeat_base() == REPEAT_ALL);
        ab_song_at(150000); shot("ab-a-only.ppm");
        assert(ab_px(xa, sk.y1 - 3) != base_a && ab_px(xb, sk.y1 - 3) == base_b);   /* one pin, at A */
        printf("PASS: A-B: a still hold previews at 600 ms and marks A where the song was heard at the touch.\n");
    }
    {   /* the second: B, and straight back to A; the codec's report past B goes back again */
        ab_song_at(90000);
        int s0 = audio_seeks;
        ab_hold(hx, sy, 700);
        assert(global_settings.repeat_mode == REPEAT_AB && ab_get_A_marker(&a) && a == 59800 && ab_get_B_marker(&b) && b == 89800);
        assert(audio_seeks == s0 + 1 && test_track.elapsed == 59800 && ab_toast_has("Repeating 0:59 to 1:29"));
        ab_position_report(89800 + 50);
        assert(audio_seeks == s0 + 2 && test_track.elapsed == 59800);
        ab_song_at(150000); shot("ab-look-pins.ppm");
        assert(ab_px(xa, sk.y1 - 3) != base_a && ab_px(xb, sk.y1 - 3) != base_b);
        ab_song_at(70000); shot("ab-pins-span.ppm");   /* the part still to play, tinted */
        printf("PASS: A-B: the second hold marks B and goes back to A; the loop goes back from B.\n");
    }
    {   /* the other looks, for choosing */
        ab_song_at(70000);
        np_ab_look = 1; lv_obj_invalidate(np_seek); shot("ab-look-brackets.ppm");
        np_ab_look = 2; lv_obj_invalidate(np_seek); shot("ab-look-dots.ppm");
        np_ab_look = 0; lv_obj_invalidate(np_seek); frame(100);
        global_settings.sloppy_np_style = 1; now_playing_retheme(); np_update(true); frame(300); shot("ab-pins-classic.ppm");   /* the accent's ink */
        {   /* Classic dark: the AB badge wears the accent ring (its dark edge was lost in the black), 4 px wider for it */
            lv_obj_t *badge = lv_obj_get_child(np_repeat, 1);
            assert(lv_obj_get_style_border_width(badge, 0) == 2 && lv_obj_get_width(badge) == 32);
            global_settings.sloppy_theme = 1; now_playing_retheme(); np_update(true); frame(100);   /* Classic light: none */
            assert(lv_obj_get_style_border_width(badge, 0) == 0 && lv_obj_get_width(badge) == 28);
            global_settings.sloppy_theme = 0; now_playing_retheme(); np_update(true); frame(100);
        }
        np_ab_look = 1; lv_obj_invalidate(np_seek); shot("ab-look-brackets-classic.ppm");
        np_ab_look = 2; lv_obj_invalidate(np_seek); shot("ab-look-dots-classic.ppm");
        np_ab_look = 0; lv_obj_invalidate(np_seek); frame(100);
        global_settings.sloppy_theme = 1; now_playing_retheme(); np_update(true); frame(300); shot("ab-pins-light.ppm");
        global_settings.sloppy_np_style = 0;
        global_settings.sloppy_theme = 3; now_playing_retheme(); np_update(true); frame(300); shot("ab-pins-zule.ppm");
        global_settings.sloppy_theme = 0; now_playing_retheme(); np_update(true); frame(300);
        global_settings.sloppy_np_style = 3; now_playing_retheme(); np_show(); frame(300); wv_poll();
        if (wv) { for (int c = 0; c < WV_N; c++) wv->col[c] = wave_shape(c); wv->changed = false; wv->grow = 256; }
        np_update(true); lv_obj_invalidate(np_seek); shot("ab-pins-wave.ppm");
        global_settings.sloppy_np_style = 0; now_playing_retheme(); np_show(); frame(300); np_update(true); frame(100);
        lv_obj_get_coords(np_seek, &sk);
        sy = (sk.y1 + sk.y2) / 2;
        shot("ab-repeat-badge.ppm");
    }
    {   /* the third hold ends it: the mode from before, no markers, said once */
        ab_hold(hx, sy, 700);
        assert(global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a) && !ab_get_B_marker(&b));
        assert(np_ab_a < 0 && np_ab_b < 0 && ab_toast_has("A-B repeat off") && np_repeat_shown == 1);
        assert(lv_obj_has_flag(lv_obj_get_child(np_repeat, 1), LV_OBJ_FLAG_HIDDEN));
        ab_song_at(150000);
        assert(ab_px(xa, sk.y1 - 3) == base_a && ab_px(xb, sk.y1 - 3) == base_b);   /* nothing drawn with no loop */
        printf("PASS: A-B: a third hold ends the loop and gives back Repeat all; nothing is drawn after.\n");
    }
    {   /* B before A swaps them; B within a second of A is a second after it */
        ab_song_at(60000); ab_hold(hx, sy, 700);
        ab_song_at(30000); ab_hold(hx, sy, 700);
        assert(ab_get_A_marker(&a) && a == 29800 && ab_get_B_marker(&b) && b == 59800 && test_track.elapsed == 29800);
        ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_ALL);
        ab_song_at(60000); ab_hold(hx, sy, 700);
        ab_song_at(60500); ab_hold(hx, sy, 700);
        assert(ab_get_A_marker(&a) && a == 59800 && ab_get_B_marker(&b) && b == 60800);
        printf("PASS: A-B: B before A swaps them; the shortest loop is a second.\n");
    }
    {   /* the repeat button during a loop ends it and goes no further */
        lv_obj_send_event(np_repeat, LV_EVENT_CLICKED, NULL);
        assert(global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a) && ab_toast_has("A-B repeat off"));
        /* the control centre's tile too */
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        { lv_event_t ev; memset(&ev, 0, sizeof ev); ev.user_data = (void *)(intptr_t)1; qp_long_consumed = false; qp_tile_press(&ev); }
        assert(global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        /* next: the loop is off before the skip */
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        int n0 = audio_nexts;
        sl_next();
        assert(global_settings.repeat_mode == REPEAT_ALL && audio_nexts == n0 + 1 && !ab_get_A_marker(&a));
        /* and previous */
        ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        sl_prev(); assert(global_settings.repeat_mode == REPEAT_ALL);
        test_status = AUDIO_STATUS_PLAY;
        /* another song started some other way: the next quarter second ends it */
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        sl_track_path(1, test_track.path, sizeof test_track.path);
        periodic(NULL);
        assert(global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        sl_track_path(0, test_track.path, sizeof test_track.path); np_update(true); frame(100);
        /* REPEAT_AB from config.cfg (a power-off mid-loop): no markers, so off */
        global_settings.repeat_mode = REPEAT_AB; np_ab_prev = REPEAT_OFF; periodic(NULL);
        assert(global_settings.repeat_mode == REPEAT_OFF);
        /* internet radio and songs with no length: a hold marks nothing */
        global_settings.repeat_mode = REPEAT_ALL;
        unsigned long len0 = test_track.length; test_track.length = 0;
        ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_ALL);
        test_track.length = len0;
        printf("PASS: A-B: the repeat button, the control centre, a skip and another song end the loop.\n");
    }
    {   /* the skips that go round sl_next: under REPEAT_AB the playlist lands
           on the looping song, so each ends the loop first */
        int q0 = queued, st0q = started, fi0 = first_index, qt0[4]; bool qf0[4];
        memcpy(qt0, queue_tracks, sizeof qt0); memcpy(qf0, queue_flags, sizeof qf0);
        queued = 4; started = 0; first_index = 0;
        for (int i = 0; i < 4; i++) { queue_tracks[i] = i; queue_flags[i] = false; }
        sl_track_path(0, test_track.path, sizeof test_track.path);
        /* Up Next's row three down */
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        uq_snapshot_amount = playlist_amount(); uq_snapshot_current = cur_index();
        { struct playlist_track_info inf; assert(playlist_get_track_info(NULL, uq_snapshot_current, &inf) >= 0);
          strlcpy(uq_snapshot_path, inf.filename, sizeof uq_snapshot_path); }
        { lv_event_t ev; memset(&ev, 0, sizeof ev); ev.user_data = (void *)(intptr_t)3; uq_jump_cb(&ev); }
        assert(started == 3 && global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        /* the phone's queue */
        started = 0;
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        { char qy[48]; snprintf(qy, sizeof qy, "k=2&r=%u", rm_qrev()); rm_jump(qy); }
        assert(started == 2 && global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        /* an audiobook's +30 past its chapter's end */
        started = 0;
        ab_song_at(60000); ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_AB);
        int n0 = audio_nexts;
        test_track.elapsed = test_track.length - 10000;
        np_book_skip(1);
        assert(audio_nexts == n0 + 1 && global_settings.repeat_mode == REPEAT_ALL && !ab_get_A_marker(&a));
        queued = q0; started = st0q; first_index = fi0;
        memcpy(queue_tracks, qt0, sizeof qt0); memcpy(queue_flags, qf0, sizeof qf0);
        printf("PASS: A-B: Up Next's tap, the phone's queue and an audiobook's +30 end the loop before they skip.\n");
    }
    {   /* over Bluetooth what is heard is behind what is played: A and B
           are where they were heard, in the song, and the codec turns there */
        sl_test_out_latency_ms = 250;
        sl_track_path(0, test_track.path, sizeof test_track.path); np_update(true); frame(100);
        ab_song_at(60000 + 250); ab_hold(hx, sy, 700);
        ab_song_at(90000 + 250); ab_hold(hx, sy, 700);
        assert(np_ab_a == 59800 && np_ab_b == 89800 && ab_get_A_marker(&a) && a == 59800);
        assert(ab_get_B_marker(&b) && b == 89800 && test_track.elapsed == 59800);
        ab_hold(hx, sy, 700); assert(global_settings.repeat_mode == REPEAT_ALL);
        sl_test_out_latency_ms = 0;
        printf("PASS: A-B: over Bluetooth A and B are where they were heard.\n");
    }
    global_settings.repeat_mode = rep0; global_settings.sloppy_np_style = style0; global_settings.sloppy_theme = theme0;
    now_playing_retheme();
    sl_test_out_latency_ms = lat0; test_track = t0; test_status = st0;
    queued = q00; started = st00; first_index = fi00;
    memcpy(queue_tracks, qt00, sizeof qt00); memcpy(queue_flags, qf00, sizeof qf00);
    if (!open0) np_hide(0);
    np_update(true); frame(500);
}
