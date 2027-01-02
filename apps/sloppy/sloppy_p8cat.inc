/* Online PICO-8 catalog UI (Lexaloffle BBS).
 * Included from sloppy.c right after sloppy_arcade.inc.
 * sloppy_p8cat.c runs all HTTP/HTTPS and microSD writes on its background thread. GPLv2+. */

#define P8C_THUMB_W 256
#define P8C_THUMB_H 170

static struct {
    lv_obj_t *list_pg, *list_box;
    lv_obj_t *det_pg, *det_box, *thumb_img, *bar, *line;
    lv_obj_t *search_ta;
    lv_timer_t *timer;
    unsigned seq;
    struct sl_p8cat_status st;
    struct sl_p8cat_item items[SL_P8CAT_MAX];
    int nitems;
    int mode, page;
    char query[80];
    bool want_list, want_thumb, thumb_ready;
    int sel_idx;
    struct sl_p8cat_item sel;
    uint16_t *thumb_px;
    lv_image_dsc_t thumb_dsc;
} p8c;

static void p8cat_fill_list(void);
static void p8cat_fill_det(void);
static void p8cat_detail_page(int idx);
static void p8cat_wifi_cb(lv_event_t *e) { (void)e; sl_wifi_page(); }
static void p8cat_cancel_cb(lv_event_t *e) { (void)e; sl_p8cat_cancel(); }

static const char *p8cat_why(int why)
{
    switch (why)
    {
        case SL_P8CAT_E_TLS:      return "Could not verify the server certificate";
        case SL_P8CAT_E_BAD_CART: return "Downloaded file is not a valid PICO-8 cartridge";
        case SL_P8CAT_E_SPACE:    return "Not enough space on the card";
        case SL_P8CAT_E_CARD:     return "Couldn't write to the card";
        case SL_P8CAT_E_STOPPED:  return "Stopped";
        case SL_P8CAT_E_PARSE:    return "Could not read the catalog list";
        default:                  return wf_online() ? "Couldn't reach Lexaloffle BBS" : "Join a Wi-Fi network first";
    }
}

static void p8cat_thumb_free(void)
{
    if (p8c.thumb_img)
    {
        lv_image_set_src(p8c.thumb_img, NULL);
        lv_obj_add_flag(p8c.thumb_img, LV_OBJ_FLAG_HIDDEN);
    }
    lv_image_cache_drop(&p8c.thumb_dsc);
    free(p8c.thumb_px);
    p8c.thumb_px = NULL;
}

static void p8cat_thumb_show(void)
{
    char path[128];
    p8cat_thumb_free();
    if (!p8c.thumb_img || !sl_p8cat_thumb_path(path, sizeof(path))) return;
    int w = 0, h = 0;
    if (!sl_png_load565(path, P8C_THUMB_W, P8C_THUMB_H, &p8c.thumb_px, &w, &h) || !p8c.thumb_px)
        return;
    p8c.thumb_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    p8c.thumb_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    p8c.thumb_dsc.header.w = w;
    p8c.thumb_dsc.header.h = h;
    p8c.thumb_dsc.header.stride = (uint32_t)(w * 2);
    p8c.thumb_dsc.data_size = (uint32_t)(w * h * 2);
    p8c.thumb_dsc.data = (const uint8_t *)p8c.thumb_px;
    lv_image_set_src(p8c.thumb_img, &p8c.thumb_dsc);
    lv_obj_center(p8c.thumb_img);
    lv_obj_remove_flag(p8c.thumb_img, LV_OBJ_FLAG_HIDDEN);
}

static void p8cat_start_list(int mode, const char *query, int page)
{
    p8c.mode = mode;
    p8c.page = page < 1 ? 1 : page;
    if (mode == SL_P8CAT_SEARCH && query) strlcpy(p8c.query, query, sizeof(p8c.query));
    else if (mode != SL_P8CAT_SEARCH) p8c.query[0] = '\0';
    if (!wf_online()) { p8c.want_list = false; p8cat_fill_list(); return; }
    if (sl_p8cat_list(p8c.mode, p8c.query, p8c.page))
    {
        p8c.want_list = false;
        sl_p8cat_status(&p8c.st);
        p8c.st.busy = true;
        p8c.st.job = SL_P8CAT_JOB_LIST;
        p8c.seq = p8c.st.seq - 1;
    }
    else
    {
        p8c.want_list = true;
        sl_p8cat_cancel();
    }
    p8cat_fill_list();
}

