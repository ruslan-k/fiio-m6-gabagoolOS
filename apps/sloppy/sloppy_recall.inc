/* "Bring back lost plays": listening history from the card (.scrobbler.log, and the histories the card move
 * set aside), Last.fm or ListenBrainz, for a history a
 * downgrade cut short. A place is counted first and asked about; nothing is ever added by itself, since
 * someone may have erased their history on purpose. The reading is the scrobbling worker's
 * (sloppy_recall_net.inc). Included by sloppy.c after the history. GPLv2+. */

#ifndef SL_CARD_ROOT
#define SL_CARD_ROOT ""                 /* the card is the R1's / */
#endif
#define RC_LOG SL_CARD_ROOT "/.scrobbler.log"
static struct {
    lv_obj_t *page, *row[SL_RECALL_SOURCES];
    lv_obj_t *undo, *undo_row;           /* "Take them out again", its group; hidden with nothing added */
    int added;                           /* the plays that can go out again */
    lv_timer_t *timer;
    struct sl_recall_status st;
    bool on_card, ask;                   /* on_card: there is something on the card to look in; ask: found plays the sheet hasn't come up for */
    int build;                           /* the place the song list is being made for, -1 none */
    struct sl_hr_song *songs;            /* that list, a slice at a time */
    int n, at;
    const struct sl_track *tracks;       /* the library it is made from */
} recall = { .build = -1 };

/* a history the card move set aside: plays.dat.older1 and on (sloppy_cardmove.h) */
static bool recall_older(void)
{
    char p[MAX_PATH];
    for (int i = 1; i < 10; i++)
    {
        snprintf(p, sizeof p, HIST_FILE ".older%d", i);
        if (file_exists(p)) return true;
    }
    return false;
}
static bool recall_on_card(void) { return file_exists(RC_LOG) || recall_older(); }

static void recall_build_drop(void) { free(recall.songs); recall.songs = NULL; recall.build = -1; }

