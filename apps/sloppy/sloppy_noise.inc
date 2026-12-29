/* Noise Wall: real-time procedural stereo colored-noise generator & mixer
 * (White, Pink, Brown, Red), tone low-pass filter, master level, presets,
 * clickless fades, built-in sleep timer, and background/screen-off playback.
 * Uses Rockbox's PCM_MIXER_CHAN_VOICE channel directly with zero sample files.
 * Included by sloppy.c after sloppy_settings.inc, sloppy_stations.inc and
 * sloppy_arcade.inc. */
#include "sloppy_noise_dsp.h"

#define NW_FILE    ROCKBOX_DIR "/gabagool/noisewall.txt"
#define NW_OUT     1024
#define NW_FADE_MS 15000u

static struct nw_cfg nw_cfg;
static struct nw_dsp nw_dsp;
static bool nw_cfg_loaded, nw_dirty;
static bool nw_timer_fading;
static uint32_t nw_timer_end_ms;
static int16_t nw_out[2][NW_OUT * 2];
static unsigned nw_buf_idx;

/* Live page widget handles (cleared on LV_EVENT_DELETE; playback continues in background) */
static lv_obj_t *nw_page_obj, *nw_status_dot, *nw_status_lbl;
static lv_obj_t *nw_go_btn, *nw_go_lbl, *nw_timer_btn, *nw_timer_lbl, *nw_reset_btn, *nw_timer_menu;
static lv_obj_t *nw_preset_btns[NW_PRESET_N];
static lv_obj_t *nw_ch_sl[NW_CH_N], *nw_ch_val[NW_CH_N];
static lv_obj_t *nw_tone_sl, *nw_tone_val, *nw_master_sl, *nw_master_val;

static bool nw_on_top(void)
{
    return nw_page_obj && npages && pages[npages - 1] == nw_page_obj;
}

static uint32_t nw_ch_color(int ch)
{
    bool light = sl_theme() == 1;
    switch (ch)
    {
        case NW_CH_WHITE: return light ? 0x94a3b8 : 0xdde5ef;
        case NW_CH_GREY:  return light ? 0x5b6778 : 0x9ba7b8;
        case NW_CH_PINK:  return light ? 0xc74d78 : 0xe88ca9;
        case NW_CH_GREEN: return light ? 0x2b8a55 : 0x6bc48e;
        case NW_CH_BROWN: return light ? 0x8f5b34 : 0xc68e5e;
        case NW_CH_RED:   return light ? 0xc43d35 : 0xe36257;
        default:          return light ? 0x2d3748 : 0x7b88a8;   /* Black noise: deep obsidian-slate */
    }
}

static const char *const nw_ch_names[NW_CH_N] = {
    "White noise", "Grey noise", "Pink noise", "Green noise", "Brown noise", "Red noise", "Black noise"
};

