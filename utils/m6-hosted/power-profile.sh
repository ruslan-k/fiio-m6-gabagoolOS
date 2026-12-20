#!/bin/sh
# power-profile.sh LABEL [SECONDS] [INTERVAL]   — run on the M6, not on the host.
#
# Appends one CSV row per interval.  Missing telemetry stays empty: a zero in
# this file means a measured zero, not "the node was not there".  Integer
# sleeps only (busybox sleep rejects fractions), and the loop never blocks on
# anything but sleep, so the profiler's own cost is a few builtin reads per
# interval.
#
# Units are fixed per sysfs node, never guessed from the magnitude:
#   battery/voltage_now        uV   battery/current_now,current_avg  uA
#   sec-fuelgauge/voltage_avg  mV   capacity %   temp 0.1 C
#   thermal_zone*/temp         mC   cpufreq kHz
# The raw uV/uA readings are kept beside the converted columns so a small
# current (9000 uA = 9 mA) is still visible and auditable.
#
# Environment: POWER_OUT (csv path), POWER_ROOT (prefix for tests),
# POWER_RUN (run id), POWER_ARTIFACT (sha256 of the player), POWER_TAG (what
# is running: idle, playback, ...).
set -u
LABEL=${1:-idle}
DUR=${2:-300}
case $DUR in ''|*[!0-9]*) DUR=300;; esac
IV=${3:-5}
[ "$IV" -ge 1 ] 2>/dev/null || IV=5
R=${POWER_ROOT:-}
OUT=${POWER_OUT:-/data/local/tmp/power-$LABEL.csv}
RUN=${POWER_RUN:-$(date +%Y%m%dT%H%M%S 2>/dev/null || echo run)}
ART=${POWER_ARTIFACT:-}
TAG=${POWER_TAG:-$LABEL}
B=$R/sys/class/power_supply/battery
F=$R/sys/class/power_supply/sec-fuelgauge
AC=$R/sys/class/power_supply/ac
PCM=$R/proc/asound/card0/pcm0p/sub0/status

# A shell builtin read, not cat: on this rootfs a fork costs more than the
# measurement.
v() {
    V=
    read -r V < "$1" 2>/dev/null || true
}
isnum() {
    case ${1:-} in ''|-) return 1;; esac
    case $1 in -*) x=${1#-};; *) x=$1;; esac
    case $x in ''|*[!0-9]*) return 1;; esac
    return 0
}

# Tenths of a second from the shell's own times output ("0m1.23s").
times_cs() {
    x=${1#*m}; x=${x%s}
    case $x in
        *.*) s=${x%%.*}; f=${x#*.};;
        *)   s=$x; f=0;;
    esac
    echo $((s * 100 + f))
}
# Shell + reaped children, in centiseconds.  Empty when times is unavailable;
# the fallback then covers the shell only and says so.
TMPC=$OUT.times.$$
trap 'rm -f "$TMPC"' EXIT
cpu_cs() {
    times > "$TMPC" 2>/dev/null || return 1
    { read -r u1 s1; read -r cu cs; } < "$TMPC" || return 1
    echo $(( $(times_cs "$u1") + $(times_cs "$s1") + $(times_cs "$cu") + $(times_cs "$cs") ))
}

if [ ! -s "$OUT" ]; then
    echo "ts,run,label,tag,artifact,volt_mv,curr_ma,pwr_mw,cap_pct,batt_temp_c,cpu_temp_c,cpu0_mhz,cpu4_mhz,load1,scr_state,scr_bright,wifi,bt,player_pid,player_rss_kb,player_fds,player_thr,pcm_state,hw_ptr,volt_uv,curr_ua,dt_s,ac_online,batt_status,valid,energy_mwh,prof_cpu_ms" > "$OUT"
fi

# The player is owned by the native supervisor: find the launcher once, then
# follow its child.  A pgrep for "rockbox.m6" finds nothing here (the child's
# comm is libc.so), and a bare pid is ambiguous after a restart.
LAUNCHER=
find_launcher() {
    for p in $(pidof m6-gaba-launch 2>/dev/null); do
        [ "$p" = "$$" ] || { LAUNCHER=$p; return 0; }
    done
    return 1
}
find_launcher || true

