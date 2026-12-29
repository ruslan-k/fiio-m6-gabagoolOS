/* Tape: Now Playing as a cassette. GPLv2+. Included by sloppy.c after the
 * turntable. The art is TyElam's (u/TyElam), drawn for the R1 and used with
 * their permission. Art comes from .rockbox/gabagool/tape/ (gen-tape.swift); its 2.8 MB
 * of shell, gloss and label shapes is loaded only while a song's are made. */

#define TAPE_DIR ROCKBOX_DIR "/gabagool/tape/"
#define TAPE_S (790.0f / 634.0f)       /* the design's board to the R1 */
#define TAPE_F (0.9421f * TAPE_S)        /* the label's own scale in it */
#define TAPE_SX 3                      /* the shell */
#define TAPE_SY 5
#define TAPE_SW 474
#define TAPE_SH 790
#define TAPE_LW 710                    /* the label the right way up: along */
#define TAPE_LH 305                    /* and across */
#define TAPE_LX 53                     /* where its corner lands once turned */
#define TAPE_LY 40
#define TAPE_M 8                       /* its shadow's margin */
#define TAPE_HUB 134
#define TAPE_GEAR 82                 /* the hub's middle, its teeth: all that turns (the ring keeps its light) */
#define TAPE_DISC 276                  /* a reel's square, room for the most tape */
#define TAPE_RMIN (56.0f * TAPE_S)
#define TAPE_RMAX (106.0f * TAPE_S)
#define TAPE_SPIN_MS 3000              /* one turn of a reel */
#define TAPE_LINES 10
#define TAPE_CREAM 0xF4EFE3
#define TAPE_INK 0x1E1B22
#define TAPE_INK_DIM 0x4A4550
#define TAPE_TINT 0.5f                 /* how much of the cover's colour the shell takes */

enum { TAPE_IC_PLAY, TAPE_IC_PAUSE, TAPE_IC_SHUFFLE, TAPE_IC_REPEAT, TAPE_IC_REPEAT1, TAPE_IC_LYRICS, TAPE_IC_MORE, TAPE_IC_N };
static const char *const tape_icon_name[TAPE_IC_N] = { "lp-play", "lp-pause", "ls-shuffle", "ls-repeat", "ls-repeat1", "ls-lyrics", "ls-more" };
static const uint8_t tape_icon_size[TAPE_IC_N] = { 26, 26, 20, 20, 20, 20, 20 };

static lv_obj_t *tape_base, *tape_disc[2], *tape_hub[2], *tape_gear[2], *tape_label, *tape_title_box, *tape_artist_box;
static lv_obj_t *tape_play, *tape_play_ic, *tape_title, *tape_album, *tape_index, *tape_batt, *tape_clock, *tape_artist, *tape_time;
static lv_obj_t *tape_shuf_ic, *tape_rep_ic, *tape_line[TAPE_LINES];
static uint16_t *tape_base_buf;
static uint8_t *tape_disc_buf[2], *tape_label_buf, *tape_hub_buf, *tape_gear_buf, *tape_icon_buf[TAPE_IC_N];
static lv_image_dsc_t tape_base_dsc, tape_disc_dsc[2], tape_label_dsc, tape_hub_dsc, tape_gear_dsc, tape_icon_dsc[TAPE_IC_N];
static lv_timer_t *tape_timer;
static float tape_r[2] = { -1, -1 };
static int tape_fr = 255, tape_fg = 255, tape_fb = 255;   /* the tint, as multiply factors */
static bool tape_dirty = true, tape_scrubbing, tape_lyrics_up;
static const void *tape_made_px;                      /* what the label was made from: the cover, its number, the colours */
static unsigned tape_made_gen;
static uint32_t tape_made_ink, tape_made_accent;
static bool tape_made_once;                           /* a tape shown since it was built: later ones are made a slice at a time */
static float tape_p, tape_scrub_p;
static long tape_len;                                 /* the song's length, ms */
static int32_t tape_angle;                            /* 0.1 degree */
static uint32_t tape_last_ms;
#define TAPE_STOCK_MAX 64
static lv_obj_t *tape_stock[TAPE_STOCK_MAX];            /* Now Playing's own, put away under the tape */
static int tape_stock_n;

static bool tape_on(void) { return global_settings.sloppy_np_vinyl == 1 && np_btn_kind() == 0 && !sl_zune(); }
static void tape_stock_show(bool on);

