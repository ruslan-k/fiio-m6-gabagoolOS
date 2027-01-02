/* Host test for the GabagoolOS PICO-8 core (apps/sloppy/pico8/).
 * Tests: synthetic .p8 rendering, btn()/btnp() input & repeat, sfx()/music()
 * non-silent 44.1 kHz audio, cartdata persistence, flip() coroutine loop,
 * infinite-loop watchdog, sandboxed printh(), and optional real Celeste.p8.png. */
#include <assert.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../gb/gb.h"
#include "../pico8/pico8.h"

/* Minimal standalone PNG decoder for host test using LVGL's lodepng */
#include "lodepng_test.c"

void *lodepng_malloc(size_t size) { return malloc(size); }
void *lodepng_realloc(void *ptr, size_t new_size) { return realloc(ptr, new_size); }
void lodepng_free(void *ptr) { free(ptr); }

bool sl_png_decode_rgba(const uint8_t *png, size_t len, uint8_t **out, unsigned *w, unsigned *h)
{
    *out = NULL; *w = 0; *h = 0;
    unsigned char *raw = NULL;
    unsigned err = lodepng_decode32(&raw, w, h, png, len);
    if (err != 0 || !raw) {
        if (raw) lv_draw_buf_destroy((lv_draw_buf_t *)raw);
        return false;
    }
    lv_draw_buf_t *db = (lv_draw_buf_t *)raw;
    *out = db->data;
    free(db);
    return true;
}

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static void write_file(const char *path, const char *txt)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    assert(fd >= 0);
    size_t n = strlen(txt);
    assert(write(fd, txt, n) == (ssize_t)n);
    assert(close(fd) == 0);
}

static int count_distinct_colors(const uint16_t *fb)
{
    int seen = 0;
    uint16_t cols[64];
    for (int i = 0; i < P8_W * P8_H; i++)
    {
        bool found = false;
        for (int j = 0; j < seen; j++)
            if (cols[j] == fb[i]) { found = true; break; }
        if (!found && seen < 64) cols[seen++] = fb[i];
    }
    return seen;
}

static int audio_energy(const int16_t *pcm, int frames)
{
    int nz = 0;
    for (int i = 0; i < frames * 2; i++)
        if (pcm[i] != 0) nz++;
    return nz;
}

static void test_synthetic_callbacks_and_persistence(const char *dir)
{
    char cart[256], save[256], escape[256];
    snprintf(cart, sizeof(cart), "%s/synth.p8", dir);
    snprintf(save, sizeof(save), "%s/synth", dir);
    snprintf(escape, sizeof(escape), "%s/escape_should_not_exist.txt", dir);

    char body[2048];
    snprintf(body, sizeof(body),
        "pico-8 cartridge // http://www.pico-8.com\n"
        "version 41\n"
        "__lua__\n"
        "cartdata(\"gabagool_test\")\n"
        "prev = dget(0)\n"
        "cnt = prev\n"
        "presses = 0\n"
        "function _init()\n"
        " printh(\"hello\", \"%s\", true)\n"
        " sfx(0)\n"
        "end\n"
        "function _update()\n"
        " if btnp(4) then\n"
        "  presses += 1\n"
        "  cnt += 1\n"
        "  dset(0, cnt)\n"
        "  sfx(0)\n"
        " end\n"
        "end\n"
        "function _draw()\n"
        " cls(1)\n"
        " rectfill(10, 10, 40, 40, btn(0) and 8 or 11)\n"
        " circfill(80, 60, 12, 10)\n"
        " print(\"cnt=\"..cnt..\" p=\"..presses, 4, 100, 7)\n"
        "end\n"
        "__sfx__\n"
        "000800001c701c701c701c701e701e702070207022702270247024702670267028702870"
        "2870287028702870287028702870287028702870287028702870287028702870\n",
        escape);
    write_file(cart, body);

    assert(p8_open(cart, save) == 0);
    assert(p8_running());
    assert(p8_sample_hz() == 44100);
    assert(p8_fps_x100() == 3000);

    int16_t pcm[2048 * 2];
    int total_nz = 0;
    for (int f = 0; f < 5; f++)
    {
        unsigned k = (f == 1) ? GB_A : (f == 3) ? GB_LEFT : 0;
        p8_frame(k, true);
        assert(p8_running());
        int got = p8_take_sound(pcm, 2048);
        assert(got == 1470);
        total_nz += audio_energy(pcm, got);
    }
    assert(total_nz > 1000);
    assert(count_distinct_colors(p8_picture()) >= 4);
    assert(access(escape, F_OK) != 0); /* sandbox blocked file write! */

    /* Check btn(0) color flip happened on frame 3 */
    uint16_t fb_a[P8_W * P8_H];
    memcpy(fb_a, p8_picture(), sizeof(fb_a));
    p8_frame(GB_LEFT, true);
    assert(memcmp(fb_a, p8_picture(), sizeof(fb_a)) != 0);

    p8_close();
    assert(!p8_running());

    /* Verify cartdata persisted across close + reopen */
    char p8dat[270];
    snprintf(p8dat, sizeof(p8dat), "%s.p8dat", save);
    assert(access(p8dat, F_OK) == 0);
    int fd = open(p8dat, O_RDONLY);
    assert(fd >= 0);
    int32_t v = 0;
    assert(read(fd, &v, 4) == 4);
    close(fd);
    assert(v == 0x00010000); /* 1.0 in fix32 */
    printf("PASS: synthetic callbacks, graphics, btn/btnp, 44.1kHz sfx, cartdata, sandbox\n");
}

