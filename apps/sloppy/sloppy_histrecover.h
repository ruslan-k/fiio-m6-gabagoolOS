/* Listening history put back from /.scrobbler.log, Last.fm, ListenBrainz or the histories the card move
 * set aside (plays.dat.older1 and on), for an owner whose plays.dat
 * was replaced (1.6.3, after going back to an older version and updating again). The log lies at the top of the card, outside
 * our folder, so it outlives that; it is only there when "Keep .scrobbler.log" was on. GPLv2+.
 *
 * Only on the owner's say: run by itself it would bring back a history erased on purpose.
 * The C library's own calls and absolute paths: include it before Rockbox's file.h and dir.h.
 *
 * A line has the tags, the song's length and when it began, not how long it was heard: a play put back
 * counts as the whole song. A play already in the history is left alone, so a second run adds nothing.
 *
 * 1.6.4 on a full card could not join two histories and set the older one aside. Its records are the real
 * thing: each keeps its time and how long it was heard, needs no song in the library, and counts before a
 * line of the log about the same play. After a join that worked a copy lies there too, all of it in the
 * history already.
 *
 * The history as it was before anything was put back is kept beside it as plays.dat.before: the way back,
 * and how a second look knows where the history began. What the adds brought is listed in plays.dat.added,
 * so that sl_hr_undo can take out those and no others. */
#ifndef SLOPPY_HISTRECOVER_H
#define SLOPPY_HISTRECOVER_H
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sloppy_history_state.h"
#include "sloppy_recall_state.h"

#define SL_HR_NEAR 30u                 /* seconds: the same song this close is the same play */
#define SL_HIST_FIRST 1788220800u      /* 2026-09-01: no GabagoolOS kept a history before it */

struct sl_hr_result {
    int lines;                         /* listens in the log */
    int added, already;
    int unknown;                       /* not in the library now, so no path to count them for */
    int refused;                       /* skipped songs, no usable time, torn lines */
    int older;                         /* histories set aside that could be read */
    bool no_log, not_utc, failed;      /* failed: nothing was changed */
};

static int sl_hr_song_cmp(const void *a, const void *b)
{
    const struct sl_hr_song *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return (x->hash > y->hash) - (x->hash < y->hash);
}
static int sl_hr_play_cmp(const void *a, const void *b)
{
    const struct sl_play *x = a, *y = b;
    if (x->when != y->when) return x->when < y->when ? -1 : 1;
    if (x->path_hash != y->path_hash) return x->path_hash < y->path_hash ? -1 : 1;
    return (x->ms > y->ms) - (x->ms < y->ms);
}

/* The song a line names: the one on its album when several share artist and title, else the first. */
static inline const struct sl_hr_song *sl_hr_find(const struct sl_hr_song *s, int n, uint64_t key, uint32_t album)
{
    int lo = 0, hi = n;
    while (lo < hi) { int m = lo + (hi - lo) / 2; if (s[m].key < key) lo = m + 1; else hi = m; }
    if (lo == n || s[lo].key != key) return NULL;
    for (int i = lo; i < n && s[i].key == key; i++) if (s[i].album == album) return &s[i];
    return &s[lo];
}

static inline bool sl_hr_number(const char *s, uint32_t *out)
{
    char *end;
    if (*s < '0' || *s > '9') return false;
    unsigned long long v = strtoull(s, &end, 10);
    if (*end || v > 0xffffffffull) return false;
    *out = (uint32_t)v;
    return true;
}

/* In a list sorted by time: a play that began that second, or the same song within SL_HR_NEAR. */
static inline bool sl_hr_has(const struct sl_play *p, int n, const struct sl_play *q)
{
    uint32_t from = q->when - SL_HR_NEAR;
    int lo = 0, hi = n;
    while (lo < hi) { int m = lo + (hi - lo) / 2; if (p[m].when < from) lo = m + 1; else hi = m; }
    for (; lo < n && p[lo].when <= q->when + SL_HR_NEAR; lo++)
        if (p[lo].when == q->when || p[lo].path_hash == q->path_hash) return true;
    return false;
}

