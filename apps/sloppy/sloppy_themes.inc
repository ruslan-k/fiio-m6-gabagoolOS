/* Themes: how all of GabagoolOS looks, put on in one tap. Theme 1 is a new
 * player's look, Zule the black and pink one; the plus saves the current look
 * (themes.txt). Nothing that isn't in Customization changes. */

struct th_field { const char *key; void *p; int max; bool is_bool; };
/* max: the highest value the setting takes (settings_list.c); a file may hold anything */
#define TH_F(k, f, m) { k, &global_settings.f, m, false }
#define TH_B(k, f) { k, &global_settings.f, 1, true }
static const struct th_field th_fields[] = {
    TH_F("colours", sloppy_theme, 6), TH_F("navy", sloppy_theme_navy, 1), TH_F("home", sloppy_home_style, 2),
    TH_F("accent", sloppy_accent_color, 0xffffff), TH_F("wallcolour", sloppy_wall_color, 0xffffff),
    TH_F("homewall", sloppy_home_wallpaper, WALL_LAST), TH_F("lockwall", sloppy_lock_wallpaper, WALL_LAST),
    TH_F("lockart", sloppy_lock_player, 3), TH_F("vinyl", sloppy_np_vinyl, 1), TH_F("npbutton", sloppy_np_button, 3),
    TH_F("board", sloppy_board_look, 2), TH_F("npstyle", sloppy_np_style, 3), TH_F("npink", sloppy_np_cover_ink, 1),
    TH_F("npstatus", sloppy_np_status, 1), TH_F("npalbum", sloppy_np_album, 1), TH_F("lyricscolour", sloppy_lyrics_color, 5),
    TH_F("lyricssize", sloppy_lyrics_size, 3), TH_F("text", sloppy_text_size, 3), TH_F("coverflow", sloppy_cf_vertical, 2),
    TH_F("holiday", sloppy_holiday, 1), TH_F("settings", sloppy_settings_tiles, 1), TH_B("skull", sloppy_skull_icon),
    TH_B("usbclassic", sloppy_usb_classic), TH_F("bigicons", sloppy_big_icons, 1), TH_F("album", sloppy_album_layout, 1),
    TH_F("corners", sloppy_round_corners, 1), TH_F("clock", sloppy_clock_pos, 2),
    TH_F("shape", sloppy_corner_shape, 2), TH_F("tileround", sloppy_tile_round, 1),
    /* since 1.6.6. Ours, and themes saved before, name none of these: they stay as you have them (TH_ASIS) */
    TH_F("panel", sloppy_panel, 1), TH_F("powermenu", sloppy_power_sheet, 1), TH_F("npswipe", sloppy_np_side, 1),
    TH_F("saver", sloppy_saver, 4), TH_F("appsfolder", sloppy_apps_folder, 1), TH_F("star", sloppy_love_star, 1),
    TH_B("nolock", sloppy_lock_off), TH_F("offscreen", sloppy_off_screen, 1),
    /* since 1.7. The first is how something looks: blocks in ours and in older ones. The rest stay as you have them */
    TH_F("choices", sloppy_choices, 3),
    TH_F("notes", sloppy_notifications, 1), TH_F("percent", battery_display, 1),
    TH_F("badges", sloppy_album_badges, 1), TH_F("noartist", sloppy_album_no_artist, 1),
    TH_F("homepull", sloppy_home_pull, 1),
};
#define TH_NF ((int)ARRAYLEN(th_fields))
#define TH_OLD_NF 27                     /* what 1.6.5 has: up to "clock" */
#define TH_BASE_NF 29                    /* what themes.txt has: up to "tileround"; the next are in themes-more.txt */
#define TH_MORE_NF 37                    /* what that has: up to "offscreen"; the rest is in themes-17.txt */
#define TH_ASIS (-1)
#define TH_ASIS8 TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS
#define TH_NEW 0, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS, TH_ASIS
/* and by name: the start picture, the turn-off picture, the panel's shortcuts in order */
static const struct { const char *key; unsigned char *p; int size; } th_words[] = {
    { "startpic", global_settings.sloppy_bootlogo, sizeof global_settings.sloppy_bootlogo },
    { "offpic", global_settings.sloppy_offlogo, sizeof global_settings.sloppy_offlogo },
    { "shortcuts", global_settings.sloppy_qp_tiles, sizeof global_settings.sloppy_qp_tiles },
    /* since the shared picture folder: the first two when they come from another folder than their own; empty: they don't */
    { "startfrom", global_settings.sloppy_start_from, sizeof global_settings.sloppy_start_from },
    { "offfrom", global_settings.sloppy_off_from, sizeof global_settings.sloppy_off_from },
    { "usbfrom", global_settings.sloppy_usb_from, sizeof global_settings.sloppy_usb_from },   /* USB mode's own, whole */
};
#define TH_USB 5
#define TH_MORE_NW 3                     /* what themes-more.txt has; the rest is in themes-17.txt */
#define TH_NW ((int)ARRAYLEN(th_words))
#define TH_WORD 160
/* the lists since 1.7: the Music page's order, and the places hidden there, on the home and on Zule's */
enum { TH_MUSIC, TH_HIDE_MUSIC, TH_HIDE_APPS, TH_HIDE_ZULE, TH_NL };
static const char *const th_lists[TH_NL] = { "music", "hidemusic", "hideapps", "hidezule" };
#define TH_LIST (32 * 3)
#define TH_OWN_MAX 12
#define TH_MAX 18                        /* the five of ours, twelve kept and what you had before */
#define TH_ADDONS 12                     /* and the first of the add-ons' (each has its own page too) */
#define TH_FILE ROCKBOX_DIR "/gabagool/themes.txt"
#define TH_MAGIC "SLT1\n"

/* A theme of your own keeps the home's tiles and app order too, and which
 * places are hidden; Theme 1 and Zule keep none.
 * In themes.txt: tiles=<id>.<size>.<live>;... apps=<id>.<id>... zule=...
 * Beside it themes-more.txt, the same kind of line: is=<th_is> and what 1.6.5 would drop when it saves
 * (it never touches this file, so going back and updating again loses nothing). A picture's name has %XX
 * for what would end it. And themes-17.txt, for what 1.6.6 would drop from that one, written the same way;
 * wall= is the number of your wallpaper picture, whose copy is themes/<number>.rgb565, lockwall2= the lock
 * screen's own, wallfrom= and lockfrom= the files they were made of, and what a later
 * version wrote there is written back as it was. Its line on=<8 hex> is no theme: th_on_print. */
#define TH_TILES (TL_COUNT * 10)
struct th_theme { char name[24], addon[41]; int v[TH_NF]; bool ours; char tiles[TH_TILES], apps[HA_N * 3 + 1], zule[ZP_N * 3 + 1];
                  uint32_t is; bool named[TH_NW]; char word[TH_NW][TH_WORD];
                  char list[TH_NL][TH_LIST]; uint32_t wall, wall2; char from[2][TH_WORD];
                  uint8_t sooner;        /* Show my picture sooner: 0 not said, 1 off, 2 on */
                  char *rest; };         /* what themes-17.txt says that this version doesn't know */
#define TH_MORE ROCKBOX_DIR "/gabagool/themes-more.txt"
#define TH_MORE_MAGIC "SLM1\n"
#define TH_17 ROCKBOX_DIR "/gabagool/themes-17.txt"
#define TH_17_MAGIC "SLN1\n"
#define TH_WALLS ROCKBOX_DIR "/gabagool/themes"
#define TH_LINE LV_MAX(640 + TH_TILES + (HA_N + ZP_N) * 3, 400 + (TH_NW + 2) * 3 * TH_WORD)
#define TH_FILE_MAX (TH_MAX * TH_LINE)
static char *th_file;                    /* the file, only while it is read or written (th_room) */
/* in th_fields' order */
static const int th_one[TH_NF] = { 0, 0, 1, 15953779, 5846868, 7, 8, 1, 1, 0, 0, 3, 0, 0, 0, 0, 1, 2, 0, 1, 0, 1, 0, 1, 0, 1, 0, 2, 1, TH_ASIS8, TH_NEW };
static const int th_zule[TH_NF] = { 3, 0, 2, 0x72d8cd, 0x053a4f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 1, TH_ASIS8, TH_NEW };
/* the comic ones: Theme 1 with their own colours */
static const struct { const char *name; int colours; } th_comic[] = { { "Night watch", 4 }, { "Bold panels", 5 }, { "Highlighter", 6 } };
static struct th_theme th_list[TH_MAX + TH_ADDONS];   /* ours, the add-ons', then yours */
static int th_n, th_nadd;
static bool th_read;
static bool th_unread;                  /* a list on the card wasn't read, though it may be there: nothing is saved over it, and it's read again */
static uint32_t th_on_print;             /* all of the look as a theme left it (th_print), when what was there before is kept; else 0 */

/* what you had when a theme was put on, if no theme of yours had it: always the last, so it is the one 1.6.6
 * leaves out when there are more than it has room for */
