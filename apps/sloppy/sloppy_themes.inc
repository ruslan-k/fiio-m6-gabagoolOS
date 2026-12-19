/* Themes: how all of GabagoolOS looks, put on in one tap. Theme 1 is a new
 * player's look, Zule the black and pink one; the plus saves the current look
 * (themes.txt). Nothing that isn't how it looks changes. */

struct th_field { const char *key; void *p; bool is_bool; };
#define TH_F(k, f) { k, &global_settings.f, false }
#define TH_B(k, f) { k, &global_settings.f, true }
static const struct th_field th_fields[] = {
    TH_F("colours", sloppy_theme), TH_F("navy", sloppy_theme_navy), TH_F("home", sloppy_home_style),
    TH_F("accent", sloppy_accent_color), TH_F("wallcolour", sloppy_wall_color),
    TH_F("homewall", sloppy_home_wallpaper), TH_F("lockwall", sloppy_lock_wallpaper),
    TH_F("lockart", sloppy_lock_player), TH_F("vinyl", sloppy_np_vinyl), TH_F("npbutton", sloppy_np_button),
    TH_F("board", sloppy_board_look), TH_F("npstyle", sloppy_np_style), TH_F("npink", sloppy_np_cover_ink),
    TH_F("npstatus", sloppy_np_status), TH_F("npalbum", sloppy_np_album), TH_F("lyricscolour", sloppy_lyrics_color),
    TH_F("lyricssize", sloppy_lyrics_size), TH_F("text", sloppy_text_size), TH_F("coverflow", sloppy_cf_vertical),
    TH_F("holiday", sloppy_holiday), TH_F("settings", sloppy_settings_tiles), TH_B("skull", sloppy_skull_icon),
    TH_B("usbclassic", sloppy_usb_classic), TH_F("bigicons", sloppy_big_icons), TH_F("album", sloppy_album_layout),
    TH_F("corners", sloppy_round_corners), TH_F("clock", sloppy_clock_pos),
};
#define TH_NF ((int)ARRAYLEN(th_fields))
#define TH_MAX 17                        /* the five of ours and twelve kept */
#define TH_FILE ROCKBOX_DIR "/gabagool/themes.txt"
#define TH_MAGIC "SLT1\n"

/* A theme of your own keeps the home's tiles and app order too, never which
 * apps are hidden; Theme 1 and Zule keep none.
 * In themes.txt: tiles=<id>.<size>.<live>;... apps=<id>.<id>... zule=... */
#define TH_TILES (TL_COUNT * 10)
struct th_theme { char name[24]; int v[TH_NF]; bool ours; char tiles[TH_TILES], apps[HA_N * 3 + 1], zule[ZP_N * 3 + 1]; };
/* in th_fields' order */
static const int th_one[TH_NF] = { 0, 0, 1, 15953779, 5846868, 7, 8, 1, 1, 0, 0, 3, 0, 0, 0, 0, 1, 2, 0, 1, 0, 1, 0, 1, 0, 1, 0 };
static const int th_zule[TH_NF] = { 3, 0, 2, 0x72d8cd, 0x053a4f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0 };
/* the comic ones: Theme 1 with their own colours */
static const struct { const char *name; int colours; } th_comic[] = { { "Night watch", 4 }, { "Bold panels", 5 }, { "Highlighter", 6 } };
static struct th_theme th_list[TH_MAX];
static int th_n;
static bool th_read;

