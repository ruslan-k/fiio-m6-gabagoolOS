/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef M6_GABAGOOL_DISPLAY_H
#define M6_GABAGOOL_DISPLAY_H
#include <stddef.h>
#include <stdint.h>
struct m6_display;
#define M6_DISPLAY_WIDTH 480
#define M6_DISPLAY_HEIGHT 800
/* Experimental single-threaded API; caller owns the display exclusively. */
struct m6_display *m6_display_open(void);
/* Update an RGB565 rectangle in the shadow buffer; stride is in pixels. */
int m6_display_update(struct m6_display *, unsigned x, unsigned y,
                      unsigned width, unsigned height, const uint16_t *pixels,
                      size_t stride_pixels);
/* Submit the accumulated dirty region via the existing fenced DECON ABI. */
int m6_display_present(struct m6_display *);
/* Zero-copy fast path: convert dirty rect directly from full-screen RGB565
 * framebuffer into the ION backbuffer and present to DECON. */
int m6_display_present_rgb565(struct m6_display *, unsigned x, unsigned y,
                              unsigned width, unsigned height,
                              const uint16_t *fb_base, size_t stride_pixels);
/* Power-gate DECON/MIPI-DSI via FBIOBLANK (1=POWERDOWN, 0=UNBLANK). */
int m6_display_blank(struct m6_display *, int blank);
int m6_display_unblanking(struct m6_display *);
int m6_display_is_blanked(void);
struct m6_cmd { uint8_t kind, value; int16_t x, y; int32_t code; };
extern struct m6_cmd m6_pending;
extern volatile int m6_shot;
/* Disable scanout and release resources; return -1 on a detected failure. */
int m6_display_close(struct m6_display *);
#endif
