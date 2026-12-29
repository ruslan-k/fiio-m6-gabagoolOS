/* "Bring back lost plays": the plays .scrobbler.log, the histories set aside, Last.fm and ListenBrainz have and the history has not,
 * counted, then added when the owner says so. Included by sloppy_net.c: it runs on the scrobbling worker,
 * a page of a service at a time, so listens are still written down meanwhile. GPLv2+. */
#include "sloppy_histrecover.h"
#include "sloppy_recall_state.h"

#define RC_HISTORY  SL_CAST_DIR "/plays.dat"
#define RC_UA       "GabagoolOS/" SL_VERSION " ( https://github.com/SmallGaps/gabagoolOS )"
#define RC_LB_COUNT 1000                 /* ListenBrainz: listens in a page, and pages: it asks players not to */
#define RC_LB_PAGES 10                   /* walk a whole profile (its docs: up to about ten pages) */
#define RC_LFM_COUNT 200
#define RC_LFM_PAGES 50                  /* 10,000 plays too */
#define RC_TRIES    3
#define RC_WAIT_MAX (15u * (RC_TRIES + 1))   /* gaps, after the last of the refusals for asking too often */

enum { RC_REQ_NONE, RC_REQ_LOOK, RC_REQ_ADD, RC_REQ_DROP, RC_REQ_UNDO };
unsigned sl_recall_gap_ms = 1000;       /* between two requests to a service (the tests don't wait) */
static struct {                          /* shared, with scr_lock held */
    int req, src;
    struct sl_hr_song *songs;            /* a new look's, until the worker has them */
    int n_songs;
    struct sl_recall_status st;
} rc;
static volatile bool rc_stop;            /* the look is given up: its request ends */
static struct {                          /* the worker's own */
    bool looking, cut;
    int src, page, tries;
    struct sl_hr_look look;
    uint32_t next_ms, max_ts;
    uint32_t free_ms[SL_RECALL_LISTENBRAINZ + 1];   /* when a service may be asked again: a new look waits as well */
} rw;

static pthread_mutex_t rc_history = PTHREAD_MUTEX_INITIALIZER;
void sl_net_history_lock(bool on) { if (on) pthread_mutex_lock(&rc_history); else pthread_mutex_unlock(&rc_history); }

static void rc_free(void)
{
    free(rw.look.songs);
    rw.look.songs = NULL;
    sl_hr_end(&rw.look);
    rw.looking = false;
}
static void rc_state(int state, const char *error)
{
    pthread_mutex_lock(&scr_lock);
    if (rc.req == RC_REQ_LOOK || rc.req == RC_REQ_DROP || rc.req == RC_REQ_UNDO) { pthread_mutex_unlock(&scr_lock); return; }   /* the next look's by now */
    rc.st.state = state;
    rc.st.error = error;
    rc.st.checked = rw.look.r.lines;
    rc.st.unknown = rw.look.r.unknown;
    rc.st.not_utc = rw.look.r.not_utc;
    rc.st.no_log = rw.look.r.no_log;
    rc.st.cut = rw.cut;
    if (state == SL_RECALL_FOUND && (rc.st.found = rw.look.n_add) > 0)
    {
        int k = 0;                                     /* by time, from sl_hr_found; an unset clock says no day */
        while (k < rw.look.n_add && rw.look.add[k].when < SL_HIST_VALID_CLOCK) k++;
        rc.st.from = k < rw.look.n_add ? rw.look.add[k].when : 0;
        rc.st.to = rw.look.add[rw.look.n_add - 1].when;
    }
    pthread_mutex_unlock(&scr_lock);
}
static void rc_fail(const char *error)
{
    scr_say("lost plays: %s", rc_stop ? "given up" : error);
    rc_state(rc_stop ? SL_RECALL_IDLE : SL_RECALL_FAILED, rc_stop ? NULL : error);
    rc_free();
}
static void rc_found(void)
{
    sl_hr_found(&rw.look);
    if (rw.look.r.failed) { rc_fail("Not enough memory"); return; }
    scr_say("lost plays: %d found, %d there already, %d of songs not in the library, %d refused",
            rw.look.n_add, rw.look.r.already, rw.look.r.unknown, rw.look.r.refused);
    /* only what was found is kept while the owner decides */
    free(rw.look.songs);
    free(rw.look.sorted);
    rw.look.songs = NULL;
    rw.look.sorted = NULL;
    rw.look.n_old = 0;
    rw.looking = false;
    rc_state(SL_RECALL_FOUND, NULL);
}
/* every few hundred lines of the log: how far it is, and a moment for the rest of the player */
static bool rc_go(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&scr_lock);
    rc.st.checked = rw.look.r.lines;
    pthread_mutex_unlock(&scr_lock);
