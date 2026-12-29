/* The page an add-on's app runs on. sloppy_script.c runs it on a thread of its own; this page gives it touches,
 * paints what it last drew and answers what it asks. Its name stays over it and Back always leaves it.
 * Included from sloppy_addons.inc, only where apps are on (SL_APPS). */
#define XA_TRIES 2                       /* badly ended as often in a row: off, until turned on again */
#define XA_TOP (SB_H + SL_HDR_H)
static struct {
    lv_obj_t *page, *area, *note;
    lv_timer_t *timer;
    char id[41], name[64];
    unsigned may;
    bool want;                           /* to be started, once the last one has gone */
    bool ours;                           /* one runs, or its end is still to be collected */
    int vol;                             /* the level when it was opened: it can't go over it */
    uint32_t told;                       /* its last notice */
    const struct sl_script_view *view;
} xa;

static void xa_words(const char *what, const char *how, const char *button, lv_event_cb_t cb)
{
    if (xa.note) lv_obj_delete(xa.note);
    xa.note = NULL;
    xa.view = NULL;
    if (!what) return;
    xa.note = sl_empty(xa.area, IC_ADDONS, 96, what, how, 80);
    if (button) sl_empty_action(xa.note, button, cb, NULL);
}
static void xa_open_cb(lv_event_t *e) { (void)e; xa_words(NULL, NULL, NULL, NULL); xa.want = true; }
static void xa_on_cb(lv_event_t *e) { sl_addon_tries(xa.id, 0); xa_open_cb(e); }
static void xa_start(void)
{
    char file[MAX_PATH], keep[MAX_PATH];
    xa.want = false;
    bool kept = sl_addon_data(xa.id, keep, sizeof keep);
    int n = sl_addon_tries(xa.id, -1);
    if (n >= XA_TRIES) { xa_words("This app is off", "It stopped twice in a row. Remove it, or give it another try.", "Turn it on", xa_on_cb); return; }
    sl_addon_tries(xa.id, n + 1);       /* counted before it starts: one that takes the player down with it counts too */
    if (kept && sl_addon_file(xa.id, "main.lua", file, sizeof file) && sl_script_start(file, keep, xa.may, W, H - XA_TOP)) { xa.ours = true; return; }
    sl_addon_tries(xa.id, n);
    xa_words("This app can't be opened", "", NULL, NULL);
}
static void xa_answer(struct sl_script_ask *q)
{
    char b[260];
    struct mp3entry *id3 = something_playing() ? audio_current_track() : NULL;
    q->ok = true;
    switch (q->what)
    {
        case SL_ASK_NOW:
            if (!id3) { q->ok = false; break; }
            strlcpy(q->title, track_title(id3, b, sizeof b), sizeof q->title);
            strlcpy(q->artist, track_artist(id3), sizeof q->artist);
            strlcpy(q->album, track_album(id3), sizeof q->album);
            q->playing = is_playing();
            q->elapsed = (int)(id3->elapsed / 1000);
            q->length = (int)(id3->length / 1000);
            q->volume = volume_pct();
            break;
        case SL_ASK_PLAY: if (!is_playing()) toggle_play(); break;
        case SL_ASK_PAUSE: if (is_playing()) toggle_play(); break;
        case SL_ASK_NEXT: if (id3) sl_next(); else q->ok = false; break;
        case SL_ASK_PREV: if (id3) sl_prev(); else q->ok = false; break;
        case SL_ASK_VOLUME:              /* down, and back up: never louder than the person had it */
        {
            int now = volume_pct();
            if (now > xa.vol) xa.vol = now;
            if (sl_line_out_held()) { q->ok = false; break; }
            global_status.volume = volume_from_pct(MIN(q->arg, xa.vol));
            setvol();
            statusbar_update();
            break;
        }
        case SL_ASK_SONGS: q->number = lib_state == SL_LIB_READY ? sl_lib.n_tracks : 0; break;
        case SL_ASK_SONG:
        {
            int t = q->arg - 1;
            if (lib_state != SL_LIB_READY || t < 0 || t >= sl_lib.n_tracks) { q->ok = false; break; }
            const struct sl_track *s = &sl_lib.tracks[t];
            const struct sl_album *a = s->album >= 0 && s->album < sl_lib.n_albums ? &sl_lib.albums[s->album] : NULL;
            const char *who = s->artist ? s->artist : a ? a->artist : NULL;
            strlcpy(q->title, s->title ? s->title : "", sizeof q->title);
            strlcpy(q->artist, who ? who : "", sizeof q->artist);
            strlcpy(q->album, a && a->title ? a->title : "", sizeof q->album);
            q->length = (int)(s->len / 1000);
            break;
        }
        case SL_ASK_NOTIFY:              /* under its own name, and not one after another */
            if (xa.told && lv_tick_elaps(xa.told) < 10000) { q->ok = false; break; }
            xa.told = lv_tick_get() | 1;
            snprintf(b, sizeof b, "%s: %.150s", xa.name, q->text);
            notify_ex(NS_SYSTEM, NOTE_INFO, NOTE_PRIVATE, NA_NONE, "addon", b);
            break;
        default: q->ok = false;
    }
}
static bool xa_on_top(void) { return xa.page && npages && pages[npages - 1] == xa.page && sl_power.mode < SL_POWER_LOCKED; }
static void xa_draw(lv_event_t *e)
{
    const lv_font_t *const fonts[] = { &ss_regular_16, &ss_regular_21, &ss_semibold_30, &ss_bold_56 };
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o, a;
    if (!xa.view) return;
    lv_obj_get_coords(xa.area, &o);
    lv_draw_rect_dsc_t r;
    lv_draw_line_dsc_t l;
    lv_draw_label_dsc_t t;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(xa.view->back);
    r.bg_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &r, &o);
    for (int i = 0; i < xa.view->n; i++)
    {
        const struct sl_script_cmd *c = &xa.view->cmd[i];
        lv_color_t color = lv_color_hex(c->color);
        int x = o.x1 + c->x, y = o.y1 + c->y;
        switch (c->op)
        {
            case SL_DRAW_RECT: case SL_DRAW_FRAME: case SL_DRAW_CIRCLE:
                lv_draw_rect_dsc_init(&r);
                r.radius = c->op == SL_DRAW_CIRCLE ? LV_RADIUS_CIRCLE : c->r;
                r.bg_color = r.border_color = color;
                r.bg_opa = c->op == SL_DRAW_FRAME ? LV_OPA_TRANSP : LV_OPA_COVER;
                r.border_opa = LV_OPA_COVER;
                r.border_width = c->op == SL_DRAW_FRAME ? 2 : 0;
                if (c->op == SL_DRAW_CIRCLE) lv_area_set(&a, x - c->w, y - c->w, x + c->w - 1, y + c->w - 1);
                else lv_area_set(&a, x, y, x + c->w - 1, y + c->h - 1);
                lv_draw_rect(layer, &r, &a);
                break;
            case SL_DRAW_LINE:
                lv_draw_line_dsc_init(&l);
                l.color = color;
                l.width = c->r;
                l.round_start = l.round_end = 1;
                l.p1.x = x; l.p1.y = y;
                l.p2.x = o.x1 + c->w; l.p2.y = o.y1 + c->h;
                lv_draw_line(layer, &l);
                break;
            default:
            {
                lv_point_t s;
                lv_draw_label_dsc_init(&t);
                t.font = fonts[c->size & 3];
                t.color = color;
                t.text = xa.view->text + c->text;
                lv_text_get_size(&s, t.text, t.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                x -= c->align == 1 ? s.x / 2 : c->align == 2 ? s.x : 0;
                lv_area_set(&a, x, y, x + s.x, y + s.y - 1);
                lv_draw_label(layer, &t, &a);
            }
        }
    }
}
static void xa_tick(lv_timer_t *timer)
{
    char why[200];
    int s = sl_script_state(why, sizeof why);
    if (s == SL_SCRIPT_RUNNING && xa.ours)
    {
        struct sl_script_ask q;
        if (!xa.page) return;            /* told to end: soon */
        if (sl_script_asked(&q)) { xa_answer(&q); sl_script_answer(&q); }
        if (!xa_on_top()) return;        /* an app nobody looks at rests */
        const struct sl_script_view *v = sl_script_look();
        if (v) { xa.view = v; lv_obj_invalidate(xa.area); }
        return;
    }
    if (xa.ours)
    {
        xa.view = NULL;                  /* its memory goes with it */
        if (!sl_script_collect()) return;
        xa.ours = false;
        if (s == SL_SCRIPT_DONE) sl_addon_tries(xa.id, 0);
        else sl_log("add-ons: app %s stopped: %s", xa.id, why);
        if (xa.page && !xa.want)
        {
            if (s == SL_SCRIPT_DONE) { if (xa_on_top()) page_pop(); else xa_words("This app has ended", "", "Open it again", xa_open_cb); }
            else xa_words("This app stopped", why, sl_addon_tries(xa.id, -1) < XA_TRIES ? "Open it again" : NULL, xa_open_cb);
            if (xa.page) lv_obj_invalidate(xa.area);
        }
    }
    if (xa.page) { if (xa.want) xa_start(); return; }
    lv_timer_delete(timer);
    xa.timer = NULL;
}
/* now, not soon: USB mode takes the card, or the player goes off. Under a second */
static void xa_hold(void)
{
    if (!xa.ours) return;
    sl_script_stop();
    xa.view = NULL;
    for (int i = 0; i < 600 && !sl_script_collect(); i++) usleep(5000);
    if (sl_script_state(NULL, 0) != SL_SCRIPT_OFF) return;
    xa.ours = false;
    sl_addon_tries(xa.id, 0);
    xa.want = xa.page != NULL;           /* and from its start again after */
}
static void xa_touch_cb(lv_event_t *e)
{
    static int lx, ly;
    lv_event_code_t code = lv_event_get_code(e);
    lv_area_t o;
    lv_point_t p;
    if (!xa.ours || !xa.area) return;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(xa.area, &o);
    int x = p.x - o.x1, y = p.y - o.y1;
    if (code == LV_EVENT_PRESSING && x == lx && y == ly) return;
    lx = x; ly = y;
    sl_script_touch(code == LV_EVENT_PRESSED ? SL_TOUCH_DOWN : code == LV_EVENT_PRESSING ? SL_TOUCH_MOVE : SL_TOUCH_UP, x, y);
}
/* the play and next buttons, for an app that has a key(). The volume's stay the player's */
static bool xa_key(int b, bool rel)
{
    if (!xa_on_top() || !xa.ours || !sl_script_keys() || (b != BUTTON_LEFT && b != BUTTON_RIGHT)) return false;
    if (!rel) sl_script_key(b == BUTTON_LEFT ? "play" : "next");
    return true;
}
static void xa_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != xa.page) return;
    xa.page = xa.area = xa.note = NULL;
    xa.view = NULL;
    xa.want = false;
    if (xa.ours) sl_script_stop();       /* the timer collects it */
}
static void xa_page(const struct sl_addon *app)
{
    lv_obj_t *p, *body = page_new(app->name, &p);
    xa_hold();                           /* the last one, if it is still ending */
    lv_obj_add_flag(body, LV_OBJ_FLAG_HIDDEN);
    xa.page = p;
    lv_obj_add_event_cb(p, xa_deleted, LV_EVENT_DELETE, NULL);
    xa.area = box(p);
    lv_obj_set_size(xa.area, W, H - XA_TOP);
    lv_obj_set_pos(xa.area, 0, XA_TOP);
    lv_obj_add_flag(xa.area, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1 | LV_OBJ_FLAG_PRESS_LOCK);   /* a swipe is the app's */
    lv_obj_add_event_cb(xa.area, xa_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(xa.area, xa_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(xa.area, xa_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(xa.area, xa_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(xa.area, xa_touch_cb, LV_EVENT_PRESS_LOST, NULL);
    xa.note = NULL;
    strlcpy(xa.id, app->id, sizeof xa.id);
    strlcpy(xa.name, app->name, sizeof xa.name);
    xa.may = app->may;
    xa.vol = volume_pct();
    xa.told = 0;
    xa.want = true;
    if (!xa.timer) xa.timer = lv_timer_create(xa_tick, 16, NULL);
    page_push(p);
}
