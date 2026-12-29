/* GabagoolOS boot menu for the HiBy R1 bootloader.
 *
 * The whole screen is drawn into one RGB565 frame here, in plain C, and the
 * caller blits it: anti-aliased cards and text without a font engine, and the
 * same code renders a preview off the device (bootloader/boot-menu-preview.c).
 * Text and icons are 4-bit alpha masks from sloppy_boot_art.h; names that
 * come from the card are set from its glyph tables (sb_text). */
#include "sloppy_boot_art.h"

#define SB_W 480
#define SB_H 800

struct sb_rgb { unsigned char r, g, b; };
static fb_data sb_frame[SB_W * SB_H];

static const struct sb_rgb sb_bg      = { 0x0c, 0x0c, 0x10 };
static const struct sb_rgb sb_card    = { 0x1a, 0x1a, 0x21 };
static const struct sb_rgb sb_white   = { 0xf4, 0xf4, 0xf6 };
static const struct sb_rgb sb_sub     = { 0x9c, 0x9c, 0xa6 };
static const struct sb_rgb sb_muted   = { 0x6f, 0x6f, 0x7a };
static const struct sb_rgb sb_ink     = { 0x12, 0x12, 0x16 };
static const struct sb_rgb sb_soft    = { 0xc9, 0xc9, 0xd2 };
static const struct sb_rgb sb_cream   = { 0xf1, 0xe8, 0xd8 };   /* the lettering: the splash's cream, quieter */
static const struct sb_rgb sb_warm    = { 0xa8, 0xa1, 0x97 };   /* its second line, further back */
static struct sb_rgb sb_accent        = { 0xf1, 0xce, 0x62 };   /* until the card says: the yellow of GabagoolOS's accent presets */

static struct sb_rgb sb_mix(struct sb_rgb a, struct sb_rgb b, int t)   /* t: 0..255 of b */
{
    struct sb_rgb c = { (unsigned char)(a.r + (b.r - a.r) * t / 255),
                        (unsigned char)(a.g + (b.g - a.g) * t / 255),
                        (unsigned char)(a.b + (b.b - a.b) * t / 255) };
    return c;
}

static fb_data sb_pack(struct sb_rgb c) { return FB_RGBPACK(c.r, c.g, c.b); }

static void sb_fill(int x, int y, int w, int h, struct sb_rgb c)
{
    fb_data p = sb_pack(c);
    for (int j = y; j < y + h; j++)
        if (j >= 0 && j < SB_H)
            for (int i = x; i < x + w; i++)
                if (i >= 0 && i < SB_W) sb_frame[j * SB_W + i] = p;
}

/* Rounded rectangle; corner pixels are 4x4 supersampled against bg. */
static void sb_round(int x, int y, int w, int h, int r, struct sb_rgb c, struct sb_rgb bg)
{
    sb_fill(x + r, y, w - 2 * r, h, c);
    sb_fill(x, y + r, r, h - 2 * r, c);
    sb_fill(x + w - r, y + r, r, h - 2 * r, c);
    for (int j = 0; j < r; j++)
        for (int i = 0; i < r; i++)
        {
            int in = 0;                       /* subsamples inside the arc */
            for (int sj = 0; sj < 4; sj++)
                for (int si = 0; si < 4; si++)
                {
                    int dx = (r * 8) - (i * 8 + si * 2 + 1);
                    int dy = (r * 8) - (j * 8 + sj * 2 + 1);
                    in += dx * dx + dy * dy <= r * r * 64;
                }
            fb_data p = sb_pack(sb_mix(bg, c, in * 255 / 16));
            sb_frame[(y + j) * SB_W + x + i] = p;
            sb_frame[(y + j) * SB_W + x + w - 1 - i] = p;
            sb_frame[(y + h - 1 - j) * SB_W + x + i] = p;
            sb_frame[(y + h - 1 - j) * SB_W + x + w - 1 - i] = p;
        }
}

/* A mask in fg over a solid bg. */
static void sb_mask(const struct sb_mask *m, int x, int y, struct sb_rgb fg, struct sb_rgb bg)
{
    int stride = (m->w + 1) / 2;
    for (int j = 0; j < m->h; j++)
    {
        if (y + j < 0 || y + j >= SB_H) continue;
        for (int i = 0; i < m->w; i++)
        {
            unsigned char b = m->a[j * stride + i / 2];
            int a = i % 2 ? b & 15 : b >> 4;
            if (a && x + i >= 0 && x + i < SB_W)
                sb_frame[(y + j) * SB_W + x + i] = sb_pack(sb_mix(bg, fg, a * 17));
        }
    }
}

