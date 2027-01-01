/* Tailscale remote access client page (Settings > Tailscale, action 0x20060).
 * Runs every broker/network call on a background pthread so the LVGL thread
 * never blocks; renders a native LVGL QR code for browser sign-in.
 * Included by sloppy.c after sloppy_abs.inc. */

enum {
    TS_JOB_NONE = 0,
    TS_JOB_STATUS,
    TS_JOB_ENABLE,
    TS_JOB_DISABLE,
    TS_JOB_LOGIN,
    TS_JOB_AUTHKEY,
    TS_JOB_LOGOUT,
    TS_JOB_TEST
};

static pthread_mutex_t ts_ui_lock = PTHREAD_MUTEX_INITIALIZER;
static bool ts_ui_busy, ts_ui_done, ts_ui_inited;
static struct sl_ts_status ts_ui_st;
static int ts_ui_done_job;
static bool ts_ui_done_ok;
static char ts_ui_done_msg[128];
static char ts_ui_test_msg[128];
static char ts_ui_arg_host[128];
static char ts_ui_arg_key[264];

static lv_obj_t *ts_page_obj, *ts_page_body, *ts_page_sw, *ts_page_hl, *ts_page_sl, *ts_page_tl, *ts_page_lower;
static lv_obj_t *ts_key_obj, *ts_key_ta;
static uint32_t ts_next_poll_ms;
static uint32_t ts_init_at_ms;
static char ts_peer_dns[SL_TS_MAX_PEERS][128];

static void ts_ui_load_cached_once(void)
{
    if (ts_ui_inited) return;
    ts_ui_inited = true;
    ts_init_at_ms = sl_ms();
    memset(&ts_ui_st, 0, sizeof ts_ui_st);
    snprintf(ts_ui_st.state, sizeof ts_ui_st.state, "Stopped");
    sl_net_ts_status(&ts_ui_st, false);
}

static const char *ts_row_text(void)
{
    ts_ui_load_cached_once();
    if (!ts_ui_st.installed && ts_ui_st.state[0] && strcmp(ts_ui_st.state, "Stopped") != 0)
        return "Not installed";
    if (ts_ui_st.running && !strcmp(ts_ui_st.state, "Running")) return "Connected";
    if (ts_ui_st.running && (!strcmp(ts_ui_st.state, "NeedsLogin") || ts_ui_st.auth_url[0])) return "Needs login";
    if (ts_ui_st.running || (ts_ui_st.enabled && !strcmp(ts_ui_st.state, "Starting"))) return "Connecting\xe2\x80\xa6";
    if (ts_ui_st.enabled && !strcmp(ts_ui_st.state, "Waiting")) return "Waiting for Wi-Fi";
    return "Off";
}

struct ts_worker_arg {
    int job;
    char arg[264];
};

