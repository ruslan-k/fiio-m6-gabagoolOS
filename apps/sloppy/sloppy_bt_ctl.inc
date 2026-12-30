/*
 * Adaptive multi-brand Bluetooth Headphone Settings & Soundcore Sleep A20/A30
 * control UI for GabagoolOS (opened via the gear icon next to a headphone name).
 *
 * Included directly by sloppy_bluetooth.inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <time.h>

/* Forward declaration into sloppy_noise.inc for live Noise Wall mix export */
static void nw_get_current_cfg(uint8_t ch[7], uint8_t *tone, uint8_t *master,
                               char *summary, size_t cap);

#if defined(FIIO_M6_LINUX)
static bool sl_bt_caps_read(struct m6_bt_caps *out)
{
    return m6_bt_caps_get(out);
}
static bool sl_bt_ctl_exec(const char *cmd)
{
    return m6_bt_ctl_send(cmd);
}
#else
struct m6_bt_switch_cap { char id[24]; char label[40]; bool val; };
struct m6_bt_action_cap { char id[24]; char label[40]; };
struct m6_bt_alarm_cap  { bool present; uint8_t id; bool enabled; uint16_t minutes; uint8_t days_mask; uint8_t tune; uint8_t volume; uint8_t snooze_min; };
#define M6_BT_CAPS_MAX_SWITCHES 10
#define M6_BT_CAPS_MAX_ACTIONS   6
#define M6_BT_CAPS_MAX_ALARMS    7
struct m6_bt_caps {
    bool valid;
    char driver[24], brand[24], model[64], fw[24];
    char anc_modes[128]; int anc_cur;
    char anc_level_label[32]; int anc_level, anc_level_min, anc_level_max;
    char eq_presets[192]; int eq_cur;
    int switch_count; struct m6_bt_switch_cap switches[M6_BT_CAPS_MAX_SWITCHES];
    int action_count; struct m6_bt_action_cap actions[M6_BT_CAPS_MAX_ACTIONS];
    bool sleep_supported, sleep_is_a30;
    uint8_t sleep_mode, sleep_default; int sleep_vol;
    bool sleep_playing; uint8_t sleep_slot, sleep_slot_count; char sleep_slots[128];
    bool sleep_timer_on; uint16_t sleep_timer_min, sleep_timer_max; uint32_t sleep_timer_left_s;
    bool sleep_auto_switch; uint8_t sleep_post_action;
    uint8_t alarm_max; bool alarm_has_vol, alarm_has_snooze; char alarm_tunes[96];
    struct m6_bt_alarm_cap alarms[M6_BT_CAPS_MAX_ALARMS];
    bool upload_supported; char upload_state[16]; int upload_pct; char upload_err[64];
};
static bool sl_bt_caps_read(struct m6_bt_caps *out)
{
    if (out) { memset(out, 0, sizeof *out); out->anc_cur = -1; out->eq_cur = -1; out->sleep_vol = -1; }
    return false;
}
static bool sl_bt_ctl_exec(const char *cmd) { (void)cmd; return false; }
#endif

/* Static backing storage for opt_chips() option strings (opt_chips keeps pointers).
 * Separate buffers for the main Bluetooth page vs the Device Settings page so
 * OPT_LINE mode never reads pointers overwritten by the other page. */
#define SL_BT_MAX_CHIPS 12
static char sl_bt_main_anc_buf[128];
static const char *sl_bt_main_anc_ptrs[SL_BT_MAX_CHIPS];
static int sl_bt_main_anc_n;

static char sl_bt_dev_anc_buf[128];
static const char *sl_bt_dev_anc_ptrs[SL_BT_MAX_CHIPS];
static int sl_bt_dev_anc_n;

static char sl_bt_eq_buf[192];
static const char *sl_bt_eq_ptrs[SL_BT_MAX_CHIPS];
static int sl_bt_eq_n;

static char sl_bt_tune_buf[96];
static const char *sl_bt_tune_ptrs[SL_BT_MAX_CHIPS];
static int sl_bt_tune_n;

static char sl_bt_slot_buf[128];
static const char *sl_bt_slot_ptrs[SL_BT_MAX_CHIPS];
static uint8_t sl_bt_slot_ids[SL_BT_MAX_CHIPS];
static int sl_bt_slot_n;

/* Split a pipe-separated string into static buffer + pointer array. */
static int sl_bt_split_pipe(const char *src, char *buf, size_t bcap,
                            const char **ptrs, int max_n)
{
    if (!src || !src[0])
        return 0;
    strlcpy(buf, src, bcap);
    int n = 0;
    char *p = buf;
    while (*p && n < max_n) {
        ptrs[n++] = p;
        char *bar = strchr(p, '|');
        if (!bar)
            break;
        *bar = '\0';
        p = bar + 1;
    }
    return n;
}

/* Live Device Settings page handles & state */
static lv_obj_t *sl_bt_dev_page_obj;
static lv_obj_t *sl_bt_dev_body;
static lv_obj_t *sl_bt_upload_bar;
static lv_obj_t *sl_bt_upload_lbl;
static char sl_bt_dev_mac[18];
static char sl_bt_dev_name[HIBY_BT_NAME_LEN];
static struct m6_bt_caps sl_bt_dev_caps_shown;
static struct hiby_bt_aap sl_bt_dev_aap_shown;
static bool sl_bt_dev_linked_shown;
static bool sl_bt_dev_dragging;
static bool sl_bt_dev_dirty;
static char sl_bt_upload_last_st[16];

static void sl_bt_dev_rebuild(void);

static void sl_bt_upload_toast_check(void)
{
    struct m6_bt_caps c;
    if (!sl_bt_caps_read(&c) || !c.valid || !c.upload_supported) {
        sl_bt_upload_last_st[0] = '\0';
        return;
    }
    if (strcmp(c.upload_state, sl_bt_upload_last_st) == 0)
        return;
    bool was_running = (strcmp(sl_bt_upload_last_st, "encoding") == 0 ||
                        strcmp(sl_bt_upload_last_st, "uploading") == 0);
    if (strcmp(c.upload_state, "done") == 0 && was_running) {
        toast("Noise Wall uploaded to earbuds!");
    } else if (strcmp(c.upload_state, "error") == 0 && sl_bt_upload_last_st[0]) {
        char emsg[96];
        snprintf(emsg, sizeof emsg, "Upload failed: %s",
                 c.upload_err[0] ? c.upload_err : "check earbuds");
        toast_warn(emsg);
    }
    strlcpy(sl_bt_upload_last_st, c.upload_state, sizeof sl_bt_upload_last_st);
}

static void sl_bt_format_upload_lbl(const struct m6_bt_caps *c, char *out, size_t cap)
{
    if (strcmp(c->upload_state, "encoding") == 0) {
        snprintf(out, cap, "%s…", c->upload_err[0] ? c->upload_err : "Encoding Noise Wall SBC");
    } else if (strcmp(c->upload_state, "uploading") == 0) {
        if (c->upload_pct > 0)
            snprintf(out, cap, "%s… %d%%",
                     c->upload_err[0] ? c->upload_err : "Uploading Noise Wall",
                     c->upload_pct);
        else
            snprintf(out, cap, "%s…",
                     c->upload_err[0] ? c->upload_err : "Starting BES upload");
    } else if (strcmp(c->upload_state, "done") == 0) {
        snprintf(out, cap, "Noise Wall uploaded to earbuds (100%%)");
    } else if (strcmp(c->upload_state, "error") == 0) {
        snprintf(out, cap, "Upload failed: %s",
                 c->upload_err[0] ? c->upload_err : "unknown error");
    } else {
        out[0] = '\0';
    }
}