/* small helpers */
static float tape_dx_(float x) { return TAPE_SX + (x - 49.8f) * TAPE_S; }
static float tape_dy_(float y) { return TAPE_SY + (y - 26.0f) * TAPE_S; }
static float tape_hub_x(void) { return tape_dx_(225.7f); }
static float tape_hub_y(int k) { return tape_dy_(k ? 467.4f : 211.4f); }
static uint16_t tape_565(int r, int g, int b) { return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3)); }
static int tape_screen(int a, int g) { return a + g * (255 - a) / 255; }   /* the screen blend */
static int tape_clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static void *tape_read(const char *name, size_t want)
{
    char path[MAX_PATH];
    snprintf(path, sizeof path, TAPE_DIR "%s.raw", name);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { sl_log("tape: %s missing", path); return NULL; }
    uint8_t *m = malloc(want);
    size_t got = 0;
    while (m && got < want)
    {
        ssize_t r = read(fd, m + got, want - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != want)
    {
        sl_log("tape: %s unreadable (%u of %u bytes)", path, (unsigned)got, (unsigned)want);
        free(m);
        return NULL;
    }
    return m;
}

static void tape_dsc(lv_image_dsc_t *d, const void *px, int w, int h, lv_color_format_t cf)
{
    int bpp = cf == LV_COLOR_FORMAT_ARGB8888 ? 4 : cf == LV_COLOR_FORMAT_A8 ? 1 : 2;
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = cf;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * bpp;             /* RGB565A8: the colours, then a plane of alpha */
    d->data = px;
    d->data_size = (uint32_t)w * h * (cf == LV_COLOR_FORMAT_RGB565A8 ? 3 : bpp);
}

static void tape_changed(lv_image_dsc_t *d, lv_obj_t *img)
{
    lv_image_cache_drop(d);
    if (img) { lv_image_set_src(img, d); lv_obj_invalidate(img); }
}

/* the reels */
/* The tape wound on a hub: rings a pixel wide in two browns, a soft light up
 * and to the left, a shadow inside its edge and a faint dark ring round it,
 * tinted like the shell. Drawn when its edge has moved half a pixel. */
/* Each pixel's distance from the reel's centre, in 1/16 pixel: the same
 * for every reel and every size, so worked out once. A square root and an
 * erfc a pixel cost 110 ms at each half pixel of tape (an R1). */
static uint16_t *tape_dq;
static uint8_t tape_erfc[640], tape_shine[257];   /* the shadow by depth in 1/16 px, the light by q in 1/256 */
static bool tape_disc_tables(void)
{
    if (tape_dq) return true;
    if (!(tape_dq = malloc(TAPE_DISC * TAPE_DISC * sizeof *tape_dq))) return false;
    const float c = TAPE_DISC / 2.0f, sig = 3.0f * TAPE_S * 1.41421f;
    for (int y = 0; y < TAPE_DISC; y++)
        for (int x = 0; x < TAPE_DISC; x++)
        {
            float px = x + 0.5f - c, py = y + 0.5f - c;
            tape_dq[y * TAPE_DISC + x] = (uint16_t)(sqrtf(px * px + py * py) * 16 + 0.5f);
        }
    for (int i = 0; i < 640; i++) tape_erfc[i] = (uint8_t)(0.4f * erfcf((i - 8) / 16.0f / sig) * 256 + 0.5f);
    for (int i = 0; i <= 256; i++) tape_shine[i] = (uint8_t)(0.16f * (1 - sqrtf(i / 256.0f)) * 256 + 0.5f);
    return true;
}
static void tape_disc_draw(int k, float r)
{
    if (!tape_disc_tables()) return;
    uint16_t *col = (uint16_t *)tape_disc_buf[k];
    uint8_t *al = tape_disc_buf[k] + TAPE_DISC * TAPE_DISC * 2;
    const float c = TAPE_DISC / 2.0f;
    const int r16 = (int)(r * 16 + 0.5f), rc16 = (int)((r + TAPE_S) * 16 + 0.5f), out16 = rc16 + 16;
    const int hx16 = (int)((c - 0.24f * r) * 16), hy16 = (int)((c - 0.36f * r) * 16);
    const int64_t hr2 = (int64_t)(0.773f * r * 16) * (int64_t)(0.773f * r * 16);
    const int ring = (int)(65536 / (16 * TAPE_S));   /* d16 * ring >> 16: which ring of the tape */
    uint8_t tr[256], tg[256], tb[256];
    for (int v = 0; v < 256; v++) { tr[v] = (uint8_t)(v * tape_fr / 255); tg[v] = (uint8_t)(v * tape_fg / 255); tb[v] = (uint8_t)(v * tape_fb / 255); }
    for (int y = 0; y < TAPE_DISC; y++)
        for (int x = 0; x < TAPE_DISC; x++)
        {
            int i = y * TAPE_DISC + x, d16 = tape_dq[i];
            if (d16 >= out16) { col[i] = 0; al[i] = 0; continue; }
            int cov = (r16 - d16 + 8) * 16, rc = (rc16 - d16 + 8) * 16;      /* 0..256 */
            cov = cov < 0 ? 0 : cov > 256 ? 256 : cov;
            rc = rc < 0 ? 0 : rc > 256 ? 256 : rc;
            int a = cov + (rc - cov) * 90 / 256 * (256 - cov) / 256;
            if (a <= 1) { col[i] = 0; al[i] = 0; continue; }
            int cr = 0, cg = 0, cb = 0;
            if (cov > 0)
            {
                bool dark = ((d16 * ring) >> 16) % 2 == 0;
                cr = dark ? 0x2c : 0x38; cg = dark ? 0x1b : 0x23; cb = dark ? 0x13 : 0x19;
                int qx = x * 16 + 8 - hx16, qy = y * 16 + 8 - hy16;
                int64_t q2 = (int64_t)qx * qx + (int64_t)qy * qy;
                if (hr2 > 0 && q2 < hr2)
                {
                    int h = tape_shine[(int)(q2 * 256 / hr2)];
                    cr += (255 - cr) * h >> 8; cg += (235 - cg) * h >> 8; cb += (215 - cb) * h >> 8;
                }
                int depth = r16 - d16 + 8, sa = tape_erfc[depth < 0 ? 0 : depth > 639 ? 639 : depth];   /* the shadow inside the edge */
                cr = cr * (256 - sa) >> 8; cg = cg * (256 - sa) >> 8; cb = cb * (256 - sa) >> 8;
                if (cov < a) { cr = cr * cov / a; cg = cg * cov / a; cb = cb * cov / a; }
            }
            col[i] = tape_565(tr[cr], tg[cg], tb[cb]);
            al[i] = (uint8_t)(a > 255 ? 255 : a);
        }
    tape_r[k] = r;
    tape_changed(&tape_disc_dsc[k], tape_disc[k]);
}

static void tape_reels(bool force)
{
    float p = tape_scrubbing ? tape_scrub_p : tape_p;
    float r[2] = { TAPE_RMIN + (TAPE_RMAX - TAPE_RMIN) * (1 - p), TAPE_RMIN + (TAPE_RMAX - TAPE_RMIN) * p };
    for (int k = 0; k < 2; k++)
        if (force || fabsf(r[k] - tape_r[k]) >= 0.5f) tape_disc_draw(k, r[k]);
}

/* the shell and the label: once a song */
static bool tape_art(void)
{
    return np_art_img && !lv_obj_has_flag(np_art_img, LV_OBJ_FLAG_HIDDEN) && np_img.data &&
           np_img.header.cf == LV_COLOR_FORMAT_RGB565 && np_img.header.w > 0 && np_img.header.h > 0;
}
/* The shell and the label are made in three parts: what they're made of (tc_begin), the shell's rows
 * and the label's rows (any span of them, into any buffers), and putting them up (tc_end). Whole and at
 * once the first time a session shows the tape; after that a slice each tick (tape_job_step) into
 * buffers of their own, put up when done, so the reels keep turning: made at once, a song's tape held
 * the screen 100-250 ms twice a song, at the change and when its full cover came (an R1, 19 Dec). */
static struct
{
    uint8_t *shell, *gloss, *mask, *shadow;
    uint8_t tr[256], tg[256], tb[256];
    int fr, fg, fb;
    bool have;
    int cwi, chi, cstride;
    const uint16_t *cpx;
    float cw, ch, sc, ox, oy, glen;
    int32_t *colx, *colt;
    uint32_t ink;
} tc;
static uint8_t tc_scr[256][256];          /* tape_screen(a, g) */
static void tc_free(void)
{
    free(tc.shell); free(tc.gloss); free(tc.mask); free(tc.shadow); free(tc.colx); free(tc.colt);
    tc.shell = tc.gloss = tc.mask = tc.shadow = NULL; tc.colx = tc.colt = NULL;
}
/* the art read, the tint and the cover's sampling worked out */
static bool tc_begin(void)
{
    static bool scr_made;
    if (!scr_made)
    {
        for (int a = 0; a < 256; a++) for (int g = 0; g < 256; g++) tc_scr[a][g] = (uint8_t)tape_screen(a, g);
        scr_made = true;
    }
    /* the tint: multiply, half way to the cover's own colour */
    tc.ink = np_cover_ink;
    tc.fr = tc.fg = tc.fb = 255;
    if (np_cover_ink)
    {
        tc.fr = (int)(255 * (1 - TAPE_TINT) + TAPE_TINT * ((np_cover_ink >> 16) & 255));
        tc.fg = (int)(255 * (1 - TAPE_TINT) + TAPE_TINT * ((np_cover_ink >> 8) & 255));
        tc.fb = (int)(255 * (1 - TAPE_TINT) + TAPE_TINT * (np_cover_ink & 255));
    }
    for (int v = 0; v < 256; v++) { tc.tr[v] = (uint8_t)(v * tc.fr / 255); tc.tg[v] = (uint8_t)(v * tc.fg / 255); tc.tb[v] = (uint8_t)(v * tc.fb / 255); }
    /* the label's cover and sheen sampling go by row along and column across,
     * worked out once each in 1/256 pixel and 1/65536 */
    tc.have = tape_art();
    tc.cw = tc.have ? np_img.header.w : 1; tc.ch = tc.have ? np_img.header.h : 1;
    tc.sc = fmaxf(605.0f / tc.cw, 260.0f / tc.ch); tc.ox = (605.0f - tc.cw * tc.sc) / 2; tc.oy = (260.0f - tc.ch * tc.sc) / 2;
    tc.glen = 605.0f * 0.34202f + 260.0f * 0.93969f;
    tc.cwi = (int)tc.cw; tc.chi = (int)tc.ch; tc.cstride = tc.have ? (int)np_img.header.stride / 2 : 0;
    tc.cpx = tc.have ? (const uint16_t *)np_img.data : NULL;
    const int ow = TAPE_LH + 2 * TAPE_M;
    tc.colx = malloc(ow * sizeof *tc.colx); tc.colt = malloc(ow * sizeof *tc.colt);
    if (!tc.colx || !tc.colt) return false;
    for (int x = 0; x < ow; x++)           /* across: v, the cover's y, the sheen's share */
    {
        float v = (x - TAPE_M + 0.5f) / TAPE_F;
        float fy = (v - tc.oy) / tc.sc - 0.5f;
        fy = fy < 0 ? 0 : fy > tc.ch - 1 ? tc.ch - 1 : fy;
        tc.colx[x] = (int32_t)(fy * 256);
        tc.colt[x] = (int32_t)((v - 130.0f) * 0.93969f / tc.glen * 65536);
    }
    tape_made_px = tc.have ? np_img.data : NULL;
    tape_made_gen = np_art_gen;
    tape_made_ink = np_cover_ink;
    tape_made_accent = C_ACCENT;
    tape_dirty = false;
    return true;
}
/* Whole numbers and tables, not a division or a float a pixel */
static void tc_shell_rows(uint16_t *base, int y0, int y1)
{
    for (int y = y0; y < y1; y++)
    {
        const uint8_t *s = tc.shell + y * TAPE_SW * 3, *g = tc.gloss + y * TAPE_SW * 3;
        uint16_t *d = base + (TAPE_SY + y) * W + TAPE_SX;
        for (int x = 0; x < TAPE_SW; x++, s += 3, g += 3)
            d[x] = tape_565(tc_scr[tc.tr[s[0]]][g[0]], tc_scr[tc.tg[s[1]]][g[1]], tc_scr[tc.tb[s[2]]][g[2]]);
    }
}
static void tc_label_rows(uint8_t *label, int y0, int y1)
{
    const int ow = TAPE_LH + 2 * TAPE_M, oh = TAPE_LW + 2 * TAPE_M;
    uint16_t *col = (uint16_t *)label;
    uint8_t *alpha = label + ow * oh * 2;
    for (int y = y0; y < y1; y++)
    {
        int ly = y - TAPE_M;
        float u = (TAPE_LW - 1 - ly + 0.5f) / TAPE_F;
        float fx = (u - tc.ox) / tc.sc - 0.5f;
        fx = fx < 0 ? 0 : fx > tc.cw - 1 ? tc.cw - 1 : fx;
        int32_t sx = (int32_t)(fx * 256), x0 = sx >> 8, ax = sx & 255, x1 = x0 + 1 < tc.cwi ? x0 + 1 : x0;
        int32_t trow = (int32_t)(((u - 302.5f) * 0.34202f / tc.glen + 0.5f) * 65536);
        bool in_row = ly >= 0 && ly < TAPE_LW;
        for (int x = 0; x < ow; x++)
        {
            int o = y * ow + x, sh = tc.shadow[o], lx = x - TAPE_M, m = 0, r = 0, g = 0, b = 0;
            if (in_row && lx >= 0 && lx < TAPE_LH && (m = tc.mask[ly * TAPE_LH + lx]))
            {
                if (tc.have)
                {
                    const uint16_t *cpx = tc.cpx;
                    int cstride = tc.cstride;
                    int32_t sy = tc.colx[x], y0c = sy >> 8, ay = sy & 255, y1c = y0c + 1 < tc.chi ? y0c + 1 : y0c;
                    uint16_t q0 = cpx[y0c * cstride + x0], q1 = cpx[y0c * cstride + x1], q2 = cpx[y1c * cstride + x0], q3 = cpx[y1c * cstride + x1];
                    int r0 = (q0 >> 11) << 3, r1 = (q1 >> 11) << 3, r2 = (q2 >> 11) << 3, r3 = (q3 >> 11) << 3;
                    int g0 = ((q0 >> 5) & 63) << 2, g1 = ((q1 >> 5) & 63) << 2, g2 = ((q2 >> 5) & 63) << 2, g3 = ((q3 >> 5) & 63) << 2;
                    int b0 = (q0 & 31) << 3, b1 = (q1 & 31) << 3, b2 = (q2 & 31) << 3, b3 = (q3 & 31) << 3;
                    r = ((r0 * (256 - ax) + r1 * ax) * (256 - ay) + (r2 * (256 - ax) + r3 * ax) * ay) >> 16;
                    g = ((g0 * (256 - ax) + g1 * ax) * (256 - ay) + (g2 * (256 - ax) + g3 * ax) * ay) >> 16;
                    b = ((b0 * (256 - ax) + b1 * ax) * (256 - ay) + (b2 * (256 - ax) + b3 * ax) * ay) >> 16;
                }
                else { r = 0x2b; g = 0x2b; b = 0x31; }
                int32_t t = trow + tc.colt[x];     /* 0..65536 across the sheen */
                if (t < 26214)                     /* 0.4: brighter, up to a tenth, toward the start */
                {
                    int k = (int)((26214 - t) * 256 / 26214) * 26 / 256;   /* 0.10 in 1/256 */
                    r += (255 - r) * k >> 8; g += (255 - g) * k >> 8; b += (255 - b) * k >> 8;
                }
                else                               /* darker toward the end */
                {
                    int k = (int)((t - 26214) * 256 / 39322) * 26 / 256;
                    r -= r * k >> 8; g -= g * k >> 8; b -= b * k >> 8;
                }
                const uint8_t *gp = tc.gloss + ((TAPE_LY + ly - TAPE_SY) * TAPE_SW + TAPE_LX + lx - TAPE_SX) * 3;
                r = tc_scr[tape_clamp(r)][gp[0]]; g = tc_scr[tape_clamp(g)][gp[1]]; b = tc_scr[tape_clamp(b)][gp[2]];
            }
            int a = m == 255 ? 255 : m + sh * (255 - m) / 255;
            if (a <= 0) { col[o] = 0; alpha[o] = 0; continue; }
            col[o] = m == 255 ? tape_565(r, g, b) : tape_565(r * m / a, g * m / a, b * m / a);
            alpha[o] = (uint8_t)a;
        }
    }
}
/* up: the tint the reels take, the play key's colour */
static void tc_end(void)
{
    tc_free();
    tape_fr = tc.fr; tape_fg = tc.fg; tape_fb = tc.fb;
    tape_changed(&tape_base_dsc, tape_base);
    tape_changed(&tape_label_dsc, tape_label);
    tape_reels(true);                          /* the tape takes the tint too */
    lv_obj_set_style_bg_color(tape_play, lv_color_hex(tc.ink ? tc.ink : C_ACCENT), 0);
}
static bool tc_read_all(void)
{
    tc.shell = tape_read("shell", TAPE_SW * TAPE_SH * 3);
    tc.gloss = tc.shell ? tape_read("gloss", TAPE_SW * TAPE_SH * 3) : NULL;
    tc.mask = tc.gloss ? tape_read("mask", TAPE_LH * TAPE_LW) : NULL;
    tc.shadow = tc.mask ? tape_read("shadow", (TAPE_LH + 2 * TAPE_M) * (TAPE_LW + 2 * TAPE_M)) : NULL;
    return tc.shadow != NULL;
}
/* all of it at once: the first tape a session shows (nothing else to show meanwhile) */
static bool tape_compose(void)
{
    uint32_t t0 = sl_ms();
    if (!tc_read_all()) { tc_free(); return false; }
    uint32_t t1 = sl_ms();
    if (!tc_begin()) { tc_free(); return false; }
    memset(tape_base_buf, 0, W * H * 2);
    tc_shell_rows(tape_base_buf, 0, TAPE_SH);
    uint32_t t2 = sl_ms();
    tc_label_rows(tape_label_buf, 0, TAPE_LW + 2 * TAPE_M);
    uint32_t t3 = sl_ms();
    tc_end();
    sl_log("tape: composed in %lu ms (read %lu, shell %lu, label %lu)", (unsigned long)(sl_ms() - t0),
           (unsigned long)(t1 - t0), (unsigned long)(t2 - t1), (unsigned long)(t3 - t2));
    return true;
}
/* a slice a tick: the art read a file a step, then rows for TAPE_SLICE_MS, into buffers of the job's own */
#define TAPE_SLICE_MS 12
static struct { bool on; int stage, row, ticks, fd; size_t got; uint16_t *base; uint8_t *label; uint32_t t0, busy, longest; } tj = { .fd = -1 };
static void tape_job_drop(void)
{
    free(tj.base); free(tj.label);
    tj.base = NULL; tj.label = NULL;
    if (tj.fd >= 0) close(tj.fd);
    tj.fd = -1;
    tj.on = false;
    tc_free();
}
static bool tape_job_start(void)
{
    const int ow = TAPE_LH + 2 * TAPE_M, oh = TAPE_LW + 2 * TAPE_M;
    tape_job_drop();
    tj.base = malloc(W * H * 2);
    tj.label = malloc(ow * oh * 3);
    if (!tj.base || !tj.label) { tape_job_drop(); return tape_compose(); }   /* short of memory: at once, as before */
    tj.on = true; tj.stage = 0; tj.row = 0; tj.fd = -1; tj.got = 0; tj.ticks = 0; tj.t0 = sl_ms(); tj.busy = 0; tj.longest = 0;
    tape_dirty = false;                        /* a change while it runs makes it start over (tape_job_step) */
    return true;
}
static void tape_job_step(void)
{
    if (!tj.on) return;
    if (tape_dirty) { tape_job_drop(); tape_job_start(); return; }   /* the cover or its colour changed meanwhile */
    uint32_t t0 = sl_ms();
    tj.ticks++;
    while (sl_ms() - t0 < TAPE_SLICE_MS)
    {
        if (tj.stage == 0)
        {
            static const char *const name[4] = { "shell", "gloss", "mask", "shadow" };
            const size_t size[4] = { TAPE_SW * TAPE_SH * 3, TAPE_SW * TAPE_SH * 3, TAPE_LH * TAPE_LW,
                                     (TAPE_LH + 2 * TAPE_M) * (TAPE_LW + 2 * TAPE_M) };
            uint8_t **to[4] = { &tc.shell, &tc.gloss, &tc.mask, &tc.shadow };
            /* a quarter megabyte a step: a whole shell at once held the screen 55 ms */
            if (tj.fd < 0)
            {
                char path[MAX_PATH];
                snprintf(path, sizeof path, TAPE_DIR "%s.raw", name[tj.row]);
                tj.fd = open(path, O_RDONLY);
                *to[tj.row] = tj.fd >= 0 ? malloc(size[tj.row]) : NULL;
                tj.got = 0;
                if (!*to[tj.row]) { sl_log("tape: %s missing", path); tape_job_drop(); return; }
            }
            size_t want = size[tj.row] - tj.got < 256 * 1024 ? size[tj.row] - tj.got : 256 * 1024;
            ssize_t r = read(tj.fd, *to[tj.row] + tj.got, want);
            if (r <= 0) { sl_log("tape: %s unreadable", name[tj.row]); tape_job_drop(); return; }
            tj.got += (size_t)r;
            if (tj.got < size[tj.row]) break;
            close(tj.fd);
            tj.fd = -1;
            if (++tj.row == 4)
            {
                if (!tc_begin()) { tape_job_drop(); return; }
                memset(tj.base, 0, W * H * 2);
                tj.stage = 1; tj.row = 0;
            }
            break;                             /* a read is a step */
        }
        else if (tj.stage == 1)
        {
            int n = tj.row + 64 < TAPE_SH ? 64 : TAPE_SH - tj.row;
            tc_shell_rows(tj.base, tj.row, tj.row + n);
            if ((tj.row += n) == TAPE_SH) { tj.stage = 2; tj.row = 0; }
        }
        else
        {
            const int oh = TAPE_LW + 2 * TAPE_M;
            int n = tj.row + 24 < oh ? 24 : oh - tj.row;
            tc_label_rows(tj.label, tj.row, tj.row + n);
            if ((tj.row += n) == oh)
            {
                /* done: the new buffers up, the old ones given back */
                uint16_t *ob = tape_base_buf; uint8_t *ol = tape_label_buf;
                const int ow = TAPE_LH + 2 * TAPE_M;
                tape_base_buf = tj.base; tape_label_buf = tj.label;
                tj.base = NULL; tj.label = NULL;
                tape_dsc(&tape_base_dsc, tape_base_buf, W, H, LV_COLOR_FORMAT_RGB565);
                tape_dsc(&tape_label_dsc, tape_label_buf, ow, oh, LV_COLOR_FORMAT_RGB565A8);
                tc_end();
                free(ob); free(ol);
                tj.on = false;
                uint32_t d = sl_ms() - t0;
                tj.busy += d;
                if (d > tj.longest) tj.longest = d;
                sl_log("tape: composed in %lu ms over %d ticks, %lu ms of work, the longest %lu ms",
                       (unsigned long)(sl_ms() - tj.t0), tj.ticks, (unsigned long)tj.busy, (unsigned long)tj.longest);
                return;
            }
        }
    }
    uint32_t d = sl_ms() - t0;
    tj.busy += d;
    if (d > tj.longest) tj.longest = d;
}
/* the tape again: at once the first time a session shows it, else a slice at a time */
static void tape_compose_soon(void)
{
    if (tj.on) return;
    if (!tape_made_once) { if (tape_compose()) tape_made_once = true; }
    else tape_job_start();
}

/* the words and keys */
static void tape_place_lines(void)
{
    float p = tape_scrubbing ? tape_scrub_p : tape_p;
    int lit = p > 0 ? (int)ceilf(p * TAPE_LINES - 0.001f) : 0;
    for (int i = 0; i < TAPE_LINES; i++)       /* filled from the bottom */
    {
        uint32_t c = TAPE_LINES - 1 - i < lit ? 0xffffff : 0x9a9a9a;
        if (lv_obj_get_style_bg_color(tape_line[i], 0).red != ((c >> 16) & 255))
            lv_obj_set_style_bg_color(tape_line[i], lv_color_hex(c), 0);
    }
}

static void tape_time_text(void)
{
    char a[16], b[16], t[40];
    long ms = (long)((tape_scrubbing ? tape_scrub_p : tape_p) * tape_len);
    fmt_time(a, sizeof a, ms);
    fmt_time(b, sizeof b, tape_len);
    snprintf(t, sizeof t, "%s / %s", a, b);
    label_if_changed(tape_time, tape_len > 0 ? t : "");
}

static void tape_status_text(void)
{
    char b[16];
    clock_text(b, sizeof b, get_time());
    label_if_changed(tape_clock, b);
    snprintf(b, sizeof b, "%d%%", battery_level());
    label_if_changed(tape_batt, b);
}

static void tape_modes_paint(void)
{
    if (!tape) return;
    bool shuf = global_settings.playlist_shuffle;
    int rep = global_settings.repeat_mode;
    lv_image_set_src(tape_rep_ic, &tape_icon_dsc[rep == REPEAT_ONE ? TAPE_IC_REPEAT1 : TAPE_IC_REPEAT]);
    lv_obj_set_style_image_recolor(tape_shuf_ic, lv_color_hex(shuf ? TAPE_INK : TAPE_INK_DIM), 0);
    lv_obj_set_style_image_opa(tape_shuf_ic, shuf ? LV_OPA_COVER : 110, 0);
    lv_obj_set_style_image_recolor(tape_rep_ic, lv_color_hex(rep != REPEAT_OFF ? TAPE_INK : TAPE_INK_DIM), 0);
    lv_obj_set_style_image_opa(tape_rep_ic, rep != REPEAT_OFF ? LV_OPA_COVER : 110, 0);
}

static void tape_play_paint(void)
{
    if (!tape) return;
    const lv_image_dsc_t *d = &tape_icon_dsc[is_playing() ? TAPE_IC_PAUSE : TAPE_IC_PLAY];
    if (lv_image_get_src(tape_play_ic) != d) lv_image_set_src(tape_play_ic, d);
}

/* From np_update: the song's words and numbers */
static void tape_track(const struct mp3entry *id3)
{
    if (!tape || !id3) return;
    char tb[200], ib[32];
    label_if_changed(tape_title, track_title(id3, tb, sizeof tb));
    label_if_changed(tape_artist, track_artist(id3));
    const char *al = track_album(id3);
    if (strcmp(lv_label_get_text(tape_album), al))
    {
        /* its own width, up to its room: a dotted label needs one */
        int w = lv_text_get_width(al, strlen(al), &ss_regular_16, 0), most = (int)lroundf(170 * TAPE_F);
        lv_obj_set_width(tape_album, w < most ? w + 1 : most);
        lv_label_set_text(tape_album, al);
    }
    int i = playlist_get_display_index(), n = playlist_amount();
    if (n > 0) snprintf(ib, sizeof ib, "%d / %d", i, n); else ib[0] = '\0';
    label_if_changed(tape_index, ib);
}

/* touch */
static void tape_key_cb(lv_event_t *e)
{
    switch ((intptr_t)lv_event_get_user_data(e))
    {
        case 0: toggle_play(); tape_play_paint(); break;
        case 1: if (np_book) np_book_skip(1); else np_skip(1); break;
        case 2: if (np_book) np_book_skip(-1); else np_skip(-1); break;
        case 3: np_cycle_shuffle(); tape_modes_paint(); break;
        case 4: np_cycle_repeat(); tape_modes_paint(); break;
        case 5: if (np_love_track >= 0) acts_open_np(np_love_track); break;
        case 6:                                   /* the words: Now Playing's own, the tape put away */
            tape_lyrics_up = true;
            tape_stock_show(true);
            if (!lyr.n) lyr_fetch(); else { lyr_want = true; lyr_show(true); }
            break;
    }
}

static float tape_line_y(int i) { return tape_dy_(302.4f) + i * 8.0f * TAPE_S; }
static void tape_scrub_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;
    if (!in || tape_len <= 0) return;
    lv_indev_get_point(in, &pt);
    float top = tape_line_y(0), bot = tape_line_y(TAPE_LINES - 1) + 2 * TAPE_S;
    float p = (bot - pt.y) / (bot - top);
    p = p < 0 ? 0 : p > 1 ? 1 : p;
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING)
    {
        tape_scrubbing = true;
        tape_scrub_p = p;
        tape_place_lines();
        tape_time_text();
        tape_reels(false);
    }
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST)
    {
        struct mp3entry *id3 = audio_current_track();
        if (tape_scrubbing && c == LV_EVENT_RELEASED && id3 && id3->length)
        {
            long cs, cl;
            cue_now(id3, &cs, &cl);
            if (!(audio_status() & AUDIO_STATUS_PAUSE)) audio_pre_ff_rewind();
            audio_ff_rewind(cs + (long)(tape_scrub_p * cl));
            tape_p = tape_scrub_p;
        }
        tape_scrubbing = false;
    }
}

