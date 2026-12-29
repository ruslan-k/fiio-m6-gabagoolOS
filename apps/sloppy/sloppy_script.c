/* see sloppy_script.h */
#include "sloppy_script.h"
#if SL_APPS
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- Lua's core, from the plugin's folder, as part of this file: with C's own library in place of the
 * plugin's, and ordinary numbers in place of whole ones */
#define _ROCKCONF_H_
#define _ROCKLIBC_H_
#define LUA_CORE
#define LUA_LIB
#define lua_c
#define luaall_c
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wempty-body"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#include "../plugins/lua/luaconf.h"
#undef LUA_API
#define LUA_API static
#undef LUALIB_API
#define LUALIB_API static
#undef LUA_NUMBER
#define LUA_NUMBER double
#undef LUAI_UACNUMBER
#define LUAI_UACNUMBER double
#undef LUA_NUMBER_SCAN
#define LUA_NUMBER_SCAN "%lf"
#undef LUA_NUMBER_FMT
#define LUA_NUMBER_FMT "%.14g"
#undef lua_str2number
#define lua_str2number(s,p) strtod((s), (p))
#undef luai_nummod
#define luai_nummod(a,b) ((a) - floor((a)/(b))*(b))
#undef luai_numpow
#define luai_numpow(a,b) (pow(a,b))
#undef LUAI_USER_ALIGNMENT_T
#define LUAI_USER_ALIGNMENT_T union { double u; void *s; long l; }
#undef LUAI_THROW
#define LUAI_THROW(L,c) longjmp((c)->b, 1)
#undef LUAI_TRY
#define LUAI_TRY(L,c,a) if (setjmp((c)->b) == 0) { a }
#undef luai_jmpbuf
#define luai_jmpbuf jmp_buf

/* a number past what an int holds is its end, not whatever the machine makes of it */
#undef lua_number2int
#define lua_number2int(i,d) ((i) = !((d) > -2147483648.0) ? -2147483647 - 1 : (d) < 2147483647.0 ? (int)(d) : 2147483647)
#undef lua_number2integer
#define lua_number2integer(i,d) lua_number2int(i,d)
#undef LUA_USER_H
#undef LUA_OPTIMIZE_DEBUG_USER

/* loops inside the libraries that no count of instructions sees: they look here too */
struct lua_State;
static void sc_step(struct lua_State *L);   /* NULL: the one it was last given */
static bool sc_deep(void);
static int sc_memcmp(const void *a, const void *b, size_t n);
#define LUAI_MATCHSTEP(L) sc_step(L)
#define LUAI_FLOATFORMATS
#undef luai_userstateresume
#define luai_userstateresume(L,n) do { if (sc_deep()) return resume_error(L, "C stack overflow"); } while (0)
#define LUAI_PLAINLIBS                   /* its tables bind late, by a pointer in them, and bring back what is taken away */

#include "../plugins/lua/lapi.c"
#include "../plugins/lua/lcode.c"
#include "../plugins/lua/ldebug.c"
#include "../plugins/lua/ldo.c"
#include "../plugins/lua/ldump.c"
#include "../plugins/lua/lfunc.c"
#include "../plugins/lua/lgc.c"
#include "../plugins/lua/llex.c"
#include "../plugins/lua/lmem.c"
#include "../plugins/lua/lobject.c"
#include "../plugins/lua/lopcodes.c"
#include "../plugins/lua/lparser.c"
#include "../plugins/lua/lstate.c"
#include "../plugins/lua/lstring.c"
#include "../plugins/lua/ltable.c"
#include "../plugins/lua/ltm.c"
#include "../plugins/lua/lundump.c"
#include "../plugins/lua/lvm.c"
#include "../plugins/lua/lzio.c"
/* what it would open files with: nothing here opens any */
static int sc_no_open(const char *f, int how) { (void)f; (void)how; return -1; }
static ssize_t sc_no_read(int fd, void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
static int sc_no_close(int fd) { (void)fd; return 0; }
static void sc_no_splash(int t, const char *f, ...) { (void)t; (void)f; }
static const struct { int (*open)(const char *, int); ssize_t (*read)(int, void *, size_t); int (*close)(int);
                      void (*splashf)(int, const char *, ...); } sc_rb = { sc_no_open, sc_no_read, sc_no_close, sc_no_splash };
#define rb (&sc_rb)
#ifndef HZ
#define HZ 100
#endif
#ifndef DEBUGF
#define DEBUGF(...) do {} while (0)
#endif
#include "../plugins/lua/lauxlib.c"
#undef rb
#include "../plugins/lua/lbaselib.c"
#define lua_lessthan(L,a,b) (sc_step(L), lua_lessthan(L, a, b))   /* sort: of long words, each is slow */
#define lua_rawgeti(L,t,n) (sc_step(L), lua_rawgeti(L, t, n))     /* its loops: a table can say it is as long as it likes */
#include "../plugins/lua/ltablib.c"
#undef lua_rawgeti
#undef lua_lessthan
#define memcmp sc_memcmp
#include "../plugins/lua/lstrlib.c"
#undef memcmp
#pragma GCC diagnostic pop

/* ---- the one running */
#ifdef __linux__
#define SC_CLOCK CLOCK_MONOTONIC         /* what the waits go by: the day's clock can be set back */
#else
#define SC_CLOCK CLOCK_REALTIME          /* the tests' */
#endif
#define SC_EVENTS 64
#define SC_STACK (512 * 1024)
struct sc_event { uint8_t kind; int16_t x, y; char key[16]; };   /* kind: SL_TOUCH_*, or 3 a key */
static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake, told;           /* something for the app; the page's answer */
    int state;                           /* SL_SCRIPT_*, under the lock */
    volatile bool stop, keys;
    long long looked;                    /* when the page last did, under the lock */
    char why[200];
    char main_lua[600], keep[600];
    unsigned may;
    int w, h;
    struct sc_event ev[SC_EVENTS];
    int ev_at, ev_n;
    struct sl_script_view *view[3];      /* drawing on 0, newest finished 1, the page's 2 */
    bool fresh;
    struct sl_script_ask ask;
    int asking;                          /* 1 waits for the page, 2 answered */
    /* the app's thread alone */
    lua_State *L;
    size_t mem;
    long long until, tick_at;            /* ms */
    int tick_ms;
    unsigned steps;
    bool late, drawing, redraw, close;
    int text_n;
    long long paint;                     /* pixels this picture has asked for */
    uintptr_t stack_low;
} sc = { .lock = PTHREAD_MUTEX_INITIALIZER };