#ifndef NET_DEMO
    net_sleep_ms(1);
#endif
    return !rc_stop && !net_card_held;
}

static void rc_begin(int src, struct sl_hr_song *songs, int n)
{
    char log[256], hist[256];
    rw.src = src;
    rw.page = rw.tries = 0;
    rw.cut = false;
    rw.next_ms = net_ms();
    if (rw.free_ms[src] && rw.free_ms[src] - rw.next_ms <= RC_WAIT_MAX * sl_recall_gap_ms) rw.next_ms = rw.free_ms[src];
    pthread_mutex_lock(&scr_files);
    bool card = !scr.hold && scr_path(log, sizeof log, SCR_LOG) && scr_path(hist, sizeof hist, RC_HISTORY);
    bool ok = card && sl_hr_begin(&rw.look, hist, songs, n, (uint32_t)time(NULL));
    rw.look.songs = songs;               /* rc_free lets them go, whatever happened */
    rw.looking = true;
    rw.look.go = rc_go;
    if (ok && src == SL_RECALL_CARD) { sl_hr_older(&rw.look, hist); if (!rw.look.r.failed) sl_hr_log(&rw.look, log); }
    pthread_mutex_unlock(&scr_files);
    if (!ok || rw.look.r.failed) rc_fail("Could not read the card");
    else if (src == SL_RECALL_CARD || rw.look.first <= SL_HIST_FIRST) rc_found();   /* nothing older to ask a service for */
    else rw.max_ts = rw.look.first;
}

