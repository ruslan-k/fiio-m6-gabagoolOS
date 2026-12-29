/* The Departures board's flaps. GPLv2+. Included by sloppy.c after the tape. Each cell turns
 * through the board's letters to the new one, a step every BD_STEP_MS, each a little after the
 * last; a letter the board lacks (an accent, Hebrew, Chinese) drops straight in. Only moving cells
 * are drawn. */

#define BD_CELLS_MAX 200
#define BD_STEP_MS 45
static const char bd_set_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.,'-&!?/()";
#define BD_SET_N ((int)sizeof bd_set_chars - 1)

struct bd_cell { char now[8], want[8]; int8_t pos, goal; uint8_t wait, row; };
static struct bd_cell *bd_cells;          /* BD_CELLS_MAX, while a board shows */
static int bd_n;
/* a row draws its own cells: one object, drawn again as one when any of them turns */
#define BD_ROWS_MAX 24
static struct bd_row { lv_obj_t *obj; int first, n, cw, ch, gap; const lv_font_t *f; uint32_t fg, bg; bool turned; } bd_rows[BD_ROWS_MAX];
/* Rows draw their letters from these, each unpacked from its font once (and turned a quarter left
 * once, for the side view): unpacking and turning every frame cost 60 to 160 ms a frame. */
#define BD_GLYPHS_MAX 320                 /* 49 flaps for each font and cell size a look uses (up to 6) */
static struct bd_glyph { const lv_font_t *f; char s[8]; bool turned; int16_t cw, ch; lv_image_dsc_t img; int16_t gx, gy; } *bd_glyphs_c;
static int bd_nglyphs;
static int bd_nrows;
static lv_timer_t *bd_timer;
static uint32_t bd_moves;                 /* steps taken, for the tests */

static int bd_index(const char *c)
{
    if (!c[0] || c[1]) return c[0] ? -1 : 0;   /* longer than a byte: not on the board's flaps */
    const char *p = strchr(bd_set_chars, c[0]);
    return p ? (int)(p - bd_set_chars) : -1;
}

static void bd_tick(lv_timer_t *t)
{
    (void)t;
    bool moving = false;
    uint32_t dirty = 0;
    for (int i = 0; i < bd_n; i++)
    {
        struct bd_cell *c = &bd_cells[i];
        if (!strcmp(c->now, c->want)) continue;
        moving = true;
        if (c->wait) { c->wait--; continue; }
        if (c->pos >= 0 && c->goal >= 0)
        {
            c->pos = (int8_t)((c->pos + 1) % BD_SET_N);
            c->now[0] = bd_set_chars[c->pos];
            c->now[1] = '\0';
            if (c->pos == c->goal) strlcpy(c->now, c->want, sizeof c->now);
        }
        else
        {
            strlcpy(c->now, c->want, sizeof c->now);   /* not on the flaps: straight in */
            c->pos = (int8_t)bd_index(c->now);
        }
        dirty |= 1u << c->row;
        bd_moves++;
    }
    for (int r = 0; r < bd_nrows; r++) if (dirty & (1u << r)) lv_obj_invalidate(bd_rows[r].obj);
    if (!moving) lv_timer_pause(bd_timer);
}

/* The letter s of font f in a cell cw x ch, upright or turned: made the first
 * time it is asked for. gx, gy: where its image goes in the cell, upright (for
 * a turned one, the upright right edge and top) */
