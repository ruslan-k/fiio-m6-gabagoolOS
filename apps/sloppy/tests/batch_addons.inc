/* The Add-ons pages against a store made for this run: packs by tools/make-addon.py, our list signed with
 * the run's own key, everything through the real installer. SLOPPY_ADDON_TESTS=1, SLOPPY_ADDON_SHOTS=<dir>. */
static char ao_web[512];
static volatile bool ao_slow;             /* the other source keeps its answer to itself */
static int ao_req_fake(struct sl_net_req *r) {
    char p[900]; assert(r->public_only && !strncmp(r->url, "https://", 8)); while (ao_slow && strstr(r->url, "a.example")) usleep(1000);
    snprintf(p, sizeof p, "%s/%s", ao_web, strrchr(r->url, '/') + 1); FILE *f = fopen(p, "rb"); if (!f) return 404;
    static char b[4096]; for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0; ) if (!r->sink(r->ctx, b, n)) { fclose(f); return -1; }
    fclose(f); return 200;
}
static void ao_store_make(void) {
    static bool made; extern const unsigned char *sl_addon_test_key; const char *make = "tools/make-addon.py"; char rep[400] = __FILE__, *cut = strstr(rep, "apps/sloppy"); if (cut) *cut = '\0'; else rep[0] = '\0';
    ot_keys(); sl_addon_test_key = ot_pub; sl_net_req_fake = ao_req_fake; snprintf(ao_web, sizeof ao_web, "%s-web", sim_root_dir); wf_st.connected = true; if (made) return; made = true;
    ot_sh("rm -rf '%s' && mkdir -p '%s'", ao_web, ao_web);
    static const struct { const char *id, *type, *name, *author, *about, *files; } p[] = {
        { "smallgaps.dusk", "theme", "Dusk", "Small Gaps", "Deep blue tiles with a low sun behind them.", "printf 'Dusk\\tcolours=0,navy=1,home=1,accent=3183285,homewall=9,lockwall=9,shape=1,panel=0,powermenu=0,npswipe=0,saver=1,appsfolder=1,star=1,nolock=1,offscreen=0,startpic=x.jpg,offpic=x.jpg,shortcuts=1.\\n' > theme.txt; echo jpg > wallpaper.jpg" },
        { "smallgaps.paper", "theme", "Paper", "Small Gaps", "Black on white, square corners.", "printf 'Paper\\tcolours=1,home=0,accent=1118481,homewall=0,lockwall=0,shape=0\\n' > theme.txt" },
        { "someone.night-trains", "wallpapers", "Night trains", "Someone", "Six stations after the last train, photographed on film.", "for i in 1 2 3 4 5 6; do echo $i > night-$i.jpg; done; echo p > preview.jpg" },
        { "someone.cassettes", "wallpapers", "Cassettes", "Someone", "Tape labels up close.", "for i in 1 2 3; do echo c$i > tape-$i.jpg; done; echo q > preview.jpg" },
        { "someone.vacuum-tubes", "start-pictures", "Vacuum tubes", "Someone", "Two warm ones to start with.", "echo a > tube-1.jpg; echo b > tube-2.jpg" } };
    for (int k = 0; k < (int)ARRAYLEN(p); k++)
        ot_sh("cd '%s' && mkdir %s && cd %s && %s && printf '{\"id\":\"%s\",\"type\":\"%s\",\"name\":\"%s\",\"author\":\"%s\",\"version\":\"1.0\",\"about\":\"%s\"}' > addon.json && cd .. && PYTHONDONTWRITEBYTECODE=1 python3 '%s%s' %s | tail -1 >> lines && cp %s/preview.jpg %s.jpg 2>/dev/null || true",
              ao_web, p[k].id, p[k].id, p[k].files, p[k].id, p[k].type, p[k].name, p[k].author, p[k].about, rep, make, p[k].id, p[k].id, p[k].id);
    ot_sh("cd '%s' && python3 -c \"import json,hashlib,os\nl=[json.loads(x) for x in open('lines')]\nfor a in l:\n  f=a['id']+'.jpg'\n  if os.path.exists(f): a['preview']=f; a['preview_sha256']=hashlib.sha256(open(f,'rb').read()).hexdigest()\nopen('index.json','w').write(json.dumps({'addons':l}))\"", ao_web);
    char f[600]; static char b[65536]; unsigned char sig[64]; snprintf(f, sizeof f, "%s/index.json", ao_web); FILE *i = fopen(f, "rb"); assert(i); size_t n = fread(b, 1, sizeof b, i); fclose(i);
    ot_sign(b, n, sig); strlcat(f, ".sig", sizeof f); i = fopen(f, "wb"); assert(i && fwrite(sig, 1, 64, i) == 64); fclose(i);
}
static void ao_wait(void) { for (int i = 0; i < 4000; i++) { usleep(5000); frame(110); struct sl_addon_status s; sl_addon_status(&s); if (!s.busy && !ao.st.busy && !ao.want && !ao.pic_want && !ao.pic_due && !ao.pic_fit && i > 8) return; } struct sl_addon_status s; sl_addon_status(&s); printf("stuck: busy %d job %d why %d seq %u; page busy %d seq %u want %d pic_want %d due %d fit %d timer %p\n", s.busy, s.job, s.why, s.seq, ao.st.busy, ao.seq, ao.want, ao.pic_want, ao.pic_due, ao.pic_fit, (void *)ao.timer); assert(!"the add-on thread never finished"); }
static void ao_tap(const char *s) { char up[128]; lv_obj_t *l = find_label(pages[npages - 1], sl_tr(s)); if (!l) l = find_label(pages[npages - 1], set_caps(sl_tr(s), up, sizeof up)); if (!l) printf("no \"%s\"\n", s); assert(l); while (!lv_obj_has_flag(l, LV_OBJ_FLAG_CLICKABLE)) l = lv_obj_get_parent(l); lv_obj_send_event(l, LV_EVENT_CLICKED, NULL); frame(400); ao_wait(); }
static void ao_sheet(const char *s) { lv_obj_t *l = find_label(acts, sl_tr(s)); assert(acts_open_now && l); while (!lv_obj_has_flag(l, LV_OBJ_FLAG_CLICKABLE)) l = lv_obj_get_parent(l); lv_obj_send_event(l, LV_EVENT_CLICKED, NULL); frame(400); ao_wait(); }
static bool ao_sees(const char *s) { char up[128]; return find_label(pages[npages - 1], sl_tr(s)) || find_label(pages[npages - 1], set_caps(sl_tr(s), up, sizeof up)); }   /* a heading is in capitals */
static void ao_dump(lv_obj_t *o) { if (lv_obj_check_type(o, &lv_label_class)) printf("  [%s]\n", lv_label_get_text(o)); for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) ao_dump(lv_obj_get_child(o, i)); }
static void ao_back(void) { page_pop(); frame(500); frame(500); }
static void addon_tests(void) {
    int look[TH_NF]; for (int k = 0; k < TH_NF; k++) look[k] = th_get(k); char keep[4096]; int kn = 0, fd = open(MT_FILE, O_RDONLY); if (fd >= 0) { kn = (int)read(fd, keep, sizeof keep); close(fd); }
    static const char *const in[] = { "10.0.0.1", "127.0.0.1", "192.168.1.1", "172.16.0.1", "172.31.255.255", "169.254.1.1", "100.64.0.1", "0.0.0.0", "224.0.0.1", "255.255.255.255", "::1", "::", "fe80::1", "fd00::1", "::ffff:10.0.0.1", "::ffff:8.8.8.8", "64:ff9b::a00:1", "2002:c0a8:0101::1", "2001::1", "ff02::1", "198.18.0.1", "x" };
    static const char *const out[] = { "8.8.8.8", "172.32.0.1", "172.15.0.1", "100.128.0.1", "192.167.1.1", "2606:4700::1111", "2a00:1450::1", "64:ff9b::808:808", "1.1.1.1" };
    for (int k = 0; k < (int)ARRAYLEN(in); k++) assert(!sl_net_ip_public(in[k])); for (int k = 0; k < (int)ARRAYLEN(out); k++) assert(sl_net_ip_public(out[k]));
    sl_net_req_fake = NULL; struct sl_net_req r; memset(&r, 0, sizeof r); r.method = "GET"; r.url = "http://127.0.0.1:1/x"; r.timeout_ms = 1000; r.public_only = true; assert(sl_net_http_req(&r) == -1 && strstr(r.why, "secure"));
    ao_store_make(); ot_sh("rm -rf '%s/.rockbox/gabagool/addons' '%s/" PIC_SHARED "'", sim_root_dir, sim_root_dir); sl_addon_boot(); spd_home(1, 0); int src0 = global_settings.sloppy_addon_sources; global_settings.sloppy_addon_sources = 0;
    action(ACT_ADDONS); frame(500); assert(npages == 2 && ao.main && ao_sees("Store") && !ao_sees("Other sources"));
    /* a wallpaper pack: listed, looked at, installed, its picture offered as a wallpaper */
    ao_tap("Wallpapers"); assert(npages == 3 && ao_sees("Night trains") && ao_sees("Cassettes") && !ao_sees("Dusk"));
    ao_tap("Night trains"); assert(npages == 4 && ao.from == AO_STORE && ao.pic_got && ao.px && ao_sees("Install")); ao_tap("Install");
    assert(ao.from == AO_HAVE && ao.pics == 6 && ao.px && ao_sees("Set as wallpaper")); lv_obj_t *s = lv_obj_get_child(ao.one_box, 0); assert(lv_obj_get_child_count(s) == 2);
    lv_obj_send_event(lv_obj_get_child(s, 1), LV_EVENT_CLICKED, NULL); ao_wait(); assert(ao.pic == 1 && strstr(test_wall_in, "night-2.jpg")); ao_tap("Set as wallpaper"); assert(acts_open_now && strstr(wall_set_path, "/.rockbox/gabagool/addons/someone.night-trains/night-2.jpg")); acts_close(); frame(500);
    ao_back(); assert(npages == 3 && ao_sees("Night trains")); ao_back();
    /* a theme: on the Themes page, worn with its wallpaper, deleted only from here */
    ao_tap("Themes"); ao_tap("Dusk"); ao_tap("Install"); assert(ao_sees("Use this theme")); th_load(); int k = 0; while (k < th_n && strcmp(th_list[k].addon, "smallgaps.dusk")) k++; assert(k == 5 && th_nadd == 1 && !strcmp(th_list[k].name, "Dusk")); for (int i = TH_BASE_NF; i < TH_NF; i++) assert(th_list[k].v[i] == (th_one[i] < 0 ? TH_ASIS : th_one[i])); assert(!th_list[k].list[0][0] && !th_list[k].wall && !th_list[k].sooner); for (int i = 0; i < TH_NW; i++) assert(!th_list[k].named[i]);   /* it asks for all of those: they stay as you have them */
    ao_tap("Use this theme"); nsw_settle(); nsw_settle(); assert(strstr(test_wall_in, "wallpaper.jpg") && th_get(0) == 0 && global_settings.sloppy_corner_shape == 1 && global_settings.sloppy_home_wallpaper == WALL_CUSTOM && th_now() == 5);
    int own = th_n; assert(th_save()); th_read = false; th_load(); assert(th_n == own && th_nadd == 1);
    if (th_is_before(&th_list[th_n - 1])) { struct th_theme had = th_list[th_n - 1]; assert(th_on_print && th_on_print == th_print()); th_on = th_list[0]; th_keep(false); assert(th_n == own && !memcmp(&had, &th_list[th_n - 1], sizeof had)); th_test_no_before(); }   /* its picture, made since, is no change of yours */
    /* a start picture goes to your picture folder, and its page opens on it */
    while (npages > 1) ao_back(); action(ACT_ADDONS); frame(500); ao_tap("Start pictures"); ao_tap("Vacuum tubes"); ao_tap("Install"); const char *br = bootlogo_root; bootlogo_root = FAKE_CARD; mkdir(I_PICS); i_put(I_PICS "/another.png", 3000); i_put(I_PICS "/tube-1.jpg", 3000);   /* folders are listed from the make-believe card */
    ao_tap("Use as start picture"); assert(blp.page && blp.n >= 1 && blp.at > 0 && !strcmp(blp.names[blp.at - 1], "tube-1.jpg")); ot_sh("cmp '%s/" PIC_SHARED "/tube-1.jpg' '%s/someone.vacuum-tubes/tube-1.jpg'", sim_root_dir, ao_web); ao_back(); assert(blg.page == pages[npages - 1]); ao_back(); bootlogo_root = br; remove(I_PICS "/another.png"); remove(I_PICS "/tube-1.jpg"); rmdir(I_PICS);
    /* what is installed, and taken off again */
    ao_back(); ao_back(); ao_tap("Installed"); assert(ao_sees("Dusk") && ao_sees("Night trains") && ao_sees("Vacuum tubes"));
    ao_tap("Dusk"); ao_tap("Remove this add-on"); ao_sheet("Keep it"); assert(ao_sees("Use this theme")); ao_tap("Remove this add-on"); ao_sheet("Remove"); assert(!ao_sees("Dusk") && ao_sees("Night trains")); th_load(); assert(!th_nadd);
    ao_back();
    /* other sources: asked about once, an address kept, a warning at each install */
    ao_tap("Sources"); lv_obj_send_event(pages[npages - 1], LV_EVENT_SIZE_CHANGED, NULL); ao_src_switch(1); frame(400); ao_sheet("Not now"); assert(!global_settings.sloppy_addon_sources); ao_src_switch(1); frame(400); ao_sheet("Allow"); assert(global_settings.sloppy_addon_sources && ao_sees("Add a source"));
    static const char *const no[] = { "http://a.example/x", "a.example/x y", "nothing", "https://u:p@a.example/" };
    ao_tap("Add a source"); for (int j = 0; j < (int)ARRAYLEN(no); j++) { lv_textarea_set_text(ao.url_ta, no[j]); ao_url_go_cb(NULL); frame(100); assert(ao.url_ta && !ao.nsrc); }
    lv_textarea_set_text(ao.url_ta, "a.example/addons"); ao_url_go_cb(NULL); frame(500); frame(500); assert(!ao.url_ta && ao.nsrc == 1); ao.nsrc = 0; ao_src_load(); assert(ao.nsrc == 1 && !strcmp(ao.src_url[0], "https://a.example/addons"));
    ao_back(); assert(ao_sees("Other sources") && ao_sees("a.example")); ao_tap("a.example"); assert(ao_sees("Dusk") && ao_sees("Cassettes")); ao_tap("Cassettes"); ao_tap("Install"); ao_sheet("Not now"); assert(ao.from == AO_STORE); ao_tap("Install"); ao_sheet("Install"); assert(ao.from == AO_HAVE);
    /* a source that answers late, its page long gone: its list never stands under our name, where nothing asks */
    while (npages > 2) ao_back(); assert(!ao_ours()); sl_store_close(); ao_slow = true; ao_list_page(ao.src_url[0], AO_KIND_NONE); frame(500); assert(!sl_store_count()); ao_back(); ao_list_page(SL_STORE_URL, SL_ADDON_THEME); frame(500); assert(ao.want && !ao_sees("Dusk")); ao_back(); assert(!ao.want); ao_slow = false;
    for (struct sl_addon_status st = { .busy = true }; st.busy; sl_addon_status(&st)) { usleep(2000); frame(110); } assert(sl_store_count() > 0 && !ao_ours());
    ao_tap("Themes"); assert(ao_sees("Dusk") && ao_ours()); ao_back(); ao_tap("a.example"); assert(ao_sees("Dusk") && !ao_ours());
    /* the search leads here, and to nobody else's page */
    while (npages > 1) ao_back(); settings_search_page(); for (int i = 0; i < 12; i++) frame(40); frame(300); for (const char *c = "ADDONS"; *c; c++) sq_add((char[]){ *c, 0 }); frame(300);
    { lv_obj_t *hit = find_label(sq_body, "Add-ons"); assert(hit); lv_obj_send_event(lv_obj_get_parent(hit), LV_EVENT_CLICKED, NULL); frame(500); assert(ao.main && pages[npages - 1] == ao.main); }
    /* a build that doesn't know our store's key shows no store, and says how to add one without it */
    while (npages > 1) ao_back(); { extern const unsigned char *sl_addon_test_key; const unsigned char *k = sl_addon_test_key; int src = global_settings.sloppy_addon_sources; sl_addon_test_key = NULL; global_settings.sloppy_addon_sources = 0; action(ACT_ADDONS); frame(500);
      assert(!ao_sees("Themes") && !ao_sees("Store") && ao_sees("Sources") && ao_sees("To add one, copy its .gbaddon file to the top of the card, or turn on other sources."));
      ao_back(); sl_addon_test_key = k; global_settings.sloppy_addon_sources = src; action(ACT_ADDONS); frame(500); assert(ao_sees("Themes")); ao_tap("Sources"); }
    /* our own list without our signature is not opened */
    while (npages > 2) ao_back(); ot_sh("cd '%s' && mv index.json.sig s && printf x > index.json.sig", ao_web); sl_store_close(); ao_tap("Themes"); assert(ao_sees("This list isn't signed by GabagoolOS, so it wasn't opened") && !ao_sees("Dusk")); ot_sh("cd '%s' && mv s index.json.sig", ao_web); ao_tap("Try again"); assert(ao_sees("Dusk"));
    /* a pack copied to the card by hand */
    ot_sh("cp '%s/smallgaps.paper.gbaddon' '%s/' && echo no > '%s/broken.gbaddon'", ao_web, sim_root_dir, sim_root_dir); while (npages > 1) ao_back(); frame(500); assert(!ao.timer && !sl_store_count()); action(ACT_ADDONS); frame(500); assert(ao_sees("On the card") && ao_sees("Paper") && ao_sees("broken.gbaddon"));
    ao_tap("broken.gbaddon"); assert(npages == 2); ao_tap("Paper"); ao_tap("Install"); ao_sheet("Install"); assert(ao.from == AO_HAVE); ot_sh("test -f '%s/smallgaps.paper.gbaddon' && rm '%s/smallgaps.paper.gbaddon' '%s/broken.gbaddon'", sim_root_dir, sim_root_dir, sim_root_dir);
    /* USB mode in the middle of one, and the pages closed while the store answers */
    while (npages > 2) ao_back(); ao_tap("Themes"); int at = -1; struct sl_addon a; for (int j = 0; sl_store_item(j, &a); j++) if (!strcmp(a.id, "smallgaps.dusk")) at = j; assert(at >= 0 && sl_store_get(at)); sl_addon_hold(true); assert(!sl_store_get(at)); sl_addon_hold(false);
    ao.url[0] = '\0'; ao_back(); lv_obj_t *l = find_label(pages[1], sl_tr("Themes")); while (!lv_obj_has_flag(l, LV_OBJ_FLAG_CLICKABLE)) l = lv_obj_get_parent(l); lv_obj_send_event(l, LV_EVENT_CLICKED, NULL); while (npages > 1) page_pop(); frame(500); frame(500); usleep(200000); assert(!ao.main && !sl_store_count());
    static struct sl_addon all[SL_ADDON_MAX]; int n = sl_addon_list(all, SL_ADDON_MAX); for (int j = 0; j < n; j++) { while (!sl_addon_remove(all[j].id)) usleep(1000); struct sl_addon_status st; do { usleep(500); sl_addon_status(&st); } while (st.busy); } assert(sl_addon_list(all, SL_ADDON_MAX) == 0);
    remove(AO_SRC_FILE); th_addons_changed(); global_settings.sloppy_addon_sources = src0; for (k = 0; k < TH_NF; k++) th_set(k, look[k]); sl_text_step = global_settings.sloppy_text_size; sl_corners_apply();
    fd = open(MT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (kn > 0) assert(write(fd, keep, kn) == kn); close(fd); if (kn <= 0) remove(MT_FILE); wall_own_changed(0); spd_home(1, 0); sl_net_req_fake = NULL;
    puts("PASS: add-ons install from our signed store, another source and the card, show up where they belong, and leave when told to.");
}
static void addon_shots(const char *dir) {
    static const struct { const char *n; int th, shape, step, lang; } v[] = { { "dark", 0, 2, 0, 0 }, { "light", 1, 1, 0, 0 }, { "zule", 3, 2, 0, 0 }, { "big", 0, 2, 3, 2 }, { "hebrew", 0, 2, 0, 4 } };
    ao_store_make(); global_settings.sloppy_addon_sources = 1; int fd = open(AO_SRC_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666); assert(write(fd, "https://addons.example.com/r1\n", 30) == 30); close(fd);
    for (int k = 0; k < (int)ARRAYLEN(v); k++) {
        global_settings.sloppy_theme = v[k].th; global_settings.sloppy_corner_shape = v[k].shape; global_settings.sloppy_text_size = sl_text_step = v[k].step; global_settings.sloppy_language = v[k].lang; spd_home(1, 7);
        action(ACT_ADDONS); frame(500); corner_shot(dir, k, v[k].n); ao_tap("Wallpapers"); corner_shot(dir, k, "list"); ao_tap("Night trains"); corner_shot(dir, k, "one");
        if (ao_sees("Install")) { ao_tap("Install"); frame(3000); } corner_shot(dir, k, "have"); ao_back(); ao_back(); ao_tap("Themes"); ao_tap("Dusk"); if (ao_sees("Install")) { ao_tap("Install"); frame(3000); } corner_shot(dir, k, "theme"); ao_back(); ao_back();
        ao_tap("Sources"); corner_shot(dir, k, "sources"); ao_src_switch(1); frame(600); corner_shot(dir, k, "ask"); acts_close(); frame(500); while (npages > 1) ao_back();
        { extern const unsigned char *sl_addon_test_key; const unsigned char *key = sl_addon_test_key; sl_addon_test_key = NULL; global_settings.sloppy_addon_sources = 0; action(ACT_ADDONS); frame(500); corner_shot(dir, k, "closed"); ao_back(); sl_addon_test_key = key; global_settings.sloppy_addon_sources = 1; }
    }
}
