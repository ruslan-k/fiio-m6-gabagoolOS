/* GabagoolOS screensaver, over the lock screen while music plays. GPLv2+. Included by
 * sloppy.c after Now Playing and Settings. Nothing stays put long enough to mark the
 * panel. The floating cover is the Now Playing cover halved, 115 KB while it shows. */

#define SV_FLOAT 240                      /* the floating cover's side */
#define SV_TEXT_GAP SL_GUTTER             /* cover to words */
static struct {
    lv_obj_t *root, *group, *img, *corner[4], *title, *artist, *clock, *date;
    lv_timer_t *timer;
    lv_image_dsc_t dsc;
    uint16_t *px;                         /* the floating cover, halved */
    uint32_t art_sum;                     /* which cover it was made from */
    char path[MAX_PATH];                  /* the song shown */
    int style, x, y, dx, dy, ring, min;
    uint32_t moved_at, stopped_at;
} sv;
static uint32_t sv_steps;                 /* moves made, for the tests */
static bool sv_try;                       /* its page's Preview shows it: not the power tick's to end */

/* ---- Your pictures: the Screensavers folder at the card's top, each picture cut
 * to the screen and dimmed by the wallpaper worker while nothing else needs it,
 * kept in .rockbox/gabagool/saver/ beside what it was made from. */
