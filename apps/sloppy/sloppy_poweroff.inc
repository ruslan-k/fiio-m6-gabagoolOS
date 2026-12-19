/*
 *  Power menu: hold the power button and the screen frosts over, whatever is
 *  on it (the lock screen too), with liquid-glass Power off, Reboot, and
 *  Cancel buttons on top. Cancel, a short press of the power button, or half
 *  a minute untouched puts things back.
 *
 *  Holding the button on for SL_POWER_FORCE_MS still turns the player off
 *  without any of this, for a touch screen that has stopped answering.
 */

#define PO_IDLE_MS  30000
#define PO_M        16                   /* the panes' shadows, round them */
#define PO_CANCEL   78
#define PO_CX       ((W - PO_CANCEL) / 2)
#define PO_CY       (H - 150 - PO_CANCEL)
#define PO_ACT      96
#define PO_AY       286
#define PO_APX      (W / 2 - 96 - PO_ACT / 2)
#define PO_ARX      (W / 2 + 96 - PO_ACT / 2)

static struct
{
    lv_obj_t *root, *dim, *cancel, *cancel_label;
    lv_obj_t *power_btn, *power_label, *reboot_btn, *reboot_label;
    lv_obj_t *sharp, *frost;             /* the screen as it was, and frosted */
    lv_timer_t *timer;
    int dim0, fade;
    bool predim;                         /* the dim at rest is in the frost itself */
    uint8_t *cancel_buf, *power_buf, *reboot_buf;
    uint32_t touched_at;
    bool going, off;                     /* off: action chosen; it is turning off or rebooting */
} po;

static bool po_is_open(void) { return po.root != NULL; }

static void po_close_now(void)
{
    if (!po.root) return;
    if (po.timer) lv_timer_delete(po.timer);
    bool off = po.off || po_power_off || po_reboot;
    lv_anim_delete(po.root, NULL);
    lv_obj_delete(po.root);
    free(po.cancel_buf); free(po.power_buf); free(po.reboot_buf);
    memset(&po, 0, sizeof po);
    qp_glass_at = 0;                     /* Control Center takes its own next time */
    if (!off) nbanner_resume();          /* what came while it was up */
}

static void po_set_fade(void *o, int32_t v)
{
    (void)o;
    po.fade = v;
    if (po.frost) lv_obj_set_style_image_opa(po.frost, (lv_opa_t)v, 0);
    if (!po.predim && po.dim)
        lv_obj_set_style_bg_opa(po.dim, (lv_opa_t)(po.dim0 * v / 255), 0);
    if (po.cancel) lv_obj_set_style_opa(po.cancel, (lv_opa_t)v, 0);
    if (po.cancel_label) lv_obj_set_style_opa(po.cancel_label, (lv_opa_t)v, 0);
    if (po.power_btn) lv_obj_set_style_opa(po.power_btn, (lv_opa_t)v, 0);
    if (po.power_label) lv_obj_set_style_opa(po.power_label, (lv_opa_t)v, 0);
    if (po.reboot_btn) lv_obj_set_style_opa(po.reboot_btn, (lv_opa_t)v, 0);
    if (po.reboot_label) lv_obj_set_style_opa(po.reboot_label, (lv_opa_t)v, 0);
}

static void po_gone_async(void *u) { (void)u; po_close_now(); }
static void po_gone(lv_anim_t *a) { (void)a; lv_async_call(po_gone_async, NULL); }

static void po_close(void)
{
    if (!po.root || po.going || po.off) return;
    po.going = true;
    if (po.sharp) lv_obj_add_flag(po.sharp, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, po.root);
    lv_anim_set_exec_cb(&a, po_set_fade);
    lv_anim_set_values(&a, po.fade, 0);
    lv_anim_set_duration(&a, SL_T_PAGE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&a, po_gone);
    lv_anim_start(&a);
}

/* Triggered from the main loop (sl_power_tick), not from inside an LVGL
 * event/timer, so the goodbye screen can animate cleanly. */
static void po_off_async(void *u) { (void)u; po_power_off = true; }
static void po_reboot_async(void *u) { (void)u; po_reboot = true; }

static void po_power_btn_cb(lv_event_t *e)
{
    (void)e;
    if (po.off || po.going) return;
    po.off = true;
    sfx_play(SFX_UI_LOCK);
    lv_async_call(po_off_async, NULL);
}

static void po_reboot_btn_cb(lv_event_t *e)
{
    (void)e;
    if (po.off || po.going) return;
    po.off = true;
    sfx_play(SFX_UI_LOCK);
    lv_async_call(po_reboot_async, NULL);
}

static void po_cancel_cb(lv_event_t *e)
{
    (void)e;
    if (po.off || po.going) return;
    sfx_play(SFX_UI_BACK);
    po_close();
}
static void po_tick(lv_timer_t *t)
{
    (void)t;
    if (sl_power.mode == SL_POWER_DARK || lv_tick_elaps(po.touched_at) > PO_IDLE_MS) po_close();
}

static void po_cover_cb(lv_event_t *e)
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res != LV_COVER_RES_MASKED && lv_obj_get_style_image_opa(lv_event_get_current_target(e), 0) >= LV_OPA_MAX)
        info->res = LV_COVER_RES_COVER;
}