static void p8cat_done(void)
{
    int job = p8c.st.job;
    int why = p8c.st.why;
    if (job == SL_P8CAT_JOB_LIST)
    {
        if (p8c.want_list) return;
        p8c.nitems = sl_p8cat_items(p8c.items, SL_P8CAT_MAX);
        if (why && why != SL_P8CAT_E_STOPPED) toast_warn(p8cat_why(why));
        p8cat_fill_list();
    }
    else if (job == SL_P8CAT_JOB_THUMB)
    {
        if (!why && !strcmp(p8c.st.lid, p8c.sel.lid) && p8c.det_pg)
        {
            p8c.thumb_ready = true;
            p8cat_thumb_show();
        }
    }
    else if (job == SL_P8CAT_JOB_GET)
    {
        if (why && why != SL_P8CAT_E_STOPPED) toast_warn(p8cat_why(why));
        else if (!why) toast("Game downloaded");
        p8c.nitems = sl_p8cat_items(p8c.items, SL_P8CAT_MAX);
        if (p8c.sel_idx >= 0 && p8c.sel_idx < p8c.nitems &&
            !strcmp(p8c.items[p8c.sel_idx].lid, p8c.sel.lid))
            p8c.sel = p8c.items[p8c.sel_idx];
        else if (!why && p8c.st.saved_path[0])
        {
            p8c.sel.installed = true;
            strlcpy(p8c.sel.local_path, p8c.st.saved_path, sizeof(p8c.sel.local_path));
        }
        p8cat_fill_det();
        p8cat_fill_list();
        if (!why && arc_page_obj) lv_async_call(arc_rescan_async, NULL);
    }
}

static void p8cat_tick(lv_timer_t *t)
{
    (void)t;
    if (!p8c.list_pg && !p8c.det_pg)
    {
        sl_p8cat_status(&p8c.st);
        if (!p8c.st.busy && p8c.timer)
        {
            lv_timer_delete(p8c.timer);
            p8c.timer = NULL;
        }
        return;
    }
    struct sl_p8cat_status s;
    sl_p8cat_status(&s);
    if (s.seq != p8c.seq)
    {
        bool ended = p8c.st.busy && !s.busy;
        p8c.seq = s.seq;
        p8c.st = s;
        if (ended) p8cat_done();
        else if (s.busy && s.job == SL_P8CAT_JOB_GET && p8c.bar)
        {
            int pct = s.done > 0 ? (int)LV_MIN(1000, (uint64_t)s.done * 1000 / SL_P8CAT_CART_CAP) : 0;
            lv_bar_set_value(p8c.bar, pct, LV_ANIM_OFF);
            if (p8c.line)
            {
                char msg[64];
                snprintf(msg, sizeof(msg), "%u KB", (unsigned)((s.done + 1023) / 1024));
                label_if_changed(p8c.line, msg);
            }
        }
    }
    if (!s.busy && p8c.want_list)
        p8cat_start_list(p8c.mode, p8c.query, p8c.page);
    else if (!s.busy && p8c.want_thumb && p8c.det_pg && p8c.sel_idx >= 0)
    {
        p8c.want_thumb = false;
        if (sl_p8cat_thumb(p8c.sel_idx))
        {
            sl_p8cat_status(&p8c.st);
            p8c.st.busy = true;
            p8c.st.job = SL_P8CAT_JOB_THUMB;
            p8c.seq = p8c.st.seq - 1;
        }
    }
}

static void p8cat_ensure_timer(void)
{
    if (!p8c.timer)
        p8c.timer = lv_timer_create(p8cat_tick, 100, NULL);
}