#define SV_PICS 24
#define SV_PIC_DIR ROCKBOX_DIR "/gabagool/saver"
static const char *bootlogo_root;         /* sloppy.c: the card's top */
static bool bootlogo_settled;             /* sloppy.c: the start picture's own fitting is done */
static int sv_pic_job = -1;               /* the one being made */
static char sv_pic_making[MAX_PATH + 64];
static uint16_t *sv_pic_px;               /* the one showing, W x H */
static lv_image_dsc_t sv_pic_dsc;
static lv_obj_t *sv_pic;
static int sv_pic_at;                     /* which comes next */
static uint32_t sv_pic_since;
/* the folder's pictures by name, up to SV_PICS: their paths and stamps */
static int sv_pics(char (*path)[MAX_PATH], char (*stamp)[MAX_PATH + 64])
{
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s/Screensavers", bootlogo_root ? bootlogo_root : "");
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < SV_PICS)
    {
        const char *x = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !x) continue;   /* hidden, and a Mac's ._ shadows */
        if (strcasecmp(x, ".jpg") && strcasecmp(x, ".jpeg") && strcasecmp(x, ".png") && strcasecmp(x, ".bmp")) continue;
        struct dirinfo info = dir_get_info(d, e);
        if ((info.attribute & ATTR_DIRECTORY) || info.size <= 0) continue;
        if (snprintf(path[n], MAX_PATH, "%s/%s", dir, e->d_name) >= MAX_PATH) continue;
        snprintf(stamp[n], MAX_PATH + 64, "%s %lld %lld", path[n], (long long)info.size, (long long)info.mtime);
        n++;
    }
    closedir(d);
    for (int i = 1; i < n; i++)               /* by name, so the order stays put */
        for (int j = i; j > 0 && strcasecmp(path[j - 1], path[j]) > 0; j--)
        {
            char t[MAX_PATH + 64];
            strlcpy(t, path[j], MAX_PATH); strlcpy(path[j], path[j - 1], MAX_PATH); strlcpy(path[j - 1], t, MAX_PATH);
            strlcpy(t, stamp[j], sizeof t); strlcpy(stamp[j], stamp[j - 1], sizeof t); strlcpy(stamp[j - 1], t, sizeof t);
        }
    return n;
}
static bool sv_pic_ready(int i, const char *stamp)
{
    char p[MAX_PATH], b[MAX_PATH + 64];
    snprintf(p, sizeof p, SV_PIC_DIR "/%02d.src", i);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) return false;
    b[r] = 0;
    return !strcmp(b, stamp);
}
/* every 5 s while the style is picked: the next picture not made yet */
static void sv_pic_tick(lv_timer_t *t)
{
    (void)t;
    if (global_settings.sloppy_saver != 4 || !bootlogo_settled) return;
    static char (*path)[MAX_PATH];
    static char (*stamp)[MAX_PATH + 64];
    if (!path) { path = malloc(SV_PICS * sizeof *path); stamp = malloc(SV_PICS * sizeof *stamp); }
    if (!path || !stamp) return;
    char p[MAX_PATH];
    if (sv_pic_job >= 0)
    {
        int r = sl_wall_poll();
        if (!r) return;
        if (r > 0)
        {
            snprintf(p, sizeof p, SV_PIC_DIR "/%02d.src", sv_pic_job);
            int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) { if (write(fd, sv_pic_making, strlen(sv_pic_making)) < 0) {} close(fd); }
        }
        sl_log("screensaver: %s %s", sv_pic_making, r > 0 ? "made" : "could not be used");
        sv_pic_job = -1;
        return;
    }
    if (!sl_wall_idle()) return;              /* a wallpaper or the start picture first */
    int n = sv_pics(path, stamp);
    for (int i = 0; i < n; i++)
    {
        if (sv_pic_ready(i, stamp[i])) continue;
        mkdir(ROCKBOX_DIR "/gabagool");
        mkdir(SV_PIC_DIR);
        snprintf(p, sizeof p, SV_PIC_DIR "/%02d.src", i);
        remove(p);                             /* the old one is not this one */
        snprintf(p, sizeof p, SV_PIC_DIR "/%02d.rgb565", i);
        if (sl_wall_start(path[i], p, W, H) != SL_PIC_STARTED) return;
        strlcpy(sv_pic_making, stamp[i], sizeof sv_pic_making);
        sv_pic_job = i;
        return;
    }
}
static void sv_pic_prep(void)
{
    static lv_timer_t *prep;
    if (global_settings.sloppy_saver == 4 && !prep) prep = lv_timer_create(sv_pic_tick, 5000, NULL);
}
/* the next picture made, read in (768 KB, only while the screensaver shows) */
static bool sv_pic_next(void)
{
    static char (*path)[MAX_PATH];
    static char (*stamp)[MAX_PATH + 64];
    if (!path) { path = malloc(SV_PICS * sizeof *path); stamp = malloc(SV_PICS * sizeof *stamp); }
    if (!path || !stamp) return false;
    int n = sv_pics(path, stamp);
    for (int k = 0; k < n; k++)
    {
        int i = (sv_pic_at + k) % n;
        if (!sv_pic_ready(i, stamp[i])) continue;
        char p[MAX_PATH];
        snprintf(p, sizeof p, SV_PIC_DIR "/%02d.rgb565", i);
        int fd = open(p, O_RDONLY);
        if (fd < 0) continue;
        if (!sv_pic_px) sv_pic_px = malloc(W * H * 2);
        size_t got = 0, size = W * H * 2;
        while (sv_pic_px && got < size)
        {
            ssize_t r = read(fd, (char *)sv_pic_px + got, size - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
        if (!sv_pic_px || got != size) continue;
        sv_pic_at = i + 1;
        sv_pic_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        sv_pic_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        sv_pic_dsc.header.w = W;
        sv_pic_dsc.header.h = H;
        sv_pic_dsc.header.stride = W * 2;
        sv_pic_dsc.data = (const uint8_t *)sv_pic_px;
        sv_pic_dsc.data_size = size;
        lv_image_cache_drop(&sv_pic_dsc);
        lv_image_set_src(sv_pic, &sv_pic_dsc);
        static const int8_t nudge[4][2] = { { 0, 0 }, { -3, 2 }, { 2, -3 }, { -2, -2 } };   /* a few pixels each time */
        lv_obj_set_pos(sv_pic, nudge[sv_pic_at % 4][0], nudge[sv_pic_at % 4][1]);
        lv_obj_remove_flag(sv_pic, LV_OBJ_FLAG_HIDDEN);
        sv_pic_since = sl_ms();
        return true;
    }
    return false;
}
static void sv_pic_free(void)
{
    if (sv_pic) { lv_image_set_src(sv_pic, NULL); lv_obj_add_flag(sv_pic, LV_OBJ_FLAG_HIDDEN); }
    lv_image_cache_drop(&sv_pic_dsc);
    free(sv_pic_px);
    sv_pic_px = NULL;
}

static int sv_style(void) { int s = global_settings.sloppy_saver; return s >= 1 && s <= 4 ? s : 0; }
static bool sv_shown(void) { return sv.root && !lv_obj_has_flag(sv.root, LV_OBJ_FLAG_HIDDEN); }
static bool sv_has_art(void) { return np_img_buf && np_img.data && np_art_img && !lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN); }

/* a cheap look at the cover: a new one, or the full-size one after the thumbnail */
static uint32_t sv_art_sum(void)
{
    if (!sv_has_art()) return 0;
    const uint16_t *p = (const uint16_t *)np_img.data;
    int n = (int)(np_img.header.stride / 2) * (int)np_img.header.h;
    uint32_t s = 2166136261u ^ (uint32_t)n;
    for (int i = 0; i < 64; i++) s = (s ^ p[(int)((int64_t)n * i / 64)]) * 16777619u;
    return s;
}
/* the Now Playing cover at side x side in *px (made when missing), each
 * pixel the average of its block, described by *dsc */
static bool sl_cover_scaled(uint16_t **px, lv_image_dsc_t *dsc, int side)
{
    if (!*px) *px = malloc((size_t)side * side * 2);
    if (!*px) return false;
    uint16_t *dst = *px;
    const uint16_t *src = (const uint16_t *)np_img.data;
    int sw = np_img.header.w, sh = np_img.header.h, st = np_img.header.stride / 2;
    for (int y = 0; y < side; y++)
    {
        int y0 = y * sh / side, y1 = LV_MAX(y0 + 1, (y + 1) * sh / side);
        for (int x = 0; x < side; x++)
        {
            int x0 = x * sw / side, x1 = LV_MAX(x0 + 1, (x + 1) * sw / side);
            unsigned r = 0, g = 0, b = 0, k = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++)
                {
                    uint16_t p = src[yy * st + xx];
                    r += p >> 11; g += (p >> 5) & 63; b += p & 31; k++;
                }
            dst[y * side + x] = (uint16_t)((r / k) << 11 | (g / k) << 5 | (b / k));
        }
    }
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.w = dsc->header.h = side;
    dsc->header.stride = side * 2;
    dsc->data = (const uint8_t *)dst;
    dsc->data_size = (uint32_t)side * side * 2;
    lv_image_cache_drop(dsc);
    return true;
}
static bool sv_scale(void) { return sl_cover_scaled(&sv.px, &sv.dsc, SV_FLOAT); }

