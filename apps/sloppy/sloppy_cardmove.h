/* The card's folder of ours was .rockbox/sloppy up to 1.6.2 and is .rockbox/gabagool from 1.6.3.
 * Run once at the start, before anything opens a file in it. What is only in the old folder moves
 * across (one rename when the new folder isn't there yet). A file in both keeps the newer copy: the
 * release's own files are newer than the old build's, a save newer than its old copy. Only a file
 * with a copy across is ever removed, so a stop half way loses nothing and the next start carries on.
 *
 * Going back to 1.6.2 or older and updating again leaves saves in both: the old build found no
 * .rockbox/sloppy and began new ones there. So the listening history is joined, and so are the lists a
 * line a thing (stars, likes, favourite albums, hidden artists, names kept together); of any other save
 * the copy that gives way stays beside the one kept, as <name>.older1 and on. A join the card had no
 * room for leaves both copies where they are, for the next start. Of a sign-in only the one kept stays
 * (sloppy_keyfiles.h).
 *
 * A power cut can leave a save empty, cut short or with zeros in it. Such a copy never wins over a good
 * one, whichever is newer, and is kept aside like any other. */
#ifndef SLOPPY_CARDMOVE_H
#define SLOPPY_CARDMOVE_H

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sloppy_keyfiles.h"

/* what the move did, for the log once it opens */
struct sl_cardmove { int moved, replaced, dropped, left; };

/* the record of plays.dat (struct sl_play, sloppy_history_state.h; the test checks they agree) */
struct sl_cardmove_play { uint32_t when, path_hash, ms; };
#define SL_CARDMOVE_PLAYS 0x31484c53u     /* SL_HIST_MAGIC */

static bool sl_cardmove_plays_open(FILE *f)
{
    uint32_t magic = 0;
    return f && fread(&magic, sizeof magic, 1, f) == 1 && magic == SL_CARDMOVE_PLAYS;
}

/* What a copy is like, read to its end: text or records throughout, zeros somewhere in it, nothing but
 * zeros (or nothing at all), or not to be read. */
enum { SL_CARDMOVE_SOUND, SL_CARDMOVE_ZEROS, SL_CARDMOVE_BLANK, SL_CARDMOVE_UNREAD };
static int sl_cardmove_shape(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return SL_CARDMOVE_UNREAD;
    char b[4096];
    size_t n;
    bool zeros = false, some = false;
    while ((n = fread(b, 1, sizeof b, f)) > 0)
    {
        zeros = zeros || memchr(b, 0, n);
        for (size_t i = 0; i < n && !some; i++) some = b[i] != 0;
    }
    bool unread = ferror(f);
    fclose(f);
    return unread ? SL_CARDMOVE_UNREAD : !some ? SL_CARDMOVE_BLANK : zeros ? SL_CARDMOVE_ZEROS : SL_CARDMOVE_SOUND;
}

/* A copy of a file, on the card before it counts. */
enum { SL_CARDMOVE_COPIED, SL_CARDMOVE_NO_READ, SL_CARDMOVE_NO_WRITE };
static int sl_cardmove_copy(const char *a, const char *b)
{
    FILE *in = fopen(a, "rb"), *out = in ? fopen(b, "wb") : NULL;
    bool ok = out != NULL;
    char buf[8192];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    bool unread = !in || ferror(in);
    if (in) fclose(in);
    if (out) { if (fflush(out) || fsync(fileno(out))) ok = false; if (fclose(out)) ok = false; }
    if (out && (unread || !ok)) unlink(b);
    return unread ? SL_CARDMOVE_NO_READ : ok ? SL_CARDMOVE_COPIED : SL_CARDMOVE_NO_WRITE;
}

/* The next record of a history; those of nothing but zeros (a power cut) are passed over. */
static bool sl_cardmove_play(struct sl_cardmove_play *p, FILE *f)
{
    while (fread(p, sizeof *p, 1, f) == 1)
        if (p->when || p->path_hash || p->ms) return true;
    return false;
}

/* Both histories as one, by time; a play in both is written once, so joining again after a stop half
 * way adds nothing. Half a record at the end (a power cut) is left out. */
