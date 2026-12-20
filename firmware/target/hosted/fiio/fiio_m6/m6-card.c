#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <string.h>
#include "config.h"
#include "m6-card.h"

#ifndef EXFAT_SUPER_MAGIC
#define EXFAT_SUPER_MAGIC 0x2011BAB0L
#endif

bool m6_card_ready(void)
{
    struct statfs fs;
    if (statfs(PIVOT_ROOT, &fs) != 0) return false;
    if (fs.f_type == MSDOS_SUPER_MAGIC) return true;
    if (fs.f_type == EXT4_SUPER_MAGIC || fs.f_type == EXFAT_SUPER_MAGIC)
    {
        struct stat sd, par;
        return stat(PIVOT_ROOT, &sd) == 0 && stat(PIVOT_ROOT "/..", &par) == 0 && sd.st_dev != par.st_dev;
    }
    return false;
}

/* M6 has no HiBy NOS DAC and no BT transport yet; keep upstream sloppy linked. */
bool hiby_dac_has_nos(void) { return false; }
void hiby_dac_set_nos(bool on) { (void)on; }
void hiby_bt_last_why(char *out, int size) { if (size > 0) out[0] = '\0'; }
void sl_bt_last_why(char *out, int size) { if (size > 0) out[0] = '\0'; }
