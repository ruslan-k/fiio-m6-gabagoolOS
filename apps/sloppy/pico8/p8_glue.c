/* GabagoolOS front end for the vendored pure-C99 femto8 PICO-8 core.
 * GPLv2+ (core is MIT/WTFPL/zlib; see LICENSE and README.gabagool).
 *
 * Drives one PICO-8 frame per p8_frame() call on the UI thread, supporting
 * both _init/_update/_update60/_draw callback carts (e.g. Celeste Classic)
 * and top-level flip()-loop carts via a z8lua coroutine. Cart files are
 * read through Rockbox's open()/read(), PNG decoding reuses LVGL's lodepng
 * via sl_png_decode_rgba(), and cartdata() persists atomically to <save>.p8dat. */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "system.h"
#include "file.h"
#include "string-extra.h"
#include "../gb/gb.h"
#include "pico8.h"

/* Provided by apps/sloppy/sloppy_png.c (reuses LVGL's lodepng) */
bool sl_png_decode_rgba(const uint8_t *png, size_t len, uint8_t **out, unsigned *w, unsigned *h);

/* Pull in femto8 symbol renaming and internal headers after Rockbox headers */
#include "p8_port.h"
#include "p8_emu.h"
#include "p8_audio.h"
#include "p8_input.h"
#include "p8_lua.h"
#include "p8_parser.h"
#include "p8_lua_helper.h"
#include "lua/lua.h"
#include "lua/lauxlib.h"
#include "strtcpy.h"

/* Declared in p8_lua.c */
void *p8_lua_state_ptr(void);
void p8_lua_set_status(int st);

/* ---- core globals referenced by p8_lua.c / p8_audio.c / p8_input.c ---- */
uint8_t *m_memory = NULL;
uint8_t *m_cart_memory = NULL;
char    *m_lua_script = NULL;
unsigned m_fps = 30;
unsigned m_frames = 0;
char m_current_cart_dir[PATH_MAX];
char m_breadcrumb[256];
char m_param_string[256];

static uint8_t *p8g_file_buf = NULL;
static uint8_t *p8g_decomp_buf = NULL;
static uint16_t p8g_fb[P8_W * P8_H];
static int16_t  p8g_audio_mono[2048];
static int      p8g_audio_have = 0;
static int      p8g_audio_pos = 0;
static uint32_t p8g_audio_acc = 0;

static char     p8g_err[128];
static char     p8g_save_path[MAX_PATH + 8];
static char     p8g_clipboard[256];
static bool     p8g_on = false;
static bool     p8g_co_active = false;
static bool     p8g_want_stop = false;
static bool     p8g_want_reset = false;
static bool     p8g_cartdata_open = false;
static bool     p8g_cartdata_dirty = false;
static bool     p8g_in_callbacks = false;

static lua_State *p8g_co = NULL;
static int        p8g_co_ref = LUA_NOREF;
static int        p8g_hook_ticks = 0;
static int        p8g_hook_limit = 60;  /* x50k VM ops (~3M ops/frame) */

/* 32-color extended PICO-8 palette converted to RGB565 */
static const uint16_t p8g_colors[32] = {
    0x0000, 0x194a, 0x792a, 0x042a, 0xaa86, 0x5aa9, 0xc618, 0xff9d,
    0xf809, 0xfd00, 0xff64, 0x0726, 0x2d7f, 0x83b3, 0xfbb5, 0xfe75,
    0x28c2, 0x10e6, 0x4106, 0x128b, 0x7165, 0x4987, 0xa44f, 0xf76f,
    0xb88a, 0xfb64, 0xaf25, 0x05a9, 0x02d6, 0x722c, 0xfb6b, 0xfcf0,
};

static inline int p8g_color_index(uint8_t c)
{
    return ((c >> 3) & 0x10) | (c & 0x0f);
}

