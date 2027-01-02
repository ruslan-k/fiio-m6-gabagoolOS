/* The sign-in files among the saves: a key or password of the owner's, with the server's address and name
 * where there is one, and nothing else. One copy is enough, the one in use: they are left out of the copies of the saves (sloppy_savebackup.h), none is kept aside by the card's
 * move (sloppy_cardmove.h), and signing out clears any that is left. While the one in use is damaged the others are
 * left alone: one of them may be the only one that still works. Exact names in our own folders only.
 * Plain C library only: it runs in main() too. */
#ifndef SLOPPY_KEYFILES_H
#define SLOPPY_KEYFILES_H

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SL_SAVEBACKUP_DIR ".gabagool-backups"   /* on the card's top: a .rockbox folder replaced by mistake on a computer leaves it */

enum {
    SL_KEYS_LISTENBRAINZ = 1,
    SL_KEYS_LASTFM       = 2,
    SL_KEYS_MUSIC        = 4,
    SL_KEYS_ABS          = 8,
    SL_KEYS_APIKEYS      = 16,
    SL_KEYS_REMOTE       = 32,
    SL_KEYS_SHARE        = 64,
    SL_KEYS_PINS         = 128,
    SL_KEYS_LOCK         = 256,
    SL_KEYS_ALL          = 511
};
/* the file's folder under ours ("" or "x/"), its name, what it begins with, whose it is */
static const struct sl_keyfile { const char *dir, *name, *head; int who; } sl_keyfiles[] = {
    { "", "listenbrainz.token", "", SL_KEYS_LISTENBRAINZ },
    { "", "lastfm.session", "", SL_KEYS_LASTFM },
    { "subsonic/", "servers.tsv", "SUB1\t", SL_KEYS_MUSIC },   /* the music servers */
    { "abs/", "server.tsv", "ABS1\n", SL_KEYS_ABS },           /* Audiobookshelf's */
    { "", "keys.bin", "GBK1", SL_KEYS_APIKEYS },               /* personal API keys (binary) */
    { "", "remote-phones", "", SL_KEYS_REMOTE },               /* paired remote cookies */
    { "", "transfer-devices", "", SL_KEYS_SHARE },             /* paired web-transfer cookies */
    { "", "tls-pins", "", SL_KEYS_PINS },                      /* pinned TLS cert hashes */
    { "", "lock.auth", "GLK1", SL_KEYS_LOCK },                 /* screen lock credential hash */
};
#define SL_KEYFILES (sizeof sl_keyfiles / sizeof sl_keyfiles[0])

/* What a name is to a key file: the file itself, or one left beside it with the same key in it (a write a
 * power cut stopped, a copy the card's move kept aside). */
enum { SL_KEYFILE_NOT, SL_KEYFILE_ITSELF, SL_KEYFILE_LEFTOVER };
static inline int sl_keyfile_is(const struct sl_keyfile *k, const char *name)
{
    size_t n = strlen(k->name);
    if (strncmp(name, k->name, n)) return SL_KEYFILE_NOT;
    name += n;
    if (!*name) return SL_KEYFILE_ITSELF;
    return !strcmp(name, ".tmp") || !strcmp(name, ".new") ||
           (!strncmp(name, ".older", 6) && name[6] >= '1' && name[6] <= '9' && !name[7]) ? SL_KEYFILE_LEFTOVER : SL_KEYFILE_NOT;
}
/* there, and not empty, cut to zeros or unreadable */
static inline bool sl_keyfile_sound(const struct sl_keyfile *k, const char *path)
{
    FILE *f = fopen(path, "rb");
    char b[4096];
    size_t n, all = 0, h = strlen(k->head);
    bool ok = f != NULL;
    bool binary = !strcmp(k->head, "GBK1") || !strcmp(k->head, "GLK1");
    while (ok && (n = fread(b, 1, sizeof b, f)) > 0)
    {
        ok = (binary || !memchr(b, 0, n)) && (all || (n >= h && !memcmp(b, k->head, h)));
        all += n;
    }
    if (f) { if (ferror(f)) ok = false; fclose(f); }
    memset(b, 0, sizeof b);
    return ok && all;
}
/* the key file, or one left beside it, that rel (a path under our folder) is; NULL: neither */
static inline const struct sl_keyfile *sl_keyfile(const char *rel)
{
    for (size_t i = 0; i < SL_KEYFILES; i++)
    {
        size_t n = strlen(sl_keyfiles[i].dir);
        if (!strncmp(rel, sl_keyfiles[i].dir, n) && sl_keyfile_is(&sl_keyfiles[i], rel + n)) return &sl_keyfiles[i];
    }
    return NULL;
}

