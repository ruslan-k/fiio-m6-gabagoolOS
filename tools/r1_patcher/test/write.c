/* What GabagoolOS writes, into the folder it is told, and the same way: start-picture.c itself. GPLv2+.
 *   write keep <dir> <seed> <chosen: 0 or 1>   the boot menu's question: prints 1 when the GIF is left playing
 *   write pic <dir> <seed> | light <dir> <level> | gif <dir> <file> <w> <h> <seed> | firstgif <dir> <file> <seed>
 * with $CUT_AT=n the flash is kept as it is at its n-th step ($SP_TEST_CUT) and it goes no further. 0 done, 9 cut. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static int step;
static void at(void)
{
    const char *c = getenv("CUT_AT");
    if (!c || ++step != atoi(c)) return;
    if (system(getenv("SP_TEST_CUT"))) { }
    _exit(9);
}
#define SP_STEP(name) at()
#include "../../../firmware/target/hosted/hiby/start-picture.c"
#include "../../../apps/sloppy/sloppy_gif.h"
int main(int argc, char **argv)
{
    static uint16_t px[SP_W * SP_H];
    if (argc < 4) return 2;
    int r;
    if (!strcmp(argv[1], "pic"))
    {
        srand((unsigned)atoi(argv[3]));
        for (int i = 0; i < SP_W * SP_H; i++) px[i] = (uint16_t)rand();
        r = sp_copy_put(argv[2], px, SP_W, SP_H, (uint32_t)atoi(argv[3]));
    }
    else if (!strcmp(argv[1], "light")) r = sp_light_put(argv[2], atoi(argv[3]));
    else if (!strcmp(argv[1], "firstgif"))
    {
        struct sl_gif *g = malloc(sizeof *g);
        int fd = open(argv[3], O_RDONLY);
        if (sl_gif_open(g, fd) || g->w > SP_W || g->h > SP_H || sl_gif_next(g, px) < 0) return 3;
        r = sp_copy_put(argv[2], px, g->w, g->h, (uint32_t)atoi(argv[4]));
        if (r >= 0) r = sp_gif_put(argv[2], argv[3], g->w, g->h, (uint32_t)atoi(argv[4]));
    }
    else if (!strcmp(argv[1], "keep") && argc > 4) r = sp_start_keep(argv[2], atoi(argv[4]) != 0, (uint32_t)atoi(argv[3]));
    else if (!strcmp(argv[1], "remove")) { sp_copy_remove(argv[2]); r = 0; }
    else return 2;
    printf("%d\n", r);
    return r < 0;
}
