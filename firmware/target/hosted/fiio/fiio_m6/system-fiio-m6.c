/***************************************************************************
 * FiiO M6: system glue (musl, no glibc backtrace)
 *
 * Crash handling is deliberately minimal: print what the signal tells us and
 * stop. There is no execinfo.h and the glibc ucontext layout does not apply.
 ****************************************************************************/
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <ucontext.h>

#include "system.h"
#include "config.h"
#include "mv.h"
#include "font.h"
#include "power.h"
#include "powermgmt.h"
#include "button.h"
#include "backlight-target.h"
#include "lcd.h"
#include "panic.h"

#include "filesystem-hosted.h"
#include "m6-card.h"

/* to make thread-internal.h happy */
uintptr_t *stackbegin;
uintptr_t *stackend;

static void sig_handler(int sig, siginfo_t *siginfo, void *context)
{
    /* A fault address alone says "somewhere near NULL"; the pc says where.
     * musl's ucontext carries the ARM registers, glibc's layout does not. */
    ucontext_t *uc = context;
    unsigned line = 0;

    lcd_set_backdrop(NULL);
    lcd_set_drawinfo(DRMODE_SOLID, LCD_BLACK, LCD_WHITE);
    lcd_setfont(FONT_SYSFIXED);
    lcd_set_viewport(NULL);
    lcd_clear_display();

    lcd_putsf(0, line++, "%s", strsignal(sig));
    if (sig == SIGILL || sig == SIGFPE || sig == SIGSEGV || sig == SIGBUS ||
        sig == SIGTRAP)
        lcd_putsf(0, line++, "addr %08x", (unsigned)(uintptr_t)siginfo->si_addr);
    lcd_putsf(0, line++, "pc %08x lr %08x", (unsigned)uc->uc_mcontext.arm_pc,
              (unsigned)uc->uc_mcontext.arm_lr);
    /* The screen is unreadable to anyone who is not standing at the device:
     * put the same three numbers where a later run can read them. */
    int fd = open(ROCKBOX_DIR "/gabagool/crash.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0)
    {
        char b[96];
        int n = snprintf(b, sizeof b, "signal %d addr %08x pc %08x lr %08x\n", sig,
                         (unsigned)(uintptr_t)siginfo->si_addr,
                         (unsigned)uc->uc_mcontext.arm_pc, (unsigned)uc->uc_mcontext.arm_lr);
        if (n > 0) { ssize_t w = write(fd, b, (size_t)n); (void)w; }
        fsync(fd);
        close(fd);
    }
    lcd_putsf(0, line++, "hold power to restart");
    lcd_update();

    system_exception_wait();
    backlight_hw_off();
    system_reboot();
    while (1);       /* halt */
}

void power_off(void)
{
    m6_power_restore_all();
    backlight_hw_off();
    sync();
    _exit(80); /* the capless player cannot power off the host; root supervisor does */
}

void system_init(void)
{
    if (!m6_card_ready())
    {
        fprintf(stderr, "M6: FAT32 microSD not mounted at %s; refusing to start\n", PIVOT_ROOT);
        exit(EXIT_FAILURE);
    }
    int *s;
    /* fake stack, to make thread-internal.h happy */
    stackbegin = stackend = (uintptr_t *)&s;

    struct sigaction sa;
    sigfillset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;
    sa.sa_sigaction = &sig_handler;
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGPIPE, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}

void system_reboot(void)
{
    m6_power_restore_all();
    backlight_hw_off();
    sync();
    _exit(81); /* root supervisor handles reboot outside the PID namespace */
}

void system_exception_wait(void)
{
    backlight_hw_on();
    backlight_hw_brightness(DEFAULT_BRIGHTNESS_SETTING);
#ifdef HAVE_BUTTON_DATA
    int data;
    while (button_read_device(&data) != 0) {}
    while (button_read_device(&data) == 0) {}
#else
    while (button_read_device() != 0) {}
    while (button_read_device() == 0) {}
#endif
}

bool hostfs_removable(IF_MD_NONVOID(int drive))
{
#if defined(HAVE_MULTIDRIVE)
    (void)drive;
#endif
#if defined(HAVE_MULTIDRIVE)
    return drive > 0;
#else
    return false;
#endif
}

bool hostfs_present(IF_MD_NONVOID(int drive))
{
#if defined(HAVE_MULTIDRIVE)
    (void)drive;
#endif
#if defined(HAVE_MULTIDRIVE)
    if (drive > 0)
        return true;
    return true;
#else
    return m6_card_ready();
#endif
}

#if defined(HAVE_MULTIDRIVE)
int volume_drive(int drive)
{
    return drive;
}
#endif

#if defined(CONFIG_STORAGE_MULTI)
int hostfs_driver_type(int drive)
{
    (void)drive;
    return STORAGE_HOSTFS_NUM;
}
#endif

int hostfs_init(void)
{
    return 0;
}

int hostfs_flush(void)
{
    sync();
    return 0;
}

#if defined(HAVE_HOTSWAP)
bool volume_removable(int volume)
{
    return hostfs_removable(volume);
}

bool volume_present(int volume)
{
    return hostfs_present(volume);
}
#endif