static void nw_load(void)
{
    if (nw_cfg_loaded) return;
    nw_cfg_loaded = true;
    nw_cfg_defaults(&nw_cfg);
    char b[256];
    int fd = open(NW_FILE, O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (got >= 5)
    {
        b[got] = '\0';
        nw_cfg_parse(b, (int)got, &nw_cfg);
    }
    nw_dsp_init(&nw_dsp, 44100, &nw_cfg);
}

static void nw_flush(void)
{
    if (!nw_dirty) return;
    nw_dirty = false;
    char b[256];
    int len = nw_cfg_format(b, sizeof b, &nw_cfg);
    if (len <= 0) return;
    (void)sl_atomic_write(NW_FILE, b, (size_t)len);
}

static void nw_get_more(const void **start, size_t *size)
{
    int16_t *dst = nw_out[nw_buf_idx & 1u];
    nw_buf_idx ^= 1u;
    nw_dsp_render(&nw_dsp, dst, NW_OUT);
    *start = dst;
    *size = sizeof nw_out[0];
}

static void nw_mix_summary(char *out, size_t cap)
{
    int mp = nw_cfg_match_preset(&nw_cfg);
    if (mp >= 0)
    {
        strlcpy(out, sl_tr(nw_presets[mp].name), cap);
        return;
    }
    int active = 0, last = -1;
    for (int i = 0; i < NW_CH_N; i++)
        if (nw_cfg.ch[i]) { active++; last = i; }
    if (active == 0)
        strlcpy(out, sl_tr("Muted"), cap);
    else if (active == 1)
        strlcpy(out, sl_tr(nw_ch_names[last]), cap);
    else
        snprintf(out, cap, "%s (%d)", sl_tr("Custom mix"), active);
}

static void nw_get_current_cfg(uint8_t ch[7], uint8_t *tone, uint8_t *master,
                               char *summary, size_t cap)
{
    nw_load();
    if (ch)
        for (int i = 0; i < NW_CH_N && i < 7; i++)
            ch[i] = nw_cfg.ch[i];
    if (tone) *tone = nw_cfg.tone;
    if (master) *master = nw_cfg.master;
    if (summary && cap)
        nw_mix_summary(summary, cap);
}

static void nw_format_choice(int idx, char *out, size_t cap)
{
    if (idx <= 0 || idx >= NW_TIMER_CHOICES)
    {
        strlcpy(out, sl_tr("Off"), cap);
        return;
    }
    int m = nw_timer_mins[idx];
    if (m >= 60 && (m % 60) == 0)
        snprintf(out, cap, sl_tr("%d h"), m / 60);
    else
        snprintf(out, cap, "%d %s", m, sl_tr("min"));
}

static void nw_format_timer_btn(char *out, size_t cap)
{
    if (nw_active && nw_timer_end_ms)
    {
        int32_t left_ms = (int32_t)(nw_timer_end_ms - sl_ms());
        int secs = left_ms > 0 ? (int)((left_ms + 999) / 1000) : 0;
        if (secs >= 3600)
            snprintf(out, cap, LV_SYMBOL_BELL "  %d:%02d:%02d", secs / 3600, (secs / 60) % 60, secs % 60);
        else
            snprintf(out, cap, LV_SYMBOL_BELL "  %d:%02d", secs / 60, secs % 60);
    }
    else
    {
        char choice[24];
        nw_format_choice(nw_cfg.timer, choice, sizeof choice);
        snprintf(out, cap, LV_SYMBOL_BELL "  %s  " LV_SYMBOL_DOWN, choice);
    }
}

static const char *nw_tone_word(int tone)
{
    return tone >= 95 ? "Open" : tone >= 65 ? "Soft" : tone >= 30 ? "Warm" : "Dark";
}

static void nw_ui_refresh(void)
{
    if (!nw_page_obj) return;
    char mix[80], b[112];
    nw_mix_summary(mix, sizeof mix);

    if (nw_active)
    {
        if (nw_timer_fading)
            snprintf(b, sizeof b, "%s \xc2\xb7 %s", sl_tr("Fading out"), mix);
        else
            snprintf(b, sizeof b, "%s \xc2\xb7 %s", sl_tr("Playing"), mix);
    }
    else
        snprintf(b, sizeof b, "%s \xc2\xb7 %s", sl_tr("Ready"), mix);

    label_if_changed(nw_status_lbl, b);
    lv_obj_set_style_bg_color(nw_status_dot, lv_color_hex(nw_active ? C_ACCENT : C_DIM), 0);

    label_if_changed(nw_go_lbl, sl_tr(nw_active ? LV_SYMBOL_PAUSE "  Stop" : LV_SYMBOL_PLAY "  Start"));

    nw_format_timer_btn(b, sizeof b);
    label_if_changed(nw_timer_lbl, b);
    bool timer_on = nw_cfg.timer > 0;
    if (!sl_zune())
    {
        lv_obj_set_style_border_color(nw_timer_btn, lv_color_hex(timer_on && nw_active ? C_ACCENT : C_SUB), 0);
        lv_obj_set_style_border_opa(nw_timer_btn, timer_on && nw_active ? LV_OPA_80 : 36, 0);
    }

    int mp = nw_cfg_match_preset(&nw_cfg);
    for (int p = 0; p < NW_PRESET_N; p++)
    {
        bool on = (p == mp);
        lv_obj_set_style_bg_color(nw_preset_btns[p], lv_color_hex(on ? C_ACCENT : C_CARD), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(nw_preset_btns[p], 0),
                                    lv_color_hex(on ? sl_accent_ink() : C_TEXT), 0);
    }

    if (nw_reset_btn)
    {
        bool any = !nw_cfg_all_zero(&nw_cfg);
        lv_obj_set_style_text_color(lv_obj_get_child(nw_reset_btn, 0),
                                    lv_color_hex(any ? C_TEXT : C_DIM), 0);
    }

    for (int i = 0; i < NW_CH_N; i++)
    {
        if (lv_slider_get_value(nw_ch_sl[i]) != nw_cfg.ch[i])
            lv_slider_set_value(nw_ch_sl[i], nw_cfg.ch[i], LV_ANIM_OFF);
        snprintf(b, sizeof b, "%u%%", (unsigned)nw_cfg.ch[i]);
        label_if_changed(nw_ch_val[i], b);
        lv_obj_set_style_text_color(nw_ch_val[i],
                                    lv_color_hex(nw_cfg.ch[i] ? nw_ch_color(i) : C_DIM), 0);
    }

    if (lv_slider_get_value(nw_tone_sl) != nw_cfg.tone)
        lv_slider_set_value(nw_tone_sl, nw_cfg.tone, LV_ANIM_OFF);
    snprintf(b, sizeof b, "%s", sl_tr(nw_tone_word(nw_cfg.tone)));
    label_if_changed(nw_tone_val, b);

    if (lv_slider_get_value(nw_master_sl) != nw_cfg.master)
        lv_slider_set_value(nw_master_sl, nw_cfg.master, LV_ANIM_OFF);
    snprintf(b, sizeof b, "%u%%", (unsigned)nw_cfg.master);
    label_if_changed(nw_master_val, b);
}

static void nw_arm_timer(void)
{
    nw_timer_fading = false;
    if (nw_cfg.timer > 0 && nw_cfg.timer < NW_TIMER_CHOICES)
    {
        nw_timer_end_ms = sl_ms() + (uint32_t)nw_timer_mins[nw_cfg.timer] * 60000u;
        if (!nw_timer_end_ms) nw_timer_end_ms = 1;
    }
    else
        nw_timer_end_ms = 0;
}

static void nw_stop(const char *why)
{
    if (nw_active)
    {
        mixer_channel_stop(PCM_MIXER_CHAN_VOICE);
        nw_active = false;
        sl_log("noisewall: stopped%s%s", why ? " (" : "", why ? why : "");
    }
    nw_timer_end_ms = 0;
    nw_timer_fading = false;
    if (why) toast(why);
    mini_update();
    statusbar_update();
    nw_ui_refresh();
}

static void nw_start(void)
{
    nw_load();
    if (nw_cfg_all_zero(&nw_cfg))
    {
        nw_cfg.ch[NW_CH_PINK] = 60;
        nw_cfg.ch[NW_CH_BROWN] = 25;
        nw_dirty = true;
    }
    if (nw_cfg.master == 0)
    {
        nw_cfg.master = 75;
        nw_dirty = true;
    }
    /* One voice-channel owner at a time: pause songs and stop competing streams */
    if (is_playing()) audio_pause();
    if (st_on()) st_end(NULL);
    if (ap_active) { mixer_channel_stop(PCM_MIXER_CHAN_VOICE); ap_active = false; ap_held_off = true; }
    if (sl_btrx_active) { mixer_channel_stop(PCM_MIXER_CHAN_VOICE); sl_btrx_active = false; sl_btrx_held_off = true; }
    if (arc_sound_on) arc_sound_stop();
    if (nw_active) { mixer_channel_stop(PCM_MIXER_CHAN_VOICE); nw_active = false; }

    uint32_t fs = mixer_get_frequency();
    if (fs < 8000) fs = 44100;
    nw_dsp_start(&nw_dsp, fs, &nw_cfg);
    nw_arm_timer();

    const void *start;
    size_t size;
    nw_get_more(&start, &size);
    mixer_channel_set_amplitude(PCM_MIXER_CHAN_VOICE, MIX_AMP_UNITY);
    mixer_channel_play_data(PCM_MIXER_CHAN_VOICE, nw_get_more, start, size);
    nw_active = true;
    sl_log("noisewall: started at %lu Hz (W=%u Gy=%u P=%u Gr=%u B=%u R=%u Bk=%u tone=%u master=%u timer=%dm)",
           (unsigned long)fs,
           (unsigned)nw_cfg.ch[NW_CH_WHITE], (unsigned)nw_cfg.ch[NW_CH_GREY],
           (unsigned)nw_cfg.ch[NW_CH_PINK],  (unsigned)nw_cfg.ch[NW_CH_GREEN],
           (unsigned)nw_cfg.ch[NW_CH_BROWN], (unsigned)nw_cfg.ch[NW_CH_RED],
           (unsigned)nw_cfg.ch[NW_CH_BLACK],
           (unsigned)nw_cfg.tone, (unsigned)nw_cfg.master, nw_timer_mins[nw_cfg.timer]);
    nw_flush();
    mini_update();
    statusbar_update();
    nw_ui_refresh();
}

static void nw_toggle(void)
{
    if (nw_active) nw_stop(NULL);
    else nw_start();
}

static void nw_poll(void)
{
    if (!nw_active) return;
    reset_poweroff_timer();   /* active ambient playback: Auto power off waits */
    if (is_playing())
    {
        nw_stop("Noise Wall off: your music is playing");
        return;
    }
    if (nw_timer_end_ms)
    {
        int32_t left = (int32_t)(nw_timer_end_ms - sl_ms());
        if (left <= 0)
        {
            nw_stop(NULL);
            sl_log("noisewall: timer finished");
            notify_ex(NS_MUSIC, NOTE_INFO, 0, NA_NONE, "noisewall", "Noise Wall: timer finished");
            return;
        }
        if ((uint32_t)left <= NW_FADE_MS && !nw_timer_fading)
        {
            nw_timer_fading = true;
            nw_dsp_fade(&nw_dsp, false, (uint32_t)left);
            sl_log("noisewall: fading out over %d s", (int)((left + 500) / 1000));
        }
        if (nw_page_obj && !wallpaper_screen_dark)
            nw_ui_refresh();
    }
}

static void nw_go_cb(lv_event_t *e) { (void)e; nw_toggle(); }

static void nw_timer_menu_close(void)
{
    if (!nw_timer_menu) return;
    lv_obj_t *m = nw_timer_menu;
    nw_timer_menu = NULL;
    lv_obj_delete(m);
}

static void nw_timer_select(int idx)
{
    if (idx < 0 || idx >= NW_TIMER_CHOICES) return;
    nw_cfg.timer = (uint8_t)idx;
    nw_dirty = true;
    if (nw_active)
    {
        bool was_fading = nw_timer_fading;
        nw_arm_timer();
        if (was_fading) nw_dsp_fade(&nw_dsp, true, 220);   /* timer extended during fade: come back smoothly */
    }
    nw_flush();
    nw_timer_menu_close();
    nw_ui_refresh();
}

static void nw_timer_item_cb(lv_event_t *e)
{
    nw_timer_select((int)(intptr_t)lv_event_get_user_data(e));
}

static void nw_timer_scrim_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == nw_timer_menu)
        nw_timer_menu_close();
}