static struct bd_glyph *bd_glyph(const lv_font_t *f, const char *s, int cw, int ch, bool turned)
{
    for (int i = 0; i < bd_nglyphs; i++)
        if (bd_glyphs_c[i].f == f && bd_glyphs_c[i].turned == turned && bd_glyphs_c[i].cw == cw && bd_glyphs_c[i].ch == ch &&
            !strcmp(bd_glyphs_c[i].s, s)) return &bd_glyphs_c[i];   /* its place in the cell goes with the cell's size */
    if (!bd_glyphs_c && !(bd_glyphs_c = calloc(BD_GLYPHS_MAX, sizeof *bd_glyphs_c))) return NULL;
    if (bd_nglyphs >= BD_GLYPHS_MAX) return NULL;
    const unsigned char *u = (const unsigned char *)s;   /* the letter, from its UTF-8 */
    uint32_t letter = u[0] < 0x80 ? u[0] : u[0] < 0xe0 ? (u[0] & 0x1fu) << 6 | (u[1] & 0x3fu)
                    : u[0] < 0xf0 ? (u[0] & 0x0fu) << 12 | (u[1] & 0x3fu) << 6 | (u[2] & 0x3fu)
                    : (u[0] & 0x07u) << 18 | (u[1] & 0x3fu) << 12 | (u[2] & 0x3fu) << 6 | (u[3] & 0x3fu);
    lv_font_glyph_dsc_t g;
    if (!lv_font_get_glyph_dsc(f, &g, letter, 0) || !g.box_w || !g.box_h || !g.resolved_font ||
        g.format <= LV_FONT_GLYPH_FORMAT_NONE || g.format >= LV_FONT_GLYPH_FORMAT_IMAGE) return NULL;
    lv_draw_buf_t *db = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    if (!db) return NULL;
    const void *got = lv_font_get_glyph_bitmap(&g, db);   /* the buffer it filled, as a label's letter takes it */
    const uint8_t *src = got == (const void *)db ? db->data : got;
    uint32_t sst = got == (const void *)db ? db->header.stride : g.box_w;
    uint32_t w = turned ? g.box_h : g.box_w, h = turned ? g.box_w : g.box_h, st = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_A8);
    uint8_t *px = src ? calloc(st, h) : NULL;
    if (px)
    {
        for (uint32_t y = 0; y < g.box_h; y++)
            for (uint32_t x = 0; x < g.box_w; x++)
            {
                if (turned) px[(g.box_w - 1 - x) * st + y] = src[y * sst + x];   /* a quarter to the left */
                else px[y * st + x] = src[y * sst + x];
            }
    }
    lv_font_glyph_release_draw_data(&g);
    lv_draw_buf_destroy(db);
    if (!px) return NULL;
    struct bd_glyph *b = &bd_glyphs_c[bd_nglyphs++];
    memset(b, 0, sizeof *b);
    b->f = f;
    b->turned = turned;
    b->cw = (int16_t)cw;
    b->ch = (int16_t)ch;
    strlcpy(b->s, s, sizeof b->s);
    b->img.header.magic = LV_IMAGE_HEADER_MAGIC;
    b->img.header.cf = LV_COLOR_FORMAT_A8;
    b->img.header.w = w;
    b->img.header.h = h;
    b->img.header.stride = st;
    b->img.data = px;
    b->img.data_size = st * h;
    int lh = lv_font_get_line_height(f);       /* where the label would put it, upright in its cell */
    b->gx = (int16_t)((cw - (int)g.adv_w) / 2 + g.ofs_x + (turned ? (int)g.box_w - 1 : 0));
    b->gy = (int16_t)((ch - lh) / 2 + (f->line_height - f->base_line) - (int)g.box_h - g.ofs_y);
    return b;
}
static void bd_glyphs_free(void)
{
    for (int i = 0; i < bd_nglyphs; i++)
    {
        lv_image_cache_drop(&bd_glyphs_c[i].img);   /* the next board's letters may land at the same address */
        free((void *)bd_glyphs_c[i].img.data);
    }
    free(bd_glyphs_c);
    bd_glyphs_c = NULL;
    bd_nglyphs = 0;
}
/* A turned row: cells from the bottom of the screen up, letters from the cache */
static void bd_row_draw_turned(struct bd_row *r, lv_layer_t *layer, const lv_area_t *o)
{
    lv_draw_rect_dsc_t rd, sd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 3;
    rd.bg_color = lv_color_hex(r->bg);
    rd.bg_opa = LV_OPA_COVER;
    lv_draw_rect_dsc_init(&sd);
    sd.bg_color = lv_color_black();
    sd.bg_opa = 140;
    lv_draw_image_dsc_t id;
    lv_draw_image_dsc_init(&id);
    id.recolor = lv_color_hex(r->fg);
    id.recolor_opa = LV_OPA_COVER;
    for (int i = 0; i < r->n; i++)
    {
        int y2 = o->y2 - i * (r->cw + r->gap);
        lv_area_t a = { o->x1, y2 - r->cw + 1, o->x1 + r->ch - 1, y2 };
        lv_draw_rect(layer, &rd, &a);
        const char *t = bd_cells[r->first + i].now;
        struct bd_glyph *g = t[0] && strcmp(t, " ") ? bd_glyph(r->f, t, r->cw, r->ch, true) : NULL;
        if (g)
        {
            lv_area_t ga = { o->x1 + g->gy, y2 - g->gx, 0, 0 };
            ga.x2 = ga.x1 + g->img.header.w - 1;
            ga.y2 = ga.y1 + g->img.header.h - 1;
            id.src = &g->img;
            lv_draw_image(layer, &id, &ga);
        }
        lv_area_t sp = { o->x1 + r->ch / 2 - 1, a.y1, o->x1 + r->ch / 2, a.y2 };   /* where the flap folds */
        lv_draw_rect(layer, &sd, &sp);
    }
}
static void bd_row_draw(lv_event_t *e)
{
    struct bd_row *r = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(r->obj, &o);
    if (r->turned) { bd_row_draw_turned(r, layer, &o); return; }
    lv_draw_rect_dsc_t rd, sd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 3;
    rd.bg_color = lv_color_hex(r->bg);
    rd.bg_opa = LV_OPA_COVER;
    lv_draw_rect_dsc_init(&sd);
    sd.bg_color = lv_color_black();
    sd.bg_opa = 140;
    lv_draw_image_dsc_t id;
    lv_draw_image_dsc_init(&id);
    id.recolor = lv_color_hex(r->fg);
    id.recolor_opa = LV_OPA_COVER;
    lv_draw_label_dsc_t ld;               /* a letter the cache can't take */
    lv_draw_label_dsc_init(&ld);
    ld.font = r->f;
    ld.color = lv_color_hex(r->fg);
    ld.align = LV_TEXT_ALIGN_CENTER;
    int lh = lv_font_get_line_height(r->f);
    for (int i = 0; i < r->n; i++)
    {
        lv_area_t a = { o.x1 + i * (r->cw + r->gap), o.y1, 0, 0 };
        a.x2 = a.x1 + r->cw - 1;
        a.y2 = a.y1 + r->ch - 1;
        lv_draw_rect(layer, &rd, &a);
        const char *t = bd_cells[r->first + i].now;
        if (t[0] && strcmp(t, " "))
        {
            struct bd_glyph *g = bd_glyph(r->f, t, r->cw, r->ch, false);
            if (g)
            {
                lv_area_t ga = { a.x1 + g->gx, a.y1 + g->gy, 0, 0 };
                ga.x2 = ga.x1 + g->img.header.w - 1;
                ga.y2 = ga.y1 + g->img.header.h - 1;
                id.src = &g->img;
                lv_draw_image(layer, &id, &ga);
            }
            else
            {
                lv_area_t ta = { a.x1, a.y1 + (r->ch - lh) / 2, a.x2, a.y1 + (r->ch - lh) / 2 + lh - 1 };
                ld.text = t;
                ld.text_local = 1;
                lv_draw_label(layer, &ld, &ta);
            }
        }
        lv_area_t sp = { a.x1, a.y1 + r->ch / 2 - 1, a.x2, a.y1 + r->ch / 2 };   /* where the flap folds */
        lv_draw_rect(layer, &sd, &sp);
    }
}

