#!/bin/sh
# The boot menu's light (backlight-unix.c, as its build has it): kept at the person's own level when the start
# left it so, and raised for a screen that is to be read. The driver's files are pretend ones.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/backlight.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
for h in config sysfs panic lcd; do : > "$work/$h.h"; done
cat > "$work/config.h" <<'C'
#define HIBY_R1
#define BOOTLOADER
#define BACKLIGHT_HIBY
#define HAVE_TOUCHSCREEN
#define HAVE_LCD_ENABLE
#define HAVE_BACKLIGHT_FINE_BRIGHTNESS
#define MIN_BRIGHTNESS_SETTING 1
#define MAX_BRIGHTNESS_SETTING 100
#define DEFAULT_BRIGHTNESS_SETTING 100
C
cat > "$work/t.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
static int level, power, writes, kept;
bool sysfs_get_int(const char *p, int *v) { *v = strstr(p, "max_") ? 100 : level; return true; }
bool sysfs_set_int(const char *p, int v) { if (strstr(p, "blank")) power = v; else { level = v; writes++; } return true; }
void lcd_enable(bool on) { (void)on; }
void backlight_hw_brightness_fine(int permille);
#include "backlight-unix.c"
int sp_light_held(void) { return kept; }
void sp_light_done(void) { kept = 0; }
int main(void)
{
    kept = level = 1; backlight_hw_init();
    assert(level == 1 && !writes && kept == 1);                         /* as it was, and untouched */
    backlight_hw_brightness(DEFAULT_BRIGHTNESS_SETTING); assert(level == 97);   /* the menu: readable */
    kept = 0; level = 1; writes = 0; last_bl = -1; backlight_hw_init(); assert(level == 97 && writes && !power);
    printf("PASS: the light: the person's level is kept through the start, the boot menu's own screens are readable\n");
    return 0;
}
C
cc -std=gnu11 -Wall -I"$work" -I"$repo/firmware/target/hosted" "$work/t.c" -o "$work/t" && "$work/t"
# and both of its screens ask for it, before they are drawn
awk '/^static void card_screen/,/^}/' "$repo/bootloader/hibyos_linux.c" | grep -q 'readable();'
awk '/^static enum boot_mode launcher/,/opened = true/' "$repo/bootloader/hibyos_linux.c" | grep -q 'readable();'