static long long sc_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}
static bool sc_over(void)
{
    if (!sc.late && (sc.stop || sc_ms() > sc.until)) sc.late = true;
    return sc.late;
}
static bool sc_deep(void)
{
    char here;
    return (uintptr_t)&here < sc.stack_low;
}
/* ends it past the app's own error handler, which would run with the hook off, for as long as it liked */
static int sc_end(lua_State *L, const char *why)
{
    L->errfunc = 0;
    return luaL_error(L, why, SL_SCRIPT_MS / 1000);
}
#define SC_LATE (sc.stop ? "stopped" : "took longer than %d seconds")
/* every hundred instructions. Once late, at every one, so no pcall can hold on to it */
static void sc_hook(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    if (sc_deep()) sc_end(L, "too deep");
    if (!sc_over()) return;
    lua_sethook(L, sc_hook, LUA_MASKCOUNT, 1);
    sc_end(L, SC_LATE);
}
static void sc_step(lua_State *L)
{
    static lua_State *last;
    if (L) last = L;
    else L = last;
    if (sc_deep()) sc_end(L, "too deep");
    if ((++sc.steps & 255) == 0 && sc_over()) sc_end(L, SC_LATE);
}
static int sc_memcmp(const void *a, const void *b, size_t n)
{
    if ((++sc.steps & 255) == 0 && sc_over()) return 0;   /* found, says this: the search ends, and the hook has the rest */
    return memcmp(a, b, n);
}
static void *sc_alloc(void *ud, void *p, size_t was, size_t now)
{
    (void)ud;
    if (!now) { free(p); sc.mem -= was; return NULL; }
    if (now > was && sc.mem + (now - was) > SL_SCRIPT_MEM) return NULL;
    void *q = realloc(p, now);
    if (q) sc.mem = sc.mem - was + now;
    return q;
}