static int th_get(int i) { return th_fields[i].is_bool ? *(bool *)th_fields[i].p : *(int *)th_fields[i].p; }
static void th_set(int i, int v)
{
    if (th_fields[i].is_bool) *(bool *)th_fields[i].p = v != 0;
    else *(int *)th_fields[i].p = v;
}
static void th_load(void)
{
    if (th_read) return;
    th_read = true;
    th_n = 0;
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
    static char b[TH_MAX * (640 + TH_TILES + (HA_N + ZP_N) * 3)];
    int fd = open(TH_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got < 5 || strncmp(b, TH_MAGIC, 5)) return;
    b[got] = '\0';
    for (char *line = b + 5, *next; line && *line && th_n < TH_MAX; line = next)
    {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        char *tab = strchr(line, '\t');
        if (!tab || tab == line) continue;
        *tab = '\0';
        struct th_theme *t = &th_list[th_n];
        memset(t, 0, sizeof *t);
        strlcpy(t->name, line, sizeof t->name);
        memcpy(t->v, th_one, sizeof th_one);   /* a setting added since: Theme 1's */
        for (char *kv = tab + 1, *end; kv && *kv; kv = end)
        {
            end = strchr(kv, ',');
            if (end) *end++ = '\0';
            char *eq = strchr(kv, '=');
            if (!eq) continue;
            *eq = '\0';
            for (int i = 0; i < TH_NF; i++)
                if (!strcmp(kv, th_fields[i].key)) t->v[i] = (int)strtol(eq + 1, NULL, 10);
            if (!strcmp(kv, "tiles")) strlcpy(t->tiles, eq + 1, sizeof t->tiles);
            if (!strcmp(kv, "apps")) strlcpy(t->apps, eq + 1, sizeof t->apps);
            if (!strcmp(kv, "zule")) strlcpy(t->zule, eq + 1, sizeof t->zule);
        }
        th_n++;
    }
}
static bool th_save(void)
{
    static char b[TH_MAX * (640 + TH_TILES + (HA_N + ZP_N) * 3)];
    int len = snprintf(b, sizeof b, "%s", TH_MAGIC);
    for (int k = 0; k < th_n; k++)
    {
        if (th_list[k].ours) continue;
        len += snprintf(b + len, sizeof b - len, "%s\t", th_list[k].name);
        for (int i = 0; i < TH_NF; i++)
            len += snprintf(b + len, sizeof b - len, "%s%s=%d", i ? "," : "", th_fields[i].key, th_list[k].v[i]);
        if (th_list[k].tiles[0]) len += snprintf(b + len, sizeof b - len, ",tiles=%s", th_list[k].tiles);
        if (th_list[k].apps[0]) len += snprintf(b + len, sizeof b - len, ",apps=%s", th_list[k].apps);
        if (th_list[k].zule[0]) len += snprintf(b + len, sizeof b - len, ",zule=%s", th_list[k].zule);
        len += snprintf(b + len, sizeof b - len, "\n");
        if (len >= (int)sizeof b) return false;
    }
    mkdir(ROCKBOX_DIR "/gabagool");
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%s.tmp", TH_FILE);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = write(fd, b, len) == len;
    if (ok) ok = fsync(fd) == 0;
    if (close(fd) < 0) ok = false;
    if (!ok || rename(tmp, TH_FILE) < 0) { remove(tmp); return false; }
    return true;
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
static void th_layout_now(struct th_theme *t)
{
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
            len += snprintf(b + len, sizeof b - len, "%ld %ld %ld\n", id, size, live);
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
    if (t->apps[0]) { th_order_put(t->apps, ha_order, HA_N); ha_save(); }
    if (t->zule[0]) { th_order_put(t->zule, zp_order, ZP_N); zp_save(); }
}
/* the theme the player looks like now, or -1; with layout, a theme that
 * keeps one is "now" only with the home laid out as it keeps it */
static int th_now_as(bool layout, bool mine)
{
    th_load();
    static struct th_theme cur;
    if (layout) th_layout_now(&cur);
    for (int k = 0; k < th_n; k++)
    {
        if (mine && (th_list[k].ours || !(th_list[k].tiles[0] || th_list[k].apps[0]))) continue;   /* one saved before themes kept the home: no layout to be the same as */
        int i = 0;
        while (i < TH_NF && th_list[k].v[i] == th_get(i)) i++;
        if (i < TH_NF) continue;
        if (layout && ((th_list[k].tiles[0] && strcmp(th_list[k].tiles, cur.tiles)) ||
                       (th_list[k].apps[0] && strcmp(th_list[k].apps, cur.apps)) ||
                       (th_list[k].zule[0] && strcmp(th_list[k].zule, cur.zule)))) continue;
        return k;
    }
    return -1;
}
static int th_now(void) { return th_now_as(false, false); }
/* Settings' line under Themes: its name, or Your own */
static const char *set_v_themes(void)
{
    int k = th_now();
    return k < 0 ? "Your own" : th_list[k].name;
}

static lv_obj_t *th_page_obj, *th_grid;
static int th_from;                     /* opened from: 2 home, 1 Settings, 0 Customization */
static bool th_reopen;
static void th_fill(void);
static void themes_page(void);
static void th_page_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) == th_page_obj) th_page_obj = th_grid = NULL;
}
static void sl_corners_apply(void);
static void th_apply(int k)
{
    for (int i = 0; i < TH_NF; i++) th_set(i, th_list[k].v[i]);
    th_layout_put(&th_list[k]);
    sl_text_step = global_settings.sloppy_text_size;
    if (sl_text_step < 0 || sl_text_step >= SL_TEXT_STEPS) sl_text_step = 0;
    sl_corners_apply();
    sl_log("themes: put on %s", th_list[k].name);
    if (settings_save() != 0) toast_warn("Could not save customization settings");
    th_reopen = true;                    /* the page again, over the rebuilt ones */
    appearance_reload_soon(th_from);     /* the pages under it as they were */
}
static void th_tap_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= th_n || k == th_now_as(true, false)) return;
    th_apply(k);
}
static void th_add_cb(lv_event_t *e)
{
    (void)e;
    th_load();
    if (th_n >= TH_MAX) { toast_warn("Twelve themes of your own is the most"); return; }
    /* Theme 1, Zule and themes saved before themes kept the home have no layout: yours in their look is a theme of its own */
    if (th_now_as(true, true) >= 0) { toast("This look is a theme already"); return; }
    struct th_theme *t = &th_list[th_n];
    memset(t, 0, sizeof *t);
    for (int n = 2; n < 100; n++)                     /* the first free number */
    {
        char nm[24];
        snprintf(nm, sizeof nm, "%s %d", sl_tr("Theme"), n);
        bool used = false;
        for (int k = 0; k < th_n; k++) if (!strcmp(th_list[k].name, nm)) used = true;
        if (!used) { strlcpy(t->name, nm, sizeof t->name); break; }
    }
    for (int i = 0; i < TH_NF; i++) t->v[i] = th_get(i);
    th_layout_now(t);
    th_n++;
    if (!th_save()) { th_n--; toast_warn("Could not save the theme"); return; }
    char msg[64];
    snprintf(msg, sizeof msg, "%s %s", sl_tr("Saved as"), t->name);
    toast(msg);
    th_fill();
}
static int th_del_k;
static void th_del_go_cb(lv_event_t *e)
{
    (void)e;
    acts_close();
    int k = th_del_k;
    if (k < 0 || k >= th_n || th_list[k].ours) return;
    memmove(&th_list[k], &th_list[k + 1], (size_t)(th_n - k - 1) * sizeof th_list[0]);
    th_n--;
    th_save();
    toast("Theme deleted");
    th_fill();
}
static void th_hold_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= th_n || th_list[k].ours) return;   /* Theme 1 and Zule stay */
    th_del_k = k;
    acts_begin();
    acts_row_cb(LV_SYMBOL_TRASH, "Delete theme", th_del_go_cb, 0);
    acts_show();
}

