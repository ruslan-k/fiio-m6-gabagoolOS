/* Add-ons: packs of themes, wallpapers and start pictures, from our store, other sources or the card.
 * sloppy_addon.c does the work on its thread; the pages here watch it. Nothing goes online until a list
 * is opened. Included from sloppy.c after the updater. */
#include "sloppy_addon.h"

#define AO_SRC_FILE ROCKBOX_DIR "/gabagool/addon-sources.txt"
#define AO_SRC_MAX 8
#define AO_PREVIEW ROCKBOX_DIR "/gabagool/addon-preview.rgb565"
enum { AO_STORE, AO_CARD, AO_HAVE };     /* where the add-on on the page is: a list, a file on the card, installed */
enum { AO_KIND_NONE = -1 };
static const struct { const char *name; const char *sym; uint32_t tint; } ao_kinds[SL_ADDON_KINDS] = {
    { "Themes", LV_SYMBOL_COPY, 0x9b5de5 }, { "Wallpapers", LV_SYMBOL_IMAGE, 0xd93fa0 }, { "Start pictures", LV_SYMBOL_PLAY, 0x2d7ff0 },
#if SL_APPS
    { "Apps", LV_SYMBOL_KEYBOARD, 0x3aa856 },
#endif
};
static struct {
    lv_obj_t *main, *main_box, *list, *list_box, *one, *one_box, *have, *have_box, *src, *src_box;
    lv_obj_t *url_ta, *bar, *line, *img;
    lv_timer_t *timer;
    unsigned seq;
    struct sl_addon_status st;
    /* the list on its page: whose, and which kind (-1: all) */
    char url[220];
    int kind;
    bool want, failed;                   /* asked for and not begun yet: another job runs */
    int why;
    /* the add-on on its page */
    struct sl_addon a;
    int from, k, pic, pics;
    char file[MAX_PATH];
    bool pic_want, pic_got;              /* its preview to be asked for from the store; here */
    bool pic_due, pic_fit;               /* a picture to begin; the worker on one (maybe the last page's) */
    uint16_t *px;
    lv_image_dsc_t dsc;
    char src_url[AO_SRC_MAX][201];
    int nsrc;
} ao = { .kind = AO_KIND_NONE };

static void ao_page_one(void);
static void ao_fill_one(void);
static void ao_fill_list(void);
static void ao_fill_main(void);
static void ao_fill_have(void);
static void ao_fill_src(void);

