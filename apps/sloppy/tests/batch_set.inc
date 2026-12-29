/* Settings and Customization as laid out for 1.7. Included by ui_test.c after batch_f.inc.
 * SLOPPY_SET_TESTS=1 runs them alone; SLOPPY_SET_SHOTS=<dir> the pictures of every page
 * (SLOPPY_SET_LOOK: each look, text size and language, "dark-0-0,light-3-4"; tiles is the Tiles layout, round the Round corners, list, line and pills
 * the other looks of a choice). */
static const struct { intptr_t code; const char *name; } sr_pages[] = {
    { 0, "settings" }, { 0x20034, "usb-car" }, { 0x20033, "accounts" }, { 0x2000d, "sound" }, { 0x20037, "tone" }, { 0x20038, "replaygain" },
    { 0x20039, "stereo" }, { 0x2003a, "outputs" }, { 0x2003b, "dac" }, { 0x2003c, "signal-path" }, { 0x2000a, "interface-sounds" },
    { 0x20002, "playback" }, { 0x2001e, "library" }, { 0x20003, "customization" }, { 0x20004, "colors" }, { 0x20014, "text" },
    { 0x20035, "status-bar" }, { 0x20009, "home" }, { 0x20016, "now-playing" }, { 0x2000b, "lock-screen" }, { 0x2000f, "control-center" },
    { 0x20036, "music-pages" }, { 0x2001d, "settings-look" }, { 0x20032, "turn-off" }, { 0x20011, "lyrics" }, { 0x2000c, "screen" },
    { 0x2000e, "buttons" }, { 0x20010, "battery" }, { 0x2003e, "language-time" }, { 0x2003f, "time-date" }, { 0x20040, "system" },
    { 0x20041, "bugs" }, { 0x20042, "reset" }, { 0x20017, "advanced" } };
