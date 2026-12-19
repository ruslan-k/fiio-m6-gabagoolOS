/* The card's folder of ours was .rockbox/sloppy up to 1.6.2 and is .rockbox/gabagool from 1.6.3.
 * Run once at the start, before anything opens a file in it. What is only in the old folder moves
 * across (one rename when the new folder isn't there yet). A file in both keeps the newer copy: the
 * release's own files are newer than the old build's, a save newer than its old copy. Only a file
 * with a copy across is ever removed, so a stop half way loses nothing and the next start carries on. */
#ifndef SLOPPY_CARDMOVE_H
#define SLOPPY_CARDMOVE_H

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* what the move did, for the log once it opens */
struct sl_cardmove { int moved, replaced, dropped, left; };

static void sl_cardmove_merge(const char *from, const char *to, struct sl_cardmove *r)
{
    /* a rename inside the folder being read can hide entries from readdir: pass again until quiet */
    for (int pass = 0; pass < 8; pass++)
    {
        DIR *d = opendir(from);
        if (!d) return;
        int changed = 0;
        struct dirent *e;
        char a[512], b[512];
        while ((e = readdir(d)))
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(a, sizeof a, "%s/%s", from, e->d_name);
            snprintf(b, sizeof b, "%s/%s", to, e->d_name);
            struct stat sa, sb;
            if (lstat(a, &sa)) continue;
            if (lstat(b, &sb))
            {
                if (!rename(a, b)) { r->moved++; changed++; }
            }
            else if (S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode))
            {
                sl_cardmove_merge(a, b, r);
                if (!rmdir(a)) changed++;
            }
            else if (!S_ISDIR(sa.st_mode) && !S_ISDIR(sb.st_mode))
            {
                if (sa.st_mtime > sb.st_mtime ? !rename(a, b) && ++r->replaced : !unlink(a) && ++r->dropped)
                    changed++;
            }
        }
        closedir(d);
        if (!changed) break;
    }
}

static void sl_cardmove_left(const char *dir, struct sl_cardmove *r)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) r->left++;
    closedir(d);
}

/* rockbox: the card's .rockbox folder. True when there was an old folder to move. */
static bool sl_cardmove(const char *rockbox, struct sl_cardmove *r)
{
    char from[256], to[256];
    struct stat st;
    memset(r, 0, sizeof *r);
    /* what Erase GabagoolOS data set aside goes with it, so it is still cleared */
    for (int i = 0; i < 10; i++)
    {
        snprintf(from, sizeof from, "%s/sloppy-erased%d", rockbox, i);
        if (stat(from, &st)) continue;
        for (int j = 0; j < 10; j++)
        {
            snprintf(to, sizeof to, "%s/gabagool-erased%d", rockbox, j);
            if (stat(to, &st) && !rename(from, to)) break;
        }
    }
    snprintf(from, sizeof from, "%s/sloppy-erase", rockbox);
    snprintf(to, sizeof to, "%s/gabagool-erase", rockbox);
    if (!stat(from, &st) && stat(to, &st)) rename(from, to);
    snprintf(from, sizeof from, "%s/sloppy", rockbox);
    snprintf(to, sizeof to, "%s/gabagool", rockbox);
    if (stat(from, &st) || !S_ISDIR(st.st_mode)) return false;
    if (stat(to, &st))
    {
        if (!rename(from, to)) { r->moved = 1; return true; }
        mkdir(to, 0777);
    }
    sl_cardmove_merge(from, to, r);
    if (rmdir(from)) sl_cardmove_left(from, r);
    return true;
}

#endif