/* ---- what an app is given */
static int sc_int(lua_State *L, int k, int lo, int hi)
{
    double v = luaL_checknumber(L, k);
    return !(v > lo) ? lo : v > hi ? hi : (int)floor(v + 0.5);   /* and what is no number at all */
}
static uint32_t sc_color(lua_State *L, int k) { return (uint32_t)sc_int(L, k, 0, 0xffffff); }
/* words for the screen: whole letters, no control characters. Bytes written */
static int sc_words(char *to, int room, const char *s, size_t n)
{
    int k = 0;
    for (size_t i = 0; i < n;)
    {
        unsigned char c = (unsigned char)s[i];
        int len = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        bool ok = len && i + (size_t)len <= n && (len > 1 || c >= ' ' || c == '\n') && c != 0x7f;
        for (int j = 1; ok && j < len; j++) if ((s[i + (size_t)j] & 0xc0) != 0x80) ok = false;
        if (ok && ((c == 0xe0 && (unsigned char)s[i + 1] < 0xa0) || (c == 0xed && (unsigned char)s[i + 1] > 0x9f) ||
                   (c == 0xf0 && (unsigned char)s[i + 1] < 0x90) || (c == 0xf4 && (unsigned char)s[i + 1] > 0x8f))) ok = false;
        if (!ok) { len = 1; c = '?'; }
        if (k + len >= room) break;
        if (ok) memcpy(to + k, s + i, (size_t)len);
        else to[k] = '?';
        k += len;
        i += (size_t)len;
    }
    to[k] = '\0';
    return k;
}
static struct sl_script_cmd *sc_cmd(lua_State *L, int op)
{
    struct sl_script_view *v = sc.view[0];
    if (!sc.drawing) luaL_error(L, "draw on the screen from draw() only; redraw() asks for it");
    if (v->n == SL_SCRIPT_CMDS) luaL_error(L, "more than %d shapes on the screen", SL_SCRIPT_CMDS);
    struct sl_script_cmd *c = &v->cmd[v->n];
    memset(c, 0, sizeof *c);
    c->op = (uint8_t)op;
    return c;
}
/* the page paints it all, while everything else waits: so many screens' worth in one picture */
static void sc_paint(lua_State *L, int x, int y, int w, int h, int part)
{
    int x2 = x + w > sc.w ? sc.w : x + w, y2 = y + h > sc.h ? sc.h : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x2 > x && y2 > y) sc.paint += (long long)(x2 - x) * (y2 - y) / part;
    if (sc.paint > 12LL * sc.w * sc.h) luaL_error(L, "too much to paint in one picture");
}
#define SC_AT(k) (int16_t)sc_int(L, k, -4000, 4000)
static int sc_size(lua_State *L) { lua_pushinteger(L, sc.w); lua_pushinteger(L, sc.h); return 2; }
static int sc_clear(lua_State *L)
{
    uint32_t color = sc_color(L, 1);
    sc_cmd(L, SL_DRAW_RECT);
    sc.view[0]->n = 0;
    sc.text_n = 0;
    sc.paint = 0;
    sc.view[0]->back = color;
    return 0;
}
static int sc_box(lua_State *L, int op)
{
    struct sl_script_cmd *c = sc_cmd(L, op);
    c->x = SC_AT(1); c->y = SC_AT(2); c->w = SC_AT(3); c->h = SC_AT(4);
    c->color = sc_color(L, 5);
    c->r = lua_isnoneornil(L, 6) ? 0 : (uint8_t)sc_int(L, 6, 0, 255);
    if (c->w <= 0 || c->h <= 0) return 0;
    sc_paint(L, c->x, c->y, c->w, c->h, 1);
    sc.view[0]->n++;
    return 0;
}
static int sc_rect(lua_State *L) { return sc_box(L, SL_DRAW_RECT); }
static int sc_frame(lua_State *L) { return sc_box(L, SL_DRAW_FRAME); }
static int sc_line(lua_State *L)
{
    struct sl_script_cmd *c = sc_cmd(L, SL_DRAW_LINE);
    c->x = SC_AT(1); c->y = SC_AT(2); c->w = SC_AT(3); c->h = SC_AT(4);
    c->color = sc_color(L, 5);
    c->r = lua_isnoneornil(L, 6) ? 2 : (uint8_t)sc_int(L, 6, 1, 64);
    sc_paint(L, (c->x < c->w ? c->x : c->w) - c->r, (c->y < c->h ? c->y : c->h) - c->r, abs(c->w - c->x) + 2 * c->r, abs(c->h - c->y) + 2 * c->r, 4);
    sc.view[0]->n++;
    return 0;
}
static int sc_circle(lua_State *L)
{
    struct sl_script_cmd *c = sc_cmd(L, SL_DRAW_CIRCLE);
    c->x = SC_AT(1); c->y = SC_AT(2); c->w = (int16_t)sc_int(L, 3, 0, 1000);
    c->color = sc_color(L, 4);
    if (!c->w) return 0;
    sc_paint(L, c->x - c->w, c->y - c->w, 2 * c->w, 2 * c->w, 1);
    sc.view[0]->n++;
    return 0;
}
static int sc_text(lua_State *L)         /* x, y, words, color, size, where */
{
    static const char *const sizes[] = { "small", "middle", "large", "huge", NULL }, *const sides[] = { "left", "centre", "right", NULL };
    struct sl_script_cmd *c = sc_cmd(L, SL_DRAW_TEXT);
    size_t n;
    const char *s = luaL_checklstring(L, 3, &n);
    c->x = SC_AT(1); c->y = SC_AT(2);
    c->color = sc_color(L, 4);
    c->size = (uint8_t)luaL_checkoption(L, 5, "middle", sizes);
    c->align = (uint8_t)luaL_checkoption(L, 6, "left", sides);
    int room = SL_SCRIPT_TEXT - sc.text_n;
    if (n + 1 > (size_t)room) return luaL_error(L, "more than %d letters on the screen", SL_SCRIPT_TEXT);
    sc.paint += (long long)n * (100 + 150 * c->size);
    sc_paint(L, 0, 0, 0, 0, 1);
    c->text = (uint16_t)sc.text_n;
    sc.text_n += sc_words(sc.view[0]->text + sc.text_n, room, s, n) + 1;
    sc.view[0]->n++;
    return 0;
}
static int sc_redraw(lua_State *L) { (void)L; sc.redraw = true; return 0; }
static int sc_every(lua_State *L)
{
    int ms = sc_int(L, 1, 0, 3600000);
    sc.tick_ms = ms && ms < 33 ? 33 : ms;   /* no faster than the screen */
    sc.tick_at = sc_ms() + sc.tick_ms;
    return 0;
}
static int sc_close(lua_State *L) { (void)L; sc.close = true; return 0; }
static int sc_time(lua_State *L) { lua_pushnumber(L, (double)sc_ms()); return 1; }
static int sc_clock(lua_State *L)        /* the hour, minute, second; the year, month, day, day of the week from 1 (Sunday) */
{
    time_t t = time(NULL);
    struct tm m;
    localtime_r(&t, &m);
    const int v[] = { m.tm_hour, m.tm_min, m.tm_sec, m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_wday + 1 };
    for (int i = 0; i < 7; i++) lua_pushinteger(L, v[i]);
    return 7;
}