/* a path of sloppy_addon.c's as the rest of the player opens it */
static const char *ao_rb(const char *path)
{
    const char *r = sl_net_card_root();
    size_t n = r ? strlen(r) : 0;
    return n && !strncmp(path, r, n) ? path + n : path;
}
static const char *ao_why(int why)
{
    switch (why)
    {
        case SL_ADDON_E_KIND:    return "This add-on needs a newer GabagoolOS";
        case SL_ADDON_E_FILES:   return "This add-on holds files it may not have, so it wasn't installed";
        case SL_ADDON_E_DAMAGED: return "The add-on is damaged. Nothing changed.";
        case SL_ADDON_E_SPACE:   return "Not enough space on the card";
        case SL_ADDON_E_CARD:    return "Couldn't write to the card";
        case SL_ADDON_E_MANY:    return "64 add-ons is the most. Remove one first.";
        case SL_ADDON_E_STOPPED: return "Stopped. Nothing changed.";
        case SL_ADDON_E_NET:     return wf_online() ? "Couldn't reach this source" : "Join a Wi-Fi network first";
        case SL_ADDON_E_TLS:     return "This player can't check who a server is, so nothing is downloaded";
        case SL_ADDON_E_LIST:    return "There is no list of add-ons at this address";
        case SL_ADDON_E_SIGN:    return "This list isn't signed by GabagoolOS, so it wasn't opened";
        case SL_ADDON_E_LATER:   return "The GabagoolOS store isn't open yet";
        default:                 return "This file isn't an add-on";
    }
}
/* a size: a theme is a few KB, which "0.0 MB" would not say */
static void ao_size(char *b, size_t n, uint32_t v)
{
    if (v < 100 * 1024) snprintf(b, n, "%u KB", (unsigned)((v + 1023) / 1024));
    else up_mb(b, n, v);
}
static bool ao_ours(void) { return sl_store_holds(NULL); }     /* where the list is from, not which page asked */
static lv_obj_t *ao_box(lv_obj_t *body)
{
    lv_obj_t *b = box(body);
    lv_obj_set_size(b, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(b, SL_SP_S, 0);
    return b;
}
/* a source's name on the screen: its host */
static void ao_host(const char *url, char *b, size_t n)
{
    const char *h = strncmp(url, "https://", 8) ? url : url + 8;
    snprintf(b, n, "%.*s", (int)strcspn(h, "/"), h);
}

/* other sources: an address a line */
static void ao_src_load(void)
{
    char b[AO_SRC_MAX * 210];
    int fd = open(AO_SRC_FILE, O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    ao.nsrc = 0;
    b[n > 0 ? n : 0] = '\0';
    for (char *l = b, *next; l && *l && ao.nsrc < AO_SRC_MAX; l = next)
    {
        next = strchr(l, '\n');
        if (next) *next++ = '\0';
        l[strcspn(l, "\r \t")] = '\0';
        if (sl_store_url_ok(l)) strlcpy(ao.src_url[ao.nsrc++], l, sizeof ao.src_url[0]);
    }
}
static bool ao_src_save(void)
{
    char b[AO_SRC_MAX * 210];
    int n = 0;
    for (int i = 0; i < ao.nsrc; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%s\n", ao.src_url[i]);
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(AO_SRC_FILE ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    bool ok = fd >= 0 && write(fd, b, (size_t)n) == n && fsync(fd) == 0;
    if (fd >= 0 && close(fd) < 0) ok = false;
    if (ok) ok = rename(AO_SRC_FILE ".tmp", AO_SRC_FILE) == 0;
    if (!ok) remove(AO_SRC_FILE ".tmp");
    return ok;
}

#if SL_APPS
#include "sloppy_addonapp.inc"
#endif

/* the picture on an add-on's page: fitted to the screen's size by the wallpaper worker */
static void ao_pic_free(void)
{
    if (ao.img) { lv_image_set_src(ao.img, NULL); lv_obj_add_flag(ao.img, LV_OBJ_FLAG_HIDDEN); }
    lv_image_cache_drop(&ao.dsc);
    free(ao.px);
    ao.px = NULL;
}
static bool ao_pic_path(char *path, size_t n)
{
    if (ao.from == AO_STORE) { sl_store_picture_path(path, n); return ao.pic_got; }
    return ao.from == AO_HAVE && sl_addon_picture(ao.a.id, ao.pic, path, n);
}
static void ao_pic_ready(void)
{
    int w, h;
    ao_pic_free();
    if (!ao.img || !(ao.px = bootlogo_read(AO_PREVIEW, &w, &h))) return;
    bootlogo_dsc_set(&ao.dsc, ao.px, w, h);
    lv_image_set_src(ao.img, &ao.dsc);
    lv_image_set_scale(ao.img, bootlogo_zoom(w, h) * BLP_W / W);
    lv_obj_center(ao.img);
    lv_obj_remove_flag(ao.img, LV_OBJ_FLAG_HIDDEN);
}
static void ao_pic_tick(void)
{
    char path[MAX_PATH];
    if (ao.pic_fit)
    {
        int r = sl_wall_poll();
        if (!r) return;
        ao.pic_fit = false;
        if (r > 0 && !ao.pic_due) ao_pic_ready();
    }
    if (!ao.pic_due || !ao.img || !sl_wall_idle()) return;   /* a wallpaper being made is its owner's to collect */
    ao.pic_due = false;
    if (!ao_pic_path(path, sizeof path)) return;
    const char *dot = strrchr(path, '.');
    mkdir(ROCKBOX_DIR "/gabagool");
    if (dot && !strcasecmp(dot, ".gif")) { if (bootlogo_gif_fit(ao_rb(path), AO_PREVIEW) > 0) ao_pic_ready(); return; }
    int rc = sl_bootlogo_start(ao_rb(path), AO_PREVIEW, W, H);
    ao.pic_fit = rc == SL_PIC_STARTED;
    ao.pic_due = rc == SL_PIC_BUSY;      /* another picture is being made: again next tick */
}

/* the thread's news, ten times a second while a page of ours is open */
static void ao_done(void)
{
    const struct sl_addon_status *s = &ao.st;
    switch (s->job)
    {
        case SL_ADDON_JOB_LIST:
            if (ao.want) break;          /* another address's, no longer asked for */
            ao.failed = s->why != SL_ADDON_OK;
            ao.why = s->why;
            ao_fill_list();
            break;
        case SL_ADDON_JOB_PICTURE:
            ao.pic_got = s->why == SL_ADDON_OK && !strcmp(s->id, ao.a.id);
            if (ao.pic_got) ao.pic_due = true;
            break;
        case SL_ADDON_JOB_GET: case SL_ADDON_JOB_INSTALL: case SL_ADDON_JOB_REMOVE:
            if (s->why) toast_warn(ao_why(s->why));
            else if (s->job == SL_ADDON_JOB_REMOVE || !ao.one || pages[npages - 1] != ao.one || strcmp(s->id, ao.a.id)) toast(s->job == SL_ADDON_JOB_REMOVE ? "Add-on removed" : "Add-on installed");
            sl_log("add-ons: job %d of %s: %d", s->job, s->id, s->why);
            th_addons_changed();
#if SL_APPS
            if (!s->why && s->job != SL_ADDON_JOB_REMOVE) sl_addon_tries(s->id, 0);   /* a new one starts with a clean slate */
#endif
            ao_fill_main();
            ao_fill_have();
            ao_fill_list();
            if (!s->why && s->job == SL_ADDON_JOB_REMOVE && ao.one && pages[npages - 1] == ao.one) { page_pop(); break; }
            if (!s->why && s->job != SL_ADDON_JOB_REMOVE && ao.one && !strcmp(s->id, ao.a.id))
            {   /* what is on the page is the installed one now */
                ao.from = AO_HAVE;
                ao.pic = 0;
            }
            ao_fill_one();
            break;
        case SL_ADDON_JOB_COPY:
        {
            char name[80];
            if (s->why) { toast_warn(ao_why(s->why)); break; }
            sl_addon_copied(name, sizeof name);
            bootlogo_page_on(name);
            break;
        }
        default: break;
    }
}
static void ao_begun(void)               /* a job has just started: its end is news, however soon */
{
    sl_addon_status(&ao.st);
    ao.st.busy = true;
    ao.seq = ao.st.seq - 1;
}
static bool ao_changing(void) { return ao.st.busy && (ao.st.job == SL_ADDON_JOB_INSTALL || ao.st.job == SL_ADDON_JOB_REMOVE); }
static void ao_ask_list(void)
{
    ao.want = !sl_store_open(ao.url);    /* another job runs: again next tick */
    if (!ao.want) ao_begun();
}
static void ao_tick(lv_timer_t *t)
{
    (void)t;
    ao_pic_tick();
    if (!ao.main)                        /* the pages went while the worker had a picture: only that was left */
    {
        if (ao_changing())               /* or an add-on was on its way in or out: the themes have it once it is */
        {
            sl_addon_status(&ao.st);
            if (ao.st.busy) return;
            ao_done();
        }
        if (!ao.pic_fit) { lv_timer_delete(ao.timer); ao.timer = NULL; remove(AO_PREVIEW); }
        return;
    }
    struct sl_addon_status s;
    sl_addon_status(&s);
    if (s.seq != ao.seq)
    {
        bool ended = ao.st.busy && !s.busy;
        ao.seq = s.seq;
        ao.st = s;
        if (ended) ao_done();
        else if (s.busy && ao.bar && s.total)
        {
            lv_bar_set_value(ao.bar, (int)((uint64_t)s.done * 1000 / s.total), LV_ANIM_OFF);
            char a[24], b[24], l[64];
            ao_size(a, sizeof a, s.done); ao_size(b, sizeof b, s.total);
            snprintf(l, sizeof l, sl_tr("%s of %s"), a, b);
            label_if_changed(ao.line, l);
        }
    }
    if (!s.busy && ao.want) ao_ask_list();
    else if (!s.busy && ao.pic_want)
    {
        ao.pic_want = false;
        if (sl_store_picture(ao.k)) ao_begun();
    }
}

/* an add-on's page */
static bool ao_install_now(void)
{
    bool ok = ao.from == AO_STORE ? sl_store_get(ao.k) : sl_addon_install(ao.file, false);
    if (ok) { ao_begun(); ao_fill_one(); }
    else toast("One add-on at a time. Try again in a moment.");
    return ok;
}
static void ao_sure_cb(lv_event_t *e)
{
    acts_close();
    if (lv_event_get_user_data(e)) ao_install_now();
}
static void ao_install_cb(lv_event_t *e)
{
    (void)e;
    if (ao.from == AO_STORE && ao_ours()) { ao_install_now(); return; }
    acts_begin();
    lyr_sheet_head("Install an add-on from somewhere else?", ao.a.kind == SL_ADDON_APP ? "GabagoolOS didn't check this one. An app runs in a space of its own and can do only what its page says, but install it only if you know who made it." :
        "GabagoolOS didn't check this one. It can only hold pictures and a theme, never a program, but install it only if you know who made it.");
    acts_row_cb(LV_SYMBOL_DOWNLOAD, "Install", ao_sure_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", ao_sure_cb, 0);
    acts_show();
}
static void ao_cancel_cb(lv_event_t *e) { (void)e; sl_addon_cancel(); }
static void ao_remove_go_cb(lv_event_t *e)
{
    acts_close();
    if (!lv_event_get_user_data(e)) return;
    if (sl_addon_remove(ao.a.id)) ao_begun();
    else toast("One add-on at a time. Try again in a moment.");
}
static void ao_remove_cb(lv_event_t *e)
{
    (void)e;
    acts_begin();
    lyr_sheet_head(ao.a.name, ao.a.kind == SL_ADDON_APP ? "What it saved stays on the card, in case you install it again." : "What you set from it stays: a wallpaper, a start picture, the look you have now.");
    acts_row_cb(LV_SYMBOL_TRASH, "Remove", ao_remove_go_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Keep it", ao_remove_go_cb, 0);
    acts_show();
}
static void ao_use_cb(lv_event_t *e)
{
    (void)e;
    static char path[MAX_PATH];
#if SL_APPS
    if (ao.a.kind == SL_ADDON_APP) { xa_page(&ao.a); return; }
#endif
    if (ao.a.kind == SL_ADDON_THEME) { if (!th_use_addon(ao.a.id)) toast_warn("This theme can't be read"); }
    else if (ao.a.kind == SL_ADDON_WALLS)
    {
        if (sl_addon_picture(ao.a.id, ao.pic, path, sizeof path)) wallpaper_set_offer(ao_rb(path));
    }
    else if (sl_addon_to_bootlogo(ao.a.id, ao.pic)) ao_begun();
    else toast("One add-on at a time. Try again in a moment.");
}
static void ao_step_cb(lv_event_t *e)
{
    int to = ao.pic + (int)(intptr_t)lv_event_get_user_data(e);
    if (to < 0 || to >= ao.pics) return;
    ao.pic = to;
    ao_fill_one();
}
static void ao_words(lv_obj_t *g, const char *s, const lv_font_t *f, uint32_t color) { up_label(g, s, f, color, true); }
/* what an app asks for, before it is installed and after */
static void ao_may(lv_obj_t *b)
{
    static const char *const may[] = { "See what is playing", "Play, pause, skip and change the volume", "Read the list of your songs", "Send you notifications" };
    if (ao.a.kind != SL_ADDON_APP) return;
    lv_obj_t *g = ao.a.may ? up_card(b, "What it can do") : NULL;
    for (int i = 0; i < 4; i++) if (ao.a.may >> i & 1) up_label(g, may[i], &ss_regular_18, C_TEXT, true);   /* never cut short */
    opt_note(b, ao.a.may ? "Nothing else: not your files, not the internet." : "It can't reach your music, your files or the internet.");
}
static void ao_fill_one(void)
{
    if (!ao.one_box) return;
    lv_obj_t *b = ao.one_box;
    ao_pic_free();
    ao.img = ao.bar = ao.line = NULL;
    lv_obj_clean(b);
    struct sl_addon have;
    bool installed = sl_addon_get(ao.a.id, &have);
    char l[200], mb[24], path[MAX_PATH];
    ao.pics = 0;
    if (ao.from == AO_HAVE) while (ao.pics < SL_ADDON_FILES && sl_addon_picture(ao.a.id, ao.pics, path, sizeof path)) ao.pics++;
    /* its picture; a theme is drawn as on the Themes page */
    int th = ao.from == AO_HAVE && ao.a.kind == SL_ADDON_THEME ? th_addon_preview(ao.a.id) : 0;
    if (th || ao.pics || (ao.from == AO_STORE && ao.a.pic))
    {
        lv_obj_t *stage = box(b);
        lv_obj_set_size(stage, lv_pct(100), th ? TH_PV_H + 16 : BLP_H + 16);
        lv_obj_t *f = blp_frame(stage, th ? 200 : BLP_W, th ? TH_PV_H : BLP_H);
        lv_obj_center(f);
        if (th) lv_obj_add_event_cb(f, th_preview_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)TH_ADD);
        else { ao.img = lv_image_create(f); lv_obj_add_flag(ao.img, LV_OBJ_FLAG_HIDDEN); }
        if (!th && ao.pics > 1)
            for (int k = 0; k < 2; k++)
                if (k ? ao.pic < ao.pics - 1 : ao.pic > 0)
                {
                    lv_obj_t *s = icon_btn(stage, k ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT, SL_TAP, ao_step_cb, (void *)(intptr_t)(k ? 1 : -1));
                    lv_obj_align(s, k ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);
                }
    }
    ao.pic_due = ao.img != NULL;
    lv_obj_t *g = up_card(b, NULL);
    ao_words(g, ao.a.name, &ss_semibold_23, C_TEXT);
    ao_size(mb, sizeof mb, ao.a.size);
    snprintf(l, sizeof l, "%s%s%s \xc2\xb7 %s", ao.a.author, ao.a.author[0] ? " \xc2\xb7 " : "", ao.a.version, mb);
    ao_words(g, l, &ss_regular_16, C_SUB);
    if (ao.pics > 1) { snprintf(l, sizeof l, sl_tr("Picture %d of %d"), ao.pic + 1, ao.pics); ao_words(g, l, &ss_regular_16, C_SUB); }
    bool here = ao.st.busy && !strcmp(ao.st.id, ao.a.id) && (ao.st.job == SL_ADDON_JOB_GET || ao.st.job == SL_ADDON_JOB_INSTALL);
    if (ao.st.busy && (ao.st.job == SL_ADDON_JOB_GET || ao.st.job == SL_ADDON_JOB_INSTALL) && (here || !ao.st.id[0]))
    {
        up_bar_make(g, 0);
        ao.bar = up_bar;
        up_bar = NULL;                   /* the updater's own */
        ao.line = up_label(g, "Installing\xe2\x80\xa6", &ss_regular_16, C_SUB, false);
        up_pill(g, "Cancel", false, ao_cancel_cb);
        return;
    }
    if (ao.from == AO_HAVE)
    {
        up_pill(g, ao.a.kind == SL_ADDON_APP ? "Open the app" : ao.a.kind == SL_ADDON_THEME ? "Use this theme" : ao.a.kind == SL_ADDON_WALLS ? "Set as wallpaper" : "Use as start picture", true, ao_use_cb);
        if (ao.a.kind == SL_ADDON_THEME && ao.pics) opt_note(b, "It brings its own wallpaper, which takes the place of the one under Your picture.");
        ao_may(b);
        set_danger(set_group(b, NULL), LV_SYMBOL_TRASH, "Remove this add-on", ao_remove_cb, NULL);
    }
    else { up_pill(g, installed ? "Update" : "Install", true, ao_install_cb); ao_may(b); }
    if (ao.a.about[0]) ao_words(g, ao.a.about, &ss_regular_18, C_TEXT);   /* under the button: it may be long */
    if (ao.from == AO_CARD) opt_note(b, "From a file at the top of the card. The file stays there after it is installed.");
}
static void ao_one_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != ao.one) return;
    ao.img = NULL;
    ao_pic_free();
    ao.one = ao.one_box = ao.bar = ao.line = NULL;
    ao.pic_want = false;
    ao.pic_due = false;
}
static void ao_page_one(void)
{
    lv_obj_t *p, *body = page_new(ao_kinds[ao.a.kind].name, &p);
    ao.one = p;
    lv_obj_add_event_cb(p, ao_one_deleted, LV_EVENT_DELETE, NULL);
    ao.one_box = ao_box(body);
    ao.pic = 0;
    ao.pic_got = false;
    ao.pic_want = ao.from == AO_STORE && ao.a.pic;
    ao_fill_one();
    page_push(p);
}
static void ao_open_cb(lv_event_t *e)    /* user data: from << 16 | which */
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    ao.from = v >> 16;
    ao.k = v & 0xffff;
    if (ao.from == AO_STORE) { if (!sl_store_item(ao.k, &ao.a)) return; }
    else if (ao.from == AO_CARD)
    {
        if (!sl_addon_on_card(ao.k, ao.file, sizeof ao.file)) return;
        int why = sl_addon_peek(ao.file, &ao.a);
        if (why) { toast_warn(ao_why(why)); return; }
    }
    else
    {
        struct sl_addon *all = malloc(SL_ADDON_MAX * sizeof *all);
        int n = all ? sl_addon_list(all, SL_ADDON_MAX) : 0;
        if (ao.k < n) ao.a = all[ao.k];
        free(all);
        if (ao.k >= n) return;
    }
    struct sl_addon have;                /* installed already, and as new: its own page, to use or remove */
    if (ao.from != AO_HAVE && sl_addon_get(ao.a.id, &have) && sl_ver_cmp(have.version, ao.a.version) >= 0) { ao.from = AO_HAVE; ao.a = have; }
    ao_page_one();
}
static void ao_row(lv_obj_t *g, const struct sl_addon *a, int ud)
{
    char l[120], mb[24];
    struct sl_addon have;
    const char *state = NULL;
    if (ud >> 16 != AO_HAVE && sl_addon_get(a->id, &have)) state = sl_ver_cmp(have.version, a->version) < 0 ? "Update" : "Already installed";
    ao_size(mb, sizeof mb, a->size);
    snprintf(l, sizeof l, "%s%s%s%s%s", a->author, a->author[0] ? " \xc2\xb7 " : "", mb, state ? " \xc2\xb7 " : "", state ? sl_tr(state) : "");
    set_action_sub(g, ao_kinds[a->kind].sym, ao_kinds[a->kind].tint, a->name, l, ao_open_cb, (void *)(intptr_t)ud);
}

/* a list's page */
static void ao_again_cb(lv_event_t *e) { (void)e; ao.failed = false; ao_ask_list(); ao_fill_list(); }
static void ao_fill_list(void)
{
    if (!ao.list_box) return;
    lv_obj_t *b = ao.list_box;
    lv_obj_clean(b);
    int n = sl_store_count(), shown = 0;
    if (ao.failed)
    {
        lv_obj_t *c = sl_empty(b, IC_THEMES, 96, ao_why(ao.why), ao.why == SL_ADDON_E_LATER ? "Add-ons copied to the top of the card can be installed already." : "", 56);
        if (ao.why != SL_ADDON_E_LATER) sl_empty_action(c, "Try again", ao_again_cb, NULL);
        return;
    }
    if (ao.want || (ao.st.busy && ao.st.job == SL_ADDON_JOB_LIST)) { opt_note_centred(b, "Getting the list\xe2\x80\xa6"); return; }
    for (int kind = 0; kind < SL_ADDON_KINDS; kind++)
    {
        lv_obj_t *g = NULL;
        struct sl_addon a;
        for (int i = 0; i < n; i++)
        {
            if ((ao.kind >= 0 && ao.kind != kind) || !sl_store_item(i, &a) || a.kind != kind) continue;
            if (!g) g = set_group(b, ao.kind < 0 ? ao_kinds[kind].name : NULL);
            ao_row(g, &a, AO_STORE << 16 | i);
            shown++;
        }
    }
    if (!shown) sl_empty(b, IC_THEMES, 96, "Nothing here yet", "", 56);
}
static void ao_list_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != ao.list) return;
    ao.list = ao.list_box = NULL;
    ao.want = false;
}
static void ao_list_page(const char *url, int kind)
{
    char host[80];
    bool same = sl_store_holds(url);
    strlcpy(ao.url, url, sizeof ao.url);
    ao.kind = kind;
    ao.failed = false;
    ao_host(url, host, sizeof host);
    lv_obj_t *p, *body = page_new(kind < 0 ? host : ao_kinds[kind].name, &p);
    ao.list = p;
    lv_obj_add_event_cb(p, ao_list_deleted, LV_EVENT_DELETE, NULL);
    ao.list_box = ao_box(body);
    if (!same) ao_ask_list();
    ao_fill_list();
    page_push(p);
}
static void ao_kind_cb(lv_event_t *e) { ao_list_page(SL_STORE_URL, (int)(intptr_t)lv_event_get_user_data(e)); }
static void ao_source_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < ao.nsrc) ao_list_page(ao.src_url[k], AO_KIND_NONE);
}