static void p8cat_tab_cb(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    p8cat_start_list(mode, NULL, 1);
}

static void p8cat_page_step_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int next = p8c.page + delta;
    if (next < 1) next = 1;
    p8cat_start_list(p8c.mode, p8c.query, next);
}

static void p8cat_clear_search_cb(lv_event_t *e)
{
    (void)e;
    p8cat_start_list(SL_P8CAT_FEATURED, NULL, 1);
}

static void p8cat_item_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    p8cat_detail_page(idx);
}

static void p8cat_download_cb(lv_event_t *e)
{
    (void)e;
    if (!wf_online()) { toast_warn("Join a Wi-Fi network first"); return; }
    if (p8c.sel_idx < 0 || !sl_p8cat_download(p8c.sel_idx))
    {
        toast("Please wait for the current download to finish");
        return;
    }
    sl_p8cat_status(&p8c.st);
    p8c.st.busy = true;
    p8c.st.job = SL_P8CAT_JOB_GET;
    p8c.seq = p8c.st.seq - 1;
    p8cat_ensure_timer();
    p8cat_fill_det();
}

static void p8cat_play_cb(lv_event_t *e)
{
    (void)e;
    if (p8c.sel.installed && p8c.sel.local_path[0])
        arc_play_path(p8c.sel.local_path);
}

static void p8cat_remove_go_cb(lv_event_t *e)
{
    acts_close();
    if (!lv_event_get_user_data(e)) return;
    if (sl_p8cat_remove(p8c.sel.local_path))
    {
        toast("Game removed");
        p8c.sel.installed = false;
        p8c.sel.local_path[0] = '\0';
        p8c.nitems = sl_p8cat_items(p8c.items, SL_P8CAT_MAX);
        p8cat_fill_det();
        p8cat_fill_list();
        if (arc_page_obj) lv_async_call(arc_rescan_async, NULL);
    }
    else toast_warn("Couldn't remove this file");
}

static void p8cat_remove_cb(lv_event_t *e)
{
    (void)e;
    acts_begin();
    lyr_sheet_head(p8c.sel.title, "Delete this cartridge from Games/PICO8?");
    acts_row_cb(LV_SYMBOL_TRASH, "Remove", p8cat_remove_go_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Keep it", p8cat_remove_go_cb, 0);
    acts_show();
}

static void p8cat_det_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != p8c.det_pg) return;
    p8cat_thumb_free();
    p8c.det_pg = NULL;
    p8c.det_box = NULL;
    p8c.thumb_img = NULL;
    p8c.bar = NULL;
    p8c.line = NULL;
    p8c.want_thumb = false;
}

