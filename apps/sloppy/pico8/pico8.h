/* The PICO-8 core as the Arcade page sees it. MIT (femto8/z8lua/pxa) + GPLv2+ glue.
 * One cartridge at a time; every call from the UI thread. Keys are the Game Boy
 * core's (gb/gb.h): GB_A maps to PICO-8 O (button 4), GB_B maps to PICO-8 X (button 5). */
#ifndef SLOPPY_PICO8_H
#define SLOPPY_PICO8_H
#include <stdbool.h>
#include <stdint.h>

#define P8_W 128
#define P8_H 128
#define P8_CART_MAX (256 * 1024)

/* rom: the cartridge (.p8.png or .p8); save: its cartdata path less ".p8dat".
 * Returns 0 on success, -1 on error (p8_error() explains why). */
int p8_open(const char *rom, const char *save);
void p8_close(void);                     /* flushes cartdata and frees all memory */
bool p8_running(void);
const char *p8_error(void);

/* One frame with keys held (GB_RIGHT .. GB_B); draw: update RGB565 picture. */
void p8_frame(unsigned keys, bool draw);
const uint16_t *p8_picture(void);        /* P8_W x P8_H, RGB565 */

/* Sound produced since the last call, stereo, at p8_sample_hz() (44100). */
int p8_take_sound(int16_t *out, int max_frames);
int p8_sample_hz(void);
int p8_fps_x100(void);                   /* 3000 or 6000 */

/* Save states are not supported for the Lua VM; battery_save persists cartdata. */
int p8_state_save(const char *path);
int p8_state_load(const char *path);
int p8_battery_save(void);

#endif