/* what is installed */
static void ao_fill_have(void)
{
    if (!ao.have_box) return;
    lv_obj_clean(ao.have_box);
    struct sl_addon *all = malloc(SL_ADDON_MAX * sizeof *all);
    int n = all ? sl_addon_list(all, SL_ADDON_MAX) : 0;
    lv_obj_t *g = n ? set_group(ao.have_box, NULL) : NULL;
    for (int i = 0; i < n; i++) ao_row(g, &all[i], AO_HAVE << 16 | i);
    free(all);
    if (!n) sl_empty(ao.have_box, IC_THEMES, 96, "No add-ons yet", "What you install from Add-ons shows up here.", 56);
}
static void ao_have_deleted(lv_event_t *e) { if (lv_event_get_current_target(e) == ao.have) ao.have = ao.have_box = NULL; }
static void ao_have_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p, *body = page_new("Installed", &p);
    ao.have = p;
    lv_obj_add_event_cb(p, ao_have_deleted, LV_EVENT_DELETE, NULL);
    ao.have_box = ao_box(body);
    ao_fill_have();
    page_push(p);
}

/* other sources: off until turned on */
static void ao_src_set(int on)
{
    global_settings.sloppy_addon_sources = on;
    if (settings_save() != 0) toast_warn("Could not save settings");
    ao_fill_src();
    ao_fill_main();
}
static void ao_src_ask_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    if (yes) ao_src_set(1);
}
static void ao_src_switch(int on)
{
    if (!on) { ao_src_set(0); return; }
    acts_begin();
    lyr_sheet_head("Allow other sources?", "Anyone can make a source. GabagoolOS checks that what comes from one can't harm the player, not who made it or what the pictures show.");
    acts_row_cb(LV_SYMBOL_OK, "Allow", ao_src_ask_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "Not now", ao_src_ask_cb, 0);
    acts_show();
    ao_fill_src();                       /* off until Allow, however the sheet goes */
}
static void ao_src_del_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= ao.nsrc) return;
    memmove(ao.src_url[k], ao.src_url[k + 1], (size_t)(AO_SRC_MAX - 1 - k) * sizeof ao.src_url[0]);
    ao.nsrc--;
    if (!ao_src_save()) toast_warn("Couldn't write to the card");
    ao_fill_src();
    ao_fill_main();
}
static void ao_url_go_cb(lv_event_t *e)
{
    (void)e;
    char url[201];
    if (!ao.url_ta) return;
    const char *t = sl_ta_text(ao.url_ta);
    snprintf(url, sizeof url, "%s%s", strstr(t, "://") ? "" : "https://", t);
    if (!sl_store_url_ok(url) || !strchr(url + 8, '.')) { toast("That doesn't look like a secure web address"); return; }
    for (int i = 0; i < ao.nsrc; i++) if (!strcmp(ao.src_url[i], url)) { toast("You have this source already"); return; }
    if (ao.nsrc == AO_SRC_MAX) { toast_warn("Eight sources is the most"); return; }
    strlcpy(ao.src_url[ao.nsrc++], url, sizeof ao.src_url[0]);
    if (!ao_src_save()) { ao.nsrc--; toast_warn("Couldn't write to the card"); return; }
    page_pop();
    ao_fill_src();
    ao_fill_main();
}
static void ao_url_deleted(lv_event_t *e) { (void)e; ao.url_ta = NULL; }
static void ao_url_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p, *body = page_new("Add a source", &p);
    lv_obj_add_event_cb(p, ao_url_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    ao.url_ta = set_field(set_group(body, "Address"));
    lv_textarea_set_max_length(ao.url_ta, 190);
    sl_ta_hint(ao.url_ta, "example.com/addons");
    lv_obj_set_style_text_color(ao.url_ta, lv_color_hex(C_SUB), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_base_dir(ao.url_ta, LV_BASE_DIR_LTR, 0);
    opt_note(body, "Its maker gives you the address. It starts with https.");
    wf_kb_build(p, ao.url_ta, KB_TEXT, ao_url_go_cb, "Add");
    page_push(p);
}
static void ao_fill_src(void)
{
    if (!ao.src_box) return;
    lv_obj_t *b = ao.src_box;
    lv_obj_clean(b);
    set_switch(set_group(b, NULL), "Add-ons from other sources", NULL, global_settings.sloppy_addon_sources, ao_src_switch);
    if (sl_store_ours_open()) opt_note(b, "The GabagoolOS store shows only add-ons we have looked at. Other sources are lists kept by other people.");
    if (!global_settings.sloppy_addon_sources) return;
    lv_obj_t *g = set_group(b, "Sources");
    for (int i = 0; i < ao.nsrc; i++)
    {
        char host[80];
        ao_host(ao.src_url[i], host, sizeof host);
        lv_obj_t *r = set_action_sub(g, NULL, 0, host, ao.src_url[i] + 8, ao_source_cb, (void *)(intptr_t)i);
        set_row_button(r, 2, LV_SYMBOL_CLOSE, ao_src_del_cb, (void *)(intptr_t)i);
    }
    if (ao.nsrc < AO_SRC_MAX) set_action(g, LV_SYMBOL_PLUS, 0x2d7ff0, "Add a source", NULL, ao_url_cb, NULL);
}
static void ao_src_deleted(lv_event_t *e) { if (lv_event_get_current_target(e) == ao.src) ao.src = ao.src_box = NULL; }
static void ao_src_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p, *body = page_new("Sources", &p);
    ao.src = p;
    lv_obj_add_event_cb(p, ao_src_deleted, LV_EVENT_DELETE, NULL);
    ao.src_box = ao_box(body);
    ao_fill_src();
    page_push(p);
}

