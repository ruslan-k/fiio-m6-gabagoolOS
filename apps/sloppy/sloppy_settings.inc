/* Settings: the home page, the row builders every page uses, and the sound,
 * buttons, control centre, time and power, and lyrics pages. Included from sloppy.c. */

/* vocabulary */
/* Every Settings page is built only from these set_* and opt_* builders, so
 * one page reads like the next: one row height, inset, icon size, hairline and
 * press. In Tiles mode set_row, set_link and set_link_sub are tiles; Zule keeps capitals on black. */
/* Big icons (Customization > Settings layout): bigger icons, and rows and
 * tiles grown to keep the same air around them. Zule keeps its own look:
 * capitals with no icons beside them, so nothing to grow. */
static bool set_big(void) { return global_settings.sloppy_big_icons == 1 && !sl_zune(); }
#define SET_ICON    (set_big() ? 48 : 36)    /* the icon square: lit_square rounds it to SL_R_SM */
#define SET_PAD_V   (SL_GUTTER + SL_SP_XS)   /* 18: a row's air above and below its words */
#define SET_ROW_H   (SET_ICON + 2 * SET_PAD_V)   /* 72 (84 big): a row at Standard, taller when its words are */
#define SET_INNER   (W - 2 * SL_GUTTER - 2)  /* a card's width inside its hairline */
#define SET_TEXT_X  (SL_INSET + SET_ICON + SL_GUTTER)   /* a row's words, after its icon */
#define SET_SWITCH_W 64                      /* style_switch's track */
#define SET_RED     (sl_theme() == 1 ? 0xc8282e : 0xff6b6e)   /* destructive words: 4.5:1 on every card */

typedef void (*opt_apply_fn)(int value);

