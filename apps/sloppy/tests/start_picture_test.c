/* cc -Ibootloader -Ifirmware/target/hosted/hiby apps/sloppy/tests/start_picture_test.c -o /tmp/start_picture_test
 * The start picture's copy inside the player (start-picture.c): the program stopped at every step of writing it
 * leaves the old one or the new one, whole; anything not whole is refused; drawn as the boot menu draws it. */
#include <assert.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
static int cut_at, step, keep_kb;
#define SP_STEP(name) do { if (++step == cut_at) _exit(99); } while (0)
#define SP_KEEP_KB keep_kb
#include "start-picture.c"
typedef unsigned short fb_data;
#define FB_RGBPACK(r, g, b) ((fb_data)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define HZ 100
#include "sloppy_boot_menu.h"
static char dir[200];
static unsigned char file[SP_HEAD + SP_W * SP_H * 2 + 9];
static uint16_t a[SP_W * SP_H], b[SP_W * SP_H], out[SP_W * SP_H];
static ssize_t get(const char *name) { char p[300]; snprintf(p, sizeof p, "%s/%s", dir, name); return sp_read_all(p, file, sizeof file); }
static void set(const char *name, const void *d, size_t n)
{ char p[300]; snprintf(p, sizeof p, "%s/%s", dir, name); FILE *f = fopen(p, "wb"); assert(f && fwrite(d, 1, n, f) == n && !fclose(f)); }
/* whole and which: 1 a, 2 b, 0 none */
static int which(void)
{
    struct sp_head h;
    ssize_t n = get(SP_FILE);
    if (n < 0) return 0;
    assert(sp_whole(file, (size_t)n, &h));
    if (h.src == 1) { assert(h.w == 480 && h.h == 800 && !memcmp(file + SP_HEAD, a, 768000)); return 1; }
    assert(h.src == 2 && h.w == 350 && h.h == 252 && !memcmp(file + SP_HEAD, b, 350 * 252 * 2));
    return 2;
}
static int child(int cut, int kind)
{
    pid_t pid = fork();
    if (!pid)
    {
        cut_at = cut; step = 0;
        _exit(kind == 3 ? sp_light_put(dir, 33) != SP_OK : kind == 2 ? sp_copy_put(dir, b, 350, 252, 2) != SP_OK : sp_copy_put(dir, a, 480, 800, 1) != SP_OK);
    }
    int st;
    assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st));
    return WEXITSTATUS(st);
}
int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(dir, sizeof dir, "%s/start-picture-test-%d", t ? t : "/tmp", (int)getpid());
    srand(7);
    for (int i = 0; i < SP_W * SP_H; i++) { a[i] = (uint16_t)rand(); b[i] = (uint16_t)rand(); }
    assert(sp_copy_put(dir, a, 480, 800, 1) == SP_OK && which() == 1 && sp_copy_is(dir, 1) && !sp_copy_is(dir, 2));
    assert(sp_copy_put(dir, a, 480, 800, 1) == SP_SAME);
    /* stopped at every step, over an old one and over none */
    int cuts = 0, olds = 0, news = 0;
    for (int from = 1; from >= 0; from--)
        for (int k = 1;; k++)
        {
            if (from) { assert(child(0, 1) <= 1 && which() == 1); } else sp_copy_remove(dir);
            int r = child(k, 2);
            if (r == 0) { assert(which() == 2); break; }
            assert(r == 99);
            int w = which();
            assert(w == from || w == 2);
            cuts++; if (w == 2) news++; else olds++;
            assert(child(0, 2) == 0 || which() == 2);      /* and the next try puts it right */
            assert(which() == 2);
        }
    printf("PASS: stopped at each of %d steps of writing the copy: %d times the old one (or none), %d the new one, never a part\n", cuts, olds, news);
    assert(sp_light_put(dir, 45) == SP_OK && sp_light_put(dir, 45) == SP_SAME);
    for (int k = 1;; k++)
    {
        sp_light_put(dir, 45);
        int r = child(k, 3);
        ssize_t n = get(SP_LIGHT);
        int v = sp_light_read((char *)file, (size_t)n);
        assert(v == 45 || v == 33);
        if (!r) { assert(v == 33); break; }
    }
    static const char *bad[] = { "", "\n", "0\n", "101\n", "45", "45\n\n", "-5\n", "4 5\n", "999\n", "1000\n", "x\n" };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) assert(!sp_light_read(bad[i], strlen(bad[i])));
    assert(sp_light_read("1\n", 2) == 1 && sp_light_read("100\n", 4) == 100 && sp_light_put(dir, 0) < 0 && sp_light_put(dir, 101) < 0);
    printf("PASS: the light's level: whole or the old one, and nothing but 1 to 100\n");
    /* full: another picture can't be kept, and the old one, which is not the one chosen any more, goes; the room is asked first */
    assert(sp_copy_put(dir, a, 480, 800, 1) >= 0);
    keep_kb = 2000000000;
    assert(sp_copy_put(dir, b, 350, 252, 2) == SP_NO_ROOM && which() == 0);
    keep_kb = 0;
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit rl, was;
    getrlimit(RLIMIT_FSIZE, &was);
    for (int k = 0; k < 6; k++)
    {
        assert(sp_copy_put(dir, a, 480, 800, 1) >= 0);
        rl = was; rl.rlim_cur = (rlim_t)(k * 33000 + 10);
        setrlimit(RLIMIT_FSIZE, &rl);
        int r = sp_copy_put(dir, b, 350, 252, 2);
        setrlimit(RLIMIT_FSIZE, &was);
        assert(r == SP_FAILED && which() == 0 && get(SP_FILE ".new") < 0);
    }
    printf("PASS: no room, or it runs out half way: nothing kept, nothing left behind\n");
    /* the boot menu's question: another picture's copy goes, and is not left on the screen */
    assert(sp_copy_put(dir, a, 480, 800, 1) >= 0);
    assert(!sp_start_keep(dir, true, 1) && which() == 1);          /* the chosen one: it stays (nothing plays here) */
    assert(!sp_start_keep(dir, true, 2) && which() == 0);
    assert(sp_copy_put(dir, a, 480, 800, 1) >= 0 && !sp_start_keep(dir, false, 1) && which() == 0);   /* the switch off, the poster */
    /* a GIF: stopped at every step, whole or not there; too large, none */
    {
        char src[260], cmd[300];
        snprintf(src, sizeof src, "%s-card.gif", dir);
        for (int big = 0; big < 2; big++)
        {
            FILE *f = fopen(src, "wb");
            size_t len = big ? SP_GIF_MOST + 1 : 700001;
            for (size_t i = 0; i < len; i++) fputc(rand() & 255, f);
            fclose(f);
            if (big) { assert(sp_gif_put(dir, src, 350, 252, 10) == SP_NO_ROOM && get(SP_GIF) < 0); break; }
            int n = 0;
            for (int k = 1;; k++)
            {
                sp_gif_remove(dir);
                pid_t pid = fork();
                if (!pid) { cut_at = k; step = 0; _exit(sp_gif_put(dir, src, 350, 252, 9) != SP_OK); }
                int st;
                assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st));
                snprintf(cmd, sizeof cmd, "%s/" SP_GIF, dir);
                static unsigned char g[SP_HEAD + 700002];
                ssize_t r = sp_read_all(cmd, g, sizeof g);
                struct sp_head x;
                if (r >= 0) assert(r == SP_HEAD + 700001 && sp_head_read(g, &x) && x.gif && x.src == 9 && x.len == 700001 && x.px_crc == sp_crc(0, g + SP_HEAD, x.len));
                if (!WEXITSTATUS(st)) { assert(r > 0 && sp_gif_is(dir, 9) && !sp_gif_is(dir, 8) && sp_gif_put(dir, src, 350, 252, 9) == SP_SAME); break; }
                n++;
            }
            printf("PASS: a GIF stopped at each of %d steps: the whole of it or none\n", n);
        }
        unlink(src);
        assert(sp_gif_put(dir, src, 350, 252, 9) == SP_FAILED && get(SP_GIF ".new") < 0);
    }
    /* every kind of damage */
    struct sp_head h;
    assert(sp_copy_put(dir, b, 350, 252, 2) == SP_OK);
    ssize_t n = get(SP_FILE);
    static unsigned char good[sizeof file];
    memcpy(good, file, (size_t)n);
    int refused = 0;
    for (int k = 0; k < 4000; k++)
    {
        memcpy(file, good, (size_t)n);
        size_t len = (size_t)n;
        if (k % 4 == 0) len = (size_t)rand() % len;
        else if (k % 4 == 1) len += 1 + rand() % 8;
        else file[k % 4 == 2 ? rand() % SP_HEAD : rand() % n] ^= (unsigned char)(1 << rand() % 8);
        assert(!sp_whole(file, len, &h));
        refused++;
    }
    /* a header that is right about a wrong size */
    static const int size[][2] = { { 0, 10 }, { 10, 0 }, { 481, 10 }, { 10, 801 }, { 65535, 65535 } };
    for (unsigned i = 0; i < 5; i++) { struct sp_head x = { size[i][0], size[i][1], 0, 0, 100, false }; sp_head_make(file, &x); assert(!sp_head_read(file, &h)); }
    for (int k = 0; k < 40; k++) { memcpy(file, good, (size_t)n); file[SP_HEAD + rand() % 1000] ^= 4; set(SP_FILE, file, (size_t)n); assert(sp_copy_put(dir, b, 350, 252, 2) == SP_OK && which() == 2); }
    assert(sp_copy_put(dir, b, 481, 10, 3) < 0 && sp_copy_put(dir, b, 0, 10, 3) < 0);
    printf("PASS: %d damaged copies refused; one gone bad is written again\n", refused);
    /* drawn as the boot menu draws it, whatever its size */
    static unsigned char slbl[8 + SP_W * SP_H * 2];
    static const int wh[][2] = { { 480, 800 }, { 350, 252 }, { 64, 64 }, { 1, 1 }, { 480, 10 }, { 3, 800 }, { 479, 799 }, { 100, 3 }, { 240, 400 } };
    for (unsigned i = 0; i < sizeof wh / sizeof *wh; i++)
    {
        int w = wh[i][0], hh = wh[i][1];
        unsigned char hd[8] = { 'S', 'L', 'B', 'L', (unsigned char)w, (unsigned char)(w >> 8), (unsigned char)hh, (unsigned char)(hh >> 8) };
        memcpy(slbl, hd, 8); memcpy(slbl + 8, a, (size_t)w * hh * 2);
        assert(sb_draw_start(slbl, 8 + (long)w * hh * 2));
        sp_render(out, (unsigned char *)a, w, hh);
        assert(!memcmp(out, sb_frame, sizeof out));
    }
    printf("PASS: drawn pixel for pixel as the boot menu draws it\n");
    sp_copy_remove(dir); assert(!which());
    char cmd[300]; snprintf(cmd, sizeof cmd, "%s/" SP_LIGHT, dir); unlink(cmd); assert(!rmdir(dir));
    return 0;
}
