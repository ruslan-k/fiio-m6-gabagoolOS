/* Settings > Software update, the interface's side of sloppy_ota.c. The checks run on
 * the engine's thread; this reads its state with the UI tick and never waits but for the
 * swap itself, on the way to a restart. Included from sloppy.c before the remote. */
#include "sloppy_ota.h"

static lv_obj_t *up_page_obj, *up_box, *up_bar, *up_line, *up_title;
static unsigned up_seq;                   /* the status the page shows */
static int up_shape = -1;                 /* its state and why: a change rebuilds the page */
static struct sl_ota_status up_st;
static char up_noticed[16];               /* the version the quiet notice was for */
static uint32_t up_since_ms;              /* the first tick: a new version is kept after SL_OTA_HEALTHY_MS */
static bool up_restarting;

static const char *up_lang_code(void)
{
    return sl_lang_code(global_settings.sloppy_language);
}
static void up_mb(char *b, size_t n, uint64_t bytes)
{
    if (bytes < 10ull << 20) snprintf(b, n, "%u.%u MB", (unsigned)(bytes >> 20), (unsigned)((bytes & 0xfffff) * 10 >> 20));
    else snprintf(b, n, "%u MB", (unsigned)((bytes + (1u << 19)) >> 20));
}
static bool up_battery_ok(void)
{
#if CONFIG_CHARGING
    if (charger_inserted()) return true;
#endif
    return battery_level() < 0 || battery_level() >= 30;
}
/* what went wrong, as a title and a line; %s is a version or a size */
static void up_why_words(const struct sl_ota_status *s, char *t, size_t tn, char *l, size_t ln)
{
    char mb[24];
    switch (s->why)
    {
        case SL_OTA_E_NOKEY:
            snprintf(t, tn, "%s", sl_tr("This build can't check updates"));
            snprintf(l, ln, "%s", sl_tr("It was made without the release key, so it can't tell a real update from a fake one. It installs none."));
            break;
        case SL_OTA_E_NOCRYPTO:
            snprintf(t, tn, "%s", sl_tr("This player can't check updates"));
            snprintf(l, ln, "%s", sl_tr("Its system has no way to check an update's signature, so nothing is installed."));
            break;
        case SL_OTA_E_OLDER:
            snprintf(t, tn, sl_tr("GabagoolOS %s is older than this one"), s->version);
            snprintf(l, ln, sl_tr("Nothing changed. This player has %s."), SL_VERSION);
            break;
        case SL_OTA_E_MINFROM:
            snprintf(t, tn, sl_tr("This update needs GabagoolOS %s first"), s->min_from);
            snprintf(l, ln, sl_tr("Install %s, then this one. Nothing changed."), s->min_from);
            break;
        case SL_OTA_E_DAMAGED:
            snprintf(t, tn, "%s", sl_tr("The update file is damaged"));
            snprintf(l, ln, "%s", sl_tr("Copy it to the card again. Nothing changed."));
            break;
        case SL_OTA_E_SPACE:
            up_mb(mb, sizeof mb, s->need);
            snprintf(t, tn, "%s", sl_tr("Not enough space on the card"));
            snprintf(l, ln, sl_tr("Free %s more, then try again. Nothing changed."), mb);
            break;
        case SL_OTA_E_USB:
            snprintf(t, tn, "%s", sl_tr("Stopped for USB mode"));
            snprintf(l, ln, "%s", sl_tr("Nothing changed. Try again once the player is back."));
            break;
        case SL_OTA_E_CARD:
            snprintf(t, tn, "%s", sl_tr("Couldn't write to the card"));
            snprintf(l, ln, "%s", sl_tr("Check the card, then try again. Nothing changed."));
            break;
        case SL_OTA_E_PATH:
            snprintf(t, tn, "%s", sl_tr("This update wants to change files it may not touch"));
            snprintf(l, ln, "%s", sl_tr("It wasn't installed. Nothing changed."));
            break;
        default:
            snprintf(t, tn, "%s", sl_tr("This file isn't a GabagoolOS update"));
            snprintf(l, ln, "%s", sl_tr("Nothing changed."));
            break;
    }
}
/* the state in one line, for the phone remote */
static void up_line_words(const struct sl_ota_status *s, char *b, size_t n)
{
    char t[160], l[200], a[24], c[24];
    if (!s->key) { up_why_words(&(struct sl_ota_status){ .why = SL_OTA_E_NOKEY }, t, sizeof t, l, sizeof l); snprintf(b, n, "%s", t); return; }
    switch (s->state)
    {
        case SL_OTA_LOOKING: snprintf(b, n, "%s", sl_tr("Looking for an update\xe2\x80\xa6")); break;
        case SL_OTA_RECEIVING:
            up_mb(a, sizeof a, s->rx); up_mb(c, sizeof c, s->rx_total);
            snprintf(b, n, sl_tr("Receiving %s of %s"), a, c);
            break;
        case SL_OTA_FOUND: snprintf(b, n, sl_tr("GabagoolOS %s is ready to install on the player"), s->version); break;
        case SL_OTA_WORKING: snprintf(b, n, "%s", sl_tr("Checking the update\xe2\x80\xa6")); break;
        case SL_OTA_READY: snprintf(b, n, sl_tr("GabagoolOS %s is checked. Restart the player to finish."), s->version); break;
        case SL_OTA_REJECTED: up_why_words(s, t, sizeof t, l, sizeof l); snprintf(b, n, "%s. %s", t, l); break;
        default: snprintf(b, n, sl_tr("GabagoolOS %s. No update on the card."), SL_VERSION); break;
    }
}