/* ---- a service's page */
struct rc_answer { struct sl_net_req r; struct sl_recall_page p; };
static bool rc_body(void *ctx, const char *data, size_t n)
{
    struct rc_answer *a = ctx;
    if (a->r.status != 200 && !a->p.lastfm) return true;   /* Last.fm says what is wrong in its answer */
    sl_js_feed(&a->p.js, data, n);
    return !a->p.js.bad && !rw.look.r.failed;
}
static void rc_play(void *ctx, const struct sl_recall_page *p)
{
    (void)ctx;
    rw.look.r.lines++;
    if (p->when < SL_HIST_FIRST || p->when >= rw.look.first) return;
    if (!p->lastfm && !p->ours) return;  /* played somewhere else */
    if (p->artist[0] && p->title[0]) sl_hr_play(&rw.look, p->artist, p->title, p->album, p->when, p->ms);
}
static int rc_request(struct rc_answer *a)
{
#ifdef NET_DEMO
    if (!sl_net_req_fake)                /* the simulator's pretend server has nothing */
    {
        const char *none = a->p.lastfm ? "{\"recenttracks\":{\"track\":[],\"@attr\":{\"totalPages\":\"0\"}}}" : "{\"payload\":{\"count\":0,\"listens\":[]}}";
        a->r.status = 200;
        a->r.sink(a, none, strlen(none));
        return 200;
    }
#endif
    return sl_net_http_req(&a->r);
}
static bool rc_user(char *out, size_t cap)
{
    pthread_mutex_lock(&scr_lock);
    snprintf(out, cap, "%s", scr.st.user);
    pthread_mutex_unlock(&scr_lock);
    return out[0] != '\0';
}
/* the service was asked: not again for so long, by this look or the next */
static void rc_wait(unsigned gaps)
{
    rw.next_ms = net_ms() + gaps * sl_recall_gap_ms;
    rw.free_ms[rw.src] = rw.next_ms ? rw.next_ms : 1;
}
/* one page asked for and read; false: the look has ended or waits for another try */
static void rc_page(bool online)
{
    bool lastfm = SL_RECALL_LASTFM_ON && rw.src == SL_RECALL_LASTFM;
    if (rc_stop) { rc_fail("stopped"); return; }
    if (!online) { rc_fail("Join a Wi-Fi network first"); return; }
    if (lastfm ? !lfm_ready() : !sw.token[0] || sw.token_bad) { rc_fail(lastfm || !sw.token[0] ? "Not signed in" : "ListenBrainz did not accept the token"); return; }
    const char *silent = lastfm ? "Last.fm did not answer" : "ListenBrainz did not answer";
    char user[sizeof scr.st.user], url[320], hdr[112], num[4][16], *form = NULL;
    if (!lastfm && !rc_user(user, sizeof user))
    {
        scr_validate();                  /* whose token it is */
        rc_wait(1);
        if (!rc_user(user, sizeof user)) { rc_fail(sw.token_bad ? "ListenBrainz did not accept the token" : silent); return; }
        return;
    }
    struct rc_answer *a = calloc(1, sizeof *a);
    size_t form_cap = 1024;
    if (!a || (lastfm && !(form = malloc(form_cap)))) { free(a); rc_fail("Not enough memory"); return; }
    sl_recall_page_begin(&a->p, lastfm, rc_play, NULL);
    a->r.ua = RC_UA; a->r.timeout_ms = 30000; a->r.stop = &rc_stop; a->r.sink = rc_body; a->r.ctx = a;
    if (lastfm)
    {
        snprintf(num[0], sizeof num[0], "%d", RC_LFM_COUNT);
        snprintf(num[1], sizeof num[1], "%d", rw.page + 1);
        snprintf(num[2], sizeof num[2], "%u", (unsigned)SL_HIST_FIRST);
        snprintf(num[3], sizeof num[3], "%u", (unsigned)rw.look.first);
        struct sl_lfm_param p[] = { { "method", "user.getRecentTracks" }, { "api_key", sl_lastfm_key }, { "sk", sw.lfm_sk }, { "user", sw.lfm_name },
                                    { "limit", num[0] }, { "page", num[1] }, { "from", num[2] }, { "to", num[3] } };
        char sig[33];
        int n = (int)(sizeof p / sizeof p[0]);
        sl_lfm_sign(p, n, sl_lastfm_secret, sig);
        sl_lfm_body(form, form_cap, p, n, sig);
        a->r.method = "POST"; a->r.url = SL_LFM_API; a->r.body = form; a->r.ctype = "application/x-www-form-urlencoded";
    }
    else
    {
        size_t o = (size_t)snprintf(url, sizeof url, SCR_API "user/");
        sl_lfm_put(url, sizeof url, &o, user, true);
        snprintf(url + o, sizeof url - o, "/listens?count=%d&max_ts=%u", RC_LB_COUNT, (unsigned)rw.max_ts);
        snprintf(hdr, sizeof hdr, "Authorization: Token %s\r\n", sw.token);
        a->r.method = "GET"; a->r.url = url; a->r.headers = hdr;
    }
    struct sl_hr_result was = rw.look.r;
    int n_was = rw.look.n_add;
    uint32_t t0 = net_ms();
    int status = rc_request(a);
    if (form) { memset(form, 0, form_cap); free(form); }
    memset(hdr, 0, sizeof hdr);
    int listens = a->p.listens, pages = a->p.pages, err = a->p.error;
    uint32_t oldest = a->p.oldest;
    bool whole = status == 200 && a->p.js.done && !err, cert = a->r.cert_bad;
    free(a);
    scr_say("lost plays: %s page %d: HTTP %d, error %d, %d listens, %u ms", lastfm ? "Last.fm" : "ListenBrainz",
            rw.page + 1, status, err, listens, (unsigned)(net_ms() - t0));
    bool rate = status == 429 || err == SL_LFM_E_RATE;
    rc_wait(whole ? 1 : (rate ? 15u : 3u) * (unsigned)(rw.tries + 1));
    if (rc_stop || rw.look.r.failed) { rc_fail("Not enough memory"); return; }
    if (!whole)
    {
        rw.look.r = was;                 /* the half page is asked for again */
        rw.look.n_add = n_was;
        if (lastfm && err == SL_LFM_E_SESSION) { lfm_lost_now(); rc_fail("Last.fm signed this player out"); return; }
        if (!lastfm && status == 401) { sw.token_bad = true; rc_fail("ListenBrainz did not accept the token"); return; }
        bool refused = lastfm ? err && err != 8 && err != SL_LFM_E_OFFLINE && err != SL_LFM_E_TEMPORARY && err != SL_LFM_E_RATE
                              : status >= 400 && status < 500 && status != 429;
        if (refused || cert || ++rw.tries > RC_TRIES) rc_fail(silent);
        return;
    }
    rw.tries = 0;
    rw.page++;
    rc_state(SL_RECALL_LOOKING, NULL);
    if (lastfm)
    {
        rw.cut = rw.page >= RC_LFM_PAGES && rw.page < pages;
        if (rw.page >= pages || rw.cut) rc_found();
        return;
    }
    /* oldest + 1: another listen of that same second may be on the next page */
    uint32_t next = oldest + 1 < rw.max_ts ? oldest + 1 : oldest;
    bool end = !listens || oldest <= SL_HIST_FIRST || next >= rw.max_ts;
    rw.cut = !end && rw.page >= RC_LB_PAGES;
    if (end || rw.cut) { rc_found(); return; }
    rw.max_ts = next;
}