static void sl_bt_dev_scroll_end_cb(lv_event_t *e)
{
    (void)e;
    if (sl_bt_dev_dirty && !sl_bt_dev_dragging) {
        sl_bt_dev_dirty = false;
        sl_bt_refresh_soon();
    }
}

/* Attach ONLY safe interaction events to a slider (never LV_EVENT_ALL, which
 * fires LV_EVENT_DELETE while sibling labels are already freed/shifted). */
static void sl_bt_bind_slider(lv_obj_t *sl, lv_event_cb_t cb, lv_obj_t *val_lbl)
{
    lv_obj_add_event_cb(sl, cb, LV_EVENT_PRESSED, val_lbl);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_PRESSING, val_lbl);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_VALUE_CHANGED, val_lbl);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_RELEASED, val_lbl);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_PRESS_LOST, val_lbl);
}

/* ---- Universal Control Callbacks ---- */

static void sl_bt_ctl_anc_cb(int idx)
{
    if (idx < 0)
        return;
    char cmd[32];
    snprintf(cmd, sizeof cmd, "anc %d", idx);
    if (!sl_bt_ctl_exec(cmd))
        toast_warn("Headphones did not accept noise mode.");
}

static void sl_bt_ctl_anc_lvl_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_PRESSED &&
        code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED &&
        code != LV_EVENT_PRESS_LOST)
        return;
    lv_obj_t *s = lv_event_get_current_target(e);
    lv_obj_t *vl = (lv_obj_t *)lv_event_get_user_data(e);
    int v = lv_slider_get_value(s);
    if (vl) {
        char b[16];
        snprintf(b, sizeof b, "%d", v);
        label_if_changed(vl, b);
    }
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        sl_bt_dev_dragging = true;
    } else if (code == LV_EVENT_RELEASED) {
        sl_bt_dev_dragging = false;
        char cmd[32];
        snprintf(cmd, sizeof cmd, "anc_level %d", v);
        sl_bt_ctl_exec(cmd);
        if (sl_bt_dev_dirty) {
            sl_bt_dev_dirty = false;
            sl_bt_refresh_soon();
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        sl_bt_dev_dragging = false;
        if (sl_bt_dev_dirty) {
            sl_bt_dev_dirty = false;
            sl_bt_refresh_soon();
        }
    }
}

static void sl_bt_ctl_eq_cb(int idx)
{
    if (idx < 0)
        return;
    char cmd[32];
    snprintf(cmd, sizeof cmd, "eq %d", idx);
    if (!sl_bt_ctl_exec(cmd))
        toast_warn("Headphones did not accept EQ preset.");
}

static void sl_bt_ctl_sw_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= sl_bt_dev_caps_shown.switch_count)
        return;
    lv_obj_t *sw = lv_event_get_current_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    char cmd[64];
    snprintf(cmd, sizeof cmd, "sw %s %d", sl_bt_dev_caps_shown.switches[idx].id, on ? 1 : 0);
    if (!sl_bt_ctl_exec(cmd))
        toast_warn("Could not update headphone setting.");
}

static void sl_bt_ctl_act_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= sl_bt_dev_caps_shown.action_count)
        return;
    char cmd[64];
    snprintf(cmd, sizeof cmd, "act %s", sl_bt_dev_caps_shown.actions[idx].id);
    if (sl_bt_ctl_exec(cmd))
        toast(sl_bt_dev_caps_shown.actions[idx].label);
    else
        toast_warn("Command failed.");
}

/* ---- Soundcore Sleep A20 / A30 Controls ---- */

static const char *const sl_bt_sleep_mode_names[] = { "Bluetooth", "Sleep (Local)" };
static const char *const sl_bt_post_action_names[] = { "Stop audio", "Switch to Sleep" };
static const char *const sl_bt_snooze_names[] = { "Off", "5 min", "10 min" };

static void sl_bt_sleep_mode_cb(int idx)
{
    if (idx < 0)
        return;
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_mode %d", idx ? 1 : 0);
    if (!sl_bt_ctl_exec(cmd))
        toast_warn("Could not switch listening mode.");
    else if (idx)
        toast("Sleep mode active · Tap Bluetooth to return");
    else
        toast("Switching back to Bluetooth audio…");
}

static void sl_bt_sleep_default_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_default %d", on ? 1 : 0);
    sl_bt_ctl_exec(cmd);
}

static int sl_bt_sleep_vol_last = 50;

static void sl_bt_sleep_vol_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_PRESSED &&
        code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED &&
        code != LV_EVENT_PRESS_LOST)
        return;
    lv_obj_t *s = lv_event_get_current_target(e);
    lv_obj_t *vl = (lv_obj_t *)lv_event_get_user_data(e);
    int v = lv_slider_get_value(s);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        sl_bt_dev_dragging = true;
        sl_bt_sleep_vol_last = v;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        if (!sl_bt_dev_dragging) {
            /* Step from -/+ buttons (opt_step): move cleanly in 5% steps so every
             * tap hits a distinct hardware register step on Sleep A30 (0..65). */
            int sv = v;
            if (v > sl_bt_sleep_vol_last) {
                sv = ((sl_bt_sleep_vol_last + 2) / 5 + 1) * 5;
                if (sv > 100) sv = 100;
            } else if (v < sl_bt_sleep_vol_last) {
                sv = (sl_bt_sleep_vol_last >= 3) ? ((sl_bt_sleep_vol_last - 3) / 5) * 5 : 0;
            }
            if (sv != v) {
                lv_slider_set_value(s, sv, LV_ANIM_OFF);
                v = sv;
            }
        }
        sl_bt_sleep_vol_last = v;
    }
    if (vl) {
        char b[16];
        snprintf(b, sizeof b, "%d%%", v);
        label_if_changed(vl, b);
    }
    if (code == LV_EVENT_RELEASED) {
        sl_bt_dev_dragging = false;
        sl_bt_sleep_vol_last = v;
        char cmd[32];
        snprintf(cmd, sizeof cmd, "sleep_vol %d", v);
        sl_bt_ctl_exec(cmd);
        if (sl_bt_dev_dirty) {
            sl_bt_dev_dirty = false;
            sl_bt_refresh_soon();
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        sl_bt_dev_dragging = false;
        if (sl_bt_dev_dirty) {
            sl_bt_dev_dirty = false;
            sl_bt_refresh_soon();
        }
    }
}

static void sl_bt_sleep_slot_cb(int idx)
{
    if (idx < 0 || idx >= sl_bt_slot_n)
        return;
    uint8_t sid = sl_bt_slot_ids[idx];
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_play %u 1", (unsigned)sid);
    if (sl_bt_ctl_exec(cmd)) {
        char msg[48];
        snprintf(msg, sizeof msg, "Selected %s", sl_bt_slot_ptrs[idx]);
        toast(msg);
    } else {
        toast_warn("Could not switch sleep sound.");
    }
}