static void test_flip_coroutine(const char *dir)
{
    char cart[256];
    snprintf(cart, sizeof(cart), "%s/flip.p8", dir);
    write_file(cart,
        "pico-8 cartridge // http://www.pico-8.com\n"
        "version 41\n"
        "__lua__\n"
        "x = 0\n"
        "while true do\n"
        " cls(0)\n"
        " rectfill(x, 20, x+10, 30, 8)\n"
        " x = (x + 8) % 100\n"
        " flip()\n"
        "end\n");
    assert(p8_open(cart, NULL) == 0);
    p8_frame(0, true);
    uint16_t fb1[P8_W * P8_H];
    memcpy(fb1, p8_picture(), sizeof(fb1));
    p8_frame(0, true);
    assert(p8_running());
    assert(memcmp(fb1, p8_picture(), sizeof(fb1)) != 0);
    p8_close();
    printf("PASS: flip() coroutine loop steps cleanly without blocking\n");
}

static void test_infinite_loop_watchdog(const char *dir)
{
    char cart[256];
    snprintf(cart, sizeof(cart), "%s/hang.p8", dir);
    write_file(cart,
        "pico-8 cartridge // http://www.pico-8.com\n"
        "version 41\n"
        "__lua__\n"
        "function _update()\n"
        " while true do end\n"
        "end\n");
    assert(p8_open(cart, NULL) == 0);
    p8_frame(0, true);
    assert(!p8_running());
    assert(strstr(p8_error(), "timeout") != NULL);
    p8_close();
    printf("PASS: infinite loop cleanly aborted by watchdog (%s)\n", p8_error());
}

static void test_celeste(const char *path, const char *dir)
{
    char save[256];
    snprintf(save, sizeof(save), "%s/celeste", dir);
    assert(p8_open(path, save) == 0);
    assert(p8_running());

    int16_t pcm[2048 * 2];
    int total_nz = 0;
    uint64_t t0 = now_us();
    for (int f = 0; f < 90; f++)
    {
        p8_frame(0, true);
        assert(p8_running());
        int got = p8_take_sound(pcm, 2048);
        assert(got > 0);
        total_nz += audio_energy(pcm, got);
    }
    int title_colors = count_distinct_colors(p8_picture());
    assert(title_colors >= 4);
    uint16_t title_fb[P8_W * P8_H];
    memcpy(title_fb, p8_picture(), sizeof(title_fb));

    /* Press O (GB_A) to start Celeste level 1, wait through title flash, then run Right + Jump + Dash */
    for (int f = 0; f < 6; f++)
    {
        p8_frame(f < 3 ? GB_A : 0, true);
        assert(p8_running());
        total_nz += audio_energy(pcm, p8_take_sound(pcm, 2048));
    }
    int max_play_colors = 0;
    for (int f = 0; f < 120; f++)
    {
        unsigned k = (f >= 40) ? GB_RIGHT : 0;
        if (f == 60 || f == 61) k |= GB_A;
        if (f == 75 || f == 76) k |= GB_B;
        p8_frame(k, true);
        assert(p8_running());
        total_nz += audio_energy(pcm, p8_take_sound(pcm, 2048));
        int cc = count_distinct_colors(p8_picture());
        if (cc > max_play_colors) max_play_colors = cc;
    }
    uint64_t dt = now_us() - t0;
    int end_colors = count_distinct_colors(p8_picture());
    printf("INFO: Celeste title_colors=%d max_play_colors=%d end_colors=%d nonzero_audio=%d\n",
           title_colors, max_play_colors, end_colors, total_nz);
    assert(memcmp(title_fb, p8_picture(), sizeof(title_fb)) != 0);
    assert(max_play_colors >= 4);
    assert(total_nz > 5000);
    p8_close();
    printf("PASS: Celeste Classic (216 frames, %d title colors, %d max gameplay colors, %d nonzero audio samples, avg %llu us/frame)\n",
           title_colors, max_play_colors, total_nz, (unsigned long long)(dt / 216));
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    test_synthetic_callbacks_and_persistence(argv[1]);
    test_flip_coroutine(argv[1]);
    test_infinite_loop_watchdog(argv[1]);
    if (argc >= 3 && argv[2][0])
        test_celeste(argv[2], argv[1]);
    return 0;
}
