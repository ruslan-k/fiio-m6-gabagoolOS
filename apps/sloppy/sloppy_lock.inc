/* GabagoolOS Passcode (PIN) & 3x3 Pattern screen lock UI and policy.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "sloppy_lock_auth.h"

static struct sl_lock_store lk_st;
static bool lk_inited;
static bool lk_armed;
static uint32_t lk_dark_ms;
static bool lk_pending_np;

static lv_obj_t *lk_badge;
static lv_obj_t *lk_chal_root;
static lv_obj_t *lk_set_page;
static lv_obj_t *lk_set_body;
static lv_obj_t *lk_flow_page;

enum lk_mode {
    LK_MODE_UNLOCK = 0,
    LK_MODE_VERIFY,
    LK_MODE_SETUP_1,
    LK_MODE_SETUP_2,
};

enum lk_target {
    LK_TGT_NONE = 0,
    LK_TGT_PIN,
    LK_TGT_PATTERN,
};

struct lk_ui {
    enum lk_mode   mode;
    enum lk_target next_tgt;
    uint8_t        kind;
    bool           is_overlay;
    bool           show_trail;
    lv_obj_t      *root;
    lv_obj_t      *title_lbl;
    lv_obj_t      *sub_lbl;
    lv_obj_t      *dots_row;
    lv_obj_t      *dots[SL_LOCK_PIN_MAX];
    lv_obj_t      *keys[12];    /* 0..8='1'..'9', 9=left(Cancel/OK), 10='0', 11=Backspace */
    lv_obj_t      *pad;
    lv_obj_t      *cancel_btn;
    lv_timer_t    *cd_timer;
    lv_timer_t    *flash_timer;
    uint8_t        buf[SL_LOCK_PAT_MAX];
    uint8_t        buf_len;
    uint8_t        first_buf[SL_LOCK_PAT_MAX];
    uint8_t        first_len;
    uint8_t        flash;       /* 0=none, 1=error, 2=ok */
    bool           pat_down;
    bool           cancel_held;
    int            pat_fx;
    int            pat_fy;
    int            held_key;
};

static struct lk_ui lk_chal_ui;
static struct lk_ui lk_flow_ui;

static void lk_settings_fill(void);
static void lk_flow_open(enum lk_mode mode, uint8_t kind, enum lk_target next_tgt,
                         const uint8_t *first_buf, uint8_t first_len);

static bool sl_lock_enabled(void)
{
    return lk_st.kind == SL_LOCK_PIN || lk_st.kind == SL_LOCK_PATTERN;
}

static bool sl_lock_armed(void)
{
    return sl_lock_enabled() && lk_armed;
}

static void sl_lock_arm_now(void)
{
    if (sl_lock_enabled())
        lk_armed = true;
}

static bool sl_lock_save(uint32_t now_ms)
{
    if (!sl_lock_enabled())
        return sl_net_lock_erase();
    uint8_t blob[SL_LOCK_FILE_SIZE];
    sl_lk_pack(&lk_st, now_ms, blob);
    bool ok = sl_net_lock_save(blob, sizeof blob);
    sl_lk_wipe(blob, sizeof blob);
    return ok;
}

static void sl_lock_init(uint32_t now_ms)
{
    sl_lk_clear(&lk_st);
    lk_inited = true;
    lk_armed = false;
    lk_dark_ms = now_ms;
    lk_pending_np = false;

    uint8_t blob[SL_LOCK_FILE_SIZE];
    size_t got = 0;
    if (sl_net_lock_load(blob, sizeof blob, &got) &&
        sl_lk_unpack(&lk_st, blob, got, now_ms))
    {
        lk_armed = true;
        global_settings.sloppy_lock_off = false;
        sl_log("lock: loaded %s (%u, delay=%u, fails=%u)",
               lk_st.kind == SL_LOCK_PIN ? "pin" : "pattern",
               (unsigned)lk_st.secret_len, (unsigned)lk_st.delay_idx,
               (unsigned)lk_st.fails);
    }
    sl_lk_wipe(blob, sizeof blob);
}

static void sl_lock_ensure_init(uint32_t now_ms)
{
    if (!lk_inited)
        sl_lock_init(now_ms);
}

static void sl_lock_on_dark(uint32_t now_ms, bool manual)
{
    lk_dark_ms = now_ms;
    if (sl_lock_enabled() && (manual || lk_st.delay_idx == 0))
        lk_armed = true;
}

static void sl_lock_on_wake(uint32_t now_ms)
{
    if (!sl_lock_enabled() || lk_armed)
        return;
    if ((uint32_t)(now_ms - lk_dark_ms) >= sl_lk_delay_ms(lk_st.delay_idx))
        lk_armed = true;
}

static const char *lk_v_status(void)
{
    if (lk_st.kind == SL_LOCK_PIN)     return sl_tr("Passcode");
    if (lk_st.kind == SL_LOCK_PATTERN) return sl_tr("Pattern");
    return sl_tr("Off");
}

static void lk_badge_refresh(bool image_wallpaper)
{
    if (!sl_power_overlay)
        return;
    if (!sl_lock_armed())
    {
        if (lk_badge)
            hidden_if_changed(lk_badge, true);
        return;
    }
    if (!lk_badge)
    {
        lk_badge = text(sl_power_overlay, SL_SYM_LOCK, &sl_sym_18, 0xffffff);
        lv_obj_align(lk_badge, LV_ALIGN_TOP_MID, 0, 26);
        lv_obj_set_style_text_opa(lk_badge, LV_OPA_70, 0);
    }
    uint32_t ink = (image_wallpaper || lp_bg_up()) ? 0xffffff : C_TEXT;
    lv_obj_set_style_text_color(lk_badge, lv_color_hex(ink), 0);
    hidden_if_changed(lk_badge, false);
    if (!lk_chal_root)
        lv_obj_move_foreground(lk_badge);
}

