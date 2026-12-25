/* FiiO M6: Rockbox RGB565 framebuffer to the fenced ION/DECON presenter.
 * GPL-2.0-or-later; the imported presenter is GPL-3.0-only. */
#include <stdio.h>
#include <stdlib.h>
#include "lcd.h"
#include "lcd-target.h"
#include "m6_display.h"

_Static_assert(LCD_WIDTH == M6_DISPLAY_WIDTH && LCD_HEIGHT == M6_DISPLAY_HEIGHT,
               "M6 display geometry");
_Static_assert(sizeof(fb_data) == 2, "M6 RGB565 framebuffer");

static struct m6_display *display;
static bool first_present;

/* lcd-memframe hands us a separate buffer; present from the Rockbox one. */
extern struct frame_buffer_t lcd_framebuffer_default;
fb_data *framebuffer;

static void display_close(void)
{
    if (display)
    {
        m6_display_close(display);
        display = NULL;
    }
}

void lcd_init_device(void)
{
    framebuffer = lcd_framebuffer_default.fb_ptr;
    display = m6_display_open();
    if (!display || atexit(display_close))
    {
        display_close();
        fprintf(stderr, "M6: ION/DECON display unavailable; refusing to start\n");
        exit(EXIT_FAILURE);
    }
#ifdef HAVE_LCD_ENABLE
    lcd_set_active(true);
#endif
}

#ifdef HAVE_LCD_ENABLE
void lcd_enable(bool on)
{
    struct m6_display *d = display;
    if (!d)
        return;
    if (m6_display_blank(d, !on) == 0)
        lcd_set_active(on);
}
bool m6_lcd_unblanking(void)
{
    return display && m6_display_unblanking(display);
}
#endif

#ifdef HAVE_LCD_SHUTDOWN
void lcd_shutdown(void) { display_close(); }
#endif

static void display_rect(int x, int y, int w, int h,
                         const fb_data *src, size_t stride)
{
    if (!display) return;
    if (m6_display_update(display, x, y, w, h, src, stride) < 0)
    {
        fprintf(stderr, "M6 display rect x=%d y=%d w=%d h=%d stride=%zu: ",
                x, y, w, h, stride);
        perror("update");
        exit(EXIT_FAILURE);
    }
    if (m6_display_present(display) < 0)
    {
        perror("M6 display present");
        exit(EXIT_FAILURE);
    }
    if (!first_present)
    {
        first_present = true;
        fprintf(stderr, "M6_GABAGOOL_DECON_PRESENT_ACCEPTED %dx%d\n", LCD_WIDTH, LCD_HEIGHT);
    }
}

void lcd_update(void)
{
    if (!display) return;
    if (m6_display_present_rgb565(display, 0, 0, LCD_WIDTH, LCD_HEIGHT,
                                  lcd_framebuffer_default.fb_ptr,
                                  LCD_NATIVE_STRIDE(lcd_framebuffer_default.stride)) < 0)
    {
        perror("M6 display present");
        exit(EXIT_FAILURE);
    }
    if (!first_present)
    {
        first_present = true;
        fprintf(stderr, "M6_GABAGOOL_DECON_PRESENT_ACCEPTED %dx%d\n", LCD_WIDTH, LCD_HEIGHT);
    }
}

void lcd_update_rect(int x, int y, int width, int height)
{
    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    if (x >= LCD_WIDTH || y >= LCD_HEIGHT) return;
    if (width > LCD_WIDTH - x) width = LCD_WIDTH - x;
    if (height > LCD_HEIGHT - y) height = LCD_HEIGHT - y;
    if (width <= 0 || height <= 0) return;
    size_t stride = LCD_NATIVE_STRIDE(lcd_current_viewport->buffer->stride);
    if (display &&
        lcd_current_viewport->buffer->fb_ptr == lcd_framebuffer_default.fb_ptr &&
        stride >= LCD_WIDTH)
    {
        if (m6_display_present_rgb565(display, (unsigned)x, (unsigned)y,
                                      (unsigned)width, (unsigned)height,
                                      lcd_framebuffer_default.fb_ptr, stride) < 0)
        {
            perror("M6 display present");
            exit(EXIT_FAILURE);
        }
        if (!first_present)
        {
            first_present = true;
            fprintf(stderr, "M6_GABAGOOL_DECON_PRESENT_ACCEPTED %dx%d\n", LCD_WIDTH, LCD_HEIGHT);
        }
        return;
    }
    display_rect(x, y, width, height, FBADDR(x, y), stride);
}