/* The table has printable ASCII, Latin-1 and the ellipsis, in that order. */
static const struct sb_glyph *sb_glyph_of(const struct sb_font *f, unsigned c)
{
    int i = c >= 32 && c <= 126 ? (int)c - 32 : c >= 160 && c <= 255 ? (int)c - 160 + 95 :
            c == 0x2026 ? 191 : -1;
    return i >= 0 && i < f->n ? &f->g[i] : NULL;
}

/* The next character of a UTF-8 string; 0xfffd for bytes that aren't one. */
static unsigned sb_utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    int more = c < 0x80 ? 0 : c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : -1;
    if (more > 0)
    {
        c &= 0x3f >> more;
        for (; more > 0 && (*p & 0xc0) == 0x80; more--)
            c = c << 6 | (*p++ & 0x3f);
    }
    *s = (const char *)p;
    return more ? 0xfffd : c;
}

/* A line of text from the glyph tables, in fg over a solid bg, and its width
 * in pixels. Characters the table lacks are left out; a line wider than maxw
 * ends in an ellipsis. draw false only measures. */
static int sb_text(const struct sb_font *f, const char *s, int x, int y, int maxw,
                   struct sb_rgb fg, struct sb_rgb bg, bool draw)
{
    const struct sb_glyph *dots = sb_glyph_of(f, 0x2026), *g;
    const char *q = s, *fit = s;      /* where the text stops if it has to be cut */
    int pen = 0;
    while (*q)
    {
        if (!(g = sb_glyph_of(f, sb_utf8(&q)))) continue;
        pen += g->adv16;
        if (g->w && pen + dots->adv16 <= maxw * 16) fit = q;
    }
    bool cut = pen > maxw * 16;
    pen = 0;
    for (q = s; cut ? q != fit : *q != '\0'; )
    {
        if (!(g = sb_glyph_of(f, sb_utf8(&q)))) continue;
        if (draw && g->w)
        {
            struct sb_mask m = { g->w, f->h, g->a };
            sb_mask(&m, x + (pen + 8) / 16 - SB_GLYPH_PAD, y, fg, bg);
        }
        pen += g->adv16;
    }
    if (cut)
    {
        if (draw)
        {
            struct sb_mask m = { dots->w, f->h, dots->a };
            sb_mask(&m, x + (pen + 8) / 16 - SB_GLYPH_PAD, y, fg, bg);
        }
        pen += dots->adv16;
    }
    return (pen + 15) / 16;
}

/* The player's own accent ("sloppy accent color" in config.cfg, 0xRRGGBB),
 * so the menu looks like the GabagoolOS it starts. */