/* the first page */
static void ao_fill_main(void)
{
    if (!ao.main_box) return;
    lv_obj_t *b = ao.main_box, *g;
    char path[MAX_PATH], n[16];
    lv_obj_clean(b);
    if ((g = sl_store_ours_open() ? set_group(b, "Store") : NULL))
        for (int k = 0; k < SL_ADDON_KINDS; k++) set_action(g, ao_kinds[k].sym, ao_kinds[k].tint, ao_kinds[k].name, NULL, ao_kind_cb, (void *)(intptr_t)k);
    if (global_settings.sloppy_addon_sources && ao.nsrc)
    {
        g = set_group(b, "Other sources");
        for (int i = 0; i < ao.nsrc; i++)
        {
            char host[80];
            ao_host(ao.src_url[i], host, sizeof host);
            set_action(g, LV_SYMBOL_DRIVE, 0x2f9e8f, host, NULL, ao_source_cb, (void *)(intptr_t)i);
        }
    }
    g = NULL;
    for (int k = 0; k < 20 && sl_addon_on_card(k, path, sizeof path); k++)
    {
        struct sl_addon a;
        if (!g) g = set_group(b, "On the card");
        if (!sl_addon_peek(path, &a)) ao_row(g, &a, AO_CARD << 16 | k);
        else set_action_sub(g, LV_SYMBOL_FILE, 0x66738a, strrchr(path, '/') + 1, "This file isn't an add-on", ao_open_cb, (void *)(intptr_t)(AO_CARD << 16 | k));
    }
    bool on_card = g != NULL;
    g = set_group(b, "Yours");
    struct sl_addon *all = malloc(SL_ADDON_MAX * sizeof *all);
    int have = all ? sl_addon_list(all, SL_ADDON_MAX) : 0;
    free(all);
    set_action(g, LV_SYMBOL_OK, 0x3aa856, "Installed", sl_fmt_count(n, sizeof n, have), ao_have_cb, NULL);
    set_action(g, LV_SYMBOL_WIFI, 0x0aa9c7, "Sources", global_settings.sloppy_addon_sources ? "On" : "Off", ao_src_cb, NULL);
    if (!sl_store_ours_open() && !on_card && !global_settings.sloppy_addon_sources) opt_note(b, "To add one, copy its .gbaddon file to the top of the card, or turn on other sources.");
}
static void ao_main_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != ao.main) return;
    ao.main = ao.main_box = NULL;
    if (ao.timer && !ao.pic_fit && !ao_changing()) { lv_timer_delete(ao.timer); ao.timer = NULL; }
    sl_store_close();                    /* the list's memory back; nothing of the store runs on */
    ao.url[0] = '\0';
    remove(AO_PREVIEW);
}
static void addons_page(void)
{
    if (page_bring_back(ao.main)) return;
    lv_obj_t *p, *body = page_new("Add-ons", &p);
    if (ao.timer) lv_timer_delete(ao.timer);
    ao_src_load();
    ao.main = p;
    lv_obj_add_event_cb(p, ao_main_deleted, LV_EVENT_DELETE, NULL);
    ao.main_box = ao_box(body);
    ao_fill_main();
    sl_addon_status(&ao.st);
    ao.seq = ao.st.seq;
    ao.timer = lv_timer_create(ao_tick, 100, NULL);
    page_push(p);
}
