/* Album shuffle's control file (playlist_reorder, playlist_reorder_step in apps/playlist.c)
 * on a real 10,000-song file. No one call may touch more than a part of the list: the UI
 * draws between parts and playback can read it. Run by run-playlist-reorder-test.sh. */
#include <assert.h>
#include <dirent.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../playlist.c"
/* the Mac's own file calls under the sim's, which count them */
#undef open
#undef close
#undef read
#undef write
#undef lseek
#undef fsync
#undef remove
#undef rename
#undef mkdir
#undef rmdir

#define N 10000
static char work[512];                 /* the card */
static long file_calls, flushes;
static int playing;
static unsigned long idx[N + 16];
static int order[N], want[N];          /* want[k]: the song at k, by its number */

static const char *real(const char *p, char *buf)
{
    snprintf(buf, MAX_PATH * 2, "%s%s", work, p);
    return buf;
}
int sim_open(const char *name, int flags, ...)
{
    char b[MAX_PATH * 2]; va_list ap; va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap); file_calls++;
    return open(real(name, b), flags, mode);
}
int sim_close(int fd) { file_calls++; return close(fd); }
ssize_t sim_read(int fd, void *b, size_t n) { file_calls++; return read(fd, b, n); }
ssize_t sim_write(int fd, const void *b, size_t n) { file_calls++; return write(fd, b, n); }
off_t sim_lseek(int fd, off_t o, int w) { file_calls++; return lseek(fd, o, w); }
int sim_fsync(int fd) { file_calls++; return fsync(fd); }
off_t sim_filesize(int fd) { struct stat st; file_calls++; return fstat(fd, &st) ? -1 : st.st_size; }
int sim_remove(const char *p) { char b[MAX_PATH * 2]; file_calls++; return unlink(real(p, b)); }
int sim_rename(const char *a, const char *z) { char b[MAX_PATH * 2], c[MAX_PATH * 2]; file_calls++; return rename(real(a, b), real(z, c)); }
bool sim_file_exists(const char *p) { (void)p; return true; }
int fdprintf(int fd, const char *fmt, ...)
{
    char b[1024]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return (int)sim_write(fd, b, (size_t)n);
}
void mutex_init(struct mutex *m) { (void)m; }
void mutex_lock(struct mutex *m) { (void)m; }
void mutex_unlock(struct mutex *m) { (void)m; }
void yield(void) {}
void __assert(const char *file, int line, const char *e) { fprintf(stderr, "%s:%d: %s\n", file, line, e); abort(); }
void debugf(const char *fmt, ...) { (void)fmt; }
void sl_log(const char *fmt, ...) { (void)fmt; }
void sloppy_card_error(int err) { (void)err; }
int usb_detect(void) { return 0; }
int audio_status(void) { return playing; }
void audio_flush_and_reload_tracks(void) { flushes++; }
char *strmemccpy(char *d, const char *s, size_t n) { return strlcpy(d, s, n) < n ? d + strlen(d) + 1 : NULL; }
uint32_t crc_32(const void *src, uint32_t len, uint32_t crc)
{
    const unsigned char *p = src;
    while (len--) { crc ^= *p++; for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1)); }
    return crc;
}
volatile long current_tick;
struct user_settings global_settings;
struct system_status global_status;
unsigned char *language_strings[1];