static bool sl_cardmove_plays(const char *a, const char *b, FILE *out)
{
    FILE *f[2] = { fopen(a, "rb"), fopen(b, "rb") };
    bool ok = sl_cardmove_plays_open(f[0]) && sl_cardmove_plays_open(f[1]);
    if (ok)
    {
        uint32_t magic = SL_CARDMOVE_PLAYS;
        struct sl_cardmove_play p[2];
        bool have[2];
        ok = fwrite(&magic, sizeof magic, 1, out) == 1;
        for (int i = 0; i < 2; i++) have[i] = sl_cardmove_play(&p[i], f[i]);
        while (ok && (have[0] || have[1]))
        {
            bool same = have[0] && have[1] && !memcmp(&p[0], &p[1], sizeof p[0]);
            int i = !have[0] || (have[1] && p[1].when < p[0].when);
            ok = fwrite(&p[i], sizeof p[i], 1, out) == 1;
            if (same) have[!i] = sl_cardmove_play(&p[!i], f[!i]);
            have[i] = sl_cardmove_play(&p[i], f[i]);
        }
        ok = ok && !ferror(f[0]) && !ferror(f[1]);
    }
    for (int i = 0; i < 2; i++) if (f[i]) fclose(f[i]);
    return ok;
}

/* A save that is a list, a line a thing, by its path under the folder: where in a line what it is
 * about starts (skip), how many tab-separated fields name it (0: the rest of the line), its first line
 * when that is a header, and whether the newer copy's lines go first (a list read only so
 * far, as the podcasts' are, keeps what is newest). NULL: not one. */
struct sl_cardmove_list { const char *path; int skip, fields; const char *header; bool newer_first; };
static const struct sl_cardmove_list sl_cardmove_lists[] = {
    { "taste.txt", 1, 0, NULL, false },               /* "+/Music/x.flac" */
    { "ratings.txt", 2, 0, NULL, false },             /* "4<tab>/Music/x.flac" */
    { "favourite_albums.txt", 0, 0, NULL, false },
    { "hidden-artists.txt", 0, 0, NULL, false },
    { "keep_together.txt", 0, 0, NULL, false },
    { "podcasts/shows.tsv", 0, 1, "PODS1", true },     /* the shows followed, by their id */
    { "podcasts/progress.tsv", 0, 2, "PODP1", true },   /* places in episodes, by show and episode */
    { "lastfm.tsv", 0, 0, NULL, false },              /* scrobbles waiting, oldest first */
    { "scrobble.tsv", 0, 0, NULL, false },
};
static const struct sl_cardmove_list *sl_cardmove_list(const char *rel)
{
    for (size_t i = 0; i < sizeof sl_cardmove_lists / sizeof sl_cardmove_lists[0]; i++)
        if (!strcmp(rel, sl_cardmove_lists[i].path)) return &sl_cardmove_lists[i];
    return NULL;
}

