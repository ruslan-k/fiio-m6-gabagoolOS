/* A copy of everyone's saves, made at the first start of each new build, before anything opens them.
 * GPLv2+. An update, a reinstall or going back a version and forward again once lost a listening history
 * (sloppy_cardmove.h, 23 Dec): whatever a build does to the saves after this, the ones from before it are
 * on the card in .gabagool-backups/<n>-<build>/ (and again whenever an old build left saves in
 * .rockbox/sloppy), the newest three kept. It sits beside .rockbox, not in it: a .rockbox folder replaced
 * on a computer instead of merged takes the saves with it, not their copy. What the player makes
 * again by itself (covers, waves, library.bin, logs) is left out, and so are the sign-ins (sloppy_keyfiles.h) and any other file over 4 MB, but
 * never the history or a list (copied first, whatever their size); the themes' pictures go last; the whole copy stops at 16 MB, or when the card has less than 64 MB free. Plain C library only: it runs in
 * main() before Rockbox's own file calls are up. */
#ifndef SLOPPY_SAVEBACKUP_H
#define SLOPPY_SAVEBACKUP_H

#include "sloppy_cardmove.h"
#include <sys/statvfs.h>
#include <time.h>

#define SL_SAVEBACKUP_KEEP 3
#define SL_SAVEBACKUP_FILE_MAX (4L * 1024 * 1024)
#define SL_SAVEBACKUP_ALL_MAX (16L * 1024 * 1024)
#define SL_SAVEBACKUP_CARD_MIN (64ULL * 1024 * 1024)

/* what it did, for the log once it opens: files and bytes copied, files left out, 0 made / 1 not needed
 * (this build has one) / 2 or more why not */
struct sl_savebackup { int files, skipped, why; long bytes; char name[64], first_skipped[64]; };

/* The ones that matter most, copied first and whatever their size, within the whole copy's limit: the
 * history (40000 plays kept, 80000 at most before it trims itself: under 1 MB) and the lists (a star or a
 * like a song: 5 MB is a library of about 50000 songs, all rated). */
static bool sl_savebackup_first(const char *rel)
{
    return !strcmp(rel, "plays.dat") || sl_cardmove_list(rel);
}
static void sl_savebackup_skip(struct sl_savebackup *r, const char *rel)
{
    if (!r->skipped++) snprintf(r->first_skipped, sizeof r->first_skipped, "%s", rel);
}

static bool sl_savebackup_walk(const char *from, const char *to, const char *rel, struct sl_savebackup *r, int pass)
{
    DIR *d = opendir(from);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    char a[512], b[512], sub[256];
    while (ok && (e = readdir(d)))
    {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(sub, sizeof sub, "%s%s", rel, e->d_name);
        if (!*rel && !strcmp(e->d_name, SL_SAVEBACKUP_DIR)) continue;
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        struct stat st;
        if (lstat(a, &st)) continue;
        if (S_ISDIR(st.st_mode))
        {
            char deeper[260];
            snprintf(deeper, sizeof deeper, "%s/", sub);
            if (sl_cardmove_cache(deeper)) continue;
            if (!strcmp(deeper, "addons/") || !strcmp(deeper, "addon-data/")) continue;   /* the add-ons: big, installed again from where they came; apps, which keep something of their own, are off */
            mkdir(b, 0750);
            ok = sl_savebackup_walk(a, b, deeper, r, pass);
        }
        else if (S_ISREG(st.st_mode))
        {
            if (sl_keyfile(sub)) continue;         /* a sign-in: only ever the one in use */
            bool top = sl_savebackup_first(sub);
            if (pass != (top ? 0 : strncmp(sub, "themes/", 7) ? 1 : 2)) continue;    /* another pass's */
            if (sl_cardmove_cache(sub) || strstr(e->d_name, ".join") || strstr(e->d_name, ".recover") || (pass == 2 && strstr(e->d_name, ".small")) || !strcmp(sub, "addon-preview.rgb565")) continue;   /* made again by the player */
            if ((!top && st.st_size > SL_SAVEBACKUP_FILE_MAX) || r->bytes + st.st_size > SL_SAVEBACKUP_ALL_MAX)
            {
                sl_savebackup_skip(r, sub);
                continue;
            }
            int copied = sl_cardmove_copy(a, b);
            if (copied == SL_CARDMOVE_NO_READ) { sl_savebackup_skip(r, sub); continue; }   /* one the card can't read doesn't cost the others their copy */
            if (copied != SL_CARDMOVE_COPIED) { ok = false; break; }
            r->files++;
            r->bytes += (long)st.st_size;
        }
    }
    closedir(d);
    return ok;
}

/* One of our own backups away: only ever a folder inside backups/ (checked), never anything else. */
static bool sl_savebackup_rmtree(const char *path)
{
    if (!strstr(path, "/" SL_SAVEBACKUP_DIR "/")) return false;
    DIR *d = opendir(path);
    if (d)
    {
        struct dirent *e;
        char p[600];
        while ((e = readdir(d)))
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(p, sizeof p, "%s/%s", path, e->d_name);
            struct stat st;
            if (lstat(p, &st)) continue;
            if (S_ISDIR(st.st_mode)) sl_savebackup_rmtree(p);
            else unlink(p);
        }
        closedir(d);
    }
    return !rmdir(path);
}