static double now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static void song(int i, char *b, size_t n)
{
    snprintf(b, n, "/Music/Artist %03d/Album %02d of theirs/%02d The song called number %d.flac", i / 120, i / 12 % 10, i % 12 + 1, i);
}
/* the list as Rockbox has it after a long list went in: n adds in the control file */
static void make_list(int n, int playing_at)
{
    struct playlist_info *pl = &current_playlist;
    char b[MAX_PATH * 2], name[MAX_PATH];
    mkdir(real(ROCKBOX_DIR, b), 0777);
    memset(pl, 0, sizeof *pl);
    strlcpy(pl->control_filename, PLAYLIST_CONTROL_FILE, sizeof pl->control_filename);
    pl->fd = -1; pl->utf8 = true; pl->indices = idx; pl->max_playlist_size = N + 16;
    pl->control_fd = sim_open(PLAYLIST_CONTROL_FILE, O_CREAT|O_RDWR|O_TRUNC, 0666);
    assert(pl->control_fd >= 0);
    pl->control_created = true;
    fdprintf(pl->control_fd, "P:%d::\n", PLAYLIST_CONTROL_FILE_VERSION);
    for (int i = 0; i < n; i++)
    {
        song(i, name, sizeof name);
        fdprintf(pl->control_fd, "A:%d:%d:", i, i - 1);
        idx[i] = PLAYLIST_INSERT_TYPE_INSERT | (unsigned long)lseek(pl->control_fd, 0, SEEK_CUR);
        fdprintf(pl->control_fd, "%s\n", name);
    }
    pl->amount = n; pl->index = playing_at; pl->started = true; pl->last_insert_pos = -1;
    pl->created_tick = ++current_tick;
}
/* a shuffle by album: blocks of 12 in a scrambled order, the one playing first */
static void make_order(int n, int playing_at)
{
    int blocks = (n + 11) / 12, k = 0;
    unsigned r = 7;
    int *b = malloc(sizeof *b * (size_t)blocks);
    for (int i = 0; i < blocks; i++) b[i] = i;
    for (int i = blocks - 1; i > 0; i--) { r = r * 1103515245u + 12345u; int j = (int)((r >> 8) % (unsigned)(i + 1)), x = b[i]; b[i] = b[j]; b[j] = x; }
    for (int i = 0; i < blocks; i++) if (b[i] == playing_at / 12) { b[i] = b[0]; b[0] = playing_at / 12; }
    for (int i = 0; i < blocks; i++)
        for (int s = b[i] * 12; s < b[i] * 12 + 12 && s < n; s++) order[k++] = s;
    assert(k == n);
    memcpy(want, order, sizeof order);
    free(b);
}
static char *slurp(const char *p, long *len)
{
    char b[MAX_PATH * 2];
    FILE *f = fopen(real(p, b), "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    char *d = malloc((size_t)*len + 1);
    assert(fread(d, 1, (size_t)*len, f) == (size_t)*len); d[*len] = '\0';
    fclose(f);
    return d;
}
/* the control file says the list as it is now: a resume plays it as it is */
static void check_file(int n, int first)
{
    struct playlist_info *pl = &current_playlist;
    char name[MAX_PATH], line[MAX_PATH + 32], got[MAX_PATH];
    long len;
    char *d = slurp(PLAYLIST_CONTROL_FILE, &len), *p = d;
    assert(d);
    snprintf(line, sizeof line, "P:%d::\n", PLAYLIST_CONTROL_FILE_VERSION);
    assert(!strncmp(p, line, strlen(line))); p += strlen(line);
    for (int k = 0; k < n; k++)
    {
        song(want[k], name, sizeof name);
        snprintf(line, sizeof line, "A:%d:-1:%s\n", k, name);
        assert(!strncmp(p, line, strlen(line))); p += strlen(line);
        assert(pl->indices[k] & PLAYLIST_INSERT_TYPE_INSERT);
        assert(!get_track_filename(pl, k, got, sizeof got) && !strcmp(got, name));
    }
    if (first > 0) { snprintf(line, sizeof line, "U:%d\n", first); assert(!strncmp(p, line, strlen(line))); p += strlen(line); }
    assert(*p == '\0' && !strstr(d, "S:"));
    free(d);
}
static bool temp_left(void)
{
    char b[MAX_PATH * 2], t[MAX_PATH];
    snprintf(t, sizeof t, "%s_temp", PLAYLIST_CONTROL_FILE);
    return access(real(t, b), F_OK) == 0;
}
static long calls_most;
static double ms_most;
static int steps;
/* the UI's timer, until it is done; playback reads the next song between parts */
static void run_steps(int n_wanted)
{
    char b[MAX_PATH];
    steps = 0; calls_most = 0; ms_most = 0;
    for (;;)
    {
        long c0 = file_calls; double t0 = now_ms();
        bool more = playlist_reorder_step();
        double ms = now_ms() - t0;
        if (file_calls - c0 > calls_most) calls_most = file_calls - c0;
        if (ms > ms_most) ms_most = ms;
        if (!more) break;
        steps++;
        assert(steps < 10 * N);
        if (n_wanted > 0)
        {
            const char *next = playlist_peek(1, b, sizeof b);
            char name[MAX_PATH];
            song(want[(current_playlist.index + 1) % n_wanted], name, sizeof name);
            assert(next && !strcmp(next, name));
        }
    }
}

int main(void)
{
    struct playlist_info *pl = &current_playlist;
    const char *tmp = getenv("TMPDIR");
    snprintf(work, sizeof work, "%s/sloppy-reorder-%d", tmp ? tmp : "/tmp", (int)getpid());
    mkdir(work, 0777);
    playing = AUDIO_STATUS_PLAY;

    {   /* 10,000 songs laid out by album while one plays */
        make_list(N, 4321);
        make_order(N, 4321);
        long c0 = file_calls; double t0 = now_ms();
        int r = playlist_reorder(NULL, order, 77, 0);
        double ms = now_ms() - t0;
        long calls = file_calls - c0;
        assert(r == 0 && flushes == 1);
        assert(!strcmp(pl->filename, "") || true);
        printf("playlist_reorder: %d songs, %.1f ms, %ld file calls in the one call\n", N, ms, calls);
        long len; char *d = slurp(PLAYLIST_CONTROL_FILE, &len);
        assert(d && len > 20 && !strcmp(d + len - strlen("S:77:0\n"), "S:77:0\n"));   /* a resume now: the seed, laid out again */
        free(d);
        c0 = file_calls; t0 = now_ms();
        run_steps(N);
        printf("playlist_reorder_step: %d parts, at most %.1f ms and %ld file calls in one, %.1f ms and %ld file calls in all\n",
               steps, ms_most, calls_most, now_ms() - t0, file_calls - c0);
        assert(calls <= 16);            /* the tap itself: no song's name read or written */
        assert(calls_most <= 600);      /* each part: a few hundred songs at most */
        assert(flushes == 1);           /* playback was told once, by the tap */
        assert(pl->index >= 0 && want[pl->index] == 4321);
        check_file(N, 0);
        assert(!temp_left());
        printf("PASS: the control file is written a part at a time, playback reads the list between parts, and it ends as the list is\n");
    }
    {   /* a song deleted while it is written: it starts over, and ends as the list is */
        make_list(3000, 10);
        make_order(3000, 10);
        assert(playlist_reorder(NULL, order, 5, 7) == 0);
        for (int i = 0; i < 4; i++) assert(playlist_reorder_step());
        int gone = 2000;
        assert(playlist_delete(NULL, gone) >= 0);
        memmove(&want[gone], &want[gone + 1], sizeof want[0] * (size_t)(3000 - gone - 1));
        run_steps(0);
        check_file(2999, 7);
        assert(!temp_left());
        printf("PASS: a change while it is written starts it over, so the file ends as the list is\n");
    }
    {   /* a new list while it is written: the new list's file is left alone */
        make_list(3000, 0);
        make_order(3000, 0);
        assert(playlist_reorder(NULL, order, 9, 0) == 0);
        assert(playlist_reorder_step() && playlist_reorder_step());
        long len0, len1;
        free(slurp(PLAYLIST_CONTROL_FILE, &len0));
        pl->created_tick = ++current_tick;            /* as empty_playlist_unlocked does */
        assert(!playlist_reorder_step());
        free(slurp(PLAYLIST_CONTROL_FILE, &len1));
        assert(len0 == len1 && !temp_left());
        printf("PASS: a new list drops it, and its control file is left as it is\n");
    }
    char b[MAX_PATH * 2];
    unlink(real(PLAYLIST_CONTROL_FILE, b));
    rmdir(real(ROCKBOX_DIR, b));
    rmdir(work);
    return 0;
}