/* numbers */
static int sc_floor(lua_State *L) { lua_pushnumber(L, floor(luaL_checknumber(L, 1))); return 1; }
static int sc_ceil(lua_State *L) { lua_pushnumber(L, ceil(luaL_checknumber(L, 1))); return 1; }
static int sc_abs(lua_State *L) { lua_pushnumber(L, fabs(luaL_checknumber(L, 1))); return 1; }
static int sc_sin(lua_State *L) { lua_pushnumber(L, sin(luaL_checknumber(L, 1))); return 1; }
static int sc_cos(lua_State *L) { lua_pushnumber(L, cos(luaL_checknumber(L, 1))); return 1; }
static int sc_atan2(lua_State *L) { lua_pushnumber(L, atan2(luaL_checknumber(L, 1), luaL_checknumber(L, 2))); return 1; }
static int sc_sqrt(lua_State *L) { lua_pushnumber(L, sqrt(luaL_checknumber(L, 1))); return 1; }
static int sc_most(lua_State *L, int sign)
{
    double v = luaL_checknumber(L, 1);
    for (int i = 2; i <= lua_gettop(L); i++) { double o = luaL_checknumber(L, i); if ((o - v) * sign > 0) v = o; }
    lua_pushnumber(L, v);
    return 1;
}
static int sc_min(lua_State *L) { return sc_most(L, -1); }
static int sc_max(lua_State *L) { return sc_most(L, 1); }
static int sc_random(lua_State *L)       /* (): 0 to 1; (n): 1 to n; (a, b): a to b */
{
    static uint32_t seed;
    if (!seed) seed = (uint32_t)sc_ms() | 1;
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    double f = seed / 4294967296.0;
    if (!lua_gettop(L)) { lua_pushnumber(L, f); return 1; }
    double lo = lua_gettop(L) > 1 ? luaL_checknumber(L, 1) : 1, hi = luaL_checknumber(L, lua_gettop(L) > 1 ? 2 : 1);
    if (!(lo <= hi)) return luaL_error(L, "random: the first is more than the last");
    lua_pushnumber(L, lo + floor(f * (hi - lo + 1)));
    return 1;
}

/* a pattern is looked through again for every letter: a short one, then */
static int sc_pattern(lua_State *L, lua_CFunction f)
{
    if (lua_isstring(L, 2) && lua_objlen(L, 2) > 1000) return luaL_error(L, "the pattern is too long");
    return f(L);
}
static int sc_find(lua_State *L) { return lua_toboolean(L, 4) ? str_find(L) : sc_pattern(L, str_find); }
static int sc_match(lua_State *L) { return sc_pattern(L, str_match); }
static int sc_gmatch(lua_State *L) { return sc_pattern(L, gmatch); }
static int sc_gsub(lua_State *L) { return sc_pattern(L, str_gsub); }
static int sc_unpack(lua_State *L)       /* the library's own counts past what an int holds */
{
    luaL_checktype(L, 1, LUA_TTABLE);
    double a = luaL_optnumber(L, 2, 1), b = luaL_optnumber(L, 3, (double)lua_objlen(L, 1));
    if (!(a >= -1e9 && b <= 1e9 && b - a < LUAI_MAXCSTACK)) return luaL_error(L, "too many results to unpack");
    return luaB_unpack(L);
}
/* the string library's own goes round n times whatever comes of it: an empty string, for minutes */
static int sc_rep(lua_State *L)
{
    size_t l;
    const char *s = luaL_checklstring(L, 1, &l);
    double n = luaL_checknumber(L, 2);
    if (!l || !(n >= 1)) { lua_pushliteral(L, ""); return 1; }
    if (n * (double)l > SL_SCRIPT_MEM) return luaL_error(L, "the string would be too long");
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = (int)n; i > 0; i--) luaL_addlstring(&b, s, l);
    luaL_pushresult(&b);
    return 1;
}