/* where the group sits: the floating cover where it has drifted to, the
 * square cover on its ring, the clock where this minute put it */
static void sv_place(void)
{
    lv_obj_update_layout(sv.group);
    int gw = lv_obj_get_width(sv.group), gh = lv_obj_get_height(sv.group);
    int x = sv.x, y = sv.y;
    if (sv.style == 2)
    {
        static const int8_t ring[8][2] = { { 0, 0 }, { 6, -4 }, { 8, 2 }, { 4, 7 }, { -3, 8 }, { -8, 3 }, { -7, -4 }, { -2, -8 } };
        x = (W - gw) / 2 + ring[sv.ring & 7][0];
        y = (H - gh) / 2 + ring[sv.ring & 7][1];
    }
    if (lv_obj_get_x(sv.group) != x || lv_obj_get_y(sv.group) != y) lv_obj_set_pos(sv.group, x, y);
}
/* a place for the clock, a new one each minute, never the last */
static void sv_clock_spot(void)
{
    lv_obj_update_layout(sv.group);
    int gw = lv_obj_get_width(sv.group), gh = lv_obj_get_height(sv.group);
    int rx = LV_MAX(1, W - gw - 2 * SL_GUTTER), ry = LV_MAX(1, H - gh - 2 * 60);
    static uint32_t n;
    uint32_t r = ((uint32_t)sv.min + ++n * 40503u) * 2654435761u ^ (uint32_t)sl_ms();
    int x = SL_GUTTER + (int)(r % (uint32_t)rx), y = 60 + (int)((r >> 12) % (uint32_t)ry);
    if (x == sv.x && y == sv.y) y = 60 + (y - 60 + ry / 2 + 1) % ry;   /* never where it was */
    sv.x = x;
    sv.y = y;
}