static lv_obj_t *tape_hit(int x, int y, int w, int h, intptr_t key)
{
    lv_obj_t *o = box(tape);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    on_click(o, tape_key_cb, (void *)key);
    return o;
}

/* building */
static lv_obj_t *tape_text(lv_obj_t *parent, const lv_font_t *f, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(f));   /* one line, dotted at its end */
    return l;
}
static lv_obj_t *tape_icon(lv_obj_t *parent, int ic, int cell_w, int cell_h)
{
    lv_obj_t *cell = box(parent);
    lv_obj_set_size(cell, cell_w, cell_h);
    lv_obj_t *im = lv_image_create(cell);
    lv_image_set_src(im, &tape_icon_dsc[ic]);
    lv_obj_set_style_image_recolor(im, lv_color_hex(TAPE_INK), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_center(im);
    return im;
}
/* A box on the label, laid out the right way up from (u, v) on it, then
 * turned a quarter to the left about its corner */
static lv_obj_t *tape_strip(float u, float v, int w, int h)
{
    lv_obj_t *s = box(tape);
    lv_obj_set_size(s, w, h);
    lv_obj_set_pos(s, TAPE_LX + (int)lroundf(v), TAPE_LY + TAPE_LW - 1 - (int)lroundf(u));
    lv_obj_set_style_transform_pivot_x(s, 0, 0);
    lv_obj_set_style_transform_pivot_y(s, 0, 0);
    lv_obj_set_style_transform_rotation(s, -900, 0);
    lv_obj_set_style_bg_color(s, lv_color_hex(TAPE_CREAM), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return s;
}

static void tape_free(void)
{
    if (tape_timer) { lv_timer_delete(tape_timer); tape_timer = NULL; }
    if (tape) { lv_obj_delete(tape); tape = NULL; }
    free(tape_base_buf); tape_base_buf = NULL;
    free(tape_label_buf); tape_label_buf = NULL;
    free(tape_hub_buf); tape_hub_buf = NULL;
    free(tape_gear_buf); tape_gear_buf = NULL;
    for (int k = 0; k < 2; k++) { free(tape_disc_buf[k]); tape_disc_buf[k] = NULL; tape_r[k] = -1; }
    for (int i = 0; i < TAPE_IC_N; i++) { free(tape_icon_buf[i]); tape_icon_buf[i] = NULL; }
    free(tape_dq); tape_dq = NULL;
    tape_job_drop();
    tape_made_once = false;
    tape_dirty = true;
}

static void tape_tick(lv_timer_t *t);
static bool tape_build(void)
{
    const int ow = TAPE_LH + 2 * TAPE_M, oh = TAPE_LW + 2 * TAPE_M;
    tape_base_buf = malloc(W * H * 2);
    tape_label_buf = malloc(ow * oh * 3);
    tape_disc_buf[0] = malloc(TAPE_DISC * TAPE_DISC * 3);
    tape_disc_buf[1] = malloc(TAPE_DISC * TAPE_DISC * 3);
    tape_hub_buf = tape_read("hub", TAPE_HUB * TAPE_HUB * 4);
    tape_gear_buf = malloc(TAPE_GEAR * TAPE_GEAR * 4);
    bool ok = tape_base_buf && tape_label_buf && tape_disc_buf[0] && tape_disc_buf[1] && tape_hub_buf && tape_gear_buf;
    for (int i = 0; ok && i < TAPE_IC_N; i++)
        ok = (tape_icon_buf[i] = tape_read(tape_icon_name[i], tape_icon_size[i] * tape_icon_size[i])) != NULL;
    if (!ok) { tape_free(); return false; }
    memset(tape_base_buf, 0, W * H * 2);
    memset(tape_label_buf, 0, ow * oh * 3);
    tape_dsc(&tape_base_dsc, tape_base_buf, W, H, LV_COLOR_FORMAT_RGB565);
    tape_dsc(&tape_label_dsc, tape_label_buf, ow, oh, LV_COLOR_FORMAT_RGB565A8);
    /* the gear lifted out of the hub: it turns, the ring round it stays */
    for (int y = 0; y < TAPE_HUB; y++)
        for (int x = 0; x < TAPE_HUB; x++)
        {
            float dx = x + 0.5f - TAPE_HUB / 2.0f, dy = y + 0.5f - TAPE_HUB / 2.0f, r = sqrtf(dx * dx + dy * dy);
            uint8_t *h = tape_hub_buf + (y * TAPE_HUB + x) * 4;
            int gx = x - (TAPE_HUB - TAPE_GEAR) / 2, gy = y - (TAPE_HUB - TAPE_GEAR) / 2;
            float in = TAPE_GEAR / 2.0f - 0.5f - r;          /* 1 inside, 0 outside, a pixel between */
            in = in < 0 ? 0 : in > 1 ? 1 : in;
            if (gx >= 0 && gx < TAPE_GEAR && gy >= 0 && gy < TAPE_GEAR)
            {
                uint8_t *g = tape_gear_buf + (gy * TAPE_GEAR + gx) * 4;
                memcpy(g, h, 3);
                g[3] = (uint8_t)(h[3] * in);
            }
            h[3] = (uint8_t)(h[3] * (1 - in * 0.999f));
        }
    tape_dsc(&tape_hub_dsc, tape_hub_buf, TAPE_HUB, TAPE_HUB, LV_COLOR_FORMAT_ARGB8888);
    tape_dsc(&tape_gear_dsc, tape_gear_buf, TAPE_GEAR, TAPE_GEAR, LV_COLOR_FORMAT_ARGB8888);
    for (int k = 0; k < 2; k++) tape_dsc(&tape_disc_dsc[k], tape_disc_buf[k], TAPE_DISC, TAPE_DISC, LV_COLOR_FORMAT_RGB565A8);
    for (int i = 0; i < TAPE_IC_N; i++) tape_dsc(&tape_icon_dsc[i], tape_icon_buf[i], tape_icon_size[i], tape_icon_size[i], LV_COLOR_FORMAT_A8);

    tape = box(np);
    lv_obj_set_size(tape, W, H);
    tape_base = lv_image_create(tape);
    lv_image_set_src(tape_base, &tape_base_dsc);
    lv_obj_remove_flag(tape_base, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < 2; k++)
    {
        int cx = (int)lroundf(tape_hub_x()), cy = (int)lroundf(tape_hub_y(k));
        tape_disc[k] = lv_image_create(tape);
        lv_obj_set_pos(tape_disc[k], cx - TAPE_DISC / 2, cy - TAPE_DISC / 2);
        lv_obj_remove_flag(tape_disc[k], LV_OBJ_FLAG_CLICKABLE);
        tape_hub[k] = lv_image_create(tape);
        lv_image_set_src(tape_hub[k], &tape_hub_dsc);
        lv_obj_set_pos(tape_hub[k], cx - TAPE_HUB / 2, cy - TAPE_HUB / 2);
        lv_obj_remove_flag(tape_hub[k], LV_OBJ_FLAG_CLICKABLE);
        tape_gear[k] = lv_image_create(tape);
        lv_image_set_src(tape_gear[k], &tape_gear_dsc);
        lv_obj_set_pos(tape_gear[k], cx - TAPE_GEAR / 2, cy - TAPE_GEAR / 2);
        lv_image_set_pivot(tape_gear[k], TAPE_GEAR / 2, TAPE_GEAR / 2);
        lv_obj_remove_flag(tape_gear[k], LV_OBJ_FLAG_CLICKABLE);
    }
    tape_label = lv_image_create(tape);
    lv_obj_set_pos(tape_label, TAPE_LX - TAPE_M, TAPE_LY - TAPE_M);
    lv_obj_remove_flag(tape_label, LV_OBJ_FLAG_CLICKABLE);

    /* the title strip: play, the title, the album and its place, the battery and clock */
    float tu = 22 * TAPE_F, tv = 10 * TAPE_F;
    int tw = TAPE_LW - 2 * (int)lroundf(tu), th = (int)lroundf(54 * TAPE_F);
    tape_title_box = tape_strip(tu, tv, tw, th);
    lv_obj_set_style_pad_hor(tape_title_box, (int)lroundf(12 * TAPE_F), 0);
    lv_obj_set_style_pad_column(tape_title_box, (int)lroundf(10 * TAPE_F), 0);
    tape_play = box(tape_title_box);
    lv_obj_set_size(tape_play, (int)lroundf(36 * TAPE_F), (int)lroundf(36 * TAPE_F));
    lv_obj_set_style_radius(tape_play, (int)lroundf(3 * TAPE_F), 0);
    lv_obj_set_style_bg_opa(tape_play, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tape_play, lv_color_hex(C_ACCENT), 0);
    tape_play_ic = lv_image_create(tape_play);
    lv_image_set_src(tape_play_ic, &tape_icon_dsc[TAPE_IC_PLAY]);
    lv_obj_set_style_image_recolor(tape_play_ic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(tape_play_ic, LV_OPA_COVER, 0);
    lv_obj_center(tape_play_ic);
    tape_title = tape_text(tape_title_box, &ss_semibold_26, TAPE_INK);
    lv_obj_set_flex_grow(tape_title, 1);
    lv_obj_t *side = box(tape_title_box);
    lv_obj_set_size(side, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(side, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    tape_album = tape_text(side, &ss_regular_16, TAPE_INK_DIM);
    lv_obj_set_style_max_width(tape_album, (int)lroundf(170 * TAPE_F), 0);
    tape_index = tape_text(side, &ss_regular_16, TAPE_INK_DIM);
    lv_obj_t *rule = box(tape_title_box);
    lv_obj_set_size(rule, 1, (int)lroundf(30 * TAPE_F));
    lv_obj_set_style_bg_color(rule, lv_color_hex(TAPE_INK_DIM), 0);
    lv_obj_set_style_bg_opa(rule, 140, 0);
    lv_obj_t *now = box(tape_title_box);
    lv_obj_set_size(now, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(now, LV_FLEX_FLOW_COLUMN);
    tape_batt = tape_text(now, &ss_regular_16, TAPE_INK_DIM);
    tape_clock = tape_text(now, &ss_regular_16, TAPE_INK_DIM);
    lv_label_set_long_mode(tape_batt, LV_LABEL_LONG_CLIP);
    lv_label_set_long_mode(tape_clock, LV_LABEL_LONG_CLIP);

    /* the artist strip: shuffle and the words, the artist, the time, the menu and repeat */
    float au = 44 * TAPE_F, av = 216 * TAPE_F;
    int aw = TAPE_LW - (int)lroundf(au) - (int)lroundf(32 * TAPE_F), ah = (int)lroundf(34 * TAPE_F);
    int cell = (int)lroundf(30 * TAPE_F), pad = (int)lroundf(6 * TAPE_F), gap = (int)lroundf(4 * TAPE_F);
    tape_artist_box = tape_strip(au, av, aw, ah);
    lv_obj_set_style_pad_hor(tape_artist_box, pad, 0);
    lv_obj_set_style_pad_column(tape_artist_box, gap, 0);
    tape_shuf_ic = tape_icon(tape_artist_box, TAPE_IC_SHUFFLE, cell, ah);
    tape_icon(tape_artist_box, TAPE_IC_LYRICS, cell, ah);
    tape_artist = tape_text(tape_artist_box, &ss_regular_21, TAPE_INK);
    lv_obj_set_style_pad_left(tape_artist, (int)lroundf(14 * TAPE_F), 0);
    lv_obj_set_flex_grow(tape_artist, 1);
    tape_time = tape_text(tape_artist_box, &ss_regular_16, TAPE_INK_DIM);
    lv_label_set_long_mode(tape_time, LV_LABEL_LONG_CLIP);
    lv_obj_t *sp = box(tape_artist_box);
    lv_obj_set_size(sp, (int)lroundf(18 * TAPE_F), 1);
    tape_icon(tape_artist_box, TAPE_IC_MORE, cell, ah);
    tape_rep_ic = tape_icon(tape_artist_box, TAPE_IC_REPEAT, cell, ah);

    /* ten lines between the reels: the song */
    for (int i = 0; i < TAPE_LINES; i++)
    {
        tape_line[i] = box(tape);
        lv_obj_set_pos(tape_line[i], (int)lroundf(tape_dx_(209.7f)), (int)lroundf(tape_line_y(i)));
        lv_obj_set_size(tape_line[i], (int)lroundf(32 * TAPE_S), 2);
        lv_obj_set_style_bg_color(tape_line[i], lv_color_hex(0x9a9a9a), 0);
        lv_obj_set_style_bg_opa(tape_line[i], LV_OPA_COVER, 0);
    }

    /* the keys, nothing drawn: the reels, then what is printed on the label over them */
    int rr = (int)lroundf(82 * TAPE_S);
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *h = tape_hit((int)lroundf(tape_hub_x()) - rr, (int)lroundf(tape_hub_y(k)) - rr, 2 * rr, 2 * rr, k ? 2 : 1);
        lv_obj_set_style_radius(h, LV_RADIUS_CIRCLE, 0);
        lv_obj_add_flag(h, LV_OBJ_FLAG_ADV_HITTEST);
    }
    lv_obj_t *sc = box(tape);                  /* the lines take a finger: no sheet pull, no back-swipe */
    lv_obj_set_pos(sc, (int)lroundf(tape_dx_(168)), (int)lroundf(tape_dy_(296)));
    lv_obj_set_size(sc, (int)lroundf(116 * TAPE_S), (int)lroundf(88 * TAPE_S));
    lv_obj_add_flag(sc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);
    lv_obj_remove_flag(sc, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(sc, tape_scrub_cb, LV_EVENT_ALL, NULL);
    /* the title strip plays and pauses */
    tape_hit(TAPE_LX + (int)lroundf(tv), TAPE_LY + TAPE_LW - (int)lroundf(tu) - tw, th, tw, 0);
    /* the artist strip's icons, each a 48 px key */
    int ax = TAPE_LX + (int)lroundf(av) + ah / 2, base = TAPE_LY + TAPE_LW - 1 - (int)lroundf(au);
    int at[4] = { pad + cell / 2, pad + cell + gap + cell / 2, aw - pad - cell - gap - cell / 2, aw - pad - cell / 2 };
    intptr_t keys[4] = { 3, 6, 5, 4 };
    for (int i = 0; i < 4; i++) tape_hit(ax - 24, base - at[i] - 24, 48, 48, keys[i]);

    tape_modes_paint();
    tape_play_paint();
    tape_status_text();
    tape_last_ms = sl_ms();
    tape_timer = lv_timer_create(tape_tick, 50, NULL);   /* the gears at 20 a second */
    return true;
}

/* Now Playing's own, put away while the tape covers it (or back) */
static void tape_stock_show(bool on)
{
    if (on)
    {
        for (int i = 0; i < tape_stock_n; i++) lv_obj_remove_flag(tape_stock[i], LV_OBJ_FLAG_HIDDEN);
        tape_stock_n = 0;
        if (tape) lv_obj_add_flag(tape, LV_OBJ_FLAG_HIDDEN);
        if (np_glow_owed) { np_glow_owed = false; np_glow_refresh(true); }   /* the glass, now it shows */
        nps_track_changed();                 /* and the next cover, for a swipe */
        return;
    }
    if (!tape) return;
    lv_obj_remove_flag(tape, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(tape);
    for (uint32_t i = 0; i < lv_obj_get_child_count(np) && tape_stock_n < TAPE_STOCK_MAX; i++)
    {
        lv_obj_t *c = lv_obj_get_child(np, i);
        if (c == tape || c == vnl_btn || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        tape_stock[tape_stock_n++] = c;
    }
    if (vnl_btn) lv_obj_move_foreground(vnl_btn);   /* the button stays, over the tape: pressed again, the cover comes back */
}

/* the style picked, or Now Playing opened: built on first use (2 MB) */
static void tape_apply(void)
{
    if (tape_on())
    {
        if (!tape && !tape_build())
        {
            global_settings.sloppy_np_vinyl = 0;
            vnl_btn_style();
            toast_warn("The tape's pictures aren't on the card. Copy the .rockbox folder from the download again");
            return;
        }
        if (tape_dirty && !tape_opening) tape_compose_soon();   /* opening: once, with the new song's cover (made twice, 300 ms) */
        if (!tape_lyrics_up) tape_stock_show(false);
    }
    else if (tape)
    {
        tape_stock_show(true);
        tape_free();
    }
}

/* From lyr_show: the words put away, the tape comes back */
static void tape_lyrics_changed(bool on)
{
    if (on || !tape_lyrics_up) return;
    tape_lyrics_up = false;
    if (tape_on() && tape) tape_stock_show(false);
}

/* From np_update: a new song (or its cover come in). The same cover and
 * colours make the same tape, so reopening Now Playing on its song keeps it. */
static void tape_track_changed(void)
{
    const void *px = tape_art() ? np_img.data : NULL;
    if (px != tape_made_px || (px && np_art_gen != tape_made_gen) || np_cover_ink != tape_made_ink ||
        C_ACCENT != tape_made_accent) tape_dirty = true;
}

/* From np_update: where the song is */
static void tape_progress(unsigned long elapsed, long length)
{
    if (!tape) return;
    if (tape_dirty && np_open) tape_compose_soon();
    tape_len = length;
    tape_p = length > 0 ? (float)elapsed / length : 0;
    if (tape_p > 1) tape_p = 1;
    if (!tape_scrubbing)
    {
        tape_place_lines();
        tape_time_text();
        tape_reels(false);
    }
    tape_track(audio_current_track());
    tape_play_paint();
}

static void tape_tick(lv_timer_t *t)
{
    (void)t;
    if (!tape || !np_open || lv_obj_has_flag(tape, LV_OBJ_FLAG_HIDDEN)) { tape_last_ms = sl_ms(); return; }
    tape_job_step();
    uint32_t now = sl_ms(), dt = now - tape_last_ms;
    tape_last_ms = now;
    if (is_playing() && !tape_scrubbing)
    {
        tape_angle = (tape_angle + (int32_t)(dt * 3600 / TAPE_SPIN_MS)) % 3600;
        for (int k = 0; k < 2; k++) lv_image_set_rotation(tape_gear[k], tape_angle);
    }
    static uint32_t status_at;
    if (now - status_at >= 1000) { status_at = now; tape_status_text(); }
}
