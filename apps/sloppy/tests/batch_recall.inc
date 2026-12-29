/* "Bring back lost plays": the row, the page, each place counted and then added, twice, against a fake Last.fm
 * and ListenBrainz; the question at the first start. SLOPPY_RECALL_TESTS=1 runs it alone; built with
 * -DSL_RECALL_LASTFM_ON=0 too, without Last.fm. */
#define RCL_LFM SL_RECALL_LASTFM_ON
#define RCL_HIST SIM_ROOT "/.rockbox/gabagool/plays.dat"
#define RCL_LOG  SIM_ROOT "/.scrobbler.log"
#define RCL_NOTLIB "A Song That Isn't Here"

/* the UI's card is in memory, the worker's is a folder: the history carried across */
static void rcl_hist_out(void)
{
    static uint8_t b[1 << 20];
    int f = open(HIST_FILE, O_RDONLY);
    ssize_t n = f >= 0 ? read(f, b, sizeof b) : -1;
    if (f >= 0) close(f);
    FILE *o = fopen(RCL_HIST, "wb");
    assert(n >= 4 && o && fwrite(b, 1, (size_t)n, o) == (size_t)n);
    fclose(o);
}
static int rcl_hist_in(void)
{
    static uint8_t b[1 << 20];
    FILE *i = fopen(RCL_HIST, "rb");
    assert(i);
    size_t n = fread(b, 1, sizeof b, i);
    fclose(i);
    fake_put(HIST_FILE, b, n);
    return (int)((n - 4) / sizeof(struct sl_play));
}
static uint32_t rcl_now;
static void rcl_hist_new(void)            /* five plays, all of this last hour: what is left after the loss */
{
    uint32_t magic = SL_HIST_MAGIC;
    remove(HIST_FILE); unlink(RCL_HIST ".added"); unlink(RCL_HIST ".added.new");
    fake_put(HIST_FILE, &magic, 4);
    for (int i = 0; i < 5; i++) hist_append(&(struct sl_play){ rcl_now - 3600 + 400u * (uint32_t)i, sl_track_hist_hash(i), 60000 });
    rcl_hist_out();
}

/* the services: song i of the library was heard at SL_HIST_FIRST + 1 h + i days */
#define RCL_AT(i) (1788224400u + 86400u * (uint32_t)(i))
#define RCL_HEARD 7
static int rcl_req, rcl_fail, rcl_lost, rcl_busy, rcl_long;
static uint64_t rcl_last, rcl_first, rcl_close = UINT64_MAX;   /* the last request, the first since rcl_req was 0, the shortest time between two: real ms */
static char rcl_url[400], rcl_ua[120];
static void rcl_put(struct sl_net_req *r, const char *s) { for (size_t n = strlen(s), i = 0; i < n; i += 11) if (!r->sink(r->ctx, s + i, n - i < 11 ? n - i : 11)) return; }
static int rcl_many;                     /* ListenBrainz: every page has more behind it, from somewhere else */
static int rcl_fake(struct sl_net_req *r)
{
    char b[900];
    rcl_req++;
    if (rcl_last && e_ms() - rcl_last < rcl_close) rcl_close = e_ms() - rcl_last;
    rcl_last = e_ms();
    if (rcl_req == 1) rcl_first = rcl_last;
    snprintf(rcl_url, sizeof rcl_url, "%s", r->url);
    snprintf(rcl_ua, sizeof rcl_ua, "%s", r->ua);
    if (rcl_fail > 0) { rcl_fail--; r->status = 500; return 500; }
    if (!strncmp(r->url, "https://ws.audioscrobbler.com/2.0/", 34))
    {
        char v[40], out[200];
        assert(!strcmp(r->method, "POST"));
        if (rcl_lost) { r->status = 403; rcl_put(r, "{\"error\":9,\"message\":\"Invalid session key\"}"); return 403; }
        if (rcl_busy > 0) { rcl_busy--; r->status = 429; rcl_put(r, "{\"error\":29,\"message\":\"Rate Limit Exceeded\"}"); return 429; }
        assert(lff(r->url, "", r->body, out, sizeof out) == 400 && !lff_bad_sig);   /* signed and signed in: only the method is new to it */
        lff_param(r->body, "method", v, sizeof v); assert(!strcmp(v, "user.getRecentTracks"));
        lff_param(r->body, "user", v, sizeof v); assert(!strcmp(v, "zoe"));
        lff_param(r->body, "to", v, sizeof v); assert((uint32_t)strtoul(v, NULL, 10) <= rcl_now - 3600);
        lff_param(r->body, "page", v, sizeof v);
        int page = atoi(v), per = 4;
        r->status = 200;
        rcl_put(r, "{\"recenttracks\":{\"track\":[{\"artist\":{\"#text\":\"Now\"},\"@attr\":{\"nowplaying\":\"true\"},\"name\":\"Playing\"}");
        for (int k = (page - 1) * per; k < page * per && k < RCL_HEARD; k++)
        {
            int t = RCL_HEARD - 1 - k;
            char ti[300]; size_t o = 0;
            for (const char *c = sl_lib.tracks[t].title; *c; c++) { if (*c == '"') ti[o++] = '\\'; ti[o++] = *c; }
            ti[o] = '\0';
            snprintf(b, sizeof b, ",{\"artist\":{\"mbid\":\"\",\"#text\":\"%s\"},\"album\":{\"#text\":\"%s\"},\"name\":\"%s\",\"date\":{\"uts\":\"%u\"}}",
                     sl_track_artist(t), sl_lib.albums[sl_lib.tracks[t].album].title, ti, (unsigned)RCL_AT(t));
            rcl_put(r, b);
        }
        rcl_put(r, rcl_long ? "],\"@attr\":{\"page\":\"1\",\"totalPages\":\"900\",\"total\":\"180000\"}}}" : "],\"@attr\":{\"page\":\"1\",\"totalPages\":\"2\",\"total\":\"7\"}}}");
        return 200;
    }
    unsigned max = 0;
    assert(!strncmp(r->url, "https://api.listenbrainz.org/1/user/zoe/listens?", 48) && strstr(r->headers, "Authorization: Token good"));
    assert(sscanf(strstr(r->url, "max_ts="), "max_ts=%u", &max) == 1 && max <= rcl_now - 3600);
    r->status = 200;
    if (rcl_many)
    {
        snprintf(b, sizeof b, "{\"payload\":{\"count\":1,\"listens\":[{\"listened_at\":%u,\"track_metadata\":{\"artist_name\":\"A\",\"track_name\":\"B\","
                 "\"additional_info\":{\"submission_client\":\"another player\"}}}]}}", max - 60);
        rcl_put(r, b);
        return 200;
    }
    rcl_put(r, "{\"payload\":{\"count\":3,\"listens\":[");
    int sent = 0;
    for (int t = RCL_HEARD - 1; t >= -2 && sent < 3; t--)        /* the song before the first day of GabagoolOS, and one before it */
        if (RCL_AT(t) < max)
        {
            snprintf(b, sizeof b, "%s{\"listened_at\":%u,\"track_metadata\":{\"artist_name\":\"%s\",\"track_name\":\"%s\",\"release_name\":\"%s\","
                     "\"additional_info\":{\"submission_client\":\"%s\",\"duration_ms\":180000},\"mbid_mapping\":{\"artists\":[{\"artist_credit_name\":\"x\"}]}}}",
                     sent++ ? "," : "", (unsigned)RCL_AT(t), sl_track_artist(t < 0 ? 0 : t), t == 5 ? RCL_NOTLIB : sl_lib.tracks[t < 0 ? 0 : t].title,
                     sl_lib.albums[sl_lib.tracks[t < 0 ? 0 : t].album].title, t == 3 ? "another player" : "GabagoolOS");
            rcl_put(r, b);
        }
    rcl_put(r, "]}}");
    return 200;
}