static bool lk_chal_shown(void)
{
    return lk_chal_root != NULL && !lv_obj_has_flag(lk_chal_root, LV_OBJ_FLAG_HIDDEN);
}

static void lk_set_tx(void *o, int32_t v)
{
    lv_obj_set_style_translate_x(o, v, 0);
}

static void lk_shake(lv_obj_t *o)
{
    if (!o)
        return;
    lv_anim_delete(o, lk_set_tx);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, lk_set_tx);
    lv_anim_set_values(&a, -14, 0);
    lv_anim_set_duration(&a, 70);
    lv_anim_set_playback_duration(&a, 70);
    lv_anim_set_repeat_count(&a, 2);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void lk_ui_wipe_bufs(struct lk_ui *ui)
{
    sl_lk_wipe(ui->buf, sizeof ui->buf);
    ui->buf_len = 0;
    sl_lk_wipe(ui->first_buf, sizeof ui->first_buf);
    ui->first_len = 0;
}

static void lk_ui_stop_timers(struct lk_ui *ui)
{
    if (ui->cd_timer)
    {
        lv_timer_delete(ui->cd_timer);
        ui->cd_timer = NULL;
    }
    if (ui->flash_timer)
    {
        lv_timer_delete(ui->flash_timer);
        ui->flash_timer = NULL;
    }
    if (ui->dots_row)
        lv_anim_delete(ui->dots_row, lk_set_tx);
}

static void lk_ui_cleanup(struct lk_ui *ui)
{
    lk_ui_stop_timers(ui);
    lk_ui_wipe_bufs(ui);
    ui->root = NULL;
    ui->title_lbl = NULL;
    ui->sub_lbl = NULL;
    ui->dots_row = NULL;
    memset(ui->dots, 0, sizeof ui->dots);
    memset(ui->keys, 0, sizeof ui->keys);
    ui->pad = NULL;
    ui->cancel_btn = NULL;
    ui->flash = 0;
    ui->pat_down = false;
    ui->cancel_held = false;
    ui->held_key = -1;
}

static int lk_pin_dot_count(const struct lk_ui *ui)
{
    if (ui->mode == LK_MODE_SETUP_1)
        return (int)SL_LOCK_PIN_MAX;
    if (ui->mode == LK_MODE_SETUP_2)
        return ui->first_len >= SL_LOCK_PIN_MIN ? (int)ui->first_len : (int)SL_LOCK_PIN_MIN;
    return lk_st.secret_len >= SL_LOCK_PIN_MIN ? (int)lk_st.secret_len : (int)SL_LOCK_PIN_MIN;
}

static void lk_ui_default_sub(struct lk_ui *ui, char *out, size_t cap)
{
    if (ui->mode == LK_MODE_UNLOCK || ui->mode == LK_MODE_VERIFY)
    {
        uint32_t rem = sl_lk_cooldown_left_s(&lk_st, sl_ms());
        if (rem > 0)
        {
            snprintf(out, cap, sl_tr("Try again in %u s"), (unsigned)rem);
            return;
        }
    }
    if (ui->kind == SL_LOCK_PIN)
    {
        if (ui->mode == LK_MODE_SETUP_1)
            snprintf(out, cap, "%s", sl_tr("4 to 8 digits, then tap OK"));
        else if (ui->mode == LK_MODE_SETUP_2)
            snprintf(out, cap, "%s", sl_tr("Enter the same passcode again"));
        else
            snprintf(out, cap, sl_tr("Enter %u-digit passcode"), (unsigned)lk_st.secret_len);
    }
    else
    {
        if (ui->mode == LK_MODE_SETUP_1)
            snprintf(out, cap, "%s", sl_tr("Connect at least 4 dots"));
        else if (ui->mode == LK_MODE_SETUP_2)
            snprintf(out, cap, "%s", sl_tr("Draw the same pattern again"));
        else
            snprintf(out, cap, "%s", sl_tr("Draw your pattern"));
    }
}

