/***************************************************************************
 * FiiO M6 power: the kernel fuel gauge reports the percentage, the cell
 * voltage, and the charging state.
 *
 * With both measures on, Rockbox keeps the gauge's number as the level
 * (voltage_to_battery_level only runs if the gauge fails) and uses the
 * voltage for the two safety thresholds below, so they are millivolts.
 * No M3K curve is applied to this cell: the gauge is the source.
 ****************************************************************************/
#include <stdbool.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#ifndef SIMULATOR
#include <pthread.h>
#endif
#include "powermgmt.h"
#include "power.h"

/* Millivolts, as with every other hosted target once VOLTAGE_MEASURE is on;
 * percent there would read as 5 mV and 2 mV and disable both guards. These
 * are Rockbox's own hosted defaults - not an M6 calibration, which only a
 * controlled discharge can give. */
unsigned short battery_level_disksafe = 3470;
unsigned short battery_level_shutoff = 3400;

/* Only reached if the gauge fails to answer; keep the gauge's shape. */
unsigned short percent_to_volt_discharge[11] =
{
    3400, 3550, 3650, 3700, 3750, 3800, 3860, 3930, 4000, 4100, 4200
};

unsigned short percent_to_volt_charge[11] =
{
    3485, 3650, 3750, 3830, 3880, 3930, 3986, 4062, 4158, 4185, 4196
};

/* Pre-opened write-only sysfs descriptors inherited from m6-gaba-launch:
 *   73 -> /sys/class/power_supply/battery/chg_on      ("1" on, "0" off; keeps usb/online=1)
 *   74 -> /sys/class/power_supply/battery/siop_level  ("50" = 250 mA gentle, "100" = 400 mA)
 *   75 -> /sys/power/cpuhotplug/max_online_cpu        ("1" dark single-core, "2" lit dual-core)
 *   78 -> /sys/power/cpufreq_max_limit                ("449000" dark 600 mV floor + MIF 0 minlock, "-1" uncapped)
 */
#define M6_CHG_ON_FD      73
#define M6_SIOP_FD        74
#define M6_CPUMAX_FD      75
#define M6_CPUFREQ_MAX_FD 78
#define M6_CHG_HYST       5
/* Exynos 7270 ECT ASV + minlock boundary: 137..449 MHz all run at the exact
 * 600 mV silicon floor with MIF minlock = 0 (LPDDR3 stays at 169 MHz / 600 mV);
 * >= 546 MHz climbs in voltage and forces MIF up to 420..700 MHz. */
#define M6_DARK_CPUFREQ_MAX "449000\n"

static bool g_chg_enabled = true;
static int  g_applied_chg = -1;
static int  g_applied_gentle = -1;
static int  g_applied_dark = -1;

#ifndef SIMULATOR
static bool m6_sysfs_fd_put(int fd, const char *s)
{
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0 || (fl & O_ACCMODE) != O_WRONLY)
        return false;
    size_t n = strlen(s);
    (void)lseek(fd, 0, SEEK_SET);
    return write(fd, s, n) == (ssize_t)n;
}
#else
static bool m6_sysfs_fd_put(int fd, const char *s)
{
    (void)fd;
    (void)s;
    return true;
}
#endif

/* Pure hysteresis transition:
 * - Unplugged, Full (limit<=0), or unknown gauge (soc<=0): keep charger switch armed (true)
 *   so plugging in below the threshold starts charging immediately.
 * - Charging active: cut off once soc >= limit_pct.
 * - Charging cut off: stay off until soc <= limit_pct - 5% to avoid micro-cycling at float V. */
bool m6_charge_should_enable(int limit_pct, int soc_pct, bool cable_in, bool currently_enabled)
{
    if (!cable_in || limit_pct <= 0 || soc_pct <= 0)
        return true;
    if (currently_enabled)
        return soc_pct < limit_pct;
    return soc_pct <= (limit_pct - M6_CHG_HYST);
}

bool m6_power_charge_enabled(void)
{
    return g_chg_enabled;
}

/* Returns true whenever the charger hardware gate flipped (for caller logging). */
bool m6_power_charge_tick(int limit_pct, int gentle_on, int soc_pct, bool cable_in, bool force)
{
    int want_gentle = gentle_on ? 1 : 0;
    if (force || want_gentle != g_applied_gentle)
    {
        if (m6_sysfs_fd_put(M6_SIOP_FD, want_gentle ? "50\n" : "100\n"))
            g_applied_gentle = want_gentle;
    }

    bool want_chg = m6_charge_should_enable(limit_pct, soc_pct, cable_in, g_chg_enabled);
    bool flipped = (g_applied_chg >= 0 && (want_chg ? 1 : 0) != g_applied_chg);
    g_chg_enabled = want_chg;
    if (force || (want_chg ? 1 : 0) != g_applied_chg)
    {
        if (m6_sysfs_fd_put(M6_CHG_ON_FD, want_chg ? "1\n" : "0\n"))
            g_applied_chg = want_chg ? 1 : 0;
    }
    return flipped;
}