/* A row of n cells at (x, y) on parent: returns the first cell's number, or -1 */
static int bd_row(lv_obj_t *parent, int x, int y, int n, int cw, int ch, int gap, const lv_font_t *f,
                  uint32_t fg, uint32_t bg)
{
    if (!bd_cells && !(bd_cells = calloc(BD_CELLS_MAX, sizeof *bd_cells))) return -1;
    if (bd_n + n > BD_CELLS_MAX || bd_nrows >= BD_ROWS_MAX) return -1;
    struct bd_row *r = &bd_rows[bd_nrows];
    *r = (struct bd_row){ box(parent), bd_n, n, cw, ch, gap, f, fg, bg, false };
    lv_obj_set_pos(r->obj, x, y);
    lv_obj_set_size(r->obj, n * (cw + gap) - gap, ch);
    lv_obj_add_event_cb(r->obj, bd_row_draw, LV_EVENT_DRAW_MAIN, r);
    for (int i = 0; i < n; i++)
    {
        struct bd_cell *c = &bd_cells[bd_n++];
        memset(c, 0, sizeof *c);
        c->row = (uint8_t)bd_nrows;
        strlcpy(c->now, " ", sizeof c->now);
        strlcpy(c->want, " ", sizeof c->want);
    }
    bd_nrows++;
    if (!bd_timer) { bd_timer = lv_timer_create(bd_tick, BD_STEP_MS, NULL); lv_timer_pause(bd_timer); }
    return r->first;
}