static void sl_bt_sleep_preview_cb(lv_event_t *e)
{
    (void)e;
    if (!sl_bt_dev_caps_shown.sleep_mode) {
        /* Sleep A30 ignores 13 02 while in Bluetooth mode: switch to Sleep mode
         * directly so the stored local sleep sound begins playing right away. */
        if (sl_bt_ctl_exec("sleep_mode 1"))
            toast("Sleep mode active · Playing local sound");
        else
            toast_warn("Could not switch to Sleep mode.");
        return;
    }
    bool next = !sl_bt_dev_caps_shown.sleep_playing;
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_play %u %d",
             (unsigned)sl_bt_dev_caps_shown.sleep_slot, next ? 1 : 0);
    if (sl_bt_ctl_exec(cmd))
        toast(next ? "Playing local sleep sound…" : "Stopped local sleep sound");
    else
        toast_warn("Could not toggle local sleep sound.");
}

static void sl_bt_sleep_auto_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_auto_switch %d", on ? 1 : 0);
    sl_bt_ctl_exec(cmd);
}

static void sl_bt_sleep_post_cb(int idx)
{
    char cmd[32];
    snprintf(cmd, sizeof cmd, "sleep_post_action %d", idx ? 1 : 0);
    sl_bt_ctl_exec(cmd);
}

/* ---- Sleep Timer & Clock Schedule Subpage ---- */

static lv_obj_t *sl_bt_tmr_page_obj;
static lv_obj_t *sl_bt_tmr_hr_roller;
static lv_obj_t *sl_bt_tmr_min_roller;

static const int sl_bt_tmr_vals_a30[] = { 0, 15, 30, 45, 60, 90, 120, 180, 240 };
static const char *const sl_bt_tmr_lbls_a30[] = {
    "Off", "15m", "30m", "45m", "1h", "1.5h", "2h", "3h", "4h"
};
static const int sl_bt_tmr_vals_a20[] = { 0, 30, 60, 90, 120, 180, 240, 360, 480 };
static const char *const sl_bt_tmr_lbls_a20[] = {
    "Off", "30m", "1h", "1.5h", "2h", "3h", "4h", "6h", "8h"
};

static void sl_bt_tmr_chip_cb(int idx)
{
    if (idx < 0 || idx >= 9)
        return;
    bool a30 = sl_bt_dev_caps_shown.sleep_is_a30;
    int mins = a30 ? sl_bt_tmr_vals_a30[idx] : sl_bt_tmr_vals_a20[idx];
    char cmd[48];
    if (mins == 0) {
        snprintf(cmd, sizeof cmd, "sleep_timer 0 %u %u",
                 (unsigned)(sl_bt_dev_caps_shown.sleep_timer_min ? sl_bt_dev_caps_shown.sleep_timer_min : 30u),
                 (unsigned)sl_bt_dev_caps_shown.sleep_post_action);
        sl_bt_ctl_exec(cmd);
        toast("Sleep timer off");
    } else {
        snprintf(cmd, sizeof cmd, "sleep_timer 1 %d %u", mins,
                 (unsigned)sl_bt_dev_caps_shown.sleep_post_action);
        sl_bt_ctl_exec(cmd);
        char msg[48];
        snprintf(msg, sizeof msg, "Timer set: %d min", mins);
        toast(msg);
    }
}

static void sl_bt_tmr_sched_apply_cb(lv_event_t *e)
{
    (void)e;
    if (!sl_bt_tmr_hr_roller || !sl_bt_tmr_min_roller)
        return;
    int th = (int)lv_roller_get_selected(sl_bt_tmr_hr_roller) % 24;
    int tm_m = ((int)lv_roller_get_selected(sl_bt_tmr_min_roller) % 12) * 5;
    time_t now = time(NULL);
    struct tm lt;
    if (!localtime_r(&now, &lt)) {
        toast_warn("Clock unavailable.");
        return;
    }
    int now_min = lt.tm_hour * 60 + lt.tm_min;
    int tgt_min = th * 60 + tm_m;
    int diff = tgt_min - now_min;
    if (diff <= 0) diff += 1440;
    int max_m = sl_bt_dev_caps_shown.sleep_timer_max ? (int)sl_bt_dev_caps_shown.sleep_timer_max : 240;
    bool clamped = false;
    if (diff > max_m) {
        diff = max_m;
        clamped = true;
    }
    char cmd[48];
    snprintf(cmd, sizeof cmd, "sleep_timer 1 %d %u", diff,
             (unsigned)sl_bt_dev_caps_shown.sleep_post_action);
    if (sl_bt_ctl_exec(cmd)) {
        char msg[72];
        if (clamped)
            snprintf(msg, sizeof msg, "Clamped to max %d min (%02d:%02d)", diff, th, tm_m);
        else
            snprintf(msg, sizeof msg, "Scheduled for %02d:%02d (%d min)", th, tm_m, diff);
        toast(msg);
        page_pop();
    } else {
        toast_warn("Could not set schedule.");
    }
}

static void sl_bt_tmr_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != sl_bt_tmr_page_obj)
        return;
    sl_bt_tmr_page_obj = sl_bt_tmr_hr_roller = sl_bt_tmr_min_roller = NULL;
}

static lv_obj_t *sl_bt_make_roller(lv_obj_t *parent, const char *opts, int sel, int w)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(r, 3);
    lv_roller_set_selected(r, (uint32_t)sel, LV_ANIM_OFF);
    lv_obj_set_width(r, w);
    lv_obj_set_style_text_font(r, &ss_semibold_23, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_text_color(r, lv_color_hex(sl_accent_ink()), LV_PART_SELECTED);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_ACCENT), LV_PART_SELECTED);
    lv_obj_set_style_radius(r, sl_zune() ? 0 : SL_R_MD, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    return r;
}

static const char SL_BT_HOURS_OPTS[] =
    "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n"
    "12\n13\n14\n15\n16\n17\n18\n19\n20\n21\n22\n23";
static const char SL_BT_MIN5_OPTS[] =
    "00\n05\n10\n15\n20\n25\n30\n35\n40\n45\n50\n55";
static const char SL_BT_MIN1_OPTS[] =
    "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n"
    "10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n"
    "20\n21\n22\n23\n24\n25\n26\n27\n28\n29\n"
    "30\n31\n32\n33\n34\n35\n36\n37\n38\n39\n"
    "40\n41\n42\n43\n44\n45\n46\n47\n48\n49\n"
    "50\n51\n52\n53\n54\n55\n56\n57\n58\n59";