/* The same for a record of a history. An unset clock begins again at every start, so two of its times
 * close together say nothing: only the very same record is there already. */
static inline bool sl_hr_there(const struct sl_play *p, int n, const struct sl_play *q)
{
    if (q->when >= SL_HIST_VALID_CLOCK) return sl_hr_has(p, n, q);
    return n && bsearch(q, p, (size_t)n, sizeof *p, sl_hr_play_cmp);
}

/* The history as it is. False: there is one that can't be read, so nothing may be written over it
 * (n is -1 when that was for want of memory). */
static bool sl_hr_read(const char *path, struct sl_play **out, int *n)
{
    *out = NULL;
    *n = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return access(path, F_OK) != 0;
    uint32_t magic = 0;
    long size = !fseek(f, 0, SEEK_END) ? ftell(f) : -1;
    if (!size) { fclose(f); return true; }             /* the power went as it was made: nothing in it */
    bool ok = size >= 4 && size < 64l * 1024 * 1024 && !fseek(f, 0, SEEK_SET) &&
              fread(&magic, sizeof magic, 1, f) == 1 && magic == SL_HIST_MAGIC;
    int want = ok ? (int)((size - 4) / (long)sizeof(struct sl_play)) : 0;
    if (want)
    {
        ok = (*out = malloc((size_t)want * sizeof **out)) != NULL;
        if (!ok) *n = -1;
        ok = ok && fread(*out, sizeof **out, (size_t)want, f) == (size_t)want;
        if (ok) *n = want;
        else { free(*out); *out = NULL; }
    }
    fclose(f);
    return ok;
}

/* The oldest play since GabagoolOS kept a history, when without one. */
static uint32_t sl_hr_oldest(const struct sl_play *p, int n, uint32_t when)
{
    for (int i = 0; i < n; i++) if (p[i].when >= SL_HIST_FIRST && p[i].when < when) when = p[i].when;
    return when;
}
/* Where the history began before anything was put back, from the copy kept then: what was put back is
 * older, and would hide the gaps between. sorted: the history now. False: no copy, or one of another
 * history (its last play is not in this one, which was erased and begun again). */
static bool sl_hr_before(const char *hist, const struct sl_play *sorted, int n_sorted, uint32_t *first)
{
    char path[520];
    struct sl_play *p;
    int n;
    if (snprintf(path, sizeof path, "%s.before", hist) >= (int)sizeof path || !sl_hr_read(path, &p, &n)) return false;
    bool same = false;
    for (int i = 0; n && i < n_sorted && !same; i++) same = !memcmp(&sorted[i], &p[n - 1], sizeof *p);
    *first = sl_hr_oldest(p, n, UINT32_MAX);
    free(p);
    return same;
}

/* A look: the history and the songs held while plays are offered to it, from the log or from a service
 * the owner scrobbled to. sl_hr_begin, sl_hr_older before the log, sl_hr_play for each, sl_hr_found: counted, nothing written. Then
 * sl_hr_write, only when the owner says so, and sl_hr_end either way. */
struct sl_hr_look {
    struct sl_hr_song *songs;          /* the caller's, sorted by sl_hr_begin */
    int n_songs;
    struct sl_play *sorted, *add;
    int n_old, n_add, cap;
    int n_rec;                         /* the first of add: records of the histories set aside */
    uint32_t now, first;               /* first: the oldest play there was at or after SL_HIST_FIRST before any were put back; now without one */
    bool (*go)(void *);                /* asked every few hundred lines: false stops the look */
    void *go_ctx;
    struct sl_hr_result r;
};

