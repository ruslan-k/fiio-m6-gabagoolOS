#!/bin/sh
# power-profile.sh must produce a stable CSV from sysfs alone, must leave a
# field empty (not zero) when its node is missing, and must use the node's
# fixed unit rather than guessing it from the number's size.  Runs against a
# fake tree.
set -e
cd "$(dirname "$0")/.."
script=utils/m6-hosted/power-profile.sh
work=$(mktemp -d "${TMPDIR:-/tmp}/power-prof.XXXXXX")
trap 'rm -rf "$work"' EXIT

R=$work/root
mkdir -p "$R/sys/class/power_supply/battery" "$R/sys/class/power_supply/sec-fuelgauge" \
         "$R/sys/class/power_supply/ac" \
         "$R/sys/devices/system/cpu/cpu0/cpufreq" "$R/sys/devices/system/cpu/cpu4/cpufreq" \
         "$R/sys/class/thermal/thermal_zone1" "$R/sys/class/graphics/fb0" "$R/proc" \
         "$R/sys/class/net/wlan0" "$R/sys/class/rfkill/rfkill0"
echo 4196000 > "$R/sys/class/power_supply/battery/voltage_now"
echo "-123000" > "$R/sys/class/power_supply/battery/current_avg"
echo 78        > "$R/sys/class/power_supply/battery/capacity"
echo 252       > "$R/sys/class/power_supply/battery/temp"
echo Discharging > "$R/sys/class/power_supply/battery/status"
echo 0         > "$R/sys/class/power_supply/ac/online"
echo 4196      > "$R/sys/class/power_supply/sec-fuelgauge/voltage_avg"
echo 34000     > "$R/sys/class/thermal/thermal_zone1/temp"
echo 1008000   > "$R/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"
echo 1800000   > "$R/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq"
echo 0         > "$R/sys/class/graphics/fb0/blank"
echo "0.42 0.30 0.25 1/120 12345" > "$R/proc/loadavg"

field() { echo "$1" | cut -d, -f"$2"; }

# one run: writes $1, leaves its log in $2
run() {
    POWER_ROOT=$R POWER_OUT=$1 POWER_RUN=t1 sh "$script" idle "$3" 1 > "$2" 2>&1
}

# 1. the established case: large negative current, both voltage nodes
OUT=$work/p1.csv
run "$OUT" "$work/log1" 5
[ "$(head -1 "$OUT" | cut -d, -f1)" = ts ] || { echo "power-profile-test: FAIL header" >&2; exit 1; }
rows=$(($(wc -l < "$OUT") - 1))
[ "$rows" -ge 2 ] || { echo "power-profile-test: FAIL rows=$rows" >&2; exit 1; }
row=$(sed -n 2p "$OUT")
last=$(tail -n 1 "$OUT")
[ "$(field "$row" 6)" = 4196 ] || { echo "power-profile-test: FAIL volt: $row" >&2; exit 1; }
[ "$(field "$row" 7)" = -123 ] || { echo "power-profile-test: FAIL current (uA to mA): $row" >&2; exit 1; }
[ "$(field "$row" 8)" = -516 ] || { echo "power-profile-test: FAIL power mW: $row" >&2; exit 1; }
[ "$(field "$row" 9)" = 78 ]   || { echo "power-profile-test: FAIL capacity: $row" >&2; exit 1; }
[ "$(field "$row" 25)" = 4196000 ] || { echo "power-profile-test: FAIL raw uV: $row" >&2; exit 1; }
[ "$(field "$row" 26)" = -123000 ] || { echo "power-profile-test: FAIL raw uA: $row" >&2; exit 1; }
[ "$(field "$row" 28)" = 0 ] || { echo "power-profile-test: FAIL ac_online: $row" >&2; exit 1; }
[ "$(field "$row" 29)" = Discharging ] || { echo "power-profile-test: FAIL battery status: $row" >&2; exit 1; }
[ "$(field "$row" 30)" = 1 ] || { echo "power-profile-test: FAIL validity: $row" >&2; exit 1; }
# accumulated discharge energy is a positive mWh figure, however many samples
# the scheduler managed in the window
energy=$(field "$last" 31)
awk -v e="$energy" 'BEGIN{exit !(e+0 > 0)}' \
    || { echo "power-profile-test: FAIL energy: $last" >&2; exit 1; }

# Absent nodes (no rss, no pcm, no wifi/bt) must be empty, not 0.
[ -z "$(field "$row" 19)" ] || { echo "power-profile-test: FAIL player pid should be empty: $row" >&2; exit 1; }
[ -z "$(field "$row" 23)" ] || { echo "power-profile-test: FAIL pcm state should be empty: $row" >&2; exit 1; }

grep -q "power-profile: self" "$work/log1" || { echo "power-profile-test: FAIL no self-overhead line" >&2; exit 1; }