static void recall_line(char *b, size_t n, int src)
{
    const struct sl_recall_status *s = &recall.st;
    const char *w = "";
    b[0] = '\0';
    if (recall.build == src) w = "Looking\xe2\x80\xa6";
    else if (s->state != SL_RECALL_IDLE && s->src == src && recall.build < 0) switch (s->state)
    {
    case SL_RECALL_LOOKING:
        if (s->checked) { char num[16]; snprintf(b, n, sl_tr("Checked: %s"), sl_fmt_count(num, sizeof num, s->checked)); return; }
        w = "Looking\xe2\x80\xa6";
        break;
    case SL_RECALL_FOUND:
        if (s->found) { sl_count(b, n, s->found, "%s play found", "%s plays found"); return; }
        if (s->no_log) w = "No .scrobbler.log on this card";
        else if (s->cut) w = "Only the newest 10,000 checked";
        else if (s->not_utc) w = "This log is from another player";
        else if (s->unknown) { char num[16]; snprintf(b, n, sl_tr("Not in your library now: %s"), sl_fmt_count(num, sizeof num, s->unknown)); return; }
        else w = "Nothing new to add";
        break;
    case SL_RECALL_ADDING: w = "Adding\xe2\x80\xa6"; break;
    case SL_RECALL_ADDED:
        if (s->added) { sl_count(b, n, s->added, "%s play added", "%s plays added"); return; }
        w = "Nothing new to add";
        break;
    default: w = s->error ? s->error : "Try again"; break;
    }
    else if (src == SL_RECALL_CARD) w = recall.on_card ? "Tap to look" : "No .scrobbler.log on this card";
    else if (src == SL_RECALL_LASTFM)
    {
        if (scr_st.lfm == SL_LFM_IN) { snprintf(b, n, "%s %s", sl_tr("Signed in as"), scr_st.lfm_user); return; }
        w = scr_st.lfm_keyless ? "Not in this build" : scr_st.lfm == SL_LFM_LOST ? "Sign in again" : "Not signed in";
    }
    else if (!scr_st.has_token) w = "Not signed in";
    else if (scr_st.token_bad) w = "Not accepted, enter it again";
    else if (scr_st.user[0]) { snprintf(b, n, "%s %s", sl_tr("Signed in as"), scr_st.user); return; }
    else w = "Token saved";
    snprintf(b, n, "%s", sl_tr(w));
}
static void recall_refresh(void)
{
    char b[128];
    for (int i = 0; recall.page && i < SL_RECALL_SOURCES; i++)
    {
        if (!recall.row[i]) continue;    /* Last.fm left out */
        recall_line(b, sizeof b, i);
        label_if_changed(lv_obj_get_child(recall.row[i], 1), b);
    }
    if (!recall.undo) return;
    if (recall.st.state == SL_RECALL_REMOVING) snprintf(b, sizeof b, "%s", sl_tr("Taking them out\xe2\x80\xa6"));
    else sl_count(b, sizeof b, recall.added, "%s play added", "%s plays added");
    label_if_changed(lv_obj_get_child(recall.undo_row, 1), b);
    bool none = !recall.added && recall.st.state != SL_RECALL_REMOVING;
    if (none != lv_obj_has_flag(recall.undo, LV_OBJ_FLAG_HIDDEN))
    {
        if (none) lv_obj_add_flag(recall.undo, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(recall.undo, LV_OBJ_FLAG_HIDDEN);
    }
}

static void recall_add_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (yes && recall.page && recall.st.state == SL_RECALL_FOUND) sl_net_recall_add();
}
static void recall_undo_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (!yes || !recall.page || recall.st.state == SL_RECALL_ADDING || recall.st.state == SL_RECALL_REMOVING) return;
    recall.ask = false;
    recall_build_drop();
    sl_net_recall_undo();
}
static void recall_undo_sheet(void)
{
    acts_begin();
    lyr_sheet_head("Take out the plays you added?", "Only the plays added here go. Songs you have played since stay in your listening history.");
    acts_row_cb(LV_SYMBOL_TRASH, "Take them out", recall_undo_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", recall_undo_cb, 0);
    acts_show();
}
static void recall_undo_row_cb(lv_event_t *e)
{
    (void)e;
    if (recall.added && recall.st.state != SL_RECALL_ADDING && recall.st.state != SL_RECALL_REMOVING) recall_undo_sheet();
}

/* "10 September", "10 September 2026": the day here a play began */
static void recall_day(char *b, size_t n, uint32_t when, bool year)
{
    static const char *const months[] = { "January", "February", "March", "April", "May", "June",
                                          "July", "August", "September", "October", "November", "December" };
    int y, m, d;
    sl_hist_date(when, &y, &m, &d, NULL);
    sl_date_dm(b, n, d, m - 1, months[m - 1], year ? y : 0);
}
/* when the found plays are from: "From 10 September to 4 December" */
static void recall_dates(char *b, size_t n)
{
    char from[48], to[48];
    int y0, y1, y2, m, d, m2, d2;
    sl_hist_date(recall.st.from, &y0, &m, &d, NULL);
    sl_hist_date(recall.st.to, &y1, &m2, &d2, NULL);
    bool day = y0 == y1 && m == m2 && d == d2;
    sl_hist_date(hist_clock(), &y2, &m, &d, NULL);
    recall_day(to, sizeof to, recall.st.to, y1 != y2 || y0 != y1);
    if (day) { snprintf(b, n, "%s", to); return; }
    recall_day(from, sizeof from, recall.st.from, y0 != y1);
    snprintf(b, n, sl_tr("From %s to %s"), from, to);
}
static void recall_sheet(void)
{
    char head[64], line[900], num[16];
    line[0] = '\0';
    if (recall.st.from) { recall_dates(line, sizeof line); snprintf(line + strlen(line), sizeof line - strlen(line), "\n"); }
    size_t o = strlen(line);
    o += (size_t)snprintf(line + o, sizeof line - o, "%s", sl_tr("Add them to your listening history?"));
    if (recall.st.src == SL_RECALL_LASTFM && o < sizeof line)
        o += (size_t)snprintf(line + o, sizeof line - o, " %s", sl_tr("Songs you played on other devices are counted too, when they are in your library."));
    if (recall.st.src == SL_RECALL_LASTFM && recall.st.from && o < sizeof line)   /* it doesn't say where a play was */
        o += (size_t)snprintf(line + o, sizeof line - o, " %s", sl_tr("If you got this player after these dates, they are not lost plays."));
    if (recall.st.unknown && o < sizeof line)
    {
        line[o++] = '\n';
        o += (size_t)snprintf(line + o, sizeof line - o, sl_tr("Not in your library now: %s"), sl_fmt_count(num, sizeof num, recall.st.unknown));
    }
    if (recall.st.cut && o < sizeof line) snprintf(line + o, sizeof line - o, "\n%s", sl_tr("Only the newest 10,000 checked"));
    acts_begin();
    lyr_sheet_head(sl_count(head, sizeof head, recall.st.found, "%s play found", "%s plays found"), line);
    acts_row_cb(LV_SYMBOL_PLUS, "Add", recall_add_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", recall_add_cb, 0);
    acts_show();
}

/* the library's songs as the worker looks them up, some milliseconds a tick: 70,000 take a while */
static void recall_build_step(void)
{
    if (!lib_ready() || recall.tracks != sl_lib.tracks || recall.n != sl_lib.n_tracks)
    {
        recall_build_drop();
        toast("Your library changed. Try again");
        return;
    }
    uint32_t t0 = sl_ms();
    while (recall.at < recall.n)
    {
        int t = recall.at++;
        const struct sl_track *tr = &sl_lib.tracks[t];
        recall.songs[t] = sl_hr_song(sl_track_artist(t), tr->title, sl_lib.albums[tr->album].title, sl_track_hist_hash(t), tr->len);
        if (!(recall.at & 63) && sl_ms() - t0 >= 8) return;
    }
    int src = recall.build;
    struct sl_hr_song *songs = recall.songs;
    recall.songs = NULL;
    recall.build = -1;
    recall.ask = true;
    sl_net_recall_look(src, songs, recall.n);
}
static void recall_poll(lv_timer_t *t)
{
    (void)t;
    if (recall.build >= 0) recall_build_step();
    scr_poll();
    struct sl_recall_status was = recall.st;
    sl_net_recall_status(&recall.st);
    if (was.state != SL_RECALL_ADDED && recall.st.state == SL_RECALL_ADDED)
    {
        char b[64];
        recall.on_card = recall_on_card();
        hist_recent_n = -1;              /* Up next's Earlier reads the history again */
        if (recall.st.added) toast(sl_count(b, sizeof b, recall.st.added, "%s play added", "%s plays added"));
        else toast("Nothing new to add");
    }
    if (was.state != recall.st.state && (recall.st.state == SL_RECALL_ADDED || recall.st.state == SL_RECALL_REMOVED || recall.st.state == SL_RECALL_FAILED))
        recall.added = sl_net_recall_added();
    if (was.state == SL_RECALL_REMOVING && recall.st.state == SL_RECALL_REMOVED)
    {
        char b[64];
        hist_recent_n = -1;
        toast(sl_count(b, sizeof b, recall.st.removed, "%s play taken out", "%s plays taken out"));
    }
    if (was.state == SL_RECALL_REMOVING && recall.st.state == SL_RECALL_FAILED && recall.st.error) toast_warn(recall.st.error);
    recall_refresh();
    if (recall.ask && recall.build < 0 && recall.st.state == SL_RECALL_FOUND && !acts_open_now && pages[npages - 1] == recall.page)
    {
        recall.ask = false;
        if (recall.st.found) recall_sheet();
    }
}

static void recall_source_cb(lv_event_t *e)
{
    int src = (int)(intptr_t)lv_event_get_user_data(e);
    const struct sl_recall_status *s = &recall.st;
    if (recall.build >= 0 || s->state == SL_RECALL_ADDING || s->state == SL_RECALL_REMOVING || (s->state == SL_RECALL_LOOKING && s->src == src)) return;
    if (s->state == SL_RECALL_FOUND && s->src == src && s->found) { recall_sheet(); return; }
    if (src == SL_RECALL_CARD && !(recall.on_card = recall_on_card())) { recall_refresh(); toast("No .scrobbler.log on this card"); return; }
    if (src == SL_RECALL_LASTFM && scr_st.lfm_keyless) { toast("This build has no Last.fm key"); return; }
    if (src == SL_RECALL_LASTFM && scr_st.lfm != SL_LFM_IN) { lfm_page(); return; }
    if (src == SL_RECALL_LISTENBRAINZ && (!scr_st.has_token || scr_st.token_bad)) { scr_token_page(); return; }
    if (src != SL_RECALL_CARD && !wf_st.connected) { toast("Join a Wi-Fi network first"); return; }
    if (!lib_ready()) { lib_state_toast(); return; }
    if (s->state == SL_RECALL_LOOKING) sl_net_recall_drop();   /* its song list goes before another is made */
    recall.n = sl_lib.n_tracks;
    recall.tracks = sl_lib.tracks;
    recall.at = 0;
    recall.songs = malloc((size_t)(recall.n ? recall.n : 1) * sizeof *recall.songs);
    if (!recall.songs) { toast_warn("Not enough memory"); return; }
    recall.build = src;
    recall_refresh();
}

static void recall_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != recall.page) return;
    lv_timer_delete(recall.timer);
    recall.page = recall.undo = recall.undo_row = NULL;
    recall.timer = NULL;
    recall.ask = false;
    recall_build_drop();
    if (recall.st.state != SL_RECALL_ADDING && recall.st.state != SL_RECALL_REMOVING) sl_net_recall_drop();   /* what was found, or the look, goes with the page */
}
static void recall_page(void)
{
    if (page_bring_back(recall.page)) return;
    lv_obj_t *p, *body = page_new("Bring back lost plays", &p);
    recall.page = p;
    lv_obj_add_event_cb(p, recall_deleted, LV_EVENT_DELETE, NULL);
    sl_net_scrobble_start();             /* the worker reads, and knows who is signed in */
    scr_on = true;
    scr_poll();
    recall.on_card = recall_on_card();
    sl_net_recall_status(&recall.st);
    lv_obj_t *c = set_group(body, "Look in");
    recall.row[SL_RECALL_CARD] = set_action_sub(c, LV_SYMBOL_DRIVE, 0x3aa856, "This card", "Tap to look", recall_source_cb, (void *)SL_RECALL_CARD);
    recall.row[SL_RECALL_LASTFM] = !SL_RECALL_LASTFM_ON ? NULL : set_action_sub(c, LV_SYMBOL_DOWNLOAD, 0xd51007, "Last.fm", "Not signed in", recall_source_cb, (void *)SL_RECALL_LASTFM);
    recall.row[SL_RECALL_LISTENBRAINZ] = set_action_sub(c, LV_SYMBOL_DOWNLOAD, 0xeb743b, "ListenBrainz", "Not signed in", recall_source_cb, (void *)SL_RECALL_LISTENBRAINZ);
    recall.added = sl_net_recall_added();
    recall.undo = set_group(body, NULL);
    recall.undo_row = set_action_sub(recall.undo, LV_SYMBOL_LOOP, 0x66738a, "Take them out again", "", recall_undo_row_cb, NULL);
    lv_obj_add_flag(recall.undo, LV_OBJ_FLAG_HIDDEN);
    char note[400];
    snprintf(note, sizeof note, "%s %s", sl_tr("You see how many plays were found before anything is added."), sl_tr("Plays you already have are never counted twice."));
    opt_note(body, note);
    if (SL_RECALL_LASTFM_ON) opt_note(body, "Powered by AudioScrobbler and Last.fm");
    recall.timer = lv_timer_create(recall_poll, 60, NULL);
    recall_refresh();
    page_push(p);
}
static void recall_open_cb(lv_event_t *e) { (void)e; recall_page(); }