#define TH_BEFORE "What you had before"
static bool th_is_before(const struct th_theme *t) { return !t->ours && !t->addon[0] && !strcmp(t->name, TH_BEFORE); }
static const char *th_name(const struct th_theme *t) { return t->ours || th_is_before(t) ? sl_tr(t->name) : t->name; }
/* what a theme's miniature needs by name: the home's corners and its tiles' */
static int th_field(const int *v, const char *key)
{
    for (int i = 0; i < TH_NF; i++) if (!strcmp(th_fields[i].key, key)) return v[i];
    return 0;
}
static int th_get(int i) { return th_fields[i].is_bool ? *(bool *)th_fields[i].p : *(int *)th_fields[i].p; }
static void th_set(int i, int v)
{
    if (v < 0) return;                   /* TH_ASIS */
    if (th_fields[i].is_bool) *(bool *)th_fields[i].p = v != 0;
    else *(int *)th_fields[i].p = v;
}
/* a picture's name in a line of the file, and back */
static int th_word_out(char *out, size_t n, const char *w)
{
    size_t len = 0;
    if (n) out[0] = '\0';
    for (; *w && len + 4 < n; w++)
        len += (size_t)snprintf(out + len, n - len, strchr(",%", *w) || (unsigned char)*w < 32 ? "%%%02X" : "%c", (unsigned char)*w);
    return (int)len;
}
static void th_word_in(char *out, size_t n, const char *w)
{
    size_t len = 0;
    for (; *w && len + 1 < n; w++)
    {
        unsigned c;
        if (*w == '%' && isxdigit((unsigned char)w[1]) && isxdigit((unsigned char)w[2]) && sscanf(w + 1, "%2x", &c) == 1 && c)
        {
            out[len++] = (char)c;
            w += 2;
        }
        else out[len++] = *w;
    }
    out[len] = '\0';
}
/* one theme's line, "name<tab>key=value,...", taken apart in place; what makes no sense is Theme 1's */
static char th_unknown[641];             /* the last line's, for th_load_more */
static bool th_line(char *line, struct th_theme *t)
{
    char *tab = strchr(line, '\t');
    if (!tab || tab == line) return false;
    *tab = '\0';
    memset(t, 0, sizeof *t);
    strlcpy(t->name, line, sizeof t->name);
    memcpy(t->v, th_one, sizeof th_one);   /* a setting added since: Theme 1's */
    th_unknown[0] = '\0';
    for (char *kv = tab + 1, *end; kv && *kv; kv = end)
    {
        end = strchr(kv, ',');
        if (end) *end++ = '\0';
        char *eq = strchr(kv, '='), *stop;
        if (!eq) continue;
        *eq++ = '\0';
        bool known = !strcmp(kv, "is") || !strcmp(kv, "wall") || !strcmp(kv, "sooner") ||
                     !strcmp(kv, "lockwall2") || !strcmp(kv, "wallfrom") || !strcmp(kv, "lockfrom");
        for (int i = 0; i < TH_NF; i++) known |= !strcmp(kv, th_fields[i].key);
        for (int i = 0; i < TH_NL; i++) known |= !strcmp(kv, th_lists[i]);
        for (int i = 0; i < TH_NW; i++) known |= !strcmp(kv, th_words[i].key);
        size_t had = strlen(th_unknown);
        if (!known && had + strlen(kv) + strlen(eq) + 3 <= sizeof th_unknown)
            snprintf(th_unknown + had, sizeof th_unknown - had, ",%s=%s", kv, eq);
        for (int i = 0; i < TH_NF; i++)
            if (!strcmp(kv, th_fields[i].key))
            {
                long v = strtol(eq, &stop, 10);
                if (stop != eq && v >= 0 && v <= th_fields[i].max) t->v[i] = (int)v;
            }
        for (int i = 0; i < TH_NW; i++)
            if (!strcmp(kv, th_words[i].key))
            {
                th_word_in(t->word[i], (size_t)th_words[i].size, eq);
                t->named[i] = true;
            }
        for (int i = 0; i < TH_NL; i++) if (!strcmp(kv, th_lists[i])) strlcpy(t->list[i], eq, TH_LIST);
        if (!strcmp(kv, "wall")) t->wall = (uint32_t)strtoul(eq, NULL, 16);
        if (!strcmp(kv, "lockwall2")) t->wall2 = (uint32_t)strtoul(eq, NULL, 16);
        if (!strcmp(kv, "wallfrom")) th_word_in(t->from[0], sizeof t->from[0], eq);
        if (!strcmp(kv, "lockfrom")) th_word_in(t->from[1], sizeof t->from[1], eq);
        if (!strcmp(kv, "sooner")) t->sooner = *eq == '1' ? 2 : 1;
        if (!strcmp(kv, "is")) t->is = (uint32_t)strtoul(eq, NULL, 16);
        if (!strcmp(kv, "tiles")) strlcpy(t->tiles, eq, sizeof t->tiles);
        if (!strcmp(kv, "apps")) strlcpy(t->apps, eq, sizeof t->apps);
        if (!strcmp(kv, "zule")) strlcpy(t->zule, eq, sizeof t->zule);
    }
    return true;
}
/* an add-on's theme.txt: one line as in themes.txt */
static bool th_from_addon(const char *id, struct th_theme *t)
{
    char b[4097];
    struct sl_addon a;
    if (!sl_addon_get(id, &a) || a.kind != SL_ADDON_THEME || sl_addon_text(id, "theme.txt", b, sizeof b) <= 0) return false;
    b[strcspn(b, "\r\n")] = '\0';
    if (!th_line(b, t)) return false;
    strlcpy(t->name, a.name, sizeof t->name);      /* the name it was checked under, plain text */
    size_t n = strlen(t->name), c = n;
    while (c && ((unsigned char)t->name[c - 1] & 0xc0) == 0x80) c--;    /* cut inside a letter: that letter goes */
    if (c && n == sizeof t->name - 1 && (unsigned char)t->name[c - 1] >= 0xc0) t->name[c - 1] = '\0';
    strlcpy(t->addon, id, sizeof t->addon);
    memset(t->named, 0, sizeof t->named);          /* your pictures and shortcuts are yours, and so is the rest since 1.6.6 */
    for (int i = TH_BASE_NF; i < TH_NF; i++) if (th_one[i] < 0) t->v[i] = TH_ASIS;
    memset(t->list, 0, sizeof t->list);
    t->wall = t->wall2 = 0;
    t->sooner = 0;
    return true;
}
/* which theme a line of themes-more.txt or themes-17.txt is about: its name and what 1.6.5 keeps of it, so another one that
 * was given the same name there gets nothing of the old one's */