/* its files: one folder, plain names, so many bytes in all */
static const char *sc_name(lua_State *L, char *path, size_t room)
{
    size_t n;
    const char *s = luaL_checklstring(L, 1, &n);
    bool ok = n > 0 && n <= 40 && s[0] != '.' && s[0] != ' ' && s[n - 1] != '.' && s[n - 1] != ' ';
    for (size_t i = 0; ok && i < n; i++) if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == '-' || s[i] == '_' || s[i] == ' ')) ok = false;
    if (!ok) luaL_error(L, "a file's name is 1 to 40 of a-z 0-9 . - _ and spaces");
    snprintf(path, room, "%s/%s", sc.keep, s);
    return s;
}
/* everything there, or all but one: its files and bytes. The names go into the table on top when list is set */
static int sc_kept(lua_State *L, const char *but, long long *bytes, bool list)
{
    DIR *d = opendir(sc.keep);
    int n = 0;
    *bytes = 0;
    if (!d) return 0;
    char names[SL_SCRIPT_FILES][42];
    for (struct dirent *e; n < SL_SCRIPT_FILES && (e = readdir(d));)
    {
        char p[900];
        struct stat st;
        if (e->d_name[0] == '.' || strlen(e->d_name) > 40 || (but && !strcmp(e->d_name, but))) continue;
        snprintf(p, sizeof p, "%s/%s", sc.keep, e->d_name);
        if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        *bytes += st.st_size;
        memcpy(names[n++], e->d_name, strlen(e->d_name) + 1);
    }
    closedir(d);                         /* before Lua, which may leave by the back door */
    for (int i = 0; list && i < n; i++) { lua_pushstring(L, names[i]); lua_rawseti(L, -2, i + 1); }
    return n;
}
static int sc_read(lua_State *L)
{
    char p[700];
    struct stat st;
    sc_name(L, p, sizeof p);
    if (stat(p, &st) || !S_ISREG(st.st_mode)) { lua_pushnil(L); return 1; }
    if (st.st_size > SL_SCRIPT_READ) return luaL_error(L, "the file is too big to read");
    size_t want = (size_t)st.st_size, got = 0;
    char *b = lua_newuserdata(L, want + 1);
    int fd = open(p, O_RDONLY);
    for (ssize_t r; fd >= 0 && got < want && (r = read(fd, b + got, want - got)) > 0;) got += (size_t)r;
    if (fd >= 0) close(fd);
    if (got != want) { lua_pushnil(L); return 1; }
    lua_pushlstring(L, b, got);
    return 1;
}
static int sc_write(lua_State *L)        /* true, or false when the card would not */
{
    char p[700], t[700];
    size_t n;
    long long have;
    const char *name = sc_name(L, p, sizeof p), *s = luaL_checklstring(L, 2, &n);
    if (n > SL_SCRIPT_READ) return luaL_error(L, "more than %d KB in one file", SL_SCRIPT_READ / 1024);
    int files = sc_kept(L, name, &have, false);
    if (files >= SL_SCRIPT_FILES) return luaL_error(L, "more than %d files", SL_SCRIPT_FILES);
    if (have + (long long)n > SL_SCRIPT_KEEP) return luaL_error(L, "more than %d MB of files", SL_SCRIPT_KEEP / 1024 / 1024);
    mkdir(sc.keep, 0777);
    snprintf(t, sizeof t, "%s/.new", sc.keep);
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    size_t put = 0;
    for (ssize_t r; fd >= 0 && put < n && (r = write(fd, s + put, n - put)) > 0;) put += (size_t)r;
    bool ok = fd >= 0 && put == n && !fsync(fd);
    if (fd >= 0 && close(fd)) ok = false;
    if (ok) ok = !rename(t, p);
    if (!ok) unlink(t);
    lua_pushboolean(L, ok);
    return 1;
}
static int sc_list(lua_State *L) { long long b; lua_newtable(L); sc_kept(L, NULL, &b, true); return 1; }
static int sc_remove(lua_State *L) { char p[700]; sc_name(L, p, sizeof p); lua_pushboolean(L, !unlink(p)); return 1; }

/* questions for the page */
static void sc_may(lua_State *L, unsigned what, const char *name)
{
    if (!(sc.may & what)) luaL_error(L, "the add-on didn't ask for \"%s\"", name);
}
static bool sc_ask(int what, int arg, const char *text, struct sl_script_ask *out)
{
    struct timespec t;
    clock_gettime(SC_CLOCK, &t);
    t.tv_sec += 3;                       /* a page that is gone never answers */
    pthread_mutex_lock(&sc.lock);
    memset(&sc.ask, 0, sizeof sc.ask);
    sc.ask.what = what;
    sc.ask.arg = arg;
    if (text) sc_words(sc.ask.text, sizeof sc.ask.text, text, strlen(text));
    sc.asking = 1;
    int e = 0;
    while (sc.asking == 1 && !sc.stop && !e) e = pthread_cond_timedwait(&sc.told, &sc.lock, &t);
    bool ok = sc.asking == 2 && sc.ask.ok;
    if (out) *out = sc.ask;
    sc.asking = 0;
    pthread_mutex_unlock(&sc.lock);
    return ok;
}
static void sc_set(lua_State *L, const char *k, const char *s) { lua_pushstring(L, s); lua_setfield(L, -2, k); }
static void sc_setn(lua_State *L, const char *k, int n) { lua_pushinteger(L, n); lua_setfield(L, -2, k); }
static void sc_song(lua_State *L, const struct sl_script_ask *q)
{
    lua_newtable(L);
    sc_set(L, "title", q->title); sc_set(L, "artist", q->artist); sc_set(L, "album", q->album);
    sc_setn(L, "length", q->length);
}
static int sc_now(lua_State *L)          /* nil when nothing is loaded */
{
    struct sl_script_ask q;
    sc_may(L, SL_MAY_MUSIC_READ, "music-read");
    if (!sc_ask(SL_ASK_NOW, 0, NULL, &q)) { lua_pushnil(L); return 1; }
    sc_song(L, &q);
    sc_setn(L, "elapsed", q.elapsed); sc_setn(L, "volume", q.volume);
    lua_pushboolean(L, q.playing); lua_setfield(L, -2, "playing");
    return 1;
}
static int sc_control(lua_State *L, int what, int arg)
{
    sc_may(L, SL_MAY_MUSIC_CONTROL, "music-control");
    lua_pushboolean(L, sc_ask(what, arg, NULL, NULL));
    return 1;
}
static int sc_play(lua_State *L) { return sc_control(L, SL_ASK_PLAY, 0); }
static int sc_pause(lua_State *L) { return sc_control(L, SL_ASK_PAUSE, 0); }
static int sc_next(lua_State *L) { return sc_control(L, SL_ASK_NEXT, 0); }
static int sc_prev(lua_State *L) { return sc_control(L, SL_ASK_PREV, 0); }
static int sc_volume(lua_State *L) { return sc_control(L, SL_ASK_VOLUME, sc_int(L, 1, 0, 100)); }
static int sc_songs(lua_State *L)
{
    struct sl_script_ask q;
    sc_may(L, SL_MAY_LIBRARY, "library");
    lua_pushinteger(L, sc_ask(SL_ASK_SONGS, 0, NULL, &q) ? q.number : 0);
    return 1;
}
static int sc_one_song(lua_State *L)
{
    struct sl_script_ask q;
    sc_may(L, SL_MAY_LIBRARY, "library");
    if (sc_ask(SL_ASK_SONG, sc_int(L, 1, 0, 10000000), NULL, &q)) sc_song(L, &q);
    else lua_pushnil(L);
    return 1;
}
static int sc_notify(lua_State *L)
{
    sc_may(L, SL_MAY_NOTIFY, "notify");
    lua_pushboolean(L, sc_ask(SL_ASK_NOTIFY, 0, luaL_checkstring(L, 1), NULL));
    return 1;
}

