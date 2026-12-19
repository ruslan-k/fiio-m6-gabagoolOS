/* The Arcade's NES core and front end (apps/sloppy/nes) on the hand-made cartridge in
 * nes_testrom.h: picture, scroll, sound at two rates, pad, battery save, saved state, refused
 * files, and every allocation given back (malloc and friends renamed to the counting t_ ones). No
 * LVGL or Rockbox; run-nes-test.sh builds it, also with sanitizers. */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include "../gb/gb.h"
#include "../nes/nesemu.h"
#include "nes_testrom.h"

static long live_blocks, live_bytes;
void *t_malloc(size_t n)
{
    size_t *p = malloc(n + 16);
    if (!p) return NULL;
    p[0] = n;
    live_blocks++;
    live_bytes += (long)n;
    return (char *)p + 16;
}
void *t_calloc(size_t k, size_t n)
{
    void *p = t_malloc(k * n);
    if (p) memset(p, 0, k * n);
    return p;
}
void t_free(void *p)
{
    if (!p) return;
    size_t *h = (size_t *)((char *)p - 16);
    live_blocks--;
    live_bytes -= (long)h[0];
    free(h);
}
static int t_realloc_fails;               /* the next this many reallocs fail */
void *t_realloc(void *p, size_t n)
{
    if (t_realloc_fails) { t_realloc_fails--; return NULL; }
    void *q = t_malloc(n);
    if (q && p) { size_t o = ((size_t *)((char *)p - 16))[0]; memcpy(q, p, o < n ? o : n); t_free(p); }
    return q;
}
char *t_strdup(const char *s)
{
    char *d = t_malloc(strlen(s) + 1);
    if (d) strcpy(d, s);
    return d;
}

/* the core itself, for what the cartridge wrote in its RAM (after the C
 * library: nes_port.h renames the file calls) */
#include "../nes/nofrendo.h"

static char dir[256];
static uint8_t rom[NEST_SIZE];
static void put(const char *name, const void *b, size_t n)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    assert(fd >= 0 && write(fd, b, n) == (ssize_t)n);
    close(fd);
}
static long size_of(const char *name)
{
    char p[512];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return stat(p, &st) == 0 ? (long)st.st_size : -1;
}
static const char *at(const char *name)
{
    static char p[4][512];
    static int k;
    k = (k + 1) % 4;
    snprintf(p[k], sizeof p[k], "%s/%s", dir, name);
    return p[k];
}
static int open_test(void) { return nes_open(at("Test.nes"), at("Test")); }
static uint8_t px(int x, int y) { return nes_picture()[(y + NES_CUT) * NES_PITCH + NES_LEFT + NES_CUT + x] & 0x3f; }
static uint64_t now_us(void) { struct timeval t; gettimeofday(&t, NULL); return (uint64_t)t.tv_sec * 1000000 + t.tv_usec; }

/* the Arcade's picture: 240 x 224 at twice, 480 x 448 */
static uint16_t pic2x[480 * 448];
static void blit2x(void)
{
    const uint8_t *v = nes_picture();
    const uint16_t *pal = nes_palette565();
    for (int y = 0; y < NES_SHOW_H; y++)
    {
        const uint8_t *s = v + (y + NES_CUT) * NES_PITCH + NES_LEFT + NES_CUT;
        uint16_t *d = pic2x + y * 2 * 480;
        for (int x = 0; x < NES_SHOW_W; x++) d[2 * x] = d[2 * x + 1] = pal[s[x]];
        memcpy(d + 480, d, 480 * 2);
    }
}