static void rc_add(void)
{
    char hist[256];
    int n = SL_HR_FAILED;
    pthread_mutex_lock(&scr_files);
    if (!scr.hold && scr_path(hist, sizeof hist, RC_HISTORY)) n = sl_hr_write(&rw.look, hist, sl_net_history_lock);
    pthread_mutex_unlock(&scr_files);
    if (n < 0) { rc_fail(n == SL_HR_FULL ? "Card full. Nothing was added" : "Could not save that. Check the card."); return; }
    scr_say("lost plays: %d added to the history", n);
    pthread_mutex_lock(&scr_lock);
    rc.st.added = n;
    pthread_mutex_unlock(&scr_lock);
    rc_state(SL_RECALL_ADDED, NULL);
    rc_free();
}

static void rc_undo(void)
{
    char hist[256];
    int n = -1;
    pthread_mutex_lock(&scr_files);
    if (!scr.hold && scr_path(hist, sizeof hist, RC_HISTORY)) n = sl_hr_undo(hist, sl_net_history_lock);
    pthread_mutex_unlock(&scr_files);
    if (n < 0) { rc_fail("Could not save that. Check the card."); return; }
    scr_say("lost plays: %d taken out of the history again", n);
    pthread_mutex_lock(&scr_lock);
    rc.st.removed = n;
    pthread_mutex_unlock(&scr_lock);
    rc_state(SL_RECALL_REMOVED, NULL);
}

/* with the worker's round, after the listens */
static void rc_pass(bool online)
{
    pthread_mutex_lock(&scr_lock);
    int req = rc.req, src = rc.src, n = rc.n_songs;
    struct sl_hr_song *songs = rc.songs;
    rc.req = RC_REQ_NONE;
    if (req) { rc.songs = NULL; rc_stop = false; }
    pthread_mutex_unlock(&scr_lock);
    if (req == RC_REQ_LOOK || req == RC_REQ_DROP || req == RC_REQ_UNDO) rc_free();
    if (req == RC_REQ_LOOK) rc_begin(src, songs, n);
    else free(songs);
    if (req == RC_REQ_ADD) { if (rw.look.n_add) rc_add(); else rc_state(SL_RECALL_IDLE, NULL); }
    if (req == RC_REQ_UNDO) rc_undo();
    if (rw.looking && (int32_t)(net_ms() - rw.next_ms) >= 0) rc_page(online);
}

static void rc_ask(int req, int src, struct sl_hr_song *songs, int n)
{
    pthread_mutex_lock(&scr_lock);
    if (req != RC_REQ_ADD) rc_stop = true;             /* a look under way ends */
    free(rc.songs);
    rc.req = req; rc.src = src; rc.songs = songs; rc.n_songs = n;
    if (req == RC_REQ_ADD) rc.st.state = SL_RECALL_ADDING;
    else { memset(&rc.st, 0, sizeof rc.st); rc.st.src = src; rc.st.state = req == RC_REQ_LOOK ? SL_RECALL_LOOKING : req == RC_REQ_UNDO ? SL_RECALL_REMOVING : SL_RECALL_IDLE; }
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}
void sl_net_recall_look(int src, struct sl_hr_song *songs, int n)
{
    if (!SL_RECALL_LASTFM_ON && src == SL_RECALL_LASTFM) free(songs);
    else rc_ask(RC_REQ_LOOK, src, songs, n);
}
void sl_net_recall_add(void) { rc_ask(RC_REQ_ADD, 0, NULL, 0); }
void sl_net_recall_drop(void) { rc_ask(RC_REQ_DROP, 0, NULL, 0); }
void sl_net_recall_undo(void) { rc_ask(RC_REQ_UNDO, -1, NULL, 0); }
int sl_net_recall_added(void)
{
    char p[256];
    return !net_card_held && scr_path(p, sizeof p, RC_HISTORY) ? sl_hr_added_n(p) : 0;
}
void sl_net_recall_status(struct sl_recall_status *s)
{
    pthread_mutex_lock(&scr_lock);
    *s = rc.st;
    pthread_mutex_unlock(&scr_lock);
}