static void rcl_wait(int state) { for (int i = 0; i < 400 && (recall.build >= 0 || recall.st.state != state); i++) frame(60); if (recall.st.state != state) printf("recall: state %d, %s\n", recall.st.state, recall.st.error ? recall.st.error : ""); assert(recall.st.state == state); frame(400); }
/* the same with the waits between two requests real ones */
static void rcl_wait_real(int state) { uint64_t t = e_ms(); while (e_ms() - t < 20000 && (recall.build >= 0 || recall.st.state != state)) { usleep(3000); frame(20); } assert(recall.st.state == state); frame(400); }
static void rcl_tap(int src) { lv_obj_send_event(recall.row[src], LV_EVENT_CLICKED, NULL); }
static void rcl_press(const char *label)
{
    lv_obj_t *l = find_label(acts, label);
    assert(l && acts_open_now);
    lv_obj_send_event(lv_obj_get_parent(l), LV_EVENT_CLICKED, NULL);
}
static const char *rcl_line(int src) { if (!recall.row[src]) return ""; return lv_label_get_text(lv_obj_get_child(recall.row[src], 1)); }
static void rcl_home(void) { acts_close(); frame(400); while (npages > 1) { page_pop(); frame(300); } pop_hide_now(); nbanner_hide_now(); }
static void rcl_log(int first, int n)
{
    FILE *f = fopen(RCL_LOG, "ab");
    assert(f);
    if (!ftell(f)) fputs(SL_SCROB_LOG_HEADER, f);
    for (int i = 0; i < n; i++)
    {
        int t = first + i;
        struct sl_listen l = { .when = RCL_AT(t), .secs = 200, .track = 1 };
        char b[600];
        sl_scrob_clean(l.artist, sizeof l.artist, sl_track_artist(t));
        sl_scrob_clean(l.title, sizeof l.title, sl_lib.tracks[t].title);
        sl_scrob_clean(l.album, sizeof l.album, sl_lib.albums[sl_lib.tracks[t].album].title);
        assert(sl_scrob_log_line(b, sizeof b, &l));
        fputs(b, f);
    }
    fclose(f);
    fake_put(RC_LOG, "x", 1);
}
/* a history the card move set aside, on both cards: one play two hours old of a song long gone, then n of the
 * history's own five */