#ifndef SIMULATOR
static pthread_mutex_t g_pwr_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_pwr_cond = PTHREAD_COND_INITIALIZER;
static bool g_pwr_worker_up;
static bool g_pwr_busy;
static int  g_pwr_want_dark = -1;

static void *m6_pwr_worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_pwr_mtx);
    for (;;)
    {
        while (g_pwr_want_dark < 0 || g_pwr_want_dark == g_applied_dark)
            pthread_cond_wait(&g_pwr_cond, &g_pwr_mtx);
        int want = g_pwr_want_dark;
        g_pwr_busy = true;
        pthread_mutex_unlock(&g_pwr_mtx);

        bool ok_cpu = m6_sysfs_fd_put(M6_CPUMAX_FD, want ? "1\n" : "2\n");

        pthread_mutex_lock(&g_pwr_mtx);
        if (ok_cpu)
            g_applied_dark = want;
        else if (g_pwr_want_dark == want)
            g_pwr_want_dark = g_applied_dark; /* avoid tight retry loop if fd unavailable */
        g_pwr_busy = false;
        pthread_cond_broadcast(&g_pwr_cond);
    }
    pthread_mutex_unlock(&g_pwr_mtx);
    return NULL;
}
#endif

void m6_power_set_dark(bool dark)
{
    int want = dark ? 1 : 0;
#ifndef SIMULATOR
    pthread_mutex_lock(&g_pwr_mtx);
    g_pwr_want_dark = -1;
    while (g_pwr_busy)
        pthread_cond_wait(&g_pwr_cond, &g_pwr_mtx);
    if (want == g_applied_dark)
    {
        pthread_mutex_unlock(&g_pwr_mtx);
        return;
    }
    bool ok_cpu;
    if (dark)
    {
        (void)m6_sysfs_fd_put(M6_CPUFREQ_MAX_FD, M6_DARK_CPUFREQ_MAX);
        ok_cpu = m6_sysfs_fd_put(M6_CPUMAX_FD, "1\n");
    }
    else
    {
        (void)m6_sysfs_fd_put(M6_CPUFREQ_MAX_FD, "-1\n");
        ok_cpu = m6_sysfs_fd_put(M6_CPUMAX_FD, "2\n");
    }
    if (ok_cpu)
        g_applied_dark = want;
    pthread_mutex_unlock(&g_pwr_mtx);
#else
    if (want == g_applied_dark)
        return;
    g_applied_dark = want;
#endif
}

/* Non-blocking dark/wake transition for the UI thread: cpufreq cap changes
 * immediately (<50 us), while CPU1 hotplug (stop_machine, 100-350 ms on Exynos
 * 7270) executes on the background power worker so screen-off/wake never stalls. */
void m6_power_set_dark_async(bool dark)
{
#ifndef SIMULATOR
    int want = dark ? 1 : 0;
    (void)m6_sysfs_fd_put(M6_CPUFREQ_MAX_FD, dark ? M6_DARK_CPUFREQ_MAX : "-1\n");
    pthread_mutex_lock(&g_pwr_mtx);
    if (!g_pwr_worker_up)
    {
        pthread_attr_t a;
        if (pthread_attr_init(&a) == 0)
        {
            pthread_attr_setstacksize(&a, 32 * 1024);
            pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
            pthread_t th;
            if (pthread_create(&th, &a, m6_pwr_worker, NULL) == 0)
                g_pwr_worker_up = true;
            pthread_attr_destroy(&a);
        }
    }
    if (g_pwr_worker_up)
    {
        g_pwr_want_dark = want;
        pthread_cond_signal(&g_pwr_cond);
        pthread_mutex_unlock(&g_pwr_mtx);
        return;
    }
    pthread_mutex_unlock(&g_pwr_mtx);
#endif
    m6_power_set_dark(dark);
}

void m6_power_restore_all(void)
{
#ifndef SIMULATOR
    pthread_mutex_lock(&g_pwr_mtx);
    g_pwr_want_dark = -1;
    while (g_pwr_busy)
        pthread_cond_wait(&g_pwr_cond, &g_pwr_mtx);
#endif
    (void)m6_sysfs_fd_put(M6_CPUFREQ_MAX_FD, "-1\n");
    (void)m6_sysfs_fd_put(M6_CPUMAX_FD, "2\n");
    (void)m6_sysfs_fd_put(M6_SIOP_FD, "100\n");
    (void)m6_sysfs_fd_put(M6_CHG_ON_FD, "1\n");
    g_chg_enabled = true;
    g_applied_chg = 1;
    g_applied_gentle = 0;
    g_applied_dark = 0;
#ifndef SIMULATOR
    pthread_mutex_unlock(&g_pwr_mtx);
#endif
}