/* A run of text as one string per letter, at most max */
static int bd_glyphs(const char *s, char g[][8], int max)
{
    int m = 0;
    while (*s && m < max)
    {
        unsigned char u = (unsigned char)*s;
        int len = u >= 0xf0 ? 4 : u >= 0xe0 ? 3 : u >= 0xc0 ? 2 : 1, k = 0;
        for (; k < len && s[k]; k++) g[m][k] = s[k];
        g[m++][k] = '\0';
        s += k;
    }
    return m;
}
/* 1 Hebrew or Arabic, -1 a letter or digit that reads left to right, 0 a space or mark */
static int bd_dir(const char *c)
{
    unsigned char u = (unsigned char)c[0];
    if (u >= 0xd6 && u <= 0xdb) return 1;
    return u >= 0x80 || isalnum(u) ? -1 : 0;
}

/* New words for n cells from first: capitals, cut at the row's end, starting delay steps from now,
 * a step apart. Hebrew and Arabic sit at the row's right end in reading order, a Latin word or a
 * number inside them the right way round. */
static void bd_set(int first, int n, const char *text, int delay)
{
    if (first < 0 || !bd_cells) return;
    char up[256], g[32][8];
    int m = bd_glyphs(sl_upper(text ? text : "", up, sizeof up), g, n < 32 ? n : 32), at = 0;
    bool rtl = false;
    for (int i = 0; i < m; i++) rtl |= bd_dir(g[i]) == 1;
    if (rtl)
    {
        int8_t d[32];
        for (int i = 0; i < m; i++) d[i] = (int8_t)bd_dir(g[i]);
        for (int i = 0; i < m; i++)               /* a space between two Latin words stays with them */
        {
            if (d[i]) continue;
            int a = i - 1, b = i + 1;
            while (a >= 0 && !d[a]) a--;
            while (b < m && !d[b]) b++;
            d[i] = a >= 0 && b < m && d[a] == -1 && d[b] == -1 ? -2 : 1;
        }
        for (int i = 0; i < m / 2; i++)           /* the whole line turned round */
        {
            char t[8]; int8_t td = d[i];
            memcpy(t, g[i], 8); memcpy(g[i], g[m - 1 - i], 8); memcpy(g[m - 1 - i], t, 8);
            d[i] = d[m - 1 - i]; d[m - 1 - i] = td;
        }
        for (int i = 0; i < m; )                  /* and each Latin run back again */
        {
            if (d[i] > 0) { i++; continue; }
            int j = i;
            while (j < m && d[j] < 0) j++;
            for (int a = i, b = j - 1; a < b; a++, b--) { char t[8]; memcpy(t, g[a], 8); memcpy(g[a], g[b], 8); memcpy(g[b], t, 8); }
            i = j;
        }
        at = n - m;
    }
    for (int i = 0; i < n && first + i < bd_n; i++)
    {
        struct bd_cell *c = &bd_cells[first + i];
        const char *one = i >= at && i - at < m ? g[i - at] : " ";
        if (!strcmp(c->want, one)) continue;
        strlcpy(c->want, one, sizeof c->want);
        c->pos = (int8_t)bd_index(c->now);
        c->goal = (int8_t)bd_index(c->want);
        c->wait = (uint8_t)LV_MIN(255, delay + (rtl ? n - 1 - i : i));
    }
    lv_timer_resume(bd_timer);
}

static void bd_free(void)
{
    if (bd_timer) { lv_timer_delete(bd_timer); bd_timer = NULL; }
    free(bd_cells);
    bd_cells = NULL;
    bd_n = bd_nrows = 0;
    bd_glyphs_free();
}

/* the Departures board in Now Playing: the song on flaps, its place in the list, lit cells for
 * progress and the next four songs. Three looks: amber on black and white flaps share one layout;
 * the third lies on its side, every song on a line with its time. */