static const luaL_Reg sc_screen[] = { { "size", sc_size }, { "clear", sc_clear }, { "rect", sc_rect }, { "frame", sc_frame },
    { "line", sc_line }, { "circle", sc_circle }, { "text", sc_text }, { NULL, NULL } };
static const luaL_Reg sc_files[] = { { "read", sc_read }, { "write", sc_write }, { "list", sc_list }, { "remove", sc_remove }, { NULL, NULL } };
static const luaL_Reg sc_music[] = { { "now", sc_now }, { "play", sc_play }, { "pause", sc_pause }, { "next", sc_next },
    { "prev", sc_prev }, { "volume", sc_volume }, { NULL, NULL } };
static const luaL_Reg sc_library[] = { { "songs", sc_songs }, { "song", sc_one_song }, { NULL, NULL } };
static const luaL_Reg sc_math[] = { { "floor", sc_floor }, { "ceil", sc_ceil }, { "abs", sc_abs }, { "sin", sc_sin }, { "cos", sc_cos },
    { "atan2", sc_atan2 }, { "sqrt", sc_sqrt }, { "min", sc_min }, { "max", sc_max }, { "random", sc_random }, { NULL, NULL } };
static const struct { const char *name; lua_CFunction f; } sc_alone[] = { { "redraw", sc_redraw }, { "every", sc_every },
    { "close", sc_close }, { "ms", sc_time }, { "clock", sc_clock }, { "notify", sc_notify }, { "unpack", sc_unpack } };

/* in place of the string library's */
static const struct { const char *name; lua_CFunction f; } sc_ours[] = { { "rep", sc_rep }, { "find", sc_find }, { "match", sc_match },
    { "gmatch", sc_gmatch }, { "gsub", sc_gsub } };

/* everything Lua brings that could load code, reach outside or see into another function */
static const char *const sc_gone[] = { "collectgarbage", "dofile", "gcinfo", "getfenv", "load", "loadfile", "loadstring", "newproxy",
    "print", "require", "module", "setfenv", "stripdebug" };

static int sc_build(lua_State *L)        /* protected: memory may run out in here too */
{
    lua_pushcfunction(L, luaopen_base); lua_call(L, 0, 0);
    lua_pushcfunction(L, luaopen_table); lua_call(L, 0, 0);
    lua_pushcfunction(L, luaopen_string); lua_call(L, 0, 0);
    for (size_t i = 0; i < sizeof sc_gone / sizeof *sc_gone; i++) { lua_pushnil(L); lua_setglobal(L, sc_gone[i]); }
    lua_getglobal(L, "string");
    lua_pushnil(L); lua_setfield(L, -2, "dump");
    lua_pushnil(L); lua_setfield(L, -2, "gfind");
    for (size_t i = 0; i < sizeof sc_ours / sizeof *sc_ours; i++) { lua_pushcfunction(L, sc_ours[i].f); lua_setfield(L, -2, sc_ours[i].name); }
    lua_pop(L, 1);
    luaL_register(L, "screen", sc_screen);
    luaL_register(L, "files", sc_files);
    luaL_register(L, "music", sc_music);
    luaL_register(L, "library", sc_library);
    luaL_register(L, "math", sc_math);
    lua_pushnumber(L, 3.14159265358979323846); lua_setfield(L, -2, "pi");
    lua_settop(L, 0);
    for (size_t i = 0; i < sizeof sc_alone / sizeof *sc_alone; i++) { lua_pushcfunction(L, sc_alone[i].f); lua_setglobal(L, sc_alone[i].name); }
    return 0;
}