static void p8g_set_err(const char *msg)
{
    if (!msg || !msg[0]) msg = "PICO-8 error";
    strlcpy(p8g_err, msg, sizeof(p8g_err));
}

static void p8g_capture_lua_err(void)
{
    const char *etype = NULL;
    char emsg[96] = {0};
    const char *fname = NULL;
    int lineno = -1;
    lua_get_error(&etype, emsg, (int)sizeof(emsg), &fname, &lineno);
    if (emsg[0] && lineno > 0)
        snprintf(p8g_err, sizeof(p8g_err), "line %d: %s", lineno, emsg);
    else if (emsg[0])
        strlcpy(p8g_err, emsg, sizeof(p8g_err));
    else if (etype)
        strlcpy(p8g_err, etype, sizeof(p8g_err));
    else
        strlcpy(p8g_err, "script error", sizeof(p8g_err));
}

static void p8g_step_hook(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    if (++p8g_hook_ticks > p8g_hook_limit)
        luaL_error(L, "frame timeout");
}

/* ---- internal host hooks called by vendored femto8 files ---- */
bool p8_png_decode_rgba(const uint8_t *png, size_t len, uint8_t **out, unsigned *w, unsigned *h)
{
    return sl_png_decode_rgba(png, len, out, w, h);
}

void p8_host_log(const char *msg) { (void)msg; }

void p8_host_extcmd(const char *cmd)
{
    if (!cmd) return;
    if (strcmp(cmd, "reset") == 0) p8g_want_reset = true;
    else if (strcmp(cmd, "shutdown") == 0) p8g_want_stop = true;
}

int p8_host_flip(void *L_ptr)
{
    lua_State *co = (lua_State *)L_ptr;
    if (p8g_co && co == p8g_co && !p8g_in_callbacks)
        return lua_yield(co, 0);
    return 0;
}

void p8_host_step_hook(void *L_ptr)
{
    p8g_step_hook((lua_State *)L_ptr, NULL);
}

void p8_flip(void) {}
void p8_render(void) {}
void p8_abort(void) { p8g_want_stop = true; }
void p8_show_io_icon(bool show) { (void)show; }
void p8_show_pause_menu(void) {}
void p8_show_error_dialog(const char **lines, int count, p8_error_severity_t sev) { (void)lines; (void)count; (void)sev; }
void p8_show_lua_error_dialog(void) {}
void p8_show_version_dialog(void) {}
void p8_menuitem_clear(int index) { (void)index; }
void p8_menuitem_set(int index, const char *label, int callback_ref) { (void)index; (void)label; (void)callback_ref; }
void p8_menuitem_set_label(int index, const char *label) { (void)index; (void)label; }
void p8_menuitem_reset_all(void) {}

unsigned p8_elapsed_time(void) { return 0; }

void p8_clipboard_set(const char *text)
{
    if (text) strlcpy(p8g_clipboard, text, sizeof(p8g_clipboard));
}

char *p8_clipboard_get(void) { return p8g_clipboard; }

void p8_seed_rng_state(uint32_t seed)
{
    uint32_t hi, lo;
    if (!m_memory) return;
    if (seed == 0) {
        hi = 0x60009755U;
        lo = 0xdeadbeefU;
    } else {
        seed &= 0x7fffffffU;
        hi = seed ^ 0xbead29baU;
        lo = seed;
    }
    for (int i = 0; i < 32; i++) {
        hi = (hi << 16) | (hi >> 16);
        hi += lo;
        lo += hi;
    }
    m_memory[MEMORY_RNG_STATE + 0] = (uint8_t)(hi & 0xff);
    m_memory[MEMORY_RNG_STATE + 1] = (uint8_t)((hi >> 8) & 0xff);
    m_memory[MEMORY_RNG_STATE + 2] = (uint8_t)((hi >> 16) & 0xff);
    m_memory[MEMORY_RNG_STATE + 3] = (uint8_t)((hi >> 24) & 0xff);
    m_memory[MEMORY_RNG_STATE + 4] = (uint8_t)(lo & 0xff);
    m_memory[MEMORY_RNG_STATE + 5] = (uint8_t)((lo >> 8) & 0xff);
    m_memory[MEMORY_RNG_STATE + 6] = (uint8_t)((lo >> 16) & 0xff);
    m_memory[MEMORY_RNG_STATE + 7] = (uint8_t)((lo >> 24) & 0xff);
}