static bool sl_hr_begin(struct sl_hr_look *l, const char *hist, struct sl_hr_song *songs, int n_songs, uint32_t now)
{
    memset(l, 0, sizeof *l);
    l->songs = songs;
    l->n_songs = n_songs;
    l->now = l->first = now;
    if (!sl_hr_read(hist, &l->sorted, &l->n_old)) { l->r.failed = true; return false; }
    if (l->n_old) qsort(l->sorted, (size_t)l->n_old, sizeof *l->sorted, sl_hr_play_cmp);
    uint32_t before;
    l->first = sl_hr_before(hist, l->sorted, l->n_old, &before) && before < now ? before : sl_hr_oldest(l->sorted, l->n_old, now);
    if (n_songs) qsort(songs, (size_t)n_songs, sizeof *songs, sl_hr_song_cmp);
    return true;
}

static void sl_hr_put(struct sl_hr_look *l, const struct sl_play *p)
{
    if (l->n_add == l->cap)
    {
        struct sl_play *more = realloc(l->add, (size_t)(l->cap ? l->cap * 2 : 256) * sizeof *l->add);
        if (!more) { l->r.failed = true; return; }
        l->add = more;
        l->cap = l->cap ? l->cap * 2 : 256;
    }
    l->add[l->n_add++] = *p;
}

/* The histories set aside, <hist>.older1 to .older9: the plays the history has not. One that can't be
 * read as a history is passed over, and so is a record no play could have made. What they have is then
 * there for the log's lines as well. */
static void sl_hr_older(struct sl_hr_look *l, const char *hist)
{
    for (int i = 1; i < 10 && !l->r.failed; i++)
    {
        char path[520];
        struct sl_play *p;
        int n;
        if (snprintf(path, sizeof path, "%s.older%d", hist, i) >= (int)sizeof path) return;
        if (!sl_hr_read(path, &p, &n)) { if (n < 0) l->r.failed = true; continue; }
        if (n) l->r.older++;
        for (int k = 0; k < n && !l->r.failed; k++)
        {
            if (!(k & 1023) && l->go && !l->go(l->go_ctx)) l->r.failed = true;
            l->r.lines++;
            if (!p[k].ms || p[k].ms > 24u * 3600 * 1000 ||
                (l->now >= SL_HIST_VALID_CLOCK && p[k].when > l->now + 24 * 3600)) l->r.refused++;
            else if (sl_hr_there(l->sorted, l->n_old, &p[k])) l->r.already++;
            else sl_hr_put(l, &p[k]);
        }
        free(p);
    }
    if (!l->n_add || l->r.failed) return;
    /* the same record in two of them */
    qsort(l->add, (size_t)l->n_add, sizeof *l->add, sl_hr_play_cmp);
    for (int i = 0; i < l->n_add; i++)
    {
        const struct sl_play *q = &l->add[i], *was = l->n_rec ? &l->add[l->n_rec - 1] : NULL;
        if (was && was->when == q->when && was->path_hash == q->path_hash && (q->when >= SL_HIST_VALID_CLOCK || was->ms == q->ms)) l->r.already++;
        else l->add[l->n_rec++] = *q;
    }
    l->n_add = l->n_rec;
    struct sl_play *both = realloc(l->sorted, (size_t)(l->n_old + l->n_rec) * sizeof *both);
    if (!both) { l->r.failed = true; return; }
    memcpy(both + l->n_old, l->add, (size_t)l->n_rec * sizeof *both);
    l->sorted = both;
    l->n_old += l->n_rec;
    qsort(both, (size_t)l->n_old, sizeof *both, sl_hr_play_cmp);
}

/* One listen. ms 0: its length isn't known, so the library's is taken. */
static void sl_hr_play(struct sl_hr_look *l, const char *artist, const char *title, const char *album, uint32_t when, uint32_t ms)
{
    if (when < SL_HIST_VALID_CLOCK || when > l->now) { l->r.refused++; return; }
    const struct sl_hr_song *s = sl_hr_find(l->songs, l->n_songs, sl_hr_key(artist, title), sl_hr_album(album));
    if (!s) { l->r.unknown++; return; }
    struct sl_play p = { when, s->hash, ms ? ms : s->ms };
    if (sl_hr_has(l->sorted, l->n_old, &p)) l->r.already++;
    else sl_hr_put(l, &p);
}