/* ---- its thread */
static void sc_guard(void)
{
    sc.until = sc_ms() + SL_SCRIPT_MS;
    sc.late = false;
    lua_sethook(sc.L, sc_hook, LUA_MASKCOUNT, 100);
}
static bool sc_fail(const char *s)
{
    pthread_mutex_lock(&sc.lock);
    if (!sc.why[0]) sc_words(sc.why, sizeof sc.why, s ? s : "?", s ? strlen(s) : 1);
    pthread_mutex_unlock(&sc.lock);
    return false;
}
/* One way in, all of it protected: the source to run, or a function by name (none there is no mistake) */
struct sc_way { const char *src; size_t n; const char *name; const struct sc_event *e; };
static int sc_go(lua_State *L)
{
    const struct sc_way *w = lua_touserdata(L, 1);
    lua_settop(L, 0);
    if (w->src)
    {
        sc_build(L);
        if (w->n && w->src[0] == LUA_SIGNATURE[0]) return luaL_error(L, "not a script");
        if (luaL_loadbuffer(L, w->src, w->n, "=main.lua")) return lua_error(L);
        lua_call(L, 0, 0);
        lua_pushliteral(L, "key");
        lua_rawget(L, LUA_GLOBALSINDEX);
        sc.keys = lua_isfunction(L, -1);
        return 0;
    }
    static const char *const phases[] = { "down", "move", "up" };
    lua_pushstring(L, w->name);
    lua_rawget(L, LUA_GLOBALSINDEX);
    if (!lua_isfunction(L, -1)) return 0;
    int args = 0;
    if (w->e && w->e->kind <= SL_TOUCH_UP) { lua_pushstring(L, phases[w->e->kind]); lua_pushinteger(L, w->e->x); lua_pushinteger(L, w->e->y); args = 3; }
    else if (w->e) { lua_pushstring(L, w->e->key); args = 1; }
    lua_call(L, args, 0);
    return 0;
}
static bool sc_call(struct sc_way w)
{
    lua_State *L = sc.L;
    sc_guard();
    int e = lua_cpcall(L, sc_go, &w);
    bool ok = !e && !sc.late;
    if (!ok && !sc.stop) sc_fail(e == LUA_ERRMEM ? "out of memory" : e && lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : sc.late ? "took too long" : "stopped with an error");
    lua_settop(L, 0);
    return ok;
}
static bool sc_draw(void)
{
    struct sl_script_view *v = sc.view[0];
    v->n = 0;
    v->back = 0;
    sc.text_n = 0;
    sc.paint = 0;
    sc.redraw = false;
    sc.drawing = true;
    bool ok = sc_call((struct sc_way){ .name = "draw" });
    sc.drawing = false;
    if (!ok) return false;
    pthread_mutex_lock(&sc.lock);
    sc.view[0] = sc.view[1];
    sc.view[1] = v;
    sc.fresh = true;
    pthread_mutex_unlock(&sc.lock);
    return true;
}
static bool sc_life(void)
{
    char *src = malloc(SL_SCRIPT_SRC + 1);
    int fd = open(sc.main_lua, O_RDONLY);
    size_t n = 0;
    for (ssize_t r; src && fd >= 0 && n <= SL_SCRIPT_SRC && (r = read(fd, src + n, SL_SCRIPT_SRC + 1 - n)) > 0;) n += (size_t)r;
    if (fd >= 0) close(fd);
    bool ok = src && fd >= 0 && n && n <= SL_SCRIPT_SRC;
    if (!ok) sc_fail(n > SL_SCRIPT_SRC ? "main.lua is too big" : "main.lua can't be read");
    else ok = sc_call((struct sc_way){ .src = src, .n = n });
    free(src);
    sc.redraw = true;
    while (ok && !sc.stop && !sc.close)
    {
        struct sc_event e;
        bool any = false;
        pthread_mutex_lock(&sc.lock);
        bool shown = !sc.fresh;          /* the page has the last one: no use in drawing faster than it looks */
        pthread_mutex_unlock(&sc.lock);
        if (sc.redraw && shown && !(ok = sc_draw())) break;
        pthread_mutex_lock(&sc.lock);
        bool rests = sc_ms() - sc.looked > 1000;
        long long wait = sc.tick_ms && !rests ? sc.tick_at - sc_ms() : 60000;
        if (!sc.ev_n && !sc.stop && wait > 0 && (!sc.redraw || sc.fresh))
        {
            struct timespec t;
            clock_gettime(SC_CLOCK, &t);
            t.tv_sec += wait / 1000;
            t.tv_nsec += wait % 1000 * 1000000;
            if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&sc.wake, &sc.lock, &t);
        }
        if (sc.ev_n) { any = true; e = sc.ev[sc.ev_at]; sc.ev_at = (sc.ev_at + 1) % SC_EVENTS; sc.ev_n--; }
        pthread_mutex_unlock(&sc.lock);
        if (sc.stop) break;
        if (any) ok = sc_call((struct sc_way){ .name = e.kind == 3 ? "key" : "touch", .e = &e });
        if (ok && !sc.close && sc.tick_ms && !rests && sc_ms() >= sc.tick_at)
        {
            sc.tick_at = sc_ms() + sc.tick_ms;
            ok = sc_call((struct sc_way){ .name = "tick" });
        }
    }
    return ok;
}
static void *sc_thread(void *arg)
{
    char here;
    (void)arg;
    sc.stack_low = (uintptr_t)&here - (SC_STACK - 96 * 1024);
    sc.L = lua_newstate(sc_alloc, NULL);
    bool ok = sc.L ? sc_life() : sc_fail("out of memory");
    if (sc.L) lua_close(sc.L);
    sc.L = NULL;
    pthread_mutex_lock(&sc.lock);
    sc.state = ok || sc.stop ? SL_SCRIPT_DONE : SL_SCRIPT_FAILED;
    pthread_mutex_unlock(&sc.lock);
    return NULL;
}