void p8_reset(void)
{
    if (!m_memory) return;
    uint8_t cx = m_memory[MEMORY_CURSOR];
    uint8_t cy = m_memory[MEMORY_CURSOR + 1];
    memset(m_memory + MEMORY_DRAWSTATE, 0, MEMORY_DRAWSTATE_SIZE);
    memset(m_memory + MEMORY_HARDWARESTATE, 0, MEMORY_HARDWARESTATE_SIZE);
    m_memory[MEMORY_SCREEN_PHYS] = 0x60;
    m_memory[MEMORY_MAP_START] = 0x20;
    m_memory[MEMORY_MAP_WIDTH] = 128;
    m_memory[MEMORY_RW_MASK] = 0xff;
    pencolor_set(6);
    reset_color();
    clip_set(0, 0, P8_W, P8_H);
    p8_seed_rng_state((uint32_t)time(NULL) << 16);
    m_memory[MEMORY_CURSOR] = cx;
    m_memory[MEMORY_CURSOR + 1] = cy;
}

static void p8g_load_cartdata(void)
{
    if (!m_memory || !p8g_save_path[0]) return;
    int fd = open(p8g_save_path, O_RDONLY);
    if (fd < 0) return;
    uint8_t buf[MEMORY_CARTDATA_SIZE];
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n > 0)
        memcpy(m_memory + MEMORY_CARTDATA, buf, (size_t)n);
}

bool p8_open_cartdata(const char *id)
{
    (void)id;
    if (!p8g_save_path[0]) return false;
    if (!p8g_cartdata_open) {
        p8g_cartdata_open = true;
        p8g_load_cartdata();
    }
    return true;
}

void p8_delayed_flush_cartdata(void)
{
    p8g_cartdata_dirty = true;
}

static int p8g_flush_cartdata(void)
{
    if (!m_memory || !p8g_cartdata_dirty || !p8g_save_path[0]) return 0;
    char tmp[MAX_PATH + 12];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", p8g_save_path) >= (int)sizeof(tmp))
        return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return -1;
    ssize_t n = write(fd, m_memory + MEMORY_CARTDATA, MEMORY_CARTDATA_SIZE);
    int crc = close(fd);
    if (n != MEMORY_CARTDATA_SIZE || crc < 0 || rename(tmp, p8g_save_path) < 0) {
        remove(tmp);
        return -1;
    }
    p8g_cartdata_dirty = false;
    return 0;
}

/* ---- screen transform & rendering (128x128 4bpp -> RGB565) ---- */
static void p8g_transform_pixel(uint8_t mode, int ox, int oy, int *sx, int *sy)
{
    switch (mode) {
    default:
    case 0:   *sx = ox; *sy = oy; break;
    case 1:   *sx = ox >> 1; *sy = oy; break;
    case 2:   *sx = ox; *sy = oy >> 1; break;
    case 3:   *sx = ox >> 1; *sy = oy >> 1; break;
    case 5:   *sx = (ox < 64) ? ox : (127 - ox); *sy = oy; break;
    case 6:   *sx = ox; *sy = (oy < 64) ? oy : (127 - oy); break;
    case 7:   *sx = (ox < 64) ? ox : (127 - ox); *sy = (oy < 64) ? oy : (127 - oy); break;
    case 129: *sx = 127 - ox; *sy = oy; break;
    case 130: *sx = ox; *sy = 127 - oy; break;
    case 131:
    case 134: *sx = 127 - ox; *sy = 127 - oy; break;
    case 133: *sx = 127 - oy; *sy = ox; break;
    case 135: *sx = oy; *sy = 127 - ox; break;
    }
}

