/* SPDX-License-Identifier: GPL-2.0-or-later
 * Zero-fork inotify watcher for /run/m6-deploy-stop.
 * Replaces m6-gabagool.sh's 1 Hz `while kill -0; do sleep 1; done` loop:
 * blocks in kernel inotify read (0% CPU, 0 wakeups/s) until stop_file appears,
 * then stops <pid> cleanly (SIGTERM, 10 s grace, SIGKILL).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <unistd.h>

static int pid_alive(pid_t pid)
{
    if (kill(pid, 0) != 0) return 0;
    char p[64], buf[256];
    snprintf(p, sizeof p, "/proc/%ld/stat", (long)pid);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    char *rp = strrchr(buf, ')');
    if (rp && rp[1] == ' ' && (rp[2] == 'Z' || rp[2] == 'X')) return 0;
    return 1;
}

static void stop_pid(pid_t pid)
{
    printf("GABA_NATIVE_DEPLOY_STOP_PLAYER pid=%ld\n", (long)pid);
    fflush(stdout);
    if (kill(pid, SIGTERM) != 0) return;
    for (int i = 0; i < 20; i++) {
        if (!pid_alive(pid)) return;
        usleep(500000);
    }
    kill(pid, SIGKILL);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    char *end = NULL;
    long p = strtol(argv[1], &end, 10);
    if (!end || *end != '\0' || p <= 1) return 2;
    pid_t pid = (pid_t)p;
    const char *stop_path = argv[2];

    /* Die immediately if parent shell exits. */
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() == 1) return 0;

    char dir[PATH_MAX];
    const char *slash = strrchr(stop_path, '/');
    if (slash && slash != stop_path) {
        size_t len = (size_t)(slash - stop_path);
        if (len >= sizeof dir) return 2;
        memcpy(dir, stop_path, len);
        dir[len] = '\0';
    } else if (slash == stop_path) {
        strcpy(dir, "/");
    } else {
        strcpy(dir, ".");
    }

    int ifd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (ifd < 0) return 1;
    if (inotify_add_watch(ifd, dir, IN_CREATE | IN_MOVED_TO) < 0) {
        close(ifd);
        return 1;
    }

    if (access(stop_path, F_OK) == 0) {
        stop_pid(pid);
        close(ifd);
        return 0;
    }

    char ibuf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        struct pollfd pfd = { .fd = ifd, .events = POLLIN };
        int pr = poll(&pfd, 1, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        while (read(ifd, ibuf, sizeof ibuf) > 0) {}
        if (access(stop_path, F_OK) == 0) {
            stop_pid(pid);
            break;
        }
    }
    close(ifd);
    return 0;
}
