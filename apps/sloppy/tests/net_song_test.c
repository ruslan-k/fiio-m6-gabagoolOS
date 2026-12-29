/* A song's download (sl_net_dl_start_song) against a server that sends slowly,
 * stops, hangs up, ignores Range, tells no length, changes the song or sends
 * something else; a card that gets full; stopping. run-net-song-test.sh. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/statvfs.h>
#include <unistd.h>
static long long card_left = 1LL << 40;   /* the pretend card's room */
static ssize_t t_pwrite(int fd, const void *b, size_t n, off_t at)
{
    if (card_left <= 0) { errno = ENOSPC; return -1; }
    if ((long long)n > card_left) n = (size_t)card_left;
    card_left -= (long long)n;
    return pwrite(fd, b, n, at);
}
static bool say_room;
static int t_fstatvfs(int fd, struct statvfs *v)
{
    int r = fstatvfs(fd, v);
    v->f_frsize = 512;
    v->f_blocks = 1000;
    v->f_bavail = say_room ? (fsblkcnt_t)(card_left / 512) : 1u << 30;
    return r;
}
#define pwrite t_pwrite
#define fstatvfs t_fstatvfs
#define DLC_TRY_MS 8000u
#define DLC_STALL_MS 2000
#define DLC_SPARE 1000000LL
#define DLC_LOOK 32768
#undef assert
#include "../sloppy_net.c"

