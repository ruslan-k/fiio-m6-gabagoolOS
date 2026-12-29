/* An add-on's app on its page (a build with APPS=1): run after the store's tests, with their pack maker and helpers. */
static void xt_pack(const char *id, const char *name, const char *may, const char *lua) {
    char d[700], f[800]; snprintf(d, sizeof d, "%s/%s", ao_web, id); ot_sh("rm -rf '%s' && mkdir -p '%s'", d, d);
    snprintf(f, sizeof f, "%s/main.lua", d); FILE *o = fopen(f, "wb"); assert(o); fputs(lua, o); fclose(o);
    snprintf(f, sizeof f, "%s/addon.json", d); o = fopen(f, "wb"); assert(o); fprintf(o, "{\"id\":\"%s\",\"type\":\"app\",\"name\":\"%s\",\"author\":\"Someone\",\"version\":\"1.0\",\"about\":\"Breathe with the circle.\",\"permissions\":[%s]}", id, name, may); fclose(o);
    char rep[400] = __FILE__, *cut = strstr(rep, "apps/sloppy"); if (cut) *cut = '\0'; else rep[0] = '\0';
    ot_sh("cd '%s' && PYTHONDONTWRITEBYTECODE=1 python3 '%stools/make-addon.py' %s >/dev/null && mv %s.gbaddon '%s/'", ao_web, rep, id, id, sim_root_dir);
}
static void xt_open(const char *name, bool install) {   /* from the card, installed, and on its own page */
    while (npages > 1) ao_back(); action(ACT_ADDONS); frame(500);
    ao_tap(name); if (install) { ao_tap("Install"); ao_sheet("Install"); } assert(ao.from == AO_HAVE && ao_sees("Open the app"));
}
static void xt_run(int ms) { for (int i = 0; i < ms / 10; i++) { usleep(4000); frame(10); } }
static bool xt_until(bool (*f)(void)) { for (int i = 0; i < 2000; i++) { usleep(2000); frame(16); if (f()) return true; } return false; }
static bool xt_drawn(void) { return xa.view && xa.view->n > 0; }
static bool xt_note(void) { return xa.note != NULL; }
static bool xt_gone(void) { return !xa.ours && !xa.timer; }
static const char *xt_says(int k) { for (int i = 0; xa.view && i < xa.view->n; i++) if (xa.view->cmd[i].op == SL_DRAW_TEXT && !k--) return xa.view->text + xa.view->cmd[i].text; return ""; }
static const char *xt_word; static bool xt_said(void) { return !strcmp(xt_says(0), xt_word); }
static bool xt_file(const char *id, const char *n) { char p[400]; struct stat st; snprintf(p, sizeof p, "%s" SL_ADDON_DATA "/%s/%s", sim_root_dir, id, n); return !stat(p, &st); }
static const char xt_breathe[] =
    "local w, h = screen.size() local t, held, last = 0, 0, ''\n"
    "function draw()\n  screen.clear(0x07141b)\n  local r = 90 + 55 * math.sin(t / 30)\n"
    "  screen.text(w / 2, 60, last ~= '' and last or 'Breathe', 0xffffff, 'large', 'centre')\n"
    "  screen.circle(w / 2, 330, r + 14, 0x0d3a4a) screen.circle(w / 2, 330, r, 0x3092b5)\n"
    "  screen.text(w / 2, 310, math.cos(t / 30) > 0 and 'in' or 'out', 0xffffff, 'large', 'centre')\n"
    "  screen.frame(40, 560, w - 80, 70, 0x3092b5, 20) screen.text(w / 2, 583, 'Hold anywhere to pause', 0xb8d4de, 'middle', 'centre')\n"
    "  screen.line(40, 660, 40 + (w - 80) * (t % 200) / 200, 660, 0x3092b5, 4)\nend\n"
    "function touch(p, x, y) held = p ~= 'up' if p ~= 'move' then last = p .. ' ' .. x .. ' ' .. y files.write('last', last) redraw() end end\n"
    "function key(k) last = k redraw() end\n"
    "every(33) function tick() if not held or held == 0 then t = t + 1 redraw() end end\n";