/* Hebrew and Arabic read from the right: a row is laid out mirrored */
static bool set_rtl(void) { return global_settings.sloppy_language == 4 || global_settings.sloppy_language == 5; }
/* x is from the leading edge of the card's inside */
static void set_place(lv_obj_t *o, int x, int y, int w)
{
    /* aligned, not set: in a right-to-left box a plain position is mirrored again */
    lv_obj_align(o, LV_ALIGN_TOP_LEFT, set_rtl() ? SET_INNER - x - w : x, y);
}
static void set_align(lv_obj_t *l)
{
    lv_obj_set_style_text_align(l, set_rtl() ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
}
/* the height of s set in f at width w, wrapped */
static int set_text_h(const char *s, const lv_font_t *f, int w)
{
    lv_point_t z;
    lv_text_get_size(&z, s, f, 0, 0, w, LV_TEXT_FLAG_NONE);
    return z.y + (sl_has_arabic(s) ? sl_line_h(f) - lv_font_get_line_height(f) : 0);
}
static int set_text_w(const char *s, const lv_font_t *f)
{
    return lv_text_get_width(s, strlen(s), f, 0);
}
/* Capitals for a header, Latin-1 letters too (é to É), so "Réglages"
 * never reads "RéGLAGES": sl_upper does both */
static const char *set_caps(const char *s, char *buf, size_t n) { return sl_upper(s, buf, n); }
/* A hairline between two rows, from the words on, as the cards' edge. A
 * group remembers (bit 0 of its user data) when the next row belongs to
 * the one before it (a name over its chips) and goes without. */
static void set_sep(lv_obj_t *g, lv_obj_t *r, int x)
{
    intptr_t st = (intptr_t)lv_obj_get_user_data(g);
    lv_obj_set_user_data(g, (void *)(st & ~(intptr_t)1));
    if (sl_zune() || lv_obj_get_child_count(g) < 2 || (st & 1)) return;
    lv_obj_t *rule = box(r);
    lv_obj_add_flag(rule, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(rule, SET_INNER - x, 1);
    lv_obj_align(rule, LV_ALIGN_TOP_LEFT, set_rtl() ? 0 : x, 0);
    lv_obj_set_style_bg_color(rule, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_bg_opa(rule, 40, 0);
}
static void set_join_next(lv_obj_t *g)
{
    lv_obj_set_user_data(g, (void *)((intptr_t)lv_obj_get_user_data(g) | 1));
}
/* every row: the full width of its card, pressed in the card's pressed
 * colour (the card clips the corners of the first and last) */
static lv_obj_t *set_row_box(lv_obj_t *g, int h)
{
    lv_obj_t *r = box(g);
    lv_obj_set_size(r, lv_pct(100), h);
    lv_obj_add_style(r, &st_row, 0);
    lv_obj_add_style(r, &st_row_pr, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 0, 0);
    return r;
}

/* The small capitals over a group, in line with the words in its card. */
static lv_obj_t *set_header(lv_obj_t *body, const char *label)
{
    char up[128];
    const char *s = set_caps(sl_tr(label), up, sizeof up);
    lv_obj_t *l = text(body, s, &ss_semibold_18, C_DIM);
    lv_obj_set_style_text_letter_space(l, sl_has_arabic(s) ? 0 : 1, 0);   /* Arabic letters join */
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    set_align(l);
    lv_obj_set_style_pad_top(l, SL_GUTTER + SL_SP_XS, 0);
    lv_obj_set_style_pad_bottom(l, SL_SP_S, 0);
    lv_obj_set_style_pad_hor(l, sl_zune() ? SL_SP_XS : SL_INSET + 1, 0);   /* + the card's hairline */
    sl_label_deep(l);
    return l;
}
/* A header (when given) and the rounded card its rows go in. */
static lv_obj_t *set_group(lv_obj_t *body, const char *label)
{
    if (label) set_header(body, label);
    lv_obj_t *g = box(body);
    lv_obj_set_size(g, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(g, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(g, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    sl_elevate(g, SL_E1, 0);
    lv_obj_set_style_clip_corner(g, true, 0);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
    if (!label) lv_obj_set_style_margin_top(g, SL_SP_S, 0);
    return g;
}
/* Words under a card, on what its rows do. */
static void opt_note(lv_obj_t *body, const char *s)
{
    lv_obj_t *n = text(body, s, &ss_regular_16, C_SUB);
    lv_obj_set_width(n, lv_pct(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    set_align(n);
    lv_obj_set_style_pad_top(n, SL_SP_S, 0);
    lv_obj_set_style_pad_hor(n, sl_zune() ? SL_SP_XS : SL_INSET + 1, 0);
    sl_label_deep(n);
    /* under an empty state: centred with it, not hanging off its edge */
    int32_t k = lv_obj_get_index(n);
    if (k > 0 && sl_empty_last && lv_obj_get_child(body, k - 1) == sl_empty_last)
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
}
/* A note on centred content above it (a pairing code): centred too */
static void opt_note_centred(lv_obj_t *body, const char *s)
{
    opt_note(body, s);
    lv_obj_set_style_text_align(lv_obj_get_child(body, -1), LV_TEXT_ALIGN_CENTER, 0);
}
/* A group, and words under it on what its rows do. */
static lv_obj_t *opt_card(lv_obj_t *body, const char *title, const char *note)
{
    lv_obj_t *c = set_group(body, title);
    if (note) opt_note(body, note);
    return c;
}
/* Words inside a card: a readout or an explanation. Returns the label. */
static lv_obj_t *set_text(lv_obj_t *g, const char *s, uint32_t color)
{
    int w = SET_INNER - 2 * SL_INSET;
    lv_obj_t *r = box(g);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(r, SL_INSET, 0);
    lv_obj_set_style_pad_ver(r, SET_PAD_V, 0);
    lv_obj_t *l = text(r, s, &ss_regular_18, color);
    {   /* the last two words go together, in whatever language: "undone." had sat alone */
        static char kept[512];
        const char *t = lv_label_get_text(l), *sp = strrchr(t, ' ');
        if (sp && sp != strchr(t, ' ') && strlen(t) + 2 < sizeof kept)
        {
            snprintf(kept, sizeof kept, "%.*s\xc2\xa0%s", (int)(sp - t), t, sp + 1);
            lv_label_set_text(l, kept);
        }
    }
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    set_align(l);
    sl_label_deep(l);
    uint32_t kids = lv_obj_get_child_count(r);
    set_sep(g, r, SL_INSET);
    /* the hairline on the card's other rules: the row's
     * padding had moved it 20 in and 18 down, onto the words */
    if (lv_obj_get_child_count(r) > kids)
        lv_obj_align(lv_obj_get_child(r, -1), LV_ALIGN_TOP_LEFT, (set_rtl() ? 0 : SL_INSET) - SL_INSET, -SET_PAD_V);
    return l;
}

/* A rounded tile holding a symbol, lit from above. */
static lv_obj_t *set_icon(lv_obj_t *parent, const char *sym, uint32_t tint, int size)
{
    lv_obj_t *ic = lit_square(parent, tint, size);
    /* the symbol about half the square: 18 in 36, 24 in 48, 28 in 56, 32 in 72 */
    lv_obj_center(text(ic, sym, size > 60 ? &sl_sym_32 : size > 50 ? &sl_sym_28
                                : size > 44 ? &sl_sym_24 : size > 40 ? &sl_sym_22
                                : &sl_sym_18, 0xfefefe));
    return ic;
}
static int set_chevron_w(void)
{
    static int w;
    if (!w) w = set_text_w(LV_SYMBOL_RIGHT, &sl_sym_16);
    return w;
}
/* The row that opens something. Children in order: name, value (when
 * given), icon, chevron.
 * Zule: the name in capitals at the edge, the value under it, nothing else. */
/* a row's name on one line, or on two when it is too long for one (the largest text) */
static int set_name_h(const char *s, int w)
{
    int lh = lv_font_get_line_height(&ss_semibold_21);
    return set_text_w(s, &ss_semibold_21) > w ? 2 * lh : lh;
}
/* what a value may take of a row: its share, or all that a short name leaves */
static int set_val_most(int room, int share, const char *name, const char *line)
{
    return LV_MAX(room * share / 100, room - SL_GUTTER - LV_MAX(set_text_w(name, &ss_semibold_21), set_text_w(line, &ss_regular_16)));
}
static lv_obj_t *set_action(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                            lv_event_cb_t cb, void *ud)
{
    if (sl_zune())
    {
        char up[96];
        int lh1 = lv_font_get_line_height(&ss_semibold_23), lh2 = t2 ? lv_font_get_line_height(&ss_regular_16) : 0;
        int rh = LV_MAX(t2 ? SET_ROW_H + 2 * SL_SP_S : SET_ROW_H, lh1 + lh2 + 2 * SET_PAD_V), ty = (rh - lh1 - lh2) / 2;
        lv_obj_t *r = set_row_box(g, rh);
        lv_obj_t *a = text(r, sl_upper(sl_tr(t1), up, sizeof up), &ss_semibold_23, C_TEXT);
        lv_obj_set_pos(a, 6, ty);
        lv_obj_set_size(a, SET_INNER - 12, lh1);
        lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
        if (t2)
        {
            lv_obj_t *b = text(r, t2, &ss_regular_16, C_SUB);
            lv_obj_set_pos(b, 6, ty + lh1);
            lv_obj_set_size(b, SET_INNER - 12, lh2);
            lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
        }
        if (cb) on_click(r, cb, ud);
        return r;
    }
    const char *s2 = t2 ? sl_tr(t2) : NULL;
    int tx = sym ? SET_TEXT_X : SL_INSET;
    int end = SL_INSET + set_chevron_w() + SL_SP_S;         /* what the chevron takes from the far edge */
    int room = SET_INNER - tx - end;
    int vw = s2 && s2[0] ? LV_MIN(set_text_w(s2, &ss_regular_18), set_val_most(room, 45, sl_tr(t1), "")) : 0;
    int lw = room - (vw ? vw + SL_GUTTER : 0);
    int lh = set_name_h(sl_tr(t1), lw), vh = lv_font_get_line_height(&ss_regular_18);
    int h = LV_MAX(SET_ROW_H, lh + sl_line_h(&ss_semibold_21) - lv_font_get_line_height(&ss_semibold_21) + 2 * SET_PAD_V);
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *a = text(r, t1, &ss_semibold_21, C_TEXT);
    lv_obj_set_size(a, lw, lh);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    sl_label_deep(a);
    set_place(a, tx, (h - lh) / 2, lw);
    if (t2)
    {
        lv_obj_t *b = text(r, t2, &ss_regular_18, C_SUB);
        lv_obj_set_size(b, vw, vh);
        lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(b, set_rtl() ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
        sl_label_deep(b);
        set_place(b, SET_INNER - end - vw, (h - vh) / 2, vw);
    }
    if (sym) set_place(set_icon(r, sym, tint, SET_ICON), SL_INSET, (h - SET_ICON) / 2, SET_ICON);
    lv_obj_t *ch = text(r, set_rtl() ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT, &sl_sym_16, C_DIM);
    lv_obj_align(ch, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
    set_sep(g, r, tx);
    if (cb) on_click(r, cb, ud);
    return r;
}
/* Tiles mode: on every page under Settings, a row that only opens another page
 * (set_row, set_link, set_link_sub) is a tile over its group's card; rows that
 * set something stay in the card. Zule never has tiles. */
static bool set_tiles_on(void) { return global_settings.sloppy_settings_tiles == 1 && !sl_zune(); }
#define SET_TILE_ONLY 0x1000000u   /* or'd into a tint: the icon is the tile's, the row goes without one */
static lv_obj_t *set_link_tile(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                               lv_event_cb_t cb, void *ud);
/* A way on to another page: set_action's row, or a tile in Tiles mode.
 * Children either way: name, value, then the rest. */
static lv_obj_t *set_link(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                          lv_event_cb_t cb, void *ud)
{
    if (set_tiles_on()) return set_link_tile(g, sym, tint, t1, t2, cb, ud);
    return set_action(g, tint & SET_TILE_ONLY ? NULL : sym, tint & 0xffffff, t1, t2, cb, ud);
}
/* The same with a line under the row's name (set_action_sub); a tile has
 * no room for a line, so it shows the value in its corner (NULL: none). */
static lv_obj_t *set_link_sub(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *line,
                              const char *value, lv_event_cb_t cb, void *ud)
{
    if (set_tiles_on()) return set_link_tile(g, sym, tint, t1, value, cb, ud);
    return set_action_sub(g, tint & SET_TILE_ONLY ? NULL : sym, tint & 0xffffff, t1, line, cb, ud);
}
static lv_obj_t *set_row(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2, intptr_t ud)
{
    return set_link(g, sym, tint, t1, t2, card_row_cb, (void *)ud);
}
static lv_obj_t *set_action_val(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                                const char *val, lv_event_cb_t cb, void *ud);
/* The row that opens something, with a line under its name where a value
 * at the end would not fit (a device, a network, what a row does).
 * Children: name, line, icon (when given), chevron. */
static lv_obj_t *set_action_sub(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                                lv_event_cb_t cb, void *ud)
{
    return set_action_val(g, sym, tint, t1, t2, NULL, cb, ud);
}
/* The same with what it is set to at the end, as set_action has it (its
 * last child; Zule has room for one line, and shows the value). */
static int set_val_w(const char *v, int tx, const char *name, const char *line)
{
    int room = SET_INNER - tx - SL_INSET - set_chevron_w() - SL_SP_S;
    return v[0] ? LV_MIN(set_text_w(v, &ss_regular_18), set_val_most(room, 40, name, line)) : 0;
}
static lv_obj_t *set_action_val(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                                const char *val, lv_event_cb_t cb, void *ud)
{
    if (sl_zune()) return set_action(g, sym, tint, t1, val ? val : t2, cb, ud);
    int tx = sym ? SET_TEXT_X : SL_INSET;
    int vw = val ? set_val_w(sl_tr(val), tx, sl_tr(t1), t2 ? sl_tr(t2) : "") : 0;
    int lw = SET_INNER - tx - SL_INSET - set_chevron_w() - SL_SP_S - (vw ? vw + SL_GUTTER : 0);
    int lh1 = set_name_h(sl_tr(t1), lw), lh2 = lv_font_get_line_height(&ss_regular_16);
    int deep = sl_line_h(&ss_regular_16) - lh2;
    /* a line too long for one goes on to a second, not cut short (Doom's at the largest text) */
    const char *s2 = t2 ? sl_tr(t2) : "";
    if (s2[0] && set_text_h(s2, &ss_regular_16, lw) > lh2 * 3 / 2) lh2 *= 2;
    int h = LV_MAX(SET_ROW_H + SL_GUTTER, lh1 + lh2 + deep + 2 * SET_PAD_V), y = (h - lh1 - lh2 - deep) / 2;
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *a = text(r, t1, &ss_semibold_21, C_TEXT);
    lv_obj_set_size(a, lw, lh1);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    sl_label_deep(a);
    set_place(a, tx, y, lw);
    lv_obj_t *b = text(r, t2 ? t2 : "", &ss_regular_16, C_SUB);
    const char *gap = strrchr(s2, ' '), *two = gap;
    while (two && two > s2 && two[-1] != ' ') two--;     /* where the last two words start */
    if (lh2 > lv_font_get_line_height(&ss_regular_16) && gap && set_text_w(two, &ss_regular_16) <= lw)
    {
        char kept[256];   /* on two lines, the last two words go together: "program" had sat alone */
        snprintf(kept, sizeof kept, "%.*s\xc2\xa0%s", (int)(gap - s2), s2, gap + 1);
        lv_label_set_text(b, kept);
    }
    lv_obj_set_size(b, lw, lh2);
    lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
    set_align(b);
    sl_label_deep(b);
    set_place(b, tx, y + lh1, lw);
    if (sym) set_place(set_icon(r, sym, tint, SET_ICON), SL_INSET, (h - SET_ICON) / 2, SET_ICON);
    lv_obj_t *ch = text(r, set_rtl() ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT, &sl_sym_16, C_DIM);
    lv_obj_align(ch, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
    set_sep(g, r, tx);
    if (val)
    {
        int vh = lv_font_get_line_height(&ss_regular_18);
        lv_obj_t *v = text(r, val, &ss_regular_18, C_SUB);
        lv_obj_set_size(v, vw, vh);
        lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(v, set_rtl() ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
        sl_label_deep(v);
        set_place(v, SET_INNER - SL_INSET - set_chevron_w() - SL_SP_S - vw, (h - vh) / 2, vw);
    }
    if (cb) on_click(r, cb, ud);
    return r;
}
/* A row's own small round button at its far end in place of the chevron
 * (child chevron): forget a device or a network. Its last child. */
static lv_obj_t *set_row_button(lv_obj_t *r, int chevron, const char *sym, lv_event_cb_t cb, void *ud)
{
    if (!sl_zune()) lv_obj_add_flag(lv_obj_get_child(r, chevron), LV_OBJ_FLAG_HIDDEN);   /* Zule draws none */
    /* the name and its line end before the button, which is wider than the chevron */
    int d = SL_TAP - 2 + SL_GUTTER - SL_INSET - set_chevron_w();   /* and SL_SP_S clear of it */
    for (int i = 0; i < 2 && !sl_zune(); i++)
    {
        lv_obj_t *l = lv_obj_get_child(r, i);
        lv_obj_set_width(l, lv_obj_get_style_width(l, 0) - d);
        if (set_rtl()) lv_obj_align(l, LV_ALIGN_TOP_LEFT, lv_obj_get_style_x(l, 0) + d, lv_obj_get_style_y(l, 0));
    }
    /* Zule: its capitals run the row's width, and end before the button too */
    for (int i = 0; i < 2 && sl_zune() && i < (int)lv_obj_get_child_count(r); i++)
    {
        lv_obj_t *l = lv_obj_get_child(r, i);
        int w = SET_INNER - SL_GUTTER - (SL_TAP - 2) - SL_SP_S - 6;
        lv_obj_set_width(l, w);
        if (set_rtl()) lv_obj_set_x(l, SET_INNER - 6 - w);
    }
    lv_obj_t *x = box(r);
    lv_obj_set_size(x, SL_TAP - 2, SL_TAP - 2);
    lv_obj_align(x, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_GUTTER : -SL_GUTTER, 0);
    lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(x, lv_color_hex(C_CARD_P), 0);
    lv_obj_set_style_bg_opa(x, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(x, lv_color_mix(lv_color_hex(C_TEXT), lv_color_hex(C_CARD_P), 40), LV_STATE_PRESSED);
    press_motion(x);
    lv_obj_center(text(x, sym, &sl_sym_18, C_SUB));
    on_click(x, cb, ud);
    lv_obj_remove_flag(x, LV_OBJ_FLAG_EVENT_BUBBLE);
    return x;
}
/* A one-line text field as the first row of a group (a password, a
 * token): the card is the field, the accent cursor shows where typing goes. */
static lv_obj_t *set_field(lv_obj_t *g)
{
    lv_obj_t *ta = lv_textarea_create(g);
    lv_textarea_set_one_line(ta, true);
    lv_obj_set_width(ta, lv_pct(100));
    lv_obj_set_style_text_font(ta, &ss_semibold_23, 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_border_width(ta, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(ta, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_radius(ta, 0, 0);
    lv_obj_set_style_pad_hor(ta, SL_INSET, 0);
    lv_obj_set_style_pad_ver(ta, SL_GUTTER, 0);   /* a field keeps its 14: three of them clear the keyboard at Largest */
    lv_obj_set_style_text_color(ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(C_ACCENT_UI), LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    return ta;
}
/* A page that asks before something big: what will happen in a card
 * under its header, then the way back first and the way on below it (in
 * red when it cannot be undone). */
static void set_confirm(lv_obj_t *body, const char *header, const char *what, const char *keep, const char *keep_sub,
                        lv_event_cb_t keep_cb, const char *go, const char *go_sub, lv_event_cb_t go_cb, bool danger)
{
    lv_obj_t *g = set_group(body, header);
    set_text(g, what, C_TEXT);
    g = set_group(body, NULL);
    lv_obj_set_style_margin_top(g, SL_GUTTER + SL_SP_XS, 0);
    set_action_sub(g, LV_SYMBOL_LEFT, 0x66738a, keep, keep_sub, keep_cb, NULL);
    lv_obj_t *r = set_action_sub(g, danger ? LV_SYMBOL_TRASH : LV_SYMBOL_RIGHT, danger ? 0xe5484d : 0x2d7ff0, go, go_sub,
                                 go_cb, NULL);
    if (danger) lv_obj_set_style_text_color(lv_obj_get_child(r, 0), lv_color_hex(SET_RED), 0);
}
/* A row that only says something: no chevron, no press. */
static lv_obj_t *set_info(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2, bool sub)
{
    lv_obj_t *r = sub ? set_action_sub(g, sym, tint, t1, t2, NULL, NULL) : set_action(g, sym, tint, t1, t2, NULL, NULL);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    if (!sl_zune()) lv_obj_add_flag(lv_obj_get_child(r, (t2 || sub ? 2 : 1) + (sym ? 1 : 0)), LV_OBJ_FLAG_HIDDEN);   /* the chevron */
    return r;
}
/* Rows that do nothing for now (Line out, Untouched hold them): dimmed and
 * still, each as it was set, and back as they were when the hold ends. A
 * card's rows dim, not the card; a header or a note dims itself. */
static lv_obj_tree_walk_res_t set_held_walk(lv_obj_t *o, void *on)
{
    lv_obj_set_state(o, LV_STATE_DISABLED, on != NULL);
    return LV_OBJ_TREE_WALK_NEXT;
}
static void set_held_opa(lv_obj_t *o, bool on)
{
    if (on) lv_obj_set_style_opa(o, LV_OPA_40, 0);
    else lv_obj_remove_local_style_prop(o, LV_STYLE_OPA, 0);
}
static void set_held(lv_obj_t *o, bool on)
{
    if (!o) return;
    lv_obj_tree_walk(o, set_held_walk, on ? o : NULL);
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) set_held_opa(lv_obj_get_child(o, i), on);
    if (!n) set_held_opa(o, on);
}
/* With Untouched on, a page of what it holds back says so first (kept:
 * what comes back), and untouched_hold_below() dims all under it. */
static lv_obj_t *untouched_note(lv_obj_t *body, const char *kept)
{
    if (!global_settings.sloppy_untouched) return NULL;
    set_info(set_group(body, NULL), LV_SYMBOL_AUDIO, 0x66738a, "Untouched is on", NULL, false);
    opt_note(body, kept);
    return lv_obj_get_child(body, -1);
}
static void untouched_hold_below(lv_obj_t *body, lv_obj_t *note)
{
    if (!note) return;
    for (uint32_t i = lv_obj_get_index(note) + 1; i < lv_obj_get_child_count(body); i++)
        set_held(lv_obj_get_child(body, i), true);
}
/* A row that resets or forgets: red words, its icon, no chevron. */
static lv_obj_t *set_danger(lv_obj_t *g, const char *sym, const char *t1, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = set_action(g, sym, 0xe5484d, t1, NULL, cb, ud);
    lv_obj_set_style_text_color(lv_obj_get_child(r, 0), lv_color_hex(sl_zune() ? 0xff6b6e : SET_RED), 0);
    if (!sl_zune()) lv_obj_add_flag(lv_obj_get_child(r, sym ? 2 : 1), LV_OBJ_FLAG_HIDDEN);   /* the chevron */
    return r;
}
/* One choice of several. Children: name, tick, then the icon when there
 * is one. set_check_mark() moves the tick. */
static lv_obj_t *set_check(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, bool on,
                           lv_event_cb_t cb, void *ud)
{
    int tx = sym ? SET_TEXT_X : SL_INSET, tick = set_text_w(LV_SYMBOL_OK, &sl_sym_18);
    int lw = SET_INNER - tx - SL_INSET - tick - SL_SP_S;
    const lv_font_t *f = &ss_semibold_21;
    int lh = set_text_h(sl_tr(t1), f, lw), h = LV_MAX(SET_ROW_H, lh + 2 * SET_PAD_V);
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *a = text(r, t1, f, C_TEXT);
    lv_obj_set_width(a, lw);
    lv_label_set_long_mode(a, LV_LABEL_LONG_WRAP);
    set_align(a);
    sl_label_deep(a);
    set_place(a, tx, (h - lh) / 2, lw);
    lv_obj_t *t = text(r, LV_SYMBOL_OK, &sl_sym_18, C_ACCENT_TXT);
    lv_obj_align(t, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
    lv_obj_update_flag(t, LV_OBJ_FLAG_HIDDEN, !on);
    if (sym) set_place(set_icon(r, sym, tint, SET_ICON), SL_INSET, (h - SET_ICON) / 2, SET_ICON);
    set_sep(g, r, tx);
    if (cb) on_click(r, cb, ud);
    return r;
}
/* set_check with a picture in the icon's place and a line under the name.
 * Children: name, tick, picture, line (when given); the caller draws the picture, SET_PIC_W by SET_PIC_H. */
static lv_obj_t *set_pick(lv_obj_t *g, const char *t1, const char *t2, bool on, lv_event_cb_t cb, void *ud)
{
    int tx = SL_INSET + SET_PIC_W + SL_GUTTER, tick = set_text_w(LV_SYMBOL_OK, &sl_sym_18);
    int lw = SET_INNER - tx - SL_INSET - tick - SL_SP_S;
    const char *s2 = t2 ? sl_tr(t2) : NULL;
    int h1 = set_text_h(sl_tr(t1), &ss_semibold_21, lw), h2 = s2 ? set_text_h(s2, &ss_regular_16, lw) : 0;
    int words = h1 + (s2 ? SL_SP_XS + h2 : 0);
    int h = LV_MAX(SET_PIC_H + 2 * SET_PAD_V, words + 2 * SET_PAD_V), y = (h - words) / 2;
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *a = text(r, t1, &ss_semibold_21, C_TEXT);
    lv_obj_set_width(a, lw);
    lv_label_set_long_mode(a, LV_LABEL_LONG_WRAP);
    set_align(a);
    sl_label_deep(a);
    set_place(a, tx, y, lw);
    lv_obj_t *t = text(r, LV_SYMBOL_OK, &sl_sym_18, C_ACCENT_TXT);
    lv_obj_align(t, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
    lv_obj_update_flag(t, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_t *pic = box(r);
    lv_obj_set_size(pic, SET_PIC_W, SET_PIC_H);
    set_place(pic, SL_INSET, (h - SET_PIC_H) / 2, SET_PIC_W);
    if (s2)
    {
        lv_obj_t *n = text(r, t2, &ss_regular_16, C_SUB);
        lv_obj_set_width(n, lw);
        lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
        set_align(n);
        sl_label_deep(n);
        set_place(n, tx, y + h1 + SL_SP_XS, lw);
    }
    set_sep(g, r, tx);
    if (cb) on_click(r, cb, ud);
    return r;
}
/* the little screen most pictures are drawn on: the page's own ground,
 * rounded as an icon, its hairline */
static lv_obj_t *set_pic_screen(lv_obj_t *pic, int w, int h, uint32_t bg)
{
    lv_obj_t *s = box(pic);
    lv_obj_set_size(s, w, h);
    lv_obj_center(s);
    lv_obj_set_style_radius(s, SL_R_SM, 0);
    lv_obj_set_style_clip_corner(s, true, 0);
    lv_obj_set_style_bg_color(s, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_border_opa(s, 40, 0);
    lv_obj_set_style_border_width(s, 1, 0);
    lv_obj_set_style_border_post(s, true, 0);   /* over what is drawn in it */
    return s;
}
static void set_check_mark(lv_obj_t *chosen)
{
    lv_obj_t *g = lv_obj_get_parent(chosen);
    for (uint32_t i = 0; i < lv_obj_get_child_count(g); i++)
    {
        lv_obj_t *r = lv_obj_get_child(g, i);
        if (lv_obj_get_child_count(r) > 1) lv_obj_update_flag(lv_obj_get_child(r, 1), LV_OBJ_FLAG_HIDDEN, r != chosen);
    }
}

static void opt_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    opt_apply_fn apply = (opt_apply_fn)lv_event_get_user_data(e);
    if (!apply) return;                    /* the caller's own handler does the rest */
    apply(lv_obj_has_state(sw, LV_STATE_CHECKED));
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static void opt_row_toggle_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_user_data(e);
    if (lv_obj_has_state(sw, LV_STATE_DISABLED)) return;
    if (lv_obj_has_state(sw, LV_STATE_CHECKED)) lv_obj_remove_state(sw, LV_STATE_CHECKED);
    else lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_send_event(sw, LV_EVENT_VALUE_CHANGED, NULL);
}
/* A name, a line on it when given, and a switch; a tap anywhere on the row
 * flips it (the switch is 5 mm wide on the R1's 311 ppi panel). Children:
 * name, line (when given), switch. Returns the switch. */
/* a name ending in brackets, "DSD gain compensation (+6 dB)": them and the
 * word before them kept together (no-break spaces), or at the largest text
 * "(+6 dB)" sat alone on the last line; s itself when it has none */
static const char *set_bind_tail(const char *s, char *b, size_t n)
{
    size_t len = strlen(s);
    const char *o = strrchr(s, '(');
    if (!len || !o || o == s || s[len - 1] != ')') return s;
    const char *from = o;
    while (from > s && from[-1] == ' ') from--;
    while (from > s && from[-1] != ' ') from--;   /* the word before them */
    size_t k = 0;
    for (const char *p = s; *p; p++)
    {
        if (k + 3 > n) return s;
        if (*p == ' ' && p >= from) { b[k++] = '\xc2'; b[k++] = '\xa0'; }
        else b[k++] = *p;
    }
    b[k] = '\0';
    return b;
}
static lv_obj_t *set_switch_ex(lv_obj_t *g, const char *sym, uint32_t tint, const char *label, const char *note,
                               bool on, opt_apply_fn apply)
{
    int tx = sym && !sl_zune() ? SET_TEXT_X : SL_INSET;
    int w = SET_INNER - tx - SL_INSET - SET_SWITCH_W - SL_GUTTER;
    const char *s1 = sl_tr(label), *s2 = note ? sl_tr(note) : NULL;
    char kept[160];
    s1 = set_bind_tail(s1, kept, sizeof kept);
    int h1 = set_text_h(s1, &ss_semibold_21, w), h2 = s2 ? set_text_h(s2, &ss_regular_16, w) : 0;
    int body = h1 + (s2 ? SL_SP_XS + h2 : 0), h = LV_MAX(SET_ROW_H, body + 2 * SET_PAD_V), y = (h - body) / 2;
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *l = text(r, label, &ss_semibold_21, C_TEXT);
    lv_label_set_text(l, s1);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    set_align(l);
    sl_label_deep(l);
    set_place(l, tx, y, w);
    if (s2)
    {
        lv_obj_t *n = text(r, note, &ss_regular_16, C_SUB);
        lv_obj_set_width(n, w);
        lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
        set_align(n);
        sl_label_deep(n);
        set_place(n, tx, y + h1 + SL_SP_XS, w);
    }
    lv_obj_t *sw = lv_switch_create(r);
    style_switch(sw);
    set_place(sw, SET_INNER - SL_INSET - SET_SWITCH_W, (h - lv_obj_get_style_height(sw, 0)) / 2, SET_SWITCH_W);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, opt_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)apply);
    if (sym && !sl_zune()) set_place(set_icon(r, sym, tint, SET_ICON), SL_INSET, (h - SET_ICON) / 2, SET_ICON);
    set_sep(g, r, tx);
    on_click(r, opt_row_toggle_cb, sw);
    return sw;
}
static lv_obj_t *set_switch(lv_obj_t *g, const char *label, const char *note, bool on, opt_apply_fn apply)
{
    return set_switch_ex(g, NULL, 0, label, note, on, apply);
}
static lv_obj_t *opt_switch(lv_obj_t *c, const char *label, bool on, opt_apply_fn apply)
{
    return set_switch(c, label, NULL, on, apply);
}

/* A choice of a few: what its row keeps, in the look it was made in (Customization > Settings > Choices) */
enum { OPT_BLOCKS, OPT_LIST, OPT_LINE, OPT_PILLS };
struct opt_pick { opt_apply_fn apply; const char *const *names; int n, sel, look; bool named; };
static void opt_chips_mark(lv_obj_t *row, int sel)
{
    struct opt_pick *k = lv_obj_get_user_data(row);
    if (!k) return;
    k->sel = sel;
    if (k->look == OPT_LINE)             /* the value at its end, or as the row's only words */
    {
        char up[96];
        const char *s = sl_tr(sel >= 0 && sel < k->n ? k->names[sel] : "Not set");
        lv_label_set_text(lv_obj_get_child(row, k->named ? 1 : 0), sl_zune() && !k->named ? sl_upper(s, up, sizeof up) : s);
        return;
    }
    for (int i = 0; i < k->n; i++)
    {
        lv_obj_t *chip = lv_obj_get_child(row, i), *l = lv_obj_get_child(chip, 0);
        bool on = i == sel;
        if (k->look == OPT_LIST)
        {
            lv_obj_set_style_text_font(l, on ? &ss_semibold_18 : &ss_regular_18, 0);
            lv_obj_update_flag(lv_obj_get_child(chip, 1), LV_OBJ_FLAG_HIDDEN, !on);
            continue;
        }
        lv_obj_set_style_bg_color(chip, lv_color_hex(on ? C_ACCENT_UI : C_CARD_P), 0);
        lv_obj_set_style_bg_color(chip, lv_color_mix(lv_color_hex(C_TEXT), lv_color_hex(on ? C_ACCENT_UI : C_CARD_P), 40),
                                  LV_STATE_PRESSED);
        lv_obj_set_style_text_color(l, lv_color_hex(on ? sl_ink_on(C_ACCENT_UI) : C_TEXT), 0);
    }
}
static void opt_picked(lv_obj_t *row, int i)
{
    opt_apply_fn apply = ((struct opt_pick *)lv_obj_get_user_data(row))->apply;
    opt_chips_mark(row, i);
    apply(i);                            /* may build the page again: the row is not touched after it */
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static void opt_chip_cb(lv_event_t *e)
{
    opt_picked(lv_obj_get_parent(lv_event_get_current_target(e)), (int)(intptr_t)lv_event_get_user_data(e));
}
static const char *opt_name;             /* the last opt_label's words, for the one-line look */
/* A name over a row of choices (opt_chips next) */
static void opt_label(lv_obj_t *c, const char *s)
{
    opt_name = s;
    int w = SET_INNER - 2 * SL_INSET, h1 = set_text_h(sl_tr(s), &ss_semibold_21, w);
    lv_obj_t *r = box(c);
    lv_obj_set_size(r, lv_pct(100), SET_PAD_V + h1);
    lv_obj_t *l = text(r, s, &ss_semibold_21, C_TEXT);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    set_align(l);
    sl_label_deep(l);
    set_place(l, SL_INSET, SET_PAD_V, w);
    set_sep(c, r, SL_INSET);
    set_join_next(c);
}
/* One bar of choices, one chosen: equal cells a hair apart, in as few rows as the names fit (every
 * row fills the bar, and none is one cell under a row of more). Only the bar's own corners are
 * round. */
#define OPT_GAP 2
enum { OPT_LEFT = 1, OPT_TOP = 2, OPT_RIGHT = 4, OPT_BOTTOM = 8 };   /* a cell's sides on the bar's edge */
/* round where two of the bar's edges meet: drawn past the cell's other sides and cut at the cell, no layer */
static void opt_cell_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    int side = (int)(intptr_t)lv_event_get_user_data(e);
    lv_area_t a, keep = layer->_clip_area, cut;
    lv_obj_get_coords(o, &a);
    if (!lv_area_intersect(&cut, &keep, &a)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.base.layer = layer;
    d.bg_color = lv_obj_get_style_bg_color_filtered(o, LV_PART_MAIN);
    d.bg_opa = lv_obj_get_style_opa_recursive(o, LV_PART_MAIN);
    d.radius = sl_zune() ? 0 : LV_MIN(SL_R_SM, lv_area_get_height(&a) / 2);
    if (!(side & OPT_LEFT)) a.x1 -= d.radius;
    if (!(side & OPT_RIGHT)) a.x2 += d.radius;
    if (!(side & OPT_TOP)) a.y1 -= d.radius;
    if (!(side & OPT_BOTTOM)) a.y2 += d.radius;
    layer->_clip_area = cut;
    lv_draw_rect(layer, &d, &a);
    layer->_clip_area = keep;
}
/* cells in row r of n choices on rows rows: as even as they go, the longer rows first */
static int opt_row_cells(int n, int rows, int r) { return n / rows + (r < n % rows); }
/* a cell's or a pill's words */
static lv_obj_t *opt_words(lv_obj_t *chip, const char *name, int w)
{
    lv_obj_t *l = text(chip, name, &ss_semibold_18, C_TEXT);
    /* a Hebrew or Arabic name that starts with a Latin word ("DAC ב-USB") reads from the right all the same */
    for (const unsigned char *q = (const unsigned char *)lv_label_get_text(l); set_rtl() && *q; q++)
        if (*q >= 0xd6 && *q <= 0xdb) { lv_obj_set_style_base_dir(l, LV_BASE_DIR_RTL, 0); break; }
    if (set_text_w(lv_label_get_text(l), &ss_semibold_18) > w)
    {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    sl_label_deep(l);
    return l;
}
static lv_obj_t *opt_bar(lv_obj_t *c, const char *const *names, int n, bool joined)
{
    const lv_font_t *f = &ss_semibold_18;
    int inner = SET_INNER - 2 * SL_INSET, rows = 1, top = joined ? SL_SP_S + SL_SP_XS : SET_PAD_V;
    for (; rows < n; rows++)
    {
        if (n / rows == 1) continue;     /* one cell under two */
        bool fits = true;
        for (int r = 0, i = 0; r < rows; r++)
            for (int k = opt_row_cells(n, rows, r), room = (inner - OPT_GAP * (k - 1)) / k - 2 * SL_SP_S; k > 0; k--, i++)
                if (set_text_w(sl_tr(names[i]), f) > room) fits = false;
        if (fits) break;
    }
    int ch = LV_MAX(46, sl_line_h(f) + 2 * SL_SP_S);
    if (rows == n)                       /* a name too long for the whole bar goes on two lines */
        for (int i = 0; i < n; i++) ch = LV_MAX(ch, set_text_h(sl_tr(names[i]), f, inner - 2 * SL_SP_S) + 2 * SL_SP_S);
    lv_obj_t *row = box(c);
    lv_obj_set_size(row, lv_pct(100), top + rows * (ch + OPT_GAP) - OPT_GAP + SET_PAD_V);
    for (int r = 0, i = 0; r < rows; r++)
        for (int k = opt_row_cells(n, rows, r), j = 0; j < k; j++, i++)
        {
            int x = j * (inner + OPT_GAP) / k, w = (j + 1) * (inner + OPT_GAP) / k - OPT_GAP - x;
            int side = (j == 0 ? (set_rtl() ? OPT_RIGHT : OPT_LEFT) : 0) | (j == k - 1 ? (set_rtl() ? OPT_LEFT : OPT_RIGHT) : 0) |
                       (r == 0 ? OPT_TOP : 0) | (r == rows - 1 ? OPT_BOTTOM : 0);
            lv_obj_t *chip = box(row);
            lv_obj_set_size(chip, w, ch);
            set_place(chip, SL_INSET + x, top + r * (ch + OPT_GAP), w);
            lv_obj_add_event_cb(chip, opt_cell_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)side);
            press_motion(chip);
            lv_obj_center(opt_words(chip, names[i], w - 2 * SL_SP_S));
            on_click(chip, opt_chip_cb, (void *)(intptr_t)i);
            lv_obj_set_ext_click_area(chip, OPT_GAP / 2);
        }
    set_sep(c, row, SL_INSET);
    return row;
}
/* one under another, a tick by the one chosen */
static lv_obj_t *opt_list(lv_obj_t *c, const char *const *names, int n, bool joined)
{
    int tick = set_text_w(LV_SYMBOL_OK, &sl_sym_18), lw = SET_INNER - 2 * SL_INSET - tick - SL_SP_S, y = joined ? SL_SP_XS : SL_SP_S;
    lv_obj_t *row = box(c);
    for (int i = 0; i < n; i++)
    {
        int lh = LV_MAX(set_text_h(sl_tr(names[i]), &ss_semibold_18, lw), set_text_h(sl_tr(names[i]), &ss_regular_18, lw)), h = LV_MAX(48, lh + 2 * SL_SP_S);
        lv_obj_t *r = box(row);
        lv_obj_set_size(r, lv_pct(100), h);
        lv_obj_set_pos(r, 0, y);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_t *l = text(r, names[i], &ss_regular_18, C_TEXT);
        lv_obj_set_size(l, lw, lh);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        set_align(l);
        sl_label_deep(l);
        set_place(l, SL_INSET, (h - lh) / 2, lw);
        lv_obj_align(text(r, LV_SYMBOL_OK, &sl_sym_18, C_ACCENT_TXT), set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
        on_click(r, opt_chip_cb, (void *)(intptr_t)i);
        y += h;
    }
    lv_obj_set_size(row, lv_pct(100), y + SL_SP_S);
    set_sep(c, row, SL_INSET);
    return row;
}
/* loose round ones, as many beside each other as fit */
static lv_obj_t *opt_pills(lv_obj_t *c, const char *const *names, int n, bool joined)
{
    int inner = SET_INNER - 2 * SL_INSET, ch = LV_MAX(42, sl_line_h(&ss_semibold_18) + 2 * SL_SP_S), top = joined ? SL_SP_S + SL_SP_XS : SET_PAD_V;
    lv_obj_t *row = box(c);
    int x = 0, y = top;
    for (int i = 0; i < n; i++)
    {
        int w = LV_MIN(inner, set_text_w(sl_tr(names[i]), &ss_semibold_18) + 2 * (SL_GUTTER + 2)), h = ch;
        if (w == inner) h = LV_MAX(ch, set_text_h(sl_tr(names[i]), &ss_semibold_18, inner - 2 * SL_GUTTER) + 2 * SL_SP_S);
        if (x && x + w > inner) { x = 0; y += ch + SL_SP_S; }
        lv_obj_t *chip = box(row);
        lv_obj_set_size(chip, w, h);
        set_place(chip, SL_INSET + x, y, w);
        lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        press_motion(chip);
        lv_obj_center(opt_words(chip, names[i], w - 2 * SL_GUTTER));
        on_click(chip, opt_chip_cb, (void *)(intptr_t)i);
        lv_obj_set_ext_click_area(chip, SL_SP_S / 2);   /* the gaps between them count too */
        x += w + SL_SP_S;
        if (h > ch) y += h - ch;
    }
    lv_obj_set_size(row, lv_pct(100), y + ch + SET_PAD_V);
    set_sep(c, row, SL_INSET);
    return row;
}
/* the one chosen alone; a tap opens the rest in a sheet */
static lv_obj_t *opt_line_open;          /* the row whose sheet is up */
static void opt_line_pick(int i) { if (opt_line_open) opt_picked(opt_line_open, i); }
static void opt_line_cb(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_current_target(e), *c = lv_obj_get_parent(r);
    struct opt_pick *k = lv_obj_get_user_data(r);
    const char *title = "Choices";
    if (k->named) title = lv_label_get_text(lv_obj_get_child(r, 0));
    else if (lv_obj_get_index(c) > 0)    /* its card's header */
    {
        lv_obj_t *h = lv_obj_get_child(lv_obj_get_parent(c), lv_obj_get_index(c) - 1);
        if (lv_obj_check_type(h, &lv_label_class)) title = lv_label_get_text(h);
    }
    opt_line_open = r;
    pick_sheet(title, k->names, k->n, k->sel, opt_line_pick);
}
static lv_obj_t *opt_line(lv_obj_t *c, const char *const *names, int n, bool joined)
{
    const char *wide = "Not set";        /* room for the longest, so a pick never has to make some */
    for (int i = 0; i < n; i++) if (set_text_w(sl_tr(names[i]), &ss_regular_18) > set_text_w(sl_tr(wide), &ss_regular_18)) wide = names[i];
    if (!joined) return set_action(c, NULL, 0, wide, NULL, opt_line_cb, NULL);
    lv_obj_delete(lv_obj_get_child(c, -1));   /* the name goes on the row itself */
    lv_obj_set_user_data(c, (void *)((intptr_t)lv_obj_get_user_data(c) & ~(intptr_t)1));
    int room = SET_INNER - 2 * SL_INSET - set_chevron_w() - SL_SP_S;
    /* beside the name, or under it when both would not be whole */
    return (set_text_w(sl_tr(wide), &ss_regular_18) > room * 45 / 100 ? set_action_sub : set_action)(c, NULL, 0, opt_name, wide, opt_line_cb, NULL);
}
static void opt_pick_deleted(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_current_target(e);
    if (r == opt_line_open) opt_line_open = NULL;
    free(lv_obj_get_user_data(r));
}
/* A choice of a few, one chosen, in the look Customization has for them. apply gets the chosen index; the
 * names stay where they are while the row is there. Children, but for the one-line look: the choices in order. */
static lv_obj_t *opt_chips(lv_obj_t *c, const char *const *names, int n, int sel, opt_apply_fn apply)
{
    static lv_obj_t *(*const make[])(lv_obj_t *, const char *const *, int, bool) = { opt_bar, opt_list, opt_line, opt_pills };
    int look = global_settings.sloppy_choices >= 0 && global_settings.sloppy_choices < (int)ARRAYLEN(make) ? global_settings.sloppy_choices : OPT_BLOCKS;
    bool joined = (intptr_t)lv_obj_get_user_data(c) & 1;
    struct opt_pick *k = malloc(sizeof *k);
    lv_obj_t *row = make[look](c, names, n, joined);
    if (k) *k = (struct opt_pick){ apply, names, n, sel, look, joined };
    lv_obj_set_user_data(row, k);
    lv_obj_add_event_cb(row, opt_pick_deleted, LV_EVENT_DELETE, NULL);
    opt_chips_mark(row, sel);
    return row;
}

typedef void (*opt_format_fn)(char *b, int n, int value);
/* reset: a Reset by the value while it is off def (the sound's own sliders) */
struct opt_slider { opt_apply_fn apply; opt_format_fn format; bool reset; int def; };

/* Reset just before the value's words, however long they are (-12.0 dB, Right 100) */
#define SET_VALUE_W 132                      /* room the value keeps at the far end */
static void opt_reset_place(lv_obj_t *r, const char *value)
{
    lv_obj_t *v = lv_obj_get_child(r, 1), *rs = lv_obj_get_child(r, -1);
    const lv_font_t *f = &ss_semibold_18;
    /* the value's own words: the label's are cut to dots until its first layout */
    int32_t vw = lv_text_get_width(value, (uint32_t)strlen(value), f, 0);
    int32_t rw = lv_text_get_width(lv_label_get_text(rs), (uint32_t)strlen(lv_label_get_text(rs)), f, 0);
    /* the value's place as set: its laid-out one is 0 until a layout pass, which left Reset off the
     * row (or over the value, right to left) on a page opened with a slider off its default */
    int32_t vx = lv_obj_get_style_x(v, LV_PART_MAIN), vwbox = lv_obj_get_style_width(v, LV_PART_MAIN);
    int32_t x = set_rtl() ? vx + vw + SL_SP_S : vx + vwbox - vw - SL_SP_S - rw;
    lv_obj_set_pos(rs, x, lv_obj_get_style_y(v, LV_PART_MAIN));
}
static void opt_slider_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_current_target(e);
    const struct opt_slider *o = lv_event_get_user_data(e);
    int v = lv_slider_get_value(s);
    char b[24];
    o->format(b, sizeof b, v);
    lv_obj_t *r = lv_obj_get_parent(s);
    label_if_changed(lv_obj_get_child(r, 1), b);
    if (o->reset) { hidden_if_changed(lv_obj_get_child(r, -1), v == o->def); opt_reset_place(r, sl_tr(b)); }   /* Reset: the row's last */
    o->apply(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED && settings_save() != 0)
        toast_warn("Could not save settings");
}
/* A name and its value over a slider. The track runs along the words'
 * column; the knob at either end stays inside the card. Children: name,
 * value, slider. Returns the row. */
static lv_obj_t *set_slider_row(lv_obj_t *c, const char *label, const char *value, uint32_t value_color)
{
    int vw = SET_VALUE_W, lw = SET_INNER - 2 * SL_INSET - vw - SL_SP_S;
    int h1 = set_text_h(sl_tr(label), &ss_semibold_21, lw);
    int ty = SET_PAD_V + h1 + SL_GUTTER;     /* the knob's top */
    lv_obj_t *r = box(c);
    lv_obj_set_size(r, lv_pct(100), ty + SL_KNOB + SET_PAD_V);
    lv_obj_t *l = text(r, label, &ss_semibold_21, C_TEXT);
    lv_obj_set_width(l, lw);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    set_align(l);
    sl_label_deep(l);
    set_place(l, SL_INSET, SET_PAD_V, lw);
    int lh = lv_font_get_line_height(&ss_semibold_21), vh = lv_font_get_line_height(&ss_semibold_18);
    lv_obj_t *v = text(r, value, &ss_semibold_18, value_color);
    lv_obj_set_size(v, vw, vh);
    lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(v, set_rtl() ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
    set_place(v, SET_INNER - SL_INSET - vw, SET_PAD_V + lh - vh - (lh - vh) / 4, vw);   /* on the name's baseline */
    lv_obj_t *s = lv_slider_create(r);
    lv_obj_set_size(s, SET_INNER - 2 * SL_INSET, SL_TRACK_H);
    lv_obj_set_pos(s, SL_INSET, ty + (SL_KNOB - SL_TRACK_H) / 2);
    style_slider(s);
    set_sep(c, r, SL_INSET);
    return r;
}
/* - and +: a step each tap, steps on while held; then saved, as a drag's
 * let-go is */
#define OPT_STEP_W 44
static void opt_step(lv_obj_t *btn, int dir)
{
    lv_obj_t *s = lv_obj_get_child(lv_obj_get_parent(btn), 2);
    int from = lv_slider_get_value(s);
    /* on to the next value the row keeps: a row that snaps (5 % steps) put a step of 1 straight back */
    for (int v = from + dir; v >= lv_slider_get_min_value(s) && v <= lv_slider_get_max_value(s); v += dir)
    {
        lv_slider_set_value(s, v, LV_ANIM_OFF);
        lv_obj_send_event(s, LV_EVENT_VALUE_CHANGED, NULL);
        if (lv_slider_get_value(s) != from) return;
    }
}
static void opt_step_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *b = lv_event_get_current_target(e);
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    /* LVGL sends a tap's RELEASED before its SHORT_CLICKED: a tap steps,
     * then saves; a hold steps as it goes and saves when let go */
    lv_obj_t *s = lv_obj_get_child(lv_obj_get_parent(b), 2);
    if (code == LV_EVENT_SHORT_CLICKED)
    {
        opt_step(b, dir);
        lv_obj_send_event(s, LV_EVENT_RELEASED, NULL);
    }
    else if (code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_LONG_PRESSED_REPEAT)
    {
        opt_step(b, dir);
        lv_obj_set_user_data(b, (void *)1);   /* held: its let-go saves */
    }
    else if (code == LV_EVENT_RELEASED && lv_obj_get_user_data(b))
    {
        lv_obj_set_user_data(b, NULL);
        lv_obj_send_event(s, LV_EVENT_RELEASED, NULL);
    }
}
static void opt_step_none(lv_event_t *e) { (void)e; }
/* A slider row's - and + (child 2 is the track), the low end's key at the track's
 * low end (the right in Hebrew and Arabic). A step sends the slider's own
 * VALUE_CHANGED and RELEASED, so the row's callback takes it as a drag. */
static void opt_steps_add(lv_obj_t *r)
{
    lv_obj_t *s = lv_obj_get_child(r, 2);
    /* the track's own y as set: lv_obj_get_y() is 0 until a layout pass, which put - and + at the row's top edge */
    int sx = SL_INSET + OPT_STEP_W + SL_SP_S, cy = lv_obj_get_style_y(s, LV_PART_MAIN) + SL_TRACK_H / 2;
    lv_obj_set_width(s, SET_INNER - 2 * sx);
    lv_obj_set_x(s, sx);
    if (set_rtl()) lv_obj_set_style_base_dir(s, LV_BASE_DIR_RTL, 0);   /* the track runs the way its keys sit: low on the right */
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *b = icon_btn(r, k ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, OPT_STEP_W, opt_step_none, NULL);   /* its steps: opt_step_cb */
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(C_TEXT), 0);   /* on the card, light or dark */
        bool right = (k == 1) != set_rtl();
        lv_obj_set_pos(b, right ? SET_INNER - SL_INSET - OPT_STEP_W : SL_INSET, cy - OPT_STEP_W / 2);
        lv_obj_add_event_cb(b, opt_step_cb, LV_EVENT_ALL, (void *)(intptr_t)(k ? 1 : -1));
    }
}
static void opt_reset_cb(lv_event_t *e)
{
    lv_obj_t *r = lv_obj_get_parent(lv_event_get_current_target(e));
    lv_obj_t *s = lv_obj_get_child(r, 2);
    const struct opt_slider *o = lv_event_get_user_data(e);
    lv_slider_set_value(s, o->def, LV_ANIM_OFF);
    lv_obj_send_event(s, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_send_event(s, LV_EVENT_RELEASED, NULL);
}
static lv_obj_t *opt_slider(lv_obj_t *c, const char *label, int min, int max, int value,
                            const struct opt_slider *o)
{
    char b[24];
    o->format(b, sizeof b, value);
    lv_obj_t *r = set_slider_row(c, label, b, C_ACCENT_TXT);
    lv_obj_t *s = lv_obj_get_child(r, 2);
    lv_slider_set_range(s, min, max);
    if (min < 0 && max > 0) lv_slider_set_mode(s, LV_SLIDER_MODE_SYMMETRICAL);   /* either way of 0: filled from 0 */
    lv_slider_set_value(s, value < min ? min : value > max ? max : value, LV_ANIM_OFF);
    lv_obj_add_event_cb(s, opt_slider_cb, LV_EVENT_VALUE_CHANGED, (void *)o);
    lv_obj_add_event_cb(s, opt_slider_cb, LV_EVENT_RELEASED, (void *)o);
    opt_steps_add(r);                    /* the track between a - and a + (children 3, 4) */
    if (o->reset)
    {
        /* Reset (the row's last), beside the value's own words, while it is off its default */
        lv_obj_t *rs = text(r, "Reset", &ss_semibold_18, C_ACCENT_TXT);
        lv_obj_add_flag(rs, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(rs, SL_SP_S);
        lv_obj_add_event_cb(rs, opt_reset_cb, LV_EVENT_CLICKED, (void *)o);
        hidden_if_changed(rs, value == o->def);
        opt_reset_place(r, sl_tr(b));
    }
    return r;
}

/* settings home */
/* One table: the list and the tiles are both drawn from it, so the two
 * layouts always hold the same things in the same order. The value is
 * what the thing is set to now, where that says something. */
static bool scr_any(void);
static lv_obj_t *brand_mark(lv_obj_t *parent, const lv_font_t *f, int drop);
static const char *set_v_bluetooth(void)
{
    /* the radio check is for AIC units; on the M6 the answer is whether this
     * build has a Bluetooth backend at all (see sl_bt_supported) */
#if defined(FIIO_M6_LINUX)
    if (!sl_bt_supported()) return "Not supported";
#else
    if (sl_net_wireless_unsupported()) return "Not supported";
#endif
    if (!sl_bt_known) return NULL;
    if (sl_bt_state.routed && sl_bt_state.name[0]) return sl_bt_state.name;
    return sl_bt_state.enabled ? "On" : "Off";
}
static const char *set_v_scrobble(void) { return scr_any() ? "On" : "Off"; }
static const char *set_v_servers(void)
{
    static struct sl_sub_server s;
    static struct sl_abs_server a;
    return sl_sub_server(0, &s) ? s.name : sl_abs_server(&a) ? a.name : "Off";   /* the one in use, else Audiobookshelf's */
}
static const char *set_v_sounds(void)
{
    static char b[8];
    if (!global_settings.sloppy_sfx_volume) return "Off";
    snprintf(b, sizeof b, "%d%%", global_settings.sloppy_sfx_volume);
    return b;
}
static const char *set_v_theme(void)
{
    static const char *const themes[] = { "Dark", "Light", "True dark", "Zule", "Night watch", "Bold panels", "Highlighter" };
    int th = global_settings.sloppy_theme;
    if (sl_navy() && !sl_comic()) return "Navy";
    return themes[th >= 0 && th < 7 ? th : 0];
}
static const char *set_v_notes(void) { return notes_on() ? "On" : "Off"; }
static const char *set_v_library(void)
{
    static char b[40];
    char n[16];
    snprintf(b, sizeof b, "%s %s", sl_fmt_count(n, sizeof n, sl_lib.n_tracks), sl_tr_count(sl_lib.n_tracks, "song", "songs"));
    return b;
}
static const char *set_v_update(void);
static const char *set_v_battery(void)
{
    static char b[8];
    int l = battery_level();
    if (l < 0) return "";
    snprintf(b, sizeof b, "%d%%", l);
    return b;
}
static const char *lang_name_now(void);
/* line: what is inside, under the name, where the name alone does not say it */
struct set_entry { const char *sym; uint32_t tint; const char *name; const char *(*value)(void); intptr_t act; const char *line; };
struct set_section { const char *label; uint8_t first, n; };
static const struct set_entry set_entries[] = {
    { LV_SYMBOL_BLUETOOTH, 0x2d7ff0, "Bluetooth", set_v_bluetooth, ACT_BLUETOOTH, NULL },
    { LV_SYMBOL_WIFI, 0x0aa9c7, "Wi-Fi", wf_row_text, 0x20012, NULL },
    { SL_SYM_GLOBE, 0x3b82f6, "Tailscale", ts_row_text, 0x20060, "Remote mesh to your NAS" },
    { LV_SYMBOL_USB, 0x7a5bd6, "USB and car", NULL, 0x20034, "What the cable does, Car mode" },
    { LV_SYMBOL_UPLOAD, 0xeb743b, "Accounts", NULL, 0x20033, "Last.fm, ListenBrainz, music servers" },
    { LV_SYMBOL_VOLUME_MAX, 0xf0602f, "Sound", NULL, 0x2000d, "Equalizer, volume, headphones" },
    { LV_SYMBOL_PLAY, 0xe8408a, "Playback", NULL, 0x20002, "Crossfade, speed, what plays next" },
    { LV_SYMBOL_AUDIO, 0x4f7fe0, "Library", NULL, 0x2001e, "Scanning, artists, lyrics and covers" },
    { LV_SYMBOL_IMAGE, 0xd93fa0, "Customization", NULL, 0x20003, "Themes, home, Now Playing, lock screen" },
    { LV_SYMBOL_EYE_OPEN, 0x3aa856, "Screen", NULL, 0x2000c, "Brightness, sleep, screen lock" },
    { LV_SYMBOL_KEYBOARD, 0xb8894f, "Buttons and gestures", NULL, 0x2000e, "Keys, headset, swipes" },
    { LV_SYMBOL_BATTERY_FULL, 0xe89a1c, "Battery and power", set_v_battery, 0x20010, "Charging, low battery, sleep" },
    { SL_SYM_GLOBE, 0x0aa9c7, "Language and time", lang_name_now, 0x2003e, "Keyboards and the clock too" },
    { LV_SYMBOL_SETTINGS, 0x66738a, "System", NULL, 0x20040, "Updates, add-ons, reset, About" },
};
static const struct set_section set_sections[] = {
    { "CONNECTIONS", 0, 5 }, { "MUSIC", 5, 3 }, { "Look and controls", 8, 3 }, { "THIS PLAYER", 11, 3 },
};
/* Customization and Library are hubs too, mostly ways on to other pages:
 * drawn from tables as Settings is, so the Tiles layout carries through */
static const char *set_v_home(void)
{
    static const char *const homes[] = { "Cards", "Tiles", "List" };
    int hs = global_settings.sloppy_home_style;
    return homes[hs >= 0 && hs < 3 ? hs : 0];
}
static const char *set_v_set_layout(void) { return global_settings.sloppy_settings_tiles == 1 ? "Tiles" : "List"; }
static const char *set_v_icon(void) { return global_settings.sloppy_skull_icon ? "Angular skull" : "Classic cog"; }
static const char *set_v_usb(void) { return usblogo_have() ? "Your picture" : global_settings.sloppy_usb_classic ? "Classic" : "Gabagool"; }
static const char *set_v_lock_player(void)   /* the names on its page */
{
    static const char *const n[] = { "Big cover", "Small cover", "Blurred cover", "Full-screen cover" };
    int v = global_settings.sloppy_lock_player;
    return global_settings.sloppy_lock_off ? "Off" : n[v >= 0 && v < 4 ? v : 0];
}
static const char *set_v_np(void) { return global_settings.sloppy_np_style == 3 ? "Waveform" : global_settings.sloppy_np_style == 2 ? "Centred" : global_settings.sloppy_np_style ? "Classic" : "Glass"; }
static bool qp_cover_on(void);
static const char *set_v_panel(void) { return qp_cover_on() ? "Cover" : "Compact"; }
static const char *set_v_cf(void)
{
    int v = global_settings.sloppy_cf_vertical;
    return v == 1 ? "Vertical" : v == 2 ? "Horizontal, the other way" : "Horizontal";   /* as Cover Flow reads it */
}
static const char *set_v_text_size(void) { return text_size_names[sl_text_step]; }
static const char *kb_v_now(void);
static const char *lyr_v_now(void);
static const char *set_v_saver(void);
static const char *set_v_bootlogo(void);
static const char *set_v_offlogo(void);
static const char *set_v_wall(bool lock) { return wall_names[LV_CLAMP(0, wall_set_id(lock), WALL_LAST)]; }
static const char *set_v_home_wall(void) { return set_v_wall(false); }
static const char *set_v_lock_wall(void) { return set_v_wall(true); }
static const struct set_entry set_custom_entries[] = {
    { LV_SYMBOL_COPY, 0x9b5de5, "Themes", set_v_themes, 0x2002f, "Change the whole look at once" },
    { LV_SYMBOL_TINT, 0x6c63ff, "Colors and corners", set_v_theme, 0x20004, NULL },
    { LV_SYMBOL_EDIT, 0xe89a1c, "Text", set_v_text_size, 0x20014, NULL },
    { LV_SYMBOL_BATTERY_3, 0x2f8de4, "Status bar", NULL, 0x20035, "Clock and battery at the top" },
    { LV_SYMBOL_BARS, 0x1fb39a, "Control Center", set_v_panel, 0x2000f, NULL },
    { LV_SYMBOL_AUDIO, 0x4f7fe0, "Music pages", NULL, 0x20036, "Albums, artists, loved songs" },
    { LV_SYMBOL_IMAGE, 0xb8743a, "Cover Flow", set_v_cf, 0x2001a, NULL },
    { LV_SYMBOL_LIST, 0x8b6fd6, "Lyrics", lyr_v_now, 0x20011, NULL },
    { LV_SYMBOL_SETTINGS, 0x66738a, "Settings", set_v_set_layout, 0x2001d, NULL },
    { LV_SYMBOL_IMAGE, 0x8a5cf0, "Start picture", set_v_bootlogo, 0x2002d, "When it turns on" },
    { LV_SYMBOL_POWER, 0xe8408a, "Turn-off screen", set_v_offlogo, 0x20032, "When it shuts down" },
    { LV_SYMBOL_EYE_CLOSE, 0x3aa856, "Screensaver", set_v_saver, 0x20028, NULL },
    { LV_SYMBOL_USB, 0x7a5bd6, "USB mode screen", set_v_usb, 0x2002c, NULL },
    { LV_SYMBOL_IMAGE, 0x2f9e8f, "Home wallpaper", set_v_home_wall, 0x20043, NULL },
    { LV_SYMBOL_IMAGE, 0x2f8de4, "Lock wallpaper", set_v_lock_wall, 0x20044, NULL },
};
static const struct set_section set_custom_sections[] = {
    { "Wallpapers", 13, 2 }, { "Everywhere", 0, 4 }, { "Other screens", 4, 5 }, { "Turning on and off", 9, 4 },
};
/* The other hubs: Sound, Accounts, Language and time, System */
static const char *set_v_eq(void) { return global_settings.eq_enabled ? "On" : "Off"; }
static const char *const rg_names[] = { "Off", "Track", "Album", "Smart" };
static int rg_choice(void);
static const char *set_v_rg(void) { return rg_names[rg_choice()]; }
static const struct set_entry set_sound_entries[] = {
    { SL_SYM_EQ, 0xf0602f, "Equalizer", set_v_eq, 0x20001, "Presets, bands, headphone profiles" },
    { LV_SYMBOL_AUDIO, 0xe8408a, "Tone", NULL, 0x20037, "Bass, treble, balance" },
    { LV_SYMBOL_VOLUME_MID, 0x3aa856, "ReplayGain", set_v_rg, 0x20038, "Songs at the same loudness" },
    { LV_SYMBOL_SHUFFLE, 0x8b6fd6, "Stereo and crossfeed", NULL, 0x20039, "Mono, width, softer on headphones" },
    { LV_SYMBOL_VOLUME_MAX, 0x2d7ff0, "Volume and outputs", NULL, 0x2003a, "Limits, gain, Line out, USB-C" },
    { LV_SYMBOL_SETTINGS, 0x66738a, "DAC", NULL, 0x2003b, "Filter and dither" },
};
static const struct set_section set_sound_sections[] = { { "Shape the sound", 0, 4 }, { "Outputs", 4, 2 } };
static const struct set_entry set_account_entries[] = {
    { LV_SYMBOL_UPLOAD, 0xeb743b, "Scrobbling", set_v_scrobble, 0x2001b, "Last.fm and ListenBrainz" },
    { LV_SYMBOL_DRIVE, 0x2f9e8f, "Music servers", set_v_servers, 0x2002a, "Jellyfin, Navidrome, Audiobookshelf" },
};
static const struct set_section set_account_sections[] = { { "What you listen to", 0, 1 }, { "Your music elsewhere", 1, 1 } };
static const struct set_entry set_lang_entries[] = {
    { SL_SYM_GLOBE, 0x0aa9c7, "Language", lang_name_now, 0x20013, NULL },
    { LV_SYMBOL_KEYBOARD, 0x4f7fe0, "Keyboards", kb_v_now, 0x20020, NULL },
    { LV_SYMBOL_GPS, 0xe89a1c, "Time and date", NULL, 0x2003f, "24-hour, time zone, set it yourself" },
};
static const struct set_section set_lang_sections[] = { { NULL, 0, 2 }, { "Clock", 2, 1 } };
static const struct set_entry set_system_entries[] = {
    { LV_SYMBOL_REFRESH, 0x2f9e8f, "Software update", set_v_update, 0x2002b, NULL },
    { LV_SYMBOL_PLUS, 0x9b5de5, "Add-ons", NULL, 0x20031, "Themes and pictures" },
    { LV_SYMBOL_WARNING, 0xeb743b, "Bug reports", NULL, 0x20041, NULL },
    { LV_SYMBOL_TRASH, 0xe5484d, "Reset", NULL, 0x20042, "Every setting, or everything" },
    { LV_SYMBOL_SETTINGS, 0x66738a, "Advanced", NULL, 0x20017, "Classic Rockbox, start menu" },
    { LV_SYMBOL_HOME, 0x1a3665, "About", NULL, 0x2002e, NULL },
};
static const struct set_section set_system_sections[] = {
    { NULL, 0, 2 }, { "If something goes wrong", 2, 2 }, { "More", 4, 2 },
};
static const char *set_v_count(int n)
{
    static char b[4][16];
    static int k;
    k = (k + 1) & 3;                     /* a few at once: one table is drawn at a time */
    return sl_fmt_count(b[k], sizeof b[k], n);
}
static const char *set_v_songs(void) { return set_v_count(sl_lib.n_tracks); }
static const char *set_v_albums(void) { return set_v_count(sl_lib.n_albums); }
static const char *set_v_artists(void) { return set_v_count(tg_n_artists()); }
static const char *set_v_album_artists(void) { return set_v_count(sl_lib.n_artists); }
static const char *lb_v_row(void);   /* sloppy_libjob.inc: where a lyrics or covers job is */
static const struct set_entry set_library_entries[] = {
    { LV_SYMBOL_AUDIO, 0x4f7fe0, "All songs", set_v_songs, ACT_ALL, NULL },
    { LV_SYMBOL_IMAGE, 0xe8408a, "Albums", set_v_albums, ACT_ALBUMS, NULL },
    { LV_SYMBOL_EYE_OPEN, 0x8b6fd6, "Artists", set_v_artists, ACT_ARTISTS, NULL },
    { LV_SYMBOL_EYE_OPEN, 0x1fb39a, "Album artists", set_v_album_artists, ACT_ALBUMARTISTS, NULL },
    { LV_SYMBOL_DIRECTORY, 0xe89a1c, "Files", NULL, ACT_FILES, NULL },
    { LV_SYMBOL_SETTINGS, 0x66738a, "Library options", NULL, 0x2001e, NULL },
    { LV_SYMBOL_DOWNLOAD, 0x8b6fd6, "Lyrics and covers", lb_v_row, 0x20025, NULL },
    { LV_SYMBOL_REFRESH, 0x3aa856, "Update library", NULL, ACT_REBUILD, NULL },
};
static const struct set_section set_library_sections[] = { { "EXPLORE", 0, 5 }, { "OPTIONS", 5, 1 }, { "MAINTENANCE", 6, 2 } };

/* Settings as tiles: two across (one when the words won't fit), all as tall as
 * the tallest, an odd group's first spanning the row. Children: name, value
 * (when given), icon, as set_row's. */
#define SET_METRO_PAD 12                     /* a tile's edge to its words, as the home's names */
#define SET_METRO_FOOT 10                    /* the words' foot to the tile's */
static int set_tile_across;
static bool set_words_fit(const char *s, const lv_font_t *f, int w)
{
    char word[64];
    while (*s)
    {
        int n = 0;
        while (*s == ' ') s++;
        while (s[n] && s[n] != ' ' && n < (int)sizeof word - 1) { word[n] = s[n]; n++; }
        word[n] = '\0';
        if (n && set_text_w(word, f) > w) return false;
        s += n;
    }
    return true;
}
static void set_tiles_measure(const struct set_entry *entries, int n)
{
    int w = HOME_CARD_W - 2 * SET_METRO_PAD;          /* a tile's words */
    set_tile_across = 2;
    for (int i = 0; i < n; i++)
        if (!set_words_fit(sl_tr(entries[i].name), &ss_regular_18, w)) { set_tile_across = 1; break; }
}
static lv_obj_t *set_tiles(lv_obj_t *body, const char *label)
{
    if (label) set_header(body, label);
    lv_obj_t *g = box(body);
    if (!label) lv_obj_set_style_margin_top(g, SL_SP_S, 0);
    lv_obj_set_size(g, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_base_dir(g, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    lv_obj_set_style_pad_column(g, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(g, SL_GUTTER, 0);
    return g;
}
/* a tile's colour, a breath of it on a ground */
#define SET_TINT (sl_theme() == 1 ? 18 : 13)   /* of 255: a pastel in Light, a hint in the darks */
static lv_color_t set_tint_on(uint32_t tint, uint32_t ground, int k) { return lv_color_mix(lv_color_hex(tint), lv_color_hex(ground), k); }
/* A page a tile opens wears the tile's colour: its ground the same breath
 * of it the tile lays on its card, the square it came from opened out.
 * Its rows below are Settings' rows as in the List layout. */
static void set_wash(lv_obj_t *p, uint32_t tint)
{
    lv_obj_set_style_bg_color(p, set_tint_on(tint, C_BG, SET_TINT), 0);
}
/* Settings' own pages wear it; the music pages Library's tiles open keep their own ground */
static void set_tile_cb(lv_event_t *e)
{
    const struct set_entry *se = lv_event_get_user_data(e);
    if (se->act >= 0x20000 || se->act == ACT_BLUETOOTH || se->act == ACT_LIBRARY) page_wash_next = se->tint | 1u << 24;
    card_row_open(se->act);
    page_wash_next = 0;                  /* nothing was pushed: no later page takes it */
}
/* a tile's name whole: a dotted label's text has the dots in it, so the
 * name keeps a copy of its words for laying the tile out again */
static void set_tile_name_free(lv_event_t *e) { lv_free(lv_obj_get_user_data(lv_event_get_current_target(e))); }
static const char *set_tile_name(lv_obj_t *t) { return lv_obj_get_user_data(lv_obj_get_child(t, 0)); }
/* Settings' tiles are the Tiles home's: flat, square cornered, dark (the card's
 * colour in Light), the icon in the setting's colour; pressed, the tile takes that colour. */
static uint32_t set_metro_icon_ink;
/* a setting's colour, bright enough to read on a dark tile, deep enough
 * on a light one */
static uint32_t set_metro_bright(uint32_t tint)
{
    lv_color_hsv_t hsv = lv_color_rgb_to_hsv((tint >> 16) & 255, (tint >> 8) & 255, tint & 255);
    if (sl_theme() == 1) { if (hsv.v > 72) hsv.v = 72; }
    else if (hsv.v < 88) hsv.v = 88;
    if (hsv.s > 15 && hsv.s < 55) hsv.s = 55;
    lv_color_t c = lv_color_hsv_to_rgb(hsv.h, hsv.s, hsv.v);
    return (uint32_t)c.red << 16 | (uint32_t)c.green << 8 | c.blue;
}
static void set_tile_skin(lv_obj_t *t, uint32_t tint)
{
    uint32_t g = sl_theme() == 2 ? 0x141414 : C_CARD;
    set_metro_icon_ink = set_metro_bright(tint);
    lv_obj_set_style_pad_all(t, 0, 0);
    lv_obj_set_style_radius(t, 0, 0);
    lv_obj_set_style_border_width(t, 0, 0);
    lv_obj_set_style_shadow_opa(t, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(g), 0);
    lv_obj_set_style_bg_color(t, lv_color_mix(lv_color_hex(set_metro_icon_ink), lv_color_hex(g), 40), LV_STATE_PRESSED);
}
/* the drawn icon a Settings tile wears, by its name (0: its symbol) */
static int set_metro_icon(const char *name)
{
    static const struct { const char *name; uint8_t ic; } k[] = {
        { "Bluetooth", IC_BLUETOOTH }, { "Wi-Fi", IC_WIFI }, { "Scrobbling", IC_SCROBBLE }, { "Music servers", IC_SERVER },
        { "Playback", IC_PLAYBACK }, { "Sound", IC_SOUND }, { "Interface sounds", IC_BELL }, { "Customization", IC_CUSTOMIZE },
        { "Themes", IC_THEMES }, { "Add-ons", IC_ADDONS },
        { "Library", IC_LIBRARY }, { "Software update", IC_UPDATE },
        { "Advanced", IC_COG }, { "About", IC_ABOUT },
        { "All songs", IC_SONGS }, { "Albums", IC_ALBUMS }, { "Artists", IC_ARTISTS }, { "Album artists", IC_ARTISTS },
        { "Files", IC_FILES }, { "Library options", IC_COG }, { "Update library", IC_UPDATE },
        { "Accounts", IC_SCROBBLE }, { "Screen", IC_SUN }, { "Buttons and gestures", IC_BUTTONS }, { "Battery and power", IC_POWER },
        { "Language and time", IC_GLOBE }, { "Language", IC_GLOBE }, { "Time and date", IC_CLOCK }, { "System", IC_COG }, { "Settings", IC_COG },
        { "Colors and corners", IC_SUN }, { "Control Center", IC_NOTES }, { "Music pages", IC_ALBUMS }, { "Cover Flow", IC_COVERFLOW },
        { "Screensaver", IC_MOON }, { "Stereo and crossfeed", IC_HEADPHONES }, { "Volume and outputs", IC_SOUND }, { "Lock screen", IC_LOCK }, { "Now Playing", IC_ALBUMS }, { "Equalizer", IC_SPECTRUM },
        { "Headphones", IC_HEADPHONES }, { "Podcasts", IC_PODCAST },
    };
    for (unsigned i = 0; i < ARRAYLEN(k); i++) if (!strcmp(k[i].name, name)) return k[i].ic;
    return 0;
}
#define SET_METRO_ICON(sz) ((sz) == 1 ? (set_big() ? 88 : 72) : (set_big() ? 96 : 80))
/* a tile w wide with room for lines of name: its children (name, the value
 * when there is one, icon) put in their places. Positions are inside the
 * hairline, so the words keep the group headers' inset. */
static void set_tile_place(lv_obj_t *t, int w, int lines)
{
    bool wide = w > HOME_CARD_W;
    const lv_font_t *nf = &ss_regular_18;
    int lh = lv_font_get_line_height(nf), vh = lv_font_get_line_height(&ss_regular_16);
    int n = (int)lv_obj_get_child_count(t);
    lv_obj_t *a = lv_obj_get_child(t, 0), *b = n == 3 ? lv_obj_get_child(t, 1) : NULL, *ic = lv_obj_get_child(t, n - 1);
    bool shows = b && *lv_label_get_text(b);
    int tw = w - 2 * SET_METRO_PAD;
    int own = set_text_h(set_tile_name(t), nf, tw) > lh * 3 / 2 ? lh * 2 : lh;
    int words = own + (shows ? vh : 0);
    int isz = lv_obj_get_style_width(ic, 0), h;
    h = wide ? HOME_CARD_W : LV_MAX(HOME_CARD_W, SET_METRO_PAD + isz + SL_SP_S + lh * lines + vh + SET_METRO_FOOT);
    int ny = h - SET_METRO_FOOT - words;
    lv_obj_set_size(t, w, h);
    lv_obj_set_style_transform_pivot_x(t, w / 2, 0);
    lv_obj_set_style_transform_pivot_y(t, h / 2, 0);
    lv_obj_set_size(a, tw, own);
    lv_obj_align(a, LV_ALIGN_TOP_LEFT, SET_METRO_PAD, ny);
    if (b)
    {
        lv_obj_set_size(b, tw, vh);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, SET_METRO_PAD, ny + own);
    }
    lv_obj_align(ic, LV_ALIGN_TOP_LEFT, (w - isz) / 2, LV_MAX(SET_METRO_PAD, (ny - isz) / 2 + 4));
}
/* a tile's name and value, then its icon */
static void set_tile_words(lv_obj_t *t, const char *name, const char *value, const char *sym, uint32_t tint)
{
    (void)tint;
    lv_obj_t *a = text(t, name, &ss_regular_18, C_TEXT);
    lv_obj_set_user_data(a, lv_strdup(lv_label_get_text(a)));
    lv_obj_add_event_cb(a, set_tile_name_free, LV_EVENT_DELETE, NULL);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    sl_label_deep(a);
    if (value)
    {
        lv_obj_t *b = text(t, value, &ss_regular_16, C_TEXT);
        lv_obj_set_style_text_opa(b, 200, 0);
        lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
        set_align(b);
        sl_label_deep(b);
    }
    int ic = set_metro_icon(name), sz = SET_METRO_ICON(1);
    if (ic) sl_icon(t, ic, sz, set_metro_icon_ink, lv_color_to_u32(lv_obj_get_style_bg_color(t, 0)) & 0xffffff);
    else
    {
        lv_obj_t *g = text(t, sym, &sl_sym_48, set_metro_icon_ink);
        lv_obj_set_size(g, sz, sz);
        lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(g, (sz - lv_font_get_line_height(&sl_sym_48)) / 2, 0);
    }
}
/* a grid's tiles in their places: across 2 or 1 (0: two unless a word
 * will not fit), the first full width when an odd count goes two across,
 * and each pair as tall as the one whose name takes more lines */
static void set_grid_lay(lv_obj_t *grid, int across)
{
    int n = (int)lv_obj_get_child_count(grid), lh = lv_font_get_line_height(&ss_regular_18);
    int w = HOME_CARD_W - 2 * SET_METRO_PAD;
    for (int i = 0; i < n && !across; i++)
        if (!set_words_fit(set_tile_name(lv_obj_get_child(grid, i)), &ss_regular_18, w)) across = 1;
    if (!across) across = 2;
    int odd = across == 2 && n % 2;
    for (int i = 0; i < n; i++)
    {
        if (across == 1 || (i == 0 && odd)) { set_tile_place(lv_obj_get_child(grid, i), W - 2 * SL_GUTTER, 1); continue; }
        int k = i + ((i - odd) % 2 ? -1 : 1), lines = 1;   /* k: the other of the pair */
        for (int j = 0; j < 2; j++)
        {
            int m = j ? k : i;
            if (m < n && set_text_h(set_tile_name(lv_obj_get_child(grid, m)), &ss_regular_18, w) > lh * 3 / 2) lines = 2;
        }
        set_tile_place(lv_obj_get_child(grid, i), HOME_CARD_W, lines);
    }
}
static lv_obj_t *set_tile(lv_obj_t *g, const struct set_entry *e)
{
    lv_obj_t *t = home_card(g, HOME_CARD_W);
    set_tile_skin(t, e->tint);
    set_tile_words(t, e->name, e->value ? e->value() : NULL, e->sym, e->tint);
    on_click(t, set_tile_cb, (void *)e);
    return t;
}

/* ---- the tiles on the pages under Settings. A group's tiles sit in a grid over
 * its card (the card hides while it has no rows); the card keeps its grid in its
 * user data beside set_join_next's bit. Each tile added lays the grid out again. */
static const char set_grid_tag;
static bool set_is_tile(lv_obj_t *r) { return lv_obj_get_user_data(lv_obj_get_parent(r)) == (void *)&set_grid_tag; }
static lv_obj_t *set_grid_of(lv_obj_t *g) { return (lv_obj_t *)((intptr_t)lv_obj_get_user_data(g) & ~(intptr_t)1); }
static void set_grid_card_cb(lv_event_t *e) { lv_obj_remove_flag(lv_event_get_current_target(e), LV_OBJ_FLAG_HIDDEN); }
static lv_obj_t *set_link_grid(lv_obj_t *g)
{
    lv_obj_t *grid = set_grid_of(g);
    if (grid) return grid;
    grid = box(lv_obj_get_parent(g));
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_base_dir(grid, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    lv_obj_set_style_pad_column(grid, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(grid, SL_GUTTER, 0);
    lv_obj_set_style_margin_top(grid, lv_obj_get_style_margin_top(g, 0), 0);   /* a group with no header: its breath */
    lv_obj_move_to_index(grid, lv_obj_get_index(g));    /* under the header, over the card */
    lv_obj_set_user_data(grid, (void *)&set_grid_tag);
    lv_obj_set_user_data(g, (void *)((intptr_t)grid | ((intptr_t)lv_obj_get_user_data(g) & 1)));
    lv_obj_set_style_margin_top(g, SL_GUTTER, 0);       /* a row's gap under the tiles */
    if (!lv_obj_get_child_count(g)) lv_obj_add_flag(g, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g, set_grid_card_cb, LV_EVENT_CHILD_CREATED, NULL);
    return grid;
}
static void set_grid_settle(lv_obj_t *grid) { set_grid_lay(grid, 0); }
/* the page a tile opens wears the tile's colour, as from Settings' own:
 * set for the push, cleared after it whether a page came or not */
static void set_link_from_cb(lv_event_t *e) { page_wash_next = (uint32_t)(uintptr_t)lv_event_get_user_data(e) | 1u << 24; }
static void set_link_wash_cb(lv_event_t *e) { (void)e; page_wash_next = 0; }
static lv_obj_t *set_link_tile(lv_obj_t *g, const char *sym, uint32_t tint, const char *t1, const char *t2,
                               lv_event_cb_t cb, void *ud)
{
    lv_obj_t *grid = set_link_grid(g);
    tint &= 0xffffff;
    lv_obj_t *t = home_card(grid, HOME_CARD_W);
    set_tile_skin(t, tint);
    set_tile_words(t, t1, t2 ? t2 : "", sym ? sym : LV_SYMBOL_RIGHT, tint);   /* a value always: set_link_text finds it */
    on_click(t, set_link_from_cb, (void *)(uintptr_t)tint);   /* after the drag guard: a drag sets nothing */
    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, ud);
    lv_obj_add_event_cb(t, set_link_wash_cb, LV_EVENT_CLICKED, NULL);
    set_grid_settle(grid);
    return t;
}
/* a way on's line (a row) or value (a tile), when it changes */
static void set_link_text(lv_obj_t *r, const char *line, const char *value)
{
    const char *s = set_is_tile(r) ? value : line;
    lv_obj_t *l = lv_obj_get_child(r, 1);
    if (!strcmp(lv_label_get_text(l), s ? s : "")) return;
    bool was = *lv_label_get_text(l);
    lv_label_set_text(l, s ? s : "");
    if (set_is_tile(r) && was != (s && *s)) set_grid_settle(lv_obj_get_parent(r));   /* a wide tile centres its words again */
}
/* a group emptied to be filled again: its tiles go too */
static void set_group_clean(lv_obj_t *g)
{
    lv_obj_clean(g);
    if (set_grid_of(g)) lv_obj_clean(set_grid_of(g));
}

/* Hub values (Wi-Fi's network, Scrobbling On or Off) go stale when a page or a
 * Wi-Fi join changes them: each hub row or tile keeps its value's function here,
 * read again while its page is on top (periodic_ui). */
#define SET_LIVE_MAX 40
static struct { lv_obj_t *r; const char *(*fn)(void); bool tile, line; } set_live[SET_LIVE_MAX];
static void set_live_deleted(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_current_target(e);
    for (int i = 0; i < SET_LIVE_MAX; i++) if (set_live[i].r == r) set_live[i].r = NULL;
}
static void set_live_add(lv_obj_t *r, const char *(*fn)(void), bool tile, bool line)
{
    for (int i = 0; i < SET_LIVE_MAX; i++)
        if (!set_live[i].r)
        {
            set_live[i].r = r; set_live[i].fn = fn; set_live[i].tile = tile; set_live[i].line = line;
            lv_obj_add_event_cb(r, set_live_deleted, LV_EVENT_DELETE, NULL);
            return;
        }
}
/* a row's value, the row laid out again for its width as set_action did */
static void set_live_row(lv_obj_t *r, const char *v)
{
    lv_obj_t *a = lv_obj_get_child(r, 0), *b = lv_obj_get_child(r, 1);
    if (!a || !b || !lv_obj_check_type(b, &lv_label_class) || !strcmp(lv_label_get_text(b), v)) return;
    lv_label_set_text(b, v);
    if (sl_zune()) return;                 /* the value under the name, full width */
    int tx = SET_TEXT_X, end = SL_INSET + set_chevron_w() + SL_SP_S, room = SET_INNER - tx - end;
    int vw = v[0] ? LV_MIN(set_text_w(v, &ss_regular_18), set_val_most(room, 45, lv_label_get_text(a), "")) : 0;
    int lw = room - (vw ? vw + SL_GUTTER : 0);
    int h = lv_obj_get_height(r);
    int lh = lv_font_get_line_height(&ss_semibold_21), vh = lv_font_get_line_height(&ss_regular_18);
    lv_obj_set_size(b, vw, vh);
    set_place(b, SET_INNER - end - vw, (h - vh) / 2, vw);
    lv_obj_set_size(a, lw, lh);
    set_place(a, tx, (h - lh) / 2, lw);
}
/* the same for a row with a line: name, line, then the value last */
static void set_live_line(lv_obj_t *r, const char *v)
{
    lv_obj_t *b = lv_obj_get_child(r, -1);
    if (!strcmp(lv_label_get_text(b), v)) return;
    lv_label_set_text(b, v);
    int tx = SET_TEXT_X, vw = set_val_w(v, tx, lv_label_get_text(lv_obj_get_child(r, 0)), lv_label_get_text(lv_obj_get_child(r, 1))), end = SL_INSET + set_chevron_w() + SL_SP_S;
    int lw = SET_INNER - tx - end - (vw ? vw + SL_GUTTER : 0), y = 0;
    lv_obj_set_width(b, vw);
    set_place(b, SET_INNER - end - vw, (lv_obj_get_height(r) - lv_font_get_line_height(&ss_regular_18)) / 2, vw);
    for (int i = 0; i < 2; i++)
    {
        lv_obj_t *l = lv_obj_get_child(r, i);
        y = lv_obj_get_style_y(l, 0);
        lv_obj_set_width(l, lw);
        set_place(l, tx, y, lw);
    }
}
static void set_live_refresh(void)
{
    static uint32_t next;
    static lv_obj_t *was_top;
    if (!npages) return;
    lv_obj_t *top = pages[npages - 1];
    if (top == was_top && (int32_t)(sl_ms() - next) < 0) return;   /* once a second, or at once on a new top page */
    was_top = top;
    next = sl_ms() + 1000;
    for (int i = 0; i < SET_LIVE_MAX; i++)
    {
        lv_obj_t *r = set_live[i].r, *p = r;
        if (!r) continue;
        while (p && p != top) p = lv_obj_get_parent(p);
        if (!p) continue;                  /* under another page */
        const char *v = set_live[i].fn();
        v = v ? sl_tr(v) : "";             /* the words set_row put there, in the chosen language */
        if (set_live[i].tile)
        {   /* a hub tile: its value's line keeps its place, only the words change */
            lv_obj_t *b = lv_obj_get_child(r, 1);
            if (b && lv_obj_check_type(b, &lv_label_class) && strcmp(lv_label_get_text(b), v)) lv_label_set_text(b, v);
        }
        else if (set_live[i].line && !sl_zune()) set_live_line(r, v);
        else set_live_row(r, v);
    }
}

/* A hub as rows or as tiles, as Settings layout says (Zule: always rows) */
static void set_hub(lv_obj_t *body, const struct set_section *sec, int nsec, const struct set_entry *entries, int n)
{
    bool tiles = global_settings.sloppy_settings_tiles == 1 && !sl_zune();
    if (tiles) set_tiles_measure(entries, n);
    for (int s = 0; s < nsec; s++)
    {
        lv_obj_t *g = tiles ? set_tiles(body, sec[s].label) : set_group(body, sec[s].label);
        for (int i = 0; i < sec[s].n; i++)
        {
            const struct set_entry *e = &entries[sec[s].first + i];
            const char *v = e->value ? e->value() : NULL;
            lv_obj_t *r = tiles ? set_tile(g, e)
                        : e->line ? set_action_val(g, e->sym, e->tint, e->name, e->line, v, card_row_cb, (void *)e->act)
                        : set_row(g, e->sym, e->tint, e->name, v, e->act);
            if (v) set_live_add(r, e->value, tiles, e->line != NULL);   /* no value: a tile has no line for one */
        }
        if (tiles) set_grid_lay(g, set_tile_across);   /* every group of the hub two across, or all one */
    }
}

#include "sloppy_wordmark.h"
#include "sloppy_studio_logo.h"
#include "sloppy_gabagool_logo.h"
/* the boot poster's wordmark, its pixel shadow drawn under it */
static lv_obj_t *poster_wordmark(lv_obj_t *parent)
{
    static lv_image_dsc_t wm;
    if (!wm.data)
    {
        wm.header.magic = LV_IMAGE_HEADER_MAGIC;
        wm.header.cf = LV_COLOR_FORMAT_RGB565A8;
        wm.header.w = SL_WORDMARK_W;
        wm.header.h = SL_WORDMARK_H;
        wm.header.stride = SL_WORDMARK_W * 2;
        wm.data = sl_wordmark_px;
        wm.data_size = sizeof sl_wordmark_px;
    }
    lv_obj_t *mk = box(parent);
    lv_obj_set_size(mk, SL_WORDMARK_W + 3, SL_WORDMARK_H + 3);
    lv_obj_remove_flag(mk, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *im = lv_image_create(mk);
        lv_image_set_src(im, &wm);
        lv_obj_set_pos(im, k ? 0 : 3, k ? 0 : 3);
        if (!k)
        {
            lv_obj_set_style_image_recolor(im, lv_color_hex(0x05080b), 0);
            lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
            lv_obj_set_style_image_opa(im, 120, 0);
        }
    }
    return mk;
}
/* a square RGB565 picture, its corners rounded */
static lv_obj_t *about_pic(lv_obj_t *parent, lv_image_dsc_t *d, const uint8_t *px, size_t len, int n, int radius)
{
    if (!d->data)
    {
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = d->header.h = n;
        d->header.stride = n * 2;
        d->data = px;
        d->data_size = len;
    }
    lv_obj_t *c = box(parent);
    lv_obj_set_size(c, n, n);
    lv_obj_set_style_radius(c, radius, 0);
    lv_obj_set_style_clip_corner(c, true, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *im = lv_image_create(c);
    lv_image_set_src(im, d);
    lv_obj_center(im);
    return c;
}
/* Settings > About: GabagoolOS's logo and its wordmark, the version, who
 * made it (Small Gaps' own logo small at the side), what it is built on */
/* About's card of the memory card: the room left, how much is used of the whole under it, and a
 * bar as full as the card is. Nothing when the card can't be read. */
static void sub_size(char *b, size_t n, long long bytes);   /* sloppy_subsonic.inc */
bool sl_abs_card_space(long long *total, long long *room);  /* sloppy_absjob.inc */
#define ABOUT_BAR_H 8
/* "12 MB" stays in that order inside a Hebrew or Arabic line (U+200E, no width) */
static void about_size(char *b, size_t n, long long bytes)
{
    int k = sl_ui_rtl() ? snprintf(b, n, "\xe2\x80\x8e") : 0;
    sub_size(b + k, n - k, bytes);
}
/* a line that starts with a number reads right to left all the same when its words do. words: its whole words, as the
 * label's own are cut to dots until it has its width */
static void about_dir(lv_obj_t *l, const char *words)
{
    if (!sl_ui_rtl()) return;
    for (const unsigned char *s = (const unsigned char *)words; *s; s++)
        if ((*s >= 0xd6 && *s <= 0xdb) || *s == 0xef) { lv_obj_set_style_base_dir(l, LV_BASE_DIR_RTL, 0); return; }
}
/* a word's width as a label draws it: Arabic letters are joined there, and wider or narrower for it */
static int about_w(lv_obj_t *g, const char *s, const lv_font_t *f)
{
    if (!sl_has_arabic(s)) return set_text_w(s, f);
    lv_obj_t *l = text(g, s, f, C_TEXT);
    int w = set_text_w(lv_label_get_text(l), f) + 1;
    lv_obj_delete(l);
    return w;
}
static lv_obj_t *about_card_bar;                 /* its filled part: the tests look at it */
static void about_card(lv_obj_t *body, long long total, long long room)
{
    about_card_bar = NULL;
    if (total <= 0 || room < 0) return;
    if (room > total) room = total;
    char f[24], u[24], t[24], t1[64], t2[96];
    about_size(f, sizeof f, room);
    about_size(u, sizeof u, total - room);
    about_size(t, sizeof t, total);
    snprintf(t1, sizeof t1, sl_tr("%s free"), f);
    snprintf(t2, sizeof t2, sl_tr("%s used of %s"), u, t);
    lv_obj_t *r = set_info(set_group(body, "Card"), NULL, 0, t1, t2, true);
    about_dir(lv_obj_get_child(r, 0), t1);
    about_dir(lv_obj_get_child(r, 1), t2);
    lv_obj_update_layout(r);
    int rh = lv_obj_get_height(r), w = SET_INNER - 2 * SL_INSET;
    int fill = (int)((total - room) * w / total);
    if (fill < ABOUT_BAR_H && total > room) fill = ABOUT_BAR_H;   /* something on it: a dot at least */
    lv_obj_set_height(r, rh + ABOUT_BAR_H + 14);
    lv_obj_t *bar = box(r);
    lv_obj_set_size(bar, w, ABOUT_BAR_H);
    lv_obj_set_pos(bar, SL_INSET, rh - 2);
    lv_obj_set_style_radius(bar, ABOUT_BAR_H / 2, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_20, 0);
    lv_obj_t *in = about_card_bar = box(r);
    lv_obj_set_size(in, fill, ABOUT_BAR_H);
    lv_obj_set_pos(in, set_rtl() ? SL_INSET + w - fill : SL_INSET, rh - 2);
    lv_obj_set_style_radius(in, ABOUT_BAR_H / 2, 0);
    lv_obj_set_style_bg_color(in, lv_color_hex(C_ACCENT_TXT), 0);
    lv_obj_set_style_bg_opa(in, fill ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}
/* A fact about the player: its name, and what it is at the far edge, or under the name where both don't fit a line */
static lv_obj_t *about_row(lv_obj_t *g, const char *name, const char *is)
{
    int vw = about_w(g, sl_tr(is), &ss_regular_18), room = SET_INNER - 2 * SL_INSET - SL_GUTTER;
    if (sl_zune() || vw + about_w(g, sl_tr(name), &ss_semibold_21) > room)
    {
        lv_obj_t *r2 = set_info(g, NULL, 0, name, is, !sl_zune());
        about_dir(lv_obj_get_child(r2, 1), sl_tr(is));
        return r2;
    }
    lv_obj_t *r = set_info(g, NULL, 0, name, is, false), *a = lv_obj_get_child(r, 0), *b = lv_obj_get_child(r, 1);
    about_dir(b, sl_tr(is));
    lv_obj_set_width(a, room - vw);              /* no chevron here: the words have its place */
    lv_obj_set_width(b, vw);
    set_place(a, SL_INSET, lv_obj_get_style_y(a, 0), room - vw);
    set_place(b, SET_INNER - SL_INSET - vw, lv_obj_get_style_y(b, 0), vw);
    return r;
}
/* the first line of a small system file, "" when there is none (the desk). about_root: the tests' own files */
static const char *about_root = "";
static bool about_line(char *b, size_t n, const char *path)
{
    char p[256];
    snprintf(p, sizeof p, "%s%s", about_root, path);
    FILE *f = fopen(p, "r");
    if (!f || !fgets(b, (int)n, f)) b[0] = '\0';
    if (f) fclose(f);
    b[strcspn(b, "\r\n")] = '\0';
    return b[0] != '\0';
}
/* KiB of memory: all the player has, and what is free now, less what the music has yet to fill */
static long sl_music_unfilled_kb(void);
static bool about_memory(long *all, long *room)
{
    char p[256], line[96];
    snprintf(p, sizeof p, "%s/proc/meminfo", about_root);
    FILE *f = fopen(p, "r");
    *all = *room = -1;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "MemTotal: %ld", all) != 1 && sscanf(line, "MemAvailable: %ld", room) == 1) break;
    if (f) fclose(f);
    if (*all <= 0 || *room < 0) return false;
    *room = LV_MAX(0, *room - sl_music_unfilled_kb());
    return true;
}
/* how the card is formatted, as a computer names it */
static const char *about_card_format(void)
{
    char p[256], line[256], dir[96], type[24];
    snprintf(p, sizeof p, "%s/proc/mounts", about_root);
    FILE *f = fopen(p, "r");
    const char *is = NULL;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%*s %95s %23s", dir, type) == 2 && (!strcmp(dir, "/data/mnt/sd_0") || !strcmp(dir, "/run/m6-sd")))
            is = !strcmp(type, "exfat") ? "exFAT" : !strcmp(type, "ext4") ? "ext4" : !strcmp(type, "vfat") ? "FAT32" : !strcmp(type, "ntfs") ? "NTFS" : NULL;
    if (f) fclose(f);
    return is;
}
static void about_on_for(char *b, size_t n, long s)
{
    long m = s / 60;
    if (m < 60) snprintf(b, n, sl_tr("%d min"), (int)m);
    else if (m < 24 * 60) snprintf(b, n, sl_tr("%d h %d min"), (int)(m / 60), (int)(m % 60));
    else snprintf(b, n, sl_tr("%d d %d h"), (int)(m / 1440), (int)(m / 60 % 24));
}
static struct sl_wifi_status wf_st;              /* sloppy_wifi.inc */
/* The addresses, only once asked for: a photo or screenshot of About gives none away */
static void about_addresses_cb(lv_event_t *e)
{
    lv_obj_t *r = lv_event_get_current_target(e), *g = lv_obj_get_parent(r);
    char wifi[32], bt[32];
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    if (wf_st.connected && wf_st.ssid[0]) about_row(g, "Network name", wf_st.ssid);
    if (wf_st.connected && wf_st.ip[0]) about_row(g, "IP address", wf_st.ip);
    if (about_line(wifi, sizeof wifi, "/sys/class/net/wlan0/address")) about_row(g, "Wi-Fi address", sl_upper(wifi, wifi, sizeof wifi));
    if (about_line(bt, sizeof bt, "/sys/class/bluetooth/hci0/address")) about_row(g, "Bluetooth address", sl_upper(bt, bt, sizeof bt));
}
static bool about_has_addresses(void)
{
    char b[32];
    return (wf_st.connected && (wf_st.ssid[0] || wf_st.ip[0])) || about_line(b, sizeof b, "/sys/class/net/wlan0/address") ||
           about_line(b, sizeof b, "/sys/class/bluetooth/hci0/address");
}
/* What the player is and how it is doing. Only what it can tell: a value that can't be read has no row. All of it
 * small system files and what is in memory already, nothing asked over the air. */
static void about_player(lv_obj_t *body)
{
    char b[128], x[32], y[32];
    long all, room;
    int soc = sl_net_soc_id();
    lv_obj_t *g = set_group(body, "Player");
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    (void)soc;
    about_row(g, "Model", "FiiO M6");
    about_row(g, "Processor", "Samsung Exynos 7270");
#else
    about_row(g, "Model", "HiBy R1");
    snprintf(b, sizeof b, "Ingenic %s", soc == 0x0a00 || soc == 0x4a00 || soc == 0x4900 ? sl_net_soc_name(soc) : "X1600");
    about_row(g, "Processor", b);
#endif
    if (about_memory(&all, &room))
    {
        about_size(x, sizeof x, room * 1024LL);
        about_size(y, sizeof y, all * 1024LL);
        snprintf(b, sizeof b, sl_tr("%s free of %s"), x, y);
        about_row(g, "Memory", b);
    }
    snprintf(b, sizeof b, "%d \xc3\x97 %d", W, H);
    about_row(g, "Screen", b);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    about_row(g, "Sound chip", "ESS ES9018Q2C");
#else
    about_row(g, "Sound chip", "Cirrus Logic CS43131");
#endif
    int pct = battery_level(), mv = battery_voltage();
    if (pct >= 0)
    {
        int n = snprintf(b, sizeof b, "%d%%", pct > 100 ? 100 : pct);
        if (charger_inserted()) snprintf(b + n, sizeof b - n, " \xc2\xb7 %s", sl_tr("charging"));
        else if (mv > 0) snprintf(b + n, sizeof b - n, " \xc2\xb7 %d.%02d V", mv / 1000, mv % 1000 / 10);
        about_row(g, "Battery", b);
    }
    if (about_line(x, sizeof x, "/proc/uptime") && atol(x) > 0)   /* time asleep counts */
    {
        about_on_for(b, sizeof b, atol(x));
        about_row(g, "On for", b);
    }
}
static void about_library(lv_obj_t *body)
{
    char n[24];
    if (!sl_lib.n_tracks) return;
    lv_obj_t *g = set_group(body, "Library");
    about_row(g, "Songs", sl_fmt_count(n, sizeof n, sl_lib.n_tracks));
    about_row(g, "Albums", sl_fmt_count(n, sizeof n, sl_lib.n_albums));
    if (sl_lib.n_artists) about_row(g, "Artists", sl_fmt_count(n, sizeof n, sl_lib.n_artists));
}
static void about_network(lv_obj_t *body)
{
    lv_obj_t *g = set_group(body, "Network");
    about_row(g, "Wi-Fi", !global_settings.sloppy_wifi ? "Off" : wf_st.connected ? "Connected" : "Not connected");
    about_row(g, "Bluetooth", !sl_bt_state.enabled ? "Off" : sl_bt_state.connected ? "Connected" : "Not connected");
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    about_row(g, "Wireless chip", "Samsung SCSC mx140");
#else
    about_row(g, "Wireless chip", sl_net_wireless_aic() ? "AIC8800D40" : "Broadcom");
#endif
    if (!about_has_addresses()) return;
    lv_obj_t *r = about_row(g, "Addresses", "Tap to show");
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    on_click(r, about_addresses_cb, NULL);
}
static void about_software(lv_obj_t *body)
{
    static struct sl_ota_status st;
    char b[96];
    lv_obj_t *g = set_group(body, "Software");
    about_row(g, "Version", SL_VERSION);
    about_row(g, "Build", rbversion);
    sl_ota_status(&st);
    if (st.bm_built[0]) about_row(g, "Boot menu", st.bm_built);
    if (about_line(b, sizeof b, "/proc/sys/kernel/osrelease")) about_row(g, "Linux", b);
}
static void about_page(void)
{
    static lv_image_dsc_t gab, studio;
    lv_obj_t *p, *body = page_new("About", &p);
    lv_obj_t *top = box(body);
    lv_obj_set_size(top, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(top, SL_GUTTER, 0);
    lv_obj_set_style_pad_row(top, SL_SP_S, 0);
    about_pic(top, &gab, sl_gabagool_logo_px, sizeof sl_gabagool_logo_px, SL_GABAGOOL_LOGO_N, 18);
    poster_wordmark(top);
    char vb[96];
    snprintf(vb, sizeof vb, "%s %s \xc2\xb7 %s", sl_tr("Version"), SL_VERSION, SL_UPDATE_NAME);
    lv_obj_t *v = text(top, vb, &ss_regular_18, C_SUB);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
    about_dir(v, lv_label_get_text(v));
    long long card_total = 0, card_room = 0;
    if (sl_abs_card_space(&card_total, &card_room)) about_card(body, card_total, card_room);
    const char *fmt = about_card_bar ? about_card_format() : NULL;
    if (fmt) about_row(lv_obj_get_parent(lv_obj_get_parent(about_card_bar)), "Format", fmt);
    about_player(body);
    about_library(body);
    about_network(body);
    about_software(body);
    lv_obj_t *g = set_group(body, "Made by");
    lv_obj_t *sg = set_info(g, NULL, 0, "Small Gaps", "hello@smallgapsstudio.com", true);
    lv_obj_t *lg = about_pic(sg, &studio, sl_studio_logo_px, sizeof sl_studio_logo_px, SL_STUDIO_LOGO_N, 12);
    lv_obj_set_size(lg, 44, 44);                 /* small, at the side */
    lv_image_set_scale(lv_obj_get_child(lg, 0), 256 * 44 / SL_STUDIO_LOGO_N);
    lv_obj_add_flag(lg, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(lg, set_rtl() ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, set_rtl() ? SL_INSET : -SL_INSET, 0);
    /* where the studio's other apps are, a row of its own so the address
     * has the full width (the R1 has no browser: words only) */
    set_info(g, NULL, 0, "More from Small Gaps", "smallgapsstudio.com", true);
    char sj[96];
    snprintf(sj, sizeof sj, "%s\n%s", sl_tr("Helped make GabagoolOS"), "github.com/sloppyjoo");
    set_info(g, NULL, 0, "sloppyjoo", sj, true);
    char ty[160];                                /* the tape's art, used with their permission */
    snprintf(ty, sizeof ty, "%s\n%s", sl_tr("Drew the tape on Now Playing"), "reddit.com/u/TyElam");
    set_info(g, NULL, 0, "TyElam", ty, true);
    g = set_group(body, "Built on");
    char rb[128], lv[128];
    snprintf(rb, sizeof rb, "%s \xc2\xb7 GNU GPL 2+", sl_tr("The music player underneath"));
    set_info(g, NULL, 0, "Rockbox", rb, true);
    snprintf(lv, sizeof lv, "%s \xc2\xb7 MIT", sl_tr("Draws everything you see"));
    set_info(g, NULL, 0, "LVGL", lv, true);
    set_info(g, NULL, 0, "Source Sans 3", "Adobe \xc2\xb7 SIL Open Font License 1.1", true);
    set_info(g, NULL, 0, "WillNHT and bahusoid", "Where GabagoolOS started", true);
    opt_note(body, "Free and open source under the GNU GPL, version 2 or later. Source code, the install guide and help: github.com/SmallGaps/gabagoolOS");
    page_push(p);
}
/* The top of Settings: the boot poster's wordmark on a deep shade of the accent
 * (in every theme), the player and update under it, then battery and library. */
#define SET_HERO_INK  0xf4f6fa               /* near white */
#define SET_HERO_SUB  0xe3e8ee               /* light enough on any deep shade */
/* "GABAGOOLOS · GAME ON THEN UPDATE": the name in capitals */
static const char *sl_update_footer(void)
{
    static char b[96];
    if (!b[0])
    {
        snprintf(b, sizeof b, "GABAGOOLOS \xc2\xb7 %s UPDATE", SL_UPDATE_NAME);
        for (char *c = b; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    }
    return b;
}
/* the banner, tapped: Happy Holiday mode on or off. Only the banner is made
 * again: rebuilding every page froze the player for seconds. */
static void set_hero(lv_obj_t *body);
static void set_hero_cb(lv_event_t *e)
{
    lv_obj_t *h = e ? lv_event_get_current_target(e) : NULL, *body = h ? lv_obj_get_parent(h) : NULL;
    holiday_apply(!global_settings.sloppy_holiday);
    char b[64];
    snprintf(b, sizeof b, "%s: %s", sl_tr("Happy Holiday mode"), sl_tr(global_settings.sloppy_holiday ? "On" : "Off"));
    toast(b);
    if (!body) return;
    int32_t at = lv_obj_get_index(h);
    set_hero(body);
    lv_obj_move_to_index(lv_obj_get_child(body, -1), at);
    lv_obj_delete_async(h);              /* not in its own click */
}
static void set_hero(lv_obj_t *body)
{
    lv_obj_t *h = box(body);
    lv_obj_set_size(h, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(h, sl_zune() ? 0 : SL_R_LG, 0);
    /* the accent, deepened so the light wordmark and white text read on any
     * colour; in December with Happy Holiday on, pine green with a red edge
     * and a little snow. Flat: a gradient bands on the 16-bit panel */
    bool xmas = global_settings.sloppy_holiday && santa_month();
    int share = sl_comic() ? 90 : 115;   /* the comic ones' bright yellow and sky blue: less of it */
    lv_color_t deep = lv_color_mix(lv_color_hex(sl_accent()), lv_color_hex(sl_navy() ? 0x0b1016 : 0x0c0c0c), share);
    lv_color_t deep_down = lv_color_mix(lv_color_hex(sl_accent()), lv_color_hex(sl_navy() ? 0x0b1016 : 0x0c0c0c), share + 25);
    lv_obj_set_style_bg_color(h, xmas ? lv_color_hex(0x1d4a32) : deep, 0);
    lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(h, xmas ? lv_color_hex(0x27603f) : deep_down, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(h, lv_color_hex(xmas ? 0xc8312a : 0xffffff), 0);
    lv_obj_set_style_border_opa(h, xmas ? LV_OPA_COVER : 30, 0);
    if (xmas)
    {   /* a few still flakes, the same every time: no timer, nothing redrawn */
        static const int16_t fx[] = { 22, 61, 118, 170, 236, 292, 341, 396, 412, 88, 207, 372 };
        static const int16_t fy[] = { 14, 40, 9, 31, 12, 44, 20, 37, 10, 70, 58, 66 };
        static const uint8_t fr[] = { 3, 2, 2, 3, 2, 3, 2, 2, 3, 2, 2, 2 };
        for (unsigned i = 0; i < sizeof fx / sizeof fx[0]; i++)
        {
            lv_obj_t *f = box(h);
            lv_obj_add_flag(f, LV_OBJ_FLAG_IGNORE_LAYOUT);
            lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(f, 2 * fr[i], 2 * fr[i]);
            lv_obj_set_pos(f, fx[i] * (W - 2 * SL_GUTTER) / 448, fy[i]);
            lv_obj_set_style_radius(f, SL_R_FULL, 0);
            lv_obj_set_style_bg_color(f, lv_color_hex(0xf4f6fa), 0);
            lv_obj_set_style_bg_opa(f, i % 3 ? 150 : 220, 0);
        }
    }
    lv_obj_set_style_border_width(h, sl_zune() ? 0 : 1, 0);
    lv_obj_set_style_pad_top(h, SL_INSET - SL_SP_XS, 0);
    lv_obj_set_style_pad_bottom(h, SL_INSET, 0);
    lv_obj_set_style_pad_hor(h, SL_INSET, 0);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    press_motion(h);
    press_sink(h, W - 2 * SL_GUTTER, 160);
    poster_wordmark(h);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    lv_obj_t *d = text(h, "FiiO M6 \xc2\xb7 " SL_UPDATE_NAME, &ss_regular_18, SET_HERO_SUB);
#else
    lv_obj_t *d = text(h, "HiBy R1 \xc2\xb7 " SL_UPDATE_NAME, &ss_regular_18, SET_HERO_SUB);
#endif
    lv_obj_set_style_text_color(d, lv_color_hex(SET_HERO_SUB), 0);
    lv_obj_set_width(d, lv_pct(100));
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
    label_lines(d, 1);
    /* three equal columns, the number over its word, so a big library
     * never pushes a word off the card */
    lv_obj_t *stats = box(h);
    lv_obj_set_size(stats, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_margin_top(stats, SL_GUTTER, 0);
    lv_obj_set_style_pad_top(stats, SL_GUTTER, 0);
    lv_obj_set_style_border_side(stats, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(stats, 1, 0);
    lv_obj_set_style_border_color(stats, lv_color_hex(SET_HERO_INK), 0);
    lv_obj_set_style_border_opa(stats, 30, 0);
    lv_obj_set_flex_flow(stats, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_base_dir(stats, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    char n[3][16];
    const char *what[3] = { "battery", sl_tr_count(sl_lib.n_tracks, "song", "songs"), sl_tr_count(sl_lib.n_albums, "album", "albums") };
    snprintf(n[0], sizeof n[0], "%d%%", battery_level() < 0 ? 0 : battery_level());
    sl_fmt_count(n[1], sizeof n[1], sl_lib.n_tracks);
    sl_fmt_count(n[2], sizeof n[2], sl_lib.n_albums);
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *col = box(stats);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *num = text_light(col, n[i], &ss_semibold_23);
        lv_obj_set_style_text_color(num, lv_color_hex(SET_HERO_INK), 0);
        lv_obj_set_width(num, lv_pct(100));
        lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_CENTER, 0);
        label_lines(num, 1);
        lv_obj_set_style_pad_bottom(col, sl_line_h(&ss_regular_16) - lv_font_get_line_height(&ss_regular_16), 0);   /* Arabic descenders */
        lv_obj_t *word = text(col, what[i], &ss_regular_16, SET_HERO_SUB);
        lv_obj_set_style_text_color(word, lv_color_hex(SET_HERO_SUB), 0);
        lv_obj_set_width(word, lv_pct(100));
        lv_obj_set_style_text_align(word, LV_TEXT_ALIGN_CENTER, 0);
        label_lines(word, 1);
    }
    on_click(h, set_hero_cb, NULL);
}

/* Developer options stay hidden until the version line at the bottom of
 * Settings is tapped, then for the rest of the session. */
static bool dev_unlocked;
static void dev_overlay(int on)
{
    global_settings.sloppy_dev_overlay = on;
    devhud_show(on);
}
static void dev_reveal_cb(lv_event_t *e)
{
    lv_obj_t *dev = lv_event_get_user_data(e);
    if (!lv_obj_has_flag(dev, LV_OBJ_FLAG_HIDDEN)) return;
    dev_unlocked = true;
    lv_obj_remove_flag(dev, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(dev);
    lv_obj_scroll_to_view_recursive(dev, LV_ANIM_ON);
    toast("Developer options unlocked");
}
static void reset_all_settings_open_cb(lv_event_t *e);
static void er_open_cb(lv_event_t *e);
/* A page that is only ways on to others */
#define SET_HUB_PAGE(title, sec, entries) \
    lv_obj_t *p, *body = page_new(title, &p); \
    set_hub(body, sec, ARRAYLEN(sec), entries, ARRAYLEN(entries)); \
    page_push(p)
static void accounts_page(void) { SET_HUB_PAGE("Accounts", set_account_sections, set_account_entries); }
static void lang_time_page(void) { SET_HUB_PAGE("Language and time", set_lang_sections, set_lang_entries); }
static void system_hub_page(void) { SET_HUB_PAGE("System", set_system_sections, set_system_entries); }
/* a file the user posts, or sent over Wi-Fi when they ask (sloppy_report.inc) */
static void bugs_page(void)
{
    lv_obj_t *p, *body = page_new("Bug reports", &p);
    lv_obj_t *g = set_group(body, NULL);
    /* their lines under them: beside, at the biggest text, both were cut to a word */
    set_action_sub(g, LV_SYMBOL_FILE, 0x2d7ff0, "Make a bug report", "A file on the card for a GitHub issue", report_make_cb, NULL);
#if !defined(FIIO_M6_LINUX) || defined(SIMULATOR)
    set_action_sub(g, LV_SYMBOL_UPLOAD, 0x2d7ff0, "Send a report now", "Your newest logs, over Wi-Fi, for a bug you're telling us about", report_send_cb, NULL);
    set_switch(g, "Send crash reports", "After a crash or freeze, its report goes out by itself over Wi-Fi", global_settings.sloppy_crash_send, rs_set);
#endif
    set_switch(g, "Record lag", "Every slow moment and audio dropout goes in the log", lag_rec, lag_set);
    opt_note(body, "A report leaves out network names, passwords, accounts and server addresses. Song and file names stay, so we can see what played.");
    page_push(p);
}
static void reset_page(void)
{
    lv_obj_t *p, *body = page_new("Reset", &p);
    lv_obj_t *g = set_group(body, NULL);
    set_danger(g, LV_SYMBOL_TRASH, "Reset all settings", reset_all_settings_open_cb, NULL);
    set_danger(g, LV_SYMBOL_TRASH, "Erase GabagoolOS data", er_open_cb, NULL);
    opt_note(body, "Reset puts every setting back. Erase also clears history, taste, games and caches. Your music and files always stay.");
    page_push(p);
}
static void advanced_page(void)
{
    lv_obj_t *p, *body = page_new("Advanced", &p);
    lv_obj_t *g = set_group(body, "OTHER SYSTEMS");
    set_row(g, LV_SYMBOL_HOME, 0x66738a, "Open Classic Rockbox", NULL, ACT_CLASSIC);
#if !defined(FIIO_M6_LINUX) || defined(SIMULATOR)
    set_link_sub(g, LV_SYMBOL_POWER, 0x8b6fd6, "Start menu", "Restarts to choose GabagoolOS or the HiBy player", NULL,
                 card_row_cb, (void *)(intptr_t)0x20015);
#endif
    page_push(p);
}

/* Settings: search, whose player this is, then everything there is to
 * set, as a list (one row each, its value at the end) or as tiles. The
 * rarely used things wait under System. */
static void system_page(void)
{
    lv_obj_t *p, *body = page_new("Settings", &p);
    settings_search_pill(body);
    set_hero(body);
    set_hub(body, set_sections, ARRAYLEN(set_sections), set_entries, ARRAYLEN(set_entries));
    lv_obj_t *foot = text(body, sl_update_footer(), &ss_semibold_18, C_DIM);
    lv_obj_set_width(foot, lv_pct(100));
    lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(foot, 2, 0);
    lv_obj_set_style_pad_top(foot, SL_INSET + SL_SP_XS, 0);
    lv_obj_set_style_pad_bottom(foot, SL_SP_S, 0);
    lv_obj_add_flag(foot, LV_OBJ_FLAG_CLICKABLE);
    /* a section title and its card, hidden together */
    lv_obj_t *dev = box(body);
    lv_obj_set_size(dev, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(dev, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *g = set_group(dev, "DEVELOPER");
    set_switch(g, "Performance overlay", "FPS, frame times, CPU and memory up top", global_settings.sloppy_dev_overlay, dev_overlay);
    if (!dev_unlocked && !global_settings.sloppy_dev_overlay) lv_obj_add_flag(dev, LV_OBJ_FLAG_HIDDEN);
    on_click(foot, dev_reveal_cb, dev);
    page_push(p);
}

/* Customization > Turn-off screen: its own page (sloppy.c), with what holding Power opens under it */
static void turn_off_page(void)
{
    int n = npages;
    offlogo_page();
    if (npages > n) power_menu_picks(lv_obj_get_child(pages[npages - 1], 1));
}
/* The home, Now Playing and the lock screen in small, side by side; a tap opens that one's page. The last
 * two are their pages' own sketches, grown to the size of the home's. */
#define CZ_PIC_W 130
static void cz_grow(lv_obj_t *o)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    {
        lv_obj_t *c = lv_obj_get_child(o, i);
        int w = lv_obj_get_style_width(c, 0), h = lv_obj_get_style_height(c, 0);
        if (!LV_COORD_IS_PCT(w)) lv_obj_set_size(c, w * CZ_PIC_W / SET_PIC_W, h * CZ_PIC_W / SET_PIC_W);
        lv_obj_set_pos(c, lv_obj_get_style_x(c, 0) * CZ_PIC_W / SET_PIC_W, lv_obj_get_style_y(c, 0) * CZ_PIC_W / SET_PIC_W);
        cz_grow(c);
    }
}
static void cz_pics(lv_obj_t *body)
{
    static const struct { const char *name; intptr_t act; } to[] = {
        { "Home", 0x20009 }, { "Now Playing", 0x20016 }, { "Lock screen", 0x2000b } };
    int h = SET_PIC_H * CZ_PIC_W / SET_PIC_W, cw = (W - 2 * SL_GUTTER) / 3, tall = 0;
    for (int i = 0; i < 3; i++)              /* the buttons under them stand in one line */
    {
        bool fit = set_words_fit(sl_tr(to[i].name), &ss_semibold_18, cw);
        tall = LV_MAX(tall, !fit && !set_words_fit(sl_tr(to[i].name), &ss_regular_16, cw) ? lv_font_get_line_height(&ss_regular_16) :
                                set_text_h(sl_tr(to[i].name), fit ? &ss_semibold_18 : &ss_regular_16, cw));
    }
    lv_obj_t *row = box(body);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_base_dir(row, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    for (int i = 0; i < 3; i++)
    {
        lv_obj_t *c = box(row);
        lv_obj_set_size(c, cw, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_ver(c, SL_SP_S, 0);
        lv_obj_set_style_radius(c, SL_R_SM, 0);
        lv_obj_add_style(c, &st_row_pr, LV_STATE_PRESSED);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(c, SL_SP_S, 0);
        lv_obj_t *pic = box(c);
        lv_obj_set_size(pic, CZ_PIC_W, h);
        lv_obj_remove_flag(pic, LV_OBJ_FLAG_CLICKABLE);
        if (i)
        {
            if (i == 1) np_style_sketch(pic, LV_CLAMP(0, global_settings.sloppy_np_style, 3));
            else lock_player_sketch(pic, LV_CLAMP(0, global_settings.sloppy_lock_player, 3));
            cz_grow(pic);
            lv_obj_center(lv_obj_get_child(pic, 0));
        }
        else
        {
            for (int k = 0; k < TH_NF; k++) th_own[k] = th_get(k);
            lv_obj_t *s = box(set_pic_screen(pic, CZ_PIC_W, h, 0x000000));   /* on a child, so the corners clip it */
            lv_obj_set_size(s, lv_pct(100), lv_pct(100));
            lv_obj_add_event_cb(s, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)TH_OWN);
        }
        lv_obj_t *l = text(c, to[i].name, set_words_fit(sl_tr(to[i].name), &ss_semibold_18, cw) ? &ss_semibold_18 : &ss_regular_16, C_TEXT);
        lv_obj_set_width(l, cw);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if (!set_words_fit(sl_tr(to[i].name), &ss_regular_16, cw)) sl_fit_now(l, cw);   /* never a word cut in two */
        lv_obj_set_height(l, tall);
        /* says that all of it is a button */
        lv_obj_t *b = box(c);
        lv_obj_set_size(b, CZ_PIC_W, 38);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(b, sl_zune() ? 0 : SL_R_FULL, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        hairline(b);
        lv_obj_t *t = text(b, sl_case("Customize"), set_text_w(sl_tr("Customize"), &ss_semibold_18) <= CZ_PIC_W - 2 * SL_SP_S ? &ss_semibold_18 : &ss_regular_16, C_ACCENT_TXT);
        sl_fit(t);
        lv_obj_center(t);
        press_motion(c);
        on_click(c, card_row_cb, (void *)to[i].act);
    }
}
/* Customization: the three screens seen most, as they look now, then the rest */
static void appearance_page(void)
{
    lv_obj_t *p, *body = page_new("Customization", &p);
    if (santa_month())   /* not everyone keeps Christmas: the switch is there in December only */
    {
        /* its line's last two words kept together in whatever language it is in: "screen", "הנעילה" and
         * "verrouillé" each sat alone on a line of their own */
        static char line[240];
        const char *tr = sl_tr("Snow on the home screen and Santa on the lock screen");
        const char *sp = strrchr(tr, ' ');
        if (sp && sp != strchr(tr, ' ') && strlen(tr) + 2 < sizeof line)
            snprintf(line, sizeof line, "%.*s\xc2\xa0%s", (int)(sp - tr), tr, sp + 1);
        else strlcpy(line, tr, sizeof line);
        set_switch(set_group(body, sl_trk("December (heading)", "December")), "Happy Holiday mode", line, global_settings.sloppy_holiday != 0, holiday_apply);
    }
    cz_pics(body);
    set_hub(body, set_custom_sections, ARRAYLEN(set_custom_sections), set_custom_entries, ARRAYLEN(set_custom_entries));
    page_push(p);
}
/* Library: what is on the player, then keeping it current */
/* Library options: how the album grids look */
static void lo_badges(int on) { global_settings.sloppy_album_badges = on; }
static void lo_artist(int on) { global_settings.sloppy_album_no_artist = !on; }
static void lo_delete(int on) { global_settings.sloppy_files_delete = on; }
/* Split or whole artists and genres: the lists are made again next time they open.
 * Join compilations and Ignore The, A and An reload the library as the page closes (db_update_reload). */
static bool lo_reread;
static void tp_db_auto(int on) { global_settings.sloppy_db_auto = on; }
static void lo_layout(int v) { global_settings.sloppy_album_layout = v; }
static const char *lo_v_folders(void);
static void lo_split_artists(int on) { global_settings.sloppy_artists_whole = !on; tag_pages_drop(); }
static void lo_split_genres(int on) { global_settings.sloppy_genres_whole = !on; tag_pages_drop(); }
static void lo_join(int on) { global_settings.sloppy_albums_apart = !on; lo_reread = true; }
static void lo_articles(int on) { global_settings.sloppy_sort_articles = !on; lo_reread = true; }
static void db_options_reread(void *unused);
static void lo_page_deleted(lv_event_t *e)
{
    (void)e;
    if (!lo_reread) return;
    lo_reread = false;
    lv_async_call(db_options_reread, NULL);
}
static const char *lo_v_seps(void)
{
    static char b[64];
    int n = 0;
    b[0] = '\0';
    for (int i = 0; i < TG_SEPS; i++)
        if (!(global_settings.sloppy_split_off & tg_seps[i].bit))
            n += snprintf(b + n, sizeof b - n, "%s%s", n ? "  " : "", tg_seps[i].name);
    return n ? b : sl_tr("Nothing");
}
/* Settings > Library: what is read from the card, and how it is sorted */
static void library_options_page(void)
{
    lv_obj_t *p, *body = page_new("Library", &p);
    lv_obj_add_event_cb(p, lo_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_t *c = opt_card(body, "Finding your music", NULL);
    set_action_sub(c, NULL, 0, "Update library", "Scans everything from the start", card_row_cb, (void *)(intptr_t)ACT_REBUILD);
    set_switch(c, "Look for changes at start-up", "New, changed and removed songs, without scanning everything again",
               global_settings.sloppy_db_auto, tp_db_auto);
    set_action_sub(c, NULL, 0, "Folders to scan", lo_v_folders(), card_row_cb, (void *)(intptr_t)0x20024);
    opt_note(body, "Changes are also picked up after USB mode and after Files or Wi-Fi transfer add music.");
    c = opt_card(body, NULL, NULL);
    set_action_sub(c, NULL, 0, "Lyrics and covers", "Fetch the missing ones over Wi-Fi", card_row_cb, (void *)(intptr_t)0x20025);
    c = opt_card(body, "Artists and genres", NULL);
    set_switch(c, "Split artists", "\"Artist feat. Guest\" lists the song under each of them",
               !global_settings.sloppy_artists_whole, lo_split_artists);
    set_action_sub(c, NULL, 0, "Split on", lo_v_seps(), card_row_cb, (void *)(intptr_t)0x20022);
    set_action_sub(c, NULL, 0, "Keep together", "Band names that only look like two artists", card_row_cb, (void *)(intptr_t)0x20023);
    set_switch(c, "Split genres", "\"Rock; Pop\" counts for Rock and for Pop", !global_settings.sloppy_genres_whole, lo_split_genres);
    opt_note(body, "Artists lists everyone a song names. Album artists keeps each album under the artist it's credited to.");
    c = opt_card(body, "Albums and order", NULL);
    set_switch(c, "Join compilations", "Songs of one album in one folder, by different artists, make one album by Various Artists",
               !global_settings.sloppy_albums_apart, lo_join);
    set_switch(c, "Ignore The, A and An", "The Beatles under B", !global_settings.sloppy_sort_articles, lo_articles);
    opt_note(body, "These two read your library again when you leave this page. The music keeps playing.");
    /* off unless asked for: Files can then delete, and asks every time */
    c = opt_card(body, "Files", NULL);
    set_switch(c, "Allow deleting files", "Delete in Files, on a held file and when picking",
               global_settings.sloppy_files_delete, lo_delete);
    opt_note(body, "Every delete asks first and can't be undone. GabagoolOS's own folder, .rockbox, is never deleted.");
    page_push(p);
}
/* Customization > Music pages: how albums and loved songs look */
static void music_look_page(void)
{
    lv_obj_t *p, *body = page_new("Music pages", &p);
    lv_obj_t *c = opt_card(body, "Albums", NULL);
    static const char *const layouts[] = { "Cover and color", "Big cover" };
    opt_label(c, "Album page");
    opt_chips(c, layouts, 2, global_settings.sloppy_album_layout == 1, lo_layout);
    set_switch(c, "Quality badges", "Lossy, CD, Hi-Res or DSD on each cover", global_settings.sloppy_album_badges, lo_badges);
    set_switch(c, "Show artist", "Under each album's title", !global_settings.sloppy_album_no_artist, lo_artist);
    opt_note(body, "Big cover shows an album's cover across the page, its words beneath.");
    opt_note(body, "Hi-Res is more than 16 bits or 48 kHz, read from each album's first song.");
    static const char *const marks[] = { "Heart", "Star" };
    c = opt_card(body, "Loved songs", "How a loved song is marked, in Now Playing and in your lists");
    opt_chips(c, marks, 2, global_settings.sloppy_love_star == 1, np_love_mark_set);
    c = set_group(body, "Order");
    set_link(c, LV_SYMBOL_LIST, 0x4f7fe0, "Arrange Music", NULL, mu_arrange_cb, NULL);
    page_push(p);
}
/* Library > Folders to scan: the tag database's exclude list (its
 * Audiobooks switch for the audiobook folder). Leaving the page looks for changes. */
static bool lo_folders_changed;
static int lo_cmp_name(const void *a, const void *b) { return sl_sort_cmp(*(const char *const *)a, *(const char *const *)b); }
static bool lo_is_books(const char *path)
{
    const char *b = global_settings.audiobook_folder;
    size_t n = strlen(b);
    while (n && b[n - 1] == '/') n--;
    return n && !strncasecmp(path, b, n) && !path[n];
}
static bool lo_folder_scanned(const char *path)
{
    if (lo_is_books(path)) return !global_settings.db_exclude_audiobooks;
    return !tagcache_folder_listed(path);
}
static const char *lo_v_folders(void)
{
    static char b[48];
    int out = 0;
    for (const char *p = global_settings.db_exclude_folders; *p; p++) if (p == global_settings.db_exclude_folders || p[-1] == ':') out++;
    if (!out) return sl_tr("Every folder");
    return sl_count(b, sizeof b, out, "%s left out", "%s left out");
}
static void lo_folder_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    const char *path = lv_event_get_user_data(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (lo_is_books(path)) global_settings.db_exclude_audiobooks = !on;
    else if (!tagcache_set_folder_excluded(path, !on))
    {
        if (on) lv_obj_remove_state(sw, LV_STATE_CHECKED); else lv_obj_add_state(sw, LV_STATE_CHECKED);
        toast_warn("That's as many folders as can be left out");
        return;
    }
    if (settings_save() != 0) toast_warn("Could not save settings");
    lo_folders_changed = true;
}
static void lo_folder_free(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }
static void lo_folders_deleted(lv_event_t *e)
{
    (void)e;
    if (!lo_folders_changed) return;
    lo_folders_changed = false;
    db_update_begin(false);              /* looks for changes, and says so */
}
#define LO_FOLDERS_MAX 64
static void lo_folders_page(void)
{
    lv_obj_t *p, *body = page_new("Folders to scan", &p);
    lv_obj_add_event_cb(p, lo_folders_deleted, LV_EVENT_DELETE, NULL);
    /* the folders at the top of the card, A to Z, and any left out deeper down */
    char *names[LO_FOLDERS_MAX];
    int n = 0;
    DIR *d = opendir("/");
    struct dirent *en;
    while (d && (en = readdir(d)) != NULL && n < LO_FOLDERS_MAX)
    {
        if (en->d_name[0] == '.' || !(dir_get_info(d, en).attribute & ATTR_DIRECTORY)) continue;
        if (!strcasecmp((char *)en->d_name, "System Volume Information") || !strcasecmp((char *)en->d_name, "LOST.DIR")
            || en->d_name[0] == '$') continue;
        size_t len = strlen((char *)en->d_name) + 2;
        if ((names[n] = lv_malloc(len))) { snprintf(names[n], len, "/%s", en->d_name); n++; }
    }
    if (d) closedir(d);
    if (n > 1) qsort(names, (size_t)n, sizeof *names, lo_cmp_name);
    for (const char *q = global_settings.db_exclude_folders; *q && n < LO_FOLDERS_MAX; )
    {
        const char *end = strchr(q, ':');
        size_t len = end ? (size_t)(end - q) : strlen(q);
        bool seen = false;
        for (int i = 0; i < n && !seen; i++) seen = strlen(names[i]) == len && !strncasecmp(names[i], q, len);
        if (len && !seen && (names[n] = lv_malloc(len + 1))) { memcpy(names[n], q, len); names[n][len] = '\0'; n++; }
        if (!end) break;
        q = end + 1;
    }
    if (!n) sl_empty(body, IC_FILES, 96, "No folders on the card", "Songs at the top of the card are always scanned.", 40);
    else
    {
        lv_obj_t *g = set_group(body, "Scan these folders");
        for (int i = 0; i < n; i++)
        {
            /* how much of the library each holds now */
            size_t len = strlen(names[i]);
            int songs = 0;
            for (int t = 0; t < sl_lib.n_tracks; t++)
            {
                /* the folder is a whole part of the song's (its file's name has no '/') */
                const char *d = sl_lib.tracks[t].file ? sl_lib.dirs[sl_lib.tracks[t].dir] : "";
                if (!strncasecmp(d, names[i], len) && d[len] == '/') songs++;
            }
            char line[48];
            bool on = lo_folder_scanned(names[i]);
            if (!on) strlcpy(line, sl_tr(lo_is_books(names[i]) ? "In Audiobooks instead" : "Left out"), sizeof line);
            else sl_count(line, sizeof line, songs, "%s song in the library", "%s songs in the library");
            lv_obj_t *sw = set_switch(g, names[i] + 1, line, on, NULL);
            lv_obj_add_event_cb(sw, lo_folder_cb, LV_EVENT_VALUE_CHANGED, names[i]);
            lv_obj_add_event_cb(sw, lo_folder_free, LV_EVENT_DELETE, names[i]);
        }
    }
    opt_note(body, "A folder turned off leaves the library when you leave this page, and comes back when it's turned on again. Its files stay on the card.");
    page_push(p);
}

/* Library options > Split on: each way of naming several artists */
static void lo_sep_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    int bit = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_obj_has_state(sw, LV_STATE_CHECKED)) global_settings.sloppy_split_off &= ~bit;
    else global_settings.sloppy_split_off |= bit;
    tag_pages_drop();
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static void lo_seps_page(void)
{
    lv_obj_t *p, *body = page_new("Split on", &p);
    lv_obj_t *g = set_group(body, "Split artists on");
    for (int i = 0; i < TG_SEPS; i++)
    {
        lv_obj_t *sw = set_switch(g, tg_seps[i].example, tg_seps[i].note, !(global_settings.sloppy_split_off & tg_seps[i].bit), NULL);
        lv_obj_add_event_cb(sw, lo_sep_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)tg_seps[i].bit);
    }
    opt_note(body, "Names on Keep together, and well-known ones like Simon & Garfunkel, always stay whole.");
    page_push(p);
}
/* Library options > Keep together: names kept whole, and every name in the
 * library that was split where a band's name could look the same */
#define LO_KEEP_ROWS 400
static void lo_keep_free(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }
static void lo_keep_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    const char *name = lv_event_get_user_data(e);
    tg_keep_set(name, lv_obj_has_state(sw, LV_STATE_CHECKED));
    tag_pages_drop();
}
static void lo_keep_page(void)
{
    lv_obj_t *p, *body = page_new("Keep together", &p);
    tg_keep_load();
    /* the library's names that split on &, a comma, a slash, x or vs.,
     * each once, A to Z */
    int cap = sl_lib.n_albums + sl_lib.n_tracks, n = 0;
    const char **names = malloc(((size_t)cap + 1) * sizeof *names);
    for (int pass = 0; names && pass < 2; pass++)
        for (int i = 0; i < (pass ? sl_lib.n_tracks : sl_lib.n_albums); i++)
        {
            const char *s = pass ? sl_lib.tracks[i].artist : sl_lib.albums[i].artist;
            struct tg_piece pc[TG_PIECES];
            bool amb;
            if (!s || tg_split(s, false, pc, TG_PIECES, &amb) < 2 || !amb) continue;
            names[n++] = s;
        }
    if (names && n > 1)
    {
        qsort(names, (size_t)n, sizeof *names, lo_cmp_name);
        int m = 1;
        for (int i = 1; i < n; i++) if (strcasecmp(names[i], names[m - 1])) names[m++] = names[i];
        n = m;
    }
    lv_obj_t *g;
    if (tg_keep_n)
    {
        g = set_group(body, "Kept whole");
        /* the card's list is copied: a switch turned off takes the name off it */
        for (int i = 0; i < tg_keep_n; i++)
        {
            char *copy = lv_strdup(tg_keep_user[i]);
            lv_obj_t *sw = set_switch(g, copy, NULL, true, NULL);
            lv_obj_add_event_cb(sw, lo_keep_cb, LV_EVENT_VALUE_CHANGED, copy);
            lv_obj_add_event_cb(sw, lo_keep_free, LV_EVENT_DELETE, copy);
        }
    }
    if (n)
    {
        char b[64];
        g = set_group(body, sl_count(b, sizeof b, n, "%s NAME SPLIT IN YOUR LIBRARY", "%s NAMES SPLIT IN YOUR LIBRARY"));
        for (int i = 0; i < n && i < LO_KEEP_ROWS; i++)
        {
            struct tg_piece pc[TG_PIECES];
            char line[160];
            int k = tg_split(names[i], false, pc, TG_PIECES, NULL), at = 0;
            for (int j = 0; j < k && at < (int)sizeof line - 8; j++)
                at += snprintf(line + at, sizeof line - at, "%s%.*s", j ? " \xc2\xb7 " : "", pc[j].len, pc[j].p);
            lv_obj_t *sw = set_switch(g, names[i], line, false, NULL);
            lv_obj_add_event_cb(sw, lo_keep_cb, LV_EVENT_VALUE_CHANGED, (void *)names[i]);
        }
        if (n > LO_KEEP_ROWS) set_text(g, sl_tr("The first 400, A to Z."), C_SUB);
    }
    if (!n && !tg_keep_n)
        sl_empty(body, IC_ARTISTS, 96, "Nothing to keep together", "No name in your library was split where a band's name could look the same.", 40);
    opt_note(body, "Simon & Garfunkel, Earth, Wind & Fire and other well-known names always stay whole. A name turned on here counts as one artist.");
    free(names);
    page_push(p);
}
static void sl_library_page(void)
{
    lv_obj_t *p, *body = page_new("Your library", &p);
    set_hub(body, set_library_sections, ARRAYLEN(set_library_sections), set_library_entries, ARRAYLEN(set_library_entries));
    page_push(p);
}

/* Customization > Settings */
static void set_layout_cb(lv_event_t *e)
{
    int choice = (int)(intptr_t)lv_event_get_user_data(e);
    if (choice == global_settings.sloppy_settings_tiles) return;
    global_settings.sloppy_settings_tiles = choice;
    appearance_changed_on(settings_layout_page, false);   /* Settings again, in the new layout */
}
/* Big icons: Settings again at the new size, this page with it */
static void set_big_icons_apply(int on)
{
    global_settings.sloppy_big_icons = on ? 1 : 0;
    appearance_changed_on(settings_layout_page, false);
}
/* a little Settings: rows in a card, or squares two by two */
static void set_layout_sketch(lv_obj_t *pic, bool tiles)
{
    lv_obj_t *s = set_pic_screen(pic, SET_PIC_W, SET_PIC_H, C_BG);
    static const uint32_t tints[] = { 0x2d7ff0, 0x0aa9c7, 0xe8408a, 0xf0602f };
    for (int i = 0; i < 4; i++)
    {
        lv_obj_t *c = box(s);
        lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, SL_R_MINI, 0);
        lv_obj_t *ic = box(c);
        lv_obj_set_size(ic, 10, 10);
        lv_obj_set_style_radius(ic, SL_R_MINI, 0);
        lv_obj_set_style_bg_color(ic, lv_color_hex(tints[i]), 0);
        lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
        lv_obj_t *ln = box(c);
        lv_obj_set_style_bg_color(ln, lv_color_hex(C_SUB), 0);
        lv_obj_set_style_bg_opa(ln, LV_OPA_60, 0);
        lv_obj_set_style_radius(ln, SL_R_FULL, 0);
        if (tiles)
        {
            /* the tiles: flat, square cornered, dark, the icon in its own colour in the middle */
            lv_obj_set_size(c, 29, 29);
            lv_obj_set_pos(c, 6 + i % 2 * 32, 16 + i / 2 * 32);
            lv_obj_set_style_radius(c, 0, 0);
            if (sl_theme() == 2) lv_obj_set_style_bg_color(c, lv_color_hex(0x141414), 0);
            lv_obj_set_style_radius(ic, SL_R_FULL, 0);
            lv_obj_set_style_bg_color(ic, lv_color_hex(set_metro_bright(tints[i])), 0);
            lv_obj_set_pos(ic, 10, 7);
            lv_obj_set_size(ic, 9, 9);
            lv_obj_set_size(ln, 14, 2);
            lv_obj_set_pos(ln, 3, 23);
        }
        else
        {
            lv_obj_set_size(c, 60, 20);
            lv_obj_set_pos(c, 5, 8 + i * 22);
            lv_obj_set_pos(ic, 4, 5);
            lv_obj_set_size(ln, 32, 3);
            lv_obj_set_pos(ln, 19, 9);
        }
    }
}
/* how a choice of a few looks, everywhere there is one: pages made from now on */
static void choices_cb(lv_event_t *e)
{
    global_settings.sloppy_choices = (int)(intptr_t)lv_event_get_user_data(e);
    set_check_mark(lv_event_get_current_target(e));
    if (settings_save() != 0) toast_warn("Could not save customization settings");
}
static void choices_sketch(lv_obj_t *pic, int look)
{
    lv_obj_t *s = set_pic_screen(pic, 60, 100, C_BG), *card = box(s);
    lv_obj_set_size(card, 50, 60);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, sl_zune() ? 0 : SL_R_XS, 0);
    /* x, y, w, h, 1 round, 2 the accent */
    static const uint8_t blocks[][5] = { { 4, 12, 20, 17, 2 }, { 25, 12, 21, 17, 0 }, { 4, 30, 20, 17, 0 }, { 25, 30, 21, 17, 0 } },
        list[][5] = { { 5, 10, 24, 4, 0 }, { 5, 22, 18, 4, 0 }, { 5, 34, 26, 4, 0 }, { 5, 46, 20, 4, 0 }, { 40, 9, 6, 6, 3 } },
        line[][5] = { { 5, 28, 18, 4, 0 }, { 29, 28, 12, 4, 2 }, { 43, 28, 3, 4, 0 } },
        pills[][5] = { { 4, 14, 18, 14, 3 }, { 25, 14, 21, 14, 1 }, { 4, 32, 23, 14, 1 }, { 30, 32, 16, 14, 1 } };
    static const struct { const uint8_t (*r)[5]; int n; } of[] = { { blocks, 4 }, { list, 5 }, { line, 3 }, { pills, 4 } };
    for (int i = 0; i < of[look].n; i++)
    {
        const uint8_t *q = of[look].r[i];
        lv_obj_t *b = box(card);
        lv_obj_set_size(b, q[2], q[3]);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, set_rtl() ? 50 - q[0] - q[2] : q[0], q[1]);
        lv_obj_set_style_radius(b, q[4] & 1 ? LV_RADIUS_CIRCLE : 0, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(q[4] & 2 ? C_ACCENT_UI : look == OPT_BLOCKS || look == OPT_PILLS ? C_SUB : C_TEXT), 0);
        lv_obj_set_style_bg_opa(b, q[4] & 2 ? LV_OPA_COVER : look == OPT_BLOCKS || look == OPT_PILLS ? LV_OPA_40 : LV_OPA_70, 0);
    }
}
static void settings_layout_page(void)
{
    static const char *const names[] = { "List", "Tiles" };
    static const char *const notes[] = { "Grouped rows, each with what it is set to",
                                         "Big squares, two across" };
    lv_obj_t *p, *body = page_new("How Settings looks", &p);
    int choice = global_settings.sloppy_settings_tiles == 1 ? 1 : 0;
    lv_obj_t *g = set_group(body, "Layout");
    for (int i = 0; i < 2; i++)
        set_layout_sketch(lv_obj_get_child(set_pick(g, names[i], notes[i], i == choice, set_layout_cb, (void *)(intptr_t)i), 2),
                          i == 1);
    set_switch(set_group(body, "Size"), "Big icons", "Larger icons and rows in Settings", set_big(), set_big_icons_apply);
    static const char *const looks[] = { "Blocks", "List with a tick", "One line", "Pills" };
    static const char *const says[] = { "Side by side in one bar", "One under another", "The one you chose; a tap opens the rest", "Loose round buttons" };
    g = set_group(body, "Choices");
    int look = global_settings.sloppy_choices >= 0 && global_settings.sloppy_choices <= OPT_PILLS ? global_settings.sloppy_choices : OPT_BLOCKS;
    for (int i = 0; i <= OPT_PILLS; i++)
        choices_sketch(lv_obj_get_child(set_pick(g, looks[i], says[i], i == look, choices_cb, (void *)(intptr_t)i), 2), i);
    settings_icon_picks(set_group(body, "Settings icon"));
    page_push(p);
}

static void fmt_db(char *b, int n, int v) { snprintf(b, n, v > 0 ? "+%d dB" : "%d dB", v); }
static void fmt_pct(char *b, int n, int v) { snprintf(b, n, "%d%%", v); }

/* sound */
#ifdef AUDIOHW_HAVE_BASS
static void snd_bass(int v) { global_settings.bass = v; tone_shelves_apply(); }   /* with Temperature on top */
static const struct opt_slider snd_bass_o = { snd_bass, fmt_db, true, 0 };
#endif
#ifdef AUDIOHW_HAVE_TREBLE
static void snd_treble(int v) { global_settings.treble = v; tone_shelves_apply(); }
static const struct opt_slider snd_treble_o = { snd_treble, fmt_db, true, 0 };
#endif
static void snd_balance(int v) { global_settings.balance = v; sound_set(SOUND_BALANCE, v); }
static void fmt_balance(char *b, int n, int v)
{
    if (v) snprintf(b, n, "%s %d", v < 0 ? "Left" : "Right", v < 0 ? -v : v);
    else strlcpy(b, "Center", n);
}
static const struct opt_slider snd_balance_o = { snd_balance, fmt_balance, true, 0 };
/* The DSP applies a width only in its custom channel mode: the slider picks that
 * mode as it leaves 100 % and plain stereo as it comes back. The modes only
 * Classic Rockbox offers (one side, karaoke) are left as they are. */
static lv_obj_t *snd_width_row;
static bool snd_channels_ours(void)
{
    int c = global_settings.channel_config;
    return c == SOUND_CHAN_STEREO || c == SOUND_CHAN_CUSTOM || c == SOUND_CHAN_MONO;
}
static void snd_channels_apply(bool mono)
{
    if (!snd_channels_ours()) return;
    global_settings.channel_config = mono ? SOUND_CHAN_MONO :
                                     global_settings.stereo_width != 100 ? SOUND_CHAN_CUSTOM : SOUND_CHAN_STEREO;
    sound_set(SOUND_CHANNELS, global_settings.channel_config);
}
static void snd_width(int v)
{
    global_settings.stereo_width = v;
    sound_set(SOUND_STEREO_WIDTH, v);
    snd_channels_apply(global_settings.channel_config == SOUND_CHAN_MONO);
}
static const struct opt_slider snd_width_o = { snd_width, fmt_pct, true, 100 };
static void snd_mono(int on)
{
    if (!snd_channels_ours()) global_settings.channel_config = SOUND_CHAN_STEREO;   /* the switch takes over */
    snd_channels_apply(on);
    if (snd_width_row) lv_obj_update_flag(snd_width_row, LV_OBJ_FLAG_HIDDEN, on);   /* one channel has no width */
}
/* left and right swapped, on top of mono or the width (lib/rbcodec/dsp/channel_mode.c) */
static void snd_swap(int on)
{
    global_settings.sloppy_swap_channels = on;
    channel_mode_set_swap(on);
}
static void snd_width_row_deleted(lv_event_t *e) { (void)e; snd_width_row = NULL; }
/* Crossfeed: Rockbox's own (Meier's) or its custom one. The settings are
 * Rockbox's, in tenths of a dB; a step here is half a dB. */
static lv_obj_t *snd_cf_kind_row, *snd_cf_rows[4], *snd_ir_row;
/* The third kind is ours: the sound through an impulse response from a WAV
 * file on the card (sloppy_ir.c), in place of Rockbox's crossfeed. */
#define SND_CF_FILE 3
#define IR_DIR "/Impulse responses"
static int snd_cf_kind = CROSSFEED_TYPE_MEIER;   /* the kind the switch brings back */
static void fmt_half_db(char *b, int n, int v) { snprintf(b, n, "%s%d.%d dB", v < 0 ? "-" : "", (v < 0 ? -v : v) / 2, (v < 0 ? -v : v) % 2 * 5); }
static void fmt_cf_hz(char *b, int n, int v) { snprintf(b, n, "%d Hz", v * 100); }
static const char *ir_why_words(int why)
{
    switch (why)
    {
    case SL_IR_E_OPEN: return "The file could not be opened";
    case SL_IR_E_NOTWAV: return "This file isn't a WAV sound file";
    case SL_IR_E_FORMAT: return "This WAV's format isn't supported";
    case SL_IR_E_CHANNELS: return "It needs one, two or four channels";
    case SL_IR_E_EMPTY: return "This file is silent";
    default: return "Not enough memory for this file";
    }
}
/* a file's name without its .wav */
static void ir_title(char *b, size_t n, const char *file)
{
    size_t len = strlen(file);
    if (len > 4 && !strcasecmp(file + len - 4, ".wav")) len -= 4;
    snprintf(b, n, "%.*s", (int)len, file);
}
static const char *ir_row_text(void)
{
    static char b[64];
    if (!global_settings.sloppy_ir_file[0]) return "Choose a file";
    ir_title(b, sizeof b, (const char *)global_settings.sloppy_ir_file);
    return b;
}
/* the settings, put to work: the file read and run, or the stage off. why: the reason a file was not taken */
static bool ir_apply(int *why)
{
    char path[MAX_PATH];
    if (why) *why = SL_IR_OK;
    if (!global_settings.sloppy_ir_on || !global_settings.sloppy_ir_file[0]) return sl_ir_use(NULL, NULL);
    snprintf(path, sizeof path, IR_DIR "/%s", (const char *)global_settings.sloppy_ir_file);
    return sl_ir_use(path, why);
}
static void snd_cf_show(void)
{
    bool on = global_settings.crossfeed != CROSSFEED_TYPE_NONE || global_settings.sloppy_ir_on;
    if (snd_cf_kind_row)
    {
        lv_obj_update_flag(snd_cf_kind_row, LV_OBJ_FLAG_HIDDEN, !on);
        opt_chips_mark(snd_cf_kind_row, snd_cf_kind - 1);
    }
    for (int i = 0; i < (int)ARRAYLEN(snd_cf_rows); i++)
        if (snd_cf_rows[i]) lv_obj_update_flag(snd_cf_rows[i], LV_OBJ_FLAG_HIDDEN, global_settings.crossfeed != CROSSFEED_TYPE_CUSTOM);
    if (snd_ir_row) lv_obj_update_flag(snd_ir_row, LV_OBJ_FLAG_HIDDEN, !global_settings.sloppy_ir_on);
}
static void snd_cf_rows_deleted(lv_event_t *e) { (void)e; snd_cf_kind_row = snd_ir_row = NULL; memset(snd_cf_rows, 0, sizeof snd_cf_rows); }
static void snd_crossfeed(int on)
{
    bool file = on && snd_cf_kind == SND_CF_FILE;
    global_settings.crossfeed = on && !file ? snd_cf_kind : CROSSFEED_TYPE_NONE;
    dsp_set_crossfeed_type(global_settings.crossfeed);
    global_settings.sloppy_ir_on = file;
    int why;
    if (!ir_apply(&why)) toast_warn(ir_why_words(why));   /* the file went from the card, or went bad: said, and nothing runs */
    snd_cf_show();
}
static void snd_cf_kind_pick(int i)
{
    snd_cf_kind = i == 2 ? SND_CF_FILE : i ? CROSSFEED_TYPE_CUSTOM : CROSSFEED_TYPE_MEIER;
    snd_crossfeed(1);
}
/* The WAV files in the card's folder, one a row; a tap reads it, and it is the one in use from then on */
#define IR_FILES_MAX 64
static char (*ir_names)[64];
static void ir_names_deleted(lv_event_t *e) { (void)e; free(ir_names); ir_names = NULL; }
static int ir_name_cmp(const void *a, const void *b) { return strcasecmp(a, b); }
static void ir_pick_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e), why;
    char path[MAX_PATH];
    if (!ir_names) return;
    snprintf(path, sizeof path, IR_DIR "/%s", ir_names[k]);
    if (!sl_ir_use(path, &why))
    {
        toast_warn(ir_why_words(why));
        ir_apply(NULL);                  /* the one in use before goes on */
        return;
    }
    strlcpy((char *)global_settings.sloppy_ir_file, ir_names[k], sizeof global_settings.sloppy_ir_file);
    if (settings_save() != 0) toast_warn("Could not save settings");
    if (snd_ir_row) lv_label_set_text(lv_obj_get_child(snd_ir_row, 1), sl_tr(ir_row_text()));
    page_pop();
}
static void ir_files_page(void)
{
    lv_obj_t *p, *body = page_new("Impulse responses", &p);
    free(ir_names);
    ir_names = calloc(IR_FILES_MAX, sizeof *ir_names);
    lv_obj_add_event_cb(p, ir_names_deleted, LV_EVENT_DELETE, NULL);
    int n = 0;
    DIR *d = ir_names ? opendir(IR_DIR) : NULL;
    struct dirent *ent;
    while (d && n < IR_FILES_MAX && (ent = readdir(d)) != NULL)
    {
        if (ent->d_name[0] == '.' || !sl_suffix(ent->d_name, ".wav") || strlen(ent->d_name) >= sizeof ir_names[0]) continue;
        strlcpy(ir_names[n++], ent->d_name, sizeof ir_names[0]);
    }
    if (d) closedir(d);
    if (n) qsort(ir_names, n, sizeof ir_names[0], ir_name_cmp);
    if (sl_ir_active())
    {
        int ch = 0;
        sl_ir_stats(NULL, &ch, NULL, NULL);
        lv_obj_t *g = set_group(body, "IN USE");
        lv_obj_t *r = set_action_sub(g, LV_SYMBOL_AUDIO, 0x1fb39a, ir_row_text(),
                                     ch == 4 ? "Each speaker to each ear" : ch == 2 ? "Left and right, each its own" : "The same for both sides", NULL, NULL);
        if (!sl_zune()) lv_obj_add_flag(lv_obj_get_child(r, 3), LV_OBJ_FLAG_HIDDEN);   /* it leads nowhere: no chevron (name, line, icon, chevron) */
    }
    if (n)
    {
        lv_obj_t *g = set_group(body, "On the card");
        for (int k = 0; k < n; k++)
        {
            char name[64];
            ir_title(name, sizeof name, ir_names[k]);
            set_action(g, LV_SYMBOL_AUDIO, 0x4f7fe0, name, NULL, ir_pick_cb, (void *)(intptr_t)k);
        }
    }
    else
        sl_empty(body, IC_HEADPHONES, 96, "No impulse responses yet",
                 "Copy WAV files into a folder named Impulse responses on the card, then come back. One, two or four channels.", 40);
    page_push(p);
}
static void ir_open_cb(lv_event_t *e) { (void)e; ir_files_page(); }
static void snd_cf_cross_apply(void)
{
    dsp_set_crossfeed_cross_params((int)global_settings.crossfeed_cross_gain, (int)global_settings.crossfeed_hf_attenuation,
                                   (int)global_settings.crossfeed_hf_cutoff);
}
static void snd_cf_direct(int v) { global_settings.crossfeed_direct_gain = v * 5; dsp_set_crossfeed_direct_gain(v * 5); }
static void snd_cf_cross(int v) { global_settings.crossfeed_cross_gain = v * 5; snd_cf_cross_apply(); }
static void snd_cf_hf(int v) { global_settings.crossfeed_hf_attenuation = v * 5; snd_cf_cross_apply(); }
static void snd_cf_cut(int v) { global_settings.crossfeed_hf_cutoff = v * 100; snd_cf_cross_apply(); }
static const struct opt_slider snd_cf_direct_o = { snd_cf_direct, fmt_half_db, true, -3 },
                               snd_cf_cross_o = { snd_cf_cross, fmt_half_db, true, -12 },
                               snd_cf_hf_o = { snd_cf_hf, fmt_half_db, true, -32 },
                               snd_cf_cut_o = { snd_cf_cut, fmt_cf_hz, true, 7 };

/* Each output (jack, USB DAC, Bluetooth headphones by address) keeps its own EQ,
 * profile, crossfeed and impulse response in sound-by-output.txt; a new one keeps
 * the sound on now. The file's first line names the output the live settings are for. */
#define SND_OUT_FILE ROCKBOX_DIR "/gabagool/sound-by-output.txt"
#define SND_OUT_MAX 12
#define SND_OUT_NUMS (8 + EQ_NUM_BANDS * 4)
struct snd_out
{
    char key[18];                           /* "jack", "usb", "usb-05ac:110a" (its USB ids) or a Bluetooth address */
    char profile[64], ir[64];
    int n[SND_OUT_NUMS];
};
static struct snd_out snd_outs[SND_OUT_MAX];
static int snd_n_outs;
static char snd_out_live[18];               /* the output the settings in use are for */
static bool snd_out_read;
static void snd_out_capture(struct snd_out *o, const char *key)
{
    eq_profile_load();
    strlcpy(o->key, key, sizeof o->key);
    strlcpy(o->profile, eq_profile, sizeof o->profile);
    strlcpy(o->ir, (const char *)global_settings.sloppy_ir_file, sizeof o->ir);
    int *n = o->n;
    *n++ = global_settings.eq_enabled;
    *n++ = global_settings.eq_precut;
    *n++ = global_settings.crossfeed;
    *n++ = global_settings.crossfeed_direct_gain;
    *n++ = global_settings.crossfeed_cross_gain;
    *n++ = global_settings.crossfeed_hf_attenuation;
    *n++ = global_settings.crossfeed_hf_cutoff;
    *n++ = global_settings.sloppy_ir_on;
    for (int i = 0; i < EQ_NUM_BANDS; i++)
    {
        const struct eq_band_setting *b = &global_settings.eq_band_settings[i];
        *n++ = b->cutoff; *n++ = b->q; *n++ = b->gain; *n++ = b->type;
    }
}
static void snd_out_put(const struct snd_out *o)
{
    const int *n = o->n;
    global_settings.eq_enabled = *n++ != 0;
    global_settings.eq_precut = *n++;
    global_settings.crossfeed = *n++;
    global_settings.crossfeed_direct_gain = *n++;
    global_settings.crossfeed_cross_gain = *n++;
    global_settings.crossfeed_hf_attenuation = *n++;
    global_settings.crossfeed_hf_cutoff = *n++;
    global_settings.sloppy_ir_on = *n++;
    for (int i = 0; i < EQ_NUM_BANDS; i++)
    {
        struct eq_band_setting *b = &global_settings.eq_band_settings[i];
        b->cutoff = *n++; b->q = *n++; b->gain = *n++; b->type = *n++;
    }
    strlcpy((char *)global_settings.sloppy_ir_file, o->ir, sizeof global_settings.sloppy_ir_file);
    eq_profile_save(o->profile);
    eq_apply_all();
    dsp_set_crossfeed_type(global_settings.crossfeed);
    dsp_set_crossfeed_direct_gain(global_settings.crossfeed_direct_gain);
    snd_cf_cross_apply();
    ir_apply(NULL);                         /* a file gone from the card: nothing runs, as at start */
    if (eq_page_obj)                        /* the Equalizer open: it shows the sound that came on */
    {
        if (eq_sw) lv_obj_set_state(eq_sw, LV_STATE_CHECKED, global_settings.eq_enabled);
        eq_refresh();
    }
    settings_save();
}
static bool snd_out_same(const struct snd_out *a, const struct snd_out *b)
{
    return !memcmp(a->n, b->n, sizeof a->n) && !strcmp(a->profile, b->profile) && !strcmp(a->ir, b->ir);
}
static void snd_out_load(void)
{
    static char b[SND_OUT_MAX * 480];
    snd_out_read = true;
    snd_n_outs = 0;
    snd_out_live[0] = '\0';
    int fd = open(SND_OUT_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got <= 0) return;
    b[got] = '\0';
    char *line = b, *next;
    next = line + strcspn(line, "\n");
    if (*next) *next++ = '\0';
    strlcpy(snd_out_live, line, sizeof snd_out_live);
    for (line = next; *line && snd_n_outs < SND_OUT_MAX; line = next)
    {
        next = line + strcspn(line, "\n");
        if (*next) *next++ = '\0';
        /* key, profile, impulse response, then the numbers, tab apart */
        char *f[4];
        int k = 0;
        for (char *s = line; k < 4; k++)
        {
            f[k] = s;
            if (k == 3) break;
            s = strchr(s, '\t');
            if (!s) break;
            *s++ = '\0';
        }
        if (k < 3 || !f[0][0]) continue;
        struct snd_out *o = &snd_outs[snd_n_outs];
        strlcpy(o->key, f[0], sizeof o->key);
        strlcpy(o->profile, f[1], sizeof o->profile);
        strlcpy(o->ir, f[2], sizeof o->ir);
        char *q = f[3];
        int i = 0;
        for (; i < SND_OUT_NUMS; i++)
        {
            char *end;
            long v = strtol(q, &end, 10);
            if (end == q) break;
            o->n[i] = (int)v;
            q = end;
        }
        if (i == SND_OUT_NUMS) snd_n_outs++;
    }
}
static void snd_out_write(void)
{
    static char b[SND_OUT_MAX * 480];
    int len = snprintf(b, sizeof b, "%s\n", snd_out_live);
    for (int k = 0; k < snd_n_outs && len < (int)sizeof b; k++)
    {
        const struct snd_out *o = &snd_outs[k];
        len += snprintf(b + len, sizeof b - len, "%s\t%s\t%s\t", o->key, o->profile, o->ir);
        for (int i = 0; i < SND_OUT_NUMS && len < (int)sizeof b; i++)
            len += snprintf(b + len, sizeof b - len, "%d%s", o->n[i], i + 1 < SND_OUT_NUMS ? " " : "\n");
    }
    if (len >= (int)sizeof b) { sl_log("sound by output: too long, not saved"); return; }
    if (!sl_atomic_write(SND_OUT_FILE, b, (size_t)len)) sl_log("sound by output: not saved");
}
static struct snd_out *snd_out_find(const char *key)
{
    for (int k = 0; k < snd_n_outs; k++) if (!strcmp(snd_outs[k].key, key)) return &snd_outs[k];
    return NULL;
}
/* the sound in use, kept for its output: the oldest other output gives way */
static void snd_out_keep(const char *key)
{
    struct snd_out *o = snd_out_find(key);
    if (!o)
    {
        if (snd_n_outs == SND_OUT_MAX)
        {
            memmove(&snd_outs[0], &snd_outs[1], (SND_OUT_MAX - 1) * sizeof snd_outs[0]);
            snd_n_outs--;
        }
        o = &snd_outs[snd_n_outs++];
    }
    else if (o != &snd_outs[snd_n_outs - 1])   /* the last used goes last, the oldest first */
    {
        struct snd_out t = *o;
        memmove(o, o + 1, (size_t)(&snd_outs[snd_n_outs - 1] - o) * sizeof *o);
        o = &snd_outs[snd_n_outs - 1];
        *o = t;
    }
    snd_out_capture(o, key);
}
/* From the Bluetooth watch (sl_bt_volume_follow), every pass: the output
 * now. A change keeps the sound for the one left and brings back the new
 * one's, if it has one of its own that differs. */
static void snd_out_follow(const char *key)
{
    if (!snd_out_read)
    {
        snd_out_load();
        if (!snd_out_live[0]) strlcpy(snd_out_live, key, sizeof snd_out_live);
    }
    if (!strcmp(snd_out_live, key)) return;
    if (!global_settings.sloppy_sound_by_output) { strlcpy(snd_out_live, key, sizeof snd_out_live); return; }
    snd_out_keep(snd_out_live);
    const struct snd_out *now = &snd_outs[snd_n_outs - 1], *want = snd_out_find(key);
    strlcpy(snd_out_live, key, sizeof snd_out_live);
    if (want && !snd_out_same(want, now))
    {
        struct snd_out w = *want;           /* snd_out_put saves settings; keep a copy apart from the table */
        snd_out_put(&w);
        sl_log("sound by output: %s's own EQ and crossfeed", !strcmp(key, "jack") ? "the jack" : !strcmp(key, "usb") ? "the USB DAC" : "a pair of headphones");
        if (!global_settings.sloppy_untouched)   /* held back: nothing to hear yet */
            toast(!strcmp(key, "jack") ? "Your sound for the jack" : !strcmp(key, "usb") ? "Your sound for the USB DAC"
                                                                                           : "Your sound for these headphones");
    }
    snd_out_write();
}
static void snd_by_output(int on)
{
    global_settings.sloppy_sound_by_output = on;
    if (on && snd_out_read) { snd_out_keep(snd_out_live); snd_out_write(); }   /* from now, the sound on is this output's */
}

static void rg_type(int i)
{
    static const int types[] = { REPLAYGAIN_OFF, REPLAYGAIN_TRACK, REPLAYGAIN_ALBUM, REPLAYGAIN_SHUFFLE };
    global_settings.replaygain_settings.type = types[i];
    replaygain_update();
}
static int rg_choice(void)
{
    switch (global_settings.replaygain_settings.type)
    {
        case REPLAYGAIN_TRACK: return 1;
        case REPLAYGAIN_ALBUM: return 2;
        case REPLAYGAIN_SHUFFLE: return 3;
        default: return 0;
    }
}
static void rg_noclip(int on) { global_settings.replaygain_settings.noclip = on; replaygain_update(); }
static void rg_preamp(int v) { global_settings.replaygain_settings.preamp = v * 10; replaygain_update(); }
static const struct opt_slider rg_preamp_o = { rg_preamp, fmt_db, true, 0 };

/* playback speed, kept at the same pitch */
static const int speed_steps[] = { 75, 100, 125, 150, 200 };
static int speed_pct(void)
{
    return (int)((dsp_get_timestretch() + PITCH_SPEED_PRECISION / 2) / PITCH_SPEED_PRECISION);
}
static void speed_set(int pct)
{
    if (!global_settings.timestretch_enabled)
    {
        global_settings.timestretch_enabled = true;
        dsp_timestretch_enable(true);
    }
    if (!global_settings.sloppy_untouched)   /* held at 1x: kept for when it ends */
        dsp_set_timestretch((int32_t)pct * PITCH_SPEED_PRECISION);
    global_status.resume_speed = (int32_t)pct * PITCH_SPEED_PRECISION;   /* settings_startup restores it */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    status_save(false);
#else
    status_save(true);
#endif
}
static void speed_next(void)
{
    int now = speed_pct(), i = 0;
    while (i < (int)ARRAYLEN(speed_steps) && speed_steps[i] <= now) i++;
    speed_set(speed_steps[i % ARRAYLEN(speed_steps)]);
}
static void speed_chip(int i) { speed_set(speed_steps[i]); }
/* the speed chosen, also while Untouched plays at 1x */
static int speed_kept_pct(void)
{
    if (!global_settings.sloppy_untouched) return speed_pct();
    return (int)((global_status.resume_speed + PITCH_SPEED_PRECISION / 2) / PITCH_SPEED_PRECISION);
}

/* volume: the limit and a fixed level at power-on, as a share of the range */
static int vol_from_pct(int p) { return volume_from_pct(p); }
/* The Volume card sets one output at a time: the one playing when it
 * opens, or the other when its chip is picked. */
static int vol_edit_out;                 /* SL_OUT_JACK, SL_OUT_BT ... */
static lv_obj_t *vol_limit_row, *vol_step_row;
static void vol_limit(int p)
{
    if (vol_edit_out == SL_OUT_USBC) global_settings.sloppy_usbc_limit = p;
    else if (vol_edit_out == SL_OUT_DAC) global_settings.sloppy_dac_limit = p;
    else if (vol_edit_out == SL_OUT_BT) global_settings.sloppy_bt_limit = p;
    else global_settings.sloppy_jack_limit = p;
    sl_out_limit_apply();                /* only the output in use changes what plays */
    setvol();
    statusbar_update();
}
static const struct opt_slider vol_limit_o = { vol_limit, fmt_pct };
static void vol_boot(int p) { global_settings.sloppy_boot_volume = p; }
/* each step is half a decibel; the classic perceptual mode counts its own steps */
static void vol_step(int p)
{
    if (vol_edit_out == SL_OUT_USBC) global_settings.sloppy_usbc_step = p;
    else if (vol_edit_out == SL_OUT_DAC) global_settings.sloppy_dac_step = p;
    else if (vol_edit_out == SL_OUT_BT) global_settings.sloppy_bt_step = p;
    else global_settings.sloppy_volume_step = p;
}
static void fmt_vol_step(char *b, int n, int v)
{
#ifdef HAVE_PERCEPTUAL_VOLUME
    if (global_settings.volume_adjust_mode == VOLUME_ADJUST_PERCEPTUAL)
    {
        sl_count(b, n, v, "%s step", "%s steps");
        return;
    }
#endif
    /* the scale's own unit: tenths of a dB on the R1, whole dB elsewhere */
    int x = v * sound_steps(SOUND_VOLUME), unit = sound_numdecimals(SOUND_VOLUME) ? 10 : 1;
    if (x % unit) snprintf(b, n, "%d.%d dB", x / unit, x % unit);
    else snprintf(b, n, "%d dB", x / unit);
}
static const struct opt_slider vol_step_o = { vol_step, fmt_vol_step };
static const struct opt_slider vol_boot_o = { vol_boot, fmt_pct };
static lv_obj_t *vol_boot_row;
static void vol_boot_fixed(int on)
{
    global_settings.sloppy_boot_volume = on ? volume_pct() : -1;
    if (vol_boot_row)
    {
        lv_obj_update_flag(vol_boot_row, LV_OBJ_FLAG_HIDDEN, !on);
        if (on)
        {
            char b[24];
            fmt_pct(b, sizeof b, volume_pct());
            lv_label_set_text(lv_obj_get_child(vol_boot_row, 1), b);
            lv_slider_set_value(lv_obj_get_child(vol_boot_row, 2), volume_pct(), LV_ANIM_OFF);
        }
    }
}
static void vol_boot_row_deleted(lv_event_t *e) { (void)e; vol_boot_row = NULL; }
static void vol_rows_deleted(lv_event_t *e) { (void)e; vol_limit_row = vol_step_row = NULL; }
static int vol_edit_step(void) { return sl_out_step(vol_edit_out); }
static void lo_held_show(void);
/* the sliders show the chosen output's own values */
static void vol_edit_pick(int i)
{
    vol_edit_out = i;
    char b[24];
    lv_obj_t *rows[2] = { vol_limit_row, vol_step_row };
    int vals[2] = { sl_out_limit_pct(vol_edit_out), vol_edit_step() };
    for (int k = 0; k < 2; k++)
    {
        if (!rows[k]) continue;
        if (k) fmt_vol_step(b, sizeof b, vals[k]); else fmt_pct(b, sizeof b, vals[k]);
        lv_label_set_text(lv_obj_get_child(rows[k], 1), b);
        lv_slider_set_value(lv_obj_get_child(rows[k], 2), vals[k], LV_ANIM_OFF);
    }
    lo_held_show();                      /* Line out holds the jack's, not the others' */
}

/* output level on the R1's own headphone jack */
#ifndef FIIO_M6_LINUX
static void out_gain(int i) { global_settings.sloppy_gain = i; setvol(); }
static void out_digital_max(int on) { global_settings.sloppy_digital_max = on; setvol(); }
static void out_usbc(int on) { global_settings.sloppy_usbc_out = on; }
#endif
static void out_dsd_gain(int on) { global_settings.sloppy_dsd_gain = on; }
static void out_dither(int on) { global_settings.dithering_enabled = on; dsp_dither_enable(on); }

/* Rows Line out holds, while Volume and outputs is open */
static lv_obj_t *lo_sw, *lo_held[5], *ut_line;
static void lo_held_deleted(lv_event_t *e)
{
    (void)e;
    lo_sw = NULL;
    memset(lo_held, 0, sizeof lo_held);
}
static void ut_line_deleted(lv_event_t *e) { (void)e; ut_line = NULL; }
/* Line out: the jack at full level (setvol, and the DAC at 0 dB in hibylinux_codec.c),
 * the volume fixed. It asks first, since headphones would be very loud, and
 * keeps the jack's level for when it ends. */
static void lo_held_show(void)
{
    bool on = global_settings.sloppy_line_out;
    set_held(lo_held[0], on && vol_edit_out == SL_OUT_JACK);   /* the jack's maximum and step */
    set_held(lo_held[1], on && vol_edit_out == SL_OUT_JACK);
    for (int i = 2; i < (int)ARRAYLEN(lo_held); i++) set_held(lo_held[i], on);   /* power-on, gain, digital maximum */
}
/* Line out ends: the jack's kept level back. Also at power-on and before
 * Reset all settings, so the jack never starts at full level unasked
 * (headphones may be in it by then). The caller sets the volume. */
static void line_out_end(void)
{
    int v = global_status.sloppy_line_out_volume;
    if (!sl_volume_valid(v)) v = volume_from_pct(SL_BT_FIRST_VOLUME_PCT);   /* none kept: half, never full */
    global_settings.sloppy_line_out = 0;
    if (global_status.sloppy_volume_on_bt == SL_OUT_JACK) global_status.volume = v;
    else global_status.sloppy_jack_volume = v;
    global_status.sloppy_line_out_volume = 1;
}
static void line_out_set(bool on)
{
    bool jack = global_status.sloppy_volume_on_bt == SL_OUT_JACK;
    if (on == (global_settings.sloppy_line_out != 0)) return;
    if (on)
    {
        global_status.sloppy_line_out_volume = jack ? global_status.volume : global_status.sloppy_jack_volume;
        global_settings.sloppy_line_out = 1;
    }
    else line_out_end();
    remote_apply();                          /* no wired remote on Line out */
    setvol();
    statusbar_update();
    if (settings_save() != 0) toast_warn("Could not save settings");
    if (lo_sw) lv_obj_set_state(lo_sw, LV_STATE_CHECKED, on);
    lo_held_show();
}
static void line_out_keep_cb(lv_event_t *e) { (void)e; page_pop(); }
static void line_out_go_cb(lv_event_t *e) { (void)e; line_out_set(true); page_pop(); }
static void out_line_out(int on)
{
    if (!on) { line_out_set(false); return; }
    if (lo_sw) lv_obj_remove_state(lo_sw, LV_STATE_CHECKED);   /* on only after the yes */
    lv_obj_t *p, *body = page_new("Line out?", &p);
    set_confirm(body, "Line out",
                "The jack plays at full level and the volume buttons stop working until you turn this off. "
                "Headphones would be very loud.",
                "Keep it off", "Your volume stays as it is", line_out_keep_cb,
                "Turn on line out", "For an amplifier or speakers", line_out_go_cb, false);
    page_push(p);
}

/* Untouched holds back the DSP's stages and dither (dsp_set_untouched), the crossfade
 * (pcmbuf.c), bass and treble (tone_shelves_apply) and the speed. No setting
 * changes, so each comes back as it was. A book or a podcast keeps its own speed. */
static void ut_held_show(void)
{
    if (ut_line) lv_obj_update_flag(lv_obj_get_parent(ut_line), LV_OBJ_FLAG_HIDDEN, !global_settings.sloppy_untouched);
}
static void sl_untouched_apply(void)
{
    bool on = global_settings.sloppy_untouched;
    dsp_set_untouched(on);
    tone_shelves_apply();
    if (global_settings.timestretch_enabled && !sl_book_now())
        dsp_set_timestretch(on || global_status.resume_speed <= 0 ? PITCH_SPEED_100 : global_status.resume_speed);
    ut_held_show();
}
static void snd_untouched(int on)
{
    global_settings.sloppy_untouched = on;
    sl_untouched_apply();
    sl_log("untouched %s", on ? "on" : "off");
}
/* a card or a row it holds back, on a page opened while it is on */
static void ut_hold(lv_obj_t *o) { if (o && global_settings.sloppy_untouched) set_held(o, true); }

/* The CS43131's own digital filter, set through the driver's "Digital
 * Filter" control. Only the responses the driver accepts are offered. */
#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
static int dac_filters(void)
{
#ifdef SIMULATOR
    return 5;
#elif defined(FIIO_M6_LINUX)
    return 0; /* M6 has no verified DAC filter control. */
#else
    return hiby_dac_filter_count();
#endif
}
static void dac_filter(int i) { global_settings.roll_off = i; sound_set(SOUND_FILTER_ROLL_OFF, i); }
#endif
/* NOS: the CS43131 without its oversampling filter, where the driver has
 * the control (HiBy's 2.0 driver; 1.6's has none, and then no switch).
 * On, the filter choice does nothing, so it hides, as width does in Mono. */
static lv_obj_t *dac_filter_row;
static void dac_filter_row_deleted(lv_event_t *e) { (void)e; dac_filter_row = NULL; }
static bool dac_has_nos(void)
{
#ifdef SIMULATOR
    return true;
#elif defined(FIIO_M6_LINUX)
    return false;
#else
    return hiby_dac_has_nos();
#endif
}
static void dac_nos(int on)
{
    global_settings.sloppy_dac_nos = on;
#if !defined(SIMULATOR) && !defined(FIIO_M6_LINUX)
    hiby_dac_set_nos(on);
#endif
    if (dac_filter_row) lv_obj_update_flag(dac_filter_row, LV_OBJ_FLAG_HIDDEN, on);
}

/* signal path */
/* What the music goes through, from the file to the jack, as it is now. */
static void fmt_khz(char *b, int n, unsigned long hz)
{
    if (hz % 1000) snprintf(b, n, "%lu.%lu kHz", hz / 1000, hz % 1000 / 100);
    else snprintf(b, n, "%lu kHz", hz / 1000);
}
/* The M6 exposes the jack only as a switch: state 0 is nothing plugged in.
 * This says what is known and never claims a route it cannot see. */
#ifdef FIIO_M6_LINUX
#include "fiio_m6/button-fiio-m6.h"
#endif
#ifdef FIIO_M6_LINUX
static void m6_output_text(char *b, size_t n)
{
    if (m6_headphones_inserted()) strlcpy(b, "Output: wired headphones, 16-bit into the M6 DAC.", n);
    else strlcpy(b, "Output: nothing plugged into the headphone jack.", n);
}
#endif
static void signal_path_text(char *b, int n)
{
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    if (!id3 || !id3->frequency)
    {
#ifdef FIIO_M6_LINUX
        strlcpy(b, "Nothing playing. Each song opens the M6 output at its own sample rate.", n);
#else
        strlcpy(b, "Nothing playing. Each song opens the DAC at its own sample rate, "
                   "from 44.1 up to 192 kHz, so nothing is converted on the way.", n);
#endif
        return;
    }
    char src[20], out[20];
    unsigned long rate = mixer_get_frequency();
    fmt_khz(src, sizeof src, id3->frequency);
    fmt_khz(out, sizeof out, rate);
    const char *codec = get_codec_string(id3->codectype);
    int len;
    /* each sentence in the language, its numbers and names put in after */
    const char *what = codec ? codec : sl_tr("Music");
    if (id3->codectype == AFMT_DSD)
        len = snprintf(b, n, sl_tr("DSD, converted to PCM at %s."), out);
    else if (id3->frequency == rate)
        len = snprintf(b, n, sl_tr("%s at %s. The DAC runs at %s too: no resampling."), what, src, out);
    else if (id3->frequency > rate && !sl_usbc_on())   /* there it is the DAC that takes no more */
        len = snprintf(b, n, sl_tr("%s at %s, resampled down to %s, the highest rate "
                                   "the player's audio path takes."), what, src, out);
    else
        len = snprintf(b, n, sl_tr("%s at %s, resampled to %s."), what, src, out);
    if (len < 0 || len >= n) return;
    b[len++] = '\n';
    b[len] = '\0';
    bool held = global_settings.sloppy_untouched;
    if (held && sl_bt_known && sl_bt_state.routed)
        strlcpy(b + len, sl_tr("Untouched, then re-encoded by Bluetooth."), n - len);
    else if (sl_bt_known && sl_bt_state.routed)
    {
        if (sl_bt_state.codec[0]) snprintf(b + len, n - len, sl_tr("Then over Bluetooth as %s."), sl_bt_state.codec);
        else strlcpy(b + len, sl_tr("Then over Bluetooth."), n - len);
    }
    else if (sl_usbc_on())
        snprintf(b + len, n - len, sl_tr("Then over USB-C to %s."), sl_usbc_name());
    else if (held && id3->codectype == AFMT_DSD)
        strlcpy(b + len, sl_tr("DSD is still converted to PCM."), n - len);
    else if (held && id3->frequency == rate)   /* resampled, the line above has said so */
        strlcpy(b + len, sl_tr("Untouched: a 16-bit file reaches the DAC bit for bit. 24-bit files are rounded "
                               "to 16 bits, the most the player's audio path takes."), n - len);
    else
#ifdef FIIO_M6_LINUX
        m6_output_text(b + len, n - len);
#else
        strlcpy(b + len, sl_tr("Then 16-bit into the CS43131, which sets the volume "
                               "itself and drives the headphone jack."), n - len);
#endif
}
static void signal_path_tick(lv_timer_t *t)
{
    char b[512];
    signal_path_text(b, sizeof b);
    label_if_changed(lv_timer_get_user_data(t), b);
}
static void signal_path_deleted(lv_event_t *e) { lv_timer_delete(lv_event_get_user_data(e)); }
static void signal_path_page(void)
{
    lv_obj_t *p, *body = page_new("Signal path", &p);
    lv_obj_t *c = set_group(body, NULL);
    char b[512];
    signal_path_text(b, sizeof b);
    lv_obj_t *l = set_text(c, b, C_TEXT);
    /* only while the page is open, and once a second: songs change rarely */
    lv_timer_t *t = lv_timer_create(signal_path_tick, 1000, l);
    lv_obj_add_event_cb(l, signal_path_deleted, LV_EVENT_DELETE, t);
    page_push(p);
}

static void tone_snd_row_deleted(lv_event_t *e) { (void)e; tone_snd_row = NULL; }
/* Settings > Sound: what shapes it, where it goes, then Untouched, which holds the shaping back */
static void sound_page(void)
{
    lv_obj_t *p, *body = page_new("Sound", &p);
    set_hub(body, set_sound_sections, ARRAYLEN(set_sound_sections), set_sound_entries, ARRAYLEN(set_sound_entries));
    lv_obj_t *c = set_group(body, "More");
    set_switch(c, "Untouched", "Plays the file exactly as it is: nothing in the player changes the sound. "
                               "Volume and balance stay; the DAC sets them itself.", global_settings.sloppy_untouched, snd_untouched);
    ut_line = set_text(c, "Held back: EQ, Tone tuning, bass and treble, ReplayGain, speed, mono, swap, stereo width, "
                          "crossfeed, impulse response, dither and crossfade. Each comes back as it was when you turn this off.", C_SUB);
    lv_obj_add_event_cb(ut_line, ut_line_deleted, LV_EVENT_DELETE, NULL);
    ut_held_show();
    set_link_sub(c, LV_SYMBOL_LIST, 0x2f9e8f, "Signal path", "What happens to the sound right now", NULL, card_row_cb, (void *)(intptr_t)0x2003c);
    set_link_sub(c, LV_SYMBOL_BELL, 0x8b6fd6, "Interface sounds", "Taps, effects and games", set_v_sounds(), card_row_cb, (void *)(intptr_t)0x2000a);
    page_push(p);
}
#define UT_KEPT "What you set here is kept and comes back when you turn it off"
static void tone_controls_page(void)
{
    lv_obj_t *p, *body = page_new("Tone", &p);
    untouched_note(body, UT_KEPT);
    lv_obj_t *c = opt_card(body, NULL, NULL);
    tone_snd_row = set_row(c, LV_SYMBOL_AUDIO, 0xf0602f, "Tone tuning", tone_row_text(), 0x2001f);
    lv_obj_add_event_cb(tone_snd_row, tone_snd_row_deleted, LV_EVENT_DELETE, NULL);
    ut_hold(tone_snd_row);
#ifdef AUDIOHW_HAVE_BASS
    ut_hold(opt_slider(c, "Bass", sound_min(SOUND_BASS), sound_max(SOUND_BASS), global_settings.bass, &snd_bass_o));
#endif
#ifdef AUDIOHW_HAVE_TREBLE
    ut_hold(opt_slider(c, "Treble", sound_min(SOUND_TREBLE), sound_max(SOUND_TREBLE), global_settings.treble, &snd_treble_o));
#endif
    opt_slider(c, "Balance", sound_min(SOUND_BALANCE), sound_max(SOUND_BALANCE), global_settings.balance, &snd_balance_o);
    page_push(p);
}
static void rg_page(void)
{
    lv_obj_t *p, *body = page_new("ReplayGain", &p);
    lv_obj_t *held = untouched_note(body, UT_KEPT);
    lv_obj_t *c = opt_card(body, "Songs at the same loudness", NULL);
    opt_label(c, "Even out by");
    opt_chips(c, rg_names, 4, rg_choice(), rg_type);
    opt_slider(c, "Preamp", -12, 12, global_settings.replaygain_settings.preamp / 10, &rg_preamp_o);
    opt_switch(c, "Prevent clipping", global_settings.replaygain_settings.noclip, rg_noclip);
    opt_note(body, "Smart evens out by album when one plays in order, and by song when shuffled.");
    untouched_hold_below(body, held);
    page_push(p);
}
static void stereo_page(void)
{
    lv_obj_t *p, *body = page_new("Stereo and crossfeed", &p);
    lv_obj_t *held = untouched_note(body, UT_KEPT);
    lv_obj_t *c = opt_card(body, "Stereo", NULL);
    snd_width_row = opt_slider(c, "Stereo width", sound_min(SOUND_STEREO_WIDTH), sound_max(SOUND_STEREO_WIDTH),
                               global_settings.stereo_width, &snd_width_o);
    lv_obj_add_event_cb(snd_width_row, snd_width_row_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_update_flag(snd_width_row, LV_OBJ_FLAG_HIDDEN, global_settings.channel_config == SOUND_CHAN_MONO);
    opt_switch(c, "Mono", global_settings.channel_config == SOUND_CHAN_MONO, snd_mono);
    opt_switch(c, "Swap left and right", global_settings.sloppy_swap_channels, snd_swap);
    c = opt_card(body, "On headphones", "Crossfeed blends the two sides a little, so headphones sound more like speakers.");
    opt_switch(c, "Crossfeed", global_settings.crossfeed != 0 || global_settings.sloppy_ir_on, snd_crossfeed);
    {
        static const char *const kinds[] = { "Standard", "Custom", "From a file" };
        if (global_settings.sloppy_ir_on) snd_cf_kind = SND_CF_FILE;
        else if (global_settings.crossfeed) snd_cf_kind = global_settings.crossfeed == CROSSFEED_TYPE_CUSTOM ? CROSSFEED_TYPE_CUSTOM : CROSSFEED_TYPE_MEIER;
        snd_cf_kind_row = opt_chips(c, kinds, 3, snd_cf_kind - 1, snd_cf_kind_pick);
        lv_obj_add_event_cb(snd_cf_kind_row, snd_cf_rows_deleted, LV_EVENT_DELETE, NULL);
        snd_cf_rows[0] = opt_slider(c, "Direct sound", -12, 0, (int)global_settings.crossfeed_direct_gain / 5, &snd_cf_direct_o);
        snd_cf_rows[1] = opt_slider(c, "Crossfeed level", -24, -6, (int)global_settings.crossfeed_cross_gain / 5, &snd_cf_cross_o);
        snd_cf_rows[2] = opt_slider(c, "Treble cut", -48, -12, (int)global_settings.crossfeed_hf_attenuation / 5, &snd_cf_hf_o);
        snd_cf_rows[3] = opt_slider(c, "Treble cut from", 5, 20, (int)global_settings.crossfeed_hf_cutoff / 100, &snd_cf_cut_o);
        snd_ir_row = set_action_sub(c, NULL, 0, "Response", ir_row_text(), ir_open_cb, NULL);
        snd_cf_show();
    }
    untouched_hold_below(body, held);
    page_push(p);
}
static void outputs_page(void)
{
    lv_obj_t *p, *body = page_new("Volume and outputs", &p);
    lv_obj_add_event_cb(p, lo_held_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_t *c;
    c = opt_card(body, "Volume", NULL);
#ifdef FIIO_M6_LINUX
    vol_edit_out = SL_OUT_JACK;
#else
    vol_edit_out = global_status.sloppy_volume_on_bt;
#ifdef HAVE_HOST_USB_AUDIO
    static const char *const out_names[] = { "Headphone jack", "Bluetooth", "USB DAC", "USB-C" };
#else
    static const char *const out_names[] = { "Headphone jack", "Bluetooth" };
#endif
    if (vol_edit_out < 0 || vol_edit_out >= (int)ARRAYLEN(out_names)) vol_edit_out = SL_OUT_JACK;
    opt_chips(c, out_names, ARRAYLEN(out_names), vol_edit_out, vol_edit_pick);
#endif
    vol_limit_row = opt_slider(c, "Maximum volume", 10, 100, sl_out_limit_pct(vol_edit_out), &vol_limit_o);
    vol_step_row = opt_slider(c, "Volume button step", 1, 10, vol_edit_step(), &vol_step_o);
    lv_obj_add_event_cb(vol_limit_row, vol_rows_deleted, LV_EVENT_DELETE, NULL);
#ifdef FIIO_M6_LINUX
    opt_note(body, "M6 headphone jack; the boot audio route owns the DAC and Rockbox adjusts PCM volume.");
#elif defined(HAVE_HOST_USB_AUDIO)
    opt_note(body, "Each output keeps its own level, maximum and button step, and the player changes over as Bluetooth headphones come and go. As a USB DAC it starts at least 30 dB below full scale.");
#else
    opt_note(body, "Each output keeps its own maximum and button step, and the player changes over as Bluetooth headphones come and go.");
#endif
    lo_held[0] = vol_limit_row;
    lo_held[1] = vol_step_row;
    c = lo_held[2] = opt_card(body, "When it turns on", NULL);
    bool fixed = global_settings.sloppy_boot_volume >= 0;
    opt_switch(c, "Fixed power-on volume", fixed, vol_boot_fixed);
    vol_boot_row = opt_slider(c, "Power-on volume", 0, 100, fixed ? global_settings.sloppy_boot_volume : volume_pct(), &vol_boot_o);
    lv_obj_add_event_cb(vol_boot_row, vol_boot_row_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_update_flag(vol_boot_row, LV_OBJ_FLAG_HIDDEN, !fixed);

#ifndef FIIO_M6_LINUX
    c = opt_card(body, "Headphone jack", NULL);
    static const char *const gain_names[] = { "Low gain", "High gain" };
    lo_held[3] = opt_chips(c, gain_names, 2, global_settings.sloppy_gain ? 1 : 0, out_gain);
    lo_sw = set_switch(c, "Line out", "Full level on the headphone jack, for an amplifier or powered speakers. "
                                      "The volume stays fixed while it's on.", global_settings.sloppy_line_out, out_line_out);
    lo_held[4] = lv_obj_get_parent(opt_switch(c, "Maximum digital volume", global_settings.sloppy_digital_max, out_digital_max));
#ifdef HAVE_HOST_USB_AUDIO
    set_switch(opt_card(body, "USB-C", NULL), "Sound through USB-C", "Earphones, adapters and DACs play when you plug them in",
               global_settings.sloppy_usbc_out, out_usbc);
#endif
    lo_held_show();
#endif
    page_push(p);
}
/* NOS and the DAC's filter (each when the driver has it), dither and DSD's level */
static void dac_page(void)
{
#ifdef FIIO_M6_LINUX
    lv_obj_t *p, *body = page_new("Audio processing", &p);
#else
    lv_obj_t *p, *body = page_new("DAC", &p);
#endif
    lv_obj_t *c = opt_card(body, NULL, NULL);
    bool nos = dac_has_nos();
    if (nos) set_switch(c, "NOS", "Turns off the DAC's oversampling filter", global_settings.sloppy_dac_nos, dac_nos);
#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
    int filters = dac_filters();
    if (filters > 1)
    {
        static const char *const filter_names[] = { "Sharp", "Slow", "Short sharp", "Short slow", "Super slow" };
        int on = global_settings.roll_off;
        dac_filter_row = opt_chips(c, filter_names, filters, on >= 0 && on < filters ? on : 0, dac_filter);
        lv_obj_add_event_cb(dac_filter_row, dac_filter_row_deleted, LV_EVENT_DELETE, NULL);
        lv_obj_update_flag(dac_filter_row, LV_OBJ_FLAG_HIDDEN, nos && global_settings.sloppy_dac_nos);
    }
#endif
    ut_hold(lv_obj_get_parent(opt_switch(c, "Dither to 16-bit", global_settings.dithering_enabled, out_dither)));
    opt_switch(c, "DSD gain compensation (+6 dB)", global_settings.sloppy_dsd_gain, out_dsd_gain);
    page_push(p);
}
/* Playback's own card, held back by Untouched as crossfade is */
static void speed_card(lv_obj_t *body)
{
    lv_obj_t *c = opt_card(body, "Playback speed", NULL);
    static const char *const speed_names[] = { "0.75x", "1x", "1.25x", "1.5x", "2x" };
    int sel = 1;
    for (int i = 0; i < (int)ARRAYLEN(speed_steps); i++)
        if (speed_steps[i] == speed_kept_pct()) sel = i;
    opt_chips(c, speed_names, ARRAYLEN(speed_steps), sel, speed_chip);
    ut_hold(c);
}

/* play order */
static void po_albums(int on) { global_settings.sloppy_album_through = on; }
static void po_folders(int on) { global_settings.next_folder = on ? FOLDER_ADVANCE_NEXT : FOLDER_ADVANCE_OFF; }
static void po_auto_np(int on) { global_settings.sloppy_auto_np = on; }

/* the second card of Settings > Playback */
static void play_order_card(lv_obj_t *body)
{
    lv_obj_t *c = opt_card(body, "What plays next", NULL);
    opt_switch(c, "Play through albums", global_settings.sloppy_album_through, po_albums);
    opt_switch(c, "Play through folders", global_settings.next_folder != FOLDER_ADVANCE_OFF, po_folders);
    opt_switch(c, "Open Now Playing when a song starts", global_settings.sloppy_auto_np, po_auto_np);
}

/* buttons */
static void btn_play_key(int i) { global_settings.sloppy_play_key = i; }
static void remote_apply(void);
static void btn_remote(int on) { global_settings.sloppy_remote_keys = on; remote_apply(); }
static void btn_next_hold(int i) { global_settings.sloppy_next_hold = i; }
static void btn_play_hold(int i) { global_settings.sloppy_play_hold = i; }
static void btn_play_double(int i) { global_settings.sloppy_play_double = i; }
static void btn_next_double(int i) { global_settings.sloppy_next_double = i; }
static void btn_book_next(int i) { global_settings.sloppy_book_next = i; }
static void btn_tap_wake(int on) { global_settings.sloppy_tap_wake = on; sl_power_tap_wake_apply(); }
static void btn_dark(int on)
{
    global_settings.sloppy_keys_dark = on;
#ifdef BUTTON_WAKE_SWALLOWS
    button_set_wake_swallows(!on);
#endif
}

/* Each key: a press, a second press and a hold, each a row of choices.
 * The chips' names say what happens. */
static void sl_flip_apply(bool on);
static void btn_flip(int on) { global_settings.sloppy_flip = on; sl_flip_apply(on); }
static void buttons_page(void)
{
    lv_obj_t *p, *body = page_new("Buttons and gestures", &p);
    lv_obj_t *c = opt_card(body, "Play key", NULL);
    static const char *const names[] = { "Play/pause", "Next song", "Previous song", "Now Playing" };
    opt_label(c, "Press");
    opt_chips(c, names, 4, global_settings.sloppy_play_key, btn_play_key);
    static const char *const play_twice[] = { "Nothing", "Next song", "Previous song", "Now Playing" };
    opt_label(c, "Press twice");
    opt_chips(c, play_twice, 4, global_settings.sloppy_play_double, btn_play_double);
    static const char *const play_hold[] = { "Nothing", "Seek back" };
    opt_label(c, "Hold");
    opt_chips(c, play_hold, 2, global_settings.sloppy_play_hold == 1, btn_play_hold);

    c = opt_card(body, "Next key", NULL);
    static const char *const book_names[] = { "30 s ahead", "30 s back" };
    opt_label(c, "Press, in a book");
    opt_chips(c, book_names, 2, global_settings.sloppy_book_next == 1, btn_book_next);
    static const char *const next_twice[] = { "Nothing", "Previous song", "Play/pause" };
    opt_label(c, "Press twice");
    opt_chips(c, next_twice, 3, global_settings.sloppy_next_double, btn_next_double);
    static const char *const hold_names[] = { "Nothing", "Previous song", "Seek ahead" };
    opt_label(c, "Hold");
    int hold = global_settings.sloppy_next_hold;
    opt_chips(c, hold_names, 3, hold >= 0 && hold < 3 ? hold : 0, btn_next_hold);
    opt_note(body, "Hold to seek: the longer you hold, the bigger each step. "
                   "A key with a press-twice choice waits a quarter of a second after a press for the second. "
                   "In a book, next and previous skip 30 seconds, on headsets too.");

    c = opt_card(body, "Remote controls", "A wired remote: press once to play or pause, twice for the next song, three times for the one before. Hold to seek.");
    opt_switch(c, "Headset and Bluetooth controls", global_settings.sloppy_remote_keys, btn_remote);

    c = opt_card(body, "Screen off", "Volume and track keys work while the screen is off or locked, without waking it. Press the power key to wake the screen.");
    opt_switch(c, "Keys work with the screen off", global_settings.sloppy_keys_dark, btn_dark);

    c = opt_card(body, "Swipes", NULL);
    set_switch(c, "Swipe left for Now Playing", "From any screen. Swipe right from the left edge to put it away.", global_settings.sloppy_np_side, np_side_set);
    /* off by default: a pull past the top only springs back */
    opt_switch(c, "Pull down to refresh", global_settings.sloppy_pull_refresh, home_pull_refresh);
    page_push(p);
}

/* Settings > Screen: how bright, when it turns off, what wakes it */
static void screen_page(void)
{
    lv_obj_t *p, *body = page_new("Screen", &p);
    lv_obj_t *g = set_group(body, NULL);
    lv_obj_t *r = set_slider_row(g, "Brightness", "", C_ACCENT_TXT);
    lv_obj_add_flag(lv_obj_get_child(r, 1), LV_OBJ_FLAG_HIDDEN);   /* the screen itself shows how bright */
    lv_obj_t *slider = lv_obj_get_child(r, 2);
    lv_slider_set_range(slider, MIN_BRIGHTNESS_SETTING - SL_NIGHT_STEPS, MAX_BRIGHTNESS_SETTING);
    lv_slider_set_value(slider, sl_bright_value(), LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, qp_display_bright_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider, qp_display_bright_cb, LV_EVENT_RELEASED, NULL);
    opt_steps_add(r);
    opt_note(body, "The last steps at the dark end go below the lowest backlight, for reading in bed.");
    screen_sleep_picks(body);
    g = set_group(body, "Waking and turning");
    set_action_sub(g, LV_SYMBOL_POWER, 0x3aa856, "Lock now", "Turn off the screen and lock", qp_lock_now_cb, NULL);
    opt_switch(g, "Double tap to wake", global_settings.sloppy_tap_wake, btn_tap_wake);
    set_switch(g, "Upside down", "Turns the screen round for the keys on the other side. The volume keys swap, so the upper one is still louder.",
               global_settings.sloppy_flip == 1, btn_flip);
    g = set_group(body, "See also");
    set_link(g, SL_SYM_LOCK, 0x2d7ff0, "Screen lock", lk_v_status(), card_row_cb, (void *)(intptr_t)0x20061);
    set_link(g, LV_SYMBOL_IMAGE, 0x2d7ff0, "Lock screen", NULL, card_row_cb, (void *)(intptr_t)0x2000b);
    set_link(g, LV_SYMBOL_EYE_CLOSE, 0x3aa856, "Screensaver", set_v_saver(), card_row_cb, (void *)(intptr_t)0x20028);
    page_push(p);
}

/* drag to order */
/* A card of rows put in order by dragging each by its handle: let go over another
 * place and moved(a, b) is told; settled, the card is filled again in its order. */
#define SDL_MAX 32                       /* enough for home apps (HA_N), places (ZP_N), Music (MU_N), and control centre */
struct sdl
{
    lv_obj_t *body, *in, *own[SDL_MAX], **rows, *drag;   /* rows: own, or a longer list of the caller's */
    int n, row_h, slot, target, y0, sy0, py;
    lv_timer_t *scroll;
    void (*moved)(struct sdl *d, int a, int b);
    void (*fill)(void);
};
_Static_assert(HA_N <= SDL_MAX, "SDL_MAX too small for HA_N");
_Static_assert(ZP_N <= SDL_MAX, "SDL_MAX too small for ZP_N");
_Static_assert(MU_N <= SDL_MAX, "SDL_MAX too small for MU_N");
static void sdl_shift(struct sdl *d)
{
    for (int i = 0; i < d->n; i++)
    {
        if (i == d->slot) continue;
        int to = d->target > d->slot && i > d->slot && i <= d->target ? -d->row_h :
                 d->target < d->slot && i >= d->target && i < d->slot ? d->row_h : 0;
        int from = lv_obj_get_style_translate_y(d->rows[i], 0);
        if (from != to) anim_prop(d->rows[i], set_ty, from, to, SL_T_FAST, NULL);
    }
}
static void sdl_update(struct sdl *d)
{
    lv_area_t a;
    lv_obj_get_coords(d->body, &a);
    if (d->py < a.y1 + 70) lv_obj_scroll_by_bounded(d->body, 0, 14, LV_ANIM_OFF);   /* near an edge: the page scrolls on */
    else if (d->py > a.y2 - 70) lv_obj_scroll_by_bounded(d->body, 0, -14, LV_ANIM_OFF);
    int dy = d->py - d->y0 + lv_obj_get_scroll_y(d->body) - d->sy0;
    dy = LV_CLAMP(-d->slot * d->row_h, dy, (d->n - 1 - d->slot) * d->row_h);
    lv_obj_set_style_translate_y(d->drag, dy, 0);
    int t = d->slot + (dy >= 0 ? (dy + d->row_h / 2) / d->row_h : -((-dy + d->row_h / 2) / d->row_h));
    if (t != d->target) { d->target = t; sdl_shift(d); }
}
static void sdl_scroll_cb(lv_timer_t *t)
{
    struct sdl *d = lv_timer_get_user_data(t);
    if (!d->drag) { lv_timer_pause(t); return; }
    sdl_update(d);
}
static void sdl_dropped(lv_timer_t *t)
{
    struct sdl *d = lv_timer_get_user_data(t);
    d->drag = NULL;
    if (d->in) d->fill();
}
static void sdl_handle_cb(lv_event_t *e)
{
    struct sdl *d = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    lv_obj_t *row = lv_obj_get_parent(lv_event_get_current_target(e));
    lv_point_t p;
    if (!lv_indev_active()) return;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED && !d->drag)
    {
        int slot = 0;
        while (slot < d->n && d->rows[slot] != row) slot++;
        if (slot == d->n) return;
        d->drag = row;
        d->slot = d->target = slot;
        d->y0 = d->py = p.y;
        d->sy0 = lv_obj_get_scroll_y(d->body);
        lv_obj_remove_flag(d->body, LV_OBJ_FLAG_SCROLLABLE);
        /* the rows stay where they are while it is drawn over them: the
         * column is held in place, the lifted row brought to the front */
        lv_obj_update_layout(d->in);
        for (int i = 0; i < d->n; i++) lv_obj_set_pos(d->rows[i], lv_obj_get_x(d->rows[i]), lv_obj_get_y(d->rows[i]));
        lv_obj_set_layout(d->in, LV_LAYOUT_NONE);
        lv_obj_move_foreground(row);
        lv_obj_set_style_bg_color(row, lv_color_hex(C_CARD_P), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        if (!d->scroll) d->scroll = lv_timer_create(sdl_scroll_cb, 30, d);
        lv_timer_reset(d->scroll);
        lv_timer_resume(d->scroll);
    }
    else if (c == LV_EVENT_PRESSING && d->drag == row) { d->py = p.y; sdl_update(d); }
    else if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && d->drag == row)
    {
        lv_obj_add_flag(d->body, LV_OBJ_FLAG_SCROLLABLE);
        if (c == LV_EVENT_RELEASED && d->target != d->slot) d->moved(d, d->slot, d->target);
        else d->target = d->slot;
        sdl_shift(d);
        anim_prop(row, set_ty, lv_obj_get_style_translate_y(row, 0), (d->target - d->slot) * d->row_h, SL_T_FAST, NULL);
        lv_timer_t *t = lv_timer_create(sdl_dropped, SL_T_FAST + 20, d);   /* settled: drawn again in order */
        lv_timer_set_repeat_count(t, 1);
    }
}
/* the handle at a row's end, 52 wide */
static void sdl_handle(lv_obj_t *r, struct sdl *d)
{
    lv_obj_t *hd = box(r);
    lv_obj_set_size(hd, 52, d->row_h);
    sl_align(hd, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_center(text(hd, LV_SYMBOL_BARS, &sl_sym_24, C_DIM));
    lv_obj_add_flag(hd, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1 | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_remove_flag(hd, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(hd, sdl_handle_cb, LV_EVENT_ALL, d);
}
/* the card emptied to be filled again, held in place no more */
static void sdl_clean(struct sdl *d)
{
    if (!d->rows) d->rows = d->own;
    if (d->rows == d->own) memset(d->own, 0, sizeof d->own);
    set_group_clean(d->in);
    lv_obj_set_flex_flow(d->in, LV_FLEX_FLOW_COLUMN);
}
static void sdl_gone(struct sdl *d)
{
    if (d->scroll) lv_timer_pause(d->scroll);
    d->body = d->in = d->drag = NULL;
    if (d->rows == d->own) memset(d->own, 0, sizeof d->own);
}

/* control centre */
/* The panel's shortcuts, arranged: those in it, then the rest. The first eight
 * are the folded panel's. The setting is written whole, ending in '.' (qp_fn_parse). */
static struct
{
    struct sdl d;
    lv_obj_t *more;
    int fn[QP_FNS];
} scc;
static void scc_fill(void);
static void scc_save(const int *fn, int n)
{
    char s[QP_FNS + 2];
    int k = 0;
    for (int i = 0; i < n; i++) s[k++] = qp_fn_keys[fn[i]];
    s[k++] = '.';
    s[k] = '\0';
    strlcpy((char *)global_settings.sloppy_qp_tiles, s, sizeof global_settings.sloppy_qp_tiles);
    quick_panel_rebuild();
    if (settings_save() != 0) toast_warn("Could not save settings");
}
/* Shortcut f moved from place a to place b in the panel */
static void scc_move(struct sdl *d, int a, int b)
{
    if (a < 0 || a >= d->n || b < 0 || b >= d->n || a == b) return;
    int f = scc.fn[a];
    if (a < b) memmove(&scc.fn[a], &scc.fn[a + 1], (size_t)(b - a) * sizeof scc.fn[0]);
    else memmove(&scc.fn[b + 1], &scc.fn[b], (size_t)(a - b) * sizeof scc.fn[0]);
    scc.fn[b] = f;
    scc_save(scc.fn, d->n);
}
static void scc_remove_cb(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e), k = 0;
    if (scc.d.drag) return;
    if (scc.d.n == 1) { toast("Keep at least one shortcut"); return; }
    for (int i = 0; i < scc.d.n; i++) if (scc.fn[i] != f) scc.fn[k++] = scc.fn[i];
    scc.d.n = k;
    scc_save(scc.fn, scc.d.n);
    scc_fill();
}
static void scc_add_cb(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);
    if (scc.d.drag || scc.d.n >= QP_FNS) return;
    scc.fn[scc.d.n++] = f;
    scc_save(scc.fn, scc.d.n);
    scc_fill();
}
static void scc_reset_cb(lv_event_t *e)
{
    (void)e;
    if (scc.d.drag) return;
    strlcpy((char *)global_settings.sloppy_qp_tiles, "01234567", sizeof global_settings.sloppy_qp_tiles);
    quick_panel_rebuild();
    if (settings_save() != 0) toast_warn("Could not save settings");
    scc_fill();
    toast("Shortcuts back in the usual order");
}
/* a shortcut's icon, as the control centre draws it */
static lv_obj_t *scc_icon(lv_obj_t *r, int f, int h)
{
    lv_obj_t *ic = set_icon(r, qp_fn_syms[f], qp_fn_tints[f], SET_ICON);
    set_place(ic, SL_INSET, (h - SET_ICON) / 2, SET_ICON);
    if (f == 14) lv_obj_add_event_cb(ic, qx_dark_icon_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    return ic;
}
static void scc_in_row(lv_obj_t *g, int place, int f)
{
    int h = scc.d.row_h, lw = SET_INNER - SET_TEXT_X - 52 - 48 - 2 * SL_SP_S;
    lv_obj_t *r = scc.d.rows[place] = set_row_box(g, h);
    lv_obj_t *a = text(r, qp_fn_names[f], &ss_semibold_21, C_TEXT);
    lv_obj_set_size(a, lw, lv_font_get_line_height(&ss_semibold_21));
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    set_place(a, SET_TEXT_X, (h - lv_font_get_line_height(&ss_semibold_21)) / 2, lw);
    scc_icon(r, f, h);
    lv_obj_t *x = icon_btn(r, LV_SYMBOL_CLOSE, 48, scc_remove_cb, (void *)(intptr_t)f);
    sl_align(x, LV_ALIGN_RIGHT_MID, -52, 0);
    sdl_handle(r, &scc.d);
    on_click(r, scc_remove_cb, (void *)(intptr_t)f);   /* a tap takes it out, as it always did */
    set_sep(g, r, SET_TEXT_X);
}
static void scc_more_row(lv_obj_t *g, int f)
{
    int h = scc.d.row_h, lw = SET_INNER - SET_TEXT_X - 48 - 2 * SL_SP_S;
    lv_obj_t *r = set_row_box(g, h);
    lv_obj_t *a = text(r, qp_fn_names[f], &ss_semibold_21, C_TEXT);
    lv_obj_set_size(a, lw, lv_font_get_line_height(&ss_semibold_21));
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    set_place(a, SET_TEXT_X, (h - lv_font_get_line_height(&ss_semibold_21)) / 2, lw);
    scc_icon(r, f, h);
    lv_obj_t *plus = icon_btn(r, LV_SYMBOL_PLUS, 48, scc_add_cb, (void *)(intptr_t)f);
    sl_align(plus, LV_ALIGN_RIGHT_MID, -SL_SP_S, 0);
    on_click(r, scc_add_cb, (void *)(intptr_t)f);
    set_sep(g, r, SET_TEXT_X);
}
static void scc_fill(void)
{
    qp_fn_parse(scc.fn, &scc.d.n);       /* without a '.', every one is in: the eight, then the rest */
    sdl_clean(&scc.d);
    set_group_clean(scc.more);
    for (int i = 0; i < scc.d.n; i++) scc_in_row(scc.d.in, i, scc.fn[i]);
    unsigned in = 0;
    for (int i = 0; i < scc.d.n; i++) in |= 1u << scc.fn[i];
    int left = 0;
    for (int f = 0; f < QP_FNS; f++) if (!(in & 1u << f)) { scc_more_row(scc.more, f); left++; }
    lv_obj_update_flag(scc.more, LV_OBJ_FLAG_HIDDEN, !left);
    lv_obj_update_flag(lv_obj_get_child(scc.d.body, lv_obj_get_index(scc.more) - 1), LV_OBJ_FLAG_HIDDEN, !left);   /* its header */
}
static void scc_gone(lv_event_t *e)
{
    (void)e;
    sdl_gone(&scc.d);
    scc.more = NULL;
}

/* Notifications on: a history in the Notification Center, and banners.
 * Off: toasts that pop up and go. Either way, the switch says so in the
 * style it just chose. */
static void notes_switch(int on)
{
    global_settings.sloppy_notifications = on;
    if (on) pop_hide_now();
    else nbanner_hide_now();
    qp_notes_refresh();
    if (on) notify_ex(NS_SETTINGS, NOTE_INFO, 0, NA_NONE, "notes", "Notifications on. They wait for you in the Control Center.");
    else notify_ex(NS_SETTINGS, NOTE_INFO, 0, NA_NONE, "notes", "Toasts it is. Messages pop up here and go.");
}
/* the panel's player: the song's cover on it, or the slim one under two rows of shortcuts */
static lv_obj_t *scc_note;
static const char *scc_note_text(void)
{
    return qp_cover_on() ? "The first 4 are there when it opens, the rest when you pull it further, 16 to a page. "
                           "Drag one by its handle to move it. Touch and hold one there for its settings."
                         : "The first 8 are there when it opens, the rest when you pull it further, 16 to a page. "
                           "Drag one by its handle to move it. Touch and hold one there for its settings.";
}
static void panel_layout_cb(lv_event_t *e)
{
    global_settings.sloppy_panel = (int)(intptr_t)lv_event_get_user_data(e);
    set_check_mark(lv_event_get_current_target(e));
    lv_label_set_text(scc_note, sl_tr(scc_note_text()));
    quick_panel_rebuild();
    if (settings_save() != 0) toast_warn("Could not save customization settings");
}
static void panel_layout_sketch(lv_obj_t *pic, bool cov)
{
    lv_obj_t *s = set_pic_screen(pic, SET_PIC_W, SET_PIC_H, C_BG);
    int rows = cov ? 1 : 2, y = 12;
    for (int i = 0; i < rows * 4; i++)
    {
        lv_obj_t *d = box(s);
        lv_obj_set_size(d, 10, 10);
        lv_obj_set_pos(d, 9 + i % 4 * 15, y + i / 4 * 15);
        lv_obj_set_style_radius(d, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }
    y += rows * 15 + 3;
    /* the sliders, the player's card, and on it the cover and two lines */
    const int at[][4] = { { 9, y, 54, 3 }, { 9, y + 8, 54, 3 }, { 6, y + 17, 60, cov ? 36 : 16 },
                          { 10, y + 21, cov ? 28 : 0, 28 }, { cov ? 42 : 10, y + (cov ? 27 : 21), cov ? 20 : 30, 3 },
                          { cov ? 42 : 10, y + (cov ? 34 : 27), cov ? 14 : 20, 3 } };
    for (int i = 0; i < (int)ARRAYLEN(at); i++)
    {
        if (!at[i][2]) continue;
        lv_obj_t *o = box(s);
        lv_obj_set_pos(o, at[i][0], at[i][1]);
        lv_obj_set_size(o, at[i][2], at[i][3]);
        lv_obj_set_style_radius(o, i == 2 || i == 3 ? SL_R_MINI : SL_R_FULL, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(i == 2 ? C_CARD_P : i == 3 ? C_ACCENT : C_TEXT), 0);
        lv_obj_set_style_bg_opa(o, i < 2 || i == 5 ? LV_OPA_50 : LV_OPA_COVER, 0);
    }
}
static void home_pull_panel(int on) { global_settings.sloppy_home_pull = on; }
static void shortcuts_page(void)
{
    static const char *const lay[] = { "Compact", "Cover" };
    static const char *const lay_note[] = { "Two rows of shortcuts and a slim player", "One row of shortcuts and the song's cover on the player" };
    lv_obj_t *p, *body = page_new("Control Center", &p);
    lv_obj_t *lg = set_group(body, "Style");
    for (int k = 1; k >= 0; k--)
        panel_layout_sketch(lv_obj_get_child(set_pick(lg, lay[k], lay_note[k], qp_cover_on() == k, panel_layout_cb, (void *)(intptr_t)k), 2), k);
    bool refresh = global_settings.sloppy_pull_refresh;   /* it has the pull */
    set_held(set_switch(set_group(body, NULL), "Open from anywhere on Home",
                        refresh ? "Not used while Pull down to refresh is on: sliding down refreshes Home instead."
                                : "At the top of Home, slide down anywhere to open the Control Center. Off: only from the top edge of the screen.",
                        global_settings.sloppy_home_pull, home_pull_panel), refresh);
    lv_obj_t *nc = set_group(body, "Notifications");
    set_switch(nc, "Notification history", "Off: messages pop up as a little toast at the top, then go. "
               "On: they also wait in the Control Center until you clear them.", notes_on(), notes_switch);
    scc.d.body = body;
    scc.d.row_h = LV_MAX(SET_ROW_H, lv_font_get_line_height(&ss_semibold_21) + 2 * SET_PAD_V);
    scc.d.drag = NULL;
    scc.d.moved = scc_move;
    scc.d.fill = scc_fill;
    scc.d.in = set_group(body, "IN THE CONTROL CENTER");
    opt_note(body, scc_note_text());
    scc_note = lv_obj_get_child(body, -1);
    scc.more = set_group(body, "MORE SHORTCUTS");
    lv_obj_add_event_cb(scc.d.in, scc_gone, LV_EVENT_DELETE, NULL);
    scc_fill();
    set_action(set_group(body, NULL), LV_SYMBOL_REFRESH, 0x66738a, "Reset to the usual order", NULL, scc_reset_cb, NULL);
    page_push(p);
}

/* arrange music */
/* Music's ways in, put in order as the control centre's shortcuts are: the
 * tiles among the tiles, the cards among the cards, each by its handle; a
 * tap or the eye hides one from Music, or shows it again. */
static struct sdl mua[2];               /* the tiles, the cards */
static void mua_fill(void);
static void mua_move(struct sdl *d, int a, int b)
{
    int k = (int)(d - mua), at[MU_N], n = 0;
    for (int i = 0; i < MU_N; i++) if (mu_defs[mu_order[i]].tile == !k) at[n++] = i;
    if (a < 0 || a >= n || b < 0 || b >= n || a == b) return;
    uint8_t id = mu_order[at[a]];
    if (a < b) for (int i = a; i < b; i++) mu_order[at[i]] = mu_order[at[i + 1]];
    else for (int i = a; i > b; i--) mu_order[at[i]] = mu_order[at[i - 1]];
    mu_order[at[b]] = id;
    mu_save();
    mu_dirty = true;
}
static void mua_eye_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (mua[0].drag || mua[1].drag) return;
    mu_hidden[id] = !mu_hidden[id];
    mu_save();
    mu_dirty = true;
    mua_fill();
}
static void mua_row(struct sdl *d, int id)
{
    if (d->n >= SDL_MAX) return;
    int h = d->row_h, lw = SET_INNER - SL_INSET - 52 - 48 - 2 * SL_SP_S;
    lv_obj_t *r = d->rows[d->n++] = set_row_box(d->in, h);
    lv_obj_t *a = text(r, mu_defs[id].name, &ss_semibold_21, mu_hidden[id] ? C_SUB : C_TEXT);
    lv_obj_set_size(a, lw, lv_font_get_line_height(&ss_semibold_21));
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    set_place(a, SL_INSET, (h - lv_font_get_line_height(&ss_semibold_21)) / 2, lw);
    lv_obj_t *eye = icon_btn(r, mu_hidden[id] ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN, 48, mua_eye_cb, (void *)(intptr_t)id);
    sl_align(eye, LV_ALIGN_RIGHT_MID, -52, 0);
    sdl_handle(r, d);
    on_click(r, mua_eye_cb, (void *)(intptr_t)id);
    set_sep(d->in, r, SL_INSET);
}
static void mua_fill(void)
{
    for (int k = 0; k < 2; k++)
    {
        sdl_clean(&mua[k]);
        mua[k].n = 0;
        for (int i = 0; i < MU_N; i++) if (mu_defs[mu_order[i]].tile == !k) mua_row(&mua[k], mu_order[i]);
    }
}
static void mua_gone(lv_event_t *e)
{
    (void)e;
    sdl_gone(&mua[0]);
    sdl_gone(&mua[1]);
    if (mu_dirty) lv_async_call(mu_refresh_async, NULL);
}
static void mu_arrange_page(void)
{
    mu_load();
    lv_obj_t *p, *body = page_new("Arrange Music", &p);
    lv_obj_add_event_cb(p, mua_gone, LV_EVENT_DELETE, NULL);
    opt_note(body, "Drag one by its handle to move it, a tile among the tiles. Tap one to hide it from Music, or to show it again.");
    for (int k = 0; k < 2; k++)
    {
        mua[k].body = body;
        mua[k].row_h = LV_MAX(SET_ROW_H, lv_font_get_line_height(&ss_semibold_21) + 2 * SET_PAD_V);
        mua[k].drag = NULL;
        mua[k].moved = mua_move;
        mua[k].fill = mua_fill;
        mua[k].in = set_group(body, k ? "MORE WAYS IN" : "TILES");
    }
    mua_fill();
    page_push(p);
}

/* Arrange apps and games: the home's list, dragged into order; a tap or the
 * eye hides one from the home screen, or shows it again, as Arrange Music
 * does (an owner: "How to hide or remove games? I don't want them.") */
static struct sdl haa;
static void haa_fill(void);
static void haa_move(struct sdl *d, int a, int b)
{
    (void)d;
    if (a < 0 || a >= HA_N || b < 0 || b >= HA_N || a == b) return;
    uint8_t id = ha_order[a];
    if (a < b) for (int i = a; i < b; i++) ha_order[i] = ha_order[i + 1];
    else for (int i = a; i > b; i--) ha_order[i] = ha_order[i - 1];
    ha_order[b] = id;
    ha_save();
    ha_dirty = true;
}
static void haa_eye_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (haa.drag) return;
    ha_hidden[id] = !ha_hidden[id];
    ha_save();
    ha_dirty = true;
    haa_fill();
}
static void haa_row(int id)
{
    if (haa.n >= SDL_MAX) return;
    int h = haa.row_h, lw = SET_INNER - SL_INSET - 52 - 48 - 2 * SL_SP_S;
    lv_obj_t *r = haa.rows[haa.n++] = set_row_box(haa.in, h);
    lv_obj_t *a = text(r, ha_defs[id].name, &ss_semibold_21, ha_hidden[id] ? C_SUB : C_TEXT);
    lv_obj_set_size(a, lw, lv_font_get_line_height(&ss_semibold_21));
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    set_place(a, SL_INSET, (h - lv_font_get_line_height(&ss_semibold_21)) / 2, lw);
    lv_obj_t *eye = icon_btn(r, ha_hidden[id] ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN, 48, haa_eye_cb, (void *)(intptr_t)id);
    sl_align(eye, LV_ALIGN_RIGHT_MID, -52, 0);
    sdl_handle(r, &haa);
    on_click(r, haa_eye_cb, (void *)(intptr_t)id);
    set_sep(haa.in, r, SL_INSET);
}
static void haa_fill(void)
{
    sdl_clean(&haa);
    haa.n = 0;
    for (int i = 0; i < HA_N; i++) haa_row(ha_order[i]);
}
static void haa_gone(lv_event_t *e)
{
    (void)e;
    sdl_gone(&haa);
    if (ha_dirty) lv_async_call(ha_refresh_async, NULL);
}
/* the List home's places, on the same page above them (sloppy.c zp_defs) */
static struct sdl zpa;
static void zpa_fill(void);
static void zpa_move(struct sdl *d, int a, int b)
{
    (void)d;
    if (a < 0 || a >= ZP_N || b < 0 || b >= ZP_N || a == b) return;
    uint8_t id = zp_order[a];
    if (a < b) for (int i = a; i < b; i++) zp_order[i] = zp_order[i + 1];
    else for (int i = a; i > b; i--) zp_order[i] = zp_order[i - 1];
    zp_order[b] = id;
    zp_save();
    ha_dirty = zp_dirty = true;
}
static void zpa_eye_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (zpa.drag || haa.drag) return;
    zp_hidden[id] = !zp_hidden[id];
    zp_save();
    ha_dirty = zp_dirty = true;
    zpa_fill();
}
static void zpa_row(int id)
{
    if (zpa.n >= SDL_MAX) return;
    int h = zpa.row_h, lw = SET_INNER - SL_INSET - 52 - 48 - 2 * SL_SP_S;
    lv_obj_t *r = zpa.rows[zpa.n++] = set_row_box(zpa.in, h);
    lv_obj_t *a = text(r, zp_name(id), &ss_semibold_21, zp_hidden[id] ? C_SUB : C_TEXT);
    lv_obj_set_size(a, lw, lv_font_get_line_height(&ss_semibold_21));
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    set_align(a);
    set_place(a, SL_INSET, (h - lv_font_get_line_height(&ss_semibold_21)) / 2, lw);
    lv_obj_t *eye = icon_btn(r, zp_hidden[id] ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN, 48, zpa_eye_cb, (void *)(intptr_t)id);
    sl_align(eye, LV_ALIGN_RIGHT_MID, -52, 0);
    sdl_handle(r, &zpa);
    on_click(r, zpa_eye_cb, (void *)(intptr_t)id);
    set_sep(zpa.in, r, SL_INSET);
}
static void zpa_fill(void)
{
    sdl_clean(&zpa);
    zpa.n = 0;
    for (int i = 0; i < ZP_N; i++) zpa_row(zp_order[i]);
}
static void zpa_gone(lv_event_t *e) { (void)e; sdl_gone(&zpa); }
static void ha_arrange_page(void)
{
    ha_load();
    bool places = global_settings.sloppy_home_style == 2;   /* the List home: its places too */
    lv_obj_t *p, *body = page_new(places ? "Arrange the home" : "Arrange apps and games", &p);
    lv_obj_add_event_cb(p, haa_gone, LV_EVENT_DELETE, NULL);
    opt_note(body, "Drag one by its handle to move it. Tap one to hide it from the home screen, or to show it\xc2\xa0""again.");
    if (places)
    {
        zp_load();
        zpa.body = body;
        zpa.row_h = LV_MAX(SET_ROW_H, lv_font_get_line_height(&ss_semibold_21) + 2 * SET_PAD_V);
        zpa.drag = NULL;
        zpa.moved = zpa_move;
        zpa.fill = zpa_fill;
        zpa.in = set_group(body, "PLACES");
        lv_obj_add_event_cb(zpa.in, zpa_gone, LV_EVENT_DELETE, NULL);
        zpa_fill();
    }
    haa.body = body;
    haa.row_h = LV_MAX(SET_ROW_H, lv_font_get_line_height(&ss_semibold_21) + 2 * SET_PAD_V);
    haa.drag = NULL;
    haa.moved = haa_move;
    haa.fill = haa_fill;
    haa.in = set_group(body, "APPS & GAMES");
    haa_fill();
    page_push(p);
}

/* time and power */
static void tp_clock(int h24) { global_settings.timeformat = h24 ? 0 : 1; statusbar_update(); }
static void tp_clock_pos(int pos) { global_settings.sloppy_clock_pos = pos; statusbar_update(); }
static void tp_battery(int on) { global_settings.battery_display = on; statusbar_update(); }
static void tp_sleep(int on) { global_settings.sloppy_deep_sleep = on; }
static void tp_charge_light(int on) { global_settings.sloppy_charge_light = on; }
static void tp_lowbat(int on) { global_settings.sloppy_lowbat = on; sl_power_tap_wake_apply(); sl_power_apply(); }
static const int tp_lowbat_at[] = { 0, 10, 20, 30 };
static void tp_lowbat_auto(int i) { global_settings.sloppy_lowbat_auto = tp_lowbat_at[i]; }
static const int tp_off_minutes[] = { 0, 5, 10, 15, 30, 60 };
static void tp_poweroff(int i)
{
    global_settings.poweroff = tp_off_minutes[i];
    set_poweroff_timeout(global_settings.poweroff);
}
#ifdef HAVE_GENERAL_PURPOSE_LED
static void tp_led(int on) { global_settings.use_led_indicators = on; led_hw_set_mode(on); }
#endif
#ifdef HAVE_HIBY_LINUX_POWER_CHARGE_LIMIT
/* "charge limit v": 1 is 4.40 V (HiBy's own), 2 is 4.35 V, 3 is 4.20 V. Full writes
 * 4.40 V rather than leaving it off: the charger keeps the last limit written
 * until the battery is disconnected. */
static const int tp_care_limit[] = { 1, 2, 3 };
static void tp_care(int i)
{
    global_settings.hiby_charge_limit_voltage = tp_care_limit[i];
#ifndef SIMULATOR
    set_charge_limit_voltage(tp_care_limit[i]);
#endif
}
/* Gentle charging: 500 mA ("charge current"), never above the player's own */
static void tp_gentle(int on)
{
    global_settings.hiby_charge_current = on ? 500 : 0;
#ifndef SIMULATOR
    set_charge_current(global_settings.hiby_charge_current);
#endif
}
#elif defined(FIIO_M6_LINUX)
static void m6_charge_apply(bool force);
static const int tp_m6_care_limit[] = { 0, 90, 85, 80 };
static void tp_m6_care(int i)
{
    if (i < 0 || i >= (int)ARRAYLEN(tp_m6_care_limit)) return;
    global_settings.sloppy_charge_limit = tp_m6_care_limit[i];
    settings_save();
    m6_charge_apply(true);
}
static void tp_m6_gentle(int on)
{
    global_settings.sloppy_gentle_charge = on ? 1 : 0;
    settings_save();
    m6_charge_apply(true);
}
#endif
#if defined(HAVE_USB_POWER) && !defined(USB_NONE) && !defined(SIMULATOR)
/* The fourth choice makes the player a USB sound card: charge-only USB
 * with the vendor kernel's audio function on top, so the computer's sound
 * plays through the CS43131. */
static void tp_dac_charge(int on) { global_settings.sloppy_dac_charge = on; }
static void tp_usb(int i)
{
#ifdef HAVE_HOST_USB_AUDIO
    int dac = i == 3 ? 2 : 0;           /* usb_audio: while charge-only */
    if (i == 3) i = 1;                  /* USB_MODE_CHARGE */
    global_settings.usb_audio = dac;
#endif
    global_settings.usb_mode = i;
    usb_set_mode(i);
#ifdef HAVE_HOST_USB_AUDIO
    usb_set_audio(dac);
#endif
}
#endif

static lv_obj_t *tz_card(lv_obj_t *body);
static void bl_card(lv_obj_t *body);
static void car_cards(lv_obj_t *body);
/* Language and time > Time and date */
static void time_date_page(void)
{
    lv_obj_t *p, *body = page_new("Time and date", &p);
    opt_switch(tz_card(body), "24-hour clock", global_settings.timeformat == 0, tp_clock);
    page_push(p);
}
/* Customization > Status bar */
static void status_bar_page(void)
{
    lv_obj_t *p, *body = page_new("Status bar", &p);
    lv_obj_t *c = opt_card(body, "Clock", NULL);
    static const char *const clock_names[] = { "Left", "Center", "Right" };
    opt_label(c, "Clock position");
    opt_chips(c, clock_names, 3, sb_clock_pos(), tp_clock_pos);
    c = opt_card(body, "Show", NULL);
    opt_switch(c, "Battery percentage", global_settings.battery_display != 0, tp_battery);
    set_switch(c, "Over Now Playing too", "Volume, the clock and the battery stay at the top, over the cover", global_settings.sloppy_np_status, np_status_set);
    page_push(p);
}
static void battery_page(void)
{
    lv_obj_t *p, *body = page_new("Battery and power", &p);
    lv_obj_t *c = opt_card(body, "Low battery", NULL);
    opt_switch(c, "Low Battery Mode", global_settings.sloppy_lowbat != 0, tp_lowbat);
    opt_label(c, "Turn it on by itself at");
    {
        static const char *const at_names[] = { "Never", "10%", "20%", "30%" };
        int at = 0;
        for (int i = 0; i < (int)ARRAYLEN(tp_lowbat_at); i++)
            if (tp_lowbat_at[i] == global_settings.sloppy_lowbat_auto) at = i;
        opt_chips(c, at_names, ARRAYLEN(tp_lowbat_at), at, tp_lowbat_auto);
    }
    opt_note(body, "Low Battery Mode dims the screen, turns it off after 30 seconds, lets the player sleep sooner and stops the snow. When it turns on by itself, it turns off again once charged past 80%.");
#if defined(HAVE_HIBY_LINUX_POWER_CHARGE_LIMIT) || defined(HAVE_GENERAL_PURPOSE_LED)
    c = opt_card(body, "Charging", NULL);
#endif
#ifdef HAVE_HIBY_LINUX_POWER_CHARGE_LIMIT
    opt_label(c, "Charge to");
    static const char *const care_names[] = { "Full", "95%", "80%" };
    int care = 0;
    for (int i = 0; i < (int)ARRAYLEN(tp_care_limit); i++)
        if (tp_care_limit[i] == global_settings.hiby_charge_limit_voltage) care = i;
    opt_chips(c, care_names, ARRAYLEN(tp_care_limit), care, tp_care);
    opt_switch(c, "Gentle charging", global_settings.hiby_charge_current != 0, tp_gentle);
#endif
#ifdef HAVE_GENERAL_PURPOSE_LED
    opt_switch(c, "LED indicator", global_settings.use_led_indicators, tp_led);
    opt_switch(c, "Charging light", global_settings.sloppy_charge_light != 0, tp_charge_light);
#endif
#ifdef HAVE_HIBY_LINUX_POWER_CHARGE_LIMIT
    opt_note(body, "Gentle charging fills the battery at 500 mA instead of 700: slower, and easier on it.");
#elif defined(FIIO_M6_LINUX)
    opt_label(c, "Charge to");
    static const char *const m6_care_names[] = { "Full", "90%", "85%", "80%" };
    int m6_care = 0;
    for (int i = 0; i < (int)ARRAYLEN(tp_m6_care_limit); i++)
        if (tp_m6_care_limit[i] == global_settings.sloppy_charge_limit) m6_care = i;
    opt_chips(c, m6_care_names, ARRAYLEN(tp_m6_care_limit), m6_care, tp_m6_care);
    opt_switch(c, "Gentle charging", global_settings.sloppy_gentle_charge != 0, tp_m6_gentle);
    opt_note(body, "Gentle charging fills the battery at 250 mA instead of 400: slower, and easier on it.");
#endif
    c = opt_card(body, "When you're not using it", NULL);
    opt_label(c, "Auto power off");
    static const char *const off_names[] = { "Never", "5 min", "10 min", "15 min", "30 min", "60 min" };
    int sel = 0;
    for (int i = 0; i < (int)ARRAYLEN(tp_off_minutes); i++)
        if (tp_off_minutes[i] == global_settings.poweroff) sel = i;
    opt_chips(c, off_names, ARRAYLEN(tp_off_minutes), sel, tp_poweroff);
    opt_switch(c, "Sleep when the screen is off", global_settings.sloppy_deep_sleep != 0, tp_sleep);
    opt_note(body, "Dark and silent for five minutes, the player sleeps and uses far less battery. The power key wakes it, a tap does not.");
    opt_note(body, "A paused song keeps it awake for up to half an hour, so Play still works. If Auto power off is shorter, it turns off then.");
    bl_card(body);
    page_push(p);
}
static void usb_car_page(void)
{
    lv_obj_t *p, *body = page_new("USB and car", &p);
    lv_obj_t *c;
#if defined(HAVE_USB_POWER) && !defined(USB_NONE) && !defined(SIMULATOR)
#ifdef HAVE_HOST_USB_AUDIO
    c = opt_card(body, "When plugged into a computer", NULL);
    static const char *const usb_names[] = { "Transfer files", "Charge only", "Debugging (ADB)", "USB DAC" };
    int usb_count = 4;
#else
    c = opt_card(body, "When plugged into a computer", NULL);
    static const char *const usb_names[] = { "Transfer files", "Charge only", "Debugging (ADB)" };
    int usb_count = 3;
#endif
    int usb = global_settings.usb_mode;
    usb = usb >= 0 && usb < 3 ? usb : 0;
#ifdef HAVE_HOST_USB_AUDIO
    if (usb == 1 && global_settings.usb_audio == 2) usb = 3;
#endif
    opt_label(c, "What the cable does");
    opt_chips(c, usb_names, usb_count, usb, tp_usb);
#ifdef HAVE_HOST_USB_AUDIO
    opt_switch(c, "Charge as a USB DAC", global_settings.sloppy_dac_charge != 0, tp_dac_charge);
    opt_note(body, "Turn it off, and a phone or computer that plays through the player doesn't charge it. A charger always does.");
#endif
    /* Debugging is HiBy's adbd, which lets any computer in as root with no
     * question asked: said where it is chosen */
    opt_note(body, "With Debugging on, any computer you plug into gets full control of the player. Use it only with your own computer.");
#endif
    (void)c;
    car_cards(body);
    page_push(p);
}

/* lyrics */
/* Customization > Lyrics: how big the lines are (Small to Extra large, on
 * top of Text size, as stock 2.0 offers) and the sung line's colour, both
 * seen at once in a preview drawn as Now Playing draws them. */
static lv_obj_t *lyr_sample[3], *lyr_size_value;
static void lyr_sample_paint(void)
{
    for (int i = 0; i < 3; i++)
    {
        if (!lyr_sample[i]) return;
        lv_obj_set_style_text_font(lyr_sample[i], lyr_font(i == 1, true), 0);
        lv_obj_set_style_text_color(lyr_sample[i], lv_color_hex(i == 1 ? lyr_color(global_settings.sloppy_lyrics_color) : 0x8f98aa), 0);
        lv_obj_set_style_text_opa(lyr_sample[i], i == 1 ? LV_OPA_COVER : LYR_DIM, 0);
    }
    int sz = global_settings.sloppy_lyrics_size;
    if (lyr_size_value) label_if_changed(lyr_size_value, sl_tr(lyr_size_names[sz >= 0 && sz <= 3 ? sz : 1]));
}
static void lyr_sample_gone(lv_event_t *e) { (void)e; memset(lyr_sample, 0, sizeof lyr_sample); lyr_size_value = NULL; }
static void lyrics_size_cb(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_current_target(e));
    global_settings.sloppy_lyrics_size = v;
    lyr_sample_paint();                  /* the preview follows the finger */
    if (lv_event_get_code(e) == LV_EVENT_RELEASED && settings_save() != 0) toast_warn("Could not save settings");
}
static void lyrics_color_cb(lv_event_t *e)
{
    int choice = (int)(intptr_t)lv_event_get_user_data(e);
    global_settings.sloppy_lyrics_color = choice;
    set_check_mark(lv_event_get_current_target(e));
    lyr_sample_paint();
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static const char *lyr_v_now(void)
{
    static char b[64];
    int sz = global_settings.sloppy_lyrics_size;
    snprintf(b, sizeof b, "%s, %s", sl_tr(lyr_size_names[sz >= 0 && sz <= 3 ? sz : 1]), lyr_color_label(global_settings.sloppy_lyrics_color));
    return b;
}
/* the colours as round swatches where the icons go, each ticked when chosen */
static void lyrics_color_page(void)
{
    lv_obj_t *p, *body = page_new("Lyrics", &p);
    lv_obj_t *g = set_group(body, "PREVIEW");
    /* three lines on the dark of a blurred cover, the middle one sung; tall
     * enough for the biggest, so the slider under it stays put */
    int keep = global_settings.sloppy_lyrics_size, h = 0;
    for (int k = 0; k < 4; k++)
    {
        global_settings.sloppy_lyrics_size = k;
        int t = lv_font_get_line_height(lyr_font(true, true)) + 2 * lv_font_get_line_height(lyr_font(false, true));
        if (t > h) h = t;
    }
    global_settings.sloppy_lyrics_size = keep;
    lv_obj_t *stage = box(g);
    lv_obj_set_size(stage, lv_pct(100), h + 2 * SL_GUTTER + 2 * SL_SP_S);
    lv_obj_set_style_bg_opa(stage, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(stage, lv_color_mix(lv_color_hex(C_ACCENT), lv_color_black(), 70), 0);
    lv_obj_set_style_bg_grad_color(stage, lv_color_hex(0x101318), 0);
    lv_obj_set_style_bg_grad_dir(stage, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_radius(stage, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_flex_flow(stage, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(stage, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(stage, SL_SP_S / 2, 0);
    static const char *const words[3] = { "Streetlights hum", "Slow and blue", "Every sign said west" };
    for (int i = 0; i < 3; i++)
    {
        lyr_sample[i] = lv_label_create(stage);
        lv_label_set_text(lyr_sample[i], words[i]);   /* sample lyrics, as they would be sung */
        lv_obj_set_width(lyr_sample[i], lv_pct(100));
        lv_obj_set_style_pad_hor(lyr_sample[i], SL_INSET, 0);
        lv_obj_set_style_text_align(lyr_sample[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(lyr_sample[i], LV_LABEL_LONG_DOT);
    }
    lv_obj_add_event_cb(stage, lyr_sample_gone, LV_EVENT_DELETE, NULL);
    lv_obj_t *r = set_slider_row(g, "Lyrics size", "", C_ACCENT_TXT);
    lyr_size_value = lv_obj_get_child(r, 1);
    lv_obj_t *sl = lv_obj_get_child(r, 2);
    lv_slider_set_range(sl, 0, 3);
    lv_slider_set_value(sl, keep >= 0 && keep <= 3 ? keep : 1, LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, lyrics_size_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, lyrics_size_cb, LV_EVENT_RELEASED, NULL);
    opt_steps_add(r);
    lyr_sample_paint();
    opt_note(body, "Lyrics grow with Text size too.");
    int choice = global_settings.sloppy_lyrics_color;
    g = set_group(body, "Lyrics color");
    for (int i = 0; i < (int)ARRAYLEN(lyr_color_names); i++)
    {
        lv_obj_t *row = set_check(g, "", lyr_color(i), lyr_color_label(i), i == choice,
                                  lyrics_color_cb, (void *)(intptr_t)i);
        lv_obj_t *dot = lv_obj_get_child(row, 2);   /* the icon square, made a swatch */
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(lyr_color(i)), 0);
        lv_obj_set_style_bg_grad_dir(dot, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_border_width(dot, 1, 0);
        lv_obj_set_style_border_color(dot, lv_color_hex(C_DIM), 0);
    }
    page_push(p);
}

/* language, text size */
static const char *const lang_names[SL_LANG_LAST + 1] = { "English", "Español", "Français", "Deutsch", "עברית", "العربية", "简体中文",
                                                         "Italiano", "Nederlands", "Português (Brasil)", "Polski", "Čeština", "Русский", "日本語" };
static const char *lang_name_now(void)
{
    int l = global_settings.sloppy_language;
    return l >= 0 && l < (int)(sizeof lang_names / sizeof lang_names[0]) ? lang_names[l] : lang_names[0];
}

static void language_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i == global_settings.sloppy_language) return;
    global_settings.sloppy_language = i;
    appearance_changed_on(lang_time_page, true);   /* every page again, in the new language */
}

static void language_page(void)
{
    lv_obj_t *p, *body = page_new("Language", &p);
    lv_obj_t *g = set_group(body, "Menus and messages");
    for (int i = 0; i < (int)ARRAYLEN(lang_names); i++)
        set_check(g, NULL, 0, lang_names[i], i == global_settings.sloppy_language, language_cb, (void *)(intptr_t)i);
    page_push(p);
}

static void typing_swipe(int on) { global_settings.sloppy_swipe_typing = on; }
static void typing_t9(int on) { global_settings.sloppy_kb_t9 = on; }
/* keyboards */
/* a keyboard's name as Settings lists it: its own language's word for it */
static const char *kb_name(int k)
{
    return k == KB_ZH ? sl_tr("Chinese (Pinyin)") : k == KB_JA ? sl_tr("Japanese (Romaji)") : k == KB_T9 ? sl_tr("Phone keypad (T9)") : kb_defs[k].name;
}
/* the hub's value: the two, or the one when both are the same */
static const char *kb_v_now(void)
{
    static char b[96];
    int a = kb_chosen(0), c = kb_chosen(1);
    if (a == c) strlcpy(b, kb_name(a), sizeof b);
    else snprintf(b, sizeof b, "%s, %s", kb_name(a), kb_name(c));
    return b;
}
static lv_obj_t *kbs_group;             /* the Keyboards page's two rows, kept fresh from the pickers */
static void kbs_deleted(lv_event_t *e) { (void)e; kbs_group = NULL; }
static void kbs_rows(void);
static void kbs_pick_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e), slot = v >> 8, k = v & 0xff;
    if (slot) global_settings.sloppy_kb_second = k + 1; else global_settings.sloppy_kb_first = k + 1;
    set_check_mark(lv_event_get_current_target(e));
    kbs_rows();
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static void kbs_pick_page(int slot)
{
    lv_obj_t *p, *body = page_new(slot ? "Second keyboard" : "First keyboard", &p);
    lv_obj_t *g = set_group(body, "KEYBOARDS");
    static const int order[KB_N] = { KB_EN, KB_ES, KB_FR, KB_DE, KB_IT, KB_PT, KB_NL, KB_PL, KB_CS, KB_RU, KB_HE, KB_AR, KB_ZH, KB_JA, KB_T9 };
    for (int i = 0; i < KB_N; i++)
        set_check(g, NULL, 0, kb_name(order[i]), order[i] == kb_chosen(slot), kbs_pick_cb, (void *)(intptr_t)(slot << 8 | order[i]));
    opt_note(body, slot ? "The globe key switches to this one. Choose your first keyboard again to type with one only."
                        : "The keyboard every field opens with.");
    page_push(p);
}
static void kbs_first_cb(lv_event_t *e) { (void)e; kbs_pick_page(0); }
static void kbs_second_cb(lv_event_t *e) { (void)e; kbs_pick_page(1); }
static void kbs_rows(void)
{
    if (!kbs_group) return;
    set_group_clean(kbs_group);
    for (int slot = 0; slot < 2; slot++)
        set_link(kbs_group, LV_SYMBOL_KEYBOARD, 0x4f7fe0 | SET_TILE_ONLY, slot ? "Second keyboard" : "First keyboard",
                 kb_name(kb_chosen(slot)), slot ? kbs_second_cb : kbs_first_cb, NULL);
}
static void keyboards_page(void)
{
    lv_obj_t *p, *body = page_new("Keyboards", &p);
    lv_obj_add_event_cb(p, kbs_deleted, LV_EVENT_DELETE, NULL);
    kbs_group = set_group(body, "YOUR KEYBOARDS");
    kbs_rows();
    opt_note(body, "The globe key switches between them, and the space bar says which one is in use. Hold a letter for its accents.");
    lv_obj_t *c = opt_card(body, "Typing", "Slide across the letters of a word without lifting your finger.");
    opt_switch(c, "Swipe typing", global_settings.sloppy_swipe_typing, typing_swipe);
    c = opt_card(body, "Phone keypad", "Each key once, and the words it could be come up; off, a key pressed until its letter comes. Hold a key for its digit.");
    opt_switch(c, "Predictive (T9)", global_settings.sloppy_kb_t9 != 0, typing_t9);
    page_push(p);
}

static lv_obj_t *text_size_sample[2], *text_size_value;
static void text_size_show(int i)
{
    lv_obj_set_style_text_font(text_size_sample[0], sl_fonts[i][5], 0);
    lv_obj_set_style_text_font(text_size_sample[1], sl_fonts[i][1], 0);
    label_if_changed(text_size_value, sl_tr(text_size_names[i]));
}
/* the sample follows the finger; the pages are rebuilt once, on release */
static void text_size_cb(lv_event_t *e)
{
    int i = lv_slider_get_value(lv_event_get_current_target(e));
    text_size_show(i);
    if (lv_event_get_code(e) != LV_EVENT_RELEASED || i == global_settings.sloppy_text_size) return;
    global_settings.sloppy_text_size = i;
    sl_text_step = i;
    appearance_changed_on(text_size_page, false);
}

static void text_size_page(void)
{
    lv_obj_t *p, *body = page_new("Text", &p);
    lv_obj_t *c = set_group(body, "PREVIEW");
    /* a fixed height, so the slider under it stays put as the sample grows */
    lv_obj_t *sample = box(c);
    lv_obj_set_size(sample, lv_pct(100), 96 + 2 * SL_GUTTER);
    lv_obj_set_style_pad_hor(sample, SL_INSET, 0);
    lv_obj_set_style_pad_ver(sample, SL_GUTTER, 0);
    lv_obj_set_flex_flow(sample, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sample, LV_FLEX_ALIGN_END, set_rtl() ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          set_rtl() ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START);
    text_size_sample[0] = text(sample, "Night Tide", sl_fonts[0][5], C_TEXT);
    text_size_sample[1] = text(sample, "Mira Sol", sl_fonts[0][1], C_SUB);
    lv_obj_t *r = set_slider_row(c, "Text size", "", C_ACCENT_TXT);
    text_size_value = lv_obj_get_child(r, 1);
    lv_obj_t *s = lv_obj_get_child(r, 2);
    lv_slider_set_range(s, 0, SL_TEXT_STEPS - 1);
    int now = global_settings.sloppy_text_size;
    if (now < 0 || now >= SL_TEXT_STEPS) now = 0;
    lv_slider_set_value(s, now, LV_ANIM_OFF);
    lv_obj_add_event_cb(s, text_size_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, text_size_cb, LV_EVENT_RELEASED, NULL);
    opt_steps_add(r);
    text_size_show(now);
    page_push(p);
}

/* start-up */
static void wifi_startup(void);
static bool scr_any(void);
static void scr_apply(void);
/* Applied once when GabagoolOS starts. */
static void settings_startup(void)
{
    if (global_settings.repeat_mode == REPEAT_AB) global_settings.repeat_mode = REPEAT_OFF;   /* A-B markers die with the power */
    sl_text_step = global_settings.sloppy_text_size;
    if (sl_text_step < 0 || sl_text_step >= SL_TEXT_STEPS) sl_text_step = 0;
    wifi_startup();
    sloppy_boot_mark("wifi");            /* one of the slowest steps of a start */
    if (scr_any()) scr_apply();
    bool line_out_was = global_settings.sloppy_line_out;
    if (line_out_was) line_out_end();    /* off at power-on: asked again before the jack goes to full level */
    sl_out_volume_startup();
    sl_bt_volume_startup();
    if (line_out_was) setvol();
#if defined(HAVE_HIBY_BLUETOOTH) && !defined(SIMULATOR)
    sl_bt_startup();                     /* left on: back on, and the last headphones looked for */
#endif
    sloppy_boot_mark("bluetooth");
    tone_apply_all();                    /* Tone tuning and the EQ's preamp ride on what Rockbox set up */
    ir_apply(NULL);                      /* and the impulse response, when one was in use */
    channel_mode_set_swap(global_settings.sloppy_swap_channels);
    sloppy_boot_mark("tone");
    if (global_settings.sloppy_boot_volume >= 0)
    {
        global_status.volume = vol_from_pct(global_settings.sloppy_boot_volume);
        setvol();
    }
    /* the speed last chosen; Rockbox restores it only from its own menus */
    if (global_status.resume_speed != PITCH_SPEED_100 && global_settings.timestretch_enabled)
        dsp_set_timestretch(global_status.resume_speed);
    if (global_settings.sloppy_untouched) sl_untouched_apply();   /* everything held back, as it was left */
#ifdef BUTTON_WAKE_SWALLOWS
    button_set_wake_swallows(!global_settings.sloppy_keys_dark);
#endif
}