/* A theme's home in miniature, in its colours, wallpaper and accent: what
 * the home looks like with it on. */
#define TH_PV_H 236
static void th_preview_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= th_n) return;
    const int *v = th_list[k].v;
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
    if (home == 1)                       /* Tiles: square, in the accent's tile shades, white type */
    {
        uint32_t tink;
        mt_tile_color_of(accent, &tink);
        lv_draw_rect_dsc_t t, ln;
        lv_draw_rect_dsc_init(&t);
        lv_draw_rect_dsc_init(&ln);
        ln.bg_color = lv_color_hex(tink); ln.bg_opa = LV_OPA_80; ln.radius = 1;
        int gap = 5, gw = (cw - gap) / 2, gh = 50;
        for (int i = 0; i < 7; i++)
        {
            int cx = i ? x + ((i - 1) % 2) * (gw + gap) : x;
            int cy = i ? y + 44 + ((i - 1) / 2) * (gh + gap) : y;
            lv_area_t b = { cx, cy, cx + (i ? gw : cw), cy + (i ? gh : 39) };
            if (b.y2 > a.y2 - 2) break;
            t.bg_color = lv_color_hex(mt_tile_shade_of(accent, i));
            lv_draw_rect(layer, &t, &b);
            lv_area_t g = { b.x1 + 7, b.y1 + 8, b.x1 + 19, b.y1 + 20 };      /* its glyph */
            lv_draw_rect(layer, &ln, &g);
            lv_area_t l = { b.x1 + 6, b.y2 - 9, b.x1 + 6 + (i ? gw * 45 / 100 : cw / 4), b.y2 - 5 };
            lv_draw_rect(layer, &ln, &l);
        }
        return;
    }
    /* Cards: rounded, the music card on top */
    d.bg_color = lv_color_hex(card); d.bg_opa = black ? LV_OPA_COVER : 235; d.radius = 8;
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
    lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
    return cell;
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
            snprintf(lbl, sizeof lbl, "%s%s", th_list[k].ours ? sl_tr(th_list[k].name) : th_list[k].name, k == now ? "  " LV_SYMBOL_OK : "");
            nm = text(cell, lbl, &ss_semibold_18, k == now ? C_ACCENT_TXT : C_TEXT);
            on_click(cell, th_tap_cb, (void *)(intptr_t)k);
            if (!th_list[k].ours) lv_obj_add_event_cb(cell, th_hold_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)k);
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
    lv_obj_set_style_pad_row(th_grid, SL_GUTTER, 0);
    lv_obj_set_style_pad_top(th_grid, SL_SP_S, 0);
    lv_obj_set_style_base_dir(th_grid, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);   /* Hebrew and Arabic: from the right */
    th_fill();
    opt_note(body, "A theme is how everything looks: colours, home, wallpapers, Now Playing and text size. Yours keep your home screen as you laid it out too. Hold one to delete it.");
    page_push(p);
}
/* after a theme is put on and the pages are built again: back to it */
static void th_after_reload(void)
{
    if (!th_reopen) return;
    th_reopen = false;
    themes_page();
}
