/* Renders the R1 boot menu (the Gabagool Launcher) off the device:
 *   cc -std=gnu99 -O1 bootloader/boot-menu-preview.c -o /tmp/boot-menu-preview
 *   /tmp/boot-menu-preview [config.cfg [name ...]]
 * writes launcher-<row>.ppm (three rows), launcher-others-<row>.ppm (four,
 * with other OSes on the card), others.ppm (their list, by the names given),
 * tools.ppm, card-missing.ppm, card-bad.ppm and other-failed.ppm */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
typedef unsigned short fb_data;
#define FB_RGBPACK(r, g, b) ((fb_data)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define HZ 100
#include "sloppy_boot_menu.h"

static void save(const char *name)
{
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6\n%d %d\n255\n", SB_W, SB_H);
    for (int i = 0; i < SB_W * SB_H; i++)
    {
        fb_data p = sb_frame[i];
        unsigned char rgb[3] = { (p >> 11) << 3 | (p >> 13), ((p >> 5) & 63) << 2 | ((p >> 9) & 3), (p & 31) << 3 | ((p >> 2) & 7) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    char name[40];
    const char *stand_in[3] = { "My first OS", "My second OS", "My third OS" };
    const char *const *names = argc > 2 ? (const char *const *)argv + 2 : stand_in;
    int others = argc > 2 ? argc - 2 : 3;
    if (others > 3) others = 3;
    if (argc > 1 && argv[1][0]) sb_load_accent(argv[1]);
    for (int k = 0; k < 3; k++)
    {
        sb_draw_main(sb_order[k], 0);
        snprintf(name, sizeof name, "launcher-%d.ppm", k);
        save(name);
    }
    for (int k = 0; k < 4; k++)
    {
        sb_draw_main(sb_order4[k], others);
        snprintf(name, sizeof name, "launcher-others-%d.ppm", k);
        save(name);
    }
    sb_draw_others(names, others, 0);
    save("others.ppm");
    sb_draw_tools(0, "HiBy R1  1.6.3");
    save("tools.ppm");
    sb_draw_card(false);
    save("card-missing.ppm");
    sb_draw_card(true);
    save("card-bad.ppm");
    sb_draw_other();
    save("other-failed.ppm");
    return 0;
}
