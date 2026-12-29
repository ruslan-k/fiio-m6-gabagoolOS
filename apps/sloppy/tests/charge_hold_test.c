/* No charging as a computer's DAC (hold_charging), over a pretend power chip.
 * charge.inc is cut from powermgmt-axp2101.c by run-usb-dac-test.sh. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
static int chip = 0xad, writes;             /* 62H: 700 mA, and bits of its own above */
static int axp2101_read_reg(unsigned char reg) { assert(reg == 0x62); return chip; }
static int axp2101_write_reg(unsigned char reg, unsigned char v) { assert(reg == 0x62); chip = v; writes++; return 0; }
#include "charge.inc"

int main(void)
{
    chip = 0xa0;                             /* a freeze while held, and no note of the player's own */
    set_charge_current(0); assert(chip == 0xad);
    set_charge_current(500); assert(chip == 0xab);
    hold_charging(true); assert(chip == 0xa0);
    set_charge_current(500); assert(chip == 0xa0);      /* the charger's ten seconds, still held */
    set_charge_current(0); assert(chip == 0xa0);        /* Gentle charging switched off meanwhile */
    writes = 0; hold_charging(true); assert(!writes);
    hold_charging(false); assert(chip == 0xad);
    writes = 0; hold_charging(false); assert(!writes && chip == 0xad);
    printf("PASS: held, nothing charges and nothing else in the chip changes; let go, the current asked for last is back\n");
    return 0;
}