static char *data, dir[300];
static size_t size;
static int port, late;
void sl_log(const char *fmt, ...)
{
    va_list a;
    if (!getenv("LOUD")) return;
    va_start(a, fmt); vprintf(fmt, a); va_end(a); puts("");
}
static bool same(const char *path, size_t want, unsigned char mask)
{
    FILE *f = fopen(path, "rb");
    char *b = malloc(size + 100);
    size_t n = f ? fread(b, 1, size + 100, f) : 0;
    if (f) fclose(f);
    bool ok = n == want;
    for (size_t i = 0; ok && i < n && i < size; i++) ok = (unsigned char)b[i] == ((unsigned char)data[i] ^ mask);
    if (!ok) printf("  %s: %zu bytes, %zu wanted\n", path, n, want);
    free(b);
    return ok;
}
struct run { const char *kind; int want; size_t part, bytes, least; unsigned char mask; bool reader, full, no_room, late, spoilt; long long left; };
static struct sl_net_dl dl;
static int id;
static char part[400], song[400];
static void start(const struct run *r, int k)
{
    char url[200];
    snprintf(song, sizeof song, "/x/%s-%d.flac", r->kind, k);
    snprintf(part, sizeof part, "%s/%s-%d.part", dir, r->kind, k);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/%s?%d", r->late ? late : port, r->kind, k);
    unlink(part);
    if (r->part)
    {
        FILE *f = fopen(part, "wb");
        fwrite(data, 1, r->spoilt ? r->part - 2000 : r->part, f);
        for (int i = 0; r->spoilt && i < 2000; i++) fputc(0, f);   /* what a power cut leaves */
        fclose(f);
    }
    id = sl_stream_begin(song, part, part, -1, (long long)size, 0, NULL);
    assert(id);
    struct sl_net_song w = { .id = id, .least = (long long)r->least };
    assert(sl_net_dl_start_song(&dl, url, "UA", part, &w));
}
int main(int argc, char **argv)
{
    static const struct run runs[] = {
        { "slow", 200 }, { "slow", 200, .part = 77777 }, { "slow", 200, .part = 77777, .spoilt = true }, { "drop", 200 }, { "drop", 200, .reader = true },
        { "stall", 200, .reader = true }, { "norange", 200, .reader = true }, { "norange", 200, .part = 50000, .reader = true },
        { "changed", 200, .mask = 0x55 }, { "changed", -1, .bytes = 100000, .reader = true },
        { "longer", -1, .bytes = 100000, .reader = true },
        { "nolen", 200, .least = 300000 }, { "nolen", 200, .part = 60000 }, { "nolencut", 200, .least = 300000, .reader = true },
        { "short", 200, .bytes = 100000, .least = 300000 }, { "chunked", 200 }, { "chunkcut", 200, .reader = true },
        { "redirect", 200, .reader = true }, { "bad206", 200, .reader = true }, { "busy", 200 }, { "json", 404, .bytes = SIZE_MAX },
        { "gone", 404, .bytes = SIZE_MAX }, { "fast", 200, .late = true },
        { "fast", -1, .bytes = 131072, .full = true }, { "fast", -1, .bytes = SIZE_MAX, .full = true, .no_room = true },
        { "nolen", -1, .full = true, .no_room = true, .left = DLC_SPARE + 150000 },
    };
    int n = sizeof runs / sizeof *runs, only = argc > 4 ? atoi(argv[4]) : -1;
    assert(argc > 3);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    data = malloc(1 << 20);
    size = fread(data, 1, 1 << 20, f);
    fclose(f);
    snprintf(dir, sizeof dir, "%s", argv[3]);
    for (int i = 0; i < 100 && !(f = fopen(argv[2], "r")); i++) usleep(50000);
    assert(f && fscanf(f, "%d %d", &port, &late) == 2);
    fclose(f);
    sl_net_follow_real = true;
    int bad = 0;
    if (only >= 0)
    {
        const struct run *r = &runs[only];
        card_left = r->left ? r->left : r->full ? 131072 : 1LL << 40;
        say_room = r->no_room;
        uint32_t t0 = net_ms();
        start(r, only);
        if (r->reader) { char at[400]; assert(sl_stream_of(song) == id && sl_stream_where(song, at, sizeof at)); }
        int st;
        bool on = false;
        while (!(st = sl_net_dl_poll(&dl)))
        {
            usleep(5000);
            if (r->reader) sl_stream_room(id, 0);          /* the player has it open: its bytes stay */
            if (r->late && !on && net_ms() - t0 > 1500) { on = true; dprintf(7, "late\n"); }
            assert(net_ms() - t0 < 40000);
        }
        bool ok = (r->want == -1 ? st == -1 : r->want == st) && dl.full == r->full;
        size_t want = r->bytes == SIZE_MAX ? 0 : r->bytes ? r->bytes : size;
        struct stat ps;
        if (r->left) ok = ok && !stat(part, &ps) && ps.st_size < 250000 && card_left > DLC_SPARE - 100000;
        else ok = same(part, want, r->mask) && ok;
        char why[100];
        sl_net_dl_why(&dl, why, sizeof why);
        printf("%s %-9s part %6zu%s: %d%s, %u ms%s%s\n", ok ? "ok " : "BAD", r->kind, r->part, r->reader ? ", playing" : "", st, dl.full ? " (full)" : "",
               (unsigned)(net_ms() - t0), st == 200 ? "" : " - ", st == 200 ? "" : why);
        bad += !ok;
    }
    else if (only == -2)
    {
        /* stopping: at once, whatever the server does, and nothing more is written */
        static const struct run s[] = { { "hang", 0 }, { "stall", 0 }, { "slow", 0 }, { "fast", 0, .late = true } };
        for (int i = 0; i < 4; i++)
        {
            start(&s[i], 50 + i);
            struct stat a = { 0 }, b;
            if (i == 1 || i == 2) for (int k = 0; k < 2000 && (stat(part, &a) || !a.st_size); k++) usleep(5000);
            else usleep(600000);
            uint32_t t0 = net_ms();
            sl_net_dl_stop(&dl);
            unsigned took = net_ms() - t0;
            assert(!stat(part, &a) && (i == 0 || i == 3 || a.st_size));
            usleep(200000);
            assert(!stat(part, &b));
            bool ok = took < 50 && a.st_size == b.st_size && sl_net_dl_poll(&dl) == -1;
            printf("%s stopped in %u ms (%s, %lld bytes)\n", ok ? "ok " : "BAD", took, s[i].kind, (long long)a.st_size);
            bad += !ok;
            sl_stream_end(id, false);
        }
        /* not to this player itself, by number, name or redirect */
        char url[200];
        for (int i = 0; i < 2; i++)
        {
            snprintf(url, sizeof url, "http://%s:%d/fast?self", i ? "localhost" : "127.0.0.1", port);
            snprintf(part, sizeof part, "%s/self.part", dir);
            id = sl_stream_begin("/x/self.flac", part, part, -1, 0, 0, NULL);
            struct sl_net_song w = { .id = id, .not_self = true };
            assert(sl_net_dl_start_song(&dl, url, "UA", part, &w));
            int st;
            uint32_t t0 = net_ms();
            while (!(st = sl_net_dl_poll(&dl))) usleep(2000);
            bool ok = st == -1 && net_ms() - t0 < 1000 && same(part, 0, 0);
            printf("%s this player's own address refused (%s)\n", ok ? "ok " : "BAD", dl.report);
            bad += !ok;
        }
        while (dlc_alive > 2) usleep(10000);       /* the ones left end by themselves (two hang on a silent server) */
    }
    else printf("%d\n", n);
    return bad != 0;
}