int main(int argc, char **argv)
{
    snprintf(dir, sizeof dir, "%s", argc > 1 ? argv[1] : "/tmp/nes-test");
    mkdir(dir, 0777);
    long b0 = live_blocks, y0 = live_bytes;
    nest_make(rom);
    put("Test.nes", rom, sizeof rom);
    unlink(at("Test.sav"));

    /* the picture: the test palette's colours, columns that move a pixel a frame */
    nes_set_sample_hz(44100);
    assert(open_test() == 0 && nes_running() && !nes_error()[0]);
    assert(nes_fps_x100() == 6000);
    int16_t snd[2048 * 2];
    for (int i = 0; i < 10; i++) { nes_frame(0, true); nes_take_sound(snd, 2048); }
    uint8_t c = px(NES_SHOW_W / 2, NES_SHOW_H / 2);
    assert(c == 0x12 || c == 0x16 || c == 0x0f);
    int blue = 0, red = 0;
    for (int x = 0; x < NES_SHOW_W; x++) { blue += px(x, 100) == 0x12; red += px(x, 100) == 0x16; }
    assert(blue > 80 && red > 30);
    assert(nes_palette565()[0x12] && nes_palette565()[0x12] != nes_palette565()[0x16]);
    for (int f = 0; f < 5; f++)
    {
        uint8_t row[NES_SHOW_W];
        for (int x = 0; x < NES_SHOW_W; x++) row[x] = px(x, 100);
        nes_frame(0, true);
        nes_take_sound(snd, 2048);
        for (int x = 0; x + 1 < NES_SHOW_W; x++) assert(px(x, 100) == row[x + 1]);
    }
    printf("PASS: the picture: the cartridge's blue and red, its columns one pixel further each frame\n");

    /* the sound: a frame's worth at the rate asked for, a square wave */
    nes_frame(0, true);
    int n = nes_take_sound(snd, 2048);
    assert(n == 735 && nes_take_sound(snd, 2048) == 0);
    int flips = 0, loud = 0;
    for (int i = 1; i < n; i++) { flips += (snd[2 * i] < 0) != (snd[2 * i - 2] < 0); loud += abs(snd[2 * i]) > 1000; }
    assert(snd[0] == snd[1] && flips >= 10 && flips <= 20 && loud > n / 2);
    nes_set_sample_hz(48000);
    nes_frame(0, true);
    n = nes_take_sound(snd, 2048);
    flips = 0;
    for (int i = 1; i < n; i++) flips += (snd[2 * i] < 0) != (snd[2 * i - 2] < 0);
    assert(n == 800 && nes_sample_hz() == 48000 && flips >= 10 && flips <= 20);
    nes_set_sample_hz(44100);
    printf("PASS: the sound: 735 stereo frames a frame at 44.1 kHz, 800 at 48 kHz after a change, a 440 Hz square\n");

    /* the pad: the Arcade's Right and A are the NES's, as the cartridge reads them */
    nes_frame(GB_RIGHT | GB_A, true);
    nes_frame(GB_RIGHT | GB_A, true);
    rom_t *cart = nes_getptr()->cart;
    assert(cart->prg_ram[0] == 0x42 && cart->prg_ram[1] == 0x81);
    nes_frame(GB_UP | GB_START, true);
    assert(cart->prg_ram[1] == (NES_PAD_UP | NES_PAD_START));
    nes_frame(GB_RIGHT | GB_A, true);
    printf("PASS: the pad: Right and A held read 0x81 at $6001\n");

    /* a saved state, and the game back where it was */
    assert(nes_state_save(at("Test.state")) == 0 && size_of("Test.state.new") < 0 && size_of("Test.state") > 6449);
    /* (SNSS keeps the PPU's address, not the scroll latched for the next
     * frame, so the first frame after a load is drawn at the saved address;
     * from the second on it is the game's own scroll) */
    uint8_t scroll = nes_getptr()->mem->ram[0];
    static uint8_t want[NES_SHOW_W * NES_SHOW_H];
    nes_frame(0, true);
    nes_frame(0, true);
    for (int i = 0; i < NES_SHOW_W * NES_SHOW_H; i++) want[i] = px(i % NES_SHOW_W, i / NES_SHOW_W);
    for (int i = 0; i < 20; i++) nes_frame(0, true);
    assert(nes_getptr()->mem->ram[0] != (uint8_t)(scroll + 2));
    assert(nes_state_load(at("Test.state")) == 0 && nes_getptr()->mem->ram[0] == scroll);
    nes_frame(0, true);
    nes_frame(0, true);
    assert(nes_getptr()->mem->ram[0] == (uint8_t)(scroll + 2));
    for (int i = 0; i < NES_SHOW_W * NES_SHOW_H; i++) assert(px(i % NES_SHOW_W, i / NES_SHOW_W) == want[i]);
    /* cut short: refused, the game as it was */
    {
        static uint8_t cut[3000];
        int fd = open(at("Test.state"), O_RDONLY);
        assert(fd >= 0 && read(fd, cut, sizeof cut) == (ssize_t)sizeof cut);
        close(fd);
        put("Cut.state", cut, sizeof cut);
        uint8_t s = nes_getptr()->mem->ram[0];
        assert(nes_state_load(at("Cut.state")) < 0 && nes_getptr()->mem->ram[0] == s && nes_running());
        nes_frame(0, true);
        assert(nes_getptr()->mem->ram[0] == (uint8_t)(s + 1));
    }
    printf("PASS: a saved state: 20 frames on and loaded, the game goes on from the save (picture and scroll); a cut one is refused\n");

    /* the battery save: written on close, whole, read back on open */
    nes_frame(GB_RIGHT | GB_A, true);
    nes_close();
    assert(!nes_running() && size_of("Test.sav") == 8192 && size_of("Test.sav.new") < 0);
    {
        uint8_t sv[8192];
        int fd = open(at("Test.sav"), O_RDWR);
        assert(fd >= 0 && read(fd, sv, sizeof sv) == (ssize_t)sizeof sv && sv[0] == 0x42 && sv[1] == 0x81);
        sv[2] = 0x99;                      /* a byte only the file has */
        assert(lseek(fd, 0, SEEK_SET) == 0 && write(fd, sv, sizeof sv) == (ssize_t)sizeof sv);
        close(fd);
    }
    assert(open_test() == 0 && nes_getptr()->cart->prg_ram[2] == 0x99);
    nes_close();
    printf("PASS: the battery save: 8192 bytes beside the cartridge, 0x42 and the last pad, no .new left; read back on open\n");

    /* files it refuses, each with a reason, none read past its end */
    {
        static uint8_t bad[NEST_SIZE];
        nest_make(bad);
        put("Cut.nes", bad, 16 + 100);
        assert(nes_open(at("Cut.nes"), at("Cut")) < 0 && nes_error()[0] && !nes_unsupported() && !nes_running());
        bad[6] = 0xF2; bad[7] = 0xF0;      /* mapper 255: no such chip here */
        put("Chip.nes", bad, sizeof bad);
        assert(nes_open(at("Chip.nes"), at("Chip")) < 0 && nes_error()[0] && nes_unsupported());
        memcpy(bad, "FDS\x1a", 4);
        put("Disk.fds", bad, 4096);
        assert(nes_open(at("Disk.fds"), at("Disk")) < 0 && nes_error()[0] && nes_unsupported());
        memcpy(bad, "NESM\x1a", 5);
        put("Music.nsf", bad, 4096);
        assert(nes_open(at("Music.nsf"), at("Music")) < 0 && nes_unsupported());
        put("Empty.nes", bad, 0);
        assert(nes_open(at("Empty.nes"), at("Empty")) < 0 && nes_error()[0] && !nes_unsupported());
        put("Junk.nes", "hello, this is not a cartridge at all", 37);
        assert(nes_open(at("Junk.nes"), at("Junk")) < 0 && nes_error()[0] && !nes_unsupported());
        assert(nes_open(at("Missing.nes"), at("Missing")) < 0 && nes_error()[0]);
    }
    assert(live_blocks == b0 && live_bytes == y0);
    printf("PASS: refused: cut short, an unknown chip (unsupported), a disk and a music file (unsupported), empty, junk, missing\n");

    /* the MMC3 copies (chip 176 here): the cartridge's graphics copied to RAM,
     * a CHR-RAM one with none to copy, and that copy's realloc failing */
    {
        static uint8_t big[16 + NEST_PRG + 32 * NEST_CHR];
        nest_make(big);
        big[6] &= 0x0F; big[7] = 0xB0;                     /* chip 176 */
        big[5] = 32;                                       /* 256 KB of graphics: the tiles, 32 times */
        for (int i = 1; i < 32; i++) memcpy(big + 16 + NEST_PRG + i * NEST_CHR, big + 16 + NEST_PRG, NEST_CHR);
        put("Copy.nes", big, sizeof big);
        assert(nes_chr_copy_kb(at("Copy.nes")) == 256 && nes_chr_copy_kb(at("Test.nes")) == 0 && nes_chr_copy_kb(at("Missing.nes")) == 0);
        assert(nes_open(at("Copy.nes"), at("Copy")) == 0 && nes_getptr()->cart->chr_ram_banks == 32);
        for (int i = 0; i < 10; i++) nes_frame(0, true);
        int b = 0, r = 0;
        for (int x = 0; x < NES_SHOW_W; x++) { b += px(x, 100) == 0x12; r += px(x, 100) == 0x16; }
        assert(b > 80 && r > 30);                          /* the tiles, from the copy */
        nes_close();
        t_realloc_fails = 1;
        assert(nes_open(at("Copy.nes"), at("Copy")) == 0 && !t_realloc_fails && nes_getptr()->cart->chr_ram_banks == 1);
        for (int i = 0; i < 10; i++) nes_frame(0, true);
        nes_close();
        big[5] = 0;                                        /* CHR-RAM: no graphics in the file */
        put("Ram.nes", big, 16 + NEST_PRG);
        assert(nes_chr_copy_kb(at("Ram.nes")) == 0);
        assert(nes_open(at("Ram.nes"), at("Ram")) == 0);
        for (int i = 0; i < 10; i++) nes_frame(0, true);
        nes_close();
        big[7] = 0x00; big[6] = (big[6] & 0x0F) | 0x40; big[5] = 32;   /* chip 4, the MMC3 itself: nothing copied */
        put("Mmc3.nes", big, sizeof big);
        assert(nes_chr_copy_kb(at("Mmc3.nes")) == 0);
    }
    assert(live_blocks == b0 && live_bytes == y0);
    printf("PASS: the MMC3 copies: 256 KB of graphics counted and copied, a failed copy plays on, a CHR-RAM cartridge opens\n");

    /* every byte back: a game of 100 frames, then fifty opens and closes */
    assert(open_test() == 0);
    printf("while a game runs: %ld blocks, %ld bytes on the heap; the core's own state, kept between games: %d bytes\n",
           live_blocks - b0, live_bytes - y0, (int)(sizeof(nes_t) + sizeof(nes6502_t) + sizeof(ppu_t) + sizeof(apu_t) + sizeof(mem_t) +
                                                sizeof(rom_t) + sizeof(mapper_t) + 2 * sizeof(input_t)));
    for (int i = 0; i < 100; i++) nes_frame(i & 8 ? GB_RIGHT : 0, (i & 1) != 0);
    nes_close();
    assert(live_blocks == b0 && live_bytes == y0);
    for (int i = 0; i < 50; i++) { assert(open_test() == 0); nes_frame(0, true); nes_close(); }
    assert(live_blocks == b0 && live_bytes == y0);
    printf("PASS: memory: nothing left after a game, or fifty, or the refused files\n");

    /* what a frame costs: the core and the Arcade's 2x picture, 600 frames */
    assert(open_test() == 0);
    uint64_t t0 = now_us();
    for (int i = 0; i < 600; i++) nes_frame(i % 40 < 20 ? GB_RIGHT : 0, true);
    uint64_t t1 = now_us();
    for (int i = 0; i < 600; i++) blit2x();
    uint64_t t2 = now_us();
    nes_close();
    /* x60: the harness's estimate of the R1 against this Mac (ui_test.c's PF_K) */
    printf("NES core: %.3f ms a frame on this Mac (x60: %.1f ms est. on the R1)\n", (t1 - t0) / 600000.0, (t1 - t0) / 600000.0 * 60);
    printf("NES 2x picture: %.3f ms a frame on this Mac (x60: %.1f ms est. on the R1)\n", (t2 - t1) / 600000.0, (t2 - t1) / 600000.0 * 60);
    assert(live_blocks == b0 && live_bytes == y0);
    return 0;
}
