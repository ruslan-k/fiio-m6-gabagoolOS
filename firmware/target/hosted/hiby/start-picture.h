/* The start picture's copy in the player's own storage. GPLv2+.
 *
 * /usr/data/gabagool/start.pic holds the fitted picture as it is drawn, for
 * the first thing a start puts on the screen (tools/r1_patcher/start_picture.c
 * reads it before HiBy's drivers are loaded). GabagoolOS writes it, the boot
 * menu throws it away when it is not the card's picture any more. Beside it
 * start.light: the backlight's level, so the light does not jump on the way.
 *
 * Numbers are little-endian. Header (64 bytes), then w * h RGB565 pixels:
 *   0 "GSP1"   4 u16 width   6 u16 height   8 u32 CRC of the pixels
 *  12 u32 CRC of the picture's note (bootlogo.src): which picture this is
 *  16 u32 bytes after the header   20 .. 59 zero   60 u32 CRC of bytes 0 to 59
 *
 * A GIF that moves has two files: start.pic is its first frame, start.gif the
 * GIF itself behind the same header ("GSG1"). A process of its own plays it
 * from when the screen lights up until the home screen is ready. One drawer at
 * a time: whoever draws next stops it first and waits until it is gone
 * (lcd-linuxfb.c), and it ends by itself when it finds somebody else's pixels. */
#ifndef START_PICTURE_H
#define START_PICTURE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef SP_TOOL
#define SP_TOOL       "/usr/bin/start_picture"     /* there when the boot menu installed can do it */
#endif
#ifndef SP_DIR
#define SP_DIR        "/usr/data/gabagool"
#endif
#define SP_FILE       "start.pic"
#define SP_LIGHT      "start.light"
#define SP_GIF        "start.gif"
#ifndef SP_TMP
#define SP_TMP        "/tmp/.start"                /* what a start took over: gone when it is done */
#endif
#define SP_TMP_PIC    SP_TMP "/pic"
#define SP_TMP_LIGHT  SP_TMP "/light"
#define SP_TMP_BAD    SP_TMP "/bad"               /* the copy was not whole: GabagoolOS makes it again */
#define SP_TMP_GIF    SP_TMP "/gif"               /* the header and the first SP_GIF_HEAD of it */
#define SP_TMP_LAST   SP_TMP "/last"              /* the frame the GIF ended on */
#define SP_TMP_PLAYER SP_TMP "/player"            /* the process playing it */
#define SP_GIF_HEAD   (1024 * 1024)
#define SP_GIF_MOST   (6 * 1024 * 1024)           /* a larger one stands still on its first frame */
#define SP_GIF_FINISH_MS 1500                     /* the most home waits for the pass to end */
#define SP_W 480
#define SP_H 800
#define SP_HEAD 64
#define SP_LIGHT_MAX 100
/* left free for HiBy's own files, as for the player's copy (flash-run.c) */
#ifndef SP_KEEP_KB
#define SP_KEEP_KB 6144
#endif
/* and by a GIF 2 MB more: the next build's copy can be larger than this one's */
#ifndef SP_GIF_KEEP_KB
#define SP_GIF_KEEP_KB (SP_KEEP_KB + 2048)
#endif

struct sp_head { int w, h; uint32_t px_crc, src, len; bool gif; };

