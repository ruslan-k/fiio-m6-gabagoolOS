/* start_picture for the tests: the same program, its flash part nandsim's, its screen a file ($SP_TEST_FB, two
 * pages of 480 x 800), and made to crash, hang or be cut off where $SP_TEST_AT says ("crash:attached"). GPLv2+. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
static int fb_yoffset(void) { const char *p = getenv("SP_TEST_PAN"); FILE *f = p ? fopen(p, "r") : NULL; int v = 0; if (f) { if (fscanf(f, "%d", &v) != 1) v = 0; fclose(f); } return v; }
static int test_ioctl(int fd, unsigned long what, void *arg)
{
    if (what == FBIOGET_VSCREENINFO)
    {
        struct fb_var_screeninfo *v = arg;
        memset(v, 0, sizeof *v);
        v->xres = 480; v->yres = 800; v->yres_virtual = 1600; v->bits_per_pixel = getenv("SP_TEST_BPP") ? 32 : 16; v->yoffset = (unsigned)fb_yoffset();
        return 0;
    }
    if (what == FBIOGET_FSCREENINFO) { struct fb_fix_screeninfo *f = arg; memset(f, 0, sizeof *f); f->line_length = 960; f->smem_len = 2 * 768000; return 0; }
    if (what == FBIOPAN_DISPLAY) return 0;
    return ioctl(fd, what, arg);
}
static void hook(const char *name)
{
    const char *at = getenv("SP_TEST_AT"), *c = at ? strchr(at, ':') : NULL;
    if (!c || strcmp(c + 1, name)) return;
    if (!strncmp(at, "crash", 5)) { raise(SIGSEGV); }
    if (!strncmp(at, "hang", 4)) for (;;) pause();
    if (!strncmp(at, "cut", 3))                  /* the power goes: the flash as it is now is kept, the rest is not looked at */
    {
        char cmd[300];
        snprintf(cmd, sizeof cmd, "%s", getenv("SP_TEST_CUT"));
        if (system(cmd)) { }
        unsetenv("SP_TEST_AT");
    }
}
static const char *test_fb(void) { const char *p = getenv("SP_TEST_FB"); return p ? p : "/nowhere"; }
#define ioctl(fd, what, arg) test_ioctl(fd, what, arg)
#define SP_PART "NAND simulator partition 0"
#define SP_FB test_fb()
#define SP_HOOK(name) hook(name)
#define SP_PLAY_S 6
#include "../start_picture.c"