static void sl_bt_sleep_timer_page_cb(lv_event_t *e)
{
    (void)e;
    const struct m6_bt_caps *c = &sl_bt_dev_caps_shown;
    lv_obj_t *p, *body = page_new("Auto-stop & schedule", &p);
    sl_bt_tmr_page_obj = p;
    lv_obj_add_event_cb(p, sl_bt_tmr_deleted, LV_EVENT_DELETE, NULL);

    lv_obj_t *g = set_group(body, "COUNTDOWN TIMER");
    int sel = 0;
    if (c->sleep_timer_on) {
        const int *vals = c->sleep_is_a30 ? sl_bt_tmr_vals_a30 : sl_bt_tmr_vals_a20;
        for (int i = 1; i < 9; i++) {
            if (vals[i] == (int)c->sleep_timer_min) { sel = i; break; }
        }
    }
    opt_chips(g, c->sleep_is_a30 ? sl_bt_tmr_lbls_a30 : sl_bt_tmr_lbls_a20, 9, sel, sl_bt_tmr_chip_cb);

    g = set_group(body, "WHEN TIMER ENDS");
    opt_chips(g, sl_bt_post_action_names, 2, c->sleep_post_action ? 1 : 0, sl_bt_sleep_post_cb);
    lv_obj_t *asw = set_switch_ex(g, LV_SYMBOL_LOOP, 0x2d7ff0, "Auto-switch once asleep",
                                  "Switch automatically when earbuds detect sleep",
                                  c->sleep_auto_switch, NULL);
    lv_obj_add_event_cb(asw, sl_bt_sleep_auto_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    g = set_group(body, "SCHEDULE BY CLOCK TIME");
    time_t now = time(NULL) + 3600;
    struct tm lt;
    memset(&lt, 0, sizeof lt);
    localtime_r(&now, &lt);
    lv_obj_t *row = box(g);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(row, SL_GUTTER, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);
    sl_bt_tmr_hr_roller = sl_bt_make_roller(row, SL_BT_HOURS_OPTS, ((lt.tm_hour % 24) + 24) % 24, 110);
    text(row, ":", &ss_semibold_23, C_TEXT);
    sl_bt_tmr_min_roller = sl_bt_make_roller(row, SL_BT_MIN5_OPTS, (((lt.tm_min / 5) % 12) + 12) % 12, 110);
    set_action(g, LV_SYMBOL_OK, 0x2d7ff0, "Apply scheduled time", NULL,
               sl_bt_tmr_sched_apply_cb, NULL);
    opt_note(body, "Converts your target clock time into an earbud countdown timer (up to the earbud's maximum limit).");
    page_push(p);
}

/* ---- Earbud Internal Alarm Editor Subpage ---- */

static struct m6_bt_alarm_cap sl_bt_al_edit;
static bool sl_bt_al_is_existing;
static lv_obj_t *sl_bt_al_page_obj;
static lv_obj_t *sl_bt_al_hr_roller;
static lv_obj_t *sl_bt_al_min_roller;
static lv_obj_t *sl_bt_al_day_btns[7];
static lv_obj_t *sl_bt_al_vol_sl;

/* Soundcore alarm days_mask: bit 6=Mon, 5=Tue, 4=Wed, 3=Thu, 2=Fri, 1=Sat, 7=Sun */
static const uint8_t sl_bt_day_bits[7] = { 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x80u };
static const char *const sl_bt_day_lbls[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };

static void sl_bt_format_days(uint8_t mask, char *out, size_t cap)
{
    if (!cap) return;
    if (mask == 0u) { strlcpy(out, "Once", cap); return; }
    if (mask == 0xFEu) { strlcpy(out, "Every day", cap); return; }
    if (mask == 0x7Cu) { strlcpy(out, "Weekdays", cap); return; }
    if (mask == 0x82u) { strlcpy(out, "Weekends", cap); return; }
    out[0] = '\0';
    size_t n = 0;
    for (int i = 0; i < 7; i++) {
        if (mask & sl_bt_day_bits[i]) {
            int w = snprintf(out + n, cap - n, "%s%s", n ? " " : "", sl_bt_day_lbls[i]);
            if (w < 0 || (size_t)w >= cap - n) break;
            n += (size_t)w;
        }
    }
}

static void sl_bt_al_day_btn_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= 7) return;
    sl_bt_al_edit.days_mask ^= sl_bt_day_bits[i];
    bool on = (sl_bt_al_edit.days_mask & sl_bt_day_bits[i]) != 0;
    lv_obj_t *btn = sl_bt_al_day_btns[i];
    if (btn) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(on ? C_ACCENT : C_CARD_P), 0);
        lv_obj_t *lbl = lv_obj_get_child(btn, 0);
        if (lbl)
            lv_obj_set_style_text_color(lbl, lv_color_hex(on ? sl_accent_ink() : C_TEXT), 0);
    }
}

static void sl_bt_al_tune_cb(int idx)
{
    if (idx < 0 || idx >= SL_BT_MAX_CHIPS)
        return;
    sl_bt_al_edit.tune = (uint8_t)(idx & 3);
}

static void sl_bt_al_snooze_cb(int idx)
{
    if (idx < 0 || idx >= 3)
        return;
    static const uint8_t snz[3] = { 0u, 5u, 10u };
    sl_bt_al_edit.snooze_min = snz[idx];
}

static void sl_bt_al_vol_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED)
        return;
    lv_obj_t *s = lv_event_get_current_target(e);
    lv_obj_t *vl = (lv_obj_t *)lv_event_get_user_data(e);
    int v = lv_slider_get_value(s);
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    sl_bt_al_edit.volume = (uint8_t)v;
    if (vl) {
        char b[16];
        snprintf(b, sizeof b, "%d%%", v);
        label_if_changed(vl, b);
    }
}

static void sl_bt_al_save_cb(lv_event_t *e)
{
    (void)e;
    if (sl_bt_al_hr_roller && sl_bt_al_min_roller) {
        int h = (int)lv_roller_get_selected(sl_bt_al_hr_roller);
        int m = (int)lv_roller_get_selected(sl_bt_al_min_roller);
        sl_bt_al_edit.minutes = (uint16_t)((h % 24) * 60 + (m % 60));
    }
    sl_bt_al_edit.enabled = true;
    char cmd[96];
    snprintf(cmd, sizeof cmd, "alarm_set %u 1 %u %u %u %u %u",
             (unsigned)sl_bt_al_edit.id, (unsigned)sl_bt_al_edit.minutes,
             (unsigned)sl_bt_al_edit.days_mask, (unsigned)sl_bt_al_edit.tune,
             (unsigned)sl_bt_al_edit.volume, (unsigned)sl_bt_al_edit.snooze_min);
    if (sl_bt_ctl_exec(cmd)) {
        toast("Earbud alarm saved");
        page_pop();
    } else {
        toast_warn("Could not save alarm.");
    }
}

static void sl_bt_al_del_cb(lv_event_t *e)
{
    (void)e;
    char cmd[32];
    snprintf(cmd, sizeof cmd, "alarm_del %u", (unsigned)sl_bt_al_edit.id);
    if (sl_bt_ctl_exec(cmd)) {
        toast("Alarm deleted");
        page_pop();
    } else {
        toast_warn("Could not delete alarm.");
    }
}

static void sl_bt_al_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != sl_bt_al_page_obj)
        return;
    sl_bt_al_page_obj = sl_bt_al_hr_roller = sl_bt_al_min_roller = sl_bt_al_vol_sl = NULL;
    memset(sl_bt_al_day_btns, 0, sizeof sl_bt_al_day_btns);
}

