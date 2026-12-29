/* The start GIFs a release carries: into your picture folder once, never over or in place of the owner's own */
#define SG_CARD FAKE_CARD "/.rockbox/start-gifs"
static void sg_run(void) { sg_start(); for (int k = 0; k < 4000 && sg.timer; k++) frame(40); assert(!sg.timer && !i_exists(I_PICS "/.new-start-gif")); for (int k = 0; k < 8; k++) if (fake_fds[k].open && !strstr(fake_fs[fake_fds[k].file].path, "sloppy.log")) { fprintf(stderr, "open: %s\n", fake_fs[fake_fds[k].file].path); assert(0); } }
static int sg_count(void) { int n = 0; for (int i = 0; i < FAKE_FILES; i++) if (fake_fs[i].used && !fake_fs[i].dir && !strncmp(fake_fs[i].path, I_PICS "/", strlen(I_PICS) + 1)) n++; return n; }
static bool sg_same(const char *name) {
    char a[300], b[300]; snprintf(a, sizeof a, SG_CARD "/%s", name); snprintf(b, sizeof b, I_PICS "/%s", name);
    int x = fake_find(a), y = fake_find(b);
    return x >= 0 && y >= 0 && fake_fs[x].size == fake_fs[y].size && !memcmp(fake_fs[x].data, fake_fs[y].data, fake_fs[x].size);
}
static void sg_clear(void) {
    for (int i = 0; i < FAKE_FILES; i++) if (fake_fs[i].used && !fake_fs[i].dir && (!strncmp(fake_fs[i].path, I_PICS "/", strlen(I_PICS) + 1) || !strncmp(fake_fs[i].path, I_LOGO "/", strlen(I_LOGO) + 1))) { char p[MAX_PATH]; strlcpy(p, fake_fs[i].path, sizeof p); remove(p); }
    remove(SG_LIST); remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP); sim_rmdir(I_PICS); sim_rmdir(I_LOGO); global_settings.sloppy_bootlogo[0] = global_settings.sloppy_start_from[0] = 0;
}
static void sg_carry(const char *name, size_t n, int seed) {
    unsigned char *b = malloc(n); for (size_t i = 0; i < n; i++) b[i] = (unsigned char)(i * 31 + seed + (i >> 9));
    char p[300]; snprintf(p, sizeof p, SG_CARD "/%s", name); fake_put(p, b, n); free(b);
}
static bool sg_source(const char *want) {   /* what the start picture is: this one of the folder's, or (NULL) the built-in */
    char path[MAX_PATH], stamp[MAX_PATH + 64]; bool have = bootlogo_source(path, sizeof path, stamp, sizeof stamp);
    return want ? have && !strcmp(strrchr(path, '/') + 1, want) : !have;
}
static void sg_tests(void) {
    static const char *const nm[13] = { "Deli slicer.gif", "Gabagool record.gif", "Night drive.gif", "Pool ducks.gif", "Sunday gravy.gif", "defaultX1.gif", "defaultX3.gif",
                                        "defaultX4.gif", "defaultX5.gif", "defaultX6.gif", "defaultX8.gif", "defaultX9.gif", "defaultX10.gif" };
    const char *root0 = bootlogo_root, *from0 = sg_from; bool trouble0 = sl_trouble_start; char p[300];
    bootlogo_root = FAKE_CARD; sg_from = SG_CARD; sg_free_fake = 1ll << 30; sl_trouble_start = false;
    mkdir(FAKE_CARD "/.rockbox"); mkdir(SG_CARD); sg_clear();
    for (int i = 0; i < 13; i++) sg_carry(nm[i], i == 3 ? 1285358 : i == 4 ? SG_PIECE : i == 5 ? 1 : 9275 + 7000 * (size_t)i, i);
    fake_put(SG_CARD "/._defaultX1.gif", "mac", 3);
    /* 1: a card without the folder: all there, whole, and the built-in poster is still the start's */
    sg_run();
    assert(sg_count() == 13); for (int i = 0; i < 13; i++) assert(sg_same(nm[i]));
    assert(sg_source(NULL) && !strcmp(set_v_bootlogo(), "Built-in")); i_bootlogo_after_boot(); assert(!i_exists(BOOTLOGO_STAMP));
    remove(SG_LIST); assert(sg_source(NULL)); sg_run(); assert(sg_source(NULL) && sg_count() == 13);   /* the list lost: known by what the release carries */
    pic_from_set((char *)global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from, "", PIC_SHARED, nm[3]); assert(sg_source(nm[3]));   /* chosen: it is */
    remove(I_PICS "/Pool ducks.gif"); assert(sg_source(NULL)); global_settings.sloppy_start_from[0] = 0;   /* and gone: the poster, not another of these */
    /* 3: deleted: not back, at a start or with the next release; a new one in that release comes alone; one that changed there leaves the old copy, still ours */
    sg_run(); assert(!sg_same(nm[3]) && sg_count() == 12);
    sg_carry("New one.gif", 5000, 99); sg_carry(nm[0], 777, 5); sg_run();
    assert(sg_same("New one.gif") && sg_count() == 13 && !i_exists(I_PICS "/Pool ducks.gif") && fake_size(I_PICS "/Deli slicer.gif") == 9275 && sg_source(NULL));
    for (int i = 0; i < 3; i++) sg_run(); assert(sg_count() == 13);
    remove(SG_CARD "/New one.gif"); sg_carry(nm[0], 9275, 0); assert(sg_source(NULL));   /* a release without it: by the list */
    /* 2: the owner's own: a file of the same name stays as it is, and is theirs; theirs is the start's as before */
    sg_clear(); mkdir(I_PICS); mkdir(I_LOGO); fake_put(I_PICS "/Night drive.gif", "mine", 4); fake_put(I_LOGO "/Night drive.gif", "mine", 4); fake_put(I_LOGO "/zz.jpg", "photo", 5);
    assert(sg_source("Night drive.gif")); sg_run();
    assert(fake_equals(I_PICS "/Night drive.gif", "mine") && fake_equals(I_LOGO "/Night drive.gif", "mine") && fake_equals(I_LOGO "/zz.jpg", "photo") && sg_count() == 13 && sg_source("Night drive.gif"));
    strlcpy((char *)global_settings.sloppy_bootlogo, "zz.jpg", sizeof global_settings.sloppy_bootlogo); assert(sg_source("zz.jpg"));
    strlcpy((char *)global_settings.sloppy_bootlogo, "*", sizeof global_settings.sloppy_bootlogo); assert(sg_source(NULL)); global_settings.sloppy_bootlogo[0] = 0;
    remove(I_PICS "/Night drive.gif"); remove(I_LOGO "/Night drive.gif"); sg_run(); assert(!i_exists(I_PICS "/Night drive.gif") && sg_source("zz.jpg"));   /* theirs deleted: ours does not take its place */
    /* the page: a full folder of the owner's own is listed before these, none pushed out */
    for (int i = 0; i < BLP_MAX - 1; i++) { snprintf(p, sizeof p, I_LOGO "/z own %02d.jpg", i); fake_put(p, "photo", 5); }
    blp.off = blp.usb = false; blp.wall = 0; blp_list(); assert(blp.n == BLP_MAX && blp.more); for (int i = 0; i < BLP_MAX; i++) assert(!blp.ours[i] && blp.names[i][0] == 'z');
    remove(I_LOGO "/zz.jpg"); remove(I_LOGO "/z own 05.jpg"); blp_list(); assert(blp.n == BLP_MAX && !strcmp(blp.names[BLP_MAX - 3], "z own 58.jpg") && !strcmp(blp.names[BLP_MAX - 2], "defaultX1.gif") && blp.ours[BLP_MAX - 1]);
    /* from 1.6.6, which put them in Bootlogo: they stay there and are not put in the other as well, its list there or lost */
    sg_clear(); mkdir(I_LOGO); for (int i = 0; i < 13; i++) { char to[300]; snprintf(p, sizeof p, SG_CARD "/%s", nm[i]); snprintf(to, sizeof to, I_LOGO "/%s", nm[i]); int k = fake_find(p); assert(k >= 0); fake_put(to, fake_fs[k].data, fake_fs[k].size); assert(sg_note(nm[i], (long long)fake_fs[k].size)); }
    for (int k = 0; k < 2; k++) { sg_run(); assert(sg_count() == 0 && sg_source(NULL)); blp.off = false; blp.wall = 0; blp_list(); assert(blp.n == 13); for (int i = 0; i < 13; i++) assert(blp.ours[i] && blp.dir[i] == 1); remove(SG_LIST); }
    strcpy((char *)global_settings.sloppy_bootlogo, nm[2]); assert(sg_source(nm[2]));   /* chosen there: still is */
    /* 4: a nearly full card: nothing is put there, nothing breaks; with room at a later start they come */
    sg_clear(); sg_free_fake = SG_SPARE + 100; sg_run(); assert(sg_count() == 0 && lbf_log_has("start GIFs: too little room on the card") && sg_source(NULL));
    sg_free_fake = 1ll << 30; sg_run(); assert(sg_count() == 13);
    /* cut off half way, and between the file and the list: whole at the next start, nothing twice */
    sg_clear(); sg_start(); for (int k = 0; k < 400 && !(i_exists(I_PICS "/.new-start-gif") && sg.size > 1000000 && sg.at > SG_PIECE); k++) frame(40);
    assert(sg.timer && sg.at > SG_PIECE && !i_exists(I_PICS "/Pool ducks.gif")); remove(SG_CARD "/Pool ducks.gif");   /* the card goes: the copy stops */
    for (int k = 0; k < 10 && sg.timer; k++) frame(40);
    assert(!sg.timer && !i_exists(I_PICS "/.new-start-gif") && !i_exists(I_PICS "/Pool ducks.gif") && lbf_log_has("Pool ducks.gif could not be copied"));
    sg_carry(nm[3], 1285358, 3); fake_put(I_PICS "/.new-start-gif", "half", 4); sg_run(); assert(sg_count() == 13 && sg_same(nm[3]));
    /* after two quick restarts it waits */
    sg_clear(); sl_trouble_start = true; sg_start(); assert(!sg.timer); sl_trouble_start = false;
    sg_clear(); for (int i = 0; i < 13; i++) { snprintf(p, sizeof p, SG_CARD "/%s", nm[i]); remove(p); } remove(SG_CARD "/._defaultX1.gif");
    /* the real ones, whichever they are: SLOPPY_START_GIFS=<their folder>: each opens, fits the screen and can be the start's */
    const char *real = getenv("SLOPPY_START_GIFS");
    if (real) {
        char got[24][128]; int n = 0; snprintf(p, sizeof p, "ls -1 '%s'", real); FILE *l = popen(p, "r"); assert(l);
        while (n < 24 && fgets(got[n], sizeof got[n], l)) { got[n][strcspn(got[n], "\n")] = 0; n++; } pclose(l); assert(n > 0 && n < 24);
        for (int i = 0; i < n; i++) {
            snprintf(p, sizeof p, "%s/%s", real, got[i]); FILE *f = fopen(p, "rb"); assert(f); fseek(f, 0, SEEK_END); long z = ftell(f); rewind(f);
            unsigned char *b = malloc((size_t)z); assert(fread(b, 1, (size_t)z, f) == (size_t)z); fclose(f); assert(z <= SP_GIF_MOST);
            snprintf(p, sizeof p, SG_CARD "/%s", got[i]); fake_put(p, b, (size_t)z); free(b); }
        sg_run(); assert(sg_count() == n && sg_source(NULL));
        for (int i = 0; i < n; i++) { snprintf(p, sizeof p, I_PICS "/%s", got[i]); assert(sg_same(got[i]) && bootlogo_gif_fit(p, BOOTLOGO_CACHE) == 1); snprintf(p, sizeof p, SG_CARD "/%s", got[i]); remove(p); }
        printf("PASS: the %d start GIFs themselves: each opens and fits the screen\n", n); }
    sg_clear(); sim_rmdir(SG_CARD);
    sg_free_fake = -1; bootlogo_root = root0; sg_from = from0; sl_trouble_start = trouble0;
    printf("PASS: the start GIFs a release carries: into your picture folder once each, and not again when 1.6.6 put them in Bootlogo; the built-in poster stays; the owner's own files, choice and place in the list too; deleted ones stay deleted; a nearly full card or a cut leaves them for later\n");
}
