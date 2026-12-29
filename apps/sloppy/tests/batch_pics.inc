/* Your pictures: one list made of the folder all pages share and the ones from before, for the start, turning off, home
 * and the lock screen. Updating changes nothing anyone sees. Included by ui_test.c after batch_prev.inc.
 * SLOPPY_PICS_TESTS=1: these alone; SLOPPY_PICS_SHOTS=<dir>: pictures of the pages. */
#define P_USB FAKE_CARD "/USBlogo"
static void pi_make(const char *path, const char *what, int kb) { size_t n = (size_t)kb * 1024; char *b = malloc(n); size_t l = strlen(what); for (size_t i = 0; i < n; i++) b[i] = what[i % l]; fake_put(path, b, n); free(b); }
static uint32_t pi_folders(void)     /* every file there, its name and what is in it */
{
    uint32_t h = 0;
    for (int i = 0; i < FAKE_FILES; i++)
    {
        const char *p = fake_fs[i].path; uint32_t k = 2166136261u;
        if (!fake_fs[i].used || fake_fs[i].dir || (strncmp(p, I_LOGO "/", strlen(I_LOGO) + 1) && strncmp(p, FAKE_CARD "/Offlogo/", strlen(FAKE_CARD) + 9) && strncmp(p, P_USB "/", strlen(P_USB) + 1) && strncmp(p, I_PICS "/", strlen(I_PICS) + 1))) continue;
        for (; *p; p++) k = (k ^ (unsigned char)*p) * 16777619u;
        for (size_t j = 0; j < fake_fs[i].size; j += 7) k = (k ^ fake_fs[i].data[j]) * 16777619u;
        h += k;
    }
    return h;
}
static void pi_clear(void)
{
    static const char *const d[] = { I_LOGO, FAKE_CARD "/Offlogo", P_USB, I_PICS };
    for (int k = 0; k < 4; k++)
    {
        size_t l = strlen(d[k]);
        for (int i = 0; i < FAKE_FILES; i++) if (fake_fs[i].used && !fake_fs[i].dir && !strncmp(fake_fs[i].path, d[k], l) && fake_fs[i].path[l] == '/') { char p[MAX_PATH]; strlcpy(p, fake_fs[i].path, sizeof p); remove(p); }
        rmdir(d[k]);
    }
}
static int pi_at(int dir, const char *name) { for (int i = 0; i < blp.n; i++) if (blp.dir[i] == dir && !strcmp(blp.names[i], name)) return i + 1; return -1; }
static bool pi_is(bool off, const char *want)      /* the start's or turning off's: this file, or none */
{
    char p[MAX_PATH], st[MAX_PATH + 64]; bool have = (off ? offlogo_source : bootlogo_source)(p, sizeof p, st, sizeof st);
    return want ? have && !strcmp(p, want) : !have;
}
static void pi_from(bool off, const char *name)
{
    if (off) pic_from_set((char *)global_settings.sloppy_off_from, sizeof global_settings.sloppy_off_from, (char *)global_settings.sloppy_offlogo, PIC_SHARED, name);
    else pic_from_set((char *)global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from, (char *)global_settings.sloppy_bootlogo, PIC_SHARED, name);
}
static bool pi_has(bool off, const char *name)
{
    char want[MAX_PATH]; snprintf(want, sizeof want, PIC_SHARED "/%s", name);
    return !strcmp(off ? pic_from((char *)global_settings.sloppy_off_from, (char *)global_settings.sloppy_offlogo) : pic_from((char *)global_settings.sloppy_start_from, (char *)global_settings.sloppy_bootlogo), want);
}
static void pi_home(void) { while (npages > 1) { page_pop(); frame(400); } for (int k = 0; k < 10; k++) frame(40); }
static void pi_pick(int at) { i_cell(at); i_opened(); assert(blp.state == BLP_SHOWN); blp_done_cb(NULL); frame(400); for (int k = 0; k < 10; k++) frame(40); }
static uint32_t pi_wall(int k) { wall_own_changed(k); return wall_own_id(k); }

static void pi_update_tests(void)
{
    static const char *const was[] = { "", "*", "Boat.jpg", "gone.jpg" };
    /* what 1.6.2 to 1.6.6 left on a card, and a shared folder someone made by hand */
    mkdir(I_LOGO); mkdir(FAKE_CARD "/Offlogo"); mkdir(P_USB); mkdir(I_PICS);
    pi_make(I_LOGO "/Boat.jpg", "boat", 5); pi_make(I_LOGO "/Tree.png", "tree", 6); pi_make(FAKE_CARD "/Offlogo/Boat.jpg", "another boat", 5); pi_make(FAKE_CARD "/Offlogo/Night.jpg", "night", 4);
    pi_make(P_USB "/Dog.png", "dog", 3); pi_make(I_PICS "/000 first.jpg", "first", 5);
    global_settings.sloppy_off_screen = 1; uint32_t before = pi_folders();
    for (int i = 0; i < 4; i++)
    {
        strcpy((char *)global_settings.sloppy_bootlogo, was[i]); strcpy((char *)global_settings.sloppy_offlogo, was[i]);
        global_settings.sloppy_start_from[0] = global_settings.sloppy_off_from[0] = 0;         /* an older version's file doesn't name them */
        assert(pi_is(false, i == 1 ? NULL : I_LOGO "/Boat.jpg")); assert(pi_is(true, i == 1 || i == 3 ? NULL : FAKE_CARD "/Offlogo/Boat.jpg"));
        /* a folder only a later version knows, or nonsense: never a picture nobody chose */
        pic_from_set((char *)global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from, was[i], "Later", "x.jpg"); char p[MAX_PATH], st[MAX_PATH + 64]; assert(!bootlogo_source(p, sizeof p, st, sizeof st) || !strcmp(p, I_LOGO "/Boat.jpg")); global_settings.sloppy_start_from[0] = 0;
    }
    global_settings.sloppy_bootlogo[0] = global_settings.sloppy_offlogo[0] = 0;
    /* the wallpaper there was: on both, from the file it was in; looking at the pages writes nothing */
    sr_wall(0x1357); global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = WALL_CUSTOM; global_settings.sloppy_home_from[0] = global_settings.sloppy_lock_from[0] = 0; remove(WALL_LOCK_FILE);
    uint32_t id = pi_wall(0); appearance_reload((void *)2); frame(700); assert(wallpaper_id(false) == WALL_CUSTOM && wallpaper_id(true) == WALL_CUSTOM && wall_own[0].px[0] == 0x1357);
    for (int w = 0; w < 4; w++)
    {
        if (w < 2) logo_page(w); else logo_page_for(false, w - 1);
        frame(400); i_small_all(); assert(blp.n == 6 + blp.own && !!blp.own == (w >= 2) && blp.lo == 0 && i_ticked() == (w >= 2 ? 0 : pi_at(w ? 2 : 1, "Boat.jpg"))); pi_home();
    }
    assert(pi_folders() == before && pi_wall(0) == id && !i_exists(WALL_LOCK_FILE));
    printf("PASS: updating: the start, turning off, home and the lock screen show what they did, chosen or not; a picture in the new folder is never picked by itself.\n");
}
/* The five screens from a card as each version leaves it: config.cfg as that version writes it (only what is not the
 * default), read by the names and values settings_list.c has now. Up to 1.6.5 the first in Bootlogo was the start's and
 * there was no choice; 1.6.6 has one for the start and for turning off. The move out of .rockbox/sloppy (up to 1.6.2) is
 * cardmove_test.c's. */
static struct { const char *name; int *n; unsigned char *s; int def; } pi_set[] = {
    { "sloppy home wallpaper", &global_settings.sloppy_home_wallpaper, NULL, 7 }, { "sloppy lock wallpaper", &global_settings.sloppy_lock_wallpaper, NULL, 8 },
    { "sloppy turn off screen", &global_settings.sloppy_off_screen, NULL, 1 }, { "sloppy start picture", NULL, global_settings.sloppy_bootlogo, 0 }, { "sloppy turn off picture", NULL, global_settings.sloppy_offlogo, 0 },
    { "sloppy start picture from", NULL, global_settings.sloppy_start_from, 0 }, { "sloppy turn off picture from", NULL, global_settings.sloppy_off_from, 0 },
    { "sloppy home picture from", NULL, global_settings.sloppy_home_from, 0 }, { "sloppy lock picture from", NULL, global_settings.sloppy_lock_from, 0 } };