/* ---- the page's side */
bool sl_script_start(const char *main_lua, const char *keep_dir, unsigned may, int w, int h)
{
    if (sc.state != SL_SCRIPT_OFF) return false;
    for (int i = 0; i < 3; i++) if (!(sc.view[i] = calloc(1, sizeof *sc.view[i]))) goto no;
    snprintf(sc.main_lua, sizeof sc.main_lua, "%s", main_lua);
    snprintf(sc.keep, sizeof sc.keep, "%s", keep_dir);
    sc.may = may; sc.w = w; sc.h = h;
    sc.stop = sc.keys = sc.fresh = sc.late = sc.drawing = sc.redraw = sc.close = false;
    sc.why[0] = '\0';
    sc.looked = sc_ms();
    sc.ev_at = sc.ev_n = sc.asking = sc.tick_ms = 0;
    sc.mem = 0;
    sc.state = SL_SCRIPT_RUNNING;
    pthread_condattr_t by;
    pthread_condattr_init(&by);
#ifdef __linux__
    pthread_condattr_setclock(&by, SC_CLOCK);
#endif
    pthread_cond_init(&sc.wake, &by);
    pthread_cond_init(&sc.told, &by);
    pthread_condattr_destroy(&by);
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, SC_STACK);
    int e = pthread_create(&sc.thread, &a, sc_thread, NULL);
    pthread_attr_destroy(&a);
    if (!e) return true;
    sc.state = SL_SCRIPT_OFF;
no:
    for (int i = 0; i < 3; i++) { free(sc.view[i]); sc.view[i] = NULL; }
    return false;
}
void sl_script_stop(void)
{
    pthread_mutex_lock(&sc.lock);
    if (sc.state == SL_SCRIPT_RUNNING)
    {
        sc.stop = true;
        pthread_cond_broadcast(&sc.wake);
        pthread_cond_broadcast(&sc.told);
    }
    pthread_mutex_unlock(&sc.lock);
}
int sl_script_state(char *why, size_t n)
{
    pthread_mutex_lock(&sc.lock);
    int s = sc.state;
    if (why && n) snprintf(why, n, "%s", sc.why);
    pthread_mutex_unlock(&sc.lock);
    return s;
}
bool sl_script_collect(void)
{
    int s = sl_script_state(NULL, 0);
    if (s == SL_SCRIPT_RUNNING) return false;
    if (s == SL_SCRIPT_OFF) return true;
    pthread_join(sc.thread, NULL);
    pthread_cond_destroy(&sc.wake);
    pthread_cond_destroy(&sc.told);
    for (int i = 0; i < 3; i++) { free(sc.view[i]); sc.view[i] = NULL; }
    sc.state = SL_SCRIPT_OFF;
    return true;
}
static void sc_post(const struct sc_event *e)
{
    pthread_mutex_lock(&sc.lock);
    if (sc.state == SL_SCRIPT_RUNNING)
    {
        struct sc_event *last = sc.ev_n ? &sc.ev[(sc.ev_at + sc.ev_n - 1) % SC_EVENTS] : NULL;
        if (last && last->kind == SL_TOUCH_MOVE && e->kind == SL_TOUCH_MOVE) *last = *e;   /* an app that is behind gets where the finger is */
        else if (sc.ev_n < SC_EVENTS) sc.ev[(sc.ev_at + sc.ev_n++) % SC_EVENTS] = *e;
        pthread_cond_signal(&sc.wake);
    }
    pthread_mutex_unlock(&sc.lock);
}
void sl_script_touch(int phase, int x, int y) { sc_post(&(struct sc_event){ .kind = (uint8_t)phase, .x = (int16_t)x, .y = (int16_t)y }); }
void sl_script_key(const char *name) { struct sc_event e = { .kind = 3 }; snprintf(e.key, sizeof e.key, "%s", name); sc_post(&e); }
bool sl_script_keys(void) { return sc.state == SL_SCRIPT_RUNNING && sc.keys; }
const struct sl_script_view *sl_script_look(void)
{
    const struct sl_script_view *v = NULL;
    pthread_mutex_lock(&sc.lock);
    long long now = sc_ms();
    if (now - sc.looked > 1000) pthread_cond_signal(&sc.wake);   /* it may have been resting */
    sc.looked = now;
    if (sc.fresh)
    {
        struct sl_script_view *t = sc.view[1];
        sc.view[1] = sc.view[2];
        v = sc.view[2] = t;
        sc.fresh = false;
        pthread_cond_signal(&sc.wake);
    }
    pthread_mutex_unlock(&sc.lock);
    return v;
}
bool sl_script_asked(struct sl_script_ask *q)
{
    pthread_mutex_lock(&sc.lock);
    bool any = sc.asking == 1;
    if (any) *q = sc.ask;
    pthread_mutex_unlock(&sc.lock);
    return any;
}
void sl_script_answer(const struct sl_script_ask *q)
{
    pthread_mutex_lock(&sc.lock);
    if (sc.asking == 1) { sc.ask = *q; sc.asking = 2; pthread_cond_signal(&sc.told); }
    pthread_mutex_unlock(&sc.lock);
}
#endif