/* pieces */
static lv_obj_t *up_label(lv_obj_t *parent, const char *s, const lv_font_t *f, uint32_t color, bool wrap)
{
    lv_obj_t *l = text(parent, s, f, color);
    lv_obj_set_width(l, lv_pct(100));
    if (wrap) lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    else label_lines(l, 1);
    set_align(l);
    sl_label_deep(l);
    return l;
}
static lv_obj_t *up_card(lv_obj_t *body, const char *header)
{
    lv_obj_t *g = set_group(body, header);
    lv_obj_set_style_pad_all(g, SL_INSET, 0);
    lv_obj_set_style_pad_row(g, SL_SP_S, 0);
    return g;
}
/* this build: the name, the version, the update's name as Settings has it */
static void up_version_card(lv_obj_t *body, const char *state, uint32_t color)
{
    lv_obj_t *g = up_card(body, NULL);
    lv_obj_t *row = box(g);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, SL_GUTTER, 0);
    lv_obj_set_style_base_dir(row, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
    if (!sl_zune()) set_icon(row, LV_SYMBOL_REFRESH, 0x2f9e8f, SET_ICON + SL_SP_S);   /* Zule draws no row icons */
    lv_obj_t *col = box(row);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    char v[48];
    snprintf(v, sizeof v, "GabagoolOS %s", SL_VERSION);
    up_label(col, v, &ss_semibold_23, C_TEXT, false);
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    up_label(col, "FiiO M6 \xc2\xb7 " SL_UPDATE_NAME, &ss_regular_16, C_SUB, false);
#else
    up_label(col, "HiBy R1 \xc2\xb7 " SL_UPDATE_NAME, &ss_regular_16, C_SUB, false);
#endif
    if (state) up_label(g, state, &ss_regular_18, color, true);
}
static void up_pill(lv_obj_t *parent, const char *label, bool primary, lv_event_cb_t cb)
{
    lv_obj_t *p = mn_pill(parent, label, W - 2 * SL_GUTTER - 2 * SL_INSET, SL_PILL_H, primary, cb, NULL);
    lv_obj_set_style_margin_top(p, SL_SP_XS, 0);
}
static void up_bar_make(lv_obj_t *g, int value)
{
    up_bar = lv_bar_create(g);
    lv_obj_set_size(up_bar, lv_pct(100), 8);
    lv_bar_set_range(up_bar, 0, 1000);
    lv_bar_set_value(up_bar, value, LV_ANIM_OFF);
    lv_obj_set_style_radius(up_bar, SL_R_FULL, LV_PART_MAIN);
    lv_obj_set_style_radius(up_bar, SL_R_FULL, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(up_bar, lv_color_hex(C_CARD_P), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(up_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(up_bar, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_margin_ver(up_bar, SL_SP_XS, 0);
    if (set_rtl()) lv_obj_set_style_base_dir(up_bar, LV_BASE_DIR_RTL, 0);
}
static void up_notes(lv_obj_t *body, const char *notes)
{
    if (!notes[0]) return;
    lv_obj_t *g = up_card(body, "What's new");
    up_label(g, notes, &ss_regular_18, C_TEXT, true);
}
/* the progress, in place: no rebuild for each piece */
static void up_progress(void)
{
    if (!up_bar || !up_line) return;
    char a[24], b[24], l[96];
    uint64_t done = up_st.state == SL_OTA_RECEIVING ? up_st.rx : up_st.done,
             total = up_st.state == SL_OTA_RECEIVING ? up_st.rx_total : up_st.total;
    if (up_st.state == SL_OTA_WORKING && up_st.phase == SL_OTA_PH_COMPARE)
        snprintf(l, sizeof l, sl_tr("%d of %d files"), (int)done, (int)total);
    else
    {
        up_mb(a, sizeof a, done); up_mb(b, sizeof b, total);
        snprintf(l, sizeof l, sl_tr("%s of %s"), a, b);
    }
    label_if_changed(up_line, l);
    if (up_title && up_st.state == SL_OTA_WORKING)
        label_if_changed(up_title, sl_tr(up_st.phase == SL_OTA_PH_UNPACK ? "Unpacking the new files" :
                                         up_st.phase == SL_OTA_PH_COMPARE ? "Comparing with the card" : "Checking the update"));
    int v = total ? (int)(done * 1000 / total) : 0;
    if (v > 1000) v = 1000;
    if (lv_bar_get_value(up_bar) != v) lv_bar_set_value(up_bar, v, LV_ANIM_OFF);
}

/* once a day */
/* Once a day, on Wi-Fi with the battery at 30% or charging, the player fetches the feed's
 * few lines and asks on a quiet home screen; not now asks again a day later or for a
 * newer version, a failed look an hour later. State file: "<time> <version> <time>". */
#define UP_AUTO_FILE ROCKBOX_DIR "/gabagool/update-check"
#define UP_AUTO_DAY (24L * 60 * 60)
#define UP_AUTO_CLOCK_OK 1767225600L     /* 1 Jan 2026: before it, the clock was never set */
static struct { bool loaded, mine, asked, looked; long last, no_at; char no[16]; uint32_t next_ms; } up_auto;
static void up_auto_load(void)
{
    up_auto.loaded = true;
    char b[80] = "";
    int fd = open(UP_AUTO_FILE, O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    b[n > 0 ? n : 0] = '\0';
    if (sscanf(b, "%ld %15s %ld", &up_auto.last, up_auto.no, &up_auto.no_at) < 1) up_auto.last = 0;
    if (!strcmp(up_auto.no, "-")) up_auto.no[0] = '\0';
}
static void up_auto_save(void)
{
    char b[80];
    int n = snprintf(b, sizeof b, "%ld %s %ld\n", up_auto.last, up_auto.no[0] ? up_auto.no : "-", up_auto.no_at);
    int fd = open(UP_AUTO_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return;
    if (write(fd, b, (size_t)n) != n) sl_log("update: the daily check's file was not written");
    close(fd);
}
static long up_auto_now(void) { long t = (long)time(NULL); return t >= UP_AUTO_CLOCK_OK ? t : 0; }
static void up_auto_set(int on)
{
    global_settings.sloppy_update_auto = on;
    if (settings_save() != 0) toast_warn("Could not save the setting");
}
static void update_page(void);
static char up_auto_version[16];
static void up_auto_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    sl_log("update: asked about %s, %s", up_auto_version, yes ? "update now" : "not now");
    if (!yes)
    {
        snprintf(up_auto.no, sizeof up_auto.no, "%s", up_auto_version);
        up_auto.no_at = up_auto_now();
        up_auto_save();
        return;
    }
    update_page();
    if (!sl_ota_download()) toast_warn("The update could not start");
}
static void up_auto_ask(const struct sl_ota_status *s)
{
    char t[96];
    snprintf(up_auto_version, sizeof up_auto_version, "%s", s->net_version);
    snprintf(t, sizeof t, sl_tr("GabagoolOS %s is available"), s->net_version);
    acts_begin();
    lyr_sheet_head(t, "Download it now? Nothing on the player changes until you restart it.");
    acts_row_cb(LV_SYMBOL_DOWNLOAD, "Update now", up_auto_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", up_auto_cb, 0);
    acts_show();
}
static bool up_auto_home_quiet(void)
{
    return !acts_open_now && npages == 1 && !lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN) && !wallpaper_screen_dark &&
           !sl_power_hides_ui() && !overlay_visible() && !qp_is_visible() && !is_playing();
}
static void up_auto_tick(const struct sl_ota_status *s)
{
    if (!global_settings.sloppy_update_auto) return;
    if (!up_auto.loaded) up_auto_load();
    uint32_t now_ms = sl_ms();
    /* our own look has its answer */
    if (up_auto.mine && s->net != SL_OTA_NET_CHECKING)
    {
        up_auto.mine = false;
        bool answered = s->net == SL_OTA_NET_NEWER || s->net == SL_OTA_NET_LATEST;
        sl_log("update: the daily look: %s", s->net == SL_OTA_NET_NEWER ? "a newer version" : answered ? "this is the newest" : "no answer, again in an hour");
        if (answered) { up_auto.last = up_auto_now(); up_auto_save(); }
        else up_auto.next_ms = now_ms + 60u * 60 * 1000;
    }
    /* a newer version, not turned down today: asked when home is quiet */
    long now = up_auto_now();
    bool declined = up_auto.no[0] && !strcmp(up_auto.no, s->net_version) &&
                    (!now || !up_auto.no_at || now - up_auto.no_at < UP_AUTO_DAY);
    if (s->net == SL_OTA_NET_NEWER && !declined && !up_auto.asked && up_auto_home_quiet() &&
        (s->state == SL_OTA_NONE || s->state == SL_OTA_REJECTED))
    {
        up_auto.asked = true;
        up_auto_ask(s);
    }
    /* the look itself */
    if (up_auto.mine || (up_auto.next_ms && (int32_t)(now_ms - up_auto.next_ms) < 0) || now_ms < 60000) return;
    if (!wf_online() || !up_battery_ok() || !s->key) return;
    if (s->net == SL_OTA_NET_CHECKING || s->net == SL_OTA_NET_DOWNLOADING || s->net == SL_OTA_NET_NEWER) return;
    if (s->state == SL_OTA_WORKING || s->state == SL_OTA_RECEIVING || s->state == SL_OTA_FOUND || s->state == SL_OTA_READY) return;
    /* a day since the last answer; a clock never set: once a start */
    bool due = now ? (!up_auto.last || now - up_auto.last >= UP_AUTO_DAY || now < up_auto.last) : !up_auto.looked;
    if (!due) return;
    up_auto.looked = up_auto.mine = true;
    up_auto.asked = false;
    up_auto.next_ms = now_ms + 60000;
    sl_ota_lang(up_lang_code());
    sl_ota_check_online();
}

/* the actions */
static void up_install_cb(lv_event_t *e) { (void)e; if (!sl_ota_install()) toast_warn("The update could not start"); }
static void up_check_cb(lv_event_t *e) { (void)e; sl_ota_check_online(); }
static void up_download_cb(lv_event_t *e) { (void)e; if (!sl_ota_download()) toast_warn("The update could not start"); }
static void up_net_cancel_cb(lv_event_t *e) { (void)e; sl_ota_net_cancel(); }
/* Online: ask for the newest release, then fetch it into the updater, which
 * checks it as it checks one from the card. Over Wi-Fi only. */
static void up_online(lv_obj_t *body, const struct sl_ota_status *s)
{
    lv_obj_t *g = up_card(body, "Online");
    char b[160], a[24];
    switch (s->net)
    {
        case SL_OTA_NET_CHECKING:
            up_label(g, "Checking online\xe2\x80\xa6", &ss_regular_18, C_SUB, false);
            break;
        case SL_OTA_NET_NEWER:
            snprintf(b, sizeof b, sl_tr("GabagoolOS %s is available"), s->net_version);
            up_label(g, b, &ss_semibold_23, C_TEXT, true);
            up_mb(a, sizeof a, s->net_size);
            up_label(g, a, &ss_regular_16, C_SUB, false);
            up_pill(g, "Download", true, up_download_cb);
            up_notes(body, s->net_notes);    /* what's in it, before the download */
            break;
        case SL_OTA_NET_LATEST:
            up_label(g, "You have the newest version.", &ss_regular_18, C_TEXT, true);
            up_pill(g, "Check for updates", false, up_check_cb);
            break;
        case SL_OTA_NET_FAILED:
            /* not on a network at all is said as that, not as the server's fault */
            if (!wf_st.connected) up_label(g, "Join a Wi-Fi network first", &ss_semibold_21, C_TEXT, true);
            else
            {
                up_label(g, "Couldn't reach the update server", &ss_semibold_21, C_TEXT, true);
                up_label(g, "Check Wi-Fi, then try again.", &ss_regular_16, C_SUB, true);
            }
            up_pill(g, "Try again", false, up_check_cb);
            break;
        default:
        {
            struct sl_wifi_status w;
            sl_net_wifi_status(&w);
            if (!w.connected) up_label(g, "Connect to Wi-Fi to check for updates online.", &ss_regular_16, C_SUB, true);
            up_pill(g, "Check for updates", true, up_check_cb);
            break;
        }
    }
    set_switch(set_group(body, NULL), "Check for updates automatically", "Once a day on Wi-Fi. Nothing downloads until you say so.",
               global_settings.sloppy_update_auto, up_auto_set);
}
static void up_cancel_cb(lv_event_t *e) { (void)e; sl_ota_cancel(); }
static void up_again_cb(lv_event_t *e) { (void)e; sl_ota_scan(); }
/* The new player is copied to the R1's flash before the restart (hiby/flash-run.c), so
 * its first start runs from there with full memory, not from RAM. 4 to 6 s; a failure
 * only leaves the next start in RAM. */
static void up_flash_copy(void)
{
#if defined(HIBY_R1) && !defined(SIMULATOR)
    char prog[300];
    snprintf(prog, sizeof prog, "%s/.rockbox/rockbox.r1", sl_net_card_root() ? sl_net_card_root() : "");
    uint32_t t0 = sl_ms();
    int why = flash_run_prepare(prog, FLASH_RUN_DIR);
    if (!why) sl_log("update: the new player's flash copy is made (%lu ms): its first start runs from it", (unsigned long)(sl_ms() - t0));
    else sl_log("update: no flash copy of the new player (%d): its first start runs from RAM", why);
#endif
}
/* On the way out: what plays paused and its place saved, then the swap and the new player's flash copy, 5 to
 * 12 s on the R1 with the screen standing still. Said first, and the words given time to come up: drawn at
 * once they were still on their first, see-through frame, so the page seemed stuck after the tap. The
 * watchdog is held: this is no freeze, and it was reported as one (GB-GU9M2). */
#define UP_LEAVE_MS 900
static int (*up_leaving)(void);
/* While the boot menu goes in: the whole screen, from the tap until the player restarts. HiBy's own installer
 * has the screen after that. */
static lv_obj_t *up_bm_cover;
static void up_bm_cover_show(void)
{
    if (up_bm_cover) return;
    lv_obj_t *c = up_bm_cover = box(lv_layer_top());
    lv_obj_set_size(c, W, H);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_BG), 0);   /* the theme's own, as its words are: white on black is ink on black in Light */
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it takes a tap */
    lv_obj_remove_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, SL_GUTTER, 0);
    lv_obj_t *t = text(c, "Installing the boot menu", &ss_semibold_30, C_TEXT);
    lv_obj_t *l = text(c, "Keep the card in and don't turn the player off. It comes back by itself in about a minute.", &ss_regular_21, C_TEXT);
    lv_obj_t *both[2] = { t, l };
    for (int i = 0; i < 2; i++)
    {
        lv_obj_set_width(both[i], W - 2 * 40);
        lv_label_set_long_mode(both[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(both[i], LV_TEXT_ALIGN_CENTER, 0);
    }
}
/* why the boot menu was not touched, in words */
static const char *up_bm_why(int why)
{
    return why == SL_OTA_E_DAMAGED ? "The boot menu file is damaged. Nothing was changed."
         : why == SL_OTA_E_NOTOURS ? "The boot menu file doesn't fit this player. Nothing was changed."
         : why == SL_OTA_E_CARD ? "Couldn't write to the card" : "Nothing changed. Try again.";
}
static void up_leave_now(lv_timer_t *t)
{
    (void)t;                             /* runs once, then goes by itself */
    int (*swap)(void) = up_leaving;
    if (audio_status() & AUDIO_STATUS_PLAY) audio_pause();
    settings_save();
    hist_flush();
    notes_flush();
    lv_refr_now(disp);
    start_copy_leave();
    uint32_t t0 = sl_ms();
    sl_beat_ms = 0;                      /* the loop's next pass starts it again */
    int why = swap();
    up_leaving = NULL;
    if (why)
    {
        sl_log("update: the swap did not happen (%d)", why);
        if (up_bm_cover) lv_obj_delete(up_bm_cover);
        up_bm_cover = NULL;
        toast_warn(swap == sl_ota_bootmenu_go ? up_bm_why(why) : "Nothing changed. Try again.");
        sl_ota_scan();
        return;
    }
    sl_log("update: the files were changed over in %lu ms", (unsigned long)(sl_ms() - t0));
    up_restarting = true;
    up_flash_copy();
    sl_log("update: restarting");        /* a clean end: the next start takes it for a crash without this word (log_last_end) */
    sl_log_flush();
    system_reboot();
}
static void up_leave(int (*swap)(void))
{
    if (up_leaving || up_restarting) return;   /* tapped twice */
    up_leaving = swap;
    nbanner_hide_now();                  /* a message still up would keep this one waiting */
    pop_hide_now();
    if (swap == sl_ota_bootmenu_go) up_bm_cover_show();
    else toast("Finishing the update\xe2\x80\xa6");
    lv_timer_set_repeat_count(lv_timer_create(up_leave_now, UP_LEAVE_MS, NULL), 1);
}
static void up_restart_cb(lv_event_t *e)
{
    (void)e;
    if (!up_battery_ok()) { toast_warn("Charge to 30% first, or plug in a charger."); return; }
    up_leave(sl_ota_swap);
}
static void up_revert_go_cb(lv_event_t *e) { (void)e; up_leave(sl_ota_revert); }
static void up_revert_keep_cb(lv_event_t *e) { (void)e; page_pop(); }
static void up_revert_page(void)
{
    lv_obj_t *p, *body = page_new("Previous version", &p);
    char what[240], go[64];
    snprintf(what, sizeof what, sl_tr("The player restarts on GabagoolOS %s. Your settings, music, playlists and saves stay as they are."),
             up_st.prev_version);
    snprintf(go, sizeof go, sl_tr("Go back to %s"), up_st.prev_version);
    set_confirm(body, "RESTART", what, "Stay on this version", "Keep listening", up_revert_keep_cb, go, "Restart now",
                up_revert_go_cb, false);
    page_push(p);
}
static void up_revert_cb(lv_event_t *e) { (void)e; up_revert_page(); }

/* the boot menu an update carried: HiBy's recovery puts it in on a restart */
static const char *up_bm_line(int bm)
{
    return bm == SL_OTA_BM_FAILED ? "The player started with the old one. Try again, with the player charging."
                                  : "The player restarts and installs its new boot menu. It takes about a minute. Keep the card in and don't turn it off.";
}
static void up_bm_go(void)
{
    /* more than an update asks, charger or not: a battery that dies while HiBy's recovery writes leaves the
     * player in recovery until it is charged and has done it again */
    if (battery_level() < SL_OTA_BM_BATTERY) { toast_warn("Charge to 50% first."); return; }
    up_leave(sl_ota_bootmenu_go);
}
static void up_bm_go_cb(lv_event_t *e) { (void)e; up_bm_go(); }
static bool up_bm_asked;                 /* this start */
static int up_bm_open;                   /* the boot menu the sheet up now asks about: closed, by a button or a tap beside it, is answered */
static bool up_bm_asks(const struct sl_ota_status *s)
{
    return s->bm == SL_OTA_BM_FAILED || (s->bm == SL_OTA_BM_DUE && s->bm_ask && s->bm_id != global_settings.sloppy_bootmenu_asked);
}
/* Answered: not asked about this boot menu again, at any start; another one is. Not when it is only shown: a player
 * that restarts or sleeps with the question up asks it again. */
static void up_bm_answered(void)
{
    if (!up_bm_open || acts_open_now) return;
    global_settings.sloppy_bootmenu_asked = up_bm_open;
    up_bm_open = 0;
    settings_save();
}
static void up_bm_sheet_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (!k) return;
    if (battery_level() < SL_OTA_BM_BATTERY) up_bm_open = 0;   /* wanted, but not now: asked again at the next start */
    up_bm_go();
}
static void up_bm_sheet(int bm)
{
    acts_begin();
    lyr_sheet_head(bm == SL_OTA_BM_FAILED ? "The boot menu didn't install" : "Install the new boot menu", up_bm_line(bm));
    acts_row_cb(LV_SYMBOL_DOWNLOAD, "Install now", up_bm_sheet_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", up_bm_sheet_cb, 0);
    acts_show();
}

/* the page */
static void up_fill(void)
{
    if (!up_box) return;
    lv_obj_clean(up_box);
    up_bar = up_line = up_title = NULL;
    lv_obj_t *body = up_box;
    const struct sl_ota_status *s = &up_st;
    char t[160], l[240], b[200], a[24];
    if (!s->key || (s->state == SL_OTA_REJECTED && (s->why == SL_OTA_E_NOKEY || s->why == SL_OTA_E_NOCRYPTO)))
    {
        up_version_card(body, NULL, C_SUB);
        up_why_words(&(struct sl_ota_status){ .why = s->key ? s->why : SL_OTA_E_NOKEY }, t, sizeof t, l, sizeof l);
        sl_empty(body, IC_LOCK, 80, t, l, SL_INSET);
    }
    else switch (s->state)
    {
        case SL_OTA_FOUND:
        {
            up_version_card(body, NULL, C_SUB);
            lv_obj_t *g = up_card(body, s->file[0] ? "Found on the card" : s->from_net ? "Downloaded" : "Sent from the phone remote");
            snprintf(b, sizeof b, "GabagoolOS %s", s->version);
            up_label(g, b, &ss_semibold_23, C_TEXT, false);
            up_mb(a, sizeof a, s->size);
            if (s->file[0]) snprintf(l, sizeof l, "%s \xc2\xb7 %s", a, s->file);
            else snprintf(l, sizeof l, "%s", a);
            up_label(g, l, &ss_regular_16, C_SUB, false);
            up_pill(g, "Install", true, up_install_cb);
            up_notes(body, s->notes);
            if (s->boot_menu) opt_note(body, "This update also brings a new boot menu. After the restart, GabagoolOS asks to install it: one more restart, about a minute.");
            break;
        }
        case SL_OTA_WORKING:
        case SL_OTA_RECEIVING:
        {
            up_version_card(body, NULL, C_SUB);
            lv_obj_t *g = up_card(body, NULL);
            up_title = up_label(g, s->state != SL_OTA_RECEIVING ? "Checking the update" : s->from_net ? "Downloading" : "Receiving from the phone remote",
                                &ss_semibold_21, C_TEXT, false);
            up_bar_make(g, 0);
            up_line = up_label(g, "", &ss_regular_16, C_SUB, false);
            if (s->state == SL_OTA_WORKING) up_pill(g, "Cancel", false, up_cancel_cb);
            else if (s->from_net) up_pill(g, "Cancel", false, up_net_cancel_cb);
            up_progress();
            opt_note(body, "Nothing on the player changes until you restart. You can keep listening.");
            break;
        }
        case SL_OTA_READY:
        {
            up_version_card(body, NULL, C_SUB);
            lv_obj_t *g = up_card(body, NULL);
            lv_obj_t *row = box(g);
            lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(row, SL_SP_S, 0);
            lv_obj_set_style_pad_bottom(row, sl_line_h(&ss_semibold_21) - lv_font_get_line_height(&ss_semibold_21), 0);   /* Arabic descenders */
            lv_obj_set_style_base_dir(row, set_rtl() ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR, 0);
            text(row, LV_SYMBOL_OK, &sl_sym_22, C_ACCENT_TXT);
            lv_obj_t *v = text(row, "Verified", &ss_semibold_21, C_ACCENT_TXT);
            lv_obj_set_flex_grow(v, 1);
            set_align(v);
            sl_label_deep(v);                 /* Arabic's marks below stay in the row */
            snprintf(b, sizeof b, sl_tr("GabagoolOS %s is checked and ready."), s->version);
            up_label(g, b, &ss_semibold_23, C_TEXT, true);
            sl_count(l, sizeof l, s->changed, "%s file changes. Your settings and music stay.", "%s files change. Your settings and music stay.");
            up_label(g, l, &ss_regular_16, C_SUB, true);
            up_pill(g, "Restart to update", true, up_restart_cb);
            if (!up_battery_ok()) up_label(g, "Charge to 30% first, or plug in a charger.", &ss_regular_16, C_ACCENT_TXT, true);
            up_notes(body, s->notes);
            if (s->boot_menu) opt_note(body, "This update also brings a new boot menu. After the restart, GabagoolOS asks to install it: one more restart, about a minute.");
            opt_note(body, "If the new version doesn't start, hold Volume Down while the player starts, then Tools > Run script > GabagoolOS - undo update.sh.");
            break;
        }
        case SL_OTA_REJECTED:
        {
            up_version_card(body, NULL, C_SUB);
            up_why_words(s, t, sizeof t, l, sizeof l);
            lv_obj_t *c = sl_empty(body, IC_G_WARNING, 80, t, l, SL_INSET);
            sl_empty_action(c, "Look again", up_again_cb, NULL);
            if (s->file[0]) { snprintf(b, sizeof b, "%s: %s", sl_tr("File"), s->file); opt_note(body, b); }
            break;
        }
        case SL_OTA_LOOKING:
            up_version_card(body, "Looking for an update\xe2\x80\xa6", C_SUB);
            break;
        default:
        {
            if (s->trial || s->notes[0])
            {
                snprintf(b, sizeof b, sl_tr("Updated to GabagoolOS %s"), SL_VERSION);
                up_version_card(body, b, C_ACCENT_TXT);
                up_online(body, s);            /* updated once, still asked of again */
                up_notes(body, s->notes);
                break;
            }
            up_version_card(body, NULL, C_SUB);
            up_online(body, s);
            opt_note(body, "Or copy a .gbupdate file to the top of the card, or send it from the phone remote (Wi-Fi > Phone remote).");
            break;
        }
    }
    if (s->bm && s->state != SL_OTA_WORKING)
    {
        lv_obj_t *g = up_card(body, "Boot menu");
        up_label(g, s->bm == SL_OTA_BM_FAILED ? "The boot menu didn't install" : "A new boot menu is ready", &ss_semibold_21, C_TEXT, true);
        up_label(g, up_bm_line(s->bm), &ss_regular_16, C_SUB, true);
        up_pill(g, "Install the boot menu", true, up_bm_go_cb);
    }
    if (s->prev && s->state != SL_OTA_WORKING)
    {
        lv_obj_t *g = set_group(body, "Previous version");
        snprintf(b, sizeof b, sl_tr("Go back to %s"), s->prev_version);
        set_action(g, LV_SYMBOL_LOOP, 0x66738a, b, NULL, up_revert_cb, NULL);
    }
    opt_note(body, "Updates only replace GabagoolOS's own program files. Your settings, music, playlists, saves and covers are never touched.");
}
static int up_shape_of(const struct sl_ota_status *s)
{
    return s->bm << 17 | s->from_net << 16 | s->net << 13 | s->key << 12 | s->prev << 11 | (s->trial || s->notes[0]) << 10 | s->state << 5 | s->why;
}
static void up_page_deleted(lv_event_t *e) { (void)e; up_page_obj = up_box = up_bar = up_line = up_title = NULL; }
static void update_page(void)
{
    lv_obj_t *p, *body = page_new("Software update", &p);
    up_page_obj = p;
    lv_obj_add_event_cb(p, up_page_deleted, LV_EVENT_DELETE, NULL);
    up_box = box(body);
    lv_obj_set_size(up_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(up_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(up_box, SL_SP_S, 0);   /* the last note's Arabic marks stay inside */
    sl_ota_lang(up_lang_code());
    sl_ota_status(&up_st);
    if (up_st.state != SL_OTA_WORKING && up_st.state != SL_OTA_RECEIVING && up_st.state != SL_OTA_READY) sl_ota_scan();
    sl_ota_status(&up_st);
    up_seq = up_st.seq;
    up_shape = up_shape_of(&up_st);
    up_fill();
    page_push(p);
}
static const char *set_v_update(void)
{
    if (up_st.state == SL_OTA_FOUND || up_st.state == SL_OTA_READY) return "Update ready";
    if (up_st.net == SL_OTA_NET_NEWER) return "Update available";
    return SL_VERSION;
}

/* with the UI tick */
static void up_poll(void)
{
    if (!up_since_ms) up_since_ms = sl_ms() | 1;
    struct sl_ota_status s;
    sl_ota_status(&s);
    /* a start that found a swap half done: once home is up, the right build */
    if (s.restart && !up_restarting && sl_ms() - up_since_ms > 2500)
    {
        up_restarting = true;
        toast("Finishing the update\xe2\x80\xa6");
        settings_save();
        sl_log("update: restarting to finish");
        sl_log_flush();
        system_reboot();
    }
    if (s.trial && sl_ms() - up_since_ms > SL_OTA_HEALTHY_MS) sl_ota_healthy();
    if (!s.trial && !s.restart) up_auto_tick(&s);
    /* a boot menu to put in: asked once a start, when the new build is kept, if it is one to ask about; one the
     * owner has just tried to put in and that did not take is always said. Not before there is the battery for it */
    up_bm_answered();
    if (up_bm_asks(&s) && !up_bm_asked && !acts_open_now && !s.trial && !s.restart && sl_ms() - up_since_ms > 6000 && battery_level() >= SL_OTA_BM_BATTERY)
    {
        up_bm_asked = true;
        up_bm_sheet(s.bm);
        if (s.bm == SL_OTA_BM_DUE) up_bm_open = s.bm_id;
    }
    if (s.updated_to[0])
    {
        char b[160];
        snprintf(b, sizeof b, sl_tr("Updated to GabagoolOS %s. See what's new in Settings > System."), s.updated_to);
        notify_ex(NS_SYSTEM, NOTE_INFO, 0, NA_UPDATE, "update", b);
        sl_ota_seen();
    }
    /* a new update found: said once, quietly */
    if ((s.state == SL_OTA_FOUND || s.state == SL_OTA_READY) && strcmp(up_noticed, s.version))
    {
        snprintf(up_noticed, sizeof up_noticed, "%s", s.version);
        if (s.state == SL_OTA_FOUND && !up_page_obj)   /* on the page it shows itself */
            notify_ex(NS_SYSTEM, NOTE_INFO, 0, NA_UPDATE, "update", "An update is ready to install. Open Settings > System.");
    }
    /* bytes coming in change no state: the bar and its line follow them all the same */
    if (s.seq == up_seq && s.rx == up_st.rx && s.done == up_st.done) return;
    up_seq = s.seq;
    up_st = s;
    if (!up_box) return;
    int shape = up_shape_of(&s);
    if (shape != up_shape) { up_shape = shape; up_fill(); }
    else up_progress();
}
/* at start: the card's top looked at once things have settled */
static void up_boot_scan(lv_timer_t *t)
{
    lv_timer_delete(t);
    sl_ota_lang(up_lang_code());
    sl_ota_scan();
}