#define BD_PROG 17
static lv_obj_t *bd, *bd_art, *bd_sub, *bd_prog[BD_PROG], *bd_pp, *bd_clock;
static lv_image_dsc_t bd_art_dsc;
static int bd_r_title, bd_r_artist, bd_r_album, bd_r_next[4], bd_r_len[4];
static int bd_s_at[5], bd_s_song[5], bd_s_artist[5], bd_s_len[5];   /* on its side: now and the next four */
static long bd_s_ms[5];                   /* their lengths */
static char bd_s_last[5][16];              /* the times their rows show */
static int bd_nprog;
static char bd_path[MAX_PATH];
static int bd_next_key = -1;
static int bd_look;                       /* 0 amber on black, 1 white flaps, 2 on its side */
#define BD_STOCK_MAX 64
static lv_obj_t *bd_stock[BD_STOCK_MAX];
static int bd_stock_n;
static int mt_next_info(int k, char *title, size_t n, const char **artist);   /* sloppy_metro.inc */

static uint32_t bd_fg(void) { return bd_look == 1 ? 0x141414 : 0xf5b32a; }
static uint32_t bd_cellbg(void) { return bd_look == 1 ? 0xeeeae2 : 0x1c1c1e; }
static uint32_t bd_head(void) { return bd_look == 1 ? 0x3092b5 : 0xf5b32a; }
#define BD_DIM 0xa07a20

static lv_obj_t *bd_word(lv_obj_t *parent, const char *s, const lv_font_t *f, uint32_t c, int x, int y)
{
    lv_obj_t *l = text(parent, s, f, c);
    lv_obj_set_pos(l, x, y);
    return l;
}
/* On its side: o laid out at (u, v) on an 800 x 480 board, then turned a
 * quarter to the left about its corner, as the tape's words are */
