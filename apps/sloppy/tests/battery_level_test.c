/* The R1's shown percentage (powermgmt-r1.c, the real one) over a night of
 * sleeps, with sl_sleep_tick()'s step after each: the numbers of a real night,
 * the gauge from 84 to 63 while the clock it counts on stood still. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "kernel.h"
volatile long current_tick = 1000;
#include "level.inc"                     /* r1_battery_level() and sl_sleep_level_late() */

int main(void)
{
    static const int gauge[] = { 84, 82, 80, 78, 76, 74, 72, 70, 68, 66, 63 };
    static const int mv[] = { 4097, 4092, 4077, 4060, 4041, 4023, 4003, 3984, 3964, 3945, 3924 };
    int shown = r1_battery_level(84, 4097, false), most = 0;
    assert(shown == 85);
    for (int i = 1; i <= 10; i++)
        for (int k = 0; k < 6; k++)      /* ten minutes asleep, ten seconds awake: the gauge steps with the last of the six */
        {
            int g = k == 5 ? gauge[i] : gauge[i - 1], v = k == 5 ? mv[i] : mv[i - 1];
            if (sl_sleep_level_late(600, shown, g)) r1_battery_level(g, v, true);
            int before = shown;
            for (int s = 0; s < 20; s++) { current_tick += HZ / 2; shown = r1_battery_level(g, v, false); }
            int off = shown - (700 + 93 * g + 50) / 100;
            assert(shown <= before && off >= 0);
            if (off > most) most = off;
        }
    printf("a night from gauge 84 to 63: shown %d, never more than %d off\n", shown, most);
    assert(shown == 66 && most == 0);
    assert(r1_battery_level(62, 4024, true) == 65);   /* the cable in: no jump */
    printf("PASS: after a sleep the percentage is the battery's own, and a cable changes nothing.\n");

    /* awake it still falls 1 % a minute at most, and never rises off the charger */
    current_tick += 60 * HZ;
    shown = r1_battery_level(62, 4000, false); assert(shown == 65);
    int first = r1_battery_level(50, 3890, false);
    for (int s = 0; s < 40; s++) { current_tick += HZ; assert(r1_battery_level(50, 3890, false) >= first - 1); }
    assert(r1_battery_level(70, 4000, false) <= first);
    printf("PASS: awake it moves as before: 1 %% a minute, never up.\n");
    return 0;
}