static uint32_t th_is(const struct th_theme *t)
{
    uint32_t h = 2166136261u;
    for (const char *c = t->name; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
    for (int i = 0; i < TH_OLD_NF; i++)
        for (int k = 0; k < 32; k += 8) h = (h ^ ((unsigned)t->v[i] >> k & 255)) * 16777619u;
    return h;
}
/* room for it, 70 KB that aren't held all the time; false: no memory */
static bool th_room(void) { return (th_file = malloc(TH_FILE_MAX)) != NULL; }
static void th_room_free(void) { free(th_file); th_file = NULL; }
/* a whole list into th_file: how much, or -1; only one that isn't on the card, with the card there, is none */
static ssize_t th_list_read(const char *name)
{
    int fd = open(name, O_RDONLY);
    bool none = fd < 0 && errno == ENOENT && dir_exists(ROCKBOX_DIR);
    ssize_t got = fd >= 0 ? read(fd, th_file, (size_t)TH_FILE_MAX - 1) : -1;
    if (fd >= 0) close(fd);
    if (got < 0 && !none) { th_unread = true; sl_log("themes: %s could not be read", name); }
    return got;
}
static void th_load_more(bool since17)
{
    static struct th_theme m;
    ssize_t got = th_list_read(since17 ? TH_17 : TH_MORE);
    if (got < 5 || strncmp(th_file, since17 ? TH_17_MAGIC : TH_MORE_MAGIC, 5)) return;
    th_file[got] = '\0';
    for (char *line = th_file + 5, *next; line && *line; line = next)
    {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        if (since17 && !strncmp(line, "on=", 3)) th_on_print = (uint32_t)strtoul(line + 3, NULL, 16);
        if (!th_line(line, &m)) continue;
        for (int k = 0; k < th_n; k++)
        {
            struct th_theme *t = &th_list[k];
            if (t->ours || t->addon[0] || strcmp(t->name, m.name) || th_is(t) != m.is) continue;
            if (since17)
            {
                memcpy(&t->v[TH_MORE_NF], &m.v[TH_MORE_NF], (TH_NF - TH_MORE_NF) * sizeof t->v[0]);
                memcpy(t->list, m.list, sizeof t->list);
                memcpy(&t->named[TH_MORE_NW], &m.named[TH_MORE_NW], (TH_NW - TH_MORE_NW) * sizeof t->named[0]);
                memcpy(t->word[TH_MORE_NW], m.word[TH_MORE_NW], (TH_NW - TH_MORE_NW) * sizeof t->word[0]);
                t->wall = m.wall;
                t->wall2 = m.wall2;
                memcpy(t->from, m.from, sizeof t->from);
                t->sooner = m.sooner;
                free(t->rest);
                t->rest = th_unknown[0] ? strdup(th_unknown) : NULL;
                continue;
            }
            memcpy(&t->v[TH_OLD_NF], &m.v[TH_OLD_NF], (TH_MORE_NF - TH_OLD_NF) * sizeof t->v[0]);
            memcpy(t->named, m.named, TH_MORE_NW * sizeof t->named[0]);
            memcpy(t->word, m.word, TH_MORE_NW * sizeof t->word[0]);
        }
    }
}
static void th_load(void)
{
    if (th_read && !th_unread) return;
    th_read = true;
    th_unread = !th_room();                  /* as a list that can't be read: tried again, and never saved over */
    th_n = 0;
    th_on_print = 0;
    for (int k = 0; k < TH_MAX + TH_ADDONS; k++) { free(th_list[k].rest); th_list[k].rest = NULL; }
    strlcpy(th_list[th_n].name, "Theme 1", sizeof th_list[0].name);
    memcpy(th_list[th_n].v, th_one, sizeof th_one); th_list[th_n++].ours = true;
    strlcpy(th_list[th_n].name, "Zule", sizeof th_list[0].name);
    memcpy(th_list[th_n].v, th_zule, sizeof th_zule); th_list[th_n++].ours = true;
    for (int k = 0; k < (int)ARRAYLEN(th_comic); k++)
    {
        strlcpy(th_list[th_n].name, th_comic[k].name, sizeof th_list[0].name);
        memcpy(th_list[th_n].v, th_one, sizeof th_one);
        th_list[th_n].v[0] = th_comic[k].colours;   /* colours */
        th_list[th_n].v[2] = 0;                     /* home: the cards, outlined, on true black */
        th_list[th_n].v[8] = 0;                     /* Now Playing: the cover, its title in their face */
        th_list[th_n].v[11] = 1;                    /* Classic: the cover above their own panel */
        th_list[th_n].v[4] = 0x000000;              /* the home and the lock screen true black: one colour, black */
        th_list[th_n].v[5] = th_list[th_n].v[6] = WALL_COLOR;
        th_list[th_n++].ours = true;
    }
    th_nadd = 0;
    struct sl_addon *all = malloc(SL_ADDON_MAX * sizeof *all);
    int na = all ? sl_addon_list(all, SL_ADDON_MAX) : 0;
    for (int k = 0; k < na && th_nadd < TH_ADDONS; k++)
        if (all[k].kind == SL_ADDON_THEME && th_from_addon(all[k].id, &th_list[th_n])) { th_n++; th_nadd++; }
    free(all);
    char *b = th_file;
    if (!b) { sl_log("themes: no memory to read them"); return; }
    ssize_t got = th_list_read(TH_FILE);
    if (got < 5 || strncmp(b, TH_MAGIC, 5)) { th_room_free(); return; }
    b[got] = '\0';
    for (char *line = b + 5, *next; line && *line && th_n < TH_MAX + th_nadd; line = next)
    {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        if (th_line(line, &th_list[th_n])) th_n++;
    }
    th_load_more(false);
    th_load_more(true);
    th_room_free();
}
static bool th_write(const char *name, int len)
{
    char tmp[MAX_PATH];
    if (th_unread || len >= TH_FILE_MAX) return false;
    mkdir(ROCKBOX_DIR "/gabagool");
    snprintf(tmp, sizeof tmp, "%s.tmp", name);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = write(fd, th_file, len) == len;
    if (ok) ok = fsync(fd) == 0;
    if (close(fd) < 0) ok = false;
    if (!ok || rename(tmp, name) < 0) { remove(tmp); return false; }
    return true;
}
static int th_words_out(char *b, int len, const struct th_theme *t, int i, int end)
{
    for (; i < end; i++)
        if (t->named[i])
        {
            len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",%s=", th_words[i].key);
            len += th_word_out(b + len, (size_t)TH_FILE_MAX - len, t->word[i]);
        }
    return len;
}
static bool th_save_more(void)
{
    char *b = th_file;
    int len = snprintf(b, (size_t)TH_FILE_MAX, "%s", TH_MORE_MAGIC);
    for (int k = 0; k < th_n; k++)
    {
        const struct th_theme *t = &th_list[k];
        if (t->ours || t->addon[0]) continue;
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "%s\tis=%08x", t->name, (unsigned)th_is(t));
        for (int i = TH_OLD_NF; i < TH_MORE_NF; i++)
            if (t->v[i] >= 0) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",%s=%d", th_fields[i].key, t->v[i]);
        len = th_words_out(b, len, t, 0, TH_MORE_NW);
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "\n");
        if (len >= TH_FILE_MAX) return false;
    }
    return th_write(TH_MORE, len);
}
static int th_word_put(char *b, int len, const char *key, const char *w)
{
    len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",%s=", key);
    return len + th_word_out(b + len, (size_t)TH_FILE_MAX - len, w);
}
static bool th_save_17(void)
{
    char *b = th_file;
    int len = snprintf(b, (size_t)TH_FILE_MAX, "%son=%08x\n", TH_17_MAGIC, (unsigned)th_on_print);
    for (int k = 0; k < th_n; k++)
    {
        const struct th_theme *t = &th_list[k];
        if (t->ours || t->addon[0]) continue;
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "%s\tis=%08x", t->name, (unsigned)th_is(t));
        for (int i = TH_MORE_NF; i < TH_NF; i++)
            if (t->v[i] >= 0) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",%s=%d", th_fields[i].key, t->v[i]);
        for (int i = 0; i < TH_NL; i++)
            if (t->list[i][0]) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",%s=%s", th_lists[i], t->list[i]);
        len = th_words_out(b, len, t, TH_MORE_NW, TH_NW);
        if (t->wall) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",wall=%08x", (unsigned)t->wall);
        if (t->wall2) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",lockwall2=%08x", (unsigned)t->wall2);
        if (t->from[0][0]) len = th_word_put(b, len, "wallfrom", t->from[0]);
        if (t->from[1][0]) len = th_word_put(b, len, "lockfrom", t->from[1]);
        if (t->sooner) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",sooner=%d", t->sooner - 1);
        if (t->rest) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "%s", t->rest);
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "\n");
        if (len >= TH_FILE_MAX) return false;
    }
    return th_write(TH_17, len);
}
static bool th_save_all(void)
{
    if (!th_save_more() || !th_save_17()) return false;
    char *b = th_file;
    int len = snprintf(b, (size_t)TH_FILE_MAX, "%s", TH_MAGIC);
    for (int k = 0; k < th_n; k++)
    {
        if (th_list[k].ours || th_list[k].addon[0]) continue;
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "%s\t", th_list[k].name);
        for (int i = 0; i < TH_BASE_NF; i++)
            len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "%s%s=%d", i ? "," : "", th_fields[i].key, th_list[k].v[i]);
        if (th_list[k].tiles[0]) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",tiles=%s", th_list[k].tiles);
        if (th_list[k].apps[0]) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",apps=%s", th_list[k].apps);
        if (th_list[k].zule[0]) len += snprintf(b + len, (size_t)TH_FILE_MAX - len, ",zule=%s", th_list[k].zule);
        len += snprintf(b + len, (size_t)TH_FILE_MAX - len, "\n");
        if (len >= TH_FILE_MAX) return false;
    }
    return th_write(TH_FILE, len);
}
static bool th_save(void)
{
    bool ok = th_room() && th_save_all();
    th_room_free();
    return ok;
}
/* the home's layout as it is now: the tiles from their file (written at
 * every change), the two orders from memory */
static void th_order_text(char *out, size_t n, const uint8_t *order, int count)
{
    size_t len = 0;
    out[0] = '\0';
    for (int i = 0; i < count && len + 4 < n; i++)
        len += (size_t)snprintf(out + len, n - len, "%s%d", i ? "." : "", order[i]);
}
/* the places hidden in a list, "-" for none */
static void th_hide_text(char *out, const bool *hidden, int count)
{
    size_t len = 0;
    strlcpy(out, "-", TH_LIST);
    for (int i = 0; i < count && len + 4 < TH_LIST; i++)
        if (hidden[i]) len += (size_t)snprintf(out + len, TH_LIST - len, "%s%d", len ? "." : "", i);
}
/* only the places its order names: one added since the theme was kept stays as it is */
static void th_hide_put(const char *s, const char *order, bool *hidden, int count)
{
    if (!s[0]) return;
    for (int pass = 0; pass < 2; pass++)
        for (const char *q = pass ? s : order; *q; )
        {
            char *end;
            long id = strtol(q, &end, 10);
            if (end == q) break;
            q = *end == '.' ? end + 1 : end;
            if (id >= 0 && id < count) hidden[id] = pass;
        }
}
static bool th_wall_shown(const int *v) { return v[5] == WALL_CUSTOM || v[6] == WALL_CUSTOM; }
/* your pictures as they lie on the card, home's and the lock screen's own when it has one, each with the file it was
 * made of. Only those a screen shows; all: the others too */
