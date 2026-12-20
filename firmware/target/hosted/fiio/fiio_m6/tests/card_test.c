/* gcc -Wall -Wextra -I.. card_test.c ../m6-card.c -Wl,--wrap=statfs -Wl,--wrap=stat -o card_test */
#include <assert.h>
#include <errno.h>
#include <linux/magic.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include "config.h"
#include "m6-card.h"

static int ret;
static long type;
static dev_t sd_dev = 1, par_dev = 1;
int __wrap_statfs(const char *path, struct statfs *fs)
{
    assert(strcmp(path, PIVOT_ROOT) == 0);
    if (ret) { errno = ENOENT; return -1; }
    fs->f_type = type;
    return 0;
}
int __wrap_stat(const char *path, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (strcmp(path, PIVOT_ROOT) == 0) { st->st_dev = sd_dev; return 0; }
    if (strcmp(path, PIVOT_ROOT "/..") == 0) { st->st_dev = par_dev; return 0; }
    errno = ENOENT;
    return -1;
}

int main(void)
{
    ret = 1; assert(!m6_card_ready());
    /* Unmounted ext4 mountpoint (same st_dev as parent): not ready */
    ret = 0; type = EXT4_SUPER_MAGIC; sd_dev = 1; par_dev = 1; assert(!m6_card_ready());
    /* Mounted ext4 SD partition (distinct st_dev): ready */
    sd_dev = 2; par_dev = 1; assert(m6_card_ready());
    /* Classic vfat SD mount: ready */
    type = MSDOS_SUPER_MAGIC; assert(m6_card_ready());
    return 0;
}