static void sl_hr_log(struct sl_hr_look *l, const char *log)
{
    FILE *f = fopen(log, "rb");
    if (!f) { l->r.no_log = !l->r.older; return; }
    bool utc = false, whole = true;
    int read = 0;
    char line[1024];
    while (!l->r.failed && fgets(line, sizeof line, f))
    {
        if (!(++read & 255) && l->go && !l->go(l->go_ctx)) { l->r.failed = true; break; }
        size_t len = strlen(line);
        bool start = whole;
        whole = len && line[len - 1] == '\n';
        if (!start) continue;                          /* the rest of a line too long to be one of ours */
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (!len) continue;
        if (line[0] == '#')
        {
            if (!strncmp(line, "#TZ/", 4)) utc = !strcmp(line + 4, "UTC");
            continue;
        }
        l->r.lines++;
        if (!utc) { l->r.not_utc = true; l->r.refused++; continue; }   /* another player's local times */
        /* artist, album, title, number, length, L or S, time, MusicBrainz id */
        char *part[8];
        int k = 0;
        part[k++] = line;
        for (char *p = line; *p && k < 8; p++) if (*p == '\t') { *p = '\0'; part[k++] = p + 1; }
        uint32_t secs, when;
        if (!whole || k < 7 || strcmp(part[5], "L") || !sl_hr_number(part[4], &secs) || !sl_hr_number(part[6], &when) ||
            !secs || secs > 24 * 3600 || when < SL_HIST_FIRST) { l->r.refused++; continue; }   /* or another player's, from before there was this one */
        sl_hr_play(l, part[0], part[2], part[1], when, secs * 1000);
    }
    if (ferror(f)) l->r.failed = true;
    fclose(f);
}

/* The listens' own doubles go. The plays that would be added, 0 after a failure. */
static int sl_hr_found(struct sl_hr_look *l)
{
    struct sl_play *p = l->add + l->n_rec;             /* the records' own are gone, and none of these is one of them */
    int n = l->n_add - l->n_rec, kept = 0;
    if (n) qsort(p, (size_t)n, sizeof *p, sl_hr_play_cmp);
    for (int i = 0; i < n; i++)
        if (sl_hr_has(p, kept, &p[i])) l->r.already++;
        else p[kept++] = p[i];
    l->n_add = l->r.failed ? 0 : l->n_rec + kept;
    if (l->n_add) qsort(l->add, (size_t)l->n_add, sizeof *l->add, sl_hr_play_cmp);
    return l->n_add;
}

/* A history written beside hist and renamed to name, on the card first. */
static bool sl_hr_keep(const char *tmp, const char *name, const struct sl_play *p, int n)
{
    uint32_t magic = SL_HIST_MAGIC;
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(&magic, sizeof magic, 1, f) == 1 && fwrite(p, sizeof *p, (size_t)n, f) == (size_t)n && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    if (!ok || rename(tmp, name)) { unlink(tmp); return false; }
    return true;
}

/* p itself is in a list sorted by sl_hr_play_cmp */
static bool sl_hr_in(const struct sl_play *s, int n, const struct sl_play *p) { return n && bsearch(p, s, (size_t)n, sizeof *s, sl_hr_play_cmp); }

/* out, written to tmp from the n_old plays there were, takes hist's place. lock is held only for this end:
 * a play logged meanwhile (it goes at the end of the file) is carried over. */