struct th_walls { uint32_t id[2]; const char *from[2], *file[2]; };
static struct th_walls th_walls_now(bool all)
{
    struct th_walls w = { { 0, 0 }, { (const char *)global_settings.sloppy_home_from, (const char *)global_settings.sloppy_lock_from },
                          { wall_own_file[0], wall_own_file[1] } };
    bool own = wall_own_of(true) == 1, lock = global_settings.sloppy_lock_wallpaper == WALL_CUSTOM;
    if (all || global_settings.sloppy_home_wallpaper == WALL_CUSTOM || (lock && !own)) w.id[0] = wall_own_id(0);
    if (own && (all || lock)) w.id[1] = wall_own_id(1);
    if (w.id[1] == w.id[0]) w.id[1] = 0;     /* the same one: home's does for both */
    return w;
}
/* does the theme mean the pictures there are now? Those it shows by what is seen, the rest by where they lie */
static bool th_walls_are(const struct th_theme *t)
{
    if (!t->wall && !t->wall2) return true;
    uint32_t home = wall_own_id(0), own = wall_own_of(true) ? wall_own_id(1) : 0;
    bool h = t->v[5] == WALL_CUSTOM, l = t->v[6] == WALL_CUSTOM;
    uint32_t lock = t->wall2 ? t->wall2 : t->wall;
    if (l && lock != (own ? own : home)) return false;
    if (!l && t->wall2 && t->wall2 != own) return false;
    return !t->wall || (!h && l && !t->wall2) || t->wall == home;
}
static void th_layout_now(struct th_theme *t)
{
    mu_load();
    th_order_text(t->list[TH_MUSIC], TH_LIST, mu_order, MU_N);
    th_hide_text(t->list[TH_HIDE_MUSIC], mu_hidden, MU_N);
    t->tiles[0] = '\0';
    char b[16 + TL_COUNT * 12 + 1];
    int fd = open(MT_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got >= 5 && !strncmp(b, "SLT1\n", 5))
    {
        b[got] = '\0';
        size_t len = 0;
        for (char *q = b + 5; *q && len + 12 < sizeof t->tiles; )
        {
            char *end;
            long id = strtol(q, &end, 10), size, live;
            if (end == q) break;
            size = strtol(q = end, &end, 10);
            live = strtol(q = end, &end, 10);
            q = end;
            while (*q == '\n' || *q == ' ') q++;
            len += (size_t)snprintf(t->tiles + len, sizeof t->tiles - len, "%s%ld.%ld.%ld", len ? ";" : "", id, size, live);
        }
    }
    ha_load();
    zp_load();
    th_order_text(t->apps, sizeof t->apps, ha_order, HA_N);
    th_order_text(t->zule, sizeof t->zule, zp_order, ZP_N);
    th_hide_text(t->list[TH_HIDE_APPS], ha_hidden, HA_N);
    th_hide_text(t->list[TH_HIDE_ZULE], zp_hidden, ZP_N);
}
/* your wallpaper picture and a theme's copy of it */
static void th_wall_name(char *b, size_t n, uint32_t id) { snprintf(b, n, "%s/%08x.rgb565", TH_WALLS, (unsigned)id); }
static bool th_copy(const char *from, const char *to)
{
    char tmp[MAX_PATH], *b = malloc(65536);
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    int in = b ? open(from, O_RDONLY) : -1, out = in >= 0 ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    ssize_t got = -1;
    while (out >= 0 && (got = read(in, b, 65536)) > 0) if (write(out, b, (size_t)got) != got) { got = -1; break; }
    bool ok = out >= 0 && got == 0 && fsync(out) == 0;
    if (in >= 0) close(in);
    if (out >= 0 && close(out) < 0) ok = false;
    free(b);
    if (out < 0) return false;
    if (!ok || rename(tmp, to) < 0) { remove(tmp); return false; }
    return true;
}
/* that copy small, for the miniatures: read when one is first drawn, let go with the page. <number>.small is
 * made of it once */