static uint8_t p8g_high_color(uint8_t hc_mode, uint8_t pix, int sx, int sy, int screen_base)
{
    if (hc_mode == 0x10) {
        uint8_t bf = m_memory[0x5f70 + (sy >> 3)];
        if (bf & (1u << (sy & 7)))
            return color_get(PALTYPE_SECONDARY, pix);
        return color_get(PALTYPE_SCREEN, pix);
    }
    if (hc_mode == 0x20) {
        int off = screen_base + ((sx + 64) >> 1) + sy * 64;
        uint8_t hv = (off >= 0 && off < MEMORY_SIZE) ? m_memory[off] : 0;
        uint8_t hp = IS_EVEN(sx + 64) ? (hv & 0xf) : (hv >> 4);
        if (hp != 0)
            return color_get(PALTYPE_SECONDARY, pix);
        return color_get(PALTYPE_SCREEN, pix);
    }
    if ((hc_mode & 0xf0) == 0x30) {
        uint8_t rep = hc_mode & 0x0f;
        uint8_t idx = color_get(PALTYPE_SCREEN, pix);
        if ((idx & 0x0f) == rep) {
            int sec = sy >> 3;
            uint8_t bf = m_memory[0x5f70 + (sy >> 3)];
            if (bf & (1u << (sy & 7)))
                sec = (sec + 1) & 0x0f;
            return color_get(PALTYPE_SECONDARY, sec);
        }
        return idx;
    }
    return color_get(PALTYPE_SCREEN, pix);
}

static void p8g_render_fb(void)
{
    uint8_t transform = m_memory[MEMORY_SCREEN_TRANSFORM];
    uint8_t hc_mode = m_memory[MEMORY_HIGH_COLOUR_MODE];
    int screen_base = (int)m_memory[MEMORY_SCREEN_PHYS] << 8;
    if (screen_base > 0xe000) screen_base = 0xe000;

    if (transform == 0 && hc_mode == 0) {
        const uint8_t *pal = &m_memory[MEMORY_PALETTES + PALTYPE_SCREEN * 16];
        const uint8_t *src = m_memory + screen_base;
        uint16_t *dst = p8g_fb;
        for (int i = 0; i < (P8_W * P8_H) / 2; i++) {
            uint8_t v = src[i];
            *dst++ = p8g_colors[p8g_color_index(pal[v & 0x0f])];
            *dst++ = p8g_colors[p8g_color_index(pal[v >> 4])];
        }
        return;
    }

    for (int y = 0; y < P8_H; y++) {
        for (int x = 0; x < P8_W; x++) {
            int sx, sy;
            p8g_transform_pixel(transform, x, y, &sx, &sy);
            uint8_t v = m_memory[screen_base + (sx >> 1) + sy * 64];
            uint8_t pix = IS_EVEN(sx) ? (v & 0x0f) : (v >> 4);
            uint8_t idx = hc_mode ? p8g_high_color(hc_mode, pix, sx, sy, screen_base)
                                  : color_get(PALTYPE_SCREEN, pix);
            p8g_fb[y * P8_W + x] = p8g_colors[p8g_color_index(idx)];
        }
    }
}

/* ---- coroutine boot helper ---- */
static void p8g_pick_fps(void)
{
    lua_State *L = (lua_State *)p8_lua_state_ptr();
    if (!L) { m_fps = 30; return; }
    lua_getglobal(L, "_update60");
    bool has60 = lua_isfunction(L, -1);
    lua_pop(L, 1);
    m_fps = has60 ? 60 : 30;
}

static bool p8g_has_global_fn(lua_State *L, const char *name)
{
    lua_getglobal(L, name);
    bool ok = lua_isfunction(L, -1);
    lua_pop(L, 1);
    return ok;
}