static void *ts_worker_fn(void *p)
{
    struct ts_worker_arg *wa = (struct ts_worker_arg *)p;
    int job = wa->job;
    char arg[264];
    snprintf(arg, sizeof arg, "%s", wa->arg);
    memset(wa->arg, 0, sizeof wa->arg);
    free(wa);

    bool ok = false;
    char msg[128] = "";
    struct sl_ts_status st;
    memset(&st, 0, sizeof st);
    snprintf(st.state, sizeof st.state, "Stopped");

    switch (job)
    {
        case TS_JOB_STATUS:
            ok = sl_net_ts_status(&st, true);
            break;
        case TS_JOB_ENABLE:
            ok = sl_net_ts_enable(true);
            sl_net_ts_status(&st, false);
            if (!ok) snprintf(msg, sizeof msg, "Couldn't start Tailscale");
            break;
        case TS_JOB_DISABLE:
            ok = sl_net_ts_enable(false);
            sl_net_ts_status(&st, false);
            if (!ok) snprintf(msg, sizeof msg, "Couldn't stop Tailscale");
            break;
        case TS_JOB_LOGIN:
            ok = sl_net_ts_login();
            sl_net_ts_status(&st, false);
            if (ok && st.auth_url[0]) snprintf(msg, sizeof msg, "Scan the QR code to approve");
            else if (!ok) snprintf(msg, sizeof msg, "Couldn't start browser sign-in");
            break;
        case TS_JOB_AUTHKEY:
            ok = sl_net_ts_authkey(arg);
            memset(arg, 0, sizeof arg);
            sl_net_ts_status(&st, false);
            if (ok && !strcmp(st.state, "Running")) snprintf(msg, sizeof msg, "Connected to tailnet");
            else if (ok) snprintf(msg, sizeof msg, "Key sent; checking status");
            else snprintf(msg, sizeof msg, "Auth key sign-in failed");
            break;
        case TS_JOB_LOGOUT:
            ok = sl_net_ts_logout();
            sl_net_ts_status(&st, false);
            snprintf(msg, sizeof msg, ok ? "Signed out of Tailscale" : "Couldn't sign out");
            break;
        case TS_JOB_TEST:
        {
            sl_net_ts_status(&st, false);
            char url[220];
            snprintf(url, sizeof url, "https://%s/status", arg);
            struct sl_net_req r;
            memset(&r, 0, sizeof r);
            r.method = "GET";
            r.url = url;
            r.ua = "GabagoolOS-TailscaleTest";
            r.timeout_ms = 10000;
            r.allow_tailscale = true;
            uint32_t t0 = sl_ms();
            int code = sl_net_http_req(&r);
            uint32_t dt = sl_ms() - t0;
            if (code >= 200 && code < 500)
            {
                ok = true;
                snprintf(msg, sizeof msg, "%s: HTTP %d (%u ms)", arg, code, (unsigned)dt);
            }
            else
            {
                ok = false;
                snprintf(msg, sizeof msg, "%s: %s", arg, r.why[0] ? r.why : "unreachable");
            }
            break;
        }
        default:
            break;
    }

    memset(arg, 0, sizeof arg);
    pthread_mutex_lock(&ts_ui_lock);
    if (st.state[0]) ts_ui_st = st;
    ts_ui_done_job = job;
    ts_ui_done_ok = ok;
    snprintf(ts_ui_done_msg, sizeof ts_ui_done_msg, "%s", msg);
    ts_ui_done = true;
    ts_ui_busy = false;
    pthread_mutex_unlock(&ts_ui_lock);
    return NULL;
}

static bool ts_start_job(int job, const char *arg)
{
    pthread_mutex_lock(&ts_ui_lock);
    if (ts_ui_busy)
    {
        pthread_mutex_unlock(&ts_ui_lock);
        return false;
    }
    struct ts_worker_arg *wa = calloc(1, sizeof *wa);
    if (!wa)
    {
        pthread_mutex_unlock(&ts_ui_lock);
        return false;
    }
    wa->job = job;
    if (arg && arg[0]) snprintf(wa->arg, sizeof wa->arg, "%s", arg);
    ts_ui_busy = true;
    pthread_mutex_unlock(&ts_ui_lock);

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 160 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    int rc = pthread_create(&th, &a, ts_worker_fn, wa);
    pthread_attr_destroy(&a);
    if (rc != 0)
    {
        memset(wa->arg, 0, sizeof wa->arg);
        free(wa);
        pthread_mutex_lock(&ts_ui_lock);
        ts_ui_busy = false;
        pthread_mutex_unlock(&ts_ui_lock);
        return false;
    }
    return true;
}

static void ts_refill(void);
static void ts_open_cb(lv_event_t *e) { (void)e; ts_page(); }
static void ts_refresh_cb(lv_event_t *e)
{
    (void)e;
    if (ts_start_job(TS_JOB_STATUS, NULL)) toast("Refreshing Tailscale\xe2\x80\xa6");
}
static void ts_login_cb(lv_event_t *e)
{
    (void)e;
    if (!wf_online()) { toast("Join a Wi-Fi network first"); return; }
    if (ts_start_job(TS_JOB_LOGIN, NULL)) toast("Requesting sign-in link\xe2\x80\xa6");
}
static void ts_logout_cb(lv_event_t *e)
{
    (void)e;
    if (ts_start_job(TS_JOB_LOGOUT, NULL)) toast("Signing out\xe2\x80\xa6");
}
static void ts_toggle_cb(int on)
{
    if (on && !wf_online()) toast("Will connect when Wi-Fi is up");
    ts_start_job(on ? TS_JOB_ENABLE : TS_JOB_DISABLE, NULL);
}
static void ts_peer_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= SL_TS_MAX_PEERS || !ts_peer_dns[idx][0]) return;
    if (!wf_online()) { toast("Join a Wi-Fi network first"); return; }
    snprintf(ts_ui_arg_host, sizeof ts_ui_arg_host, "%s", ts_peer_dns[idx]);
    if (ts_start_job(TS_JOB_TEST, ts_ui_arg_host))
        toast("Testing connection\xe2\x80\xa6");
}