static lv_obj_t *po_round_glass_btn(const struct sl_lens_src *back, int bx, int by, int sz,
                                    uint8_t **buf_out, const char *sym, const lv_font_t *font,
                                    uint32_t sym_hex, lv_event_cb_t cb)
{
    lv_obj_t *btn;
    int msz = sz + 2 * PO_M;
    if (qp_glass_ok && (*buf_out = malloc((size_t)msz * msz * 3)) != NULL)
    {
        btn = box(po.root);
        lv_obj_set_size(btn, sz, sz);
        lv_obj_set_style_radius(btn, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
        sl_overflow(btn, PO_M);
        struct sl_lens_look k = sl_lens_pane;
        k.lift = -0.24f;
        lv_obj_set_pos(sl_lens_canvas(btn, back, bx, by, sz, sz, PO_M,
                                      sz / 2.0f, &k, *buf_out, true), -PO_M, -PO_M);
    }
    else btn = sl_glass_pane(po.root, sz, sz, 46);
    lv_obj_set_pos(btn, bx, by);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_opa(btn, 90, LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(btn, 236, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(btn, sz / 2, 0);
    lv_obj_set_style_transform_pivot_y(btn, sz / 2, 0);
    press_motion(btn);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(btn);
    lv_label_set_text(ic, sym);
    lv_obj_set_style_text_font(ic, font, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(sym_hex), 0);
    lv_obj_center(ic);
    return btn;
}

/* Hold the power button: offer Power off, Reboot, or Cancel. */
static void po_offer(void)
{
    if (po.root) return;
    sl_log("power: menu opened");
    cf_close();                          /* the sheet is portrait: Cover Flow and Spectrum close */
    qp_glass_capture();                  /* what is on screen now, frosted */
    if (qp_glass_ok) qp_glass_grow(H);
    sfx_play(SFX_UI_PANEL_OPEN);
    po.root = box(lv_layer_sys());
    lv_obj_set_size(po.root, W, H);
    lv_obj_add_flag(po.root, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it takes a touch */
    lv_obj_remove_flag(po.root, LV_OBJ_FLAG_EVENT_BUBBLE);
    if (qp_glass_ok)
    {
        lv_image_set_src(po.sharp = lv_image_create(po.root), &qp_sharp_img);
        lv_image_set_src(po.frost = lv_image_create(po.root), &qp_glass_img);
        lv_obj_add_event_cb(po.sharp, po_cover_cb, LV_EVENT_COVER_CHECK, NULL);
        lv_obj_add_event_cb(po.frost, po_cover_cb, LV_EVENT_COVER_CHECK, NULL);
    }
    po.dim0 = qp_glass_ok ? 96 : 210;
    po.predim = qp_glass_ok;
    if (!po.predim)
    {
        po.dim = box(po.root);
        lv_obj_set_size(po.dim, W, H);
        lv_obj_set_style_bg_color(po.dim, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(po.dim, (lv_opa_t)po.dim0, 0);
    }

    struct sl_lens_src back = { qp_glass_px, W, W, H, 0, 0, 256 - 96 * 256 / 255, NULL, 0 };

    /* Power off and Reboot buttons centered in the upper-middle */
    po.power_btn = po_round_glass_btn(&back, PO_APX, PO_AY, PO_ACT, &po.power_buf,
                                      LV_SYMBOL_POWER, &sl_sym_32, 0xff3b30, po_power_btn_cb);
    po.power_label = text(po.root, "Power off", &ss_regular_18, 0xf2f2f2);
    lv_obj_set_style_text_color(po.power_label, lv_color_white(), 0);
    lv_obj_align_to(po.power_label, po.power_btn, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);

    po.reboot_btn = po_round_glass_btn(&back, PO_ARX, PO_AY, PO_ACT, &po.reboot_buf,
                                       LV_SYMBOL_REFRESH, &sl_sym_28, 0x34c759, po_reboot_btn_cb);
    po.reboot_label = text(po.root, "Reboot", &ss_regular_18, 0xf2f2f2);
    lv_obj_set_style_text_color(po.reboot_label, lv_color_white(), 0);
    lv_obj_align_to(po.reboot_label, po.reboot_btn, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);

    /* Cancel button at the bottom */
    po.cancel = po_round_glass_btn(&back, PO_CX, PO_CY, PO_CANCEL, &po.cancel_buf,
                                   LV_SYMBOL_CLOSE, &sl_sym_28, 0xffffff, po_cancel_cb);
    po.cancel_label = text(po.root, "Cancel", &ss_regular_18, 0xf2f2f2);
    lv_obj_set_style_text_color(po.cancel_label, lv_color_white(), 0);
    lv_obj_align_to(po.cancel_label, po.cancel, LV_ALIGN_OUT_BOTTOM_MID, 0, 10);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, po.root);
    lv_anim_set_exec_cb(&a, po_set_fade);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_duration(&a, SL_T_PAGE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    po.touched_at = lv_tick_get();
    sl_power.activity_at = sl_ms();
    po.timer = lv_timer_create(po_tick, 500, NULL);
    if (po.predim)
    {
        /* The resting dim put into the frost once (LVGL's own mix), after the glass above was made
         * from the plain frost. Control Center takes its own glass next time (po_close_now). */
        for (int i = 0; i < W * H; i++) qp_glass_px[i] = lv_color_16_16_mix(0, qp_glass_px[i], (uint8_t)po.dim0);
        lv_image_cache_drop(&qp_glass_img);
    }
}