static void p8g_release_co(lua_State *L)
{
    if (L && p8g_co_ref != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, p8g_co_ref);
        p8g_co_ref = LUA_NOREF;
    }
    p8g_co = NULL;
    p8g_co_active = false;
}

static int p8g_start_vm(const char *rom_name)
{
    lua_shutdown_api();
    memset(m_memory, 0, MEMORY_SIZE);
    memcpy(m_memory, m_cart_memory, CART_MEMORY_SIZE);
    p8_reset();
    p8_reset_input();
    p8_set_buttons(0);
    p8g_load_cartdata();
    p8g_cartdata_open = true;
    p8g_cartdata_dirty = false;
    m_frames = 0;
    m_fps = 30;
    p8g_audio_have = 0;
    p8g_audio_pos = 0;
    p8g_audio_acc = 0;
    p8g_want_stop = false;
    p8g_want_reset = false;
    p8g_co_active = false;
    p8g_co = NULL;
    p8g_co_ref = LUA_NOREF;
    p8g_in_callbacks = false;

    audio_init();

    if (lua_load_api() != 0) {
        p8g_set_err("could not init Lua VM");
        return -1;
    }
    lua_State *L = (lua_State *)p8_lua_state_ptr();
    if (!L) {
        p8g_set_err("no Lua state");
        return -1;
    }
    lua_sethook(L, p8g_step_hook, LUA_MASKCOUNT, 50000);

    /* Run top-level script in a coroutine so flip() loops work non-blockingly */
    p8g_co = lua_newthread(L);
    p8g_co_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_sethook(p8g_co, p8g_step_hook, LUA_MASKCOUNT, 50000);

    char chunk[PATH_MAX + 2];
    snprintf(chunk, sizeof(chunk), "@%s", rom_name ? rom_name : "cart");
    size_t slen = strnlen(m_lua_script, LUA_SCRIPT_SIZE);
    int st = luaL_loadbuffer(p8g_co, m_lua_script, slen, chunk);
    if (st != LUA_OK) {
        lua_xmove(p8g_co, L, 1);
        p8_lua_set_status(st);
        p8g_capture_lua_err();
        p8g_release_co(L);
        return -1;
    }

    p8g_hook_ticks = 0;
    p8g_hook_limit = 200;
    st = lua_resume(p8g_co, NULL, 0);
    if (st == LUA_YIELD) {
        p8g_co_active = true;
        return 0;
    }
    if (st != LUA_OK) {
        lua_xmove(p8g_co, L, 1);
        p8_lua_set_status(st);
        p8g_capture_lua_err();
        p8g_release_co(L);
        return -1;
    }

    /* Top-level finished cleanly; run _init() inside the same coroutine in case it calls flip() */
    if (p8g_has_global_fn(L, "_init")) {
        lua_settop(p8g_co, 0);
        lua_getglobal(p8g_co, "_init");
        p8g_hook_ticks = 0;
        p8g_hook_limit = 200;
        st = lua_resume(p8g_co, NULL, 0);
        if (st == LUA_YIELD) {
            p8g_co_active = true;
            return 0;
        }
        if (st != LUA_OK) {
            lua_xmove(p8g_co, L, 1);
            p8_lua_set_status(st);
            p8g_capture_lua_err();
            p8g_release_co(L);
            return -1;
        }
    }

    p8g_release_co(L);
    p8g_pick_fps();
    return 0;
}

static void p8g_free_all(void)
{
    lua_shutdown_api();
    p8g_co = NULL;
    p8g_co_ref = LUA_NOREF;
    p8g_co_active = false;
    free(m_memory);       m_memory = NULL;
    free(m_cart_memory);  m_cart_memory = NULL;
    free(m_lua_script);   m_lua_script = NULL;
    free(p8g_file_buf);   p8g_file_buf = NULL;
    free(p8g_decomp_buf); p8g_decomp_buf = NULL;
}