# 2. a small current is 9 mA, not 9000: the old magnitude heuristic failed here
OUT=$work/p2.csv
echo 9000 > "$R/sys/class/power_supply/battery/current_avg"
run "$OUT" "$work/log2" 1
row=$(sed -n 2p "$OUT")
[ "$(field "$row" 7)" = 9 ] || { echo "power-profile-test: FAIL 9000 uA: $row" >&2; exit 1; }
[ "$(field "$row" 8)" = 37 ] || { echo "power-profile-test: FAIL 9 mA power: $row" >&2; exit 1; }

# 3. zero is a measured zero, not an empty field
OUT=$work/p3.csv
echo 0 > "$R/sys/class/power_supply/battery/current_avg"
run "$OUT" "$work/log3" 1
row=$(sed -n 2p "$OUT")
[ "$(field "$row" 7)" = 0 ] && [ "$(field "$row" 8)" = 0 ] && [ "$(field "$row" 30)" = 1 ] \
    || { echo "power-profile-test: FAIL zero current: $row" >&2; exit 1; }

# 4. a small negative current keeps its sign
OUT=$work/p4.csv
echo -9000 > "$R/sys/class/power_supply/battery/current_avg"
run "$OUT" "$work/log4" 1
row=$(sed -n 2p "$OUT")
[ "$(field "$row" 7)" = -9 ] && [ "$(field "$row" 8)" = -37 ] \
    || { echo "power-profile-test: FAIL -9000 uA: $row" >&2; exit 1; }

# 5. no current node at all: empty current and power, validity 0
OUT=$work/p5.csv
rm -f "$R/sys/class/power_supply/battery/current_avg" "$R/sys/class/power_supply/battery/current_now"
run "$OUT" "$work/log5" 1
row=$(sed -n 2p "$OUT")
[ -z "$(field "$row" 7)" ] && [ -z "$(field "$row" 8)" ] && [ "$(field "$row" 30)" = 0 ] \
    || { echo "power-profile-test: FAIL missing current: $row" >&2; exit 1; }

# 6. charging is not discharge: a negative current while the gauge says
#    Charging must not add energy (the M6 reports ac/online=0 while charging)
OUT=$work/p6.csv
echo Charging > "$R/sys/class/power_supply/battery/status"
echo -123000 > "$R/sys/class/power_supply/battery/current_avg"
run "$OUT" "$work/log6" 3
last=$(tail -n 1 "$OUT")
energy=$(field "$last" 31)
awk -v e="$energy" 'BEGIN{exit !(e+0 == 0)}' \
    || { echo "power-profile-test: FAIL charging energy: $last" >&2; exit 1; }

# 7. a positive current while the gauge says Discharging is still energy:
#    the status owns the direction, not the sign of current_now; also check
#    3-digit fractional zero-padding (0.010..0.099 must not drop its leading 0).
OUT=$work/p7.csv
echo Discharging > "$R/sys/class/power_supply/battery/status"
echo 9000 > "$R/sys/class/power_supply/battery/current_avg"
run "$OUT" "$work/log7" 5
last=$(tail -n 1 "$OUT")
energy=$(field "$last" 31)
awk -v e="$energy" 'BEGIN{exit !(e+0 > 0)}' \
    || { echo "power-profile-test: FAIL positive-current discharge energy: $last" >&2; exit 1; }
case "$energy" in
    *.[0-9][0-9][0-9]) ;;
    *) echo "power-profile-test: FAIL energy_mwh 3-digit pad: $energy ($last)" >&2; exit 1 ;;
esac

# 8. sec-fuelgauge/current_now is fixed mA on Exynos s2mpw01 even when
#    battery/current_avg is stuck at 0
OUT=$work/p8.csv
echo 0 > "$R/sys/class/power_supply/battery/current_avg"
echo -141 > "$R/sys/class/power_supply/sec-fuelgauge/current_now"
run "$OUT" "$work/log8" 1
row=$(sed -n 2p "$OUT")
[ "$(field "$row" 7)" = -141 ] && [ "$(field "$row" 8)" = -591 ] && [ "$(field "$row" 26)" = -141000 ] \
    || { echo "power-profile-test: FAIL sec-fuelgauge mA: $row" >&2; exit 1; }
rm -f "$R/sys/class/power_supply/sec-fuelgauge/current_now"

# 9. ALSA PCM status (state + hw_ptr) parses cleanly via buffered cat
OUT=$work/p9.csv
mkdir -p "$R/proc/asound/card0/pcm0p/sub0"
cat > "$R/proc/asound/card0/pcm0p/sub0/status" <<'EOF'
state: RUNNING
owner_pid   : 5383
delay       : 10255
-----
hw_ptr      : 4300800
appl_ptr    : 4311040
EOF
run "$OUT" "$work/log9" 1
row=$(sed -n 2p "$OUT")
[ "$(field "$row" 23)" = RUNNING ] && [ "$(field "$row" 24)" = 4300800 ] \
    || { echo "power-profile-test: FAIL pcm status: $row" >&2; exit 1; }