/* the song's words, and the cover when it changed */
static void sv_refresh(bool force)
{
    struct mp3entry *id3 = audio_current_track();
    if (!sv.root) return;
    if (id3 && !id3->path[0]) id3 = NULL;   /* nothing played since the start: no song, not an unknown one */
    if (id3 && (force || strcmp(sv.path, id3->path)))
    {
        char name[64];
        strlcpy(sv.path, id3->path, sizeof sv.path);
        label_if_changed(sv.title, track_title(id3, name, sizeof name));
        label_if_changed(sv.artist, track_artist(id3));
    }
    bool art = sv.style < 3 && sv_has_art();   /* the clock, and Your pictures under it, have no cover */
    uint32_t sum = art ? sv_art_sum() : 0;
    if (force || sum != sv.art_sum)
    {
        /* a Preview with no song to show: a plain square where its cover goes */
        bool stand_in = sv_try && !art && !id3 && sv.style < 3;
        if (sv_try && !id3)
        {
            label_if_changed(sv.title, sl_tr("Song"));
            label_if_changed(sv.artist, sl_tr("Artist"));
        }
        if (stand_in)
        {
            lv_image_set_src(sv.img, NULL);
            lv_obj_set_style_bg_color(sv.img, lv_color_hex(C_ACCENT), 0);
        }
        int side = !stand_in ? LV_SIZE_CONTENT : sv.style == 1 ? SV_FLOAT : W;
        lv_obj_set_size(sv.img, side, side);
        lv_obj_set_style_bg_opa(sv.img, stand_in ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        sv.art_sum = sum;
        if (art && sv.style == 1 && sv_scale()) lv_image_set_src(sv.img, &sv.dsc);
        else if (art && sv.style == 2) { lv_image_cache_drop(&np_img); lv_image_set_src(sv.img, &np_img); }
        art |= stand_in;
        lv_obj_update_flag(sv.img, LV_OBJ_FLAG_HIDDEN, !art);
        for (int k = 0; k < 4; k++) lv_obj_update_flag(sv.corner[k], LV_OBJ_FLAG_HIDDEN, !art || sv.style != 1);
        /* no cover: the clock, so there is always something to see */
        lv_obj_update_flag(sv.clock, LV_OBJ_FLAG_HIDDEN, art);
        lv_obj_update_flag(sv.date, LV_OBJ_FLAG_HIDDEN, art);
    }
    if (!lv_obj_has_flag(sv.clock, LV_OBJ_FLAG_HIDDEN))
    {
        struct tm *tm = get_time();
        char b[64];
        clock_text(b, sizeof b, tm);
        label_if_changed(sv.clock, b);
        static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
        static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                              "August", "September", "October", "November", "December" };
        if (tm->tm_wday >= 0 && tm->tm_wday < 7 && tm->tm_mon >= 0 && tm->tm_mon < 12)
            sl_date_line(b, sizeof b, days[tm->tm_wday], tm->tm_mday, tm->tm_mon, months[tm->tm_mon]);
        else b[0] = '\0';
        label_if_changed(sv.date, sl_case(b));
    }
}

static void sv_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (!sv_shown()) return;
    sv_refresh(false);
    uint32_t now = sl_ms();
    struct tm *tm = get_time();
    int minute = tm->tm_hour * 60 + tm->tm_min;
    bool floating = sv.style == 1 && !lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN);
    if (floating)
    {
        /* a pixel each way each step, turning at the screen's edges */
        lv_obj_update_layout(sv.group);
        int gw = lv_obj_get_width(sv.group), gh = lv_obj_get_height(sv.group);
        if (sv.x + sv.dx < SL_GUTTER || sv.x + sv.dx > W - gw - SL_GUTTER) sv.dx = -sv.dx;
        if (sv.y + sv.dy < 40 || sv.y + sv.dy > H - gh - 40) sv.dy = -sv.dy;
        sv.x += sv.dx;
        sv.y += sv.dy;
        sv_steps++;
    }
    else if (sv.style == 2 && !lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN))
    {
        if (now - sv.moved_at >= 30000) { sv.moved_at = now; sv.ring++; sv_steps++; }
    }
    else if (minute != sv.min)
    {
        sv.min = minute;
        if (sv.style == 4) sv_pic_next();      /* a new picture with the minute */
        sv_clock_spot();
        sv_steps++;
    }
    sv_place();
}