static bool sl_hr_commit(FILE *out, bool ok, const char *tmp, const char *hist, int n_old, void (*lock)(bool))
{
    struct sl_play *now;
    int n_now = 0;
    if (out && (fflush(out) || fsync(fileno(out)))) ok = false;
    if (lock) lock(true);
    ok = ok && out && sl_hr_read(hist, &now, &n_now);
    if (ok)
    {
        ok = n_now >= n_old;                           /* shorter: it was begun again, so not this one's to replace */
        if (ok && n_now > n_old)
            ok = fwrite(now + n_old, sizeof *now, (size_t)(n_now - n_old), out) == (size_t)(n_now - n_old) &&
                 !fflush(out) && !fsync(fileno(out));
        free(now);
    }
    if (out && fclose(out)) ok = false;
    if (out && (!ok || rename(tmp, hist))) { ok = false; unlink(tmp); }
    if (lock) lock(false);
    return ok;
}

/* The list of what the adds brought: <hist>.added.new while an add is under way (it may name plays that
 * did not get in, never lack one that did), <hist>.added after. */
static bool sl_hr_added(const char *hist, struct sl_play **p, int *n)
{
    char path[520];
    snprintf(path, sizeof path, "%s.added.new", hist);
    if (!access(path, F_OK) && sl_hr_read(path, p, n) && *n) return true;
    snprintf(path, sizeof path, "%s.added", hist);
    return sl_hr_read(path, p, n);
}
/* How many of those listed are in the history: a power cut can leave a list of plays that never got in,
 * or are out again. */
static int sl_hr_added_n(const char *hist)
{
    struct sl_play *in, *p;
    int n_in, n, found = 0;
    if (!sl_hr_added(hist, &in, &n_in) || !n_in) return 0;
    qsort(in, (size_t)n_in, sizeof *in, sl_hr_play_cmp);
    if (sl_hr_read(hist, &p, &n))
    {
        for (int i = 0; i < n; i++) found += sl_hr_in(in, n_in, &p[i]);
        free(p);
    }
    free(in);
    return found;
}

/* What was found goes into the history as it is now: songs played since the look are kept, and what
 * they or another look brought is not added again. Written beside itself, on the card first, then
 * renamed: a stop half way leaves it as it was. The first time, the history as it was is kept as
 * <hist>.before, and each time what is added is listed in <hist>.added first; without room for either
 * nothing is added. The plays added, or one of these: nothing was, and the history is as it was. */