static void sl_bt_alarm_edit_open(int slot)
{
    const struct m6_bt_caps *c = &sl_bt_dev_caps_shown;
    if (slot < 0 || slot >= M6_BT_CAPS_MAX_ALARMS)
        return;
    sl_bt_al_is_existing = c->alarms[slot].present;
    if (sl_bt_al_is_existing) {
        sl_bt_al_edit = c->alarms[slot];
    } else {
        memset(&sl_bt_al_edit, 0, sizeof sl_bt_al_edit);
        sl_bt_al_edit.present = true;
        sl_bt_al_edit.id = (uint8_t)slot;
        sl_bt_al_edit.enabled = true;
        sl_bt_al_edit.minutes = 7u * 60u + 30u;
        sl_bt_al_edit.days_mask = 0x7Cu; /* Mon-Fri */
        sl_bt_al_edit.tune = 0u;
        sl_bt_al_edit.volume = 50u;
        sl_bt_al_edit.snooze_min = 5u;
    }

    lv_obj_t *p, *body = page_new(sl_bt_al_is_existing ? "Edit alarm" : "New alarm", &p);
    sl_bt_al_page_obj = p;
    lv_obj_add_event_cb(p, sl_bt_al_deleted, LV_EVENT_DELETE, NULL);

    lv_obj_t *g = set_group(body, "WAKE-UP TIME");
    lv_obj_t *row = box(g);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(row, SL_GUTTER, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);
    sl_bt_al_hr_roller = sl_bt_make_roller(row, SL_BT_HOURS_OPTS, (sl_bt_al_edit.minutes / 60) % 24, 110);
    text(row, ":", &ss_semibold_23, C_TEXT);
    sl_bt_al_min_roller = sl_bt_make_roller(row, SL_BT_MIN1_OPTS, sl_bt_al_edit.minutes % 60, 110);

    g = set_group(body, "REPEAT");
    lv_obj_t *drow = box(g);
    lv_obj_set_size(drow, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(drow, SL_GUTTER, 0);
    lv_obj_set_flex_flow(drow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(drow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < 7; i++) {
        bool on = (sl_bt_al_edit.days_mask & sl_bt_day_bits[i]) != 0;
        lv_obj_t *b = box(drow);
        lv_obj_set_size(b, 50, 44);
        lv_obj_set_style_radius(b, sl_zune() ? 0 : SL_R_MD, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? C_ACCENT : C_CARD_P), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        press_motion(b);
        lv_obj_center(text(b, sl_bt_day_lbls[i], &ss_semibold_18, on ? sl_accent_ink() : C_TEXT));
        on_click(b, sl_bt_al_day_btn_cb, (void *)(intptr_t)i);
        sl_bt_al_day_btns[i] = b;
    }

    sl_bt_tune_n = sl_bt_split_pipe(c->alarm_tunes, sl_bt_tune_buf, sizeof sl_bt_tune_buf,
                                    sl_bt_tune_ptrs, SL_BT_MAX_CHIPS);
    if (sl_bt_tune_n > 0) {
        g = set_group(body, "ALARM TONE");
        opt_chips(g, sl_bt_tune_ptrs, sl_bt_tune_n,
                  sl_bt_al_edit.tune < (uint8_t)sl_bt_tune_n ? (int)sl_bt_al_edit.tune : 0,
                  sl_bt_al_tune_cb);
    }

    if (c->alarm_has_vol) {
        g = set_group(body, "ALARM VOLUME");
        char vb[16];
        snprintf(vb, sizeof vb, "%u%%", (unsigned)sl_bt_al_edit.volume);
        lv_obj_t *sr = set_slider_row(g, "Volume", vb, C_ACCENT_UI);
        lv_obj_t *vl = lv_obj_get_child(sr, 1);
        sl_bt_al_vol_sl = lv_obj_get_child(sr, 2);
        if (sl_bt_al_vol_sl) {
            lv_slider_set_range(sl_bt_al_vol_sl, 10, 100);
            lv_slider_set_value(sl_bt_al_vol_sl, sl_bt_al_edit.volume, LV_ANIM_OFF);
            lv_obj_add_event_cb(sl_bt_al_vol_sl, sl_bt_al_vol_cb, LV_EVENT_VALUE_CHANGED, vl);
            lv_obj_add_event_cb(sl_bt_al_vol_sl, sl_bt_al_vol_cb, LV_EVENT_RELEASED, vl);
            opt_steps_add(sr);
        }
    }

    if (c->alarm_has_snooze) {
        g = set_group(body, "SNOOZE");
        int snz_i = (sl_bt_al_edit.snooze_min >= 10u) ? 2 : (sl_bt_al_edit.snooze_min >= 5u ? 1 : 0);
        opt_chips(g, sl_bt_snooze_names, 3, snz_i, sl_bt_al_snooze_cb);
    }

    g = set_group(body, NULL);
    lv_obj_set_style_margin_top(g, SL_GUTTER, 0);
    set_action(g, LV_SYMBOL_OK, 0x2d7ff0, "Save alarm", NULL, sl_bt_al_save_cb, NULL);
    if (sl_bt_al_is_existing)
        set_danger(g, LV_SYMBOL_TRASH, "Delete alarm", sl_bt_al_del_cb, NULL);
    opt_note(body, "The player syncs its clock to the earbuds automatically when saving an alarm.");
    page_push(p);
}

static void sl_bt_alarm_row_cb(lv_event_t *e)
{
    sl_bt_alarm_edit_open((int)(intptr_t)lv_event_get_user_data(e));
}

static void sl_bt_alarm_toggle_cb(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    if (slot < 0 || slot >= M6_BT_CAPS_MAX_ALARMS || !sl_bt_dev_caps_shown.alarms[slot].present)
        return;
    const struct m6_bt_alarm_cap *a = &sl_bt_dev_caps_shown.alarms[slot];
    bool next = !a->enabled;
    char cmd[96];
    snprintf(cmd, sizeof cmd, "alarm_set %u %d %u %u %u %u %u",
             (unsigned)a->id, next ? 1 : 0, (unsigned)a->minutes,
             (unsigned)a->days_mask, (unsigned)a->tune,
             (unsigned)a->volume, (unsigned)a->snooze_min);
    sl_bt_ctl_exec(cmd);
}

/* ---- Noise Wall -> Local Sleep Audio Upload Confirmation ---- */

static void sl_bt_upload_cancel_cb(lv_event_t *e)
{
    (void)e;
    sl_bt_ctl_exec("sleep_upload_cancel");
    toast("Upload cancelled");
}

static void sl_bt_upload_go_cb(lv_event_t *e)
{
    (void)e;
    uint8_t ch[7] = { 0 }, tone = 85, master = 75;
    char mix[64] = "";
    nw_get_current_cfg(ch, &tone, &master, mix, sizeof mix);
    int sum = 0;
    for (int i = 0; i < 7; i++) sum += ch[i];
    if (sum == 0 || master == 0) {
        toast_warn("Noise Wall mix is silent — raise a slider first.");
        return;
    }
    char cmd[160];
    snprintf(cmd, sizeof cmd, "sleep_upload %u,%u,%u,%u,%u,%u,%u,%u,%u,60,0",
             (unsigned)ch[0], (unsigned)ch[1], (unsigned)ch[2], (unsigned)ch[3],
             (unsigned)ch[4], (unsigned)ch[5], (unsigned)ch[6],
             (unsigned)tone, (unsigned)master);
    page_pop();
    if (sl_bt_ctl_exec(cmd)) {
        toast("Encoding & uploading Noise Wall mix…");
        if (sl_bt_dev_body)
            lv_obj_scroll_to_y(sl_bt_dev_body, 0, LV_ANIM_OFF);
    } else {
        toast_warn("Could not start upload.");
    }
}

static void sl_bt_upload_keep_cb(lv_event_t *e) { (void)e; page_pop(); }

static void sl_bt_upload_confirm_cb(lv_event_t *e)
{
    (void)e;
    uint8_t ch[7] = { 0 }, tone = 85, master = 75;
    char mix[64] = "", desc[220];
    nw_get_current_cfg(ch, &tone, &master, mix, sizeof mix);
    snprintf(desc, sizeof desc,
             "Current Noise Wall mix: %s.\n\n"
             "Renders a seamless 60-second mono SBC loop and writes it to the earbuds' local sleep audio slot via BES RFCOMM. Keep both earbuds out of the case.",
             mix[0] ? mix : "Custom mix");
    lv_obj_t *p, *body = page_new("Upload to earbuds?", &p);
    set_confirm(body, "LOCAL SLEEP AUDIO", desc,
                "Cancel", "Keep current earbud sound", sl_bt_upload_keep_cb,
                "Upload Noise Wall", "Overwrite local sleep audio slot", sl_bt_upload_go_cb, false);
    page_push(p);
}

/* ---- Unified Adaptive Device Settings Page ---- */

static void sl_bt_dev_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != sl_bt_dev_page_obj)
        return;
    sl_bt_dev_page_obj = sl_bt_dev_body = sl_bt_upload_bar = sl_bt_upload_lbl = NULL;
    sl_bt_dev_dragging = false;
    sl_bt_dev_dirty = false;
}