static void sv_build(void)
{
    sv.root = box(lv_layer_top());
    lv_obj_set_size(sv.root, W, H);
    lv_obj_set_style_bg_color(sv.root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sv.root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(sv.root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    sv_pic = lv_image_create(sv.root);        /* Your pictures, under everything */
    lv_obj_remove_flag(sv_pic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(sv_pic, LV_OBJ_FLAG_HIDDEN);
    sv.group = box(sv.root);
    lv_obj_set_size(sv.group, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sv.group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sv.group, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    sv.clock = text_light(sv.group, "", &ss_semibold_104);
    lv_obj_set_style_text_letter_space(sv.clock, -2, 0);
    lv_obj_set_style_text_opa(sv.clock, LV_OPA_90, 0);
    sv.date = text_light(sv.group, "", &ss_semibold_21);
    lv_obj_set_style_text_opa(sv.date, LV_OPA_80, 0);
    lv_obj_set_style_pad_bottom(sv.date, SL_INSET, 0);
    sv.img = lv_image_create(sv.group);
    lv_obj_set_style_margin_bottom(sv.img, SV_TEXT_GAP, 0);
    for (int k = 0; k < 4; k++)
    {
        sv.corner[k] = lv_image_create(sv.img);
        lv_image_set_src(sv.corner[k], sl_corner_dsc(k));
        lv_obj_add_flag(sv.corner[k], LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(sv.corner[k], k == 0 ? LV_ALIGN_TOP_LEFT : k == 1 ? LV_ALIGN_TOP_RIGHT :
                                   k == 2 ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    }
    sv.title = text_light(sv.group, "", &ss_semibold_26);
    sv.artist = text_light(sv.group, "", &ss_regular_21);
    lv_obj_set_style_text_opa(sv.artist, LV_OPA_70, 0);
    for (int i = 0; i < 2; i++)
    {
        lv_obj_t *l = i ? sv.artist : sv.title;
        lv_obj_set_width(l, W - 2 * SL_INSET - 2 * SL_GUTTER);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        label_lines(l, 1);
    }
    lv_obj_add_flag(sv.root, LV_OBJ_FLAG_HIDDEN);
    sv.timer = lv_timer_create(sv_timer_cb, 1000, NULL);
    lv_timer_pause(sv.timer);
}

static void sv_show(void)
{
    if (!sv.root) sv_build();
    sv.style = sv_style();
    /* the words as wide as what is over them */
    int ww = sv.style == 1 ? SV_FLOAT + 2 * SL_GUTTER : sv.style == 2 ? W - 2 * SL_INSET : 320;
    lv_obj_set_width(sv.title, ww);
    lv_obj_set_width(sv.artist, ww);
    sv.path[0] = '\0';
    sv_refresh(true);
    sv.dx = 1; sv.dy = 1; sv.ring = 0; sv.moved_at = sl_ms();
    struct tm *tm = get_time();
    sv.min = tm->tm_hour * 60 + tm->tm_min;
    lv_obj_update_layout(sv.group);
    sv.x = (W - lv_obj_get_width(sv.group)) / 2;
    sv.y = (H - lv_obj_get_height(sv.group)) / 2;
    if (sv.style == 4) sv_pic_next();         /* none made yet: the clock alone */
    if (sv.style >= 3 || lv_obj_has_flag(sv.img, LV_OBJ_FLAG_HIDDEN)) sv_clock_spot();
    sv_place();
    lv_obj_remove_flag(sv.root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sv.root);
    /* once a second: a pixel of drift, a new song, the minute */
    lv_timer_set_period(sv.timer, 1000);
    lv_timer_resume(sv.timer);
    sv.stopped_at = 0;
    sl_log("screensaver: %s", sv.style == 1 ? "floating cover" : sv.style == 2 ? "square cover" : sv.style == 4 ? "your pictures" : "clock");
}
static void sv_hide(void)
{
    if (!sv_shown()) return;
    lv_obj_add_flag(sv.root, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(sv.timer);
    if (sv.px) { lv_image_set_src(sv.img, NULL); lv_image_cache_drop(&sv.dsc); free(sv.px); sv.px = NULL; }
    sv_pic_free();
    sv.art_sum = 0;
}

/* From the power tick, before it decides to sleep: the moment the screen
 * would go dark with music playing, the screensaver instead. */
static void sv_tick(void)
{
    uint32_t now = sl_ms();
    if (sv_try) return;
    if (sv_shown())
    {
        /* a touch, a key or the power key ended it */
        if (!sl_power.saver || sl_power.mode != SL_POWER_LOCKED) { sl_power.saver = false; sv_hide(); return; }
        if (sv_style() != sv.style) { sv_hide(); sl_power.saver = false; return; }
        /* the music stopped: the lock screen's 15 s, then dark */
        if (!is_playing())
        {
            if (!sv.stopped_at) sv.stopped_at = now ? now : 1;
            else if (now - sv.stopped_at >= SL_POWER_WAKE_MS) { sl_power.saver = false; sl_power.activity_at = now - SL_POWER_WAKE_MS; }
        }
        else sv.stopped_at = 0;
        return;
    }
    if (!sv_style() || !is_playing() || sl_power.mode > SL_POWER_DIM || sl_power.touch_down || sl_power.power_down || po_is_open())
        return;
    uint32_t sleep = sl_power.sleep_ms ? sl_power.sleep_ms : SL_POWER_LOCK_MS;
    if (now - sl_power.activity_at + 100 < sleep) return;
    sl_power_state_set(&sl_power, SL_POWER_LOCKED, now);
    sl_power.saver = true;
    sl_power_apply();                    /* the lock screen under it, a little dimmer */
    sv_show();
}
/* a touch on it: as on a dark screen, it wakes the lock screen and goes */
static void sv_touch_down(void)
{
    sl_power.saver = false;
    sl_power.mode = SL_POWER_DARK;        /* sl_power_state_touch wakes it to the lock screen and keeps the contact */
    sv_hide();
}

/* Settings */
static const char *const sv_names[] = { "Off", "Floating cover", "Square cover", "Clock", "Your pictures" };
static const char *set_v_saver(void) { return sv_names[sv_style()]; }
static void sv_sketch(lv_obj_t *pic, int style)
{
    lv_obj_t *s = set_pic_screen(pic, SET_PIC_W, SET_PIC_H, 0x000000);
    lv_color_t accent = lv_color_hex(C_ACCENT);
    if (style == 1 || style == 2)
    {
        int side = style == 1 ? 34 : SET_PIC_W - 2;
        lv_obj_t *art = box(s);
        lv_obj_set_size(art, side, side);
        lv_obj_set_pos(art, style == 1 ? 12 : 0, style == 1 ? 22 : 18);
        lv_obj_set_style_radius(art, style == 1 ? SL_R_XS : 0, 0);
        lv_obj_set_style_bg_color(art, lv_color_mix(lv_color_white(), accent, 70), 0);
        lv_obj_set_style_bg_grad_color(art, accent, 0);
        lv_obj_set_style_bg_grad_dir(art, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(art, LV_OPA_COVER, 0);
        for (int i = 0; i < 2; i++)
        {
            lv_obj_t *l = box(s);
            int w = style == 1 ? (i ? 18 : 28) : (i ? 26 : 40);
            lv_obj_set_size(l, w, 3);
            lv_obj_set_pos(l, style == 1 ? 12 + (34 - w) / 2 : (SET_PIC_W - w) / 2, (style == 1 ? 62 : 82) + i * 6);
            lv_obj_set_style_radius(l, SL_R_FULL, 0);
            lv_obj_set_style_bg_color(l, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(l, i ? LV_OPA_50 : LV_OPA_80, 0);
        }
    }
    else if (style >= 3)
    {
        if (style == 4)                       /* a photo, darkened, under the clock */
        {
            lv_obj_set_style_bg_color(s, lv_color_mix(accent, lv_color_black(), 90), 0);
            lv_obj_set_style_bg_grad_color(s, lv_color_hex(0x3a2a1a), 0);
            lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
        }
        lv_obj_t *t = text_light(s, "9:41", &ss_semibold_21);
        lv_obj_align(t, LV_ALIGN_CENTER, 4, -8);
        lv_obj_t *l = box(s);
        lv_obj_set_size(l, 30, 3);
        lv_obj_align(l, LV_ALIGN_CENTER, 4, 12);
        lv_obj_set_style_radius(l, SL_R_FULL, 0);
        lv_obj_set_style_bg_color(l, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_50, 0);
    }
}
static void sv_pick_cb(lv_event_t *e)
{
    global_settings.sloppy_saver = (int)(intptr_t)lv_event_get_user_data(e);
    set_check_mark(lv_event_get_current_target(e));
    sv_pic_prep();                            /* Your pictures: the folder's made now */
    if (settings_save() != 0) toast_warn("Could not save settings");
}
static void saver_page(void)
{
    static const char *const notes[] = { "The screen goes dark as usual",
                                         "Your cover drifts slowly round the screen",
                                         "Your cover across the screen, the song under it",
                                         "The time, the date and the song",
                                         "Pictures from a Screensavers folder on the card, a new one each minute, under the time" };
    lv_obj_t *p, *body = page_new("Screensaver", &p);
    header_button(p, LV_SYMBOL_EYE_OPEN, pv_saver_cb, NULL);
    lv_obj_t *g = set_group(body, "Style");
    for (int i = 0; i < 5; i++)
        sv_sketch(lv_obj_get_child(set_pick(g, sv_names[i], notes[i], i == sv_style(), sv_pick_cb, (void *)(intptr_t)i), 2), i);
    opt_note(body, "While music plays, it shows when the screen would go to sleep, a little dimmer, and keeps moving so nothing marks the screen. A touch or a key brings back the lock screen.");
    page_push(p);
}
