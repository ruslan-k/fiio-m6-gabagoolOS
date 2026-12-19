/* Other OSes on the card, for the R1 boot menu.
 *
 * The owner makes a folder called other-firmware at the top of the card and,
 * inside it, one folder for each OS, named as it should show on the menu.
 * Each of those holds
 *   start.sh   a shell script that starts the OS and keeps running for as
 *              long as it does
 * The boot menu shows an "Other OSes" row while there is at least one, and
 * lists the first SO_MAX by name. Choosing one runs "sh start.sh" from inside
 * its folder, with the card still mounted and everything the script prints
 * kept in start.log beside it. When the script ends, the boot menu comes
 * back; one that ends within SO_QUICK seconds counts as not having started.
 *
 * An OS's own updater leaves a whole update file (r1.upt) at the top of the
 * card for HiBy's recovery to flash over everything, this boot menu
 * included. The start.sh recipes keep it from arming that; here the file is
 * taken into the OS's own folder instead, where its start.sh finds it, so
 * the update lands in that OS alone (so_mark, so_catch).
 *
 * Plain C and POSIX only, so bootloader/boot-other-test.sh runs it on a Mac. */
#ifndef SLOPPY_BOOT_OTHER_H
#define SLOPPY_BOOT_OTHER_H
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define SO_FOLDER "other-firmware"
#define SO_START  "start.sh"
#define SO_LOG    "start.log"
#define SO_MARK   ".running"  /* in the folder: which OS is running, and the update file as it was */
#define SO_UPT    "r1.upt"    /* at the card's top: what HiBy's recovery would flash */
#define SO_UPT_OLD SO_UPT ".previous"
#define SO_MAX 3            /* shown at once */
#define SO_NAME_MAX 64      /* bytes; the menu cuts what is too wide to show */
#ifndef SO_QUICK
#define SO_QUICK 10         /* seconds */
#endif
#define SO_PATH 512

/* True when dir/name is a folder with a start.sh that has something in it. */
static bool so_has(const char *dir, const char *name)
{
    char path[SO_PATH];
    struct stat st;
    if (name[0] == '\0' || name[0] == '.' || strchr(name, '/') || strlen(name) >= SO_NAME_MAX)
        return false;
    if (snprintf(path, sizeof path, "%s/%s/" SO_START, dir, name) >= (int)sizeof path)
        return false;
    return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
}

/* The OS folders in dir, first SO_MAX by name (capitals and small letters
 * together). Returns how many. */
static int so_list(const char *dir, char names[SO_MAX][SO_NAME_MAX])
{
    int n = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)))
    {
        if (!so_has(dir, e->d_name))
            continue;
        int at = n;                          /* where it goes, kept in order */
        while (at > 0 && strcasecmp(e->d_name, names[at - 1]) < 0)
            at--;
        if (at >= SO_MAX)
            continue;
        for (int k = n < SO_MAX ? n : SO_MAX - 1; k > at; k--)
            memcpy(names[k], names[k - 1], SO_NAME_MAX);
        memcpy(names[at], e->d_name, strlen(e->d_name) + 1);   /* so_has kept it under SO_NAME_MAX */
        if (n < SO_MAX)
            n++;
    }
    if (d)
        closedir(d);
    return n;
}

/* What the update file at the card's top is right now: its size and time,
 * or "none". Two of these differ when the file has been put there or
 * replaced in between, whatever the clock did. */
static void so_upt_id(const char *card, char id[48])
{
    char path[SO_PATH];
    struct stat st;
    snprintf(path, sizeof path, "%s/" SO_UPT, card);
    if (stat(path, &st) || !S_ISREG(st.st_mode))
        snprintf(id, 48, "none");
    else
        snprintf(id, 48, "%lld %lld", (long long)st.st_size, (long long)st.st_mtime);
}

/* Notes that OS name is about to run, and what the update file is now. */
static void so_mark(const char *card, const char *dir, const char *name)
{
    char path[SO_PATH], id[48];
    so_upt_id(card, id);
    snprintf(path, sizeof path, "%s/" SO_MARK, dir);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "%s\n%s\n", name, id);
    fclose(f);
}

/* After an OS has run, however it ended (the mark is still there after a
 * restart from inside it): an update file that came to the card's top
 * meanwhile is that OS's own, and goes into its folder. The one it had is
 * kept beside it as r1.upt.previous. Returns true when a file was moved. */
static bool so_catch(const char *card, const char *dir)
{
    char mark[SO_PATH], name[SO_NAME_MAX] = "", was[48] = "", now[48];
    snprintf(mark, sizeof mark, "%s/" SO_MARK, dir);
    FILE *f = fopen(mark, "r");
    if (!f)
        return false;
    if (fgets(name, sizeof name, f))
        name[strcspn(name, "\r\n")] = '\0';
    if (fgets(was, sizeof was, f))
        was[strcspn(was, "\r\n")] = '\0';
    fclose(f);
    unlink(mark);
    so_upt_id(card, now);
    if (!was[0] || !strcmp(now, "none") || !strcmp(now, was) || !so_has(dir, name))
        return false;
    char from[SO_PATH], to[SO_PATH + sizeof SO_UPT_OLD + 1], old[SO_PATH + sizeof SO_UPT_OLD + 1];
    snprintf(from, sizeof from, "%s/" SO_UPT, card);
    snprintf(to, sizeof to, "%s/%s/" SO_UPT, dir, name);
    snprintf(old, sizeof old, "%s/%s/" SO_UPT_OLD, dir, name);
    struct stat st;
    if (!stat(to, &st) && rename(to, old))
        return false;
    if (rename(from, to))
        return false;
    printf("other OS: the update it left on the card is now %s\n", to);
    sync();
    return true;
}

/* Runs the start.sh of the OS folder name in dir and waits for it to end.
 * Returns the seconds it ran, or -1 when it could not be started at all.
 * Call it before anything else in the program is running: it blocks for as
 * long as the OS does. */
static int so_run(const char *parent, const char *name)
{
    char dir[SO_PATH];
    if (!so_has(parent, name))
        return -1;
    snprintf(dir, sizeof dir, "%s/%s", parent, name);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0)
    {
        /* the log by its whole path: in the boot menu, open() is Rockbox's,
         * which takes a path that doesn't start at the card to be on it */
        char log[SO_PATH + sizeof SO_LOG + 1];
        snprintf(log, sizeof log, "%s/" SO_LOG, dir);
        if (chdir(dir))
            _exit(126);
        int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
        {
            dup2(fd, 1);
            dup2(fd, 2);
            if (fd > 2)
                close(fd);
        }
        execl("/bin/sh", "sh", SO_START, (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            return -1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (int)(t1.tv_sec - t0.tv_sec);
}
#endif