rm -rf "$R/proc/asound"

# 10. FiiO M6 charge-limit 5% hysteresis, gentle charging, dark CPU1 hotplug, and exit restore
cat > "$work/chg_test.c" <<'EOF'
#include <assert.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "powermgmt.h"

static void check_file(const char *p, const char *want)
{
    char buf[32] = {0};
    int fd = open(p, O_RDONLY);
    assert(fd >= 0);
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    assert(n > 0);
    char *nl = strchr(buf, '\n');
    if (nl) nl[1] = '\0';
    assert(strcmp(buf, want) == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    int f_chg = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int f_siop = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int f_cpu = open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int f_freq = open(argv[4], O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(f_chg >= 0 && f_siop >= 0 && f_cpu >= 0 && f_freq >= 0);
    assert(dup2(f_chg, 73) == 73);
    assert(dup2(f_siop, 74) == 74);
    assert(dup2(f_cpu, 75) == 75);
    assert(dup2(f_freq, 78) == 78);
    close(f_chg); close(f_siop); close(f_cpu); close(f_freq);

    /* Pure hysteresis transitions */
    assert(m6_charge_should_enable(80, 79, true, true) == true);
    assert(m6_charge_should_enable(80, 80, true, true) == false);
    assert(m6_charge_should_enable(80, 78, true, false) == false);
    assert(m6_charge_should_enable(80, 76, true, false) == false);
    assert(m6_charge_should_enable(80, 75, true, false) == true);
    assert(m6_charge_should_enable(85, 85, true, true) == false);
    assert(m6_charge_should_enable(85, 81, true, false) == false);
    assert(m6_charge_should_enable(85, 80, true, false) == true);
    assert(m6_charge_should_enable(90, 90, true, true) == false);
    assert(m6_charge_should_enable(90, 85, true, false) == true);
    assert(m6_charge_should_enable(0, 100, true, false) == true);
    assert(m6_charge_should_enable(80, 95, false, false) == true);

    /* Hardware fd writes + state tracking */
    assert(!m6_power_charge_tick(80, 1, 79, true, true));
    check_file(argv[1], "1\n");
    check_file(argv[2], "50\n");

    /* Reaching 80% pauses charging */
    assert(m6_power_charge_tick(80, 1, 80, true, false));
    assert(!m6_power_charge_enabled());
    check_file(argv[1], "0\n");

    /* 77% stays paused inside 5% hysteresis band */
    assert(!m6_power_charge_tick(80, 1, 77, true, false));
    assert(!m6_power_charge_enabled());
    check_file(argv[1], "0\n");

    /* Dropping to 75% resumes charging */
    assert(m6_power_charge_tick(80, 0, 75, true, false));
    assert(m6_power_charge_enabled());
    check_file(argv[1], "1\n");
    check_file(argv[2], "100\n");

    /* Dark single-core hotplug + 449 MHz floor-voltage cap and wake/exit restore */
    m6_power_set_dark(true);
    check_file(argv[3], "1\n");
    check_file(argv[4], "449000\n");
    m6_power_set_dark(false);
    check_file(argv[3], "2\n");
    check_file(argv[4], "-1\n");
    m6_power_set_dark(true);
    check_file(argv[3], "1\n");
    check_file(argv[4], "449000\n");
    m6_power_set_dark_async(false);
    check_file(argv[4], "-1\n");
    m6_power_set_dark_async(true);
    check_file(argv[4], "449000\n");
    m6_power_charge_tick(80, 1, 85, true, false);
    check_file(argv[1], "0\n");
    check_file(argv[2], "50\n");

    m6_power_restore_all();
    check_file(argv[1], "1\n");
    check_file(argv[2], "100\n");
    check_file(argv[3], "2\n");
    check_file(argv[4], "-1\n");
    return 0;
}
EOF
mkdir -p "$work/inc"
: > "$work/inc/powermgmt-target.h"
gcc -O2 -Wall -Wextra -Werror -pthread -D__CONFIG_H__ -D__POWER_H__ -DINIT_ATTR= -DFIIO_M6_LINUX -DHAVE_SLOPPY_UI \
    -I"$work/inc" -Ifirmware/export \
    "$work/chg_test.c" firmware/target/hosted/fiio/fiio_m6/powermgmt-fiio-m6.c \
    -o "$work/chg_test"
"$work/chg_test" "$work/chg_on" "$work/siop" "$work/cpumax" "$work/cpufreq_max"

echo "power-profile-test: ok ($rows rows; fixed units, small/zero/negative/missing currents, both discharge signs, sec-fuelgauge mA, pcm status, energy, m6 charge limit)"