static void ts_key_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != ts_key_obj) return;
    if (ts_key_ta) lv_textarea_set_text(ts_key_ta, "");
    ts_key_obj = ts_key_ta = NULL;
}
static void ts_key_submit_cb(lv_event_t *e)
{
    (void)e;
    if (!ts_key_ta) return;
    const char *k = sl_ta_text(ts_key_ta);
    if (!k[0]) { toast("Type your Tailscale auth key"); return; }
    if (!wf_online()) { toast("Join a Wi-Fi network first"); return; }
    snprintf(ts_ui_arg_key, sizeof ts_ui_arg_key, "%s", k);
    lv_textarea_set_text(ts_key_ta, "");
    bool started = ts_start_job(TS_JOB_AUTHKEY, ts_ui_arg_key);
    memset(ts_ui_arg_key, 0, sizeof ts_ui_arg_key);
    if (!started) { toast_warn("Busy right now, try again"); return; }
    toast("Signing in with auth key\xe2\x80\xa6");
    if (ts_key_obj && npages && pages[npages - 1] == ts_key_obj) page_pop();
}
static void ts_key_page(void)
{
    if (page_bring_back(ts_key_obj)) return;
    lv_obj_t *p, *body = page_new("Tailscale Auth Key", &p);
    ts_key_obj = p;
    lv_obj_add_event_cb(p, ts_key_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_pad_bottom(body, WF_KB_H + SL_GUTTER, 0);

    lv_obj_t *g = set_group(body, "AUTH KEY");
    ts_key_ta = set_field(g);
    lv_obj_remove_state(ts_key_ta, LV_STATE_FOCUSED);
    sl_ta_hint(ts_key_ta, "tskey-auth-...");
    lv_textarea_set_password_mode(ts_key_ta, true);
    lv_textarea_set_max_length(ts_key_ta, 240);
    lv_obj_add_flag(ts_key_ta, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_state(ts_key_ta, LV_STATE_FOCUSED);

    g = set_group(body, NULL);
    set_action(g, LV_SYMBOL_OK, 0x3aa856, "Connect", NULL, ts_key_submit_cb, NULL);
    opt_note(body, "Create a reusable or one-off auth key in your Tailscale admin console (Settings > Keys). The key is wiped right after sign-in.");

    wf_kb_build(p, ts_key_ta, KB_PASSWORD, ts_key_submit_cb, "Connect");
    page_push(p);
}
static void ts_key_open_cb(lv_event_t *e) { (void)e; ts_key_page(); }

static void ts_fill(lv_obj_t *body)
{
    struct sl_ts_status st;
    pthread_mutex_lock(&ts_ui_lock);
    st = ts_ui_st;
    bool busy = ts_ui_busy;
    pthread_mutex_unlock(&ts_ui_lock);

    bool running = st.running && !strcmp(st.state, "Running");
    bool needs_login = st.enabled && !running && (!strcmp(st.state, "NeedsLogin") || st.auth_url[0]);

    /* Status card + enable switch persist across polls so the switch's knob-slide
     * animation is never destroyed mid-flight. */
    const char *headline = !st.installed ? "Tailscale not installed" :
                           running ? "Connected" :
                           needs_login ? "Sign-in required" :
                           st.running ? st.state :
                           st.enabled ? "Waiting for Wi-Fi" : "Off";
    uint32_t hcol = running ? 0x3aa856 : needs_login ? 0xe89a1c : C_TEXT;
    char sub[220] = "";
    if (running && st.dns[0] && st.ip[0])
        snprintf(sub, sizeof sub, "%s\n%s", st.dns, st.ip);
    else if (running && st.ip[0])
        snprintf(sub, sizeof sub, "%s", st.ip);
    else if (!st.installed)
        snprintf(sub, sizeof sub, "Install tailscaled & tailscale binaries on the player.");
    else if (busy)
        snprintf(sub, sizeof sub, "Working\xe2\x80\xa6");
    else if (st.enabled)
        snprintf(sub, sizeof sub, "Connects automatically over Wi-Fi.");
    else
        snprintf(sub, sizeof sub, "Uses zero memory and battery while Off.");

    if (!ts_page_lower)
    {
        lv_obj_clean(body);
        lv_obj_t *card = opt_card(body, NULL, NULL);
        lv_obj_set_style_pad_hor(card, SL_INSET, 0);
        lv_obj_set_style_pad_ver(card, SET_PAD_V, 0);
        lv_obj_set_style_pad_row(card, SL_SP_XS, 0);
        ts_page_hl = text(card, headline, &ss_semibold_21, hcol);
        lv_obj_set_width(ts_page_hl, lv_pct(100));
        lv_label_set_long_mode(ts_page_hl, LV_LABEL_LONG_WRAP);
        set_align(ts_page_hl);
        sl_label_deep(ts_page_hl);
        ts_page_sl = text(card, sub, &ss_regular_16, C_SUB);
        lv_obj_set_width(ts_page_sl, lv_pct(100));
        lv_label_set_long_mode(ts_page_sl, LV_LABEL_LONG_WRAP);
        set_align(ts_page_sl);
        sl_label_deep(ts_page_sl);
        ts_page_tl = text(card, ts_ui_test_msg, &ss_regular_16, C_TEXT);
        lv_obj_set_width(ts_page_tl, lv_pct(100));
        lv_label_set_long_mode(ts_page_tl, LV_LABEL_LONG_WRAP);
        set_align(ts_page_tl);
        sl_label_deep(ts_page_tl);
        lv_obj_set_style_pad_top(ts_page_tl, SL_SP_XS, 0);
        hidden_if_changed(ts_page_tl, !ts_ui_test_msg[0]);

        ts_page_sw = NULL;
        if (st.installed)
        {
            lv_obj_t *g = set_group(body, NULL);
            ts_page_sw = set_switch(g, "Tailscale", "Userspace proxy on 127.0.0.1:1055", st.enabled, ts_toggle_cb);
        }

        ts_page_lower = box(body);
        lv_obj_set_size(ts_page_lower, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(ts_page_lower, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(ts_page_lower, 2, 0);
    }
    else
    {
        if (ts_page_hl) {
            label_if_changed(ts_page_hl, sl_tr(headline));
            lv_obj_set_style_text_color(ts_page_hl, lv_color_hex(hcol), 0);
        }
        if (ts_page_sl) label_if_changed(ts_page_sl, sub);
        if (ts_page_tl) {
            label_if_changed(ts_page_tl, ts_ui_test_msg);
            hidden_if_changed(ts_page_tl, !ts_ui_test_msg[0]);
        }
        if (ts_page_sw && lv_obj_has_state(ts_page_sw, LV_STATE_CHECKED) != st.enabled)
            lv_obj_set_state(ts_page_sw, LV_STATE_CHECKED, st.enabled);
        lv_obj_clean(ts_page_lower);
    }
    body = ts_page_lower;

    /* QR Code login card */
    if (st.installed && !running && st.auth_url[0])
    {
        lv_obj_t *qcard = opt_card(body, "SCAN TO SIGN IN", NULL);
        lv_obj_set_style_pad_hor(qcard, SL_INSET, 0);
        lv_obj_set_style_pad_ver(qcard, SL_INSET, 0);
        lv_obj_set_flex_align(qcard, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(qcard, SL_GUTTER, 0);
        lv_obj_t *qwrap = box(qcard);
        lv_obj_set_size(qwrap, 200, 200);
        lv_obj_set_style_bg_color(qwrap, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_bg_opa(qwrap, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(qwrap, SL_R_MD, 0);
        lv_obj_set_style_pad_all(qwrap, 10, 0);
        lv_obj_t *qr = lv_qrcode_create(qwrap);
        lv_qrcode_set_size(qr, 180);
        lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
        lv_qrcode_set_light_color(qr, lv_color_hex(0xffffff));
        lv_qrcode_update(qr, st.auth_url, (uint32_t)strlen(st.auth_url));
        lv_obj_center(qr);
        lv_obj_t *ul = text(qcard, st.auth_url, &ss_regular_16, C_SUB);
        lv_obj_set_width(ul, lv_pct(100));
        lv_label_set_long_mode(ul, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(ul, LV_TEXT_ALIGN_CENTER, 0);
        sl_label_deep(ul);
    }

    /* Sign-in actions when enabled and not yet connected */
    if (st.installed && !running)
    {
        lv_obj_t *g = set_group(body, "SIGN IN");
        set_action(g, SL_SYM_GLOBE, 0x3b82f6, "Sign in via browser (QR)", NULL, ts_login_cb, NULL);
        set_action(g, LV_SYMBOL_KEYBOARD, 0x6366f1, "Sign in with Auth Key", NULL, ts_key_open_cb, NULL);
    }

    /* Peers list (online peers first) */
    if (running && st.n_peers > 0)
    {
        lv_obj_t *g = set_group(body, "PEERS (TAP TO TEST)");
        int out_i = 0;
        memset(ts_peer_dns, 0, sizeof ts_peer_dns);
        for (int pass = 0; pass < 2; pass++)
        {
            for (int i = 0; i < st.n_peers && out_i < SL_TS_MAX_PEERS; i++)
            {
                const struct sl_ts_peer *pr = &st.peers[i];
                if ((pass == 0) != pr->online) continue;
                char info[200];
                snprintf(info, sizeof info, "%s%s%s  \xc2\xb7  %s",
                         pr->dns[0] ? pr->dns : pr->ip,
                         (pr->dns[0] && pr->ip[0]) ? "  \xc2\xb7  " : "",
                         (pr->dns[0] && pr->ip[0]) ? pr->ip : "",
                         pr->online ? "Online" : "Offline");
                snprintf(ts_peer_dns[out_i], sizeof ts_peer_dns[out_i], "%s", pr->dns[0] ? pr->dns : pr->ip);
                set_link_sub(g, LV_SYMBOL_DRIVE, pr->online ? 0x3aa856 : 0x66738a,
                             pr->host[0] ? pr->host : pr->dns, info, NULL, ts_peer_cb, (void *)(intptr_t)out_i);
                out_i++;
            }
        }
    }

    /* Utility actions */
    lv_obj_t *g = set_group(body, NULL);
    set_action(g, LV_SYMBOL_REFRESH, 0x2d7ff0, "Refresh status", NULL, ts_refresh_cb, NULL);
    if (st.installed && (st.running || running || st.dns[0]))
        set_danger(g, LV_SYMBOL_TRASH, "Sign out", ts_logout_cb, NULL);

    opt_note(body, "Connects remotely to KorraOS WD over your tailnet. Servers configured as korraos.local automatically fall back to Tailscale when away from home.");
}

static void ts_refill(void)
{
    if (!ts_page_body) return;
    int32_t y = lv_obj_get_scroll_y(ts_page_body);
    ts_fill(ts_page_body);
    lv_obj_update_layout(ts_page_body);
    lv_obj_scroll_to_y(ts_page_body, y, LV_ANIM_OFF);
}

static void ts_page_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != ts_page_obj) return;
    ts_page_obj = ts_page_body = ts_page_sw = ts_page_hl = ts_page_sl = ts_page_tl = ts_page_lower = NULL;
}

static void ts_page(void)
{
    if (page_bring_back(ts_page_obj)) return;
    ts_ui_load_cached_once();
    ts_ui_test_msg[0] = '\0';
    lv_obj_t *p, *body = page_new("Tailscale", &p);
    ts_page_obj = p;
    ts_page_body = body;
    lv_obj_add_event_cb(p, ts_page_deleted, LV_EVENT_DELETE, NULL);
    ts_fill(body);
    ts_next_poll_ms = sl_ms() + 100u;
    page_push(p);
}

static void ts_poll(void)
{
    ts_ui_load_cached_once();
    bool done = false, ok = false;
    int job = TS_JOB_NONE;
    char msg[128] = "";
    pthread_mutex_lock(&ts_ui_lock);
    if (ts_ui_done)
    {
        done = true;
        job = ts_ui_done_job;
        ok = ts_ui_done_ok;
        snprintf(msg, sizeof msg, "%s", ts_ui_done_msg);
        ts_ui_done = false;
    }
    bool busy = ts_ui_busy;
    bool awaiting = ts_ui_st.enabled && (strcmp(ts_ui_st.state, "Running") != 0) &&
                    (ts_ui_st.auth_url[0] || !strcmp(ts_ui_st.state, "NeedsLogin") || !strcmp(ts_ui_st.state, "Starting"));
    pthread_mutex_unlock(&ts_ui_lock);

    if (done)
    {
        if (job == TS_JOB_TEST)
        {
            snprintf(ts_ui_test_msg, sizeof ts_ui_test_msg, "%s", msg);
            if (ok) toast(msg);
            else toast_warn(msg);
        }
        else if (msg[0])
        {
            if (ok) toast(msg);
            else toast_warn(msg);
        }
        if (ts_page_body) ts_refill();
        if (sub_srv_body) lv_async_call((lv_async_cb_t)sub_refill_srv, NULL);
    }

    uint32_t now = sl_ms();
    if (ts_page_obj && !busy && (int32_t)(now - ts_next_poll_ms) >= 0)
    {
        if (awaiting || (uint32_t)(now - ts_init_at_ms) < 5000u)
        {
            ts_next_poll_ms = now + 3000u;
            ts_start_job(TS_JOB_STATUS, NULL);
        }
        else
        {
            ts_next_poll_ms = now + 15000u;
        }
    }
}