static void sb_load_accent(const char *cfg)
{
    static char buf[8192];
    int fd = open(cfg, O_RDONLY);
    if (fd < 0) return;
    int n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return;
    buf[n] = '\0';
    const char *key = "sloppy accent color:";
    char *p = strstr(buf, key);
    if (!p) return;
    long v = strtol(p + strlen(key), NULL, 10);
    if (v <= 0 || v > 0xffffff) return;
    struct sb_rgb c = { (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v };
    sb_accent = c;
}

/* A card with a thin accent line just outside it: the chosen one. */
static void sb_ring(int x, int y, int w, int h, int r, struct sb_rgb fill, struct sb_rgb bg)
{
    const int t = 2, R = r + t, x0 = x - t, y0 = y - t, W = w + 2 * t, H = h + 2 * t;
    sb_fill(x + r, y0, w - 2 * r, H, sb_accent);
    sb_fill(x0, y + r, W, h - 2 * r, sb_accent);
    sb_fill(x + r, y, w - 2 * r, h, fill);
    sb_fill(x, y + r, w, h - 2 * r, fill);
    for (int j = 0; j < R; j++)
        for (int i = 0; i < R; i++)
        {
            int out = 0, in = 0;              /* subsamples inside each arc */
            for (int sj = 0; sj < 4; sj++)
                for (int si = 0; si < 4; si++)
                {
                    int dx = (R * 8) - (i * 8 + si * 2 + 1);
                    int dy = (R * 8) - (j * 8 + sj * 2 + 1);
                    out += dx * dx + dy * dy <= R * R * 64;
                    in += dx * dx + dy * dy <= r * r * 64;
                }
            fb_data p = sb_pack(sb_mix(sb_mix(bg, sb_accent, out * 255 / 16), fill, in * 255 / 16));
            sb_frame[(y0 + j) * SB_W + x0 + i] = p;
            sb_frame[(y0 + j) * SB_W + x0 + W - 1 - i] = p;
            sb_frame[(y0 + H - 1 - j) * SB_W + x0 + i] = p;
            sb_frame[(y0 + H - 1 - j) * SB_W + x0 + W - 1 - i] = p;
        }
}

/* The launcher's screens are lists of rows: what to start, the other OSes on
 * the card, the tools. A row is tapped, or chosen with the buttons. */
enum { SB_MAIN, SB_OTHERS, SB_TOOLLIST };
struct sb_item { const struct sb_mask *icon, *title, *sub; const char *text; };
struct sb_hit { short x, y, w, h; };
#define SB_ITEMS 8
/* what sb_draw_menu last drew: the screen, its rows, the chosen one, and
 * where each row is for a finger */
static struct sb_hit sb_hits[SB_ITEMS];
static int sb_scr, sb_n, sb_sel;

/* The row at a point of the screen, -1 when it is on none. */
static int sb_hit_at(int x, int y)
{
    for (int k = 0; k < sb_n; k++)
        if (x >= sb_hits[k].x && x < sb_hits[k].x + sb_hits[k].w &&
            y >= sb_hits[k].y && y < sb_hits[k].y + sb_hits[k].h)
            return k;
    return -1;
}

#define SB_CARD_X 24
#define SB_CARD_W (SB_W - 2 * SB_CARD_X)
#define SB_ROW_X 36
#define SB_ROW_W (SB_W - 2 * SB_ROW_X)

/* The lettering, a gap and the rows sit together in the middle of the
 * screen above the line at its foot. foot: a line under the rows (the
 * tools' version), or NULL */
static void sb_draw_menu(int scr, const struct sb_item *it, int n, int sel, const char *foot)
{
    bool small = scr == SB_TOOLLIST;
    int h = small ? 50 : 84, gap = small ? 8 : 12, r = small ? 16 : 22;
    int head = scr == SB_MAIN ? sb_l_gab.h + 6 + sb_l_lau.h : sb_l_other.h;

    if (n > SB_ITEMS) n = SB_ITEMS;
    int y0 = (724 - (head + 44 + n * (h + gap) - gap)) / 2 + 8;
    sb_fill(0, 0, SB_W, SB_H, sb_bg);
    if (scr == SB_MAIN)
    {
        sb_mask(&sb_l_gab, (SB_W - sb_l_gab.w) / 2, y0, sb_cream, sb_bg);
        sb_mask(&sb_l_lau, (SB_W - sb_l_lau.w) / 2, y0 + sb_l_gab.h + 6, sb_warm, sb_bg);
    }
    else
    {
        const struct sb_mask *t = small ? &sb_l_tools : &sb_l_other;
        sb_mask(t, (SB_W - t->w) / 2, y0, sb_cream, sb_bg);
    }
    y0 += head + 44;

    for (int k = 0; k < n; k++)
    {
        bool on = k == sel, two = it[k].sub != NULL;
        int y = y0 + k * (h + gap), x = SB_ROW_X + 24;
        struct sb_hit hit = { SB_ROW_X, (short)(y - gap / 2), SB_ROW_W, (short)(h + gap) };
        sb_hits[k] = hit;
        if (on) sb_ring(SB_ROW_X, y, SB_ROW_W, h, r, sb_card, sb_bg);
        else sb_round(SB_ROW_X, y, SB_ROW_W, h, r, sb_card, sb_bg);
        if (it[k].icon)
        {
            sb_mask(it[k].icon, x, y + (h - it[k].icon->h) / 2, on ? sb_accent : sb_soft, sb_card);
            x += it[k].icon->w + 22;
        }
        int th = it[k].title ? it[k].title->h : sb_f_title.h;
        int ty = y + (h - (two ? th + 21 : th)) / 2 - (two ? 1 : 0);
        if (it[k].title)
            sb_mask(it[k].title, x, ty, sb_white, sb_card);
        else
            sb_text(&sb_f_title, it[k].text, x + 1, ty, SB_ROW_X + SB_ROW_W - 50 - x,
                    sb_white, sb_card, true);
        if (two)
            sb_mask(it[k].sub, x + 1, ty + th - 5, sb_sub, sb_card);
        if (!small && it[k].icon != &sb_i_back)
            sb_mask(&sb_i_go, SB_ROW_X + SB_ROW_W - 40, y + (h - sb_i_go.h) / 2,
                    on ? sb_accent : sb_muted, sb_card);
    }
    if (foot)
    {
        int w = sb_text(&sb_f_small, foot, 0, 0, SB_ROW_W, sb_muted, sb_bg, false);
        sb_text(&sb_f_small, foot, (SB_W - w) / 2, y0 + n * (h + gap) + 4, SB_ROW_W, sb_muted, sb_bg, true);
    }
    sb_mask(&sb_hint, (SB_W - sb_hint.w) / 2, 752, sb_muted, sb_bg);
    sb_scr = scr;
    sb_n = n;
    sb_sel = sel;
}

/* The first screen. Indexes are the bootloader's boot_mode; SB_OTHER is the
 * row that opens the list of other OSes, there only when the card has some. */
enum { SB_SLOPPY, SB_TOOLS, SB_HIBY, SB_OTHER };
static const struct sb_item sb_rows[4] = {
    [SB_SLOPPY] = { &sb_i_sloppy, &sb_t_sloppy, &sb_s_sloppy, NULL },
    [SB_TOOLS]  = { &sb_i_tools,  &sb_t_tools,  &sb_s_tools,  NULL },
    [SB_HIBY]   = { &sb_i_hiby,   &sb_t_hiby,   &sb_s_hiby,   NULL },
    [SB_OTHER]  = { &sb_i_other,  &sb_t_other,  NULL,         NULL },
};
/* screen order: GabagoolOS, HiBy Player, Tools (Volume Down walks down it),
 * and with other OSes on the card, their row before Tools */
static const int sb_order[3] = { SB_SLOPPY, SB_HIBY, SB_TOOLS };
static const int sb_order4[4] = { SB_SLOPPY, SB_HIBY, SB_OTHER, SB_TOOLS };

/* sel: boot_mode index; others: how many other OSes the card has, 0 to 3 */
static void sb_draw_main(int sel, int others)
{
    static const struct sb_mask *const count[3] = { &sb_s_other1, &sb_s_other2, &sb_s_other3 };
    const int *order = others ? sb_order4 : sb_order, n = others ? 4 : 3;
    struct sb_item it[4];
    int at = 0;
    for (int k = 0; k < n; k++)
    {
        it[k] = sb_rows[order[k]];
        if (order[k] == SB_OTHER) it[k].sub = count[others > 3 ? 2 : others - 1];
        if (order[k] == sel) at = k;
    }
    sb_draw_menu(SB_MAIN, it, n, at, NULL);
}

/* The other OSes by the names of their folders, then Back. */
static void sb_draw_others(const char *const names[], int n, int sel)
{
    struct sb_item it[4];
    if (n > 3) n = 3;
    for (int k = 0; k < n; k++)
    {
        struct sb_item os = { &sb_i_other, NULL, NULL, names[k] };
        it[k] = os;
    }
    struct sb_item back = { &sb_i_back, &sb_t_back, NULL, NULL };
    it[n] = back;
    sb_draw_menu(SB_OTHERS, it, n + 1, sel, NULL);
}

/* The tools, in the order hibyos_linux.c acts on them. */
#define SB_TOOL_ROWS 8
static void sb_draw_tools(int sel, const char *foot)
{
    static const struct sb_mask *const label[SB_TOOL_ROWS] = {
        &sb_tl0, &sb_tl1, &sb_tl2, &sb_tl3, &sb_tl4, &sb_tl5, &sb_tl6, &sb_tl7 };
    struct sb_item it[SB_TOOL_ROWS];
    for (int k = 0; k < SB_TOOL_ROWS; k++)
    {
        struct sb_item row = { NULL, label[k], NULL, NULL };
        it[k] = row;
    }
    sb_draw_menu(SB_TOOLLIST, it, SB_TOOL_ROWS, sel, foot);
}

/* The card screen. bad: the files are there but GabagoolOS didn't start;
 * otherwise it isn't on the card at all. */
static void sb_draw_card(bool bad)
{
    sb_fill(0, 0, SB_W, SB_H, sb_bg);
    sb_mask(&sb_wordmark, (SB_W - sb_wordmark.w) / 2, 66, sb_white, sb_bg);
    sb_round((SB_W - 36) / 2, 178, 36, 6, 3, sb_accent, sb_bg);
    const struct sb_mask *t = bad ? &sb_m_title_bad : &sb_m_title;
    sb_mask(t, (SB_W - t->w) / 2, 204, sb_white, sb_bg);

    const struct sb_mask *lines[4] = { &sb_m_l1, &sb_m_l2, &sb_m_l3, &sb_m_l4 };
    const struct sb_mask *badl[3] = { &sb_m_bad1, &sb_m_bad2, &sb_m_bad3 };
    const struct sb_mask *const *l = bad ? badl : lines;
    int n = bad ? 3 : 4;
    for (int i = 0; i < n; i++)
        sb_mask(l[i], SB_CARD_X + 8, 264 + i * 32, sb_sub, sb_bg);

    /* the QR code on a white card, so phones read it in any theme */
    int qx = (SB_W - sb_m_qr.w) / 2, qy = 264 + n * 32 + 26;
    sb_round(qx - 6, qy - 6, sb_m_qr.w + 12, sb_m_qr.h + 12, 14, sb_white, sb_bg);
    sb_mask(&sb_m_qr, qx, qy, sb_ink, sb_white);
    sb_mask(&sb_m_scan, (SB_W - sb_m_scan.w) / 2, qy + sb_m_qr.h + 20, sb_sub, sb_bg);
    sb_mask(&sb_m_hint, (SB_W - sb_m_hint.w) / 2, 748, sb_muted, sb_bg);
}

/* The start picture, held while GabagoolOS loads: the fitted picture GabagoolOS keeps on the card
 * ("SLBL", width, height, then RGB565), in the middle of the start screen's own dark, enlarged as
 * GabagoolOS enlarges it (one smaller than the screen both ways grows until it meets the screen's
 * sides or its top and bottom). False, with the frame untouched, when the bytes are not such a
 * picture: the caller draws nothing and the screen stays as it was. */
static bool sb_draw_start(const unsigned char *d, long n)
{
    if (n < 8 || memcmp(d, "SLBL", 4)) return false;
    int w = d[4] | d[5] << 8, h = d[6] | d[7] << 8;
    if (w < 1 || h < 1 || w > SB_W || h > SB_H || n < 8 + (long)w * h * 2) return false;
    int zoom = 256;                                      /* 256: as it is */
    if (w < SB_W && h < SB_H)
        zoom = 256 * SB_W / w < 256 * SB_H / h ? 256 * SB_W / w : 256 * SB_H / h;
    int dw = w * zoom / 256, dh = h * zoom / 256;
    int x0 = (SB_W - dw) / 2, y0 = (SB_H - dh) / 2;
    const struct sb_rgb dark = { 0x10, 0x16, 0x1d };
    sb_fill(0, 0, SB_W, SB_H, dark);
    const unsigned char *px = d + 8;
    for (int y = 0; y < dh; y++)
    {
        int sy = y * 256 / zoom;
        if (sy >= h) sy = h - 1;
        fb_data *row = sb_frame + (y0 + y) * SB_W + x0;
        const unsigned char *src = px + (long)sy * w * 2;
        for (int x = 0; x < dw; x++)
        {
            int sx = x * 256 / zoom;
            if (sx >= w) sx = w - 1;
            row[x] = (fb_data)(src[sx * 2] | src[sx * 2 + 1] << 8);
        }
    }
    return true;
}

/* What GabagoolOS wrote beside the fitted picture: "path size mtime", the picture it was made from.
 * The path (from the card's top) is left in the stamp, cut at its end; false when it is not such a line. */
static bool sb_start_stamp(char *stamp, long long *size, long long *mtime)
{
    char *m = strrchr(stamp, ' '), *e;
    if (!m || m == stamp) return false;
    *m = 0;
    char *z = strrchr(stamp, ' ');
    if (!z || z == stamp || stamp[0] != '/') return false;
    *z = 0;
    *size = strtoll(z + 1, &e, 10);
    if (e == z + 1 || *e) return false;
    *mtime = strtoll(m + 1, &e, 10);
    return e != m + 1 && !*e && *size > 0;
}

/* The firmware in the card's folder ended as soon as it was started. */
static void sb_draw_other(void)
{
    sb_fill(0, 0, SB_W, SB_H, sb_bg);
    sb_mask(&sb_wordmark, (SB_W - sb_wordmark.w) / 2, 66, sb_white, sb_bg);
    sb_round((SB_W - 36) / 2, 178, 36, 6, 3, sb_accent, sb_bg);
    sb_mask(&sb_o_title, (SB_W - sb_o_title.w) / 2, 204, sb_white, sb_bg);
    const struct sb_mask *lines[4] = { &sb_o_l1, &sb_o_l2, &sb_o_l3, &sb_o_l4 };
    for (int i = 0; i < 4; i++)
        sb_mask(lines[i], SB_CARD_X + 8, 264 + i * 32, sb_sub, sb_bg);
    sb_mask(&sb_m_hint, (SB_W - sb_m_hint.w) / 2, 748, sb_muted, sb_bg);
}