enum { SL_HR_FAILED = -1, SL_HR_FULL = -2 };
static int sl_hr_write(struct sl_hr_look *l, const char *hist, void (*lock)(bool))
{
    struct sl_play *old, *sorted = NULL;
    int n_old, n_add = 0;
    if (!sl_hr_read(hist, &old, &n_old)) return SL_HR_FAILED;
    bool ok = !n_old || (sorted = malloc((size_t)n_old * sizeof *sorted)) != NULL;
    if (ok && n_old)
    {
        memcpy(sorted, old, (size_t)n_old * sizeof *sorted);
        qsort(sorted, (size_t)n_old, sizeof *sorted, sl_hr_play_cmp);
    }
    for (int i = 0; ok && i < l->n_add; i++) if (!sl_hr_there(sorted, n_old, &l->add[i])) l->add[n_add++] = l->add[i];
    uint32_t first;
    bool keep = ok && n_old && !sl_hr_before(hist, sorted, n_old, &first);
    free(sorted);
    if (!ok || !n_add) { free(old); return ok ? 0 : SL_HR_FAILED; }
    l->n_add = n_add;
    char tmp[520], before[520], added[520], fresh[520];
    int k = snprintf(tmp, sizeof tmp, "%s.recover", hist);
    snprintf(before, sizeof before, "%s.before", hist);
    snprintf(added, sizeof added, "%s.added", hist);
    snprintf(fresh, sizeof fresh, "%s.added.new", hist);
    /* the list so far, those still in the history, goes behind this look's own plays */
    struct sl_play *was = NULL, *more = NULL;
    int n_was = 0;
    /* one a power cut left under way may be of an add that got in: it is the list now, or this add's failing would lose it */
    if (!access(fresh, F_OK) && sl_hr_read(fresh, &was, &n_was) && n_was) rename(fresh, added);
    free(was);
    was = NULL;
    n_was = 0;
    errno = 0;
    bool room = k > 0 && k < (int)sizeof tmp && (!keep || sl_hr_keep(tmp, before, old, n_old));
    if (room && sl_hr_added(hist, &was, &n_was) && n_was)
    {
        qsort(was, (size_t)n_was, sizeof *was, sl_hr_play_cmp);
        room = (more = realloc(l->add, (size_t)(n_add + n_was) * sizeof *more)) != NULL;
        if (room)
        {
            l->add = more;
            l->cap = n_add + n_was;
            n_was = 0;
            for (int i = 0; i < n_old; i++) if (n_add + n_was < l->cap && sl_hr_in(was, l->cap - n_add, &old[i])) more[n_add + n_was++] = old[i];
        }
    }
    free(was);
    room = room && sl_hr_keep(tmp, fresh, l->add, n_add + n_was);
    FILE *out = room ? fopen(tmp, "wb") : NULL;
    uint32_t magic = SL_HIST_MAGIC;
    ok = out && fwrite(&magic, sizeof magic, 1, out) == 1;
    /* the history keeps its own order, a clock that was unset included */
    for (int i = 0, j = 0; ok && (i < n_old || j < n_add); )
        ok = fwrite(i == n_old || (j < n_add && l->add[j].when < old[i].when) ? &l->add[j++] : &old[i++], sizeof *old, 1, out) == 1;
    free(old);
    if (!sl_hr_commit(out, ok, tmp, hist, n_old, lock))
    {
        bool full = errno == ENOSPC;
        unlink(fresh);
        return full ? SL_HR_FULL : SL_HR_FAILED;
    }
    rename(fresh, added);
    return n_add;
}

/* What the adds brought goes out again, and nothing else: songs played since stay, and so does a play
 * that was there before. The plays taken out, SL_HR_FAILED: nothing changed. */
static int sl_hr_undo(const char *hist, void (*lock)(bool))
{
    char tmp[520], list[520];
    struct sl_play *old, *in;
    int n_old, n_in, gone = 0;
    if (snprintf(tmp, sizeof tmp, "%s.recover", hist) >= (int)sizeof tmp) return SL_HR_FAILED;
    if (!sl_hr_added(hist, &in, &n_in)) return SL_HR_FAILED;
    if (!sl_hr_read(hist, &old, &n_old)) { free(in); return SL_HR_FAILED; }
    if (n_in) qsort(in, (size_t)n_in, sizeof *in, sl_hr_play_cmp);
    int kept = 0;
    for (int i = 0; i < n_old; i++)
        if (sl_hr_in(in, n_in, &old[i])) gone++;
        else old[kept++] = old[i];
    free(in);
    if (gone)
    {
        uint32_t magic = SL_HIST_MAGIC;
        FILE *out = fopen(tmp, "wb");
        bool ok = out && fwrite(&magic, sizeof magic, 1, out) == 1 && (!kept || fwrite(old, sizeof *old, (size_t)kept, out) == (size_t)kept);
        if (!sl_hr_commit(out, ok, tmp, hist, n_old, lock)) gone = SL_HR_FAILED;
    }
    free(old);
    if (gone < 0) return gone;
    snprintf(list, sizeof list, "%s.added.new", hist);
    unlink(list);
    snprintf(list, sizeof list, "%s.added", hist);
    unlink(list);
    return gone;
}

static void sl_hr_end(struct sl_hr_look *l)
{
    free(l->sorted);
    free(l->add);
    l->sorted = l->add = NULL;
    l->n_old = l->n_add = l->n_rec = l->cap = 0;
}

#endif