/* what a line is about: its text from skip, up to the fields-th tab (or its end) */
static uint64_t sl_cardmove_key(const char *l, size_t n, const struct sl_cardmove_list *t)
{
    uint64_t h = 14695981039346656037ull;
    if (n && l[n - 1] == '\r') n--;
    int tabs = 0;
    for (size_t i = n > (size_t)t->skip ? (size_t)t->skip : 0; i < n; i++)
    {
        if (l[i] == '\t' && t->fields && ++tabs == t->fields) break;
        h = (h ^ (unsigned char)l[i]) * 1099511628211ull;
    }
    return h;
}
static int sl_cardmove_cmp(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

#define SL_CARDMOVE_LIST_MAX (8 * 1024 * 1024)
static char *sl_cardmove_read(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    char *s = NULL;
    if (f && !fstat(fileno(f), &st) && st.st_size <= SL_CARDMOVE_LIST_MAX && (s = malloc((size_t)st.st_size + 1)))
    {
        *n = fread(s, 1, (size_t)st.st_size, f);
        s[*n] = '\0';
        if (*n != (size_t)st.st_size) { free(s); s = NULL; }
    }
    if (f) fclose(f);
    return s;
}

/* a line's length, without its end: a zero in the text doesn't end it */
static size_t sl_cardmove_line(const char *s, size_t n)
{
    const char *end = n ? memchr(s, '\n', n) : NULL;
    return end ? (size_t)(end - s) : n;
}
/* Where a line's text starts: past the zeros in it. What the player wrote after a power cut is whole;
 * what was before the zeros may have been cut, and is only in the copy kept aside. */
static size_t sl_cardmove_text(const char *s, size_t len)
{
    size_t i = len;
    while (i && s[i - 1]) i--;
    return i;
}
/* the length of the list's header, 0 when it doesn't begin with it */
static size_t sl_cardmove_head(const char *s, size_t n, const char *header)
{
    size_t len = header ? strlen(header) : 0;
    return len && len < n && !memcmp(s, header, len) && s[len] == '\n' ? len + 1 : 0;
}
static bool sl_cardmove_put(FILE *out, const char *s, size_t n)
{
    return !n || fwrite(s, 1, n, out) == n;
}
/* the lines as they are, less the zeros; to_end: the last one gets its end when it has none */
static bool sl_cardmove_put_lines(FILE *out, const char *s, size_t n, bool to_end)
{
    if (!n) return true;
    if (!memchr(s, 0, n)) return sl_cardmove_put(out, s, n) && (!to_end || s[n - 1] == '\n' || fputc('\n', out) != EOF);
    bool ok = true;
    for (size_t i = 0, len; ok && i < n; i += len + 1)
    {
        len = sl_cardmove_line(s + i, n - i);
        size_t t = sl_cardmove_text(s + i, len);
        if (t < len) ok = sl_cardmove_put(out, s + i + t, len - t) && ((i + len == n && !to_end) || fputc('\n', out) != EOF);
    }
    return ok;
}

/* The older list's lines about what the newer one doesn't name, and all of the newer one (the list's
 * header first, whether or not a copy still has it; the newer's lines first or last as the list wants). */
static bool sl_cardmove_lines(const char *older, const char *newer, const struct sl_cardmove_list *t, FILE *out)
{
    size_t no = 0, nn = 0, n = 0, lines = 1;
    char *o = sl_cardmove_read(older, &no), *w = sl_cardmove_read(newer, &nn);
    uint64_t *keys = NULL;
    bool ok = o && w;
    size_t ho = ok ? sl_cardmove_head(o, no, t->header) : 0, hn = ok ? sl_cardmove_head(w, nn, t->header) : 0;
    if (ok)
    {
        for (size_t i = 0; i < nn; i++) lines += w[i] == '\n';
        ok = (keys = malloc(lines * sizeof *keys)) != NULL;
    }
    for (size_t i = hn, len; ok && i < nn; i += len + 1)
    {
        len = sl_cardmove_line(w + i, nn - i);
        size_t text = sl_cardmove_text(w + i, len);
        keys[n++] = sl_cardmove_key(w + i + text, len - text, t);
    }
    if (ok) qsort(keys, n, sizeof *keys, sl_cardmove_cmp);
    if (ok && t->header) ok = fprintf(out, "%s\n", t->header) > 0;
    if (ok && t->newer_first) ok = sl_cardmove_put_lines(out, w + hn, nn - hn, true);
    for (size_t i = ho, len; ok && i < no; i += len + 1)
    {
        len = sl_cardmove_line(o + i, no - i);
        size_t text = sl_cardmove_text(o + i, len);
        uint64_t k = sl_cardmove_key(o + i + text, len - text, t);
        if (text < len && !bsearch(&k, keys, n, sizeof k, sl_cardmove_cmp))
            ok = sl_cardmove_put(out, o + i + text, len - text) && fputc('\n', out) != EOF;
    }
    if (ok && !t->newer_first) ok = sl_cardmove_put_lines(out, w + hn, nn - hn, false);
    free(o);
    free(w);
    free(keys);
    return ok;
}

static bool sl_cardmove_is_plays(const char *path)
{
    FILE *f = fopen(path, "rb");
    bool ok = sl_cardmove_plays_open(f);
    if (f) fclose(f);
    return ok;
}
/* two lists that begin with different headers: not the same kind of file */
static bool sl_cardmove_heads_differ(const char *a, const char *b)
{
    char x[64] = "", y[64] = "";
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
    bool both = f && g && fgets(x, sizeof x, f) && fgets(y, sizeof y, g);
    if (f) fclose(f);
    if (g) fclose(g);
    return both && strchr(x, '\n') && strchr(y, '\n') && !strchr(x, '\t') && !strchr(y, '\t') && strcmp(x, y);
}

/* a list that begins with its header */
static bool sl_cardmove_has_head(const char *path, const char *header)
{
    char x[64] = "";
    FILE *f = fopen(path, "rb");
    size_t n = strlen(header);
    bool ok = f && fgets(x, sizeof x, f) && !strncmp(x, header, n) && x[n] == '\n';
    if (f) fclose(f);
    return ok;
}
/* A copy that can't be the save its name says. */
static bool sl_cardmove_bad(const char *rel, const char *path)
{
    const struct sl_cardmove_list *t = sl_cardmove_list(rel);
    const struct sl_keyfile *k = sl_keyfile(rel);
    if (k) return !sl_keyfile_sound(k, path);
    return sl_cardmove_shape(path) >= SL_CARDMOVE_BLANK || (!strcmp(rel, "plays.dat") && !sl_cardmove_is_plays(path)) ||
           (t && t->header && !sl_cardmove_has_head(path, t->header));
}

/* where a copy that gives way goes: <b>.older1 to .older9, the first not taken */
static bool sl_cardmove_slot(char *to, size_t n, const char *b)
{
    struct stat st;
    for (int i = 1; i < 10; i++)
        if (snprintf(to, n, "%s.older%d", b, i) < (int)n && lstat(to, &st)) return true;
    return false;
}

/* Two copies of one save as one, in b's place: written beside it, on the card before the rename.
 * NOT: they are no history or list, not two of a kind, or one can't be read. LATER: they are, and it could not be done now
 * (a full card, no memory), so neither may give way. */
enum { SL_CARDMOVE_JOINED, SL_CARDMOVE_NOT, SL_CARDMOVE_LATER };
static int sl_cardmove_join(const char *rel, const char *a, const char *b, bool a_newer)
{
    const struct sl_cardmove_list *t = sl_cardmove_list(rel);
    bool plays = !strcmp(rel, "plays.dat");
    if (!plays && !t) return SL_CARDMOVE_NOT;
    int sa = sl_cardmove_shape(a), sb = sl_cardmove_shape(b);
    struct stat st;
    if (sa == SL_CARDMOVE_UNREAD || sb == SL_CARDMOVE_UNREAD) return SL_CARDMOVE_NOT;
    if (t && ((!lstat(a, &st) && st.st_size > SL_CARDMOVE_LIST_MAX) || (!lstat(b, &st) && st.st_size > SL_CARDMOVE_LIST_MAX))) return SL_CARDMOVE_NOT;
    if (plays ? !sl_cardmove_is_plays(a) || !sl_cardmove_is_plays(b) : t->header && sl_cardmove_heads_differ(a, b)) return SL_CARDMOVE_NOT;
    char tmp[520], aside[520];
    snprintf(tmp, sizeof tmp, "%s.join", b);
    FILE *out = fopen(tmp, "wb");
    if (!out) return SL_CARDMOVE_LATER;
    bool ok = plays ? sl_cardmove_plays(a, b, out)
                    : sl_cardmove_lines(a_newer ? b : a, a_newer ? a : b, t, out);
    if (fflush(out) || fsync(fileno(out))) ok = false;
    if (fclose(out)) ok = false;
    /* the join leaves out what is around b's zeros, so b is kept whole as well (a always is) */
    if (ok && t && sb != SL_CARDMOVE_SOUND && !lstat(b, &st) && st.st_size)
        ok = sl_cardmove_slot(aside, sizeof aside, b) && sl_cardmove_copy(b, aside) == SL_CARDMOVE_COPIED;
    if (!ok || rename(tmp, b)) { unlink(tmp); return SL_CARDMOVE_LATER; }
    return SL_CARDMOVE_JOINED;
}

/* A save's copy that gives way, kept beside the other. */
static bool sl_cardmove_aside(const char *path, const char *b)
{
    char to[520];
    return sl_cardmove_slot(to, sizeof to, b) && !rename(path, to);
}
/* What the player makes again by itself, or a release brings: a copy of one may simply give way. Everything
 * else is somebody's save and is never deleted. */
static bool sl_cardmove_cache(const char *rel)
{
    static const char *const dirs[] = { "thumbs/", "waves/", "artists/", "tape/", "fonts/", "licences/",
                                        "podcasts/art/", "subsonic/art/", "abs/art/", "books/art/" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (!strncmp(rel, dirs[i], strlen(dirs[i]))) return true;
    /* a song a phone sent, kept while it plays: cast-<number>, with its kind */
    if (!strncmp(rel, "cast-", 5))
    {
        size_t d = strspn(rel + 5, "0123456789");
        if (d && (!rel[5 + d] || (rel[5 + d] == '.' && !strchr(rel, '/')))) return true;
    }
    const char *base = strrchr(rel, '/');
    base = base ? base + 1 : rel;
    size_t n = strlen(base);
    /* the start's and USB mode's pictures as fitted, their notes and the poster: made again from the pictures
     * in /Bootlogo, /Offlogo and /USBlogo. Not the wallpaper's: its picture may be gone from the card. */
    if (!strncmp(base, "bootlogo", 8) || !strncmp(base, "bootposter", 10) || !strncmp(base, "usblogo", 7) || !strncmp(base, "offlogo", 7)) return true;
    return !strcmp(base, "library.bin") || !strncmp(base, "update-check", 12) || (n > 4 && !strcmp(base + n - 4, ".log"));
}
/* two files with the same bytes: either may go, nothing is lost */
static bool sl_cardmove_same(const char *a, const char *b, off_t size)
{
    FILE *x = fopen(a, "rb"), *y = fopen(b, "rb");
    bool same = x && y;
    char ba[4096], bb[4096];
    for (off_t left = size; same && left > 0;)
    {
        size_t k = left > (off_t)sizeof ba ? sizeof ba : (size_t)left;
        same = fread(ba, 1, k, x) == k && fread(bb, 1, k, y) == k && !memcmp(ba, bb, k);
        left -= (off_t)k;
    }
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}

static void sl_cardmove_merge(const char *from, const char *to, const char *rel, struct sl_cardmove *r)
{
    /* a rename inside the folder being read can hide entries from readdir: pass again until quiet */
    for (int pass = 0; pass < 8; pass++)
    {
        DIR *d = opendir(from);
        if (!d) return;
        int changed = 0;
        struct dirent *e;
        char a[512], b[512], sub[256];
        while ((e = readdir(d)))
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(a, sizeof a, "%s/%s", from, e->d_name);
            snprintf(b, sizeof b, "%s/%s", to, e->d_name);
            snprintf(sub, sizeof sub, "%s%s", rel, e->d_name);
            struct stat sa, sb;
            if (lstat(a, &sa)) continue;
            if (lstat(b, &sb))
            {
                if (!rename(a, b)) { r->moved++; changed++; }
            }
            else if (S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode))
            {
                char deeper[260];
                snprintf(deeper, sizeof deeper, "%s/", sub);
                sl_cardmove_merge(a, b, deeper, r);
                if (!rmdir(a)) changed++;
            }
            else if (!S_ISDIR(sa.st_mode) && !S_ISDIR(sb.st_mode))
            {
                bool newer = sa.st_mtime > sb.st_mtime;
                int joined = sl_cardmove_join(sub, a, b, newer);
                if (joined == SL_CARDMOVE_LATER) continue;     /* both stay; the next start tries again */
                /* one of the two is empty or damaged: the whole one wins, however old */
                if (joined == SL_CARDMOVE_NOT && !sl_cardmove_cache(sub))
                {
                    bool bad = sl_cardmove_bad(sub, a);
                    if (bad != sl_cardmove_bad(sub, b)) newer = !bad;
                }
                if (joined == SL_CARDMOVE_JOINED)
                {
                    /* joined, and the old copy kept beside it as <name>.olderN, never deleted: what a
                     * recovery may still want. No slot left: it stays where it is, and joining it
                     * again adds nothing. */
                    if (sl_cardmove_aside(a, b)) { r->moved++; changed++; }
                    continue;
                }
                if (sa.st_size == sb.st_size && sl_cardmove_same(a, b, sa.st_size))
                {
                    if (!unlink(a)) { r->dropped++; changed++; }
                    continue;
                }
                const struct sl_keyfile *key = sl_keyfile(sub);
                if (key && sl_keyfile_sound(key, newer ? a : b)) ;   /* a sign-in that works: no second one kept */
                else if (!sl_cardmove_cache(sub))
                {
                    /* a save: the copy that gives way is kept beside the other; with nowhere to put
                     * it, both stay where they are */
                    if (!sl_cardmove_aside(newer ? b : a, b)) continue;
                    if (newer ? !rename(a, b) && ++r->replaced : ++r->dropped) changed++;
                    continue;
                }
                if (newer ? !rename(a, b) && ++r->replaced : (!unlink(a) || lstat(a, &sa)) && ++r->dropped)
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
    sl_cardmove_merge(from, to, "", r);
    if (rmdir(from)) sl_cardmove_left(from, r);
    return true;
}

#endif