static void sr_home(void) { while (npages > 1) { page_pop(); frame(400); } }
static void sr_open(intptr_t code) { if (code) card_row_open(code); else system_page(); frame(500); }
/* every bar of choices on the page: cells inside the bar, none on another, each name whole in its cell */
static int sr_bars(lv_obj_t *o)
{
    int bars = 0; lv_area_t bar, was = { 0 }; bool cells = false;
    lv_obj_get_coords(o, &bar);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    {
        lv_obj_t *k = lv_obj_get_child(o, i); bool cell = false;
        for (uint32_t e = 0; e < lv_obj_get_event_count(k); e++) cell |= lv_event_dsc_get_cb(lv_obj_get_event_dsc(k, e)) == opt_cell_draw;
        if (!cell) { bars += sr_bars(k); continue; }
        lv_area_t a, t; lv_obj_get_coords(k, &a); lv_obj_get_coords(lv_obj_get_child(k, 0), &t);
        const char *s = lv_label_get_text(lv_obj_get_child(k, 0));
        if (a.x1 < bar.x1 + SL_INSET || a.x2 > bar.x2 - SL_INSET || a.y1 < bar.y1 || a.y2 > bar.y2) { printf("bar: \"%s\" is outside it\n", s); assert(0); }
        if (cells && a.y1 <= was.y2 && (a.y1 != was.y1 || (a.x1 <= was.x2 && a.x2 >= was.x1))) { printf("bar: \"%s\" is on another\n", s); assert(0); }
        if (t.x1 < a.x1 || t.x2 > a.x2 || t.y1 < a.y1 || t.y2 > a.y2 || strstr(s, "...")) { printf("bar: \"%s\" doesn't fit: %d,%d-%d,%d in %d,%d-%d,%d\n", s, (int)t.x1, (int)t.y1, (int)t.x2, (int)t.y2, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2); assert(0); }
        cells = true; was = a;
    }
    return bars + cells;
}
/* the same for the other looks: every row of choices found by what it keeps, each name whole */
static int sr_choices(lv_obj_t *o)
{
    int found = 0; bool mine = false;
    for (uint32_t e = 0; e < lv_obj_get_event_count(o); e++) mine |= lv_event_dsc_get_cb(lv_obj_get_event_dsc(o, e)) == opt_pick_deleted;
    if (!mine) { for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) found += sr_choices(lv_obj_get_child(o, i)); return found; }
    struct opt_pick *k = lv_obj_get_user_data(o); lv_area_t row, a; lv_obj_get_coords(o, &row);
    for (int i = 0; i < (k->look == OPT_LINE ? k->named + 1 : k->n); i++)
    {
        lv_obj_t *l = k->look == OPT_LINE ? lv_obj_get_child(o, i) : lv_obj_get_child(lv_obj_get_child(o, i), 0); lv_obj_get_coords(l, &a);
        const char *s = lv_label_get_text(l); int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
        lv_point_t z; lv_text_get_size(&z, k->look == OPT_LINE && i ? sl_tr(k->names[k->sel < 0 ? 0 : k->sel]) : s, lv_obj_get_style_text_font(l, 0), 0, 0, w, LV_TEXT_FLAG_NONE);
        if (a.x1 < row.x1 || a.x2 > row.x2 || a.y1 < row.y1 || a.y2 > row.y2 || z.y > h + 1 || z.x > w || strstr(s, "...")) { printf("choice: \"%s\" doesn't fit: %d x %d in %d x %d\n", s, (int)z.x, (int)z.y, w, h); assert(0); }
    }
    return 1;
}
static void sr_bar_tests(void)
{
    static const intptr_t with[] = { 0x20004, 0x20038, 0x20039, 0x2003a, 0x2003b, 0x20002, 0x20016, 0x20035, 0x2000e, 0x20010, 0x20034, 0x20011 };
    int seen = 0;
    for (int lang = 0; lang < 14; lang++)
        for (int ts = 0; ts <= 3; ts += 3)
        {
            au_apply(2, ts, lang); global_settings.sloppy_notifications = 0; sr_home();
            for (int i = 0; i < (int)ARRAYLEN(with); i++) { sr_open(with[i]); lv_obj_update_layout(pages[npages - 1]); seen += sr_bars(pages[npages - 1]); sr_home(); }
        }
    assert(seen >= 14 * 2 * 12);
    printf("PASS: bars of choices: %d looked at in 14 languages at two text sizes, every name whole in its cell.\n", seen);
    au_apply(2, 0, 0); sr_home();
    /* a tap picks, the cell takes the accent and the one before gives it back */
    sr_open(0x20035); lv_obj_t *l = find_label(pages[npages - 1], "Center"); assert(l);
    lv_obj_t *k = lv_obj_get_parent(l), *row = lv_obj_get_parent(k); int at = lv_obj_get_index(k), old = sb_clock_pos(), other = old == at ? !at : old;
    lv_obj_scroll_to_view_recursive(row, LV_ANIM_OFF); frame(100); key_tap(lv_obj_get_child(row, other)); frame(400); assert(sb_clock_pos() == other); key_tap(k); frame(400);
    assert(sb_clock_pos() == at && lv_color_eq(lv_obj_get_style_bg_color(k, 0), lv_color_hex(C_ACCENT_UI)) && lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_child(row, other), 0), lv_color_hex(C_CARD_P)));
    key_tap(lv_obj_get_child(row, old)); frame(400); assert(sb_clock_pos() == old); sr_home();
    printf("PASS: a tap on a bar picks one and lets the other go.\n");
    /* the other looks: every name whole in 14 languages at two sizes, and a tap picks */
    for (int look = OPT_LIST; look <= OPT_PILLS; look++)
    {
        global_settings.sloppy_choices = look; seen = 0;
        for (int lang = 0; lang < 14; lang++)
            for (int ts = 0; ts <= 3; ts += 3)
            {
                au_apply(2, ts, lang); global_settings.sloppy_notifications = 0; sr_home();
                for (int i = 0; i < (int)ARRAYLEN(with); i++) { sr_open(with[i]); lv_obj_update_layout(pages[npages - 1]); seen += sr_choices(pages[npages - 1]); sr_home(); }
            }
        assert(seen >= 14 * 2 * 12);
        au_apply(2, 0, 0); sr_home(); sr_open(0x20035); old = sb_clock_pos(); int to = old == 1 ? 2 : 1;
        l = find_label(pages[npages - 1], look == OPT_LINE ? "Clock position" : to == 1 ? "Center" : "Right"); assert(l);
        key_tap(lv_obj_get_parent(l)); frame(700);
        if (look == OPT_LINE) { assert(acts_open_now && opt_line_open); l = find_label(acts, to == 1 ? "Center" : "Right"); assert(l); key_tap(lv_obj_get_parent(l)); frame(700); assert(!acts_open_now && find_label(pages[npages - 1], to == 1 ? "Center" : "Right")); }
        assert(sb_clock_pos() == to); tp_clock_pos(old); sr_home(); assert(!opt_line_open);
        printf("PASS: choices as %s: %d looked at in 14 languages at two text sizes, and a tap picks.\n", look == OPT_LIST ? "a list" : look == OPT_LINE ? "one line" : "pills", seen);
    }
    global_settings.sloppy_choices = 0;
}
static int th_ix(const char *key);
/* "What you had before", away again */
static void th_test_no_before(void) { if (th_n && th_is_before(&th_list[th_n - 1])) { th_del_k = th_n - 1; th_del_go_cb(NULL); } }
/* every setting there is, but for these, which are no looks, is kept by a theme: a new one under Customization that isn't stops here */
static void sr_theme_covers(void)
{
    static const char *const not_looks[] = {
        "looks kept", "pictures kept", "crash reports asked", "boot menu asked", "lost plays asked", "send crash reports", "check for updates", "sound volume", "interface sounds",
        "screen sleep", "power-on volume", "play through albums", "shuffle albums", "open now playing", "play key", "headset keys", "keys with screen off",
        "database update at start", "wifi", "airplay", "dlna", "localsend", "receive any file", "receive code", "listenbrainz", "scrobbler log", "lastfm", "automatic time",
        "time zone", "language", "output gain", "dsd gain compensation", "dac nos", "maximum digital volume", "developer overlay", "next key hold", "pull to refresh",
        "volume button step", "tap to wake", "swipe typing", "first keyboard", "second keyboard", "songs order", "albums order", "play key hold", "play key double",
        "next key double", "next key in a book", "book rewind after pause", "sleep timer", "jack maximum volume", "bluetooth maximum volume", "bluetooth volume button step",
        "usb dac maximum volume", "usb dac volume button step", "charge as a usb dac", "sound out over usb-c", "usb-c maximum volume", "usb-c volume button step", "night dim",
        "files allow delete", "impulse response", "impulse response file", "swap left and right", "sound by output", "line out", "untouched", "eq preamp", "eq auto level",
        "tone temperature", "tone deep bass", "tone thickness", "tone vocals", "tone sibilance", "tone air", "artists kept whole", "artist separators off", "genres kept whole",
        "compilations kept apart", "sort with articles", "years by decade", "phone keypad predictive", "upside down", "car mode", "battery log", "sleep when dark",
        "low battery mode", "low battery mode at", "charging light", "add-ons from other sources" };
    static char list[400000], themes[120000];
    struct { const char *p; char *b; size_t n; } f[] = { { "sloppyos/apps/settings_list.c", list, sizeof list }, { "sloppyos/apps/sloppy/sloppy_themes.inc", themes, sizeof themes } };
    for (int i = 0; i < 2; i++) { FILE *in = fopen(f[i].p, "r"); assert(in); size_t n = fread(f[i].b, 1, f[i].n - 1, in); assert(n && n < f[i].n - 1); f[i].b[n] = 0; fclose(in); }
    int kept = 0, other = 0;
    for (char *q = list; (q = strstr(q, "\"sloppy ")); q++)
    {
        char name[64], var[64]; int n = 0; while (q[8 + n] != '"') n++; assert(n < 64); snprintf(name, sizeof name, "%.*s", n, q + 8);
        char *v = q; while (v > list && strncmp(v, "sloppy_", 7)) v--; n = 0; while (isalnum((unsigned char)v[n]) || v[n] == '_') n++; snprintf(var, sizeof var, "%.*s", n, v);
        bool in = false; for (char *t = themes; !in && (t = strstr(t, var)); t++) in = !isalnum((unsigned char)t[n]) && t[n] != '_';
        bool no = false; for (int i = 0; i < (int)ARRAYLEN(not_looks); i++) no |= !strcmp(name, not_looks[i]);
        if (in == no) { printf("theme: \"sloppy %s\" is %s\n", name, in ? "kept, and called no look" : "not kept by themes: add it to th_fields, or say here it is no look"); assert(0); }
        kept += in; other += no;
    }
    printf("PASS: themes keep every look there is a setting for (%d); the %d others are no looks.\n", kept, other);
}
/* Themes: everything Customization has is changed, kept as a theme, put back to something else, and comes back with it */
static void sr_other(int step)
{
    for (int i = 0; i < TH_NF; i++) { int n = th_fields[i].max + 1; th_set(i, n < 100 ? (th_get(i) + step + n) % n : th_get(i) ^ 0x10101); }
}
static void sr_wall(uint16_t color)
{
    size_t n = (size_t)LCD_WIDTH * LCD_HEIGHT; uint16_t *px = malloc(n * 2); assert(px); for (size_t i = 0; i < n; i++) px[i] = color;
    int fd = open(WALL_CUSTOM_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(fd >= 0 && write(fd, px, n * 2) == (ssize_t)(n * 2)); close(fd); free(px);
    wall_own_changed(0);
}
static void sr_theme_tests(void)
{
    static struct user_settings was; was = global_settings; static struct th_theme a, b; char file[MAX_PATH];
    const char *tool0 = start_copy_tool; start_copy_tool = "/bin/sh";   /* the start copy's program: there */
    sr_theme_covers(); struct sl_ota_status o0, o1; sl_ota_status(&o0); o1 = o0; o1.bm_picture = true; sl_ota_test_force(&o1); early_file(false);
    uint8_t mo[MU_N]; bool mh[MU_N], hh[HA_N], zh[ZP_N]; mu_load(); ha_load(); zp_load();
    memcpy(mo, mu_order, sizeof mo); memcpy(mh, mu_hidden, sizeof mh); memcpy(hh, ha_hidden, sizeof hh); memcpy(zh, zp_hidden, sizeof zh);
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); int mine = th_n;
    sr_wall(0x1234); sr_other(1); global_settings.sloppy_home_wallpaper = WALL_CUSTOM; global_settings.sloppy_choices = 2;
    { uint8_t o = mu_order[0]; mu_order[0] = mu_order[3]; mu_order[3] = o; } mu_hidden[5] = !mu_hidden[5]; ha_hidden[4] = !ha_hidden[4]; zp_hidden[1] = !zp_hidden[1]; mu_save(); ha_save(); zp_save();
    th_add_cb(NULL); assert(th_n == mine + 1 && th_list[mine].wall && th_list[mine].sooner == 1); th_add_cb(NULL); assert(th_n == mine + 1);   /* the same again: no */
    a = th_list[mine]; th_wall_name(file, sizeof file, a.wall); assert(file_exists(file));
    th_read = false; th_load(); assert(th_n == mine + 1 && !memcmp(a.v, th_list[mine].v, sizeof a.v) && !memcmp(a.list, th_list[mine].list, sizeof a.list) && a.wall == th_list[mine].wall && th_list[mine].sooner == 1 && th_now_as(true, true) == mine);   /* from the card */
    /* everything otherwise, another picture, and the theme on again */
    early_file(true); sr_other(-1); global_settings.sloppy_choices = 1; global_settings.sloppy_home_wallpaper = 0; sr_wall(0x4321);
    { uint8_t o = mu_order[1]; mu_order[1] = mu_order[2]; mu_order[2] = o; } mu_hidden[5] = !mu_hidden[5]; mu_hidden[6] = !mu_hidden[6]; ha_hidden[4] = !ha_hidden[4]; zp_hidden[1] = !zp_hidden[1];
    assert(th_now_as(true, true) < 0); for (int i = 0; i < TH_NF; i++) assert(th_get(i) != a.v[i]);
    uint32_t other = wall_own_id(0); global_settings.sloppy_home_wallpaper = WALL_CUSTOM; int notes = global_settings.sloppy_notifications;
    th_apply(mine, false); frame(1500); memset(&b, 0, sizeof b); th_layout_now(&b);
    /* what there was a moment ago is kept, its own picture too, and comes back; what the theme had is in the theme, so it isn't kept again */
    assert(early_now() == 1 && th_n == mine + 2 && th_is_before(&th_list[mine + 1]) && th_list[mine + 1].wall == other && th_list[mine + 1].sooner == 2 && th_list[mine + 1].v[th_ix("notes")] == notes);
    { char f2[MAX_PATH]; th_wall_name(f2, sizeof f2, other); assert(file_exists(f2)); uint16_t *px = malloc(TH_SMALL_W * TH_SMALL_H * 2); for (int i = 0; i < 2; i++) { memset(px, 0, 100); assert(th_small_read(other, px) && px[0] == 0x4321 && px[TH_SMALL_W * TH_SMALL_H - 1] == 0x4321); } free(px);
      th_apply(mine + 1, false); frame(1500); assert(th_n == mine + 2 && wall_own_id(0) == other && early_now() == 2 && global_settings.sloppy_choices == 1 && th_now_as(true, true) == mine + 1);
      /* the plus makes it a theme like the others; another look then is kept in its place */
      th_add_cb(NULL); assert(th_n == mine + 2 && !th_is_before(&th_list[mine + 1]) && !strncmp(th_list[mine + 1].name, sl_tr("Theme"), strlen(sl_tr("Theme"))));
      global_settings.sloppy_love_star = !global_settings.sloppy_love_star; th_apply(mine, false); frame(1500); assert(th_n == mine + 3 && th_is_before(&th_list[mine + 2]) && th_list[mine + 2].wall == other);
      th_test_no_before(); assert(th_n == mine + 2 && file_exists(f2)); th_del_k = mine + 1; th_del_go_cb(NULL); assert(th_n == mine + 1 && !file_exists(f2) && file_exists(file)); }
    for (int i = 0; i < TH_NF; i++) if (a.v[i] != th_get(i)) { printf("theme: %s is %d, was kept as %d\n", th_fields[i].key, th_get(i), a.v[i]); assert(0); }
    for (int i = 0; i < TH_NL; i++) if (strcmp(a.list[i], b.list[i])) { printf("theme: %s is %s, was kept as %s\n", th_lists[i], b.list[i], a.list[i]); assert(0); }
    wall_own_changed(0); assert(wall_own_id(0) == a.wall && th_now_as(true, true) == mine);
    /* themes tried one after another: what you made yourself stays kept, its picture too, over a restart as well; a change of your own then is kept in its place */
    { static struct th_theme own, back; th_test_no_before(); global_settings.sloppy_accent_color = 0x123456; global_settings.sloppy_home_wallpaper = WALL_CUSTOM; mu_hidden[6] = !mu_hidden[6]; mu_save(); sr_wall(0x0f0f);
      static char keep17[8192]; int fd, n; th_as_now(&own, ""); assert(th_now_as(true, true) < 0 && own.wall); char f2[MAX_PATH]; th_wall_name(f2, sizeof f2, own.wall);
      th_apply(0, false); frame(1500); assert(th_n == mine + 2 && th_list[mine + 1].wall == own.wall);
      th_apply(mine, false); frame(1500); th_read = false; th_load(); th_apply(1, false); frame(1500); th_apply(mine, false); frame(1500);
      /* and one 1.6.6 kept, which doesn't name everything */
      fd = open(TH_17, O_RDONLY); n = (int)read(fd, keep17, sizeof keep17 - 1); close(fd); assert(n > 0); th_list[mine].list[0][0] = 0; th_list[mine].v[th_ix("notes")] = TH_ASIS; th_apply(mine, false); frame(1500); th_apply(2, false); frame(1500); th_apply(mine, false); frame(1500);
      assert(th_n == mine + 2 && th_is_before(&th_list[mine + 1]) && th_list[mine + 1].wall == own.wall && file_exists(f2));
      th_apply(mine + 1, false); frame(1500); th_as_now(&back, ""); assert(!memcmp(&own, &back, sizeof own));
      /* one of ours after another keeps nothing, for nothing goes; your home, moved since, is still kept when a theme with its own comes */
      th_apply(0, false); frame(1500); th_test_no_before(); mu_hidden[6] = !mu_hidden[6]; mu_save(); th_as_now(&own, ""); th_apply(1, false); frame(1500); assert(th_n == mine + 1); th_apply(mine, false); frame(1500); assert(th_n == mine + 2 && !strcmp(th_list[mine + 1].list[TH_HIDE_MUSIC], own.list[TH_HIDE_MUSIC]));
      th_test_no_before(); th_list[mine] = a; assert(th_save()); th_apply(mine, false); frame(1500); th_test_no_before(); }
    /* what a later version wrote is written back */
    { static char big[8192]; int fd = open(TH_17, O_RDONLY); assert(fd >= 0); int n = (int)read(fd, big, 6000); close(fd); assert(n > 0 && big[n - 1] == '\n'); strcpy(big + n - 1, ",font=serif,motion=2\n"); fd = open(TH_17, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, big, strlen(big)) == (ssize_t)strlen(big)); close(fd);
      th_read = false; th_load(); assert(th_list[mine].rest && !strcmp(th_list[mine].rest, ",font=serif,motion=2") && th_save()); th_read = false; th_load(); assert(th_list[mine].rest && !strcmp(th_list[mine].rest, ",font=serif,motion=2") && th_list[mine].wall == a.wall); }
    /* one from 1.6.6 has no themes-17.txt: choices are blocks, the rest since 1.7 stays as you have it */
    remove(TH_17); th_read = false; th_load(); assert(th_n == mine + 1 && !th_list[mine].v[th_ix("choices")] && th_list[mine].v[th_ix("notes")] == TH_ASIS && !th_list[mine].list[0][0] && !th_list[mine].wall);
    global_settings.sloppy_choices = 3; global_settings.sloppy_album_badges = !a.v[th_ix("badges")]; mu_hidden[6] = !mu_hidden[6]; bool hid = mu_hidden[6];
    th_apply(mine, false); th_test_no_before(); frame(1500); assert(!global_settings.sloppy_choices && global_settings.sloppy_album_badges == !a.v[th_ix("badges")] && mu_hidden[6] == hid);
    /* 1.6.6 saves its two files and leaves themes-17.txt: nothing is lost; another theme under the same name gets nothing */
    th_list[mine] = a; assert(th_save()); th_n = mine; th_list[mine] = a; th_n++; assert(th_room() && th_save_more()); th_room_free(); th_read = false; th_load(); assert(th_list[mine].wall == a.wall && th_list[mine].v[th_ix("choices")] == 2);
    th_list[mine].v[3] ^= 1; { int n = th_n; static char keep[4096]; int fd = open(TH_17, O_RDONLY); assert(fd >= 0); int kn = (int)read(fd, keep, sizeof keep); close(fd); assert(kn > 0 && th_save()); fd = open(TH_17, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, keep, kn) == kn); close(fd); th_read = false; th_load(); assert(th_n == n && !th_list[mine].wall && !th_list[mine].list[0][0]); }
    /* ours change how it looks and nothing else */
    global_settings.sloppy_choices = 3; global_settings.sloppy_album_no_artist = 1; global_settings.battery_display = 1; th_apply(0, false); frame(1500); th_test_no_before(); assert(!global_settings.sloppy_choices && global_settings.sloppy_album_no_artist == 1 && global_settings.battery_display == 1);
    /* two with one picture share its copy: it goes with the last of them */
    if (!file_exists(file)) assert(th_copy(WALL_CUSTOM_FILE, file));   /* no theme had it a moment ago */
    th_list[mine] = a; th_list[mine + 1] = a; strcpy(th_list[mine + 1].name, "Theme 9"); th_n = mine + 2; th_del_k = mine; th_del_go_cb(NULL); assert(th_n == mine + 1 && file_exists(file)); th_del_k = mine; th_del_go_cb(NULL); assert(th_n == mine && !file_exists(file));
    memcpy(mu_order, mo, sizeof mo); memcpy(mu_hidden, mh, sizeof mh); memcpy(ha_hidden, hh, sizeof hh); memcpy(zp_hidden, zh, sizeof zh); mu_save(); ha_save(); zp_save();
    start_copy_tool = tool0;
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); remove(WALL_CUSTOM_FILE); wall_own_changed(0); th_read = false; global_settings = was; sl_text_step = global_settings.sloppy_text_size; sl_corners_apply(); remove(BOOTPIC_OFF); sl_ota_test_force(&o0); appearance_reload((void *)2); frame(700);
    printf("PASS: themes keep all of Customization: %d settings, the lists and your wallpaper picture; one from 1.6.6 and ours leave the rest alone.\n", TH_NF);
}
/* what is yours stays: the lists when the card fails to read one, and a picture that isn't showing when a theme brings its own */
static void sr_theme_safe(void)
{
    static struct user_settings was; was = global_settings; char file[MAX_PATH];
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); int mine = th_n;
    global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = 0;
    for (int i = 0; i < 3; i++) { global_settings.sloppy_accent_color = 0x101010 * (i + 1); global_settings.sloppy_choices = i + 1; th_add_cb(NULL); }
    assert(th_n == mine + 3 && !th_unread);
    static const char *const list[] = { TH_FILE, TH_MORE, TH_17 };
    for (int i = 0; i < 3; i++)
    {
        global_settings.sloppy_accent_color = 0x00ff77;
        th_read = false; fake_unread = list[i]; th_load(); assert(!fake_unread && th_unread && !th_save());
        th_apply(1, false); frame(1500);                     /* read again, and only then saved */
        assert(!th_unread); th_read = false; th_load(); assert(th_n == mine + 4 && th_is_before(&th_list[mine + 3]));
        for (int k = 0; k < 3; k++) assert(th_list[mine + k].v[th_ix("choices")] == k + 1 && th_list[mine + k].v[th_ix("accent")] == 0x101010 * (k + 1));
        th_test_no_before();
        th_read = false; fake_unread = list[i]; th_load(); fake_unread = list[i];     /* twice: not saved at all, and still there */
        th_apply(1, false); frame(1500); fake_unread = NULL; th_read = false; th_load(); assert(th_n >= mine + 3 && th_list[mine + 2].v[th_ix("choices")] == 3); th_test_no_before();
    }
    /* a theme with a picture of its own; then another picture of yours, made and not showing */
    sr_wall(0x1111); global_settings.sloppy_home_wallpaper = WALL_CUSTOM; global_settings.sloppy_accent_color = 0x222222; th_add_cb(NULL); int k = mine + 3; assert(th_n == k + 1 && th_list[k].wall);
    for (int again = 0; again < 2; again++)
    {
        sr_wall(0x7777 + again); uint32_t yours = wall_own_id(0); global_settings.sloppy_home_wallpaper = 0;
        if (again) { global_settings.sloppy_accent_color = 0x101010; global_settings.sloppy_choices = 1; th_on_print = th_print(); }   /* the look is a theme already: the picture alone isn't kept */
        th_apply(k, false); frame(1500); th_wall_name(file, sizeof file, yours);
        assert(wall_own_id(0) == th_list[k].wall && th_n == k + 2 && th_is_before(&th_list[k + 1]) && th_list[k + 1].wall == yours && file_exists(file));
        th_apply(0, false); frame(1500); th_apply(k, false); frame(1500); assert(th_list[k + 1].wall == yours && file_exists(file));   /* others tried after it */
        th_apply(k + 1, false); frame(1500); wall_own[0].id = 0; assert(wall_own_id(0) == yours && !global_settings.sloppy_home_wallpaper);
        th_test_no_before();
    }
    /* your own look, another put on, then the one with a picture: the look kept is still yours, and the picture joins it */
    for (int left = 0; left < 2; left++)
    {
        sr_wall(0x5555 + left); uint32_t yours = wall_own_id(0); global_settings.sloppy_home_wallpaper = 0; global_settings.sloppy_accent_color = 0x345678 + left; global_settings.sloppy_choices = 3; th_on_print = 0;
        if (left) assert(th_wall_keep(yours, WALL_CUSTOM_FILE));               /* a copy no theme names, left on the card */
        th_apply(1, false); frame(1500); assert(th_n == k + 2 && th_is_before(&th_list[k + 1]) && !th_list[k + 1].wall && th_list[k + 1].v[th_ix("accent")] == 0x345678 + left);
        th_apply(k, false); frame(1500); th_read = false; th_load(); th_wall_name(file, sizeof file, yours);
        assert(th_n == k + 2 && th_list[k + 1].v[th_ix("accent")] == 0x345678 + left && th_list[k + 1].v[th_ix("choices")] == 3 && th_list[k + 1].wall == yours && file_exists(file) && wall_own_id(0) == th_list[k].wall);
        th_apply(k + 1, false); frame(1500); wall_own[0].id = 0; assert(wall_own_id(0) == yours && global_settings.sloppy_accent_color == 0x345678 + left && !global_settings.sloppy_home_wallpaper);
        th_test_no_before();
    }
    /* many tried in a row, two of them with a picture, in every order of the first two */
    sr_wall(0x2222); global_settings.sloppy_home_wallpaper = WALL_CUSTOM; global_settings.sloppy_accent_color = 0x232323; th_add_cb(NULL); assert(th_n == k + 2 && th_list[k + 1].wall && th_list[k + 1].wall != th_list[k].wall);
    { const int row[][6] = { { 1, k, 0, k + 1, k, 2 }, { k, 1, k + 1, 0, 2, k }, { 0, 1, 2, k + 1, mine, k }, { mine, k, 1, k + 1, 0, mine + 1 } };
      for (int r = 0; r < 4; r++)
      {
        sr_wall(0x6666 + r); uint32_t yours = wall_own_id(0); global_settings.sloppy_home_wallpaper = 0; global_settings.sloppy_accent_color = 0x456789 + r; global_settings.sloppy_choices = 3; mu_load(); mu_hidden[6] = !mu_hidden[6]; mu_save(); bool hid = mu_hidden[6]; th_on_print = 0;
        for (int i = 0; i < 6; i++) { th_apply(row[r][i], false); frame(1500); if (i == 3) { th_read = false; th_load(); } }
        th_wall_name(file, sizeof file, yours); struct th_theme *t = &th_list[k + 2];
        if (th_n != k + 3 || t->v[th_ix("accent")] != 0x456789 + r || t->wall != yours || !file_exists(file)) { fprintf(stderr, "row %d: %d themes, accent %x, wall %x of %x\n", r, th_n - k, (unsigned)t->v[th_ix("accent")], (unsigned)t->wall, (unsigned)yours); assert(0); }
        th_apply(k + 2, false); frame(1500); wall_own[0].id = 0; assert(wall_own_id(0) == yours && global_settings.sloppy_accent_color == 0x456789 + r && mu_hidden[6] == hid);
        th_test_no_before();
      } }
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); remove(WALL_CUSTOM_FILE); wall_own_changed(0); th_read = false; global_settings = was; sl_corners_apply(); appearance_reload((void *)2); frame(700);
    printf("PASS: themes: one failed read of the card loses none of yours, and a theme's picture never takes yours without a copy.\n");
}
/* SLOPPY_SET_THEMES=<folder>: the Themes page with two of your own, each with its picture, and what you had before */
static void sr_themes_shots(const char *dir)
{
    char f[MAX_PATH]; static const struct { int colors, text, lang; } look[] = { { 0, 0, 0 }, { 1, 3, 4 }, { 0, 3, 12 }, { 3, 0, 0 } };
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); global_settings.sloppy_home_style = 1;
    global_settings.sloppy_home_wallpaper = WALL_CUSTOM; sr_wall(0x9a2c); th_add_cb(NULL); global_settings.sloppy_home_style = 2; sr_wall(0x2b4f); th_add_cb(NULL);
    global_settings.sloppy_home_style = 0; sr_wall(0x4c69); th_apply(5, false); frame(1500); assert(th_n == 8 && th_is_before(&th_list[7]));
    for (int i = 0; i < 4; i++)
    {
        au_apply(look[i].colors, look[i].text, look[i].lang); sr_home(); themes_page(); frame(900);
        for (int part = 0; part < 2; part++) { if (part) { lv_obj_scroll_to_y(lv_obj_get_parent(th_grid), 2000, LV_ANIM_OFF); frame(300); } snprintf(f, sizeof f, "%s/themes-%d-%d.ppm", dir, i, part); shot(f); }
        sr_home();
    }
}
static void sr_tests(void)
{
    if (getenv("SLOPPY_SET_THEMES")) { sr_themes_shots(getenv("SLOPPY_SET_THEMES")); return; }
    struct user_settings kept = global_settings;
    sr_theme_tests();
    sr_theme_safe();
    sr_bar_tests();
    global_settings.sloppy_notifications = 0;
    static const int langs[] = { 0, 4, 12 };
    for (int l = 0; l < 3; l++)
    {
        au_apply(2, 0, langs[l]); sr_home();
        int bad = 0;
        for (int i = 0; i < (int)ARRAYLEN(sq_settings); i++)
        {   /* each choice search knows is on the page it opens, by the very name it is found under */
            const struct sq_setting *st = &sq_settings[i];
            if (st->code == ACT_CLASSIC || !strcmp(st->name, "Happy Holiday mode")) continue;
            /* the transfer page needs a network; the cable's and the lights' choices need the player's own hardware */
            if (st->code == 0x20026 || !strcmp(st->name, "What the cable does") || !strcmp(st->name, "LED indicator") || !strcmp(st->name, "Charging light")) continue;
            sr_open(st->code);
            if (npages < 2) { printf("search: \"%s\" opened nothing\n", st->name); bad++; }
            else if (!st->page && !sq_point_at(st->name)) { printf("search: \"%s\" is not on %s\n", st->name, st->where); bad++; }
            frame(1600); sr_home();
        }
        if (bad) printf("language %d: %d missing\n", langs[l], bad);
        assert(!bad);
    }
    printf("PASS: Settings search: every choice is on the page it opens and is pointed at, in English, Hebrew and Russian.\n");
    au_apply(2, 0, 0); sr_home();
    {   /* every name search knew in 1.6.6, as each language wrote it, still finds something, and a renamed one what it is now */
        static const char *const old[] = {
            "Bluetooth", "Wi-Fi", "Scrobbling", "Bring back lost plays", "Send to Last.fm", "Software update", "Music servers",
            "Receive with LocalSend", "Transfer music", "Crossfade", "Equalizer", "Play through albums", "Volume", "Volume button step",
            "Power-on volume", "Gain", "Line out", "Sound through USB-C", "Untouched", "Tone", "Tone tuning", "ReplayGain", "Playback speed",
            "Crossfeed", "Mono", "DAC filter", "Sound effects", "Themes", "Add-ons", "Colours", "Corners", "Rounded corners", "Accent color",
            "Home layout", "Settings icon", "Settings layout", "Big icons", "Quality badges", "Show artist", "Home wallpaper", "Happy Holiday mode",
            "Lock wallpaper", "Lock screen player", "Now Playing style", "Status bar", "Show the album", "Swipe left for Now Playing", "Loved songs",
            "Cover Flow", "USB mode screen", "Power menu", "Lock screen", "Screensaver", "About", "Start picture", "Turn-off screen", "Language",
            "Text size", "Keyboards", "Swipe typing", "Phone keypad (T9)", "Lyrics color", "Lyrics size", "Screen sleep", "Brightness", "Buttons",
            "Headset controls", "Double tap to wake", "Keys work with the screen off", "Upside down", "Notification Center", "Compact",
            "Notifications", "Clock", "Clock position", "Time zone", "Set the time", "Auto power off", "Battery", "Car mode", "Battery history",
            "USB", "Library", "Update database", "Lyrics and covers", "Spotify playlists", "Open Classic Rockbox", "Dual boot screen",
            "Reset all settings", "Erase GabagoolOS data" };
        for (int lang = 0; lang <= SL_LANG_LAST; lang++)
        {
            global_settings.sloppy_language = lang;
            for (int i = 0; i < (int)ARRAYLEN(old); i++)
            {
                char f[128], *w[12], *save; int nw = 0, hits = 0; const char *now = old[i];
                for (int k = 0; k < (int)ARRAYLEN(sq_was); k++) if (!strcmp(sq_was[k].was, old[i])) now = sq_was[k].name;
                sl_q_fold(sl_tr(old[i]), f, sizeof f);
                for (char *t = strtok_r(f, " ", &save); t && nw < 12; t = strtok_r(NULL, " ", &save)) w[nw++] = t;
                for (int k = 0; k < (int)ARRAYLEN(sq_settings); k++) hits += !strcmp(sq_settings[k].name, now) && sq_setting_hit(&sq_settings[k], w, nw);
                if (!nw || !hits) { fprintf(stderr, "language %d: \"%s\" (%s) no longer finds \"%s\"\n", lang, old[i], sl_tr(old[i]), now); assert(0); }
            }
        }
        global_settings.sloppy_language = 0; appearance_reload((void *)2); frame(700); sr_home();
        printf("PASS: Settings search: every name from 1.6.6 finds its choice, in 14 languages.\n");
    }
    {   /* a choice that builds the pages again comes back to its own page, where it was */
        static const struct { void (*page)(void); const char *title; } back[] = { { theme_page, "Colors and corners" }, { home_style_page, "Home" }, { lang_time_page, "Language and time" } };
        for (int i = 0; i < 3; i++)
        {
            system_page(); frame(300); back[i].page(); frame(400);
            lv_obj_scroll_to_y(lv_obj_get_child(pages[npages - 1], 1), 200, LV_ANIM_OFF); frame(100);
            int y = lv_obj_get_scroll_y(lv_obj_get_child(pages[npages - 1], 1));
            appearance_changed_on(back[i].page, i == 2); for (int k = 0; k < 10; k++) frame(100);
            assert(npages == (i == 2 ? 3 : 4) && find_label(pages[npages - 1], back[i].title));
            assert(lv_obj_get_scroll_y(lv_obj_get_child(pages[npages - 1], 1)) == y);
            sr_home();
        }
        printf("PASS: Customization: a pick comes back to its own page, at the same place.\n");
    }
    {   /* Control Center from anywhere on Home: on, saved when flipped, held while the pull refreshes */
        for (int refresh = 0; refresh < 2; refresh++)
        {
            global_settings.sloppy_home_pull = 1; global_settings.sloppy_pull_refresh = refresh; shortcuts_page(); frame(400);
            lv_obj_t *r = lv_obj_get_parent(find_label(pages[npages - 1], "Open from anywhere on Home")), *sw = lv_obj_get_child(r, 2); int saves = settings_save_calls;
            assert(lv_obj_check_type(sw, &lv_switch_class) && lv_obj_has_state(sw, LV_STATE_CHECKED) && lv_obj_has_state(sw, LV_STATE_DISABLED) == refresh);
            assert(!strncmp(lv_label_get_text(lv_obj_get_child(r, 1)), refresh ? "Not used" : "At the top", 8));
            lv_obj_send_event(r, LV_EVENT_CLICKED, NULL); frame(300);
            assert(global_settings.sloppy_home_pull == refresh && (settings_save_calls > saves) == !refresh); sr_home();
        }
        global_settings.sloppy_pull_refresh = 0; int style = global_settings.sloppy_home_style;
        for (int k = 0; k < 6; k++)      /* the three homes: from the middle only when it is on, from the top edge always */
        {
            bool on = !(k & 1); global_settings.sloppy_home_style = k / 2; global_settings.sloppy_home_pull = on; appearance_reload((void *)2); frame(700); sr_home(); for (int i = 0; i < 20; i++) frame(100);
            ccx_drag(240, 300, 620); if (qp_open != on) { fprintf(stderr, "home %d, switch %d: open %d\n", k / 2, on, qp_open); assert(0); }
            if (qp_open) { qp_close(); ccx_closed(); } for (int i = 0; i < 20; i++) frame(60);
            assert(npages == 1 && lv_obj_get_scroll_y(ptr.body) == 0); ccx_drag(240, 10, 330); assert(qp_open); qp_close(); ccx_closed();
        }
        global_settings.sloppy_home_style = style; appearance_reload((void *)2); frame(700); sr_home();
        global_settings.sloppy_home_pull = 1;
        printf("PASS: Control Center from anywhere on Home can be turned off, and is held while the pull refreshes.\n");
    }
    {   /* Untouched holds the pages built while it is on, and lets go after */
        int u = global_settings.sloppy_untouched;
        snd_untouched(1); rg_page(); frame(400);
        lv_obj_t *l = find_label(pages[npages - 1], "Prevent clipping"); assert(l);
        bool held = false; for (lv_obj_t *o = l; o && o != pages[npages - 1]; o = lv_obj_get_parent(o)) held |= lv_obj_get_style_opa(o, 0) < LV_OPA_COVER || lv_obj_has_state(o, LV_STATE_DISABLED);
        assert(held); sr_home(); snd_untouched(u);
        printf("PASS: Untouched holds ReplayGain's page.\n");
    }
    global_settings = kept; appearance_reload((void *)2); frame(700); sr_home();   /* for the tests after this one */
}
static void sr_shots(const char *dir)
{
    char p[600], lk[16]; snprintf(p, sizeof p, "mkdir -p '%s'", dir); system(p);
    const char *want = getenv("SLOPPY_SET_LOOK") ? getenv("SLOPPY_SET_LOOK") : "dark-0-0", *only = getenv("SLOPPY_AUDIT_ONLY");
    for (const char *w = want; w && *w; w = strchr(w, ',') ? strchr(w, ',') + 1 : NULL)
    {
        int ts = 0, lang = 0;
        if (sscanf(w, "%15[a-z]-%d-%d", lk, &ts, &lang) < 1) continue;
        global_settings.sloppy_settings_tiles = !strcmp(lk, "tiles"); global_settings.sloppy_corner_shape = strcmp(lk, "round") ? 0 : 2;
        global_settings.sloppy_choices = !strcmp(lk, "list") ? 1 : !strcmp(lk, "line") ? 2 : !strcmp(lk, "pills") ? 3 : getenv("SLOPPY_SET_CHOICES") ? atoi(getenv("SLOPPY_SET_CHOICES")) : 0;
        au_apply(!strcmp(lk, "light") ? 3 : !strcmp(lk, "zule") ? 6 : 2, ts, lang);
        global_settings.sloppy_notifications = 0; global_settings.sloppy_settings_tiles = !strcmp(lk, "tiles");
        sr_home();
        for (int i = 0; i < (int)ARRAYLEN(sr_pages); i++)
        {
            if (only && !strstr(only, sr_pages[i].name)) continue;
            sr_open(sr_pages[i].code); au_settle();
            lv_obj_t *b = lv_obj_get_child(pages[npages - 1], 1);
            for (int k = 0; k < 6; k++)
            {
                snprintf(p, sizeof p, "%s/%s-%d-%d-%02d-%s-%d.ppm", dir, lk, ts, lang, i, sr_pages[i].name, k); shot_now(p);
                int left = lv_obj_get_scroll_bottom(b);
                if (left <= 4) break;
                lv_obj_scroll_by(b, 0, -LV_MIN(left, 560), LV_ANIM_OFF); frame(300);
            }
            sr_home();
        }
    }
}