static void nw_timer_menu_open(void)
{
    if (!nw_page_obj) return;
    if (nw_timer_menu) { nw_timer_menu_close(); return; }

    /* Full-page dim scrim; tapping outside dismisses the dropdown */
    lv_obj_t *scrim = box(nw_page_obj);
    nw_timer_menu = scrim;
    lv_obj_set_pos(scrim, 0, 0);
    lv_obj_set_size(scrim, W, H);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, LV_OPA_40, 0);
    lv_obj_remove_flag(scrim, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);
    lv_obj_add_event_cb(scrim, nw_timer_scrim_cb, LV_EVENT_CLICKED, NULL);

    /* Anchored scrollable dropdown directly beneath the Timer pill */
    lv_area_t ba;
    lv_obj_update_layout(nw_page_obj);
    lv_obj_get_coords(nw_timer_btn, &ba);
    int mw = 216;
    int mx = ba.x2 - mw + 1;
    if (mx < SL_GUTTER) mx = SL_GUTTER;
    if (mx + mw > W - SL_GUTTER) mx = W - SL_GUTTER - mw;
    int my = ba.y2 + 8;
    int mh = H - my - 24;
    if (mh > 366) mh = 366;   /* 7 * 52 px rows + 2 px hairline border */
    if (mh < 210) { mh = 262; my = H - mh - 24; }

    lv_obj_t *menu = box(scrim);
    lv_obj_set_pos(menu, mx, my);
    lv_obj_set_size(menu, mw, mh);
    lv_obj_set_style_radius(menu, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(menu, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(menu, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(menu, true, 0);
    hairline(menu);
    sl_elevate(menu, SL_E2, 0);
    lv_obj_remove_flag(menu, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);
    lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(menu, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(menu, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_bg_color(menu, lv_color_hex(C_SUB), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(menu, LV_OPA_50, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(menu, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(menu, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(menu, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_ver(menu, 8, LV_PART_SCROLLBAR);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);

    lv_obj_t *sel_row = NULL;
    for (int i = 0; i < NW_TIMER_CHOICES; i++)
    {
        bool on = (i == nw_cfg.timer);
        lv_obj_t *r = box(menu);
        lv_obj_set_size(r, lv_pct(100), 52);
        lv_obj_set_style_pad_hor(r, 16, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (sl_ui_rtl()) lv_obj_set_style_base_dir(r, LV_BASE_DIR_RTL, 0);

        char label[24];
        nw_format_choice(i, label, sizeof label);
        lv_obj_t *t = text(r, label, &ss_semibold_21, on ? C_ACCENT : C_TEXT);
        sl_label_deep(t);
        if (on)
        {
            text(r, LV_SYMBOL_OK, &sl_sym_18, C_ACCENT);
            sel_row = r;
        }
        if (i > 0 && !sl_zune())
        {
            lv_obj_t *rule = box(r);
            lv_obj_add_flag(rule, LV_OBJ_FLAG_IGNORE_LAYOUT);
            lv_obj_set_size(rule, mw - 34, 1);
            lv_obj_align(rule, LV_ALIGN_TOP_LEFT, 0, 0);
            lv_obj_set_style_bg_color(rule, lv_color_hex(C_SUB), 0);
            lv_obj_set_style_bg_opa(rule, 40, 0);
        }
        on_click(r, nw_timer_item_cb, (void *)(intptr_t)i);
    }
    if (sel_row)
    {
        lv_obj_update_layout(menu);
        lv_obj_scroll_to_view(sel_row, LV_ANIM_OFF);
    }
}

static void nw_timer_cb(lv_event_t *e)
{
    (void)e;
    nw_timer_menu_open();
}

static void nw_apply_preset(int p)
{
    nw_load();
    if (p < 0 || p >= NW_PRESET_N) return;
    for (int i = 0; i < NW_CH_N; i++) nw_cfg.ch[i] = nw_presets[p].ch[i];
    nw_cfg.tone = nw_presets[p].tone;
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_flush();
    nw_ui_refresh();
}

static void nw_preset_cb(lv_event_t *e)
{
    nw_apply_preset((int)(intptr_t)lv_event_get_user_data(e));
}

static void nw_reset_cb(lv_event_t *e)
{
    (void)e;
    for (int i = 0; i < NW_CH_N; i++) nw_cfg.ch[i] = 0;
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_flush();
    nw_ui_refresh();
}

static void nw_ch_toggle_cb(lv_event_t *e)
{
    int ch = (int)(intptr_t)lv_event_get_user_data(e);
    if (ch < 0 || ch >= NW_CH_N) return;
    nw_cfg.ch[ch] = nw_cfg.ch[ch] > 0 ? 0 : 70;
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_flush();
    nw_ui_refresh();
}

static void nw_ch_slider_cb(lv_event_t *e)
{
    int ch = (int)(intptr_t)lv_event_get_user_data(e);
    if (ch < 0 || ch >= NW_CH_N) return;
    lv_event_code_t code = lv_event_get_code(e);
    int v = (int)lv_slider_get_value(nw_ch_sl[ch]);
    nw_cfg.ch[ch] = nw_clamp_u8(v, 0, 100);
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_ui_refresh();
    if (code == LV_EVENT_RELEASED) nw_flush();
}

static void nw_tone_slider_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    nw_cfg.tone = nw_clamp_u8(lv_slider_get_value(nw_tone_sl), 0, 100);
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_ui_refresh();
    if (code == LV_EVENT_RELEASED) nw_flush();
}

static void nw_master_slider_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    nw_cfg.master = nw_clamp_u8(lv_slider_get_value(nw_master_sl), 0, 100);
    nw_dsp_apply_cfg(&nw_dsp, &nw_cfg);
    nw_dirty = true;
    nw_ui_refresh();
    if (code == LV_EVENT_RELEASED) nw_flush();
}

static lv_obj_t *nw_slider_row(lv_obj_t *card, const char *name, uint32_t dot_color, bool has_dot,
                               int val, lv_event_cb_t hdr_cb, lv_event_cb_t sl_cb, void *ud,
                               lv_obj_t **out_sl, lv_obj_t **out_val)
{
    lv_obj_t *r = box(card);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(r, SL_INSET, 0);
    lv_obj_set_style_pad_top(r, 10, 0);
    lv_obj_set_style_pad_bottom(r, 12, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(r, 10, 0);

    lv_obj_t *hdr = box(r);
    lv_obj_set_size(hdr, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(hdr, LV_BASE_DIR_RTL, 0);

    lv_obj_t *lhs = box(hdr);
    lv_obj_set_size(lhs, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lhs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lhs, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(lhs, 10, 0);
    if (has_dot)
    {
        lv_obj_t *dot = box(lhs);
        lv_obj_set_size(dot, 12, 12);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(dot_color), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    }
    lv_obj_t *nm = text(lhs, name, &ss_semibold_21, C_TEXT);
    sl_label_deep(nm);
    if (hdr_cb) on_click(hdr, hdr_cb, ud);

    lv_obj_t *vl = text(hdr, "", &ss_semibold_18, C_DIM);
    *out_val = vl;

    lv_obj_t *sl_wrap = box(r);
    lv_obj_set_size(sl_wrap, lv_pct(100), SL_KNOB + 4);
    lv_obj_set_style_pad_hor(sl_wrap, SL_KNOB / 2 - 2, 0);
    lv_obj_add_flag(sl_wrap, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_t *sl = lv_slider_create(sl_wrap);
    lv_obj_set_size(sl, lv_pct(100), SL_TRACK_H);
    lv_obj_align(sl, LV_ALIGN_CENTER, 0, 0);
    lv_slider_set_range(sl, 0, 100);
    style_slider(sl);
    if (has_dot)
        lv_obj_set_style_bg_color(sl, lv_color_hex(dot_color), LV_PART_INDICATOR);
    lv_slider_set_value(sl, val, LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, sl_cb, LV_EVENT_VALUE_CHANGED, ud);
    lv_obj_add_event_cb(sl, sl_cb, LV_EVENT_RELEASED, ud);
    *out_sl = sl;

    set_sep(card, r, SL_INSET);
    return r;
}

static void nw_page_deleted(lv_event_t *e)
{
    if (lv_event_get_target(e) != nw_page_obj) return;
    nw_page_obj = nw_status_dot = nw_status_lbl = NULL;
    nw_go_btn = nw_go_lbl = nw_timer_btn = nw_timer_lbl = nw_reset_btn = nw_timer_menu = NULL;
    nw_tone_sl = nw_tone_val = nw_master_sl = nw_master_val = NULL;
    for (int i = 0; i < NW_PRESET_N; i++) nw_preset_btns[i] = NULL;
    for (int i = 0; i < NW_CH_N; i++) nw_ch_sl[i] = nw_ch_val[i] = NULL;
    nw_flush();
}

static void nw_page(void)
{
    nw_load();
    if (page_bring_back(nw_page_obj)) { nw_ui_refresh(); return; }

    lv_obj_t *p, *body = page_new("Noise Wall", &p);
    nw_page_obj = p;
    lv_obj_add_event_cb(p, nw_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_pad_top(body, 6, 0);
    lv_obj_set_style_pad_bottom(body, 40, 0);
    int iw = W - 2 * SL_GUTTER;

    /* Transport card: live status + Start/Stop + Sleep Timer */
    lv_obj_t *hero = box(body);
    lv_obj_set_size(hero, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(hero, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(hero, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(hero, LV_OPA_COVER, 0);
    hairline(hero);
    lv_obj_set_style_pad_all(hero, 14, 0);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hero, 12, 0);

    lv_obj_t *srow = box(hero);
    lv_obj_set_size(srow, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(srow, 10, 0);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(srow, LV_BASE_DIR_RTL, 0);

    nw_status_dot = box(srow);
    lv_obj_set_size(nw_status_dot, 10, 10);
    lv_obj_set_style_radius(nw_status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(nw_status_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(nw_status_dot, lv_color_hex(C_DIM), 0);

    nw_status_lbl = text(srow, "", &ss_semibold_18, C_SUB);
    lv_obj_set_flex_grow(nw_status_lbl, 1);
    lv_label_set_long_mode(nw_status_lbl, LV_LABEL_LONG_DOT);

    lv_obj_t *brow = box(hero);
    lv_obj_set_size(brow, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(brow, 10, 0);
    int inner_w = iw - 28;
    int go_w = (inner_w - 10) * 53 / 100;
    int tm_w = inner_w - 10 - go_w;
    nw_go_btn = mn_pill(brow, "", go_w, 54, true, nw_go_cb, NULL);
    nw_go_lbl = lv_obj_get_child(nw_go_btn, 0);
    nw_timer_btn = mn_pill(brow, "", tm_w, 54, false, nw_timer_cb, NULL);
    nw_timer_lbl = lv_obj_get_child(nw_timer_btn, 0);
    lv_obj_set_style_text_font(nw_timer_lbl, &ss_semibold_18, 0);

    /* Quick mix presets */
    lv_obj_t *prow = box(body);
    lv_obj_set_size(prow, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_margin_top(prow, 12, 0);
    lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(prow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(prow, 8, 0);
    int pw = (iw - (NW_PRESET_N - 1) * 8) / NW_PRESET_N;
    for (int i = 0; i < NW_PRESET_N; i++)
    {
        nw_preset_btns[i] = mn_pill(prow, nw_presets[i].name, pw, 44, false,
                                    nw_preset_cb, (void *)(intptr_t)i);
        lv_obj_set_style_text_font(lv_obj_get_child(nw_preset_btns[i], 0), &ss_semibold_18, 0);
    }

    /* Seven real-time colored noise channels, with Reset-to-0 pill in header */
    lv_obj_t *ch_hdr = box(body);
    lv_obj_set_size(ch_hdr, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(ch_hdr, SL_GUTTER, 0);
    lv_obj_set_style_pad_bottom(ch_hdr, SL_SP_S, 0);
    lv_obj_set_style_pad_left(ch_hdr, sl_zune() ? SL_SP_XS : SL_INSET + 1, 0);
    lv_obj_set_style_pad_right(ch_hdr, 2, 0);
    lv_obj_set_flex_flow(ch_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ch_hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(ch_hdr, LV_BASE_DIR_RTL, 0);

    char ch_up[64];
    const char *ch_s = set_caps(sl_tr("Noise channels"), ch_up, sizeof ch_up);
    lv_obj_t *ch_title = text(ch_hdr, ch_s, &ss_semibold_18, C_DIM);
    lv_obj_set_style_text_letter_space(ch_title, sl_has_arabic(ch_s) ? 0 : 1, 0);
    sl_label_deep(ch_title);

    nw_reset_btn = box(ch_hdr);
    lv_obj_set_size(nw_reset_btn, LV_SIZE_CONTENT, 36);
    lv_obj_set_style_pad_hor(nw_reset_btn, 14, 0);
    lv_obj_set_style_radius(nw_reset_btn, sl_zune() ? 0 : SL_R_FULL, 0);
    lv_obj_set_style_bg_color(nw_reset_btn, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_color(nw_reset_btn, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(nw_reset_btn, LV_OPA_COVER, 0);
    hairline(nw_reset_btn);
    press_motion(nw_reset_btn);
    lv_obj_center(text(nw_reset_btn, "Reset", &ss_semibold_18, C_TEXT));
    on_click(nw_reset_btn, nw_reset_cb, NULL);

    lv_obj_t *cg = set_group(body, NULL);
    lv_obj_set_style_margin_top(cg, 0, 0);
    for (int i = 0; i < NW_CH_N; i++)
        nw_slider_row(cg, nw_ch_names[i], nw_ch_color(i), true, nw_cfg.ch[i],
                      nw_ch_toggle_cb, nw_ch_slider_cb, (void *)(intptr_t)i,
                      &nw_ch_sl[i], &nw_ch_val[i]);

    /* Sound shaping: low-pass tone filter & mixer output level */
    lv_obj_t *sg = set_group(body, "Shaping");
    nw_slider_row(sg, "Tone", C_ACCENT, false, nw_cfg.tone,
                  NULL, nw_tone_slider_cb, NULL, &nw_tone_sl, &nw_tone_val);
    nw_slider_row(sg, "Output level", C_ACCENT, false, nw_cfg.master,
                  NULL, nw_master_slider_cb, NULL, &nw_master_sl, &nw_master_val);

    opt_note(body, "Generated live with no loops. Plays in the background and with the screen off.");

    nw_ui_refresh();
    page_push(p);
    mini_update();
}