/* the backups' numbers: the newest, and the oldest past the ones kept */
static void sl_savebackup_prune(const char *bk)
{
    for (;;)
    {
        DIR *d = opendir(bk);
        if (!d) return;
        int n = 0, low = -1;
        char oldest[260] = "";
        struct dirent *e;
        while ((e = readdir(d)))
        {
            int k;
            if (sscanf(e->d_name, "%d-", &k) != 1 || e->d_name[0] < '0' || e->d_name[0] > '9') continue;
            n++;
            if (low < 0 || k < low) { low = k; snprintf(oldest, sizeof oldest, "%s", e->d_name); }
        }
        closedir(d);
        if (n <= SL_SAVEBACKUP_KEEP || !oldest[0]) return;
        char p[512];
        snprintf(p, sizeof p, "%s/%s", bk, oldest);
        if (!sl_savebackup_rmtree(p)) return;
    }
}

static int sl_savebackup_next(const char *bk)
{
    DIR *d = opendir(bk);
    int hi = 0;
    struct dirent *e;
    while (d && (e = readdir(d)))
    {
        int k;
        if (e->d_name[0] >= '0' && e->d_name[0] <= '9' && sscanf(e->d_name, "%d-", &k) == 1 && k > hi) hi = k;
    }
    if (d) closedir(d);
    return hi + 1;
}

/* The old folder has something of an old build's in it. "Restart to dual boot" makes it for the boot
 * menu's note alone, and leaves it empty: no reason for another copy, which would push out an older one. */
static bool sl_savebackup_old(const char *old)
{
    DIR *d = opendir(old);
    bool some = false;
    struct dirent *e;
    while (d && !some && (e = readdir(d)))
        some = strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, "boot-menu.once");
    if (d) closedir(d);
    return some;
}

/* rockbox: the card's .rockbox. build: this build's name, as the log shows it. The copy holds both
 * folders the saves can be in, as gabagool/ and sloppy/ (the folder of 1.6.2 and older). */
static void sl_savebackup(const char *rockbox, const char *build, struct sl_savebackup *r)
{
    char folder[300], old[300], bk[320], mark[360], p[600], b[80] = "";
    memset(r, 0, sizeof *r);
    struct stat st;
    snprintf(folder, sizeof folder, "%s/gabagool", rockbox);
    snprintf(old, sizeof old, "%s/sloppy", rockbox);
    bool have_new = !stat(folder, &st) && S_ISDIR(st.st_mode), have_old = sl_savebackup_old(old);
    if (!have_new && !have_old) { r->why = 2; return; }   /* nothing saved yet */
    snprintf(bk, sizeof bk, "%s/../" SL_SAVEBACKUP_DIR, rockbox);
    snprintf(mark, sizeof mark, "%s/last-build", bk);
    FILE *f = fopen(mark, "r");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = '\0'; fclose(f); }
    b[strcspn(b, "\n")] = '\0';
    if (!strcmp(b, build) && !have_old) { r->why = 1; return; }
    struct statvfs v;
    if (!statvfs(rockbox, &v) && (unsigned long long)v.f_bavail * v.f_frsize < SL_SAVEBACKUP_CARD_MIN) { r->why = 3; return; }
    mkdir(bk, 0750);
    /* a copy a power cut stopped half way: ours, and of no use */
    DIR *d = opendir(bk);
    struct dirent *e;
    while (d && (e = readdir(d)))
    {
        size_t n = strlen(e->d_name);
        if (n > 5 && !strcmp(e->d_name + n - 5, ".part"))
        {
            snprintf(p, sizeof p, "%s/%s", bk, e->d_name);
            sl_savebackup_rmtree(p);
        }
    }
    if (d) closedir(d);
    char safe[40];
    snprintf(safe, sizeof safe, "%s", build);
    for (char *c = safe; *c; c++) if (*c == '/' || *c == ' ' || *c == ':') *c = '_';
    snprintf(r->name, sizeof r->name, "%04d-%s", sl_savebackup_next(bk), safe);
    snprintf(p, sizeof p, "%s/%s.part", bk, r->name);
    if (mkdir(p, 0750)) { r->why = 4; return; }
    char sub[640];
    bool ok = true;
    /* the history and the lists of both folders first, then the rest, and the themes' wallpaper pictures (768 KB
     * each) in what room is left */
    for (int pass = 0; ok && pass < 3; pass++)
    {
        if (have_new) { snprintf(sub, sizeof sub, "%s/gabagool", p); mkdir(sub, 0750); ok = sl_savebackup_walk(folder, sub, "", r, pass); }
        if (ok && have_old) { snprintf(sub, sizeof sub, "%s/sloppy", p); mkdir(sub, 0750); ok = sl_savebackup_walk(old, sub, "", r, pass); }
    }
    if (!ok)
    {
        sl_savebackup_rmtree(p);           /* only our own half-made copy */
        r->why = 5;
        return;
    }
    char done[400];
    snprintf(done, sizeof done, "%s/%s", bk, r->name);
    if (rename(p, done)) { sl_savebackup_rmtree(p); r->why = 6; return; }
    char tmp[380];
    snprintf(tmp, sizeof tmp, "%s.new", mark);
    if ((f = fopen(tmp, "w")))
    {
        bool w = fprintf(f, "%s\n", build) > 0;
        if (fflush(f) || fsync(fileno(f))) w = false;
        if (fclose(f)) w = false;
        if (!w || rename(tmp, mark)) unlink(tmp);
    }
    sl_savebackup_prune(bk);
}
#endif