read -r up rest < /proc/uptime
t0=${up%%.*}; last=$t0
rows=0
cpu0=$(cpu_cs || echo '')
e_uj=0

while :; do
    read -r up rest < /proc/uptime
    now=${up%%.*}
    # A profile with one sample cannot show a trend; a starved scheduler can
    # eat the whole window, so keep sampling until two rows exist.
    [ "$now" -ge $((t0 + DUR)) ] && [ "$rows" -ge 2 ] && break
    dt=$((now - last)); [ "$dt" -ge 0 ] || dt=0; last=$now

    v "$F/voltage_avg"; volt_mv=$V
    v "$B/voltage_now";  volt_uv=$V
    if ! isnum "$volt_mv"; then
        volt_mv=
        if isnum "$volt_uv"; then volt_mv=$((volt_uv / 1000)); fi
    fi
    [ -n "$volt_mv" ] && ! isnum "$volt_mv" && volt_mv=

    # sec-fuelgauge/current_now is fixed mA on Exynos s2mpw01 (matching
    # sec-fuelgauge/voltage_avg in mV); battery/current_avg is fixed uA.
    v "$F/current_now"; fg_ma=$V
    if isnum "$fg_ma"; then
        curr_ma=$fg_ma
        curr_ua=$((fg_ma * 1000))
    else
        v "$B/current_avg"; curr_ua=$V
        if ! isnum "$curr_ua"; then
            v "$B/current_now"; curr_ua=$V
        fi
        curr_ma=
        if isnum "$curr_ua"; then curr_ma=$((curr_ua / 1000)); fi
    fi

    pwr_mw= pwr_uw=
    if isnum "$volt_mv" && isnum "$curr_ua"; then
        pwr_uw=$((volt_mv * curr_ua / 1000))     # mV * uA = nW; /1000 = uW
        pwr_mw=$((pwr_uw / 1000))
    fi
    valid=0
    [ -n "$pwr_mw" ] && valid=1

    v "$B/capacity"; cap=$V
    v "$B/temp"; btemp=$V
    if isnum "$btemp"; then btemp=$((btemp / 10)); fi
    v "$R/sys/class/thermal/thermal_zone1/temp"; ctemp=$V
    if isnum "$ctemp"; then ctemp=$((ctemp / 1000)); fi
    v "$R/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"; c0=$V
    if isnum "$c0"; then c0=$((c0 / 1000)); fi
    v "$R/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq"; c4=$V
    # One cluster on this SoC: cpu4 is absent, and the column stays empty
    # rather than repeating cpu0 as if it were a second domain.
    [ -e "$R/sys/devices/system/cpu/cpu4" ] || c4='' 
    if isnum "$c4"; then c4=$((c4 / 1000)); fi
    v "$R/proc/loadavg"; load=$V

    v "$R/sys/class/graphics/fb0/blank"; scr=$V
    [ -n "$scr" ] || { v "$R/sys/class/backlight/pwm_backlight/bl_power"; scr=$V; }
    [ -n "$scr" ] && { [ "$scr" = 0 ] && scr=on || scr=off; }
    bright=
    for bp in "$R/sys/class/backlight/pwm_backlight/brightness" "$R/sys/class/backlight/backlight/brightness"; do
        [ -r "$bp" ] || continue
        v "$bp"; bright=$V; [ -n "$bright" ] && break
    done
    v "$R/sys/class/net/wlan0/operstate"; wifi=$V
    v "$R/sys/class/rfkill/rfkill0/state"; bt=$V
    v "$AC/online"; ac=$V
    v "$B/status"; bstat=$V

    pid= rss= fds= thr=
    [ -n "$LAUNCHER" ] || find_launcher || true
    if [ -n "$LAUNCHER" ] && [ -d "/proc/$LAUNCHER" ]; then
        p=$LAUNCHER
        v "/proc/$LAUNCHER/task/$LAUNCHER/children"; kids=$V
        for c in $kids; do
            v "/proc/$c/comm"; cm=$V
            case $cm in libc.so|rockbox*) p=$c; break;; esac
        done
        [ "$p" = "$LAUNCHER" ] && [ -n "$kids" ] && p=${kids%% *}
        pid=$p
        if [ -d "/proc/$pid" ]; then
            while IFS=: read -r k val; do
                case $k in
                    VmRSS)   rss=${val# }; rss=${rss% kB};;
                    Threads) thr=${val# };;
                esac
            done < "/proc/$pid/status" 2>/dev/null
            n=0
            for f in "/proc/$pid/fd"/*; do [ -e "$f" ] && n=$((n + 1)); done
            fds=$n
        fi
    fi

    pstate= hwptr=
    if [ -e "$PCM" ]; then
        # Exynos 3.18 ALSA snd_info_entry_read hangs on BusyBox ash's 1-byte
        # read() loop; buffer through cat (4 KB read) before parsing.
        pcm_raw=$(cat "$PCM" 2>/dev/null) || pcm_raw=
        if [ -n "$pcm_raw" ]; then
            while IFS=: read -r k val; do
                case $k in
                    *state*)  pstate=${val# };;
                    *hw_ptr*) hwptr=${val# };;
                esac
            done <<EOF
$pcm_raw
EOF
        fi
    fi

    cpu=$(cpu_cs || echo ''); prof_ms=
    if [ -n "$cpu" ] && [ -n "$cpu0" ]; then prof_ms=$(( (cpu - cpu0) * 10 )); fi

    # Energy drawn from the battery: only a discharge sample counts.  The
    # status node, not ac/online, says whether the cell is draining: this
    # kernel reports ac/online=0 while USB is charging.
    discharge=0
    [ "$bstat" = "Discharging" ] && discharge=1
    if [ "$valid" = 1 ] && [ "$discharge" = 1 ] && [ "$dt" -gt 0 ]; then
        a=$pwr_uw
        [ "$a" -lt 0 ] && a=$((-a))
        [ "$a" -gt 0 ] && e_uj=$((e_uj + a * dt))
    fi
    # toybox printf %d is broken here (100 -> 12884901988), so the fraction is
    # zero-padded with shell string work instead of printf.
    frac=$(( (e_uj % 3600000) / 3600 ))
    case $frac in
        [0-9]) frac=00$frac ;;
        [0-9][0-9]) frac=0$frac ;;
    esac
    emwh=$((e_uj / 3600000)).$frac

    echo "$now,$RUN,$LABEL,$TAG,$ART,$volt_mv,$curr_ma,$pwr_mw,$cap,$btemp,$ctemp,$c0,$c4,$load,$scr,$bright,$wifi,$bt,${pid:-},${rss:-},${fds:-},${thr:-},$pstate,$hwptr,$volt_uv,$curr_ua,$dt,$ac,$bstat,$valid,$emwh,${prof_ms:-}" >> "$OUT"
    rows=$((rows + 1))
    sleep "$IV"
done

read -r up rest < /proc/uptime
now=${up%%.*}
elapsed=$((now - t0)); [ "$elapsed" -gt 0 ] || elapsed=1
cpu1=$(cpu_cs || echo '')
if [ -n "$cpu1" ] && [ -n "$cpu0" ]; then
    centi=$(( (cpu1 - cpu0) * 100 / elapsed ))       # CPU centiseconds / seconds
    frac=$((centi % 100)); case $frac in [0-9]) frac=0$frac ;; esac
        echo "power-profile: self $((centi / 100)).$frac% CPU over ${elapsed}s (shell+children via times)"
else
    st=$(cat /proc/$$/stat 2>/dev/null)
    set -- ${st#*) }
    if [ $# -ge 13 ]; then
        hz=$(getconf CLK_TCK 2>/dev/null || echo 100)
        [ "$hz" -gt 0 ] 2>/dev/null || hz=100
        ticks=$(( ${12} + ${13} ))
        centi=$(( ticks * 10000 / hz / elapsed ))
        frac=$((centi % 100)); case $frac in [0-9]) frac=0$frac ;; esac
        echo "power-profile: self $((centi / 100)).$frac% CPU over ${elapsed}s (shell only; times unavailable)"
    else
        echo "power-profile: self unavailable over ${elapsed}s"
    fi
fi