static void rcl_older(int own, bool lost)
{
    uint32_t magic = SL_HIST_MAGIC;
    struct sl_play p[6];
    int n = 0;
    if (lost) p[n++] = (struct sl_play){ rcl_now - 7200, 0xdead01, 45000 };
    for (int i = 0; i < own; i++) p[n++] = (struct sl_play){ rcl_now - 3600 + 400u * (uint32_t)i, sl_track_hist_hash(i), 60000 };
    FILE *f = fopen(RCL_HIST ".older1", "wb");
    assert(f && fwrite(&magic, 4, 1, f) == 1 && (int)fwrite(p, sizeof *p, (size_t)n, f) == n);
    fclose(f);
    fake_put(HIST_FILE ".older1", "x", 1);
}
static void rcl_older_none(void) { remove(HIST_FILE ".older1"); unlink(RCL_HIST ".older1"); }
/* everything in the sheet is inside it and the sheet inside the screen */
static int rcl_misfits;
static void rcl_signed_in(void) { scr_st.lfm_keyless = false; scr_st.lfm = SL_LFM_IN; snprintf(scr_st.lfm_user, sizeof scr_st.lfm_user, "listener"); }   /* for the pictures */
static void rcl_sheet_fits(int lang)
{
    lv_area_t sa;
    lv_obj_update_layout(acts); lv_obj_get_coords(acts, &sa);
    assert(sa.y1 >= 0 && sa.y2 <= H && sa.x1 >= 0 && sa.x2 <= W);
    lv_obj_t *st[256]; int sp = 0;
    for (st[sp++] = acts; sp; )
    {
        lv_obj_t *o = st[--sp];
        for (uint32_t i = 0; i < lv_obj_get_child_count(o) && sp < 255; i++) st[sp++] = lv_obj_get_child(o, i);
        if (!lv_obj_check_type(o, &lv_label_class)) continue;
        lv_area_t la; lv_obj_get_coords(o, &la);
        const char *t = lv_label_get_text(o);
        size_t n = strlen(t);
        bool cut = lv_label_get_long_mode(o) == LV_LABEL_LONG_DOT && n > 3 && !strcmp(t + n - 3, "...");
        if (cut || la.x1 < sa.x1 || la.x2 > sa.x2 || la.y1 < sa.y1 || la.y2 > sa.y2) { printf("lost plays, language %d: '%s' does not fit\n", lang, t); rcl_misfits++; }
    }
}