#define PI_SETS ((int)ARRAYLEN(pi_set))
static const char *pi_value(int i, int v)      /* a table's word for a value, by settings_list.c; its values count from 0 */
{
    static char src[400000], word[64]; static size_t n;
    if (!n) { FILE *f = fopen("sloppyos/apps/settings_list.c", "r"); assert(f); n = fread(src, 1, sizeof src - 1, f); fclose(f); }
    char key[64]; snprintf(key, sizeof key, "\"%s\"", pi_set[i].name); char *p = strstr(src, key); assert(p); if (pi_set[i].s) return "";
    p += strlen(key); char *end = strstr(p, "UNIT_INT"); assert(end); int at = 0, l = 0; bool in = false;
    for (; p < end; p++) { if (*p == '"') { in = !in; continue; } if (!in) continue; if (*p == ',') { at++; continue; } if (at == v && l < 63) word[l++] = *p; }
    word[l] = 0; return l ? word : NULL;
}
static void pi_read(const char *cfg)
{
    for (int i = 0; i < PI_SETS; i++) { if (pi_set[i].s) pi_set[i].s[0] = 0; else *pi_set[i].n = pi_set[i].def; pi_value(i, 0); }
    for (const char *l = cfg; *l; l += strcspn(l, "\r\n"), l += strspn(l, "\r\n"))
        for (int i = 0; i < PI_SETS; i++)
        {
            size_t k = strlen(pi_set[i].name), len = strcspn(l, "\r\n"); if (strncmp(l, pi_set[i].name, k) || strncmp(l + k, ": ", 2)) continue;
            char v[260]; snprintf(v, sizeof v, "%.*s", (int)(len - k - 2), l + k + 2);
            if (pi_set[i].s) { strcpy((char *)pi_set[i].s, v); continue; }
            const char *w; int at = 0; while ((w = pi_value(i, at)) && strcmp(w, v)) at++; assert(w); *pi_set[i].n = at;
        }
    wall_settled = false; wall_own_changed(0); wall_own_changed(1);
}
static void pi_write(char *b, size_t n, int sets)      /* as a version that knows the first so many of them saves it */
{
    b[0] = 0;
    for (int i = 0; i < sets; i++)
        if (pi_set[i].s ? pi_set[i].s[0] : *pi_set[i].n != pi_set[i].def) { size_t l = strlen(b); snprintf(b + l, n - l, "%s: %s\n", pi_set[i].name, pi_set[i].s ? (char *)pi_set[i].s : pi_value(i, *pi_set[i].n)); }
}
static void pi_screens(char *b, size_t n)      /* what each of the five shows */
{
    char s[MAX_PATH] = "", o[MAX_PATH] = "", u[MAX_PATH] = "", st[MAX_PATH + 64]; if (!bootlogo_source(s, sizeof s, st, sizeof st)) s[0] = 0;
    if (!global_settings.sloppy_off_screen) strcpy(o, "none"); else if (!offlogo_source(o, sizeof o, st, sizeof st)) o[0] = 0;
    if (!usblogo_source(u, sizeof u, st, sizeof st)) u[0] = 0;
    int h = wallpaper_id(false), l = wallpaper_id(true);
    snprintf(b, n, "start %s; off %s; usb %s; home %d %08x; lock %d %08x", s, o, u, wall_own_at(h) >= 0 ? WALL_CUSTOM : h, wall_own_at(h) >= 0 ? (unsigned)wall_own_id(wall_own_at(h)) : 0, wall_own_at(l) >= 0 ? WALL_CUSTOM : l, wall_own_at(l) >= 0 ? (unsigned)wall_own_id(wall_own_at(l)) : 0);
}
static void pi_card_tests(void)
{
    static const struct { const char *from; int sets; const char *cfg, *start, *off; int home, lock; } card[] = {
        { "1.5 to 1.6.5, nothing chosen", 2, "sloppy theme: dark\n", I_LOGO "/Boat.jpg", FAKE_CARD "/Offlogo/Boat.jpg", 7, 8 },
        { "1.5 to 1.6.5, Your picture on both", 2, "sloppy home wallpaper: custom\nsloppy lock wallpaper: custom\n", I_LOGO "/Boat.jpg", FAKE_CARD "/Offlogo/Boat.jpg", 9, 9 },
        { "1.5 to 1.6.5, Your picture on home", 2, "sloppy home wallpaper: custom\nsloppy lock wallpaper: red roots\n", I_LOGO "/Boat.jpg", FAKE_CARD "/Offlogo/Boat.jpg", 9, 7 },
        { "1.6.6, nothing chosen", 5, "", I_LOGO "/Boat.jpg", FAKE_CARD "/Offlogo/Boat.jpg", 7, 8 },
        { "1.6.6, both chosen", 5, "sloppy start picture: Tree.png\nsloppy turn off picture: Night.jpg\nsloppy lock wallpaper: custom\n", I_LOGO "/Tree.png", FAKE_CARD "/Offlogo/Night.jpg", 7, 9 },
        { "1.6.6, our own", 5, "sloppy start picture: *\nsloppy turn off picture: *\n", "", "", 7, 8 },
        { "1.6.6, no turn-off screen", 5, "sloppy turn off screen: off\nsloppy turn off picture: Night.jpg\n", I_LOGO "/Boat.jpg", "none", 7, 8 },
        { "1.6.6, chosen and gone", 5, "sloppy start picture: gone.gif\nsloppy turn off picture: gone.gif\n", I_LOGO "/Boat.jpg", "", 7, 8 } };
    static char cfg[2000], was[2000], now[2000], went[2000]; uint32_t before = pi_folders();
    for (int i = 0; i < (int)ARRAYLEN(card); i++)
    {
        remove(WALL_LOCK_FILE); sr_wall(0x1357); uint32_t id = pi_wall(0); pi_read(card[i].cfg); pi_screens(was, sizeof was);
        snprintf(now, sizeof now, "start %s; off %s; usb %s; home %d %08x; lock %d %08x", card[i].start, card[i].off, P_USB "/Dog.png", card[i].home, card[i].home == 9 ? (unsigned)id : 0, card[i].lock, card[i].lock == 9 ? (unsigned)id : 0);
        /* the note beside the copy in the player's own storage: word for word what that version wrote, or the update throws the copy away */
        if (card[i].start[0]) { char path[MAX_PATH], stamp[MAX_PATH + 64], old[MAX_PATH + 64]; struct dirent *e; struct dirinfo f = { 0 }; DIR *d = opendir(I_LOGO); assert(d); while ((e = readdir(d)) && strcmp(e->d_name, strrchr(card[i].start, '/') + 1)) { } assert(e); f = dir_get_info(d, e); closedir(d);
            assert(bootlogo_source(path, sizeof path, stamp, sizeof stamp)); snprintf(old, sizeof old, "%s %lld %lld", card[i].start, (long long)f.size, sp_second((long long)f.mtime));
            assert(!strcmp(stamp, old) && bootlogo_put(BOOTLOGO_STAMP, old, strlen(old), NULL, 0, NULL, 0) && bootlogo_stamped(path, sizeof path) && !strcmp(path, card[i].start)); remove(BOOTLOGO_STAMP); }
        if (strcmp(was, now)) { fprintf(stderr, "a card from %s\n shows  %s\n showed %s\n", card[i].from, was, now); assert(0); }
        for (int keeps = 0; keeps < 2; keeps++)        /* the older version drops what it doesn't know, or (a later one) keeps it for the way back */
        {
            pi_read(card[i].cfg); pi_from(false, "000 first.jpg"); pi_from(true, "000 first.jpg"); global_settings.sloppy_off_screen = 1; pi_screens(now, sizeof now); assert(strstr(now, "start " I_PICS "/000 first.jpg; off " I_PICS "/000 first.jpg;"));
            pi_write(cfg, sizeof cfg, PI_SETS); pi_read(cfg); pi_screens(went, sizeof went); assert(!strcmp(now, went));   /* through the file and back */
            pi_write(cfg, sizeof cfg, card[i].sets); char old[2000]; strcpy(old, cfg); pi_read(old); if (card[i].sets < 5) global_settings.sloppy_off_screen = 1;
            assert(pi_is(false, card[i].start[0] ? card[i].start : NULL));                 /* back there: the last one from the old folder */
            if (!keeps) continue;                                                          /* up again without the new settings: the same, as above */
            pi_read(card[i].cfg); global_settings.sloppy_off_screen = 1; pi_from(false, "000 first.jpg"); assert(pi_is(false, I_PICS "/000 first.jpg"));
            if (card[i].sets == 5) { bool tree = !strcmp((char *)global_settings.sloppy_bootlogo, "Tree.png"); strcpy((char *)global_settings.sloppy_bootlogo, tree ? "Boat.jpg" : "Tree.png"); pi_write(cfg, sizeof cfg, PI_SETS); pi_read(cfg); assert(pi_is(false, tree ? I_LOGO "/Boat.jpg" : I_LOGO "/Tree.png")); }
        }
    }
    /* SLOPPY_PICS_CARDS=<list of config.cfg files>: real ones, read the same way; what they name must be known here */
    const char *list = getenv("SLOPPY_PICS_CARDS"); FILE *l = list ? fopen(list, "r") : NULL; char p[600]; int n = 0;
    while (l && fgets(p, sizeof p, l))
    {
        static char big[65536]; p[strcspn(p, "\n")] = 0; FILE *f = fopen(p, "r"); assert(f); size_t k = fread(big, 1, sizeof big - 1, f); big[k] = 0; fclose(f);
        sr_wall(0x1357); pi_read(big); assert(!global_settings.sloppy_start_from[0] && !global_settings.sloppy_off_from[0] && !global_settings.sloppy_home_from[0] && !global_settings.sloppy_lock_from[0]);
        char *c = (char *)global_settings.sloppy_bootlogo; if (c[0] && strcmp(c, "*")) { snprintf(cfg, sizeof cfg, I_LOGO "/%s", c); pi_make(cfg, "real", 2); assert(pi_is(false, cfg)); remove(cfg); } else assert(pi_is(false, c[0] ? NULL : I_LOGO "/Boat.jpg"));
        c = (char *)global_settings.sloppy_offlogo; if (c[0] && strcmp(c, "*")) { snprintf(cfg, sizeof cfg, FAKE_CARD "/Offlogo/%s", c); pi_make(cfg, "real", 2); assert(pi_is(true, cfg)); remove(cfg); }
        pi_write(cfg, sizeof cfg, 5); pi_screens(was, sizeof was); pi_read(cfg); pi_screens(now, sizeof now); assert(!strcmp(was, now)); n++;
    }
    if (l) { fclose(l); printf("PASS: %d real settings files show what they did.\n", n); }
    pi_read(""); assert(pi_folders() == before);
    printf("PASS: a card from each version since 1.5 shows the same five screens; going back and up again too, and one picked there meanwhile is the one that counts.\n");
}
static void pi_list_tests(void)
{
    /* the same picture in two folders once, under whichever name; the same name on two pictures twice */
    pi_make(I_PICS "/Boat.jpg", "boat", 5); pi_make(FAKE_CARD "/Offlogo/Dog again.png", "dog", 3); uint32_t before = pi_folders();
    logo_page(false); frame(400); assert(blp.n == 6 && pi_at(1, "Boat.jpg") > 0 && pi_at(0, "Boat.jpg") < 0 && pi_at(2, "Boat.jpg") > 0 && i_ticked() == pi_at(1, "Boat.jpg")); pi_home();
    /* picked where it is in both: as the one in the page's own folder, so 1.6.6 shows it too */
    strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); logo_page(false); frame(400); assert(pi_at(1, "Boat.jpg") > 0 && pi_at(0, "Boat.jpg") < 0); pi_pick(pi_at(1, "Boat.jpg")); assert(!global_settings.sloppy_start_from[0] && !strcmp((char *)global_settings.sloppy_bootlogo, "Boat.jpg")); pi_home(); global_settings.sloppy_bootlogo[0] = 0;
    logo_page(true); frame(400); assert(blp.n == 6 && pi_at(0, "Boat.jpg") > 0 && pi_at(1, "Boat.jpg") < 0 && i_ticked() == pi_at(2, "Boat.jpg"));
    /* one from the shared folder: the last one from the page's own folder stays noted, for an older version */
    strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg"); pi_pick(pi_at(0, "000 first.jpg"));
    assert(pi_has(true, "000 first.jpg") && !strcmp((char *)global_settings.sloppy_offlogo, "Night.jpg") && pi_is(true, I_PICS "/000 first.jpg") && i_ticked() == pi_at(0, "000 first.jpg")); pi_home();
    logo_page(false); frame(400); pi_pick(pi_at(3, "Dog.png") > 0 ? pi_at(3, "Dog.png") : pi_at(2, "Dog again.png")); assert(pi_is(false, P_USB "/Dog.png") || pi_is(false, FAKE_CARD "/Offlogo/Dog again.png"));
    assert(i_exists(BOOTLOGO_STAMP) && !global_settings.sloppy_bootlogo[0]); { char p[MAX_PATH]; assert(bootlogo_stamped(p, sizeof p)); }
    pi_pick(pi_at(0, "000 first.jpg")); assert(pi_is(false, I_PICS "/000 first.jpg") && !strcmp(test_wall_in, I_PICS "/000 first.jpg")); pi_home();
    /* gone from the card: ours, never another one; back: it again. An older version drops the new setting: the old one is on */
    remove(I_PICS "/000 first.jpg"); assert(pi_is(false, NULL) && pi_is(true, NULL)); pi_make(I_PICS "/000 first.jpg", "first", 5); assert(pi_is(false, I_PICS "/000 first.jpg"));
    global_settings.sloppy_start_from[0] = global_settings.sloppy_off_from[0] = 0; assert(pi_is(false, I_LOGO "/Boat.jpg") && pi_is(true, FAKE_CARD "/Offlogo/Night.jpg"));
    /* an older version that keeps what it doesn't know, or saved nothing: back up again it is this one; but one picked there since counts */
    pi_from(false, "000 first.jpg"); assert(pi_is(false, I_PICS "/000 first.jpg"));
    static const char *const since[] = { "Tree.png", "*", "Boat.jpg" }; for (int i = 0; i < 3; i++) { strcpy((char *)global_settings.sloppy_bootlogo, since[i]); assert(pi_is(false, i == 0 ? I_LOGO "/Tree.png" : i == 1 ? NULL : I_LOGO "/Boat.jpg")); }
    global_settings.sloppy_bootlogo[0] = 0; assert(pi_is(false, I_PICS "/000 first.jpg")); global_settings.sloppy_start_from[0] = 0;
    /* one of its own folder, and the built-in one, let the new setting go */
    pi_from(false, "000 first.jpg"); logo_page(false); frame(400); pi_pick(pi_at(1, "Tree.png")); assert(!global_settings.sloppy_start_from[0] && !strcmp((char *)global_settings.sloppy_bootlogo, "Tree.png") && pi_is(false, I_LOGO "/Tree.png"));
    pi_from(false, "000 first.jpg"); blg_refresh(); pi_pick(0); assert(!global_settings.sloppy_start_from[0] && !strcmp((char *)global_settings.sloppy_bootlogo, "*") && pi_is(false, NULL)); pi_home();
    assert(pi_folders() == before);
    global_settings.sloppy_bootlogo[0] = global_settings.sloppy_offlogo[0] = 0;
    /* hundreds: the first by name are listed, few of them in memory */
    char f[MAX_PATH]; for (int i = 0; i < 300; i++) { snprintf(f, sizeof f, "%s/p%03d.jpg", i % 3 == 0 ? I_PICS : i % 3 == 1 ? I_LOGO : FAKE_CARD "/Offlogo", i); fake_put(f, f, strlen(f)); }
    logo_page(false); frame(400); i_small_all(); assert(blp.n == BLP_MAX && blp.more); int held = 0; for (int i = 0; i < blg.n; i++) held += blg.cell[i].px != NULL; assert(held <= 21);
    i_cell(5); assert(!blp.dots && blp.count && !strcmp(lv_label_get_text(blp.count), "6 / 61")); pi_home();
    /* the one in use is there and ticked, whatever its name */
    pi_from(false, "p297.jpg"); logo_page(false); frame(400); assert(blp.n == BLP_MAX && i_ticked() == BLP_MAX && pi_at(0, "p297.jpg") == BLP_MAX); pi_home();
    wall_own_of(false); strcpy((char *)global_settings.sloppy_home_from, PIC_SHARED "/p294.jpg"); global_settings.sloppy_home_wallpaper = WALL_CUSTOM; logo_page_for(false, 1); frame(400); assert(blp.lo == 1 && i_ticked() == blp.own + BLP_MAX && pi_at(0, "p294.jpg") == blp.own + BLP_MAX); pi_home(); global_settings.sloppy_home_from[0] = global_settings.sloppy_start_from[0] = 0;
    for (int i = 0; i < 300; i++) { snprintf(f, sizeof f, "%s/p%03d.jpg", i % 3 == 0 ? I_PICS : i % 3 == 1 ? I_LOGO : FAKE_CARD "/Offlogo", i); remove(f); }
    assert(pi_folders() == before);
    printf("PASS: Your pictures: four folders in one list, the same picture once, nothing in them touched; a choice from the shared one stands beside the old setting, and an older version finds that.\n");
}
/* pictures the person moves into the shared folder: what was chosen, or shown with nothing chosen, stays the one shown */
static void pi_tidy(const char *folder, const char *name) { char a[MAX_PATH], b[MAX_PATH]; snprintf(a, sizeof a, FAKE_CARD "/%s/%s", folder, name); snprintf(b, sizeof b, I_PICS "/%s", name); assert(rename(a, b) == 0); }
static void pi_back(const char *folder, const char *name) { char a[MAX_PATH], b[MAX_PATH]; snprintf(a, sizeof a, FAKE_CARD "/%s/%s", folder, name); snprintf(b, sizeof b, I_PICS "/%s", name); assert(rename(b, a) == 0); }
static void pi_none(void) { for (int i = 0; i < (int)ARRAYLEN(picks); i++) picks[i].s[0] = 0; global_settings.sloppy_off_screen = 1; global_settings.sloppy_usb_classic = 0; }
static void pi_moved_tests(void)
{
    char p[MAX_PATH], st[MAX_PATH + 64]; remove(I_PICS "/Boat.jpg"); uint32_t before = pi_folders(); pi_none();
    strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg"); strcpy((char *)global_settings.sloppy_usb_from, "USBlogo/Dog.png");
    pi_tidy("Bootlogo", "Tree.png"); pi_tidy("Offlogo", "Night.jpg"); pi_tidy("USBlogo", "Dog.png");
    assert(pi_is(false, I_PICS "/Tree.png") && pi_is(true, I_PICS "/Night.jpg") && usblogo_source(p, sizeof p, st, sizeof st) && !strcmp(p, I_PICS "/Dog.png"));
    assert(logo_there(false, "Tree.png", "") && logo_there(true, "Night.jpg", "") && !logo_there(false, "Night.png", "") && !logo_there(true, "gone.jpg", ""));
    logo_page(false); frame(400); assert(i_ticked() == pi_at(0, "Tree.png")); pi_home();
    pi_back("Bootlogo", "Tree.png"); pi_back("Offlogo", "Night.jpg"); pi_back("USBlogo", "Dog.png");
    /* one picked from another old folder */
    pi_none(); pic_from_set((char *)global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from, "", "Offlogo", "Night.jpg"); assert(pi_is(false, FAKE_CARD "/Offlogo/Night.jpg") && logo_there(false, "", (char *)global_settings.sloppy_start_from));
    pi_tidy("Offlogo", "Night.jpg"); assert(pi_is(false, I_PICS "/Night.jpg") && logo_there(false, "", (char *)global_settings.sloppy_start_from)); pi_back("Offlogo", "Night.jpg"); pi_none();
    /* nothing chosen, all of them moved: the one shown until then; with one left in the folder, the first there, as ever */
    assert(bootlogo_source(p, sizeof p, st, sizeof st) && !strcmp(p, I_LOGO "/Boat.jpg") && bootlogo_put(BOOTLOGO_STAMP, st, strlen(st), NULL, 0, NULL, 0));
    assert(usblogo_source(p, sizeof p, st, sizeof st) && bootlogo_put(USBLOGO_STAMP, st, strlen(st), NULL, 0, NULL, 0));
    pi_tidy("Bootlogo", "Boat.jpg"); assert(pi_is(false, I_LOGO "/Tree.png")); pi_tidy("Bootlogo", "Tree.png"); pi_tidy("USBlogo", "Dog.png"); assert(pi_is(false, NULL));
    bootlogo_settled = false; lv_timer_create(bootlogo_tick, 10, NULL); lv_timer_create(usblogo_tick, 10, NULL); for (int i = 0; i < 40; i++) frame(20);
    assert(pi_has(false, "Boat.jpg") && pi_is(false, I_PICS "/Boat.jpg") && !strcmp((char *)global_settings.sloppy_usb_from, PIC_SHARED "/Dog.png") && bootlogo_stamped(p, sizeof p) && !strcmp(p, I_PICS "/Boat.jpg"));
    pi_back("Bootlogo", "Boat.jpg"); pi_back("Bootlogo", "Tree.png"); pi_back("USBlogo", "Dog.png");
    /* another picture of that name in the shared folder: the chosen one, while it is where it was picked */
    pi_none(); strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg"); strcpy((char *)global_settings.sloppy_usb_from, "USBlogo/Dog.png"); pi_make(I_PICS "/Tree.png", "other", 3); pi_make(I_PICS "/Night.jpg", "other", 3); pi_make(I_PICS "/Dog.png", "other", 3);
    assert(pi_is(false, I_LOGO "/Tree.png") && pi_is(true, FAKE_CARD "/Offlogo/Night.jpg") && usblogo_source(p, sizeof p, st, sizeof st) && !strcmp(p, P_USB "/Dog.png")); pi_none(); assert(pi_is(false, I_LOGO "/Boat.jpg"));
    /* the old folder empty all along, or its one picture deleted: none is picked */
    for (int k = 0; k < 2; k++)
    {
        remove(BOOTLOGO_STAMP); remove(USBLOGO_STAMP); if (k) { st[0] = 0; snprintf(st, sizeof st, I_LOGO "/deleted.png 5 5"); assert(bootlogo_put(BOOTLOGO_STAMP, st, strlen(st), NULL, 0, NULL, 0)); }
        assert(rename(I_LOGO "/Boat.jpg", FAKE_CARD "/b.jpg") == 0 && rename(I_LOGO "/Tree.png", FAKE_CARD "/t.png") == 0 && rename(P_USB "/Dog.png", FAKE_CARD "/d.png") == 0);
        bootlogo_settled = false; lv_timer_create(bootlogo_tick, 10, NULL); lv_timer_create(usblogo_tick, 10, NULL); for (int i = 0; i < 40; i++) frame(20);
        assert(pi_is(false, NULL) && !global_settings.sloppy_start_from[0] && !global_settings.sloppy_usb_from[0]);
        assert(rename(FAKE_CARD "/b.jpg", I_LOGO "/Boat.jpg") == 0 && rename(FAKE_CARD "/t.png", I_LOGO "/Tree.png") == 0 && rename(FAKE_CARD "/d.png", P_USB "/Dog.png") == 0);
    }
    remove(I_PICS "/Tree.png"); remove(I_PICS "/Night.jpg"); remove(I_PICS "/Dog.png"); remove(BOOTLOGO_STAMP); remove(BOOTLOGO_CACHE); remove(USBLOGO_STAMP); remove(USBLOGO_CACHE); pi_none(); assert(pi_folders() == before); pi_make(I_PICS "/Boat.jpg", "boat", 5);
    printf("PASS: pictures moved into the shared folder by hand: what was chosen or shown stays the one shown, in themes too.\n");
}
/* back to 1.6.5, which drops every setting it doesn't know at its first save, and up again */
static void pi_older(void) { pi_none(); global_settings.sloppy_pics_kept = 0; wall_settled = false; }
static void pi_choices_tests(void)
{
    static char was[2000], now[2000]; int kept0 = global_settings.sloppy_pics_kept; pi_none(); remove(PICKS_FILE); picks_kept = 0;
    sr_wall(0x1357); assert(wall_mark_put(WALL_CUSTOM_FILE) && th_copy(WALL_CUSTOM_FILE, WALL_LOCK_FILE)); wall_own_changed(0); wall_own_changed(1); global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = WALL_CUSTOM;
    /* the first start of this version: nothing to bring back */
    pi_older(); picks_start(); assert(global_settings.sloppy_pics_kept == 1 && i_exists(PICKS_FILE) && pi_is(false, I_LOGO "/Boat.jpg"));
    pi_from(false, "000 first.jpg"); strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg"); global_settings.sloppy_off_screen = 0; strcpy((char *)global_settings.sloppy_usb_from, "*"); global_settings.sloppy_usb_classic = 1;
    strcpy((char *)global_settings.sloppy_home_from, "Bootlogo/a=b, c.jpg"); strcpy((char *)global_settings.sloppy_lock_from, "*"); picks_tick(NULL); pi_screens(was, sizeof was);
    pi_older(); global_settings.sloppy_usb_classic = 1; pi_screens(now, sizeof now); assert(strcmp(was, now)); picks_start(); pi_screens(now, sizeof now);
    assert(!strcmp(was, now) && !strcmp((char *)global_settings.sloppy_home_from, "Bootlogo/a=b, c.jpg") && !strcmp((char *)global_settings.sloppy_offlogo, "Night.jpg") && wallpaper_id(true) == WALL_LOCK_OWN);
    /* what was picked there counts: the other USB screen, another wallpaper */
    pi_older(); picks_start(); assert(!global_settings.sloppy_usb_from[0] && pi_has(false, "000 first.jpg"));
    strcpy((char *)global_settings.sloppy_lock_from, "*"); picks_tick(NULL); pi_older(); sr_wall(0x2468); wall_own_changed(0); picks_start(); assert(wall_own_of(true) == 0 && !global_settings.sloppy_home_from[0]);
    /* a choice in the settings is never written over, nor one let go of on purpose or by a reset */
    pi_none(); pi_from(false, "000 first.jpg"); picks_tick(NULL); pi_older(); strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); picks_start(); assert(pi_is(false, I_LOGO "/Tree.png"));
    pi_none(); pi_from(false, "000 first.jpg"); picks_tick(NULL); pi_none(); global_settings.sloppy_pics_kept = 1; picks_start(); assert(pi_is(false, I_LOGO "/Boat.jpg"));
    pi_older(); picks_start(); assert(pi_is(false, I_LOGO "/Boat.jpg"));
    /* a player that had this version's first build: its choices stay, and are written down; the same at a start before anything was saved */
    remove(PICKS_FILE); pi_older(); strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg"); global_settings.sloppy_off_screen = 0;
    for (int k = 0; k < 2; k++) { picks_start(); assert(pi_is(false, I_LOGO "/Tree.png") && !strcmp((char *)global_settings.sloppy_offlogo, "Night.jpg") && !global_settings.sloppy_off_screen); global_settings.sloppy_pics_kept = 0; }
    pi_older(); for (int k = 0; k < 2; k++) { picks_start(); assert(pi_is(false, I_LOGO "/Tree.png") && !global_settings.sloppy_off_screen); pi_older(); }
    /* one it names is gone from the card: as with any chosen one */
    pi_none(); pi_from(false, "gone.jpg"); strcpy((char *)global_settings.sloppy_offlogo, "gone.jpg"); picks_tick(NULL); pi_older(); picks_start(); assert(pi_is(false, NULL) && pi_is(true, NULL));
    /* the longest names there can be fit, and a file cut short or of rubbish brings nothing odd */
    for (int i = 0; i < (int)ARRAYLEN(picks); i++) { memset(picks[i].s, 'x', picks[i].n - 1); picks[i].s[picks[i].n - 1] = 0; } picks_tick(NULL); pi_older(); picks_start(); for (int i = 0; i < (int)ARRAYLEN(picks); i++) assert(strlen((char *)picks[i].s) == picks[i].n - 1);
    static const char *const odd[] = { "", "\n\n", "start", "start=", "off=x\nstartfrom", "offscreen=7\nclassic=" }; for (int i = 0; i < (int)ARRAYLEN(odd); i++) { fake_put(PICKS_FILE, odd[i], strlen(odd[i])); pi_older(); picks_start(); assert(global_settings.sloppy_off_screen == 1 && !global_settings.sloppy_bootlogo[0] && !global_settings.sloppy_start_from[0]); }
    remove(PICKS_FILE); picks_kept = 0; pi_none(); global_settings.sloppy_pics_kept = kept0; remove(WALL_LOCK_FILE); wall_own_changed(0); wall_own_changed(1);
    printf("PASS: back to 1.6.5 and up again: the start, turning off, USB mode and the lock screen show what was chosen here, but for what was picked there.\n");
}
static void pi_wall_tests(void)
{
    sr_wall(0x1357); global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = WALL_CUSTOM; global_settings.sloppy_home_from[0] = global_settings.sloppy_lock_from[0] = 0; remove(WALL_LOCK_FILE); wall_own_changed(1);
    uint32_t old = pi_wall(0); int first; pi_home();
    /* home's changes, the lock screen keeps what it shows */
    wallpaper_page(false); frame(400); assert(blp.wall == 1 && blg.page == pages[npages - 1]); i_small_all(); first = pi_at(0, "000 first.jpg"); assert(first > 0 && i_ticked() == 0);
    i_cell(first); i_opened(); assert(blp.state == BLP_SHOWN && blp.px); pr_set = global_settings; pr_press(); assert(pv.ids[0] == WALL_TRY && wall_own[2].px && pr_pill("Use this wallpaper")); pr_tap(W / 2, 200); pr_wait(300); pr_unchanged("a wallpaper tried"); assert(!wall_own[2].px && pi_wall(0) == old);
    pr_press(); key_tap(pr_pill("Use this wallpaper")); frame(400); pr_wait(800); assert(!pv_shown());
    uint32_t now = pi_wall(0); assert(now != old && pi_wall(1) == old && !strcmp((char *)global_settings.sloppy_home_from, PIC_SHARED "/000 first.jpg") && !strcmp((char *)global_settings.sloppy_lock_from, "*") && wallpaper_id(false) == WALL_CUSTOM && wallpaper_id(true) == WALL_LOCK_OWN); pi_home();
    /* the page then: a tick on it, and nothing first; the lock screen's still has the old one first */
    logo_page_for(false, 1); frame(400); assert(blp.lo == 1 && i_ticked() == pi_at(0, "000 first.jpg")); pi_home();
    logo_page_for(false, 2); frame(400); assert(blp.lo == 0 && i_ticked() == 0); pi_pick(pi_at(1, "Tree.png")); assert(pi_wall(0) == now && !strcmp((char *)global_settings.sloppy_lock_from, "Bootlogo/Tree.png") && i_exists(WALL_LOCK_FILE)); pi_home();
    /* the picture itself gone from the card: the wallpaper is a copy and stays */
    remove(I_PICS "/000 first.jpg"); assert(pi_wall(0) == now && wallpaper_id(false) == WALL_CUSTOM); logo_page_for(false, 1); frame(400); assert(blp.lo == 0 && i_ticked() == 0); pi_home(); pi_make(I_PICS "/000 first.jpg", "first", 5);
    /* an older version made another since: that is what both show again, and where these came from is forgotten */
    {   char was_home[160], was_lock[160]; strcpy(was_home, (char *)global_settings.sloppy_home_from); strcpy(was_lock, (char *)global_settings.sloppy_lock_from);
        assert(wall_marked(WALL_CUSTOM_FILE) && wall_marked(WALL_LOCK_FILE)); wall_settled = false; assert(wall_own_of(true) == 1 && !strcmp((char *)global_settings.sloppy_lock_from, was_lock));
        assert(th_copy(WALL_CUSTOM_FILE, WALL_NEW_FILE)); sr_wall(0x7777); assert(!wall_marked(WALL_CUSTOM_FILE)); wall_settled = false; assert(wall_own_of(true) == 0 && !global_settings.sloppy_home_from[0] && wallpaper_id(true) == WALL_CUSTOM);
        assert(rename(WALL_NEW_FILE, WALL_CUSTOM_FILE) == 0); wall_own_changed(0); strcpy((char *)global_settings.sloppy_home_from, was_home); strcpy((char *)global_settings.sloppy_lock_from, was_lock); assert(pi_wall(0) == now); }
    /* nobody shows it: out of memory */
    global_settings.sloppy_lock_wallpaper = 0; appearance_changed(); for (int i = 0; i < 6; i++) frame(100); assert(wall_own[0].px && !wall_own[1].px && !wall_own[2].px);
    /* a picture put where it can't be: home's stays, whole */
    global_settings.sloppy_lock_wallpaper = WALL_CUSTOM; assert(!wall_own_put(ROCKBOX_DIR "/gabagool/not-there.rgb565", "/x.jpg", 1) && pi_wall(0) == now && pi_wall(1));
    /* no room to keep the lock screen's: neither changes, and it says why. That one lost from the card: home's, not a plain one */
    global_settings.sloppy_lock_from[0] = 0; remove(WALL_LOCK_FILE); wall_own_changed(1); assert(wallpaper_id(true) == WALL_CUSTOM && th_copy(WALL_CUSTOM_FILE, WALL_NEW_FILE));
    fake_unread = WALL_CUSTOM_FILE; assert(!wall_own_put(WALL_NEW_FILE, "/x.jpg", 0) && wall_no_room); fake_unread = NULL; assert(pi_wall(0) == now && wallpaper_id(true) == WALL_CUSTOM && !global_settings.sloppy_lock_from[0]); remove(WALL_NEW_FILE);
    strcpy((char *)global_settings.sloppy_lock_from, "Bootlogo/Tree.png"); wall_own_changed(1); assert(wallpaper_id(true) == WALL_CUSTOM && wall_own_of(true) == 0); wall_own_trim(); assert(wall_own[0].px); global_settings.sloppy_lock_from[0] = 0; wall_own_changed(1);
    /* both from Files: one copy again, the lock screen's own gone */
    strlcpy(wall_set_path, "/Pictures/dusk.jpg", sizeof wall_set_path); wall_set_pick(2); strlcpy(wall_set_path, "/Pictures/another.jpg", sizeof wall_set_path); for (int i = 0; i < 20; i++) frame(100);   /* another one asked about meanwhile */
    assert(!strcmp((char *)global_settings.sloppy_home_from, "Pictures/dusk.jpg") && !global_settings.sloppy_lock_from[0] && !i_exists(WALL_LOCK_FILE) && !i_exists(WALL_NEW_FILE) && wallpaper_id(true) == WALL_CUSTOM);
    pi_home(); printf("PASS: a wallpaper from your pictures: home and the lock screen each have their own, tried first in the preview; what the other shows never changes, and a picture gone from the card leaves the wallpaper.\n");
}
static void pi_theme_tests(void)
{
    static struct th_theme a; const char *tool0 = start_copy_tool; start_copy_tool = "/bin/sh"; char f[MAX_PATH], g[MAX_PATH];
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); int mine = th_n;
    strcpy((char *)global_settings.sloppy_bootlogo, "Tree.png"); pi_from(false, "000 first.jpg"); global_settings.sloppy_off_from[0] = 0; strcpy((char *)global_settings.sloppy_offlogo, "Night.jpg");
    global_settings.sloppy_home_wallpaper = global_settings.sloppy_lock_wallpaper = WALL_CUSTOM; sr_wall(0x1111); strcpy((char *)global_settings.sloppy_home_from, PIC_SHARED "/One, 50%.jpg");
    assert(th_copy(WALL_CUSTOM_FILE, WALL_LOCK_FILE)); strcpy((char *)global_settings.sloppy_lock_from, "Bootlogo/Tree.png"); wall_own_changed(1); sr_wall(0x2222); uint32_t home = pi_wall(0), lock = pi_wall(1); assert(home != lock);
    th_add_cb(NULL); assert(th_n == mine + 1 && th_list[mine].wall == home && th_list[mine].wall2 == lock); th_read = false; th_load(); a = th_list[mine];
    assert(a.wall == home && a.wall2 == lock && !strcmp(a.from[0], PIC_SHARED "/One, 50%.jpg") && !strcmp(a.from[1], "Bootlogo/Tree.png") && !strcmp(pic_from(a.word[TH_MORE_NW], a.word[0]), PIC_SHARED "/000 first.jpg") && a.named[TH_MORE_NW + 1] && !a.word[TH_MORE_NW + 1][0] && th_now_as(true, true) == mine);
    /* everything otherwise, then the theme: all of it back; and what there was before, back too */
    for (int k = 0; k < 2; k++)
    {
        strcpy((char *)global_settings.sloppy_bootlogo, "*"); global_settings.sloppy_start_from[0] = 0; pi_from(true, "Boat.jpg"); sr_wall(0x3333); uint32_t other = pi_wall(0); strcpy((char *)global_settings.sloppy_home_from, "*");
        if (k) { th_wall_name(f, sizeof f, lock); assert(th_copy(f, WALL_LOCK_FILE)); strcpy((char *)global_settings.sloppy_lock_from, "*"); wall_own_changed(1); } else { global_settings.sloppy_lock_from[0] = 0; remove(WALL_LOCK_FILE); wall_own_changed(1); }
        assert(th_now_as(true, true) < 0); th_apply(mine, false); frame(1500);
        assert(pi_wall(0) == home && pi_wall(1) == lock && !strcmp((char *)global_settings.sloppy_home_from, a.from[0]) && !strcmp((char *)global_settings.sloppy_lock_from, a.from[1]) && pi_is(false, I_PICS "/000 first.jpg") && !global_settings.sloppy_off_from[0] && !strcmp((char *)global_settings.sloppy_bootlogo, "Tree.png") && th_now_as(true, true) == mine);
        assert(th_n == mine + 2 && th_list[mine + 1].wall == other && th_list[mine + 1].wall2 == (k ? lock : 0)); th_apply(mine + 1, false); frame(1500);
        assert(pi_wall(0) == other && pi_wall(wall_own_of(true)) == (k ? lock : other) && pi_has(true, "Boat.jpg") && pi_is(false, NULL)); th_test_no_before();
    }
    /* its picture gone from the shared folder: the one chosen now stays, name and folder both */
    strcpy((char *)global_settings.sloppy_bootlogo, "Boat.jpg"); global_settings.sloppy_start_from[0] = 0; remove(I_PICS "/000 first.jpg"); th_apply(mine, false); frame(1500); assert(!strcmp((char *)global_settings.sloppy_bootlogo, "Boat.jpg") && !global_settings.sloppy_start_from[0]); pi_make(I_PICS "/000 first.jpg", "first", 5); th_test_no_before();
    /* one from 1.6.6: its start picture is the one in Bootlogo, whatever is chosen now; the wallpapers it doesn't name stay */
    remove(TH_17); th_read = false; th_load(); assert(th_n == mine + 1 && th_list[mine].named[0] && !th_list[mine].named[TH_MORE_NW] && !th_list[mine].wall && !th_list[mine].wall2);
    strcpy((char *)global_settings.sloppy_bootlogo, "*"); pi_from(false, "Boat.jpg"); uint32_t h0 = pi_wall(0); th_apply(mine, false); frame(1500); assert(pi_is(false, I_LOGO "/Tree.png") && !global_settings.sloppy_start_from[0] && pi_wall(0) == h0); th_test_no_before();
    /* deleted: both its pictures go with it */
    th_list[mine] = a; assert(th_save()); th_wall_name(f, sizeof f, home); th_wall_name(g, sizeof g, lock); if (!i_exists(f)) assert(th_copy(WALL_CUSTOM_FILE, f)); if (!i_exists(g)) assert(th_copy(WALL_CUSTOM_FILE, g)); th_del_k = mine; th_del_go_cb(NULL); assert(!i_exists(f) && !i_exists(g));
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; start_copy_tool = tool0; pi_home();
    printf("PASS: a theme keeps which folder a picture is from, and home's and the lock screen's wallpaper each; one from 1.6.6 means the old folder.\n");
}
static void pi_shots(const char *dir)
{
    if (!bm_usblogo.data) { pr_usb_read(&bm_usblogo, "usblogo.480x800x16.bmp"); pr_usb_read(&bm_usbclassic, "usbclassic.176x48x16.bmp"); }
    static const struct { int look, step, lang; const char *n; } t[] = { { 0, 0, 0, "dark" }, { 3, 0, 0, "light" }, { 0, 3, 4, "he" }, { 0, 3, 3, "de" } }; char p[MAX_PATH];
    for (int i = 0; i < (int)ARRAYLEN(t); i++) for (int w = 0; w < 5; w++)
    {
        au_apply(t[i].look, t[i].step, t[i].lang); pi_home(); if (w < 2) logo_page(w); else if (w == 4) { usb_screen_page(); frame(500); } else { wallpaper_page(w == 3); frame(500); i_small_all(); }
        frame(500); i_small_all(); frame(200); snprintf(p, sizeof p, "%s/%s-%d-1.ppm", dir, t[i].n, w); shot_now(p);
        lv_obj_scroll_to_y(lv_obj_get_parent(blg.grid), LV_COORD_MAX, LV_ANIM_OFF); frame(200); i_small_all(); snprintf(p, sizeof p, "%s/%s-%d-2.ppm", dir, t[i].n, w); shot_now(p);
        blg_help_cb(NULL); frame(400); snprintf(p, sizeof p, "%s/%s-%d-3.ppm", dir, t[i].n, w); shot_now(p); page_pop(); frame(400);
        i_cell(1); i_opened(); frame(200); snprintf(p, sizeof p, "%s/%s-%d-4.ppm", dir, t[i].n, w); shot_now(p);
    }
    for (int i = 0; i < 4; i++) { au_apply(t[i].look, t[i].step, t[i].lang); pi_home(); appearance_page(); frame(500); snprintf(p, sizeof p, "%s/%s-front.ppm", dir, t[i].n); shot_now(p); }
    au_apply(0, 0, 0); pi_home();
}
/* USB mode's picture: until something is chosen the first in USBlogo, as ever; then what was chosen, and only that */
static const char *pi_usb(void) { static char p[MAX_PATH]; char st[MAX_PATH + 64]; if (!usblogo_source(p, sizeof p, st, sizeof st)) return global_settings.sloppy_usb_classic ? "plug" : "dog"; return p; }
static void pi_usb_settle(void) { for (int i = 0; i < 200; i++) { char p[MAX_PATH], st[MAX_PATH + 64]; if (!logo_again_due && bootlogo_settled && !offlogo_job && !usblogo_job && sl_wall_idle() && usblogo_source(p, sizeof p, st, sizeof st) == usblogo_stamp_is(st)) return; frame(50); } assert(0); }
static void pi_usb_tests(void)
{
    char *from = (char *)global_settings.sloppy_usb_from; uint32_t before = pi_folders(); static struct th_theme a; const char *tool0 = start_copy_tool;
    for (int k = 0; k < 2; k++) { from[0] = 0; global_settings.sloppy_usb_classic = k; assert(!strcmp(pi_usb(), P_USB "/Dog.png") && !strcmp(set_v_usb(), "Your picture")); }   /* tapped before it had an effect: still theirs */
    global_settings.sloppy_usb_classic = 0; usb_screen_page(); frame(400); i_small_all();
    assert(blp.usb && blp.own == 1 && blp.n == 7 && i_ticked() == pi_at(3, "Dog.png") && has_text(pages[npages - 1], "first picture in USBlogo") && !strcmp(pi_usb(), P_USB "/Dog.png"));
    pr_set = global_settings; i_cell(0); i_opened(); page_pop(); frame(400); pr_unchanged("looking at USB mode's pictures");
    pi_pick(0); assert(!strcmp(pi_usb(), "dog") && i_ticked() == 0 && !strcmp(set_v_usb(), "Gabagool")); usblogo_take(); assert(!sl_usb_picture);
    pi_pick(1); assert(!strcmp(pi_usb(), "plug") && i_ticked() == 1 && !strcmp(set_v_usb(), "Classic")); usblogo_take(); assert(!sl_usb_picture);
    pi_pick(pi_at(0, "000 first.jpg")); assert(!strcmp(pi_usb(), I_PICS "/000 first.jpg") && i_ticked() == pi_at(0, "000 first.jpg")); usblogo_take(); assert(sl_usb_picture); usblogo_let_go();
    i_cell(1); i_opened(); pr_press(); assert(pv.what == PV_USB && !sl_usb_picture && pv_usb_px); pr_tap(W / 2, 300); pr_wait(300); assert(!pv_shown()); pi_home();
    logo_again(); pi_usb_settle(); usblogo_take(); assert(sl_usb_picture); usblogo_let_go();
    remove(I_PICS "/000 first.jpg"); assert(!strcmp(pi_usb(), "plug")); logo_again(); pi_usb_settle(); usblogo_take(); assert(!sl_usb_picture); pi_make(I_PICS "/000 first.jpg", "first", 5); assert(!strcmp(pi_usb(), I_PICS "/000 first.jpg"));
    /* in a theme, there and back; one saved before this leaves it alone */
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; th_load(); int mine = th_n; start_copy_tool = "/bin/sh"; th_add_cb(NULL); th_read = false; th_load(); a = th_list[mine]; assert(a.named[TH_USB] && !strcmp(a.word[TH_USB], PIC_SHARED "/000 first.jpg"));
    strcpy(from, "*"); global_settings.sloppy_usb_classic = 0; assert(th_now_as(true, true) < 0); th_apply(mine, false); frame(1500); assert(!strcmp(pi_usb(), I_PICS "/000 first.jpg") && global_settings.sloppy_usb_classic == 1); pi_usb_settle(); usblogo_take(); assert(sl_usb_picture); usblogo_let_go(); th_test_no_before();
    remove(TH_17); th_read = false; th_load(); strcpy(from, "*"); th_apply(mine, false); frame(1500); assert(!strcmp(pi_usb(), "plug")); th_test_no_before();
    remove(TH_FILE); remove(TH_MORE); remove(TH_17); th_read = false; start_copy_tool = tool0; from[0] = 0; global_settings.sloppy_usb_classic = 0; assert(pi_folders() == before); pi_home();
    printf("PASS: USB mode's picture: the first in USBlogo until something is chosen; then the dog, the plug or the picture chosen, whatever is in the folder; in themes too.\n");
}
/* The wallpapers of the player's own: a tap opens it large, only Done chooses it, and the page is where it was */
static int pi_own(int id) { for (int i = 1; i <= blp.own; i++) if (blp_wall_id(i) == id) return i; return -1; }
static void pi_swipe(int y) { touch_at(4, y, true); for (int i = 1; i <= 6; i++) touch_at(4 + 70 * i, y, true); touch_at(424, y, false); }
static int pi_y(int i) { return lv_obj_get_scroll_y(lv_obj_get_child(pages[i], 1)); }
static void pi_scroll(int i, int y) { lv_obj_t *b = lv_obj_get_child(pages[i], 1); lv_obj_update_layout(b); lv_obj_scroll_to_y(b, y, LV_ANIM_OFF); }
static void pi_own_tests(void)
{
    test_card_walls(); wall_card_missing = 0;
    for (int k = 0; k < 4; k++)
    {
        bool lock = k & 1, hub = k & 2; int *set = lock ? &global_settings.sloppy_lock_wallpaper : &global_settings.sloppy_home_wallpaper; *set = 7;
        appearance_reload((void *)2); frame(700); pi_home(); system_page(); frame(400); pi_scroll(1, 300); appearance_page(); frame(400); pi_scroll(2, 500); int under = pi_y(2);
        if (!hub) { if (lock) lock_player_page(); else home_style_page(); frame(400); pi_scroll(3, 200); }
        card_row_open(hub ? (lock ? 0x20044 : 0x20043) : lock ? 0x20007 : 0x20006); frame(400); i_small_all(); int n = npages, mid = n > 4 ? pi_y(3) : 0;
        assert(n == (hub ? 4 : 5) && i_ticked() == pi_own(7) && blp.own == 20);
        for (int i = 1; i <= blp.own; i++) { pi_scroll(n - 1, lv_obj_get_y(blg.cell[i].box)); frame(50); i_small_all(); assert(blg.cell[i].state == BLG_READY); }
        int at = pi_own(WALL_CARD + 9); pi_scroll(n - 1, 1400); int y = pi_y(n - 1); assert(y > 900);
        pr_set = global_settings; i_cell(at); i_opened(); assert(blp.state == BLP_SHOWN && blp.px && find_label(pages[npages - 1], sl_tr("Hedgehog"))); page_pop(); frame(400); pr_unchanged("a wallpaper looked at"); assert(pi_y(n - 1) == y);
        i_cell(pi_own(8)); pr_press(); assert(pv.n == 1 && pv.ids[0] == 8 && wallpaper_id(lock) == 8); pr_tap(W / 2, 200); pr_wait(300); assert(!pv_shown()); pr_unchanged("a wallpaper tried large"); page_pop(); frame(400);
        i_cell(at); i_opened(); i_done(); pr_wait(900); assert(*set == WALL_CARD + 9 && npages == n && blg.page == pages[n - 1] && i_ticked() == at);
        if (pi_y(n - 1) != y || pi_y(1) != 300 || pi_y(2) != under || (n > 4 && pi_y(3) != mid)) { printf("places: %d %d %d, wanted 300 %d %d\n", pi_y(1), pi_y(2), pi_y(n - 1), under, y); assert(0); }
        /* and back out by the finger, each where it was */
        while (npages > 1) { int m = npages, want = pi_y(m - 2); pi_swipe(400); frame(500); assert(npages == m - 1); if (npages > 1) assert(pi_y(npages - 1) == want); }
        system_page(); frame(400); assert(pi_y(1) == 0); pi_home();
    }
    global_settings.sloppy_home_wallpaper = 7; global_settings.sloppy_lock_wallpaper = 8; appearance_reload((void *)2); frame(700); pi_home();
    for (int i = 0; i < (int)ARRAYLEN(wall_card_file); i++) { char f[MAX_PATH]; snprintf(f, sizeof f, WALL_CARD_DIR "%s.rgb565", wall_card_file[i]); remove(f); } wall_card_missing = 0;   /* a card without them again */
    printf("PASS: a wallpaper opens large and only Done chooses it; every page under it, and the page itself, is where it was, also after the choice; opened again it is at the top.\n");
}
/* Every row of Settings and Customization: in, back by the arrow and by the finger, and the page is where it was */
static void pi_place_tests(void)
{
    int rows = 0;
    for (int hub = 0; hub < 2; hub++) for (int tiles = 0; tiles < 2; tiles++)
    {
        global_settings.sloppy_settings_tiles = tiles; pi_home(); if (hub) appearance_page(); else system_page(); frame(500);
        const struct set_entry *e = hub ? set_custom_entries : set_entries; int n = hub ? (int)ARRAYLEN(set_custom_entries) : (int)ARRAYLEN(set_entries);
        for (int i = 0; i < n; i++)
        {
            int y = 150 + 37 * i; pi_scroll(1, y); y = pi_y(1); card_row_open(e[i].act); frame(500); if (npages < 3) { if (acts_open_now) { acts_close(); frame(500); } continue; }
            if (i & 1) page_pop(); else pi_swipe(500); frame(600); while (npages > 2) { page_pop(); frame(400); }
            if (pi_y(1) != y) { printf("%s: %d, was %d\n", e[i].name, pi_y(1), y); assert(0); } rows++;
        }
    }
    global_settings.sloppy_settings_tiles = 0; pi_home(); printf("PASS: back from %d pages of Settings and Customization, the page under is where it was.\n", rows);
}
/* Settings search: a screenful at once, the rest after it, a letter in between starts it over; and a value whole beside a short name */
static int pi_rows(void) { lv_obj_t *g = lv_obj_get_child(sq_body, 0); return g ? (int)lv_obj_get_child_count(g) : 0; }
static void pi_search_tests(void)
{
    pi_home(); settings_search_page(); int first = pi_rows(); assert(sq_set_next > 0 && sq_set_next < (int)ARRAYLEN(sq_settings)); for (int i = 0; i < 80; i++) frame(40); int all = pi_rows(); assert(!sq_set_next && all > 2 * first && lv_obj_get_child_count(sq_body) == 1);
    sq_add("s"); for (int i = 0; i < 80 && !sq_set_next; i++) frame(20); assert(sq_set_next); sq_add("p"); sq_add("d"); sq_add("i"); sq_add("f"); for (int i = 0; i < 40; i++) frame(40); int few = pi_rows(); assert(!strcmp(sq_text, "spdif") && !sq_set_next && few < first);
    while (sq_text[0]) sq_backspace(); for (const char *c = "charge only"; *c; c++) sq_add((char[]){ *c, 0 }); for (int i = 0; i < 40; i++) frame(40); assert(find_label(sq_body, sl_tr("What the cable does")));
    while (sq_text[0]) sq_backspace(); for (int i = 0; i < 80; i++) frame(40); assert(pi_rows() == all); pi_home(); settings_search_page(); page_pop(); frame(500); pi_home();
    lv_obj_t *p, *body = page_new("Test", &p), *g = set_group(body, NULL), *r = set_link(g, LV_SYMBOL_KEYBOARD, 0, "Keyboards", "English, Hebrew", NULL, NULL); page_push(p); frame(400);
    lv_obj_t *v = lv_obj_get_child(r, 1); assert(!strcmp(lv_label_get_text(v), "English, Hebrew") && lv_obj_get_width(v) >= set_text_w("English, Hebrew", &ss_regular_18)); pi_home();
    printf("PASS: Settings search shows %d rows at once and all %d after; a letter typed meanwhile is searched, \"charge only\" is found, and a value beside a short name is whole.\n", first, all);
}
static void pi_tests(void)
{
    static struct user_settings was; was = global_settings; const char *root0 = bootlogo_root, *dir = getenv("SLOPPY_PICS_SHOTS"); bool set0 = bootlogo_settled;
    bootlogo_root = FAKE_CARD; bootlogo_settled = true; mkdir(FAKE_CARD); pi_clear(); remove(SG_LIST);
    global_settings.sloppy_start_from[0] = global_settings.sloppy_off_from[0] = global_settings.sloppy_usb_from[0] = 0; au_apply(0, 0, 0); pi_home();
    pi_update_tests(); if (dir) pi_shots(dir); pi_card_tests(); pi_list_tests(); pi_moved_tests(); pi_choices_tests(); pi_wall_tests(); pi_theme_tests(); pi_usb_tests(); pi_own_tests(); pi_place_tests(); pi_search_tests();
    /* the pages' words, in every language at two sizes */
    for (int big = 0; big < 2; big++) for (int lang = 0; lang <= SL_LANG_LAST; lang++) for (int w = 1; w <= 3; w++)
    {
        au_apply(big, big * 3, lang); pi_home(); logo_page_for(false, w); frame(400); i_small_all(); au_check("your pictures, a wallpaper"); assert(!au_screen_findings);
        blg_help_cb(NULL); frame(400); au_check("your pictures, your own"); assert(!au_screen_findings); page_pop(); frame(400); i_cell(1); i_opened(); au_check("your pictures, large"); assert(!au_screen_findings); pi_home();
    }
    pi_clear(); remove(WALL_CUSTOM_FILE); remove(WALL_LOCK_FILE); wall_own_changed(0); wall_own_changed(1);
    remove(BOOTLOGO_CACHE); remove(BOOTLOGO_STAMP); remove(OFFLOGO_CACHE); remove(OFFLOGO_STAMP);
    global_settings = was; bootlogo_root = root0; bootlogo_settled = set0; sl_text_step = global_settings.sloppy_text_size; appearance_reload((void *)2); frame(700); pi_home();
}