static void sl_bt_dev_rebuild(void)
{
    if (!sl_bt_dev_page_obj || !sl_bt_dev_body || sl_bt_dev_dragging)
        return;

#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    sl_bt_status(&sl_bt_state);
#endif
    int prev_scroll = lv_obj_get_scroll_y(sl_bt_dev_body);
    if (prev_scroll < 0) prev_scroll = 0;

    /* Re-resolve device index by MAC so background scans never shift Rename/Forget. */
    sl_bt_device_index = -1;
    for (int i = 0; i < sl_bt_count; i++) {
        if (!strcasecmp(sl_bt_found[i].mac, sl_bt_dev_mac)) {
            sl_bt_device_index = i;
            if (sl_bt_found[i].name[0])
                strlcpy(sl_bt_dev_name, sl_bt_found[i].name, sizeof sl_bt_dev_name);
            break;
        }
    }

    bool linked = sl_bt_state.connected && !strcasecmp(sl_bt_state.mac, sl_bt_dev_mac);
    if (linked && sl_bt_state.name[0])
        strlcpy(sl_bt_dev_name, sl_bt_state.name, sizeof sl_bt_dev_name);
    struct m6_bt_caps c;
    bool has_caps = linked && sl_bt_caps_read(&c) && c.valid;
    if (!has_caps) {
        memset(&c, 0, sizeof c);
        c.anc_cur = -1; c.eq_cur = -1; c.sleep_vol = -1;
    }
    sl_bt_dev_linked_shown = linked;
    sl_bt_dev_caps_shown = c;
    sl_bt_aap_status(&sl_bt_dev_aap_shown);
    sl_bt_upload_bar = sl_bt_upload_lbl = NULL;
    sl_bt_dev_dirty = false;

    lv_obj_clean(sl_bt_dev_body);

    /* 1. Device Identity & Battery Card */
    lv_obj_t *g = set_group(sl_bt_dev_body, "DEVICE");
    char sub[140];
    if (linked && has_caps && c.brand[0]) {
        if (c.fw[0])
            snprintf(sub, sizeof sub, "%s · %s · v%s", c.brand, sl_bt_dev_mac, c.fw);
        else
            snprintf(sub, sizeof sub, "%s · %s · Connected", c.brand, sl_bt_dev_mac);
    } else {
        snprintf(sub, sizeof sub, "%s · %s", sl_bt_dev_mac, sl_tr(linked ? "Connected" : "Paired"));
    }
    set_info(g, LV_SYMBOL_BLUETOOTH, 0x2d7ff0, sl_bt_dev_name, sub, true);
    if (linked)
        sl_bt_aap_rows(g);

    /* 1b. Live BES Upload Status Banner right at the top (no scrolling needed!) */
    if (has_caps && c.sleep_supported && c.upload_supported &&
        (strcmp(c.upload_state, "encoding") == 0 ||
         strcmp(c.upload_state, "uploading") == 0 ||
         strcmp(c.upload_state, "done") == 0 ||
         strcmp(c.upload_state, "error") == 0)) {
        bool active_ul = (strcmp(c.upload_state, "encoding") == 0 ||
                          strcmp(c.upload_state, "uploading") == 0);
        g = set_group(sl_bt_dev_body, "UPLOAD STATUS");
        lv_obj_t *boxw = box(g);
        lv_obj_set_size(boxw, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(boxw, SL_INSET, 0);
        lv_obj_set_flex_flow(boxw, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(boxw, 10, 0);
        char ul[112];
        sl_bt_format_upload_lbl(&c, ul, sizeof ul);
        uint32_t col = (strcmp(c.upload_state, "error") == 0) ? 0xe05252
                     : (strcmp(c.upload_state, "done") == 0)  ? 0x23804a : C_TEXT;
        sl_bt_upload_lbl = text(boxw, ul, &ss_semibold_18, col);
        lv_label_set_long_mode(sl_bt_upload_lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(sl_bt_upload_lbl, lv_pct(100));
        if (active_ul) {
            sl_bt_upload_bar = lv_bar_create(boxw);
            lv_obj_set_size(sl_bt_upload_bar, lv_pct(100), 10);
            lv_bar_set_range(sl_bt_upload_bar, 0, 100);
            lv_bar_set_value(sl_bt_upload_bar, c.upload_pct, LV_ANIM_OFF);
            lv_obj_set_style_bg_color(sl_bt_upload_bar, lv_color_hex(C_CARD_P), 0);
            lv_obj_set_style_bg_color(sl_bt_upload_bar, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
            lv_obj_set_style_radius(sl_bt_upload_bar, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_radius(sl_bt_upload_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
            set_danger(g, LV_SYMBOL_CLOSE, "Cancel upload", sl_bt_upload_cancel_cb, NULL);
        }
    }

    /* 2. Noise Control (universal across AirPods, Soundcore, Sony, Samsung, Bose, Nothing, Huawei, Honor, etc.) */
    if (has_caps && c.anc_modes[0]) {
        sl_bt_dev_anc_n = sl_bt_split_pipe(c.anc_modes, sl_bt_dev_anc_buf, sizeof sl_bt_dev_anc_buf,
                                           sl_bt_dev_anc_ptrs, SL_BT_MAX_CHIPS);
        if (sl_bt_dev_anc_n > 0) {
            g = set_group(sl_bt_dev_body, "NOISE CONTROL");
            opt_chips(g, sl_bt_dev_anc_ptrs, sl_bt_dev_anc_n, c.anc_cur, sl_bt_ctl_anc_cb);
            if (c.anc_level_max > c.anc_level_min) {
                char vb[16];
                snprintf(vb, sizeof vb, "%d", c.anc_level);
                lv_obj_t *sr = set_slider_row(g, c.anc_level_label[0] ? c.anc_level_label : "Level",
                                              vb, C_ACCENT_UI);
                lv_obj_t *vl = lv_obj_get_child(sr, 1);
                lv_obj_t *sl = lv_obj_get_child(sr, 2);
                if (sl) {
                    lv_slider_set_range(sl, c.anc_level_min, c.anc_level_max);
                    lv_slider_set_value(sl, c.anc_level, LV_ANIM_OFF);
                    sl_bt_bind_slider(sl, sl_bt_ctl_anc_lvl_cb, vl);
                    opt_steps_add(sr);
                }
            }
        }
    }

    /* 3. Sleep Mode (Soundcore Sleep A20 / Sleep A30 / Sleep 4) */
    if (has_caps && c.sleep_supported) {
        g = set_group(sl_bt_dev_body, "SLEEP MODE");
        opt_chips(g, sl_bt_sleep_mode_names, 2, c.sleep_mode ? 1 : 0, sl_bt_sleep_mode_cb);
        if (c.sleep_mode)
            set_info(g, LV_SYMBOL_PAUSE, 0xf0602f, "Sleep mode active",
                     "Tap Bluetooth above to resume audio", false);

        lv_obj_t *dsw = set_switch_ex(g, LV_SYMBOL_POWER, 0x2d7ff0, "Start in Sleep mode",
                                      "Default mode when taking earbuds out",
                                      c.sleep_default != 0, NULL);
        lv_obj_add_event_cb(dsw, sl_bt_sleep_default_cb, LV_EVENT_VALUE_CHANGED, NULL);

        int svol = (c.sleep_vol >= 0 && c.sleep_vol <= 100) ? c.sleep_vol : 50;
        sl_bt_sleep_vol_last = svol;
        char svb[16];
        snprintf(svb, sizeof svb, "%d%%", svol);
        lv_obj_t *sr = set_slider_row(g, "Sleep mode volume", svb, C_ACCENT_UI);
        lv_obj_t *vl = lv_obj_get_child(sr, 1);
        lv_obj_t *sl = lv_obj_get_child(sr, 2);
        if (sl) {
            lv_slider_set_range(sl, 0, 100);
            lv_slider_set_value(sl, svol, LV_ANIM_OFF);
            sl_bt_bind_slider(sl, sl_bt_sleep_vol_cb, vl);
            opt_steps_add(sr);
        }

        /* Local sleep sound slot selector (only non-empty playable slots) */
        sl_bt_slot_n = 0;
        if (c.sleep_slots[0]) {
            strlcpy(sl_bt_slot_buf, c.sleep_slots, sizeof sl_bt_slot_buf);
            int cur_slot_idx = 0;
            char *p = sl_bt_slot_buf;
            while (*p && sl_bt_slot_n < SL_BT_MAX_CHIPS) {
                char *bar = strchr(p, '|');
                if (bar) *bar = '\0';
                char *colon = strchr(p, ':');
                if (colon && colon[1]) {
                    *colon = '\0';
                    uint8_t sid = (uint8_t)atoi(p);
                    sl_bt_slot_ids[sl_bt_slot_n] = sid;
                    sl_bt_slot_ptrs[sl_bt_slot_n] = colon + 1;
                    if (sid == c.sleep_slot)
                        cur_slot_idx = sl_bt_slot_n;
                    sl_bt_slot_n++;
                }
                if (!bar) break;
                p = bar + 1;
            }
            if (sl_bt_slot_n > 0)
                opt_chips(g, sl_bt_slot_ptrs, sl_bt_slot_n, cur_slot_idx, sl_bt_sleep_slot_cb);
        }

        char psub[96];
        if (!c.sleep_mode) {
            snprintf(psub, sizeof psub, "Switches to Sleep mode · tap Bluetooth above to return");
            set_action_sub(g, LV_SYMBOL_PLAY, 0x23804a,
                           "Preview in Sleep mode",
                           psub, sl_bt_sleep_preview_cb, NULL);
        } else {
            if (c.sleep_slot_count > 0)
                snprintf(psub, sizeof psub, "Slot %u (%u stored) · %s",
                         (unsigned)(c.sleep_slot + 1u), (unsigned)c.sleep_slot_count,
                         c.sleep_playing ? "Playing" : "Paused");
            else
                snprintf(psub, sizeof psub, "%s",
                         c.sleep_playing ? "Playing on earbuds" : "Paused on earbuds");
            set_action_sub(g, c.sleep_playing ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY, 0x23804a,
                           c.sleep_playing ? "Stop local sleep sound" : "Play local sleep sound",
                           psub, sl_bt_sleep_preview_cb, NULL);
        }

        char tsub[96];
        if (c.sleep_timer_on) {
            unsigned disp_m = c.sleep_timer_left_s ? (unsigned)((c.sleep_timer_left_s + 59u) / 60u)
                                                   : (unsigned)c.sleep_timer_min;
            snprintf(tsub, sizeof tsub, "%u min · %s", disp_m,
                     c.sleep_post_action ? "Switch to Sleep" : "Stop audio");
        } else {
            snprintf(tsub, sizeof tsub, "Off · %s",
                     c.sleep_post_action ? "Switch to Sleep" : "Stop audio");
        }
        set_action_sub(g, LV_SYMBOL_BELL, 0xf0602f, "Auto-stop & schedule", tsub,
                       sl_bt_sleep_timer_page_cb, NULL);

        /* Earbud Internal Alarms */
        if (c.alarm_max > 0) {
            g = set_group(sl_bt_dev_body, "EARBUD ALARMS");
            int count = 0, free_slot = -1;
            for (int i = 0; i < M6_BT_CAPS_MAX_ALARMS && i < (int)c.alarm_max; i++) {
                if (c.alarms[i].present) {
                    count++;
                    char ttitle[32], dstr[48], asub[96];
                    snprintf(ttitle, sizeof ttitle, "%02u:%02u",
                             (unsigned)(c.alarms[i].minutes / 60u),
                             (unsigned)(c.alarms[i].minutes % 60u));
                    sl_bt_format_days(c.alarms[i].days_mask, dstr, sizeof dstr);
                    snprintf(asub, sizeof asub, "%s · %s",
                             c.alarms[i].enabled ? "On" : "Off", dstr);
                    lv_obj_t *arow = set_action_sub(g, LV_SYMBOL_BELL,
                                                    c.alarms[i].enabled ? 0x2d7ff0 : 0x66738a,
                                                    ttitle, asub, sl_bt_alarm_row_cb,
                                                    (void *)(intptr_t)i);
                    set_row_button(arow, 3, c.alarms[i].enabled ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE,
                                   sl_bt_alarm_toggle_cb, (void *)(intptr_t)i);
                } else if (free_slot < 0) {
                    free_slot = i;
                }
            }
            if (free_slot >= 0) {
                set_action(g, LV_SYMBOL_PLUS, 0x23804a, "Add earbud alarm", NULL,
                           sl_bt_alarm_row_cb, (void *)(intptr_t)free_slot);
            }
            if (count == 0)
                opt_note(sl_bt_dev_body, "Alarms run directly inside the earbuds even when Bluetooth is off.");
        }

        /* Noise Wall -> Local Sleep Audio Uploader */
        if (c.upload_supported) {
            g = set_group(sl_bt_dev_body, "LOCAL SLEEP SOUND");
            bool uploading = (strcmp(c.upload_state, "encoding") == 0 ||
                              strcmp(c.upload_state, "uploading") == 0);
            if (uploading) {
                char uinfo[96];
                sl_bt_format_upload_lbl(&c, uinfo, sizeof uinfo);
                set_info(g, LV_SYMBOL_UPLOAD, 0x8b6fd6, "Upload in progress", uinfo, false);
                set_danger(g, LV_SYMBOL_CLOSE, "Cancel upload", sl_bt_upload_cancel_cb, NULL);
            } else {
                uint8_t ch[7] = { 0 }, tone = 85, master = 75;
                char mix[64] = "", usub[128];
                nw_get_current_cfg(ch, &tone, &master, mix, sizeof mix);
                if (strcmp(c.upload_state, "done") == 0)
                    snprintf(usub, sizeof usub, "Last upload succeeded · Current mix: %s", mix);
                else if (strcmp(c.upload_state, "error") == 0 && c.upload_err[0])
                    snprintf(usub, sizeof usub, "Last error: %s", c.upload_err);
                else
                    snprintf(usub, sizeof usub, "Send current mix (%s) to earbuds", mix);
                set_action_sub(g, LV_SYMBOL_UPLOAD, 0x8b6fd6, "Upload Noise Wall mix",
                               usub, sl_bt_upload_confirm_cb, NULL);
            }
        }
    }

    /* 4. Equalizer Presets */
    if (has_caps && c.eq_presets[0]) {
        sl_bt_eq_n = sl_bt_split_pipe(c.eq_presets, sl_bt_eq_buf, sizeof sl_bt_eq_buf,
                                      sl_bt_eq_ptrs, SL_BT_MAX_CHIPS);
        if (sl_bt_eq_n > 0) {
            g = set_group(sl_bt_dev_body, "EQUALIZER");
            opt_chips(g, sl_bt_eq_ptrs, sl_bt_eq_n, c.eq_cur, sl_bt_ctl_eq_cb);
        }
    }

    /* 5. Brand-specific Switches & Actions */
    if (has_caps && (c.switch_count > 0 || c.action_count > 0)) {
        g = set_group(sl_bt_dev_body, "HEADPHONE SETTINGS");
        for (int i = 0; i < c.switch_count; i++) {
            lv_obj_t *sw = set_switch_ex(g, LV_SYMBOL_SETTINGS, 0x2d7ff0,
                                         c.switches[i].label, NULL,
                                         c.switches[i].val, NULL);
            lv_obj_add_event_cb(sw, sl_bt_ctl_sw_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        }
        for (int i = 0; i < c.action_count; i++) {
            set_action(g, LV_SYMBOL_AUDIO, 0x23804a, c.actions[i].label, NULL,
                       sl_bt_ctl_act_cb, (void *)(intptr_t)i);
        }
    }

    /* 6. Connection Management (Rename / Disconnect / Forget) */
    g = set_group(sl_bt_dev_body, "CONNECTION");
    if (sl_bt_device_index >= 0 && sl_bt_device_index < sl_bt_count)
        set_action(g, LV_SYMBOL_EDIT, 0xf0602f, "Rename", NULL, sl_bt_device_rename_cb, NULL);
    if (linked)
        set_action(g, LV_SYMBOL_CLOSE, 0x66738a, "Disconnect", NULL, sl_bt_disconnect_cb, NULL);

    if (sl_bt_device_index >= 0 && sl_bt_device_index < sl_bt_count) {
        g = set_group(sl_bt_dev_body, NULL);
        lv_obj_set_style_margin_top(g, SL_GUTTER + SL_SP_XS, 0);
        set_danger(g, LV_SYMBOL_TRASH, "Forget device", sl_bt_forget_cb,
                   (void *)(intptr_t)sl_bt_device_index);
        opt_note(sl_bt_dev_body, "Forgetting removes the pairing. To use it again, put it in pairing mode and scan.");
    }

    lv_obj_update_layout(sl_bt_dev_body);
    lv_obj_scroll_to_y(sl_bt_dev_body, prev_scroll, LV_ANIM_OFF);
}

static void sl_bt_dev_open(const char *mac, const char *name, int found_idx)
{
    if (!mac || !mac[0])
        return;
#if defined(FIIO_M6_LINUX)
    {
        enum m6_bt_state st = m6_bt_get();
        if (st != M6_BT_OFF && st != M6_BT_FAILED)
            sl_bt_m6_poll_arm();
    }
#endif
    sl_bt_device_index = found_idx;
    strlcpy(sl_bt_dev_mac, mac, sizeof sl_bt_dev_mac);
    strlcpy(sl_bt_dev_name, (name && name[0]) ? name : mac, sizeof sl_bt_dev_name);

    if (page_bring_back(sl_bt_dev_page_obj)) {
        sl_bt_dev_dragging = false;
        sl_bt_dev_rebuild();
        return;
    }
    lv_obj_t *p, *body = page_new(sl_bt_dev_name, &p);
    sl_bt_dev_page_obj = p;
    sl_bt_dev_body = body;
    sl_bt_dev_dragging = false;
    sl_bt_dev_dirty = false;
    lv_obj_add_event_cb(p, sl_bt_dev_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(body, sl_bt_dev_scroll_end_cb, LV_EVENT_SCROLL_END, NULL);
    sl_bt_dev_rebuild();
    page_push(p);
}

static void sl_bt_connected_settings_cb(lv_event_t *e)
{
    (void)e;
    if (!sl_bt_state.connected || !sl_bt_state.mac[0])
        return;
    int idx = -1;
    for (int i = 0; i < sl_bt_count; i++) {
        if (!strcasecmp(sl_bt_found[i].mac, sl_bt_state.mac)) {
            idx = i;
            break;
        }
    }
    sl_bt_dev_open(sl_bt_state.mac, sl_bt_state.name, idx);
}

/* Called whenever BT state/caps sequence advances: updates Device Settings page live. */
static void sl_bt_dev_refresh_if_open(void)
{
    if (!sl_bt_dev_page_obj || !sl_bt_dev_body)
        return;
    if (sl_bt_dev_dragging || lv_obj_is_scrolling(sl_bt_dev_body)) {
        sl_bt_dev_dirty = true;
        return;
    }
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    sl_bt_status(&sl_bt_state);
#endif
    bool linked = sl_bt_state.connected && !strcasecmp(sl_bt_state.mac, sl_bt_dev_mac);
    struct m6_bt_caps c;
    bool has = linked && sl_bt_caps_read(&c) && c.valid;
    if (!has) {
        memset(&c, 0, sizeof c);
        c.anc_cur = -1; c.eq_cur = -1; c.sleep_vol = -1;
    }
    bool now_ul = has && (strcmp(c.upload_state, "encoding") == 0 ||
                          strcmp(c.upload_state, "uploading") == 0);
    bool was_ul = (strcmp(sl_bt_dev_caps_shown.upload_state, "encoding") == 0 ||
                   strcmp(sl_bt_dev_caps_shown.upload_state, "uploading") == 0);
    if (now_ul && was_ul && sl_bt_upload_bar && sl_bt_upload_lbl) {
        /* Smooth zero-flicker progress update while BES transfer runs */
        strlcpy(sl_bt_dev_caps_shown.upload_state, c.upload_state, sizeof sl_bt_dev_caps_shown.upload_state);
        sl_bt_dev_caps_shown.upload_pct = c.upload_pct;
        strlcpy(sl_bt_dev_caps_shown.upload_err, c.upload_err, sizeof sl_bt_dev_caps_shown.upload_err);
        lv_bar_set_value(sl_bt_upload_bar, c.upload_pct, LV_ANIM_OFF);
        char ul[112];
        sl_bt_format_upload_lbl(&c, ul, sizeof ul);
        label_if_changed(sl_bt_upload_lbl, ul);
        return;
    }
    struct hiby_bt_aap a;
    sl_bt_aap_status(&a);
    const struct hiby_bt_aap *o = &sl_bt_dev_aap_shown;
    bool aap_diff = (a.up != o->up || a.left != o->left || a.right != o->right ||
                     a.box != o->box || a.left_charging != o->left_charging ||
                     a.right_charging != o->right_charging || a.box_charging != o->box_charging ||
                     a.in_ear != o->in_ear || a.noise != o->noise ||
                     a.battery_only != o->battery_only || a.has_headset != o->has_headset ||
                     a.headset != o->headset || a.headset_charging != o->headset_charging);
    if (linked == sl_bt_dev_linked_shown &&
        memcmp(&c, &sl_bt_dev_caps_shown, sizeof c) == 0 &&
        !aap_diff)
        return;
    sl_bt_dev_rebuild();
}