static void recall_page_tests(void)
{
    rcl_now = (uint32_t)time(NULL);
    assert(!system("mkdir -p " SIM_ROOT "/.rockbox/gabagool && rm -f " RCL_LOG " " RCL_HIST "* " SIM_ROOT "/.rockbox/gabagool/listenbrainz.token"));
    remove(RC_LOG);
    rcl_home();
    e_lfm_begin(); lff_approve_after = 0; lff_bad_sig = 0; lbf_answer = 200;
    global_settings.sloppy_listenbrainz = 0;
    int (*kept)(struct sl_net_req *) = sl_net_req_fake;
    sl_net_req_fake = rcl_fake; sl_recall_gap_ms = 0; rcl_req = rcl_fail = rcl_lost = rcl_busy = 0;
    rcl_hist_new();

    /* found by search, and the row on the Scrobbling page */
    settings_search_page(); for (int i = 0; i < 12; i++) frame(40); frame(300);
    for (const char *c = "LOST PLAYS"; *c; c++) sq_add((char[]){ *c, 0 });
    frame(300);
    lv_obj_t *hit = find_label(sq_body, "Bring back lost plays");
    assert(hit);
    lv_obj_send_event(lv_obj_get_parent(hit), LV_EVENT_CLICKED, NULL); frame(500);
    assert(recall.page && pages[npages - 1] == recall.page);
    rcl_home(); assert(!recall.page);
    scr_page(); frame(400);
    hit = find_label(scr_page_obj, "Bring back lost plays");
    assert(hit && has_text(scr_page_obj, RCL_LFM ? "From your card, Last.fm or ListenBrainz" : "From your card or ListenBrainz"));
    lv_obj_scroll_to_view_recursive(lv_obj_get_parent(hit), LV_ANIM_OFF); frame(300);
    shot("recall-scrobbling.ppm");
    lv_obj_send_event(lv_obj_get_parent(hit), LV_EVENT_CLICKED, NULL); frame(500);
    assert(pages[npages - 1] == recall.page);

    /* nothing to look in: each says so, or leads to its sign-in; nothing is asked of anyone */
    assert(!strcmp(rcl_line(0), "No .scrobbler.log on this card") && !strcmp(rcl_line(1), RCL_LFM ? "Not signed in" : "") && !strcmp(rcl_line(2), "Not signed in"));
    assert(!recall.row[SL_RECALL_LASTFM] == !RCL_LFM && !has_text(recall.page, "Powered by AudioScrobbler and Last.fm") == !RCL_LFM);
    assert(!!find_label(recall.page, "Last.fm") == RCL_LFM);
    shot("recall-empty.ppm");
    rcl_tap(SL_RECALL_CARD); frame(200); assert(recall.build < 0 && recall.st.state == SL_RECALL_IDLE);
    if (RCL_LFM) { rcl_tap(SL_RECALL_LASTFM); frame(400); assert(lfm_page_obj && pages[npages - 1] == lfm_page_obj); }
    else lfm_page();                     /* scrobbling to Last.fm stays: signed in, and still not looked in */
    for (int i = 0; i < 6; i++) { scr_poll(); frame(100); }
    page_pop(); frame(400);
    rcl_tap(SL_RECALL_LISTENBRAINZ); frame(400); assert(pages[npages - 1] != recall.page);
    sl_net_scrobble_token("good-token-1234"); sl_net_scrobble_test(); scr_poll();
    page_pop(); frame(400); pop_hide_now(); nbanner_hide_now();
    assert(!rcl_req && scr_st.lfm == SL_LFM_IN && !strcmp(rcl_line(1), RCL_LFM ? "Signed in as zoe" : "") && !strcmp(rcl_line(2), "Signed in as zoe"));

    /* the card: counted, asked, "Not now" writes nothing, "Add" adds, and again there is nothing */
    rcl_log(0, 3);
    page_pop(); frame(400); recall_page(); frame(500);
    assert(!strcmp(rcl_line(0), "Tap to look"));
    rcl_tap(SL_RECALL_CARD); assert(!strcmp(rcl_line(0), "Looking\xe2\x80\xa6"));
    rcl_wait(SL_RECALL_FOUND);
    assert(recall.st.found == 3 && acts_open_now && has_text(acts, "3 plays found") && !has_text(acts, "other devices") && !has_text(acts, "If you got this player"));
    char days[128];
    assert(recall.st.from == RCL_AT(0) && recall.st.to == RCL_AT(2)); recall_dates(days, sizeof days); assert(has_text(acts, days));
    assert(lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN));
    rcl_press("Not now"); frame(500);
    assert(rcl_hist_in() == 5 && !strcmp(rcl_line(0), "3 plays found") && !acts_open_now);
    shot("recall-page.ppm");
    rcl_tap(SL_RECALL_CARD); frame(500); shot("recall-found.ppm"); rcl_press("Add"); rcl_wait(SL_RECALL_ADDED);
    assert(recall.st.added == 3 && rcl_hist_in() == 8 && !strcmp(rcl_line(0), "3 plays added"));
    pop_hide_now(); nbanner_hide_now();
    rcl_tap(SL_RECALL_CARD); rcl_wait(SL_RECALL_FOUND);
    assert(!recall.st.found && !acts_open_now && !strcmp(rcl_line(0), "Nothing new to add") && rcl_hist_in() == 8);

    /* out again: asked first, only those three, a song played since stays; and in once more */
    assert(!lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN) && has_text(recall.undo_row, "3 plays added"));
    lv_obj_send_event(recall.undo_row, LV_EVENT_CLICKED, NULL); frame(500);
    assert(has_text(acts, "Take out the plays you added?")); shot("recall-undo.ppm");
    rcl_press("Not now"); frame(500); assert(rcl_hist_in() == 8);
    hist_append(&(struct sl_play){ rcl_now - 5, sl_track_hist_hash(7), 60000 }); rcl_hist_out();
    lv_obj_send_event(recall.undo_row, LV_EVENT_CLICKED, NULL); frame(500);
    rcl_press("Take them out"); rcl_wait(SL_RECALL_REMOVED);
    assert(recall.st.removed == 3 && rcl_hist_in() == 6 && lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN) && !strcmp(rcl_line(0), "Tap to look"));
    pop_hide_now(); nbanner_hide_now();
    page_pop(); frame(400); recall_page(); frame(500); assert(lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN));
    rcl_tap(SL_RECALL_CARD); rcl_wait(SL_RECALL_FOUND); assert(recall.st.found == 3);
    rcl_press("Add"); rcl_wait(SL_RECALL_ADDED); assert(rcl_hist_in() == 9 && !lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN));
    pop_hide_now(); nbanner_hide_now();

    /* no log, but a history the card move set aside: its play of a song no longer here comes back, once. A
     * copy whose plays are all in the history has nothing to add */
    page_pop(); frame(400);
    unlink(RCL_LOG); remove(RC_LOG); rcl_hist_new(); rcl_older(5, true);
    recall_page(); frame(500);
    assert(!strcmp(rcl_line(0), "Tap to look"));
    rcl_tap(SL_RECALL_CARD); rcl_wait(SL_RECALL_FOUND);
    assert(recall.st.found == 1 && !recall.st.unknown && has_text(acts, "1 play found"));
    rcl_press("Add"); rcl_wait(SL_RECALL_ADDED); assert(recall.st.added == 1 && rcl_hist_in() == 6);
    pop_hide_now(); nbanner_hide_now();
    rcl_tap(SL_RECALL_CARD); rcl_wait(SL_RECALL_FOUND);
    assert(!recall.st.found && !acts_open_now && !strcmp(rcl_line(0), "Nothing new to add") && rcl_hist_in() == 6);
    rcl_older_none();
    page_pop(); frame(400); rcl_log(0, 3); recall_page(); frame(500);

    /* Last.fm, on two pages, the server stumbling first: only songs older than the oldest play there is */
    if (RCL_LFM)
    {
    rcl_hist_new(); rcl_req = 0; rcl_fail = 2;
    rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FOUND);
    assert(rcl_req == 4 && recall.st.found == RCL_HEARD && has_text(acts, "other devices") && has_text(acts, "If you got this player after these dates"));
    assert(!strncmp(rcl_ua, "GabagoolOS/" SL_VERSION " ( https://", 20));
    shot("recall-lastfm.ppm");
    rcl_press("Add"); rcl_wait(SL_RECALL_ADDED);
    assert(recall.st.added == RCL_HEARD && rcl_hist_in() == 5 + RCL_HEARD);
    rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FOUND);
    assert(!recall.st.found && rcl_hist_in() == 5 + RCL_HEARD);
    struct hist_view *v = hist_view_load();              /* the screens read them */
    assert(v && v->n == 5 + RCL_HEARD && v->count[0] == 2 && v->first_when == RCL_AT(0));
    hist_view_free(v);
    pop_hide_now(); nbanner_hide_now();
    /* too many requests: the page is asked for again after a wait, and given up after three */
    rcl_hist_new(); rcl_req = 0; rcl_busy = 1;
    rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FOUND); assert(rcl_req == 3 && recall.st.found == RCL_HEARD);
    rcl_press("Not now"); frame(500);
    page_pop(); frame(400); recall_page(); frame(500);
    rcl_req = 0; rcl_busy = 99;
    rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FAILED); assert(rcl_req == 4 && !strcmp(rcl_line(1), "Last.fm did not answer") && rcl_hist_in() == 5);
    rcl_busy = 0;
    /* a long profile: fifty pages, and it says so */
    rcl_hist_new(); rcl_req = 0; rcl_long = 1;
    rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FOUND);
    assert(rcl_req == 50 && recall.st.cut && recall.st.found == RCL_HEARD && has_text(acts, "Only the newest 10,000 checked"));
    rcl_long = 0; rcl_press("Not now"); frame(500);
    page_pop(); frame(400); recall_page(); frame(500);
    /* the waits: never two requests closer than the gap, looking again right after giving up included; after
     * the last refusal for asking too often a new look waits for as long as the next try would have */
    sl_recall_gap_ms = 100; rcl_last = 0; rcl_close = UINT64_MAX;
    for (int i = 0; i < 4; i++)
    {
        rcl_req = 0; rcl_tap(SL_RECALL_LASTFM);
        for (uint64_t t = e_ms(); !rcl_req && e_ms() - t < 5000; ) { usleep(1000); frame(20); }
        if (!rcl_req) printf("lost plays: look %d asked for nothing, state %d\n", i, recall.st.state);
        assert(rcl_req);
        page_pop(); frame(400); recall_page(); frame(500);
    }
    rcl_tap(SL_RECALL_LASTFM); rcl_wait_real(SL_RECALL_FOUND); rcl_press("Not now"); frame(500);
    printf("lost plays: requests at least %u ms apart, 100 asked for\n", (unsigned)rcl_close);
    assert(rcl_close >= 100);
    sl_recall_gap_ms = 10; rcl_busy = 99;
    page_pop(); frame(400); recall_page(); frame(500);
    rcl_tap(SL_RECALL_LASTFM); rcl_wait_real(SL_RECALL_FAILED);
    uint64_t refused = rcl_last;
    rcl_busy = 0; rcl_req = 0;
    rcl_tap(SL_RECALL_LASTFM); rcl_wait_real(SL_RECALL_FOUND); rcl_press("Not now"); frame(500);
    printf("lost plays: asked again %u ms after the last refusal, 600 asked for\n", (unsigned)(rcl_first - refused));
    assert(rcl_first - refused >= 600);
    sl_recall_gap_ms = 0;
    }
    else                                 /* asked for all the same: nothing is requested */
    {
        rcl_hist_new(); rcl_req = 0;
        sl_net_recall_look(SL_RECALL_LASTFM, malloc(sizeof(struct sl_hr_song)), 1); frame(1000);
        assert(!rcl_req && recall.st.state != SL_RECALL_LOOKING);
    }

    /* ListenBrainz: what this player sent, not another's, not from before there was a history here */
    rcl_hist_new(); rcl_req = 0;
    rcl_tap(SL_RECALL_LISTENBRAINZ); rcl_wait(SL_RECALL_FOUND);
    assert(recall.st.found == RCL_HEARD - 2 && recall.st.unknown == 1 && has_text(acts, "Not in your library now: 1") && rcl_req >= 3);
    rcl_press("Add"); rcl_wait(SL_RECALL_ADDED);
    assert(rcl_hist_in() == 5 + RCL_HEARD - 2);
    rcl_tap(SL_RECALL_LISTENBRAINZ); rcl_wait(SL_RECALL_FOUND); assert(!recall.st.found && rcl_hist_in() == 5 + RCL_HEARD - 2);
    pop_hide_now(); nbanner_hide_now();

    /* a profile with more than it is asked for: ten pages, and it says so */
    rcl_hist_new(); rcl_req = 0; rcl_many = 1;
    rcl_tap(SL_RECALL_LISTENBRAINZ); rcl_wait(SL_RECALL_FOUND);
    assert(rcl_req == 10 && !recall.st.found && recall.st.cut && !strcmp(rcl_line(2), "Only the newest 10,000 checked"));
    rcl_many = 0;

    /* a server that stays down; a sign-in Last.fm ended; no Wi-Fi; the page left in the middle */
    rcl_hist_new(); rcl_fail = 99;
    rcl_tap(SL_RECALL_LISTENBRAINZ); rcl_wait(SL_RECALL_FAILED);
    assert(!strcmp(rcl_line(2), "ListenBrainz did not answer") && rcl_hist_in() == 5);
    rcl_fail = 0;
    if (RCL_LFM)
    {
        rcl_lost = 1;
        rcl_tap(SL_RECALL_LASTFM); rcl_wait(SL_RECALL_FAILED);
        assert(!strcmp(rcl_line(1), "Last.fm signed this player out") && scr_st.lfm == SL_LFM_LOST);
        rcl_lost = 0;
    }
    wf_st.connected = false; rcl_req = 0;
    rcl_tap(SL_RECALL_LISTENBRAINZ); frame(300); assert(!rcl_req && recall.build < 0);
    wf_st.connected = true;
    rcl_tap(SL_RECALL_CARD); page_pop(); frame(400); scr_poll();
    struct sl_recall_status s; sl_net_recall_status(&s);
    assert(!recall.page && recall.build < 0 && !recall.songs && s.state == SL_RECALL_IDLE);
    assert(!lbf_log_has("good-token") && !lbf_log_has("secretSESSION") && lbf_log_has("lost plays: 5 found") && lbf_log_has("lost plays: 7 found") == RCL_LFM);

    sl_net_scrobble_token(""); scr_poll();
    sl_net_req_fake = kept; sl_recall_gap_ms = 1000;
    rcl_home(); e_lfm_end();
    printf("PASS: lost plays: found by search and in Scrobbling; the card, Last.fm and ListenBrainz counted, then added on a yes, nothing twice; "
           "sign-ins, a server down, no Wi-Fi, the page left half way.\n");
}