static lv_obj_t *bd_turn(lv_obj_t *o, int u, int v)
{
    lv_obj_set_pos(o, v, H - 1 - u);
    lv_obj_set_style_transform_pivot_x(o, 0, 0);
    lv_obj_set_style_transform_pivot_y(o, 0, 0);
    lv_obj_set_style_transform_rotation(o, -900, 0);
    return o;
}
static lv_obj_t *bd_caps(const char *s, const lv_font_t *f, uint32_t c, int u, int v)
{
    char up[96];
    lv_obj_t *l = text(bd, "", f, c);
    lv_label_set_text(l, sl_upper(s, up, sizeof up));
    return bd_turn(l, u, v);
}
static int bd_row_turned(int u, int v, int n, int cw, int ch, const lv_font_t *f, uint32_t fg, uint32_t bg)
{
    int r = bd_row(bd, 0, 0, n, cw, ch, 2, f, fg, bg);
    if (r < 0) return r;
    struct bd_row *row = &bd_rows[bd_nrows - 1];
    int len = n * (cw + 2) - 2;
    row->turned = true;                   /* laid out on the screen as it is seen: no turning while it flips */
    lv_obj_set_pos(row->obj, v, H - u - len);
    lv_obj_set_size(row->obj, ch, len);
    return r;
}
static void bd_key_cb(lv_event_t *e)
{
    switch ((intptr_t)lv_event_get_user_data(e))
    {
        case 0: if (np_book) np_book_skip(-1); else np_skip(-1); break;
        case 1: toggle_play(); break;
        case 2: if (np_book) np_book_skip(1); else np_skip(1); break;
    }
}
/* the next four songs and their lengths, when the list or its place changed */
static void bd_next_rows(bool force)
{
    int key = something_playing() ? q_cur() * 4096 + playlist_amount() : -1;
    if (!force && key == bd_next_key) return;
    bd_next_key = key;
    for (int k = 0; k < 4; k++)
    {
        char title[96] = "", len[16] = "";
        const char *artist = "";
        long ms = 0;
        if (key >= 0 && mt_next_info(k + 1, title, sizeof title, &artist) != -2)
        {
            struct playlist_track_info info;
            int t = playlist_get_track_info(NULL, q_at(k + 1), &info) >= 0 ? sl_lib_find_path(info.filename) : -1;
            if (t >= 0 && sl_lib.tracks[t].len > 0) fmt_time(len, sizeof len, ms = sl_lib.tracks[t].len);
        }
        char right[24];                   /* the time to the right of its cells */
        snprintf(right, sizeof right, "%5s", len);
        if (bd_look == 2)
        {
            bd_s_ms[k + 1] = title[0] ? LV_MAX(ms, 1) : 0;
            bd_set(bd_s_len[k + 1], 5, len[0] ? right : "", 12 + k * 3);
            bd_set(bd_s_song[k + 1], 15, title, 12 + k * 3);
            bd_set(bd_s_artist[k + 1], 10, artist, 16 + k * 3);
            continue;
        }
        bd_set(bd_r_len[k], 5, len[0] ? right : "", 12 + k * 3);
        bd_set(bd_r_next[k], 15, title, 12 + k * 3);
    }
}
static void bd_stock_show(bool on)
{
    if (on)
    {
        for (int i = 0; i < bd_stock_n; i++) lv_obj_remove_flag(bd_stock[i], LV_OBJ_FLAG_HIDDEN);
        bd_stock_n = 0;
        if (bd) lv_obj_add_flag(bd, LV_OBJ_FLAG_HIDDEN);
        if (np_glow_owed) { np_glow_owed = false; np_glow_refresh(true); }   /* the glass, now it shows */
        nps_track_changed();                 /* and the next cover, for a swipe */
        return;
    }
    if (!bd) return;
    lv_obj_remove_flag(bd, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(bd);
    for (uint32_t i = 0; i < lv_obj_get_child_count(np) && bd_stock_n < BD_STOCK_MAX; i++)
    {
        lv_obj_t *c = lv_obj_get_child(np, i);
        if (c == bd || c == vnl_btn || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        bd_stock[bd_stock_n++] = c;
    }
    if (vnl_btn) lv_obj_move_foreground(vnl_btn);
}
static void bd_board_free(void)
{
    if (bd) { bd_stock_show(true); lv_obj_delete(bd); bd = NULL; }
    memset(&bd_art_dsc, 0, sizeof bd_art_dsc);   /* a board made again puts its cover up */
    if (vnl_btn) lv_obj_set_style_transform_rotation(vnl_btn, 0, 0);
    bd_free();
    bd_path[0] = '\0';
    bd_next_key = -1;
    bd_art = bd_sub = bd_pp = bd_clock = NULL;
    bd_nprog = 0;
    memset(bd_s_last, 0, sizeof bd_s_last);
}
/* the three keys: prev, play, next */
static void bd_keys(int x0, int y, int step, int w, int h, bool turned)
{
    static const char *const sym[3] = { LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT };
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *b = box(bd);
        lv_obj_set_size(b, w, h);
        if (turned) bd_turn(b, x0 + i * step, y);
        else lv_obj_set_pos(b, x0 + i * step, y);
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, &sl_sym_40, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(bd_look == 1 ? 0xeeeae2 : 0xe8e8e8), 0);
        lv_label_set_text(l, sym[i]);
        lv_obj_center(l);
        if (i == 1) bd_pp = l;
        on_click(b, bd_key_cb, (void *)(intptr_t)i);
    }
}
static void bd_prog_cells(int n)
{
    bd_nprog = n;
    for (int i = 0; i < n; i++)
    {
        lv_obj_t *p = bd_prog[i] = box(bd);
        lv_obj_set_style_radius(p, 2, 0);
        lv_obj_set_style_bg_color(p, lv_color_hex(bd_cellbg()), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    }
}
/* On its side, 800 x 480 read with the player turned: the round button sits
 * at the right end of the heading, so the heading lines up with it */
static bool bd_side_build(void)
{
    uint32_t fg = bd_fg(), cb = bd_cellbg();
    bd_caps(sl_tr("Departures"), &ss_bold_28, fg, 24, 82);
    bd_keys(344, 72, 76, 64, 56, true);
    bd_clock = text(bd, "", &ss_semibold_26, fg);
    lv_obj_set_width(bd_clock, 120);
    lv_obj_set_style_text_align(bd_clock, LV_TEXT_ALIGN_RIGHT, 0);
    bd_turn(bd_clock, 592, 84);
    bd_caps(sl_trk("At (board column)", "At"), &ss_semibold_18, BD_DIM, 24, 146);
    bd_caps(sl_tr("Song"), &ss_semibold_18, BD_DIM, 112, 146);
    bd_caps(sl_tr("Artist"), &ss_semibold_18, BD_DIM, 456, 146);
    bd_caps(sl_trk("Length (board column)", "Length"), &ss_semibold_18, BD_DIM, 692, 146);
    for (int k = 0; k < 5; k++)
    {
        int v = 172 + k * 54;
        bd_s_at[k] = bd_row_turned(24, v, 5, 15, 40, &ss_semibold_23, k ? fg : 0x141414, k ? cb : fg);
        bd_s_song[k] = bd_row_turned(112, v, 15, 20, 40, &ss_semibold_23, fg, cb);
        bd_s_artist[k] = bd_row_turned(456, v, 10, 20, 40, &ss_semibold_23, k ? BD_DIM : fg, cb);
        bd_s_len[k] = bd_row_turned(692, v, 5, 15, 40, &ss_semibold_23, k ? BD_DIM : fg, cb);
    }
    if (bd_s_len[4] < 0) return false;
    bd_prog_cells(15);                    /* under the song now playing */
    for (int i = 0; i < 15; i++)
    {
        lv_obj_set_pos(bd_prog[i], 172 + 44, H - (112 + i * 22) - 20);
        lv_obj_set_size(bd_prog[i], 5, 20);
    }
    return true;
}
static bool bd_board_build(void)
{
    bd_look = global_settings.sloppy_board_look >= 0 && global_settings.sloppy_board_look <= 2 ? global_settings.sloppy_board_look : 0;
    bd = box(np);
    lv_obj_set_size(bd, W, H);
    lv_obj_set_style_bg_color(bd, lv_color_hex(bd_look == 1 ? 0x1e2023 : 0x050505), 0);
    lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
    if (bd_look == 2)
    {
        if (!bd_side_build()) { bd_board_free(); return false; }
        return true;
    }
    bd_art = lv_image_create(bd);
    lv_obj_set_pos(bd_art, 24, 80);         /* under the round button */
    lv_obj_set_size(bd_art, 72, 72);
    lv_obj_set_style_radius(bd_art, SL_R_XS, 0);
    lv_obj_set_style_clip_corner(bd_art, true, 0);
    lv_obj_remove_flag(bd_art, LV_OBJ_FLAG_CLICKABLE);
    bd_word(bd, "NOW PLAYING", &ss_semibold_18, bd_head(), 112, 86);
    bd_sub = bd_word(bd, "", &ss_regular_18, 0x9a9a9a, 112, 114);
    uint32_t fg = bd_fg(), cb = bd_cellbg();
    uint32_t dim = bd_look == 1 ? 0x7a7a7a : BD_DIM;
    bd_r_title = bd_row(bd, 24, 176, 13, 30, 46, 3, &ss_bold_28, fg, cb);
    bd_r_artist = bd_row(bd, 24, 232, 17, 22, 34, 3, &ss_semibold_21, fg, cb);
    bd_r_album = bd_row(bd, 24, 272, 17, 22, 34, 3, &ss_semibold_21, dim, cb);
    bd_prog_cells(BD_PROG);
    for (int i = 0; i < BD_PROG; i++)
    {
        lv_obj_set_pos(bd_prog[i], 24 + i * 25, 322);
        lv_obj_set_size(bd_prog[i], 22, 8);
    }
    bd_word(bd, "UP NEXT", &ss_semibold_18, bd_head(), 24, 356);
    for (int k = 0; k < 4; k++)
    {
        bd_r_len[k] = bd_row(bd, 24, 390 + k * 46, 5, 15, 34, 2, &ss_semibold_21, fg, cb);   /* 10:23 fits */
        bd_r_next[k] = bd_row(bd, 112, 390 + k * 46, 15, 22, 34, 2, &ss_semibold_21, fg, cb);
    }
    if (bd_r_next[3] < 0) { bd_board_free(); return false; }
    bd_keys(48, 660, 144, 96, 80, false);
    return true;
}
static bool board_on(void) { return global_settings.sloppy_np_vinyl == 1 && np_btn_kind() == 3 && !sl_zune(); }
/* the button pressed, Now Playing opened or the choice changed */
static void bd_apply(void)
{
    if (board_on())
    {
        if (bd && bd_look != global_settings.sloppy_board_look) bd_board_free();   /* another look picked */
        if (!bd && !bd_board_build()) { global_settings.sloppy_np_vinyl = 0; vnl_btn_style(); return; }
        bd_stock_show(false);
        if (bd_look == 2 && vnl_btn)    /* the button's board turned with the rest */
        {
            lv_obj_set_style_transform_pivot_x(vnl_btn, 28, 0);
            lv_obj_set_style_transform_pivot_y(vnl_btn, 28, 0);
            lv_obj_set_style_transform_rotation(vnl_btn, -900, 0);
        }
        bd_path[0] = '\0';
        bd_next_rows(true);
    }
    else if (bd) bd_board_free();
}
/* On its side: the clock, and the time each song leaves at, from now, how
 * far this one has played and the lengths of the ones before it */
static void bd_side_times(unsigned long elapsed, long length)
{
    struct tm *tm = get_time();
    char b[16];
    clock_text(b, sizeof b, tm);
    label_if_changed(bd_clock, b);
    long now = tm->tm_hour * 3600L + tm->tm_min * 60 + tm->tm_sec;
    long at = now - (long)(elapsed / 1000);
    bool on = something_playing();
    for (int k = 0; k < 5; k++)
    {
        char s[16] = "";
        on = on && (k == 0 || bd_s_ms[k] > 0);   /* nothing leaves after an empty row */
        if (on)
        {
            struct tm t = { 0 };
            long d = ((at % 86400) + 86400) % 86400;
            t.tm_hour = (int)(d / 3600);
            t.tm_min = (int)(d / 60 % 60);
            clock_text(b, sizeof b, &t);
            snprintf(s, sizeof s, "%5s", b);
        }
        if (strcmp(s, bd_s_last[k])) { strlcpy(bd_s_last[k], s, sizeof bd_s_last[k]); bd_set(bd_s_at[k], 5, s, k * 3); }
        at += (k == 0 ? length : bd_s_ms[k]) / 1000;
    }
}
/* From np_update: the song, its place and how far it has played */
static void bd_progress(unsigned long elapsed, long length)
{
    if (!bd) return;
    struct mp3entry *id3 = audio_current_track();
    if (id3 && strcmp(bd_path, id3->path))
    {
        char tb[200];
        strlcpy(bd_path, id3->path, sizeof bd_path);
        if (bd_look == 2)
        {
            char len[16] = "", right[24];
            if (length > 0) fmt_time(len, sizeof len, length);
            snprintf(right, sizeof right, "%5s", len);
            bd_set(bd_s_song[0], 15, track_title(id3, tb, sizeof tb), 0);
            bd_set(bd_s_artist[0], 10, track_artist(id3), 4);
            bd_set(bd_s_len[0], 5, len[0] ? right : "", 8);
        }
        else
        {
            bd_set(bd_r_title, 13, track_title(id3, tb, sizeof tb), 0);
            bd_set(bd_r_artist, 17, track_artist(id3), 4);
            bd_set(bd_r_album, 17, track_album(id3), 8);
        }
    }
    if (bd_art)
    {
        bool art = np_img.data && np_art_img && !lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);
        static unsigned gen;               /* the next song's cover comes in the same buffer */
        if (art && (gen != np_art_gen || bd_art_dsc.data != np_img.data || bd_art_dsc.header.w != np_img.header.w ||
                    bd_art_dsc.header.h != np_img.header.h))
        {
            gen = np_art_gen;
            bd_art_dsc = np_img;
            lv_image_cache_drop(&bd_art_dsc);
            lv_image_set_src(bd_art, &bd_art_dsc);
            lv_image_set_inner_align(bd_art, LV_IMAGE_ALIGN_STRETCH);
        }
        lv_obj_update_flag(bd_art, LV_OBJ_FLAG_HIDDEN, !art);
    }
    if (bd_sub)
    {
        char a[16], b[16], s[96];
        fmt_time(a, sizeof a, (long)elapsed);
        fmt_time(b, sizeof b, length);
        int i = playlist_get_display_index(), n = playlist_amount();
        if (n > 0) snprintf(s, sizeof s, sl_tr("Track %d of %d  ·  %s / %s"), i, n, a, b);
        else snprintf(s, sizeof s, "%s / %s", a, b);
        label_if_changed(bd_sub, s);
    }
    int lit = length > 0 ? (int)((int64_t)elapsed * bd_nprog / length) : 0;
    for (int k = 0; k < bd_nprog; k++)
    {
        uint32_t c = k < lit ? bd_fg() : bd_cellbg();
        if (lv_obj_get_style_bg_color(bd_prog[k], 0).red != ((c >> 16) & 255)) lv_obj_set_style_bg_color(bd_prog[k], lv_color_hex(c), 0);
    }
    label_if_changed(bd_pp, is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    bd_next_rows(false);
    if (bd_look == 2) bd_side_times(elapsed, length);
}