/* Once, at the first start of a version that has it, and only for someone updating with a place to look
 * in. A history set aside is one only with plays the history lacks (after a join that worked it has none):
 * the worker finds out. A new player is told by sl_looks_keep. Whatever the answer, it is never asked again. */
static void recall_ask_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (yes) recall_page();
}
static void recall_question(void)
{
    acts_begin();
    lyr_sheet_head("Missing some of your plays?", SL_RECALL_LASTFM_ON ?
                   "Going back to an older version and then updating again could cut your listening history short. "
                   "GabagoolOS can look for the lost plays on your card, on Last.fm or on ListenBrainz. You can also do it later in Settings > Accounts." :
                   "Going back to an older version and then updating again could cut your listening history short. "
                   "GabagoolOS can look for the lost plays on your card or on ListenBrainz. You can also do it later in Settings > Accounts.");
    acts_row_cb(LV_SYMBOL_REFRESH, "Take a look", recall_ask_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "No thanks", recall_ask_cb, 0);
    acts_show();
}
static enum { RC_UNCHECKED, RC_CHECKING, RC_CHECKED } recall_check;   /* the worker, through what the card move set aside */
static uint32_t recall_clear_ms;         /* since when no sheet is up: not right after another question */
static void recall_tick(void)
{
    if (global_settings.sloppy_recall_asked) return;
    if (acts_open_now || !global_settings.sloppy_crash_asked) { recall_clear_ms = sl_ms(); return; }
    if (npages != 1 || lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN) || wallpaper_screen_dark || sl_power_hides_ui() ||
        overlay_visible() || qp_is_visible() || sl_ms() < 15000 || (recall_clear_ms && sl_ms() - recall_clear_ms < 10000) || !lib_ready())
        return;
    if (recall_check == RC_CHECKING)
    {
        struct sl_recall_status s;
        sl_net_recall_status(&s);
        if (s.state == SL_RECALL_LOOKING || s.state == SL_RECALL_ADDING) return;
        recall_check = RC_CHECKED;
        sl_net_recall_drop();
        if (s.state != SL_RECALL_FOUND) return;       /* the card was busy, say: at the next start */
        global_settings.sloppy_recall_asked = 1;
        settings_save();
        if (s.found) recall_question();
        return;
    }
    if (recall_check == RC_CHECKED) return;
    bool place = file_exists(RC_LOG) || file_exists(ROCKBOX_DIR "/gabagool/listenbrainz.token") ||
                 (SL_RECALL_LASTFM_ON && file_exists(ROCKBOX_DIR "/gabagool/lastfm.session"));
    if (!place && recall_older())
    {
        sl_net_scrobble_start();
        scr_on = true;
        recall_check = RC_CHECKING;
        sl_net_recall_look(SL_RECALL_CARD, NULL, 0);
        return;
    }
    global_settings.sloppy_recall_asked = 1;
    settings_save();
    if (place) recall_question();
}