/* no words on the page end in dots */
static void rcl_words_whole(lv_obj_t *o, int lang)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) rcl_words_whole(lv_obj_get_child(o, (int32_t)i), lang);
    if (!lv_obj_check_type(o, &lv_label_class)) return;
    const char *t = lv_label_get_text(o);
    size_t n = strlen(t);
    if (n > 3 && !strcmp(t + n - 3, "...")) { printf("lost plays, language %d: '%s' is cut\n", lang, t); rcl_misfits++; }
}
static void recall_gap(void) { recall_clear_ms = sl_ms() - 10001; }   /* ten seconds with no sheet up */
static void recall_question_tests(void)
{
    int asked0 = global_settings.sloppy_recall_asked, crash0 = global_settings.sloppy_crash_asked, kept0 = global_settings.sloppy_looks_kept;
    global_settings.sloppy_crash_asked = 1;
    rcl_home();
    /* nothing to look in: never asked */
    remove(RC_LOG); remove(ROCKBOX_DIR "/gabagool/lastfm.session"); remove(ROCKBOX_DIR "/gabagool/listenbrainz.token");
    global_settings.sloppy_recall_asked = 0; recall_tick();
    assert(global_settings.sloppy_recall_asked == 1 && !acts_open_now);
    fake_put(RC_LOG, "x", 1); recall_tick(); assert(!acts_open_now);
    /* a Last.fm sign-in alone is a place only when it is looked in */
    remove(RC_LOG); fake_put(ROCKBOX_DIR "/gabagool/lastfm.session", "x", 1);
    global_settings.sloppy_recall_asked = 0; recall_gap(); if (!acts_open_now) recall_tick();
    assert(global_settings.sloppy_recall_asked == 1 && acts_open_now == !!RCL_LFM);
    rcl_home(); remove(ROCKBOX_DIR "/gabagool/lastfm.session"); fake_put(RC_LOG, "x", 1);
    /* not over another page or before the question about reports is out of the way; then once */
    global_settings.sloppy_recall_asked = 0; global_settings.sloppy_crash_asked = 0; recall_tick(); assert(!acts_open_now);
    global_settings.sloppy_crash_asked = 1; recall_tick(); assert(!acts_open_now);      /* not on its heels either */
    recall_gap(); if (!acts_open_now) recall_tick();
    assert(acts_open_now && global_settings.sloppy_recall_asked == 1 && has_text(acts, "Missing some of your plays?"));
    frame(500); shot("recall-ask.ppm");
    rcl_press("No thanks"); frame(600); assert(npages == 1 && !acts_open_now);
    recall_gap(); recall_tick(); assert(!acts_open_now);
    global_settings.sloppy_recall_asked = 0; recall_tick(); assert(acts_open_now);
    frame(500); rcl_press("Take a look"); frame(600); assert(recall.page && pages[npages - 1] == recall.page && !acts_open_now);
    rcl_home();
    /* only a history set aside: a question when it has a play the history lacks, silence after a join that worked */
    remove(RC_LOG);
    for (int lost = 0; lost < 2; lost++)
    {
        rcl_hist_new(); rcl_older(5, lost);
        global_settings.sloppy_recall_asked = 0; recall_check = RC_UNCHECKED; recall_gap(); recall_tick();
        assert(!acts_open_now && recall_check == RC_CHECKING && !global_settings.sloppy_recall_asked);
        for (int i = 0; i < 50 && !global_settings.sloppy_recall_asked; i++) { scr_poll(); recall_tick(); frame(60); }
        assert(global_settings.sloppy_recall_asked == 1 && acts_open_now == lost && rcl_hist_in() == 5);
        rcl_home(); recall_gap(); recall_tick(); assert(!acts_open_now);
        struct sl_recall_status s; sl_net_recall_status(&s); assert(s.state == SL_RECALL_IDLE);
    }
    rcl_older_none(); fake_put(RC_LOG, "x", 1); recall_check = RC_UNCHECKED;
    /* a new player, "Reset all settings" and the setting's way to the card and back */
    int f = fake_find(CONFIGFILE);
    if (f >= 0) fake_hide(f, true);
    global_settings.sloppy_looks_kept = global_settings.sloppy_recall_asked = 0;
    struct user_settings gs = global_settings;
    sl_looks_keep(); assert(global_settings.sloppy_recall_asked == 1);
    global_settings = gs; global_settings.sloppy_looks_kept = kept0;
    if (f >= 0) { int g = fake_find(CONFIGFILE); if (g >= 0) fake_hide(g, false); fake_hide(f, false); }

    /* every language at the biggest text: the question, the page and its sheet */
    int step0 = sl_text_step, size0 = global_settings.sloppy_text_size, lang0 = global_settings.sloppy_language;
    for (int lang = 0; lang <= SL_LANG_LAST; lang++)
    {
        global_settings.sloppy_language = lang; sl_text_step = 3; global_settings.sloppy_text_size = 3;
        appearance_reload((void *)2); frame(700); rcl_home();
        global_settings.sloppy_recall_asked = 0; recall_gap(); if (!acts_open_now) recall_tick();
        assert(acts_open_now); frame(600); rcl_sheet_fits(lang);
        if (lang == 4) shot("recall-ask-he-largest.ppm");
        if (lang == 3) shot("recall-ask-de-largest.ppm");
        if (lang == 12) shot("recall-ask-ru-largest.ppm");
        rcl_home(); recall_page(); frame(500); rcl_words_whole(recall.page, lang);
        lv_timer_pause(recall.timer);
        recall.st = (struct sl_recall_status){ .state = SL_RECALL_FAILED, .src = SL_RECALL_CARD, .error = "Card full. Nothing was added" };
        recall_refresh(); frame(100); rcl_words_whole(recall.page, lang);
        if (lang == 0) shot("recall-page-full-card-largest.ppm");
        for (int k = 0; k < 2; k++)          /* a long history found, then added */
        {
            recall.st = (struct sl_recall_status){ .state = k ? SL_RECALL_ADDED : SL_RECALL_FOUND, .src = SL_RECALL_CARD, .found = 12480, .added = k ? 12480 : 0 };
            recall_refresh(); frame(100); rcl_words_whole(recall.page, lang);
        }
        recall.st = (struct sl_recall_status){ .state = SL_RECALL_FOUND, .src = SL_RECALL_LISTENBRAINZ, .cut = true };
        recall_refresh(); frame(100); rcl_words_whole(recall.page, lang);
        recall.st = (struct sl_recall_status){ 0 }; recall_refresh();
        recall.st = (struct sl_recall_status){ .state = SL_RECALL_REMOVING }; recall.added = 1248; recall_refresh(); frame(100); rcl_words_whole(recall.page, lang);
        recall.st = (struct sl_recall_status){ 0 }; recall_refresh(); frame(100); rcl_words_whole(recall.page, lang);
        if (lang == 4 && RCL_LFM) { rcl_signed_in(); recall_refresh(); }
        recall_undo_sheet(); frame(600); rcl_sheet_fits(lang);
        if (lang == 4) shot("recall-undo-he-largest.ppm");
        if (lang == 3) shot("recall-undo-de-largest.ppm");
        acts_close(); frame(400);
        if (lang == 4) shot("recall-page-he-largest.ppm");
        lv_timer_resume(recall.timer);
        if (lang == 3) shot("recall-page-de-largest.ppm");
        recall.st.src = RCL_LFM ? SL_RECALL_LASTFM : SL_RECALL_CARD; recall.st.found = 1248; recall.st.unknown = 36; recall.st.cut = true;
        recall.st.from = rcl_now - 400 * 86400; recall.st.to = rcl_now - 3 * 86400;      /* two years: the longest */
        recall_sheet(); frame(600); rcl_sheet_fits(lang);
        if (lang == 4)                       /* as it can really be: nothing is looked for before 1 September 2026 */
        {
            acts_close(); frame(400);
            lv_timer_pause(recall.timer);
            recall.st = (struct sl_recall_status){ .state = SL_RECALL_FOUND, .src = RCL_LFM ? SL_RECALL_LASTFM : SL_RECALL_CARD, .found = 1248, .unknown = 36,
                                                   .from = (uint32_t)hist_clock() - 20 * 86400, .to = (uint32_t)hist_clock() - 5 * 86400 };
            if (RCL_LFM) rcl_signed_in();
            recall_refresh();
            recall_sheet(); frame(600); shot("recall-found-he-largest.ppm");
        }
        acts_close(); scr_page(); frame(500);
        lv_obj_t *row = find_label(scr_page_obj, sl_tr("Bring back lost plays"));
        if (lang == 5) rcl_words_whole(scr_page_obj, lang);   /* Arabic is shaped on its label: not found by its letters */
        else if (row) rcl_words_whole(lv_obj_get_parent(row), lang);
        else { printf("lost plays, language %d: the row's name is cut\n", lang); rcl_misfits++; }
        rcl_home();
    }
    assert(!rcl_misfits);
    global_settings.sloppy_language = lang0; sl_text_step = step0; global_settings.sloppy_text_size = size0;
    global_settings.sloppy_recall_asked = asked0; global_settings.sloppy_crash_asked = crash0;
    remove(RC_LOG);
    assert(!system("rm -f " RCL_LOG " " RCL_HIST "*"));
    appearance_reload((void *)2); frame(700); rcl_home();
    printf("PASS: lost plays: asked once at the first start after updating, only with a place to look in, never a new player; it fits in every language at the largest text.\n");
}
/* for the audit: 0 found on the card, 1 the sheet that asks, 2 the question at the first start, 3 the sheet to take them out */
static void rcl_au_page(int which)
{
    if (which == 2) { recall_question(); return; }
    recall_page();
    lv_timer_pause(recall.timer);        /* what it shows is set here */
    recall.on_card = true;
    recall.st = (struct sl_recall_status){ .state = SL_RECALL_FOUND, .src = which && RCL_LFM ? SL_RECALL_LASTFM : SL_RECALL_CARD, .found = 1248, .unknown = 36 };
    recall.st.from = (uint32_t)hist_clock() - 20 * 86400; recall.st.to = (uint32_t)hist_clock() - 5 * 86400;
    recall.added = which == 1 ? 0 : 1248;
    if (which != 1) { recall.st.src = SL_RECALL_CARD; recall.st.state = SL_RECALL_ADDED; recall.st.added = 1248; }
    if (RCL_LFM) rcl_signed_in();
    recall_refresh();
    if (which == 3) recall_undo_sheet();
    else if (which) recall_sheet();
}
static void recall_tests(void)
{
    au_library();                        /* every song in a file of its own: the suite's 10,000 share names */
    int lib0 = lib_state;
    bool wifi0 = wf_st.connected;
    static uint8_t hist0[1 << 20];       /* the suite's own history, back after */
    int f = open(HIST_FILE, O_RDONLY);
    ssize_t n0 = f >= 0 ? read(f, hist0, sizeof hist0) : -1;
    if (f >= 0) close(f);
    lib_state = SL_LIB_READY;
    recall_page_tests();
    recall_question_tests();
    lib_state = lib0;
    wf_st.connected = wifi0; sl_net_scrobble_online(wifi0);
    remove(HIST_FILE);
    if (n0 >= 0) fake_put(HIST_FILE, hist0, (size_t)n0);
    hist_recent_n = -1;
    recall.st = (struct sl_recall_status){ 0 };
    au_library_done();
}
/* SLOPPY_RECALL_SHOTS=<dir>: the row, the page, the sheet and the question, dark, light and Zule */
static void recall_shots(const char *dir)
{
    static const struct { int look; const char *name; } lk[] = { { 0, "dark" }, { 1, "light" }, { 6, "zule" } };
    char p[400];
    au_library();
    lib_state = SL_LIB_READY;
    snprintf(p, sizeof p, "mkdir -p '%s'", dir); assert(!system(p));
    for (int i = 0; i < 3; i++)
    {
        au_apply(lk[i].look, 0, 0); rcl_home();
        scr_page(); frame(500);
        lv_obj_scroll_by(lv_obj_get_child(scr_page_obj, 1), 0, -2000, LV_ANIM_OFF);
        lv_obj_t *l = find_label(scr_page_obj, lk[i].look == 6 ? "BRING BACK LOST PLAYS" : "Bring back lost plays");
        if (l) lv_obj_scroll_to_view_recursive(lv_obj_get_parent(l), LV_ANIM_OFF);
        frame(300); snprintf(p, sizeof p, "%s/scrobbling-%s.ppm", dir, lk[i].name); shot(p);
        rcl_home(); rcl_au_page(0); frame(500); snprintf(p, sizeof p, "%s/page-%s.ppm", dir, lk[i].name); shot(p);
        rcl_home(); rcl_au_page(1); frame(500); snprintf(p, sizeof p, "%s/sheet-%s.ppm", dir, lk[i].name); shot(p);
        rcl_home(); rcl_au_page(2); frame(500); snprintf(p, sizeof p, "%s/question-%s.ppm", dir, lk[i].name); shot(p);
        rcl_home(); rcl_au_page(3); frame(500); snprintf(p, sizeof p, "%s/undo-%s.ppm", dir, lk[i].name); shot(p);
        rcl_home();
    }
    au_library_done();
}