/* ---- public Arcade API (pico8.h) ---- */
/* Undefine internal macros? None of the public API names are in p8_names.h. */
int p8_open(const char *rom, const char *save)
{
    p8_close();
    p8g_err[0] = '\0';
    p8g_save_path[0] = '\0';
    p8g_clipboard[0] = '\0';
    m_current_cart_dir[0] = '\0';
    m_breadcrumb[0] = '\0';
    m_param_string[0] = '\0';
    memset(p8g_fb, 0, sizeof(p8g_fb));

    if (!rom || !rom[0]) {
        p8g_set_err("empty cartridge path");
        return -1;
    }

    int fd = open(rom, O_RDONLY);
    if (fd < 0) {
        p8g_set_err("could not open cartridge");
        return -1;
    }
    off_t sz = lseek(fd, 0, SEEK_END);
    if (sz <= 0 || sz > P8_CART_MAX || lseek(fd, 0, SEEK_SET) != 0) {
        close(fd);
        p8g_set_err(sz > P8_CART_MAX ? "cartridge too large" : "empty cartridge");
        return -1;
    }

    m_memory = calloc(1, MEMORY_SIZE);
    m_cart_memory = calloc(1, CART_MEMORY_SIZE);
    m_lua_script = calloc(1, LUA_SCRIPT_SIZE);
    p8g_file_buf = calloc(1, (size_t)sz + 1);
    p8g_decomp_buf = calloc(1, LUA_SCRIPT_SIZE);
    if (!m_memory || !m_cart_memory || !m_lua_script || !p8g_file_buf || !p8g_decomp_buf) {
        close(fd);
        p8g_free_all();
        p8g_set_err("out of memory");
        return -1;
    }

    size_t got = 0;
    while (got < (size_t)sz) {
        ssize_t r = read(fd, p8g_file_buf + got, (size_t)sz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != (size_t)sz) {
        p8g_free_all();
        p8g_set_err("short read on cartridge");
        return -1;
    }
    p8g_file_buf[sz] = '\0';

    static const uint8_t png_sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    int rc;
    if (sz >= 8 && memcmp(p8g_file_buf, png_sig, 8) == 0) {
        const char *script_ptr = NULL;
        rc = parse_png_ram(rom, p8g_file_buf, (int)sz, m_cart_memory, p8g_decomp_buf, &script_ptr, NULL);
        if (rc == 0 && script_ptr) {
            size_t slen = strnlen(script_ptr, LUA_SCRIPT_SIZE - 1);
            memcpy(m_lua_script, script_ptr, slen);
            m_lua_script[slen] = '\0';
        }
    } else {
        rc = parse_cart_ram(p8g_file_buf, (int)sz, m_cart_memory, p8g_decomp_buf, m_lua_script, NULL);
    }

    /* Raw cart buffers no longer needed once parsed */
    free(p8g_file_buf);   p8g_file_buf = NULL;
    free(p8g_decomp_buf); p8g_decomp_buf = NULL;

    if (rc != 0) {
        p8g_free_all();
        p8g_set_err("could not parse cartridge");
        return -1;
    }

    if (save && save[0])
        snprintf(p8g_save_path, sizeof(p8g_save_path), "%s.p8dat", save);

    const char *slash = strrchr(rom, '/');
    if (p8g_start_vm(slash ? slash + 1 : rom) != 0) {
        p8g_free_all();
        return -1;
    }

    p8g_on = true;
    return 0;
}

void p8_close(void)
{
    if (p8g_on)
        p8g_flush_cartdata();
    p8g_on = false;
    p8g_cartdata_open = false;
    p8g_cartdata_dirty = false;
    p8g_want_stop = false;
    p8g_want_reset = false;
    p8g_audio_have = 0;
    p8g_audio_pos = 0;
    p8g_audio_acc = 0;
    p8g_free_all();
}

bool p8_running(void) { return p8g_on; }
const char *p8_error(void) { return p8g_err; }
const uint16_t *p8_picture(void) { return p8g_fb; }
int p8_sample_hz(void) { return SAMPLE_RATE; }
int p8_fps_x100(void) { return (int)(m_fps ? m_fps : 30) * 100; }
int p8_state_save(const char *path) { (void)path; return -1; }
int p8_state_load(const char *path) { (void)path; return -1; }
int p8_battery_save(void) { return p8g_on ? p8g_flush_cartdata() : 0; }

void p8_frame(unsigned keys, bool draw)
{
    if (!p8g_on || !m_memory) return;
    lua_State *L = (lua_State *)p8_lua_state_ptr();
    if (!L) { p8g_on = false; return; }

    /* Map GabagoolOS Arcade keys (GB_*) to PICO-8 button mask */
    uint16_t p8_keys = 0;
    if (keys & GB_LEFT)  p8_keys |= (1u << 0);
    if (keys & GB_RIGHT) p8_keys |= (1u << 1);
    if (keys & GB_UP)    p8_keys |= (1u << 2);
    if (keys & GB_DOWN)  p8_keys |= (1u << 3);
    if (keys & GB_A)     p8_keys |= (1u << 4); /* O */
    if (keys & GB_B)     p8_keys |= (1u << 5); /* X */
    p8_set_buttons(p8_keys);

    p8g_hook_limit = 60;
    p8g_hook_ticks = 0;

    if (p8g_co_active && p8g_co) {
        p8g_in_callbacks = false;
        int st = lua_resume(p8g_co, NULL, 0);
        if (st == LUA_OK) {
            p8g_release_co(L);
            p8g_pick_fps();
        } else if (st != LUA_YIELD) {
            lua_xmove(p8g_co, L, 1);
            p8_lua_set_status(st);
            p8g_capture_lua_err();
            p8g_release_co(L);
            p8g_on = false;
            return;
        }
    } else {
        p8g_in_callbacks = true;
        int st = lua_update();
        if (st != 0) {
            p8g_in_callbacks = false;
            p8g_capture_lua_err();
            p8g_on = false;
            return;
        }
        if (draw) {
            p8g_hook_ticks = 0;
            st = lua_draw();
            if (st != 0) {
                p8g_in_callbacks = false;
                p8g_capture_lua_err();
                p8g_on = false;
                return;
            }
        }
        p8g_in_callbacks = false;
    }

    if (p8g_want_stop) {
        p8g_on = false;
        return;
    }
    if (p8g_want_reset) {
        p8g_want_reset = false;
        if (p8g_start_vm("cart") != 0) {
            p8g_on = false;
            return;
        }
    }

    m_frames++;
    if (draw)
        p8g_render_fb();

    /* Synthesize exact frame count at 44100 Hz (1470 @ 30 fps, 735 @ 60 fps) */
    unsigned fps = m_fps ? m_fps : 30;
    p8g_audio_acc += SAMPLE_RATE;
    int nsamp = (int)(p8g_audio_acc / fps);
    p8g_audio_acc -= (uint32_t)nsamp * fps;
    if (nsamp > (int)(sizeof(p8g_audio_mono) / sizeof(p8g_audio_mono[0])))
        nsamp = (int)(sizeof(p8g_audio_mono) / sizeof(p8g_audio_mono[0]));
    if (nsamp > 0) {
        render_sounds(p8g_audio_mono, nsamp);
        p8g_audio_have = nsamp;
        p8g_audio_pos = 0;
    }
}

int p8_take_sound(int16_t *out, int max_frames)
{
    if (!out || max_frames <= 0 || p8g_audio_pos >= p8g_audio_have)
        return 0;
    int n = p8g_audio_have - p8g_audio_pos;
    if (n > max_frames) n = max_frames;
    for (int i = 0; i < n; i++) {
        int16_t s = p8g_audio_mono[p8g_audio_pos + i];
        out[i * 2] = s;
        out[i * 2 + 1] = s;
    }
    p8g_audio_pos += n;
    return n;
}