/* Those of who in one folder of saves away, or only what is left beside them. False: one is still there. */
static inline bool sl_keyfiles_clear(const char *folder, int who, bool leftovers)
{
    bool ok = true;
    for (size_t i = 0; i < SL_KEYFILES; i++)
    {
        const struct sl_keyfile *k = &sl_keyfiles[i];
        if (!(k->who & who)) continue;
        char dir[720], p[1000];
        if (snprintf(dir, sizeof dir, "%s/%s", folder, k->dir) >= (int)sizeof dir) { ok = false; continue; }
        for (int pass = 0; pass < 8; pass++)   /* a file gone can hide the next from readdir */
        {
            DIR *d = opendir(dir);
            if (!d) { if (errno != ENOENT && errno != ENOTDIR) ok = false; break; }
            int gone = 0;
            struct dirent *e;
            while ((e = readdir(d)))
            {
                int is = sl_keyfile_is(k, e->d_name);
                struct stat st;
                if (!is || (leftovers && is == SL_KEYFILE_ITSELF)) continue;
                if (snprintf(p, sizeof p, "%s%s", dir, e->d_name) >= (int)sizeof p) continue;
                if (lstat(p, &st) || !S_ISREG(st.st_mode)) continue;
                if (!unlink(p)) gone++;
                else if (errno != ENOENT) ok = false;
            }
            closedir(d);
            if (!gone) break;
        }
    }
    return ok;
}

/* ... and in every copy of the saves: <n>-<build>, half made (.part) or whole, nothing else in there */
static inline bool sl_keyfiles_clear_copies(const char *rockbox, int who)
{
    char bk[600], p[700];
    snprintf(bk, sizeof bk, "%s/../" SL_SAVEBACKUP_DIR, rockbox);
    DIR *d = opendir(bk);
    if (!d) return errno == ENOENT;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(d)))
    {
        size_t n = strspn(e->d_name, "0123456789");
        if (!n || e->d_name[n] != '-') continue;
        static const char *const in[] = { "gabagool", "sloppy" };
        for (int i = 0; i < 2; i++)
            if (snprintf(p, sizeof p, "%s/%s/%s", bk, e->d_name, in[i]) >= (int)sizeof p || !sl_keyfiles_clear(p, who, false)) ok = false;
    }
    closedir(d);
    return ok;
}

/* The start's: the keys older builds put in the copies, and those left beside the ones in use, which stay.
 * Once a build, and after every new copy (a build gone back to makes them with the keys in); one that
 * could not go is tried again at the next start. */
#define SL_KEYFILES_MARK SL_SAVEBACKUP_DIR "/no-keys"
static inline bool sl_keyfiles_start(const char *rockbox, const char *build, bool copied)
{
    char mark[600], p[600], b[80] = "";
    snprintf(mark, sizeof mark, "%s/../" SL_KEYFILES_MARK, rockbox);
    FILE *f = fopen(mark, "r");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = '\0'; fclose(f); }
    b[strcspn(b, "\n")] = '\0';
    if (!copied && !strcmp(b, build)) return true;
    int who = 0;
    for (size_t i = 0; i < SL_KEYFILES; i++)
    {
        struct stat st;
        snprintf(p, sizeof p, "%s/gabagool/%s%s", rockbox, sl_keyfiles[i].dir, sl_keyfiles[i].name);
        bool none = lstat(p, &st) && (errno == ENOENT || errno == ENOTDIR);
        if (none || sl_keyfile_sound(&sl_keyfiles[i], p)) who |= sl_keyfiles[i].who;
    }
    bool ok = who == SL_KEYS_ALL;          /* a damaged one: again at the next start, until it is good or gone */
    snprintf(p, sizeof p, "%s/gabagool", rockbox);
    if (!sl_keyfiles_clear(p, who, true)) ok = false;
    if (!sl_keyfiles_clear_copies(rockbox, who)) ok = false;
    if (!ok) { unlink(mark); return false; }
    if ((f = fopen(mark, "w"))) { fprintf(f, "%s\n", build); fclose(f); }   /* no folder of copies: nothing to mark */
    return true;
}

/* Signed out, or one server of several removed: the file in use is seen to already; every other copy of it goes too, also one in the folder of
 * 1.6.2 and older that the next start would move back in. */
static inline bool sl_keyfiles_signed_out(const char *rockbox, int who)
{
    char p[600];
    snprintf(p, sizeof p, "%s/gabagool", rockbox);
    bool ok = sl_keyfiles_clear(p, who, true);
    snprintf(p, sizeof p, "%s/sloppy", rockbox);
    if (!sl_keyfiles_clear(p, who, false)) ok = false;
    if (!sl_keyfiles_clear_copies(rockbox, who)) ok = false;
    if (!ok) { snprintf(p, sizeof p, "%s/../" SL_KEYFILES_MARK, rockbox); unlink(p); }   /* the next start tries again */
    return ok;
}
#endif