static void p8cat_fill_det(void)
{
    if (!p8c.det_box) return;
    p8cat_thumb_free();
    p8c.thumb_img = NULL;
    p8c.bar = NULL;
    p8c.line = NULL;
    lv_obj_clean(p8c.det_box);

    /* Cartridge thumbnail card */
    lv_obj_t *card = box(p8c.det_box);
    lv_obj_set_size(card, lv_pct(100), P8C_THUMB_H + 24);
    lv_obj_set_style_radius(card, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    hairline(card);
    lv_obj_t *ph = sl_icon(card, IC_CARTRIDGE, 72, 0xff004d, C_CARD);
    lv_obj_center(ph);
    p8c.thumb_img = lv_image_create(card);
    lv_obj_center(p8c.thumb_img);
    lv_obj_add_flag(p8c.thumb_img, LV_OBJ_FLAG_HIDDEN);
    if (p8c.thumb_ready) p8cat_thumb_show();

    /* Metadata */
    lv_obj_t *mg = set_group(p8c.det_box, "DETAILS");
    char meta[128];
    snprintf(meta, sizeof(meta), "%s \xc2\xb7 \xe2\x98\x85 %d",
             p8c.sel.author[0] ? p8c.sel.author : "Lexaloffle BBS", p8c.sel.stars);
    lv_obj_t *row1 = set_row_box(mg, 54);
    lv_obj_t *l1 = text(row1, meta, &ss_semibold_18, C_TEXT);
    lv_obj_align(l1, LV_ALIGN_LEFT_MID, SL_INSET, 0);
    char idbuf[96];
    snprintf(idbuf, sizeof(idbuf), "ID: %s", p8c.sel.lid);
    lv_obj_t *row2 = set_row_box(mg, 46);
    lv_obj_t *l2 = text(row2, idbuf, &ss_regular_16, C_SUB);
    lv_obj_align(l2, LV_ALIGN_LEFT_MID, SL_INSET, 0);
    set_sep(mg, row1, SL_INSET);

    /* Action section */
    int pw = W - 2 * SL_GUTTER;
    bool getting = p8c.st.busy && p8c.st.job == SL_P8CAT_JOB_GET && !strcmp(p8c.st.lid, p8c.sel.lid);
    if (getting)
    {
        lv_obj_t *pgb = box(p8c.det_box);
        lv_obj_set_size(pgb, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pgb, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(pgb, SL_SP_S, 0);
        lv_obj_set_style_pad_top(pgb, SL_SP_S, 0);
        p8c.line = text(pgb, "Downloading...", &ss_semibold_18, C_TEXT);
        p8c.bar = lv_bar_create(pgb);
        lv_obj_set_size(p8c.bar, pw, 10);
        lv_bar_set_range(p8c.bar, 0, 1000);
        lv_bar_set_value(p8c.bar, 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(p8c.bar, lv_color_hex(C_CARD_P), LV_PART_MAIN);
        lv_obj_set_style_bg_color(p8c.bar, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        mn_pill(p8c.det_box, LV_SYMBOL_CLOSE "  Cancel", pw, SL_PILL_H, false, p8cat_cancel_cb, NULL);
    }
    else if (p8c.sel.installed)
    {
        mn_pill(p8c.det_box, LV_SYMBOL_PLAY "  Play", pw, SL_PILL_H, true, p8cat_play_cb, NULL);
        lv_obj_t *ag = set_group(p8c.det_box, NULL);
        set_action_sub(ag, LV_SYMBOL_TRASH, 0xb8323e, "Remove", "Delete from Games/PICO8", p8cat_remove_cb, NULL);
    }
    else
    {
        mn_pill(p8c.det_box, LV_SYMBOL_DOWNLOAD "  Download", pw, SL_PILL_H, true, p8cat_download_cb, NULL);
    }
    opt_note(p8c.det_box, "Cartridges come from Lexaloffle BBS over HTTPS and are saved to Games/PICO8.");
}

static void p8cat_detail_page(int idx)
{
    if (idx < 0 || idx >= p8c.nitems) return;
    p8c.sel_idx = idx;
    p8c.sel = p8c.items[idx];
    p8c.thumb_ready = false;
    p8c.want_thumb = wf_online();

    lv_obj_t *p, *body = page_new(p8c.sel.title, &p);
    p8c.det_pg = p;
    lv_obj_add_event_cb(p, p8cat_det_deleted, LV_EVENT_DELETE, NULL);
    p8c.det_box = box(body);
    lv_obj_set_size(p8c.det_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(p8c.det_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(p8c.det_box, SL_GUTTER, 0);
    lv_obj_set_style_pad_bottom(p8c.det_box, SL_GUTTER, 0);
    p8cat_ensure_timer();
    p8cat_fill_det();
    page_push(p);
}

static void p8cat_refresh_cb(lv_event_t *e)
{
    (void)e;
    p8cat_start_list(p8c.mode, p8c.query, p8c.page);
}

static void p8cat_search_open_cb(lv_event_t *e);
static void p8cat_fill_list(void)
{
    if (!p8c.list_box) return;
    lv_obj_clean(p8c.list_box);

    /* Native search pill matching GabagoolOS Music search */
    lv_obj_t *sbar = box(p8c.list_box);
    lv_obj_set_size(sbar, lv_pct(100), SL_PILL_H);
    lv_obj_set_style_radius(sbar, SL_R_PILL, 0);
    lv_obj_set_style_bg_color(sbar, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(sbar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sbar, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    hairline(sbar);
    press_motion(sbar);
    lv_obj_align(sq_glass(sbar, C_SUB), LV_ALIGN_LEFT_MID, SL_INSET, 0);
    lv_obj_t *sph = text(sbar, p8c.mode == SL_P8CAT_SEARCH && p8c.query[0] ? p8c.query : "Search PICO-8",
                         &ss_regular_18, p8c.mode == SL_P8CAT_SEARCH && p8c.query[0] ? C_TEXT : C_SUB);
    lv_obj_set_width(sph, W - 2 * SL_GUTTER - 2 * SL_INSET - 24 - SL_GUTTER);
    label_lines(sph, 1);
    lv_obj_align(sph, LV_ALIGN_LEFT_MID, SL_INSET + 24 + SL_GUTTER, 0);
    on_click(sbar, p8cat_search_open_cb, NULL);

    /* Filter tabs */
    lv_obj_t *tabs = box(p8c.list_box);
    lv_obj_set_size(tabs, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tabs, SL_SP_S, 0);
    int tw = (W - 2 * SL_GUTTER - 2 * SL_SP_S) / 3;
    static const struct { const char *label; int mode; } defs[3] = {
        { "Featured", SL_P8CAT_FEATURED },
        { "New",      SL_P8CAT_NEW },
        { "Random",   SL_P8CAT_RANDOM },
    };
    for (int i = 0; i < 3; i++)
        mn_pill(tabs, defs[i].label, tw, 44, p8c.mode == defs[i].mode, p8cat_tab_cb, (void *)(intptr_t)defs[i].mode);

    if (p8c.mode == SL_P8CAT_SEARCH && p8c.query[0])
    {
        lv_obj_t *sg = set_group(p8c.list_box, "SEARCH");
        set_action_sub(sg, LV_SYMBOL_CLOSE, 0x6c7a89, p8c.query, "Clear search", p8cat_clear_search_cb, NULL);
    }

    if (!wf_online())
    {
        sl_empty(p8c.list_box, IC_CARTRIDGE, 80, "Join a Wi-Fi network first",
                 "Connect to Wi-Fi to browse and download PICO-8 games from Lexaloffle BBS.", 24);
        mn_pill(p8c.list_box, LV_SYMBOL_WIFI "  Wi-Fi", W - 2 * SL_GUTTER, SL_PILL_H, true, p8cat_wifi_cb, NULL);
        return;
    }

    if (p8c.want_list || (p8c.st.busy && p8c.st.job == SL_P8CAT_JOB_LIST))
    {
        sl_empty(p8c.list_box, IC_CARTRIDGE, 72, "Loading catalog...", "Fetching games from Lexaloffle BBS.", 24);
        mn_pill(p8c.list_box, LV_SYMBOL_CLOSE "  Cancel", W - 2 * SL_GUTTER, SL_PILL_H, false, p8cat_cancel_cb, NULL);
        return;
    }

    if (!p8c.nitems)
    {
        sl_empty(p8c.list_box, IC_CARTRIDGE, 72, "No games found",
                 p8c.st.why ? p8cat_why(p8c.st.why) : "Try another search or switch tabs.", 24);
        return;
    }

    lv_obj_t *g = set_group(p8c.list_box, p8c.mode == SL_P8CAT_NEW ? "NEW" :
                                          p8c.mode == SL_P8CAT_RANDOM ? "RANDOM" :
                                          p8c.mode == SL_P8CAT_SEARCH ? "RESULTS" : "FEATURED");
    for (int i = 0; i < p8c.nitems; i++)
    {
        struct sl_p8cat_item *it = &p8c.items[i];
        char sub[112];
        if (it->installed)
            snprintf(sub, sizeof(sub), "%s \xc2\xb7 \xe2\x98\x85 %d \xc2\xb7 %s",
                     it->author[0] ? it->author : "BBS", it->stars, sl_tr("Installed"));
        else
            snprintf(sub, sizeof(sub), "%s \xc2\xb7 \xe2\x98\x85 %d",
                     it->author[0] ? it->author : "BBS", it->stars);
        set_action_sub(g, NULL, 0, it->title, sub, p8cat_item_cb, (void *)(intptr_t)i);
    }

    if (p8c.mode != SL_P8CAT_RANDOM && (p8c.page > 1 || p8c.st.has_more))
    {
        lv_obj_t *pgbar = box(p8c.list_box);
        lv_obj_set_size(pgbar, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pgbar, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(pgbar, SL_SP_S, 0);
        int bw = (W - 2 * SL_GUTTER - 2 * SL_SP_S) / 3;
        lv_obj_t *prev = mn_pill(pgbar, LV_SYMBOL_LEFT "  Previous", bw, 44, false, p8cat_page_step_cb, (void *)(intptr_t)-1);
        if (p8c.page <= 1) lv_obj_add_flag(prev, LV_OBJ_FLAG_HIDDEN);
        char pnum[32];
        snprintf(pnum, sizeof(pnum), sl_tr("Page %d"), p8c.page);
        lv_obj_t *mid = text(pgbar, pnum, &ss_semibold_18, C_SUB);
        lv_obj_set_width(mid, bw);
        lv_obj_set_style_text_align(mid, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t *next = mn_pill(pgbar, "Next  " LV_SYMBOL_RIGHT, bw, 44, false, p8cat_page_step_cb, (void *)(intptr_t)1);
        if (!p8c.st.has_more) lv_obj_add_flag(next, LV_OBJ_FLAG_HIDDEN);
    }
}

static void p8cat_search_go_cb(lv_event_t *e)
{
    (void)e;
    if (!p8c.search_ta) return;
    const char *q = lv_textarea_get_text(p8c.search_ta);
    char copy[80];
    strlcpy(copy, q ? q : "", sizeof(copy));
    page_pop();
    if (copy[0]) p8cat_start_list(SL_P8CAT_SEARCH, copy, 1);
    else p8cat_start_list(SL_P8CAT_FEATURED, NULL, 1);
}

static void p8cat_search_deleted(lv_event_t *e)
{
    (void)e;
    p8c.search_ta = NULL;
}

static void p8cat_search_open_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p, *body = page_new("Search PICO-8", &p);
    lv_obj_add_event_cb(p, p8cat_search_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    p8c.search_ta = set_field(set_group(body, "SEARCH"));
    lv_textarea_set_max_length(p8c.search_ta, 60);
    sl_ta_hint(p8c.search_ta, "celeste");
    if (p8c.query[0]) lv_textarea_set_text(p8c.search_ta, p8c.query);
    lv_obj_set_style_text_color(p8c.search_ta, lv_color_hex(C_SUB), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_base_dir(p8c.search_ta, LV_BASE_DIR_LTR, 0);
    wf_kb_build(p, p8c.search_ta, KB_TEXT, p8cat_search_go_cb, "Search");
    page_push(p);
}

static void p8cat_list_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != p8c.list_pg) return;
    p8c.list_pg = NULL;
    p8c.list_box = NULL;
    p8c.want_list = false;
}

static void p8cat_page(void)
{
    lv_obj_t *p, *body = page_new("PICO-8 Catalog", &p);
    p8c.list_pg = p;
    lv_obj_add_event_cb(p, p8cat_list_deleted, LV_EVENT_DELETE, NULL);
    header_button(p, LV_SYMBOL_REFRESH, p8cat_refresh_cb, NULL);
    p8c.list_box = box(body);
    lv_obj_set_size(p8c.list_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(p8c.list_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(p8c.list_box, SL_GUTTER, 0);
    lv_obj_set_style_pad_bottom(p8c.list_box, SL_GUTTER, 0);
    p8cat_ensure_timer();
    sl_p8cat_refresh_installed();
    p8c.nitems = sl_p8cat_items(p8c.items, SL_P8CAT_MAX);
    if (!p8c.nitems && wf_online())
        p8cat_start_list(SL_P8CAT_FEATURED, NULL, 1);
    else
        p8cat_fill_list();
    page_push(p);
}