static void lk_pin_refresh_dots(struct lk_ui *ui)
{
    if (!ui->dots_row)
        return;
    int total = lk_pin_dot_count(ui);
    uint32_t acc = C_ACCENT_UI;
    uint32_t col = ui->flash == 1 ? 0xe5484d : ui->flash == 2 ? 0x23804a : acc;
    for (int i = 0; i < total && i < (int)SL_LOCK_PIN_MAX; i++)
    {
        lv_obj_t *d = ui->dots[i];
        if (!d)
            continue;
        bool filled = i < (int)ui->buf_len;
        bool req = (ui->mode != LK_MODE_SETUP_1) || (i < (int)SL_LOCK_PIN_MIN);
        if (filled)
        {
            lv_obj_set_style_bg_color(d, lv_color_hex(col), 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(d, 0, 0);
        }
        else
        {
            lv_obj_set_style_bg_opa(d, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(d, 2, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(ui->flash == 1 ? 0xe5484d : C_SUB), 0);
            lv_obj_set_style_border_opa(d, req ? LV_OPA_90 : LV_OPA_40, 0);
        }
    }
    if (ui->mode == LK_MODE_SETUP_1 && ui->keys[9])
    {
        bool ready = ui->buf_len >= SL_LOCK_PIN_MIN;
        lv_obj_set_style_bg_color(ui->keys[9], lv_color_hex(ready ? acc : C_CARD), 0);
        lv_obj_set_style_opa(ui->keys[9], ready ? LV_OPA_COVER : LV_OPA_40, 0);
        lv_obj_t *lbl = lv_obj_get_child(ui->keys[9], 0);
        if (lbl)
            lv_obj_set_style_text_color(lbl, lv_color_hex(ready ? sl_ink_on(acc) : C_SUB), 0);
    }
}

static void lk_ui_set_sub(struct lk_ui *ui, const char *msg, uint32_t col)
{
    if (!ui->sub_lbl)
        return;
    label_if_changed(ui->sub_lbl, msg);
    lv_obj_set_style_text_color(ui->sub_lbl, lv_color_hex(col), 0);
}

static void lk_flash_clear_cb(lv_timer_t *t)
{
    struct lk_ui *ui = (struct lk_ui *)lv_timer_get_user_data(t);
    ui->flash_timer = NULL;
    lv_timer_delete(t);
    if (!ui->root)
        return;
    ui->flash = 0;
    sl_lk_wipe(ui->buf, sizeof ui->buf);
    ui->buf_len = 0;
    if (ui->dots_row)
        lk_pin_refresh_dots(ui);
    if (ui->pad)
        lv_obj_invalidate(ui->pad);
    char sub[96];
    lk_ui_default_sub(ui, sub, sizeof sub);
    uint32_t rem = (ui->mode == LK_MODE_UNLOCK || ui->mode == LK_MODE_VERIFY)
                       ? sl_lk_cooldown_left_s(&lk_st, sl_ms()) : 0;
    lk_ui_set_sub(ui, sub, rem > 0 ? 0xe5484d : C_SUB);
}

static void lk_cd_tick_cb(lv_timer_t *t)
{
    struct lk_ui *ui = (struct lk_ui *)lv_timer_get_user_data(t);
    if (!ui->root)
    {
        ui->cd_timer = NULL;
        lv_timer_delete(t);
        return;
    }
    uint32_t rem = sl_lk_cooldown_left_s(&lk_st, sl_ms());
    if (rem > 0)
    {
        char sub[96];
        snprintf(sub, sizeof sub, sl_tr("Try again in %u s"), (unsigned)rem);
        lk_ui_set_sub(ui, sub, 0xe5484d);
        return;
    }
    ui->cd_timer = NULL;
    lv_timer_delete(t);
    char sub[96];
    lk_ui_default_sub(ui, sub, sizeof sub);
    lk_ui_set_sub(ui, sub, C_SUB);
}

static void lk_ensure_cd_timer(struct lk_ui *ui)
{
    if (!ui->root || ui->cd_timer)
        return;
    if (sl_lk_cooldown_left_s(&lk_st, sl_ms()) > 0)
        ui->cd_timer = lv_timer_create(lk_cd_tick_cb, 500, ui);
}

static void lk_ui_flash_err(struct lk_ui *ui, const char *msg, uint32_t ms)
{
    if (ui->flash_timer)
    {
        lv_timer_delete(ui->flash_timer);
        ui->flash_timer = NULL;
    }
    ui->flash = 1;
    if (ui->dots_row)
    {
        lk_pin_refresh_dots(ui);
        lk_shake(ui->dots_row);
    }
    if (ui->pad)
        lv_obj_invalidate(ui->pad);
    if (msg)
        lk_ui_set_sub(ui, msg, 0xe5484d);
    lk_ensure_cd_timer(ui);
    ui->flash_timer = lv_timer_create(lk_flash_clear_cb, ms, ui);
    lv_timer_set_repeat_count(ui->flash_timer, 1);
}

static void lk_chal_close(void)
{
    if (!lk_chal_root)
        return;
    lk_ui_cleanup(&lk_chal_ui);
    lv_obj_t *r = lk_chal_root;
    lk_chal_root = NULL;
    lv_obj_delete(r);
    if (lk_badge && sl_power_overlay)
        lv_obj_move_foreground(lk_badge);
}

static void lk_ui_submit(struct lk_ui *ui)
{
    uint32_t now = sl_ms();
    if (ui->mode == LK_MODE_UNLOCK || ui->mode == LK_MODE_VERIFY)
    {
        uint32_t rem = sl_lk_cooldown_left_s(&lk_st, now);
        if (rem > 0)
        {
            char msg[96];
            snprintf(msg, sizeof msg, sl_tr("Try again in %u s"), (unsigned)rem);
            lk_ui_flash_err(ui, msg, 400);
            return;
        }
        bool persist = false;
        enum sl_lock_res res = sl_lk_verify(&lk_st, ui->buf, ui->buf_len, now, &persist);
        sl_lk_wipe(ui->buf, sizeof ui->buf);
        ui->buf_len = 0;
        if (persist)
            sl_lock_save(now);

        if (res == SL_LK_RES_OK)
        {
            sfx_play(SFX_UI_UNLOCK);
            if (ui->mode == LK_MODE_UNLOCK)
            {
                bool open_np = lk_pending_np;
                lk_pending_np = false;
                lk_armed = false;
                lk_chal_close();
                sl_power_state_set(&sl_power, SL_POWER_ACTIVE, now);
                sl_power_apply();
                if (open_np && !np_open)
                    np_show();
            }
            else
            {
                enum lk_target tgt = ui->next_tgt;
                page_pop();
                if (tgt == LK_TGT_NONE)
                {
                    sl_net_lock_erase();
                    sl_lk_clear(&lk_st);
                    lk_armed = false;
                    lk_settings_fill();
                    toast("Screen lock disabled");
                }
                else if (tgt == LK_TGT_PIN)
                {
                    lk_flow_open(LK_MODE_SETUP_1, SL_LOCK_PIN, LK_TGT_PIN, NULL, 0);
                }
                else if (tgt == LK_TGT_PATTERN)
                {
                    lk_flow_open(LK_MODE_SETUP_1, SL_LOCK_PATTERN, LK_TGT_PATTERN, NULL, 0);
                }
            }
            return;
        }
        if (res == SL_LK_RES_LOCKED)
        {
            char msg[96];
            snprintf(msg, sizeof msg, sl_tr("Try again in %u s"),
                     (unsigned)sl_lk_cooldown_left_s(&lk_st, now));
            lk_ui_flash_err(ui, msg, 450);
            return;
        }
        rem = sl_lk_cooldown_left_s(&lk_st, now);
        if (rem > 0)
        {
            char msg[96];
            snprintf(msg, sizeof msg, sl_tr("Try again in %u s"), (unsigned)rem);
            lk_ui_flash_err(ui, msg, 550);
        }
        else
        {
            lk_ui_flash_err(ui, ui->kind == SL_LOCK_PIN
                                    ? sl_tr("Wrong passcode")
                                    : sl_tr("Wrong pattern"),
                            ui->kind == SL_LOCK_PIN ? 360 : 520);
        }
        return;
    }

    if (ui->mode == LK_MODE_SETUP_1)
    {
        uint8_t k = ui->kind;
        uint8_t tmp[SL_LOCK_PAT_MAX];
        uint8_t tlen = ui->buf_len;
        if (!sl_lk_secret_valid(k, ui->buf, tlen))
        {
            lk_ui_flash_err(ui, k == SL_LOCK_PIN
                                    ? sl_tr("Enter at least 4 digits")
                                    : sl_tr("Connect at least 4 dots"),
                            520);
            return;
        }
        memcpy(tmp, ui->buf, tlen);
        page_pop();
        lk_flow_open(LK_MODE_SETUP_2, k, k == SL_LOCK_PIN ? LK_TGT_PIN : LK_TGT_PATTERN, tmp, tlen);
        sl_lk_wipe(tmp, sizeof tmp);
        return;
    }

    /* LK_MODE_SETUP_2: confirm match and persist */
    bool same = (ui->buf_len == ui->first_len) &&
                (memcmp(ui->buf, ui->first_buf, ui->first_len) == 0);
    if (!same)
    {
        lk_ui_flash_err(ui, ui->kind == SL_LOCK_PIN
                                ? sl_tr("Passcodes do not match")
                                : sl_tr("Patterns do not match"),
                        520);
        return;
    }

    uint8_t salt[SL_LOCK_SALT_LEN];
    if (!sl_net_random_bytes(salt, sizeof salt))
    {
        lk_ui_flash_err(ui, sl_tr("Could not save lock"), 600);
        return;
    }
    uint8_t show_pat = sl_lock_enabled() ? lk_st.show_pattern : 1u;
    uint8_t delay_idx = sl_lock_enabled() ? lk_st.delay_idx : 0u;
    uint8_t k = ui->kind;
    if (!sl_lk_set_secret(&lk_st, k, ui->buf, ui->buf_len, salt, show_pat, delay_idx))
    {
        sl_lk_wipe(salt, sizeof salt);
        lk_ui_flash_err(ui, sl_tr("Could not save lock"), 600);
        return;
    }
    sl_lk_wipe(salt, sizeof salt);
    if (!sl_lock_save(now))
    {
        sl_lk_clear(&lk_st);
        lk_ui_flash_err(ui, sl_tr("Could not save lock"), 600);
        return;
    }
    global_settings.sloppy_lock_off = false;
    settings_save();
    lk_armed = false;
    sfx_play(SFX_UI_LOCK);
    page_pop();
    lk_settings_fill();
    toast(k == SL_LOCK_PIN ? "Passcode saved" : "Pattern saved");
}

/* ---- PIN Keypad Handler ---- */

static void lk_pin_press_key(struct lk_ui *ui, int idx)
{
    if (!ui->root || ui->flash_timer)
        return;
    if (ui->mode == LK_MODE_UNLOCK || ui->mode == LK_MODE_VERIFY)
    {
        if (sl_lk_cooldown_left_s(&lk_st, sl_ms()) > 0 && idx != 9)
        {
            lk_ensure_cd_timer(ui);
            return;
        }
    }
    sfx_tap_ui();
    if (idx == 9)
    {
        if (ui->mode == LK_MODE_UNLOCK)
        {
            lk_pending_np = false;
            lk_chal_close();
        }
        else if (ui->mode == LK_MODE_SETUP_1 && ui->buf_len >= SL_LOCK_PIN_MIN)
        {
            lk_ui_submit(ui);
        }
        return;
    }
    if (idx == 11)
    {
        if (ui->buf_len > 0)
        {
            ui->buf[--ui->buf_len] = 0;
            lk_pin_refresh_dots(ui);
        }
        return;
    }
    uint8_t digit = (idx == 10) ? (uint8_t)'0' : (uint8_t)('1' + idx);
    int max_len = (ui->mode == LK_MODE_SETUP_1) ? (int)SL_LOCK_PIN_MAX : lk_pin_dot_count(ui);
    if ((int)ui->buf_len >= max_len)
        return;
    ui->buf[ui->buf_len++] = digit;
    lk_pin_refresh_dots(ui);
    if (ui->mode != LK_MODE_SETUP_1 && (int)ui->buf_len == max_len)
        lk_ui_submit(ui);
}

static void lk_pin_key_cb(lv_event_t *e)
{
    struct lk_ui *ui = &lk_flow_ui;
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    lk_pin_press_key(ui, idx);
}

/* ---- 3x3 Pattern Grid Painter & Touch Controller ---- */

#define LK_PAT_SIZE 360
#define LK_PAT_HIT_R2 (42 * 42)
static const int lk_node_pos[3] = { 56, 180, 304 };

static void lk_pat_draw_cb(lv_event_t *e)
{
    struct lk_ui *ui = (struct lk_ui *)lv_event_get_user_data(e);
    if (!ui || !ui->pad)
        return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(ui->pad, &a);
    int ox = a.x1, oy = a.y1;

    uint32_t col = ui->flash == 1 ? 0xe5484d : ui->flash == 2 ? 0x23804a : C_ACCENT_UI;
    bool draw_active = ui->show_trail || ui->flash != 0;

    if (ui->show_trail && ui->buf_len > 0)
    {
        lv_draw_line_dsc_t ld;
        lv_draw_line_dsc_init(&ld);
        ld.color = lv_color_hex(col);
        ld.width = 8;
        ld.opa = 205;
        ld.round_start = 1;
        ld.round_end = 1;
        for (uint8_t i = 1; i < ui->buf_len; i++)
        {
            int n0 = ui->buf[i - 1u], n1 = ui->buf[i];
            ld.p1.x = ox + lk_node_pos[n0 % 3];
            ld.p1.y = oy + lk_node_pos[n0 / 3];
            ld.p2.x = ox + lk_node_pos[n1 % 3];
            ld.p2.y = oy + lk_node_pos[n1 / 3];
            lv_draw_line(layer, &ld);
        }
        if (ui->pat_down && ui->flash == 0)
        {
            int last = ui->buf[ui->buf_len - 1u];
            ld.opa = 140;
            ld.p1.x = ox + lk_node_pos[last % 3];
            ld.p1.y = oy + lk_node_pos[last / 3];
            ld.p2.x = ox + ui->pat_fx;
            ld.p2.y = oy + ui->pat_fy;
            lv_draw_line(layer, &ld);
        }
    }

    for (int i = 0; i < 9; i++)
    {
        int cx = ox + lk_node_pos[i % 3];
        int cy = oy + lk_node_pos[i / 3];
        bool active = draw_active && sl_lk_pattern_has(ui->buf, ui->buf_len, i);
        if (active)
        {
            lv_draw_rect_dsc_t rd;
            lv_draw_rect_dsc_init(&rd);
            rd.radius = LV_RADIUS_CIRCLE;
            rd.bg_color = lv_color_hex(col);
            rd.bg_opa = 56;
            rd.border_width = 3;
            rd.border_color = lv_color_hex(col);
            rd.border_opa = 220;
            lv_area_t ha = { cx - 27, cy - 27, cx + 27, cy + 27 };
            lv_draw_rect(layer, &rd, &ha);

            lv_draw_rect_dsc_init(&rd);
            rd.radius = LV_RADIUS_CIRCLE;
            rd.bg_color = lv_color_hex(col);
            rd.bg_opa = LV_OPA_COVER;
            lv_area_t da = { cx - 9, cy - 9, cx + 9, cy + 9 };
            lv_draw_rect(layer, &rd, &da);
        }
        else
        {
            lv_draw_rect_dsc_t rd;
            lv_draw_rect_dsc_init(&rd);
            rd.radius = LV_RADIUS_CIRCLE;
            rd.bg_opa = LV_OPA_TRANSP;
            rd.border_width = 2;
            rd.border_color = lv_color_hex(ui->flash == 1 && !ui->show_trail ? 0xe5484d : C_SUB);
            rd.border_opa = 120;
            lv_area_t ha = { cx - 14, cy - 14, cx + 14, cy + 14 };
            lv_draw_rect(layer, &rd, &ha);

            lv_draw_rect_dsc_init(&rd);
            rd.radius = LV_RADIUS_CIRCLE;
            rd.bg_color = lv_color_hex(C_TEXT);
            rd.bg_opa = 170;
            lv_area_t da = { cx - 6, cy - 6, cx + 6, cy + 6 };
            lv_draw_rect(layer, &rd, &da);
        }
    }
}

static int lk_pat_hit_node(int lx, int ly)
{
    for (int i = 0; i < 9; i++)
    {
        int dx = lx - lk_node_pos[i % 3];
        int dy = ly - lk_node_pos[i / 3];
        if (dx * dx + dy * dy <= LK_PAT_HIT_R2)
            return i;
    }
    return -1;
}

static void lk_pat_touch(struct lk_ui *ui, bool down, int gx, int gy)
{
    if (!ui->pad || !ui->root || ui->flash_timer)
        return;
    if ((ui->mode == LK_MODE_UNLOCK || ui->mode == LK_MODE_VERIFY) &&
        sl_lk_cooldown_left_s(&lk_st, sl_ms()) > 0)
    {
        if (down) lk_ensure_cd_timer(ui);
        return;
    }
    lv_area_t a;
    lv_obj_get_coords(ui->pad, &a);
    int lx = gx - a.x1, ly = gy - a.y1;
    if (lx < 0) lx = 0;
    if (lx > LK_PAT_SIZE) lx = LK_PAT_SIZE;
    if (ly < 0) ly = 0;
    if (ly > LK_PAT_SIZE) ly = LK_PAT_SIZE;

    if (down)
    {
        if (!ui->pat_down)
        {
            ui->pat_down = true;
            sl_lk_wipe(ui->buf, sizeof ui->buf);
            ui->buf_len = 0;
        }
        ui->pat_fx = lx;
        ui->pat_fy = ly;
        int node = lk_pat_hit_node(lx, ly);
        if (node >= 0 && sl_lk_pattern_add(ui->buf, &ui->buf_len, node))
            sfx_tap_ui();
        lv_obj_invalidate(ui->pad);
        return;
    }
    if (!ui->pat_down)
        return;
    ui->pat_down = false;
    uint8_t n = ui->buf_len;
    if (n <= 1)
    {
        sl_lk_wipe(ui->buf, sizeof ui->buf);
        ui->buf_len = 0;
        lv_obj_invalidate(ui->pad);
        return;
    }
    if (n < SL_LOCK_PAT_MIN)
    {
        lk_ui_flash_err(ui, sl_tr("Connect at least 4 dots"), 550);
        return;
    }
    lk_ui_submit(ui);
}

static void lk_pat_ev_cb(lv_event_t *e)
{
    struct lk_ui *ui = (struct lk_ui *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESS_LOST)
    {
        ui->pat_down = false;
        sl_lk_wipe(ui->buf, sizeof ui->buf);
        ui->buf_len = 0;
        if (ui->pad) lv_obj_invalidate(ui->pad);
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    lv_point_t pt = { 0, 0 };
    if (indev)
        lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING)
        lk_pat_touch(ui, true, pt.x, pt.y);
    else if (code == LV_EVENT_RELEASED)
        lk_pat_touch(ui, false, pt.x, pt.y);
}

/* ---- Shared Widget Builders ---- */

static void lk_build_pin_ui(struct lk_ui *ui, lv_obj_t *parent, bool is_overlay)
{
    int total_dots = lk_pin_dot_count(ui);
    int dot_sz = 18, dot_gap = 16;
    int row_w = total_dots * dot_sz + (total_dots - 1) * dot_gap;
    ui->dots_row = box(parent);
    lv_obj_set_size(ui->dots_row, row_w, dot_sz + 8);
    lv_obj_align(ui->dots_row, LV_ALIGN_TOP_MID, 0, is_overlay ? 204 : 84);
    for (int i = 0; i < total_dots && i < (int)SL_LOCK_PIN_MAX; i++)
    {
        lv_obj_t *d = box(ui->dots_row);
        lv_obj_set_size(d, dot_sz, dot_sz);
        lv_obj_set_pos(d, i * (dot_sz + dot_gap), 4);
        lv_obj_set_style_radius(d, SL_R_FULL, 0);
        ui->dots[i] = d;
    }

    int ksz = is_overlay ? 88 : 84;
    int gx = is_overlay ? 26 : 18;
    int gy = is_overlay ? 18 : 16;
    int y0 = is_overlay ? 272 : 132;
    static const char *const digits[9] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };

    for (int i = 0; i < 12; i++)
    {
        if (i == 9 && ui->mode != LK_MODE_UNLOCK && ui->mode != LK_MODE_SETUP_1)
            continue;
        int col = i % 3, row = i / 3;
        lv_obj_t *k = box(parent);
        lv_obj_set_size(k, ksz, ksz);
        lv_obj_align(k, LV_ALIGN_TOP_MID, (col - 1) * (ksz + gx), y0 + row * (ksz + gy));
        lv_obj_set_style_radius(k, sl_zune() ? 0 : SL_R_FULL, 0);
        bool ghost = (i == 9 && ui->mode == LK_MODE_UNLOCK) || i == 11;
        lv_obj_set_style_bg_color(k, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_opa(k, ghost ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(k, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(k, LV_OPA_COVER, LV_STATE_PRESSED);
        if (i < 9 || i == 10)
        {
            lv_obj_center(text(k, i == 10 ? "0" : digits[i], &ss_semibold_30, C_TEXT));
        }
        else if (i == 9)
        {
            if (ui->mode == LK_MODE_UNLOCK)
                lv_obj_center(text(k, sl_tr("Cancel"), &ss_semibold_18, C_SUB));
            else
                lv_obj_center(text(k, LV_SYMBOL_OK, &sl_sym_24, C_SUB));
        }
        else
        {
            lv_obj_center(text(k, LV_SYMBOL_BACKSPACE, &sl_sym_24, C_TEXT));
        }
        if (!is_overlay)
        {
            press_motion(k);
            on_click(k, lk_pin_key_cb, (void *)(intptr_t)i);
        }
        ui->keys[i] = k;
    }
    lk_pin_refresh_dots(ui);
}

static void lk_build_pattern_ui(struct lk_ui *ui, lv_obj_t *parent, bool is_overlay)
{
    lv_obj_t *pad = box(parent);
    lv_obj_set_size(pad, LK_PAT_SIZE, LK_PAT_SIZE);
    lv_obj_align(pad, LV_ALIGN_TOP_MID, 0, is_overlay ? 224 : 92);
    lv_obj_set_style_bg_opa(pad, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(pad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(pad, LV_OBJ_FLAG_USER_1);
    lv_obj_add_event_cb(pad, lk_pat_draw_cb, LV_EVENT_DRAW_MAIN, ui);
    if (!is_overlay)
    {
        lv_obj_add_flag(pad, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(pad, lk_pat_ev_cb, LV_EVENT_PRESSED, ui);
        lv_obj_add_event_cb(pad, lk_pat_ev_cb, LV_EVENT_PRESSING, ui);
        lv_obj_add_event_cb(pad, lk_pat_ev_cb, LV_EVENT_RELEASED, ui);
        lv_obj_add_event_cb(pad, lk_pat_ev_cb, LV_EVENT_PRESS_LOST, ui);
    }
    ui->pad = pad;

    if (is_overlay)
    {
        lv_obj_t *cb = box(parent);
        lv_obj_set_size(cb, 160, 52);
        lv_obj_align(cb, LV_ALIGN_BOTTOM_MID, 0, -54);
        lv_obj_set_style_radius(cb, sl_zune() ? 0 : SL_R_FULL, 0);
        lv_obj_set_style_bg_color(cb, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_opa(cb, LV_OPA_COVER, 0);
        lv_obj_center(text(cb, sl_tr("Cancel"), &ss_semibold_18, C_TEXT));
        ui->cancel_btn = cb;
    }
}

static bool lk_point_over(lv_obj_t *o, int x, int y, int pad)
{
    if (!o)
        return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return x >= a.x1 - pad && x <= a.x2 + pad && y >= a.y1 - pad && y <= a.y2 + pad;
}

static void lk_chal_touch(bool down, int x, int y)
{
    struct lk_ui *ui = &lk_chal_ui;
    if (!lk_chal_root || !ui->root)
        return;

    if (ui->kind == SL_LOCK_PATTERN)
    {
        bool over_cancel = lk_point_over(ui->cancel_btn, x, y, 8);
        if (down)
        {
            if (!ui->pat_down && (ui->cancel_held || over_cancel))
            {
                ui->cancel_held = true;
                if (over_cancel)
                    lv_obj_add_state(ui->cancel_btn, LV_STATE_PRESSED);
                else if (ui->cancel_btn)
                    lv_obj_remove_state(ui->cancel_btn, LV_STATE_PRESSED);
                return;
            }
            lk_pat_touch(ui, true, x, y);
            return;
        }
        if (ui->cancel_held)
        {
            ui->cancel_held = false;
            if (ui->cancel_btn)
                lv_obj_remove_state(ui->cancel_btn, LV_STATE_PRESSED);
            if (over_cancel)
            {
                sfx_tap_ui();
                lk_pending_np = false;
                lk_chal_close();
            }
            return;
        }
        lk_pat_touch(ui, false, x, y);
        return;
    }

    /* PIN overlay: direct hit testing against the 12 key widgets */
    int hit = -1;
    for (int i = 0; i < 12; i++)
    {
        if (ui->keys[i] && lk_point_over(ui->keys[i], x, y, 6))
        {
            hit = i;
            break;
        }
    }
    if (down)
    {
        if (ui->held_key != hit)
        {
            if (ui->held_key >= 0 && ui->keys[ui->held_key])
                lv_obj_remove_state(ui->keys[ui->held_key], LV_STATE_PRESSED);
            ui->held_key = hit;
            if (hit >= 0 && ui->keys[hit])
                lv_obj_add_state(ui->keys[hit], LV_STATE_PRESSED);
        }
        return;
    }
    int prev = ui->held_key;
    ui->held_key = -1;
    if (prev >= 0 && ui->keys[prev])
        lv_obj_remove_state(ui->keys[prev], LV_STATE_PRESSED);
    if (prev >= 0 && prev == hit)
        lk_pin_press_key(ui, prev);
}

static void lk_chal_open(bool open_np)
{
    if (!sl_lock_armed() || !sl_power_overlay)
        return;
    lk_chal_close();
    lk_pending_np = open_np;

    struct lk_ui *ui = &lk_chal_ui;
    memset(ui, 0, sizeof *ui);
    ui->mode = LK_MODE_UNLOCK;
    ui->kind = lk_st.kind;
    ui->is_overlay = true;
    ui->show_trail = (lk_st.kind == SL_LOCK_PATTERN) && (lk_st.show_pattern != 0);
    ui->held_key = -1;

    lv_obj_t *r = box(sl_power_overlay);
    lv_obj_set_pos(r, 0, 0);
    lv_obj_set_size(r, LCD_WIDTH, LCD_HEIGHT);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lk_chal_root = r;
    ui->root = r;

    lv_obj_t *ico = text(r, SL_SYM_LOCK, &sl_sym_24, C_ACCENT_UI);
    lv_obj_align(ico, LV_ALIGN_TOP_MID, 0, 62);

    ui->title_lbl = text(r, ui->kind == SL_LOCK_PIN
                                ? sl_tr("Enter passcode")
                                : sl_tr("Draw pattern"),
                         &ss_semibold_23, C_TEXT);
    lv_obj_align(ui->title_lbl, LV_ALIGN_TOP_MID, 0, 108);

    char sub[96];
    lk_ui_default_sub(ui, sub, sizeof sub);
    uint32_t rem = sl_lk_cooldown_left_s(&lk_st, sl_ms());
    ui->sub_lbl = text(r, sub, &ss_regular_18, rem > 0 ? 0xe5484d : C_SUB);
    lv_obj_set_width(ui->sub_lbl, LCD_WIDTH - 48);
    lv_obj_set_style_text_align(ui->sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->sub_lbl, LV_ALIGN_TOP_MID, 0, 150);

    if (ui->kind == SL_LOCK_PIN)
        lk_build_pin_ui(ui, r, true);
    else
        lk_build_pattern_ui(ui, r, true);

    lk_ensure_cd_timer(ui);
    lv_obj_move_foreground(r);
    sl_power.activity_at = sl_ms();
    lv_obj_update_layout(r);
}

/* ---- Settings Flow Page (Verify / Setup Step 1 / Setup Step 2) ---- */

static void lk_flow_deleted_cb(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != lk_flow_page)
        return;
    lk_ui_cleanup(&lk_flow_ui);
    lk_flow_page = NULL;
}

static void lk_flow_open(enum lk_mode mode, uint8_t kind, enum lk_target next_tgt,
                         const uint8_t *first_buf, uint8_t first_len)
{
    const char *title =
        mode == LK_MODE_VERIFY ? (kind == SL_LOCK_PIN ? "Current passcode" : "Current pattern") :
        mode == LK_MODE_SETUP_1 ? (kind == SL_LOCK_PIN ? "Choose a passcode" : "Draw a new pattern") :
                                  (kind == SL_LOCK_PIN ? "Confirm passcode" : "Draw pattern again");

    lv_obj_t *p, *body = page_new(title, &p);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lk_flow_page = p;
    lv_obj_add_event_cb(p, lk_flow_deleted_cb, LV_EVENT_DELETE, NULL);

    struct lk_ui *ui = &lk_flow_ui;
    lk_ui_cleanup(ui);
    memset(ui, 0, sizeof *ui);
    ui->mode = mode;
    ui->next_tgt = next_tgt;
    ui->kind = kind;
    ui->is_overlay = false;
    ui->show_trail = (mode == LK_MODE_VERIFY) ? (lk_st.show_pattern != 0) : true;
    ui->held_key = -1;
    if (first_buf && first_len > 0 && first_len <= SL_LOCK_PAT_MAX)
    {
        memcpy(ui->first_buf, first_buf, first_len);
        ui->first_len = first_len;
    }

    lv_obj_t *wrap = box(body);
    lv_obj_set_size(wrap, lv_pct(100), 560);
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
    if (kind == SL_LOCK_PATTERN)
        lv_obj_add_flag(wrap, LV_OBJ_FLAG_USER_1);
    ui->root = wrap;

    char sub[96];
    lk_ui_default_sub(ui, sub, sizeof sub);
    uint32_t rem = (mode == LK_MODE_VERIFY) ? sl_lk_cooldown_left_s(&lk_st, sl_ms()) : 0;
    ui->sub_lbl = text(wrap, sub, &ss_regular_18, rem > 0 ? 0xe5484d : C_SUB);
    lv_obj_set_width(ui->sub_lbl, LCD_WIDTH - 48);
    lv_obj_set_style_text_align(ui->sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->sub_lbl, LV_ALIGN_TOP_MID, 0, 26);

    if (kind == SL_LOCK_PIN)
        lk_build_pin_ui(ui, wrap, false);
    else
        lk_build_pattern_ui(ui, wrap, false);

    lk_ensure_cd_timer(ui);
    page_push(p);
}

/* ---- Settings Page (0x20061) ---- */

static void lk_method_cb(lv_event_t *e)
{
    enum lk_target tgt = (enum lk_target)(intptr_t)lv_event_get_user_data(e);
    if (sl_lock_enabled())
    {
        lk_flow_open(LK_MODE_VERIFY, lk_st.kind, tgt, NULL, 0);
        return;
    }
    if (tgt == LK_TGT_PIN)
        lk_flow_open(LK_MODE_SETUP_1, SL_LOCK_PIN, LK_TGT_PIN, NULL, 0);
    else if (tgt == LK_TGT_PATTERN)
        lk_flow_open(LK_MODE_SETUP_1, SL_LOCK_PATTERN, LK_TGT_PATTERN, NULL, 0);
}

static void lk_delay_apply(int idx)
{
    if (!sl_lock_enabled() || idx < 0 || idx > 2)
        return;
    lk_st.delay_idx = (uint8_t)idx;
    if (!sl_lock_save(sl_ms()))
        toast_warn("Could not save lock settings");
}

static void lk_show_pat_apply(int on)
{
    if (!sl_lock_enabled())
        return;
    lk_st.show_pattern = on ? 1u : 0u;
    if (!sl_lock_save(sl_ms()))
        toast_warn("Could not save lock settings");
}

static void lk_lock_now_cb(lv_event_t *e)
{
    (void)e;
    sl_power_lock("screen lock settings");
}

static void lk_settings_deleted_cb(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != lk_set_page)
        return;
    lk_set_page = NULL;
    lk_set_body = NULL;
}

static void lk_settings_fill(void)
{
    if (!lk_set_body)
        return;
    lv_obj_clean(lk_set_body);

    lv_obj_t *g = set_group(lk_set_body, "UNLOCK METHOD");
    set_action_sub(g, LV_SYMBOL_EYE_OPEN, !sl_lock_enabled() ? 0x3aa856 : 0x66738a,
                   "None (Swipe)",
                   !sl_lock_enabled() ? "Active" : "Swipe up to unlock",
                   lk_method_cb, (void *)(intptr_t)LK_TGT_NONE);
    set_action_sub(g, LV_SYMBOL_KEYBOARD, lk_st.kind == SL_LOCK_PIN ? 0x2d7ff0 : 0x66738a,
                   "Passcode",
                   lk_st.kind == SL_LOCK_PIN ? "Active · Change passcode" : "4 to 8 digit PIN",
                   lk_method_cb, (void *)(intptr_t)LK_TGT_PIN);
    set_action_sub(g, SL_SYM_LOCK, lk_st.kind == SL_LOCK_PATTERN ? 0x2d7ff0 : 0x66738a,
                   "Pattern",
                   lk_st.kind == SL_LOCK_PATTERN ? "Active · Change pattern" : "3x3 dot pattern",
                   lk_method_cb, (void *)(intptr_t)LK_TGT_PATTERN);

    if (sl_lock_enabled())
    {
        static const char *const delays[] = { "Immediately", "1 min", "5 min" };
        g = set_group(lk_set_body, "OPTIONS");
        opt_label(g, "Auto-lock after sleep");
        opt_chips(g, delays, 3, lk_st.delay_idx <= 2 ? (int)lk_st.delay_idx : 0, lk_delay_apply);
        if (lk_st.kind == SL_LOCK_PATTERN)
            set_switch(g, "Show pattern", "Highlight dots and lines while drawing",
                       lk_st.show_pattern != 0, lk_show_pat_apply);
        set_action_sub(g, LV_SYMBOL_POWER, 0x3aa856, "Lock now",
                       "Turn off the screen and require unlock", lk_lock_now_cb, NULL);
    }

    opt_note(lk_set_body, "Stored as a salted SHA-256 hash in internal storage. Erasing GabagoolOS data clears the lock.");
}

static void lk_settings_page(void)
{
    if (page_bring_back(lk_set_page))
    {
        lk_settings_fill();
        return;
    }
    lv_obj_t *p, *body = page_new("Screen lock", &p);
    lk_set_page = p;
    lk_set_body = body;
    lv_obj_add_event_cb(p, lk_settings_deleted_cb, LV_EVENT_DELETE, NULL);
    lk_settings_fill();
    page_push(p);
}