#define TH_SMALL_W 120
#define TH_SMALL_H 200
static struct { uint32_t id; uint16_t *px; lv_image_dsc_t dsc; } th_small[TH_MAX];
static void th_small_free(void)
{
    for (int i = 0; i < TH_MAX; i++) free(th_small[i].px);
    memset(th_small, 0, sizeof th_small);
}
static bool th_small_read(uint32_t id, uint16_t *px)
{
    const size_t size = TH_SMALL_W * TH_SMALL_H * 2;
    const int by = LCD_WIDTH / TH_SMALL_W;
    char file[MAX_PATH], full[MAX_PATH];
    th_wall_name(full, sizeof full, id);
    snprintf(file, sizeof file, "%s/%08x.small", TH_WALLS, (unsigned)id);
    int fd = open(file, O_RDONLY);
    bool ok = fd >= 0 && read(fd, px, size) == (ssize_t)size;
    if (fd >= 0) close(fd);
    if (ok) return true;
    const size_t row = (size_t)LCD_WIDTH * by * 2;
    uint16_t *b = malloc(row);
    fd = b ? open(full, O_RDONLY) : -1;
    ok = fd >= 0;
    for (int y = 0; ok && y < TH_SMALL_H; y++)
    {
        ok = read(fd, b, row) == (ssize_t)row;
        for (int x = 0; ok && x < TH_SMALL_W; x++)
        {
            unsigned r = 0, g = 0, bl = 0, n = (unsigned)(by * by);
            for (int i = 0; i < (int)n; i++)
            {
                unsigned c = b[i / by * LCD_WIDTH + x * by + i % by];
                r += c >> 11; g += (c >> 5) & 63; bl += c & 31;
            }
            px[y * TH_SMALL_W + x] = (uint16_t)((r / n) << 11 | (g / n) << 5 | (bl / n));
        }
    }
    if (fd >= 0) close(fd);
    free(b);
    fd = ok ? open(file, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    if (fd >= 0)
    {
        bool all = write(fd, px, size) == (ssize_t)size;
        if (close(fd) < 0 || !all) remove(file);
    }
    return ok;
}
static const lv_image_dsc_t *th_small_of(uint32_t id)
{
    int i = 0;
    while (i < TH_MAX && th_small[i].id && th_small[i].id != id) i++;
    if (i == TH_MAX) return NULL;
    if (!th_small[i].id)
    {
        th_small[i].id = id;             /* one that can't be read isn't tried at every frame */
        uint16_t *px = malloc(TH_SMALL_W * TH_SMALL_H * 2);
        if (px && !th_small_read(id, px)) { free(px); px = NULL; }
        th_small[i].px = px;
        lv_image_dsc_t *d = &th_small[i].dsc;
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = TH_SMALL_W;
        d->header.h = TH_SMALL_H;
        d->header.stride = TH_SMALL_W * 2;
        d->data = (const uint8_t *)px;
        d->data_size = TH_SMALL_W * TH_SMALL_H * 2;
    }
    return th_small[i].px ? &th_small[i].dsc : NULL;
}
/* a picture no theme has any more: only when one was deleted or replaced, never because the list lacks it */
static bool th_wall_named(uint32_t id)
{
    for (int i = 0; i < th_n; i++) if (th_list[i].wall == id || th_list[i].wall2 == id) return true;
    return false;
}
static void th_wall_drop(uint32_t id)
{
    char file[MAX_PATH];
    if (!id || th_wall_named(id)) return;
    th_wall_name(file, sizeof file, id);
    remove(file);
    snprintf(file, sizeof file, "%s/%08x.small", TH_WALLS, (unsigned)id);
    remove(file);
}
/* a theme's wallpaper pictures on, its settings already are; a copy gone from the card: the one you have stays */
static void th_wall_to(uint32_t id, const char *from, int where)
{
    char file[MAX_PATH];
    th_wall_name(file, sizeof file, id);
    if (!file_exists(file)) return;
    if (!th_copy(file, WALL_NEW_FILE) || !wall_own_put(WALL_NEW_FILE, from, where)) toast_warn("Not enough space on the card");
}
static void th_wall_put(const struct th_theme *t)
{
    bool both = t->v[6] == WALL_CUSTOM && !t->wall2;     /* the lock screen shows home's */
    if (!(th_wall_shown(t->v) || th_is_before(t))) return;
    char *home = (char *)global_settings.sloppy_home_from, *lock = (char *)global_settings.sloppy_lock_from;
    if (t->wall2 && t->wall2 != (wall_own_of(true) ? wall_own_id(1) : 0)) th_wall_to(t->wall2, t->from[1], 1);
    else if (t->wall2 && t->from[1][0]) strlcpy(lock, t->from[1], sizeof global_settings.sloppy_lock_from);   /* there already: only whose it is */
    if (t->wall && t->wall != wall_own_id(0)) th_wall_to(t->wall, t->from[0], both ? 2 : 0);
    else if (t->wall)
    {
        if (t->from[0][0]) strlcpy(home, t->from[0], sizeof global_settings.sloppy_home_from);
        if (both) lock[0] = '\0';
    }
}
/* an order from a theme, over the one there: places it doesn't name keep theirs after it */
static void th_order_put(const char *s, uint8_t *order, int count)
{
    uint8_t got[32];
    bool seen[32] = { false };
    int k = 0;
    for (const char *q = s; *q && k < count; )
    {
        char *end;
        long id = strtol(q, &end, 10);
        if (end == q) break;
        q = *end == '.' ? end + 1 : end;
        if (id < 0 || id >= count || seen[id]) continue;
        seen[id] = true;
        got[k++] = (uint8_t)id;
    }
    for (int i = 0; i < count; i++) if (!seen[order[i]]) got[k++] = order[i];
    memcpy(order, got, (size_t)count);
}
static void th_layout_put(const struct th_theme *t)
{
    if (t->tiles[0])
    {
        char b[16 + TL_COUNT * 12];
        int len = snprintf(b, sizeof b, "SLT1\n");
        for (const char *q = t->tiles; *q && len < (int)sizeof b - 12; )
        {
            char *end;
            long id = strtol(q, &end, 10), size = 0, live = 0;
            if (end == q) break;
            if (*end == '.') size = strtol(end + 1, &end, 10);
            if (*end == '.') live = strtol(end + 1, &end, 10);
            q = *end == ';' ? end + 1 : end;
            if (id < 0 || id > 99 || size < 0 || size > 9 || live < 0 || live > 99) continue;   /* so a line fits the room kept for one */
            len += snprintf(b + len, sizeof b - len, "%ld %ld %ld\n", id, size, live);
            if (len >= (int)sizeof b) len = (int)sizeof b - 1;   /* numbers longer than any of ours: cut, not read past */
        }
        mkdir(ROCKBOX_DIR "/gabagool");
        int fd = open(MT_FILE ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0)
        {
            bool ok = write(fd, b, len) == len;
            if (ok) ok = fsync(fd) == 0;
            if (close(fd) < 0) ok = false;
            if (!ok || rename(MT_FILE ".tmp", MT_FILE) < 0) remove(MT_FILE ".tmp");
        }
    }
    ha_load();
    zp_load();
    if (t->apps[0]) { th_order_put(t->apps, ha_order, HA_N); th_hide_put(t->list[TH_HIDE_APPS], t->apps, ha_hidden, HA_N); ha_save(); }
    if (t->zule[0]) { th_order_put(t->zule, zp_order, ZP_N); th_hide_put(t->list[TH_HIDE_ZULE], t->zule, zp_hidden, ZP_N); zp_save(); }
    if (!t->list[TH_MUSIC][0]) return;
    mu_load();
    th_order_put(t->list[TH_MUSIC], mu_order, MU_N);
    th_hide_put(t->list[TH_HIDE_MUSIC], t->list[TH_MUSIC], mu_hidden, MU_N);
    mu_save();
}
/* an order kept in a theme is the one there now: what it doesn't name, an app newer than it, comes after */
static bool th_order_is(const char *kept, const char *now)
{
    size_t n = strlen(kept);
    return !strncmp(kept, now, n) && (!now[n] || now[n] == '.');
}
/* Show my picture sooner, sloppy.c: 0 this boot menu can't, 1 off, 2 on. A file and nothing more, never an install */
static int early_now(void);
static bool early_file(bool on);
/* the theme the player looks like now, or -1: the one that says the most of it. With layout, a theme that
 * keeps the home or a picture is "now" only with them as it keeps them */
static int th_now_as(bool layout, bool mine)
{
    th_load();
    static struct th_theme cur;
    int best = -1, unsaid = TH_NF + TH_NW + TH_NL + 2;
    if (layout) th_layout_now(&cur);
    for (int k = 0; k < th_n; k++)
    {
        if (mine && (th_list[k].ours || !(th_list[k].tiles[0] || th_list[k].apps[0]))) continue;   /* one saved before themes kept the home: no layout to be the same as */
        int i = 0, asis = 0;
        for (; i < TH_NF && (th_list[k].v[i] < 0 || th_list[k].v[i] == th_get(i)); i++) asis += th_list[k].v[i] < 0;
        if (i < TH_NF) continue;
        for (i = 0; i < TH_NW; i++)
        {
            bool since17 = i >= TH_MORE_NW && !th_list[k].named[i];
            if (since17 && !th_list[k].named[i - TH_MORE_NW]) continue;      /* a line of its picture's name */
            if (!since17 && !th_list[k].named[i]) asis++;
            else if (layout && strcmp(th_list[k].word[i], (const char *)th_words[i].p)) break;
        }
        if (i < TH_NW) continue;
        for (i = 0; i < TH_NL; i++)
        {
            if (!th_list[k].list[i][0]) asis++;
            else if (layout && !(i == TH_MUSIC ? th_order_is(th_list[k].list[i], cur.list[i]) : !strcmp(th_list[k].list[i], cur.list[i]))) break;
        }
        if (i < TH_NL || (layout && !th_walls_are(&th_list[k]))) continue;
        int sooner = layout ? early_now() : 0;      /* 0: this boot menu can't, so it says nothing */
        if (sooner && th_list[k].sooner && th_list[k].sooner != sooner) continue;
        if (sooner && !th_list[k].sooner) asis++;
        if (mine && (asis || (!th_list[k].wall && !th_list[k].wall2 && th_wall_shown(th_list[k].v)))) continue;   /* mine: one saved before themes kept these is not the same either */
        if (layout && ((th_list[k].tiles[0] && strcmp(th_list[k].tiles, cur.tiles)) ||
                       (th_list[k].apps[0] && !th_order_is(th_list[k].apps, cur.apps)) ||
                       (th_list[k].zule[0] && !th_order_is(th_list[k].zule, cur.zule)))) continue;
        if (asis < unsaid) { best = k; unsaid = asis; }
    }
    return best;
}
static int th_now(void) { return th_now_as(false, false); }
/* Settings' line under Themes: its name, or Your own */
static const char *set_v_themes(void)
{
    int k = th_now();
    return k < 0 ? "Your own" : th_name(&th_list[k]);
}

static lv_obj_t *th_page_obj, *th_grid;
static int th_from;                     /* opened from: 2 home, 1 Settings, 0 Customization */
static bool th_reopen;
static void th_fill(void);
static void themes_page(void);
static void th_page_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != th_page_obj) return;
    th_page_obj = th_grid = NULL;
    th_small_free();
}
static void sl_corners_apply(void);
static void logo_again(void);
static bool logo_there(bool off, const char *chosen, const char *from);
static int pic_dir_of(const char *from, const char **name);
static bool pic_get(const char *from, char *path, size_t n, char *stamp, size_t sn);
static void sv_pic_prep(void);           /* sloppy_saver.inc */
/* the look, the home and all the rest as they are now, into t under its name */
static void th_as_now(struct th_theme *t, const char *name)
{
    memset(t, 0, sizeof *t);
    strlcpy(t->name, name, sizeof t->name);
    for (int i = 0; i < TH_NF; i++) t->v[i] = th_get(i);
    for (int i = 0; i < TH_NW; i++) { strlcpy(t->word[i], (const char *)th_words[i].p, TH_WORD); t->named[i] = true; }
    th_layout_now(t);
    t->sooner = (uint8_t)early_now();
    struct th_walls w = th_walls_now(false);
    t->wall = w.id[0];
    t->wall2 = w.id[1];
    for (int i = 0; i < 2; i++) if (w.id[i]) strlcpy(t->from[i], w.from[i], sizeof t->from[i]);
}
/* a copy of your picture, one for all the themes that have it */
static bool th_wall_keep(uint32_t id, const char *of)
{
    char file[MAX_PATH];
    th_wall_name(file, sizeof file, id);
    mkdir(ROCKBOX_DIR "/gabagool");
    mkdir(TH_WALLS);
    return file_exists(file) || th_copy(of, file);
}
/* keep: your pictures no screen shows, to go in too (home's, the lock screen's own) */
static bool th_take(struct th_theme *t, const char *name, const bool *keep)
{
    th_as_now(t, name);
    if (!t->wall && !t->wall2 && !(keep && (keep[0] || keep[1]))) return true;
    struct th_walls w = th_walls_now(true);
    if (keep && keep[0]) { t->wall = w.id[0]; strlcpy(t->from[0], w.from[0], sizeof t->from[0]); }
    if (keep && keep[1]) { t->wall2 = w.id[1]; strlcpy(t->from[1], w.from[1], sizeof t->from[1]); }
    return (!t->wall || th_wall_keep(t->wall, w.file[0])) && (!t->wall2 || th_wall_keep(t->wall2, w.file[1]));
}
/* all of that as one number */
static uint32_t th_print(void)
{
    static struct th_theme t;            /* whole, so its bytes are the same each time */
    th_as_now(&t, "");
    uint32_t h = 2166136261u;
    for (int i = 0; i < TH_NF; i++) h = (h ^ (uint32_t)t.v[i]) * 16777619u;
    const int nw = TH_MORE_NW;
    for (int i = 0; i < nw + TH_NL + 3; i++)
    {
        const char *c = i < nw ? t.word[i] : i < nw + TH_NL ? t.list[i - nw] : i == nw + TH_NL ? t.tiles : i == nw + TH_NL + 1 ? t.apps : t.zule;
        for (; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
        h = (h ^ 256) * 16777619u;       /* where one ends */
    }
    h = (h ^ t.wall) * 16777619u;
    h = (h ^ t.sooner) * 16777619u;
    /* only when there are any: without, it is the number it was before there were these */
    if (t.wall2) h = (h ^ t.wall2) * 16777619u;
    for (int i = nw; i < TH_NW; i++) for (const char *c = t.word[i]; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u + (uint32_t)i;
    return h ? h : 1;
}
/* a theme is on, all of it: from here on only what the person changes is something to keep */
static bool th_kept;
static void th_on_done(void)
{
    if (!th_kept) return;
    th_on_print = th_print();
    if (th_room()) th_save_17();
    th_room_free();
}
static struct th_theme th_on;            /* the one going on: its place in the list may be another's by then */
static uint32_t th_gone[2];              /* the pictures of what you had the time before */
/* before th_on goes on: what you have now, kept if no theme of yours has it and th_on would take any of it away.
 * Not while themes are only tried one after another: then the one place still has what you made yourself */
static void th_keep(bool pic)
{
    bool keep[2] = { false, false };
    th_gone[0] = th_gone[1] = 0;
    th_kept = true;
    /* it brings a picture over yours: one no theme has is kept, showing now or not */
    struct th_walls w = pic ? th_walls_now(true) : (struct th_walls){ { 0, 0 }, { "", "" }, { NULL, NULL } };
    for (int i = 0; i < 2; i++)
    {
        char mine[MAX_PATH];
        bool over = i ? th_on.wall2 || th_on.v[6] == WALL_CUSTOM : th_on.wall || (!th_on.wall2 && th_on.v[5] == WALL_CUSTOM);
        if (w.id[i]) th_wall_name(mine, sizeof mine, w.id[i]);
        keep[i] = over && w.id[i] && w.id[i] != th_on.wall && w.id[i] != th_on.wall2 && !(th_wall_named(w.id[i]) && file_exists(mine));
    }
    bool safe = (th_on_print && th_on_print == th_print()) || th_now_as(true, true) >= 0;      /* the look itself */
    if (!safe)
    {
        th_kept = false;                 /* the home and the rest as you made them are in no theme yet */
        int now = th_now_as(false, false);
        safe = (th_on.ours || th_on.addon[0]) && now >= 0 && th_list[now].ours;    /* one of ours for another: it is in the list */
    }
    if (safe && !keep[0] && !keep[1]) return;
    bool again = th_n && th_is_before(&th_list[th_n - 1]);
    int k = again ? th_n - 1 : th_n;
    if (safe && again)                   /* only the pictures are to keep: the look kept there is yours, and stays */
    {
        struct th_theme *t = &th_list[k];
        uint32_t had[2] = { t->wall, t->wall2 };
        if (keep[0] && t->wall) { keep[0] = false; sl_log("themes: what you had has a picture already"); }
        if (keep[1] && (t->wall2 || t->v[6] == WALL_CUSTOM)) { keep[1] = false; sl_log("themes: what you had has a lock screen already"); }
        if (keep[0] && th_wall_keep(w.id[0], w.file[0])) { t->wall = w.id[0]; strlcpy(t->from[0], w.from[0], sizeof t->from[0]); }
        if (keep[1] && th_wall_keep(w.id[1], w.file[1])) { t->wall2 = w.id[1]; strlcpy(t->from[1], w.from[1], sizeof t->from[1]); }
        bool all = (!keep[0] || t->wall) && (!keep[1] || t->wall2);
        if (t->wall == had[0] && t->wall2 == had[1] && all) return;
        if (!th_save()) { t->wall = had[0]; t->wall2 = had[1]; all = false; }
        if (!all) sl_log("themes: your wallpaper could not be kept");
        return;
    }
    if (k >= TH_MAX + th_nadd) return;
    if (again) { th_gone[0] = th_list[k].wall; th_gone[1] = th_list[k].wall2; free(th_list[k].rest); }
    if (!th_take(&th_list[k], TH_BEFORE, keep)) { sl_log("themes: your wallpaper could not be kept"); th_list[k].wall = th_list[k].wall2 = 0; }
    th_n = k + 1;
    if ((th_kept = th_save())) return;
    th_gone[0] = th_gone[1] = 0;         /* the list on the card still names them */
    sl_log("themes: what you had could not be kept");
}
static void th_put_on(const struct th_theme *t, bool page)
{
    for (int i = 0; i < TH_NF; i++) th_set(i, t->v[i]);
    bool pic = false;                    /* one whose file is gone from the card: the one you have stays */
    for (int i = 0; i < TH_NW; i++)
    {
        if (i == TH_USB)
        {
            const char *w = t->word[i], *in;
            char path[MAX_PATH], stamp[MAX_PATH + 64];
            if (!t->named[i] || !strcmp((const char *)th_words[i].p, w) || (pic_dir_of(w, &in) >= 0 && !pic_get(w, path, sizeof path, stamp, sizeof stamp))) continue;
            strlcpy((char *)th_words[i].p, w, (size_t)th_words[i].size);
            pic = true;
            continue;
        }
        bool of_pic = i < 2 || i >= TH_MORE_NW;      /* a picture's name and its folder go on together, or neither */
        int k = i >= TH_MORE_NW ? i - TH_MORE_NW : i;
        if (!t->named[k] || !strcmp((const char *)th_words[i].p, t->word[i]) || (of_pic && !logo_there(k == 1, t->word[k], t->word[k + TH_MORE_NW]))) continue;
        strlcpy((char *)th_words[i].p, t->word[i], (size_t)th_words[i].size);
        pic = true;
    }
    if (pic) logo_again();               /* only the pictures: a theme never touches the boot menu */
    sv_pic_prep();
    th_layout_put(t);
    th_wall_put(t);
    for (int i = 0; i < 2; i++) { th_wall_drop(th_gone[i]); th_gone[i] = 0; }
    if (t->sooner && early_now() && early_now() != t->sooner) early_file(t->sooner == 2);
    if (global_settings.sloppy_notifications) pop_hide_now();
    else nbanner_hide_now();
    sl_text_step = global_settings.sloppy_text_size;
    if (sl_text_step < 0 || sl_text_step >= SL_TEXT_STEPS) sl_text_step = 0;
    sl_corners_apply();
    sl_log("themes: put on %s", t->name);
    th_on_print = 0;
    th_on_done();
    if (settings_save() != 0) toast_warn("Could not save customization settings");
    th_reopen = page;                    /* the page again, over the rebuilt ones */
    appearance_reload_soon(page ? th_from : 2);   /* the pages under it as they were */
}
static void th_apply(int k, bool page)
{
    th_on = th_list[k];
    th_keep((th_on.wall || th_on.wall2) && th_wall_shown(th_on.v));
    th_put_on(&th_on, page);
}
/* a theme an add-on brought, its wallpaper with it when it has one */
static bool th_use_addon(const char *id)
{
    static char wall[MAX_PATH];
    th_load();
    int k = 0;
    while (k < th_n && strcmp(th_list[k].addon, id)) k++;
    if (k < th_n) th_on = th_list[k];
    else if (!th_from_addon(id, &th_on)) return false;       /* past the first ones: read for now */
    bool home = th_on.v[5] == WALL_CUSTOM, lock = th_on.v[6] == WALL_CUSTOM;
    const char *r = sl_net_card_root();
    if ((home || lock) && sl_addon_picture(id, 0, wall, sizeof wall))
    {
        if (!sl_wall_idle()) { toast("Still making the last wallpaper"); return true; }   /* not the colours without it */
        strlcpy(wall_set_path, r && !strncmp(wall, r, strlen(r)) ? wall + strlen(r) : wall, sizeof wall_set_path);
        th_keep(true);                   /* before its picture is made over yours */
        wall_set_quiet = true;
        wall_set_pick(home && lock ? 2 : lock);
    }
    else th_keep(false);
    th_put_on(&th_on, false);
    return true;
}
static void th_tap_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= th_n || k == th_now_as(true, false)) return;
    if (th_list[k].addon[0]) { th_use_addon(th_list[k].addon); return; }
    if ((th_list[k].wall || th_list[k].wall2) && !sl_wall_idle()) { toast("Still making the last wallpaper"); return; }   /* it would land over the theme's */
    th_apply(k, true);
}
static void th_tile_again(void);
/* an add-on came or went: the list again, and the page and the tile showing it */
static void th_addons_changed(void)
{
    th_read = false;
    th_load();
    th_fill();
    th_tile_again();
}
static void th_add_cb(lv_event_t *e)
{
    (void)e;
    th_load();
    bool before = th_n && th_is_before(&th_list[th_n - 1]);
    if (th_n - before >= (int)ARRAYLEN(th_comic) + 2 + th_nadd + TH_OWN_MAX) { toast_warn("Twelve themes of your own is the most"); return; }
    /* Theme 1, Zule and themes saved before themes kept the home have no layout: yours in their look is a theme of its own */
    int now = th_now_as(true, true);
    bool same = now >= 0 && th_is_before(&th_list[now]);     /* what you had before, on again: from now on a theme like the others */
    if (now >= 0 && !same) { toast("This look is a theme already"); return; }
    char nm[24];
    for (int n = 2; n < 100; n++)                     /* the first free number */
    {
        snprintf(nm, sizeof nm, "%s %d", sl_tr("Theme"), n);
        bool used = false;
        for (int k = 0; k < th_n; k++) if (!strcmp(th_list[k].name, nm)) used = true;
        if (!used) break;
    }
    struct th_theme *t = &th_list[same ? now : th_n - before];
    if (same) strlcpy(t->name, nm, sizeof t->name);
    else
    {
        if (before) th_list[th_n] = *t;               /* that one stays the last */
        bool ok = th_take(t, nm, NULL);
        th_n++;
        if (!ok || !th_save())
        {
            memmove(t, t + 1, (size_t)(&th_list[th_n] - (t + 1)) * sizeof *t);
            memset(&th_list[--th_n], 0, sizeof *t);
            toast_warn("Could not save the theme");
            return;
        }
    }
    if (same && !th_save()) toast_warn("Could not save the theme");
    char msg[64];
    snprintf(msg, sizeof msg, "%s %s", sl_tr("Saved as"), t->name);
    toast(msg);
    th_fill();
    th_tile_again();
}
static int th_del_k;
static void th_del_go_cb(lv_event_t *e)
{
    (void)e;
    acts_close();
    int k = th_del_k;
    if (k < 0 || k >= th_n || th_list[k].ours) return;
    uint32_t wall = th_list[k].wall, wall2 = th_list[k].wall2;
    free(th_list[k].rest);
    memmove(&th_list[k], &th_list[k + 1], (size_t)(th_n - k - 1) * sizeof th_list[0]);
    memset(&th_list[--th_n], 0, sizeof th_list[0]);
    if (!th_n || !th_is_before(&th_list[th_n - 1])) th_on_print = 0;   /* it may have been the only one with your home */
    if (th_save()) { th_wall_drop(wall); th_wall_drop(wall2); }
    toast("Theme deleted");
    th_fill();
    th_tile_again();
}
static void th_hold_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= th_n || th_list[k].ours || th_list[k].addon[0]) return;   /* Theme 1 and Zule stay; an add-on goes from its page */
    th_del_k = k;
    acts_begin();
    acts_row_cb(LV_SYMBOL_TRASH, "Delete theme", th_del_go_cb, 0);
    acts_show();
}