static inline uint32_t sp_crc(uint32_t c, const void *data, size_t n)
{
    const unsigned char *p = data;
    static uint32_t t[256];
    if (!t[1])
        for (uint32_t i = 0; i < 256; i++)
        {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xedb88320u : v >> 1;
            t[i] = v;
        }
    c = ~c;
    while (n--) c = t[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}
static inline uint32_t sp_get32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void sp_put32(unsigned char *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static inline void sp_head_make(unsigned char b[SP_HEAD], const struct sp_head *h)
{
    memset(b, 0, SP_HEAD);
    memcpy(b, h->gif ? "GSG1" : "GSP1", 4);
    b[4] = h->w; b[5] = h->w >> 8; b[6] = h->h; b[7] = h->h >> 8;
    sp_put32(b + 8, h->px_crc);
    sp_put32(b + 12, h->src);
    sp_put32(b + 16, h->len);
    sp_put32(b + 60, sp_crc(0, b, 60));
}
static inline bool sp_head_read(const unsigned char b[SP_HEAD], struct sp_head *h)
{
    h->gif = !memcmp(b, "GSG1", 4);
    if ((!h->gif && memcmp(b, "GSP1", 4)) || sp_get32(b + 60) != sp_crc(0, b, 60)) return false;
    h->w = b[4] | b[5] << 8;
    h->h = b[6] | b[7] << 8;
    h->px_crc = sp_get32(b + 8);
    h->src = sp_get32(b + 12);
    h->len = sp_get32(b + 16);
    return h->w > 0 && h->h > 0 && h->w <= SP_W && h->h <= SP_H &&
           (h->gif ? h->len > 13 && h->len <= SP_GIF_MOST : h->len == (uint32_t)h->w * h->h * 2);
}
/* a whole file in memory: right in every byte, or not used */
static inline bool sp_whole(const unsigned char *b, size_t n, struct sp_head *h)
{
    return n >= SP_HEAD && sp_head_read(b, h) && !h->gif && n == SP_HEAD + (size_t)h->len &&
           sp_crc(0, b + SP_HEAD, n - SP_HEAD) == h->px_crc;
}
/* "45\n": 1 to SP_LIGHT_MAX, anything else is 0 */
static inline int sp_light_read(const char *b, size_t n)
{
    int v = 0;
    size_t i = 0;
    for (; i < n && b[i] >= '0' && b[i] <= '9' && i < 3; i++) v = v * 10 + b[i] - '0';
    return i && i + 1 == n && b[i] == '\n' && v <= SP_LIGHT_MAX ? v : 0;
}
/* The picture in the middle of a dark screen, one smaller than it both ways enlarged: pixel for pixel
 * what the boot menu draws next (sb_draw_start, bootloader/sloppy_boot_menu.h) */
struct sp_place { int w, h, zoom, dw, dh, x0, y0; };
static inline struct sp_place sp_place(int w, int h)
{
    struct sp_place p = { .w = w, .h = h, .zoom = 256 };
    if (w < SP_W && h < SP_H)
        p.zoom = 256 * SP_W / w < 256 * SP_H / h ? 256 * SP_W / w : 256 * SP_H / h;
    p.dw = w * p.zoom / 256; p.dh = h * p.zoom / 256;
    p.x0 = (SP_W - p.dw) / 2; p.y0 = (SP_H - p.dh) / 2;
    return p;
}
/* the picture's row that the y-th of its rows on the screen shows */
static inline int sp_place_row(const struct sp_place *p, int y)
{
    int sy = y * 256 / p->zoom;
    return sy >= p->h ? p->h - 1 : sy;
}
static inline void sp_render_row(uint16_t *row, const unsigned char *px, const struct sp_place *p, int sy)
{
    const unsigned char *src = px + (size_t)sy * p->w * 2;
    for (int x = 0; x < p->dw; x++)
    {
        int sx = x * 256 / p->zoom;
        if (sx >= p->w) sx = p->w - 1;
        row[x] = src[sx * 2] | src[sx * 2 + 1] << 8;
    }
}
#define SP_DARK ((uint16_t)((0x10 >> 3) << 11 | (0x16 >> 2) << 5 | 0x1d >> 3))   /* around a small one */
static inline void sp_render(uint16_t *out, const unsigned char *px, int w, int h)
{
    struct sp_place p = sp_place(w, h);
    for (int i = 0; i < SP_W * SP_H; i++) out[i] = SP_DARK;
    for (int y = 0; y < p.dh; y++) sp_render_row(out + (p.y0 + y) * SP_W + p.x0, px, &p, sp_place_row(&p, y));
}

/* GabagoolOS and the boot menu (start-picture.c). The folder is an argument so the tests can have their own. */
enum { SP_OK, SP_SAME, SP_NO_ROOM = -1, SP_FAILED = -2 };
/* A file's time as a card keeps it: every other second. The seconds a file was just written at are only in
 * memory, and gone when the card is mounted again. */
static inline long long sp_second(long long t) { return t & ~1LL; }
uint32_t sp_source(const char *note);                                    /* which picture: the CRC of its note */
bool sp_copy_is(const char *dir, uint32_t src);                          /* the copy there is of that one (its header only) */
bool sp_gif_is(const char *dir, uint32_t src);
int  sp_copy_put(const char *dir, const void *px, int w, int h, uint32_t src);
void sp_copy_remove(const char *dir);
void sp_bad_done(void);                  /* the copy a start found damaged is being made again */
int  sp_gif_put(const char *dir, const char *file, int w, int h, uint32_t src);   /* file: the GIF on the card */
void sp_gif_remove(const char *dir);
int  sp_light_put(const char *dir, int level);
/* The GIF of this start. finish: it plays to the end of the pass it is in, SP_GIF_FINISH_MS at most, and
 * ends. stop: it ends now; back only when it is gone. last: the frame it ended on, malloc'd, or NULL. */
bool sp_player_running(void);
void sp_player_finish(void);
void sp_player_stop(void);
uint16_t *sp_player_last(int *w, int *h);
void sp_last_done(void);                 /* that frame is not wanted: its memory back */
/* The boot menu, with the card there: the copy inside the player was the first thing on the screen of this
 * start. Is it the picture chosen now (chosen, and src its note's CRC)? True: its GIF is playing, leave the
 * screen to it. Otherwise draw. Another picture chosen since, the switch off, an older GabagoolOS that knows
 * nothing of it: whatever plays is stopped, the copy goes, and the next start begins with the logo until
 * GabagoolOS has made a new one. */
bool sp_start_keep(const char *dir, bool chosen, uint32_t src);
/* Both copies out of the way for something that matters more (flash-run.c): false when there was nothing to
 * give. A GIF still playing would hold its room: it ends, its frame stays on the screen. */
bool sp_give_room(const char *dir);
long sp_room_held(const char *dir);      /* KiB both take, at most */
/* The light as this start left it, 0 when it left none: whoever draws next keeps it and does not switch
 * the screen on again. sp_light_done: from here on the screen may have been off. */
int  sp_light_held(void);
void sp_light_done(void);
#endif