static void addon_app_tests(void) {
    ao_store_make(); global_settings.sloppy_addon_sources = 0; ot_sh("rm -rf '%s/.rockbox/gabagool/addons' '%s" SL_ADDON_DATA "' '%s'/*.gbaddon", sim_root_dir, sim_root_dir, sim_root_dir); sl_addon_boot(); spd_home(1, 0);
    xt_pack("someone.breathe", "Breathe", "", xt_breathe); while (npages > 1) ao_back(); action(ACT_ADDONS); frame(500); ao_tap("Breathe");
    assert(ao_sees("It can't reach your music, your files or the internet.") && !ao_sees("What it can do")); ao_back(); xt_open("Breathe", true); ot_sh("rm '%s/someone.breathe.gbaddon'", sim_root_dir);
    ao_tap("Open the app"); assert(xa.page); bool dr = xt_until(xt_drawn); if (!dr) { char why[200]; int st = sl_script_state(why, sizeof why); printf("state %d ours %d want %d note %d: %s\n", st, xa.ours, xa.want, xa.note != NULL, why); ao_dump(xa.page); } assert(dr); assert(xt_file("someone.breathe", ".tries"));
    /* the finger, where it is on the app's own screen; no swipe of the player's */
    int depth = npages; touch_at(100, XA_TOP + 200, true); xt_run(100); touch_at(420, XA_TOP + 210, true); xt_run(100); touch_at(420, XA_TOP + 210, false); xt_word = "up 420 210"; assert(xt_until(xt_said) && npages == depth && xt_file("someone.breathe", "last"));
    assert(xa_key(BUTTON_LEFT, false) && !xa_key(BUTTON_UP, false)); xt_word = "play"; assert(xt_until(xt_said));
    /* under another page it rests; back on top it goes on */
    addons_page(); frame(500); while (npages > 1 && pages[npages - 1] != xa.page && xa.page) ao_back();
    /* USB mode: it ends at once with nothing open, no failure counted, and starts over after */
    if (!xa.page) { ao_tap("Installed"); ao_tap("Breathe"); ao_tap("Open the app"); assert(xt_until(xt_drawn)); }
    xa_hold(); assert(!xa.ours && !xa.view && !xt_file("someone.breathe", ".tries")); xt_word = "Breathe"; assert(xt_until(xt_said));
    ao_back(); assert(!xa.page && xt_until(xt_gone) && !xt_file("someone.breathe", ".tries") && xt_file("someone.breathe", "last"));
    /* one that fails: its words, then off, then on again */
    xt_pack("someone.broken", "Broken", "\"music-control\",\"library\"", "function draw() screen.clear(0) screen.text(1, 1, 'x', 0xffffff) end every(33) function tick() nothing.here = 1 end");
    while (npages > 1) ao_back(); action(ACT_ADDONS); frame(500); ao_tap("Broken"); assert(ao_sees("What it can do") && ao_sees("Read the list of your songs") && !ao_sees("Send you notifications")); ao_back(); xt_open("Broken", true); ot_sh("rm '%s/someone.broken.gbaddon'", sim_root_dir);
    ao_tap("Open the app"); assert(xt_until(xt_note) && ao_sees("This app stopped") && ao_sees("Open it again")); ao_tap("Open it again"); assert(xt_until(xt_note) && ao_sees("This app stopped") && !ao_sees("Open it again"));
    ao_back(); assert(xt_until(xt_gone)); ao_tap("Open the app"); assert(xt_until(xt_note) && ao_sees("This app is off") && !xa.ours); ao_tap("Turn it on"); assert(xt_until(xt_note) && ao_sees("This app stopped")); ao_back(); assert(xt_until(xt_gone));
    /* what it asks the player */
    test_status = AUDIO_STATUS_PLAY; int lib0 = lib_state; lib_state = SL_LIB_READY; int vol = global_status.volume; global_status.volume = volume_from_pct(40); int was = volume_pct();
    xt_pack("someone.asks", "Asks", "\"music-read\",\"music-control\",\"library\",\"notify\"", "local m = music.now() local s = library.song(1) music.volume(100) local v = music.now().volume music.volume(5) local n = notify('hello') local n2 = notify('again')\n"
            "local line = m.title .. '|' .. tostring(m.playing) .. '|' .. library.songs() .. '|' .. (s and s.title or '') .. '|' .. v .. '|' .. tostring(n) .. tostring(n2) function draw() screen.text(0, 0, line, 0xffffff) end");
    xt_open("Asks", true); ot_sh("rm '%s/someone.asks.gbaddon'", sim_root_dir); ao_tap("Open the app"); assert(xt_until(xt_drawn));
    char want[600], tt[260]; snprintf(want, sizeof want, "%s|true|%d|%s|%d|truefalse", track_title(audio_current_track(), tt, sizeof tt), sl_lib.n_tracks, sl_lib.tracks[0].title, was); if (strcmp(xt_says(0), want)) printf("app says \"%s\", not \"%s\"\n", xt_says(0), want); assert(!strcmp(xt_says(0), want) && volume_pct() <= 6);
    global_status.volume = vol; lib_state = lib0; ao_back(); assert(xt_until(xt_gone));
    /* one that never ends, left: the page goes at once, it soon after; the player off with one open */
    xt_pack("someone.loop", "Loop", "", "while true do pcall(function() while true do end end) end"); xt_open("Loop", true); ot_sh("rm '%s/someone.loop.gbaddon'", sim_root_dir); ao_tap("Open the app"); xt_run(300); assert(xa.ours); page_pop(); frame(500); assert(!xa.page && xt_until(xt_gone));
    ao_tap("Remove this add-on"); ao_sheet("Remove"); struct sl_addon a; assert(!sl_addon_get("someone.loop", &a));
    while (npages > 1) ao_back(); ot_sh("rm -rf '%s/.rockbox/gabagool/addons' '%s" SL_ADDON_DATA "'", sim_root_dir, sim_root_dir); test_status = 0; spd_home(1, 0);
    puts("PASS: an add-on's app draws, takes touches and keys, asks only what it may, rests, ends for USB mode, and is off after failing twice.");
}
static void addon_app_shots(const char *dir) {
    static const struct { int th, step, lang; } v[] = { { 0, 0, 0 }, { 1, 0, 0 }, { 3, 0, 0 }, { 0, 3, 2 }, { 0, 0, 4 } };
    ao_store_make(); xt_pack("someone.breathe", "Breathe", "\"music-read\",\"music-control\",\"library\",\"notify\"", xt_breathe);
    for (int k = 0; k < (int)ARRAYLEN(v); k++) {
        global_settings.sloppy_theme = v[k].th; global_settings.sloppy_text_size = sl_text_step = v[k].step; global_settings.sloppy_language = v[k].lang; spd_home(1, 7);
        while (npages > 1) ao_back(); action(ACT_ADDONS); frame(500); ao_tap("Breathe"); corner_shot(dir, k, "page"); if (ao.from != AO_HAVE) { ao_install_cb(NULL); frame(600); corner_shot(dir, k, "ask"); acts_close(); ao_install_now(); frame(400); ao_wait(); frame(3000); }   /* Zule writes its buttons small: by hand */
        ao_use_cb(NULL); xt_until(xt_drawn); xt_run(900); corner_shot(dir, k, "app"); xa_hold(); xa.want = false; xa_words("This app stopped", "main.lua:12: attempt to index a nil value", "Open it again", xa_open_cb); frame(500); corner_shot(dir, k, "stopped");
        xa_words("This app is off", "It stopped twice in a row. Remove it, or give it another try.", "Turn it on", xa_on_cb); frame(500); corner_shot(dir, k, "off"); while (npages > 1) ao_back(); struct sl_addon a; sl_addon_remove("someone.breathe"); do usleep(3000); while (sl_addon_get("someone.breathe", &a)); frame(400);
    }
}