/* A theme's home in miniature, in its colours, wallpaper and accent: what
 * the home looks like with it on. */
#define TH_PV_H 236
#define TH_OWN (-1)                      /* a look that is no theme in the list: as it is now */
static int th_own[TH_NF];
#define TH_ADD (-2)                      /* an add-on's theme, for its page */
static int th_add[TH_NF];
static int th_addon_preview(const char *id)
{
    static struct th_theme t;
    if (!th_from_addon(id, &t)) return 0;
    memcpy(th_add, t.v, sizeof th_add);
    return 1;
}
static void th_preview_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < TH_ADD || k >= th_n) return;
    const int *v = k == TH_ADD ? th_add : k == TH_OWN ? th_own : th_list[k].v;
    int colours = v[0], home = v[2];
    bool zule = colours == 3, light = colours == 1 || colours == 5 || colours == 6, black = colours == 2 || zule,
         navy = (colours == 0 && v[1]) || colours == 4;
    uint32_t card = colours == 4 ? 0x24386a : light ? 0xffffff : black ? 0x000000 : navy ? 0x18202b : 0x181818;
    uint32_t ink = colours == 5 || colours == 6 ? 0x141414 : light ? 0x182735 : 0xffffff;
    uint32_t accent = zule ? ZN_PINK : colours == 4 ? 0xffd84d : colours == 5 ? 0x1e40af : colours == 6 ? 0x1a3d8f
                    : (uint32_t)v[3] & 0xffffff;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    /* the home is true black in every theme; its wallpaper as this theme has it */
    wallpaper_rect(layer, a.x1, a.y1, a.x2, a.y2, 0x000000, LV_OPA_COVER, 0);
    if (!zule && v[5])
    {
        int keep_wall = global_settings.sloppy_wall_color;
        global_settings.sloppy_wall_color = v[4];
        if (v[5] >= 5 && v[5] <= 8)      /* a picture: the whole one, scaled down to the card's width */
        {
            lv_draw_image_dsc_t im;
            lv_draw_image_dsc_init(&im);
            im.src = wallpaper_image(v[5], false);
            im.scale_x = im.scale_y = 256 * lv_area_get_width(&a) / 480;
            im.pivot.x = im.pivot.y = 0;
            lv_area_t ia = { a.x1, a.y1, a.x1 + 479, a.y1 + 799 };
            lv_draw_image(layer, &im, &ia);
        }
        else if (v[5] == WALL_CUSTOM && k >= 0 && th_list[k].wall && th_small_of(th_list[k].wall))   /* its own, not the one on now */
        {
            lv_draw_image_dsc_t im;
            lv_draw_image_dsc_init(&im);
            im.src = th_small_of(th_list[k].wall);
            im.scale_x = im.scale_y = (256 * lv_area_get_width(&a) + TH_SMALL_W - 1) / TH_SMALL_W;
            im.pivot.x = im.pivot.y = 0;
            lv_area_t ia = { a.x1, a.y1, a.x1 + TH_SMALL_W - 1, a.y1 + TH_SMALL_H - 1 };
            lv_draw_image(layer, &im, &ia);
        }
        else wallpaper_draw_id(layer, &a, v[5], false);
        global_settings.sloppy_wall_color = keep_wall;
    }
    int w = lv_area_get_width(&a), pad = 8, x = a.x1 + pad, y = a.y1 + 18, cw = w - 2 * pad;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    if (zule)                            /* its ribbon, then big white words, then history */
    {
        for (int i = 0; i < 4; i++)
        {
            lv_draw_rect_dsc_t rb;
            lv_draw_rect_dsc_init(&rb);
            rb.bg_grad.dir = LV_GRAD_DIR_HOR;
            rb.bg_grad.stops_count = 2;
            rb.bg_grad.stops[0].color = lv_color_hex(zn_ribbon[i]);
            rb.bg_grad.stops[1].color = lv_color_hex(zn_ribbon[i + 1]);
            rb.bg_grad.stops[0].opa = rb.bg_grad.stops[1].opa = LV_OPA_COVER;
            rb.bg_grad.stops[1].frac = 255;
            lv_area_t r = { a.x1 + i * w / 4, a.y1 + 6, a.x1 + (i + 1) * w / 4 - 1, a.y1 + 7 };
            lv_draw_rect(layer, &rb, &r);
        }
        static const int lw[] = { 62, 70, 54, 66, 72, 60 };
        d.radius = 2;
        for (int i = 0; i < 6; i++)
        {
            d.bg_color = lv_color_hex(ink);
            lv_area_t r = { x, y + i * 26, x + lw[i] * cw / 100, y + i * 26 + 13 };
            lv_draw_rect(layer, &d, &r);
        }
        d.bg_opa = LV_OPA_30;
        lv_area_t hr = { x, y + 6 * 26 + 6, x + cw * 50 / 100, y + 6 * 26 + 19 };
        lv_draw_rect(layer, &d, &hr);
        d.bg_color = lv_color_hex(0x9a9a9a); d.bg_opa = LV_OPA_50; d.radius = 0;
        int th = (cw - 8) / 3;
        for (int i = 0; i < 3; i++)
        {
            lv_area_t t = { x + i * (th + 4), y + 7 * 26 + 2, x + i * (th + 4) + th - 1, a.y2 - 4 };
            if (t.y2 > t.y1) lv_draw_rect(layer, &d, &t);
        }
        return;
    }
    if (home == 2)                       /* the List home: rows, an accent mark on each */
    {
        for (int i = 0; i < 6; i++)
        {
            int ry = y + i * 34;
            d.bg_color = lv_color_hex(accent); d.bg_opa = LV_OPA_COVER; d.radius = 3;
            lv_area_t m = { x, ry + 6, x + 14, ry + 20 };
            lv_draw_rect(layer, &d, &m);
            d.bg_color = lv_color_hex(ink); d.bg_opa = i ? LV_OPA_60 : LV_OPA_COVER; d.radius = 2;
            lv_area_t l = { x + 22, ry + 10, x + 22 + cw * (i % 2 ? 45 : 60) / 100, ry + 16 };
            lv_draw_rect(layer, &d, &l);
        }
        return;
    }
    if (home == 1)                       /* Tiles: rounded or square as the theme has them, in the accent's shades, white type */
    {
        uint32_t tink;
        mt_tile_color_of(accent, &tink);
        lv_draw_rect_dsc_t t, ln;
        lv_draw_rect_dsc_init(&t);
        lv_draw_rect_dsc_init(&ln);
        t.radius = th_field(v, "tileround") ? LV_MAX(SL_R_TILE * w / 480, 4) : 0;
        ln.bg_color = lv_color_hex(tink); ln.bg_opa = LV_OPA_80; ln.radius = 1;
        int gap = 5, gw = (cw - gap) / 2, gh = 50;
        for (int i = 0; i < 7; i++)
        {
            int cx = i ? x + ((i - 1) % 2) * (gw + gap) : x;
            int cy = i ? y + 44 + ((i - 1) / 2) * (gh + gap) : y;
            lv_area_t b = { cx, cy, cx + (i ? gw : cw), cy + (i ? gh : 39) };
            if (b.y1 > a.y2) break;          /* the last ones run off the foot, as the home does */
            t.bg_color = lv_color_hex(mt_tile_shade_of(accent, i));
            lv_draw_rect(layer, &t, &b);
            lv_area_t g = { b.x1 + 7, b.y1 + 8, b.x1 + 19, b.y1 + 20 };      /* its glyph */
            lv_draw_rect(layer, &ln, &g);
            lv_area_t l = { b.x1 + 6, b.y2 - 9, b.x1 + 6 + (i ? gw * 45 / 100 : cw / 4), b.y2 - 5 };
            lv_draw_rect(layer, &ln, &l);
        }
        return;
    }
    /* Cards: with the theme's corners, the music card on top */
    d.bg_color = lv_color_hex(card); d.bg_opa = black ? LV_OPA_COVER : 235;
    d.radius = sl_radii_sets[LV_CLAMP(0, th_field(v, "shape"), (int)ARRAYLEN(sl_radii_sets) - 1)][SL_RK_XS];
    d.border_color = lv_color_hex(ink); d.border_opa = black ? 60 : 20; d.border_width = 1;
    if (colours >= 4 && colours <= 6)    /* the comic ones: opaque, with their hard shadow down and right */
    {
        static const uint32_t shade[3] = { 0xffd84d, 0xff8fb1, 0xffd84d };
        d.bg_opa = LV_OPA_COVER; d.border_opa = 0;
        d.shadow_width = 1; d.shadow_opa = LV_OPA_COVER; d.shadow_offset_x = d.shadow_offset_y = 3;
        d.shadow_color = lv_color_hex(shade[colours - 4]);
    }
    lv_area_t top = { x, y, x + cw, y + 34 };
    lv_draw_rect(layer, &d, &top);
    lv_draw_rect_dsc_t ic;
    lv_draw_rect_dsc_init(&ic);
    ic.bg_color = lv_color_hex(accent); ic.radius = 5;
    lv_area_t ti = { x + 8, y + 8, x + 26, y + 26 };
    lv_draw_rect(layer, &ic, &ti);
    lv_draw_rect_dsc_t ln;
    lv_draw_rect_dsc_init(&ln);
    ln.bg_color = lv_color_hex(ink); ln.bg_opa = LV_OPA_70; ln.radius = 2;
    lv_area_t tl = { x + 34, y + 14, x + 34 + cw / 3, y + 19 };
    lv_draw_rect(layer, &ln, &tl);
    int gw = (cw - 6) / 2, gh = 52;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 2; c++)
        {
            int cx = x + c * (gw + 6), cy = y + 40 + r * (gh + 6);
            lv_area_t b = { cx, cy, cx + gw, cy + gh };
            lv_draw_rect(layer, &d, &b);
            lv_area_t i2 = { cx + gw / 2 - 9, cy + 10, cx + gw / 2 + 9, cy + 28 };
            lv_draw_rect(layer, &ic, &i2);
            lv_area_t l = { cx + gw / 2 - 16, cy + gh - 14, cx + gw / 2 + 16, cy + gh - 9 };
            lv_draw_rect(layer, &ln, &l);
        }
}
static lv_obj_t *th_cell(lv_obj_t *grid, int cw)
{
    lv_obj_t *cell = box(grid);
    lv_obj_set_size(cell, cw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(cell, SL_SP_XS, 0);
    lv_obj_set_style_pad_bottom(cell, SL_SP_XS, 0);   /* an Arabic name's tails, whole */
    lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
    return cell;
}
/* The home's Themes tile: the look you have, and on the wide one four to put on with a tap, yours
 * first. A tap beside them opens Themes. */
static void th_tile_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (mt.edit) return;                 /* the tile's: picks it */
    lv_event_stop_bubbling(e);
    if (g_dragged || mt.dragging || mt.press.x == LV_COORD_MIN || k < 0 || k >= th_n || k == th_now_as(true, false)) return;
    if (th_list[k].addon[0]) th_use_addon(th_list[k].addon);
    else if ((th_list[k].wall || th_list[k].wall2) && !sl_wall_idle()) toast("Still making the last wallpaper");
    else th_apply(k, false);
}
/* the picture's corners, rounded by the tile's own colour laid over them: one plain rect,
 * where a clipped corner would cost a layer at every step of a scroll */
static void th_corners_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    int r = lv_obj_get_style_radius(o, LV_PART_MAIN), b = r / 2 + 1;
    if (!r) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_width = b; d.radius = r + b;
    d.border_color = lv_color_hex(mt_tile_shade(TL_THEMES));
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_area_increase(&a, b, b);
    lv_draw_rect(lv_event_get_layer(e), &d, &a);
}
static void th_tile(lv_obj_t *t, int size, int w, int h)
{
    th_load();
    int now = th_now_as(true, false);
    for (int i = 0; i < TH_NF; i++) th_own[i] = th_get(i);
    if (size == SZ_MED)                  /* the look you have, its name under it as on every tile */
    {
        int ph = h - 14 - lv_font_get_line_height(&ss_regular_18) - 14;
        lv_obj_t *pv = box(t);
        lv_obj_set_size(pv, w - 28, ph);
        lv_obj_set_pos(pv, 14, 14);
        lv_obj_set_style_radius(pv, sl_zune() ? 0 : SL_R_SM, 0);
        lv_obj_remove_flag(pv, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(pv, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)now);
        lv_obj_add_event_cb(pv, th_corners_draw, LV_EVENT_DRAW_MAIN, NULL);
        mt_title(t, now < 0 ? "Your own" : th_name(&th_list[now]));
        return;
    }
    int n = 0, pick[4];
    for (int own = 1; own >= 0; own--)
        for (int k = own ? th_n - 1 : 0; own ? k >= 0 : k < th_n; k += own ? -1 : 1)
            if (th_list[k].ours == !own && n < 4 && !th_is_before(&th_list[k])) pick[n++] = k;
    int pw = 94, gap = (w - 28 - 4 * pw) / 3, lh = lv_font_get_line_height(&ss_regular_16), ph = h - 14 - lh - 12;
    for (int i = 0; i < n; i++)
    {
        int k = pick[i];
        lv_obj_t *c = box(t);
        lv_obj_set_size(c, pw, h - 14);
        lv_obj_set_pos(c, 14 + i * (pw + gap), 14);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_event_cb(c, th_tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_t *pv = box(c);
        lv_obj_set_size(pv, pw, ph);
        lv_obj_set_style_radius(pv, sl_zune() ? 0 : SL_R_SM, 0);
        lv_obj_remove_flag(pv, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(pv, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)k);
        lv_obj_add_event_cb(pv, th_corners_draw, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_set_style_border_width(pv, k == now ? 4 : 1, 0);
        lv_obj_set_style_border_color(pv, lv_color_hex(mt.ink), 0);
        lv_obj_set_style_border_opa(pv, k == now ? LV_OPA_COVER : 70, 0);
        lv_obj_set_style_border_post(pv, true, 0);
        lv_obj_t *l = mt_label(c, th_name(&th_list[k]), &ss_regular_16, LV_OPA_COVER);
        lv_obj_set_width(l, pw);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        label_lines(l, 1);
        lv_obj_set_pos(l, 0, ph + 5);
    }
}
/* a theme kept or deleted: the tile's row follows */
static void th_tile_again(void)
{
    int i = mt.page ? mt_find(TL_THEMES) : -1;
    if (i >= 0) mt_fill(&mt.slot[i]);
}
static void th_fill(void)
{
    if (!th_grid) return;
    lv_obj_clean(th_grid);
    int cw = (W - 2 * SL_INSET - SL_GUTTER) / 2, now = th_now_as(true, false);
    for (int k = 0; k <= th_n; k++)
    {
        lv_obj_t *cell = th_cell(th_grid, cw);
        lv_obj_t *pv = box(cell);
        lv_obj_set_size(pv, cw, TH_PV_H);
        lv_obj_set_style_radius(pv, SL_R_SM, 0);
        lv_obj_set_style_clip_corner(pv, true, 0);
        lv_obj_remove_flag(pv, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *nm;
        if (k < th_n)
        {
            lv_obj_add_event_cb(pv, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)k);
            lv_obj_set_style_border_width(pv, k == now ? 3 : 1, 0);
            lv_obj_set_style_border_color(pv, lv_color_hex(k == now ? C_ACCENT_UI : C_SUB), 0);
            lv_obj_set_style_border_opa(pv, k == now ? LV_OPA_COVER : 50, 0);
            lv_obj_set_style_border_post(pv, true, 0);
            char lbl[48];
            snprintf(lbl, sizeof lbl, "%s%s", th_name(&th_list[k]), k == now ? "  " LV_SYMBOL_OK : "");
            nm = text(cell, lbl, &ss_semibold_18, k == now ? C_ACCENT_TXT : C_TEXT);
            on_click(cell, th_tap_cb, (void *)(intptr_t)k);
            if (!th_list[k].ours && !th_list[k].addon[0]) lv_obj_add_event_cb(cell, th_hold_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)k);
        }
        else                             /* the plus: the look you have now, kept */
        {
            lv_obj_set_style_border_width(pv, 2, 0);
            lv_obj_set_style_border_color(pv, lv_color_hex(C_SUB), 0);
            lv_obj_set_style_border_opa(pv, 90, 0);
            lv_obj_t *plus = text(pv, LV_SYMBOL_PLUS, &sl_sym_48, C_SUB);
            lv_obj_center(plus);
            nm = text(cell, "Save this look", &ss_semibold_18, C_SUB);
            on_click(cell, th_add_cb, NULL);
        }
        lv_obj_set_width(nm, cw);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        set_align(nm);
    }
}
static void themes_page(void)
{
    if (page_bring_back(th_page_obj)) return;
    th_load();
    th_from = npages <= 1 ? 2 : npages == 2 ? 1 : 0;
    lv_obj_t *p, *body = page_new("Themes", &p);
    th_page_obj = p;
    lv_obj_add_event_cb(p, th_page_deleted, LV_EVENT_DELETE, NULL);
    th_grid = box(body);
    lv_obj_set_size(th_grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(th_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(th_grid, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(th_grid, SL_GUTTER - SL_SP_XS, 0);   /* the rest under each name */
    lv_obj_set_style_pad_top(th_grid, SL_SP_S, 0);
    lv_obj_set_style_base_dir(th_grid, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);   /* Hebrew and Arabic: from the right */
    th_fill();
    opt_note(body, "A theme is how everything looks. Yours keep all of Customization, your home screen as you laid it out and your wallpaper too. Hold one to delete it.");
    page_push(p);
}
/* after a theme is put on and the pages are built again: back to it */
static void th_after_reload(void)
{
    if (!th_reopen) return;
    th_reopen = false;
    themes_page();
}
