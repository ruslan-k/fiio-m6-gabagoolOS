/* Songs that play while they come down, with the real buffer code
 * (apps/buffering.c), tag readers and codecs, and the real table between the
 * download and the player (sloppy_stream.c). A thread writes the song's file
 * as a download does: slowly, in odd pieces, with stops, without its length.
 * What the codec puts out has to be, sample for sample, what the whole file
 * gives. Built on Rockbox's own warble tool by run-stream-play-test.sh. */
#define main warble_main
#include "warble.c"
#undef main
#include <pthread.h>
#include <sys/time.h>
#include "appevents.h"
#include "audio.h"
#include "thread.h"
#include "../sloppy_stream.h"

static const char *on = "";
#define check(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d (%s): %s\n", __LINE__, on, #c); exit(1); } } while (0)

/* ---- Rockbox's threads take turns: one lock, handed on in order ---- */
static pthread_mutex_t gm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gc = PTHREAD_COND_INITIALIZER;
static unsigned long g_next, g_now;
static void take(void)
{
    pthread_mutex_lock(&gm);
    unsigned long me = g_next++;
    while (me != g_now) pthread_cond_wait(&gc, &gm);
    pthread_mutex_unlock(&gm);
}
static void give(void) { pthread_mutex_lock(&gm); g_now++; pthread_cond_broadcast(&gc); pthread_mutex_unlock(&gm); }
void yield(void) { give(); take(); }
unsigned sleep(unsigned ticks) { give(); usleep(ticks ? ticks * (1000000 / HZ) : 1000); take(); return 0; }
unsigned long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ul + t.tv_nsec / 1000000; }

static struct queue_event evq[64];
static struct { bool sent, done; intptr_t v; } evs[64], *answering;
static int ev_r, ev_w;
void queue_init(struct event_queue *q, bool r) { (void)q; (void)r; }
void queue_enable_queue_send(struct event_queue *q, struct queue_sender_list *s, unsigned int id) { (void)q; (void)s; (void)id; }
bool queue_empty(const struct event_queue *q) { (void)q; return ev_r == ev_w; }
void queue_reply(struct event_queue *q, intptr_t v) { (void)q; if (answering) { answering->v = v; answering->done = true; answering = NULL; } }
static void ev_take(struct queue_event *ev)
{
    queue_reply(NULL, 0);
    *ev = evq[ev_r % 64];
    answering = evs[ev_r % 64].sent ? (void *)&evs[ev_r % 64] : NULL;
    ev_r++;
}
void queue_wait_w_tmo(struct event_queue *q, struct queue_event *ev, int t)
{
    unsigned long end = ms_now() + t * 1000ul / HZ;
    while (queue_empty(q)) {
        if (t >= 0 && ms_now() >= end) { queue_reply(q, 0); ev->id = SYS_TIMEOUT; return; }
        give(); usleep(500); take();
    }
    ev_take(ev);
}
void queue_wait(struct event_queue *q, struct queue_event *ev) { queue_wait_w_tmo(q, ev, -1); }
static int ev_put(long id, intptr_t data, bool sent)
{
    check(ev_w - ev_r < 60);
    int i = ev_w % 64;
    evq[i].id = id; evq[i].data = data; evs[i].sent = sent; evs[i].done = false;
    ev_w++;
    return i;
}
void queue_post(struct event_queue *q, long id, intptr_t data) { (void)q; ev_put(id, data, false); }
static unsigned long worst;              /* the longest the buffering thread kept anyone waiting */
intptr_t queue_send(struct event_queue *q, long id, intptr_t data)
{
    (void)q;
    unsigned long t = ms_now();
    int i = ev_put(id, data, true);
    while (!evs[i].done) { give(); usleep(200); take(); }
    if (ms_now() - t > worst) worst = ms_now() - t;
    return evs[i].v;
}
static void (*thread_fn)(void);
static void *thread_go(void *a) { (void)a; take(); thread_fn(); return NULL; }
unsigned int create_thread(void (*f)(void), void *st, size_t n, unsigned fl, const char *name IF_PRIO(, int prio) IF_COP(, unsigned int core))
{ (void)st; (void)n; (void)fl; (void)name; IF_PRIO((void)prio;) thread_fn = f; return 1; }
void thread_thaw(unsigned int id)
{
    static pthread_t t;
    (void)id;
    if (!t) pthread_create(&t, NULL, thread_go, NULL);
}
static int finished[64], nfinished, rebuffers;
void send_event(unsigned short id, void *data)
{
    if (id == BUFFER_EVENT_FINISHED) finished[nfinished++ % 64] = *(int *)data;
    if (id == BUFFER_EVENT_REBUFFER) rebuffers++;
}
static int paused;
int audio_status(void) { return AUDIO_STATUS_PLAY | (paused ? AUDIO_STATUS_PAUSE : 0); }

/* pictures are the cover tests' business */
int clip_jpeg_fd() { return -1; }
int clip_png_fd() { return -1; }
int clip_png_ogg_fd() { return -1; }
int read_bmp_fd() { return -1; }
int read_jpeg_fd() { return -1; }
int read_png_fd() { return -1; }
const size_t JPEG_DECODE_OVERHEAD = 0;

/* ---- the download ---- */
static struct plan {
    size_t total;
    bool no_length, low, slow_head;
    double stop_at, fail_at;             /* parts of the file */
    int stop_ms;                         /* -1: for good */
    int kbps;                            /* how fast */
    bool words;
} plan;
static unsigned char *song;
static char fin[600], part[600];
static int feed_id;
static volatile bool feed_quit, feed_stopped, opened;
static volatile size_t feed_had;
static void *feeder(void *a)
{
    (void)a;
    int fd = open(part, O_WRONLY);
    size_t at = 0;
    unsigned r = 7;
    bool stopped = false;
    unsigned long t0 = ms_now();
    while (at < plan.total && !feed_quit) {
        r = r * 1103515245u + 12345u;
        size_t n = 1 + (r >> 8) % 40000;
        if (n > plan.total - at) n = plan.total - at;
        check(write(fd, song + at, n) == (ssize_t)n);
        at += n;
        feed_had = at;
        sl_stream_have(feed_id, (long long)at);
        if (plan.fail_at && at > plan.fail_at * plan.total) {
            while (!opened && !feed_quit) usleep(1000);   /* lost while it plays, not before */
            close(fd); sl_stream_end(feed_id, false); return NULL; }
        if (plan.stop_at && !stopped && at > plan.stop_at * plan.total) {
            stopped = feed_stopped = true;
            for (unsigned long s0 = ms_now(); (plan.stop_ms < 0 || ms_now() - s0 < (unsigned long)plan.stop_ms) && !feed_quit;) usleep(1000);
            feed_stopped = false;
            t0 = ms_now() - (unsigned long)(at / (plan.kbps * 1024.0 / 1000));
        }
        unsigned long due = t0 + (unsigned long)(at / (plan.kbps * 1024.0 / 1000));
        while (ms_now() < due && !feed_quit) usleep(300);
    }
    close(fd);
    if (at < plan.total) { sl_stream_end(feed_id, false); return NULL; }
    if (plan.no_length) sl_stream_total(feed_id, (long long)at);
    sl_stream_end(feed_id, true);
    rename(part, fin);
    return NULL;
}

/* ---- the player: the calls apps/playback.c and apps/codec_thread.c make ---- */
static uint64_t sum;
static unsigned long outs;
static void put(const void *p, size_t n) { const unsigned char *b = p; while (n--) sum = (sum ^ *b++) * 1099511628211ull; }
static unsigned long pcm_at[4096];
static void my_insert(const void *ch1, const void *ch2, int count)
{
    int w = format.depth > 16 ? 4 : 2;
    if (format.stereo_mode == STEREO_INTERLEAVED) put(ch1, (size_t)count * w * 2);
    else { put(ch1, (size_t)count * w); if (format.stereo_mode == STEREO_NONINTERLEAVED) put(ch2, (size_t)count * w); }
    outs += count;
    num_output_samples = outs;
    perform_config();
    yield();
}
static size_t my_read(void *p, size_t n)
{
    ssize_t r = bufread(ci.audio_hid, n, p);
    if (r <= 0) return 0;
    if (bufadvance(ci.audio_hid, r) < 0) { bufseek(ci.audio_hid, buf_filesize(ci.audio_hid)); ci.curpos = ci.filesize; }
    else ci.curpos += r;
    return (size_t)r;
}
static void *my_request(size_t *real, size_t n)
{
    void *p;
    ssize_t r = bufgetdata(ci.audio_hid, n, &p);
    *real = r >= 0 ? MIN((size_t)r, n) : 0;
    return *real ? p : NULL;
}
static void my_advance(size_t n)
{
    if (bufadvance(ci.audio_hid, n) < 0) { bufseek(ci.audio_hid, buf_filesize(ci.audio_hid)); ci.curpos = ci.filesize; return; }
    ci.curpos += n;
    ci.id3->offset = ci.curpos;
}
static bool my_seek(size_t at) { if (bufseek(ci.audio_hid, at)) return false; ci.curpos = at; return true; }
static void my_strip(off_t n) { if (bufstripsize(ci.audio_hid, n) >= 0) ci.filesize = n; }

static void codec_go(struct mp3entry *id3)
{
    char str[MAX_PATH];
    snprintf(str, sizeof str, CODECDIR "/%s.codec", audio_formats[id3->codectype].codec_root_fn);
    void *so = dlopen(str, RTLD_NOW);
    if (!so) fprintf(stderr, "%s\n", dlerror());
    check(so);
    struct codec_header *h = dlsym(so, "__header");
    ci.id3 = id3;
    ci.dsp = dsp_get_config(CODEC_IDX_AUDIO);
    *h->api = &ci;
    sum = 14695981039346656037ull;
    outs = num_output_samples = 0;
    check(h->entry_point(CODEC_LOAD) == CODEC_OK);
    h->run_proc();
    h->entry_point(CODEC_UNLOAD);
    dlclose(so);
}

struct got { uint64_t sum; unsigned long outs, len, bitrate, size; char title[64]; size_t had_at_start; };

static struct got whole(const char *file, const char *conf)
{
    struct mp3entry id3;
    use_dsp = false;
    config = conf;
    codec_action = CODEC_ACTION_NULL;
    ci.pcmbuf_insert = my_insert;
    ci.read_filebuf = ci_read_filebuf;
    ci.request_buffer = ci_request_buffer;
    ci.advance_buffer = ci_advance_buffer;
    ci.seek_buffer = ci_seek_buffer;
    ci.strip_filesize = ci_strip_filesize;
    input_fd = open(file, O_RDONLY);
    check(input_fd >= 0 && get_metadata(&id3, input_fd, file));
    ci.filesize = filesize(input_fd);
    lseek(input_fd, id3.first_frame_offset, SEEK_SET);
    ci.curpos = id3.first_frame_offset;
    codec_go(&id3);
    close(input_fd);
    struct got g = { sum, outs, id3.length, id3.bitrate, id3.filesize, "", 0 };
    snprintf(g.title, sizeof g.title, "%s", id3.title ? id3.title : "");
    return g;
}

static bool was_finished(int hid) { for (int i = 0; i < 64; i++) if (finished[i] == hid) return true; return false; }
static int audio_hid;
static struct got player(const char *path, const char *conf)
{
    static struct mp3entry id3;
    unsigned long t = ms_now();
    int hid = bufopen(path, 0, TYPE_ID3, NULL);
    check(hid > 0);
    while (!was_finished(hid)) { sleep(1); check(ms_now() - t < 20000); }
    void *p;
    check(bufgetdata(hid, 0, &p) == sizeof id3);
    copy_mp3entry(&id3, p);
    struct got g = { 0, 0, id3.length, id3.bitrate, id3.filesize, "", feed_had };
    snprintf(g.title, sizeof g.title, "%s", id3.title ? id3.title : "");
    if (!id3.codectype) return g;
    audio_hid = ci.audio_hid = bufopen(path, id3.first_frame_offset,
                                       rbcodec_format_is_atomic(id3.codectype) ? TYPE_ATOMIC_AUDIO : TYPE_PACKET_AUDIO, NULL);
    check(ci.audio_hid > 0);
    opened = true;
    use_dsp = false;
    config = conf;
    codec_action = CODEC_ACTION_NULL;
    ci.pcmbuf_insert = my_insert;
    ci.read_filebuf = my_read;
    ci.request_buffer = my_request;
    ci.advance_buffer = my_advance;
    ci.seek_buffer = my_seek;
    ci.strip_filesize = my_strip;
    ci.yield = yield;
    ci.filesize = buf_filesize(ci.audio_hid);
    buf_set_base_handle(ci.audio_hid);
    ci.curpos = bufftell(ci.audio_hid);
    buf_pin_handle(ci.audio_hid, true);
    codec_go(&id3);
    buf_pin_handle(ci.audio_hid, false);
    buf_signal_handle(ci.audio_hid, false);
    check(bufclose(ci.audio_hid) && bufclose(hid));
    g.sum = sum;
    g.outs = outs;
    return g;
}

static pthread_t feed_t;
static void feed_start(struct plan p, const char *file, uint32_t ms)
{
    plan = p;
    int fd = open(file, O_RDONLY);
    plan.total = (size_t)filesize(fd);
    song = realloc(song, plan.total);
    check(read(fd, song, plan.total) == (ssize_t)plan.total);
    close(fd);
    if (!plan.kbps) plan.kbps = (int)(plan.total / 1024) + 1;     /* the whole song in a second */
    const char *dot = strrchr(file, '.');
    static int n;
    snprintf(fin, sizeof fin, "%s/song%d%s", getenv("STREAM_DIR"), ++n, dot);
    snprintf(part, sizeof part, "%s/song%d.part", getenv("STREAM_DIR"), n);
    close(open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666));
    struct sl_stream_words w = { "A name", "Somebody", "Songs" };
    feed_quit = feed_stopped = opened = false;
    feed_had = 0;
    feed_id = sl_stream_begin(fin, part, part, plan.no_length ? -1 : (long long)plan.total, plan.no_length ? (long long)plan.total * (plan.low ? 1 : 9) / 10 : 0,
                              ms, plan.words ? &w : NULL);
    check(feed_id > 0);
    pthread_create(&feed_t, NULL, feeder, NULL);
}
static void feed_end(void) { feed_quit = true; pthread_join(feed_t, NULL); unlink(fin); unlink(part); }
static struct got stream(struct plan p, const char *file, uint32_t ms, const char *conf)
{
    feed_start(p, file, ms);
    unsigned long t = ms_now();
    while (!sl_stream_ready(feed_id)) { sleep(1); check(ms_now() - t < 20000); }
    struct got g = player(fin, conf);
    return g;
}

/* the audio thread: a stop or a skip while the codec waits for the download */
static unsigned long stop_took;
static void *stopper(void *a)
{
    (void)a;
    while (!feed_stopped) usleep(1000);
    usleep(250000);                      /* it has played what was here, and waits */
    take();
    codec_action = CODEC_ACTION_HALT;
    stop_took = ms_now();
    buf_signal_handle(audio_hid, true);  /* halt_decoding_track (apps/playback.c) */
    give();
    return NULL;
}

static bool near(unsigned long a, unsigned long b, unsigned long off) { return a > b ? a - b <= off : b - a <= off; }

int main(int argc, char **argv)
{
    /* <KB of buffer> <song> "all", or "ends": what only one song need show */
    check(argc == 4);
    alarm(120);                          /* a hang is a failure */
    size_t memn = atoi(argv[1]) * 1024u;
    dsp_init();
    memset(&global_settings, 0, sizeof global_settings);
    char *mem = malloc(memn);
    memset(mem, 1, memn);                /* what the songs before left there: a handle has to clear all of its own */
    take();
    buffering_init();
    check(buffering_reset(mem, memn));
    char lost[96];
    if (!strcmp(argv[3], "all")) {
        const char *f = argv[2], *base = strrchr(f, '/') + 1;
        bool late = strstr(base, "late") != NULL;     /* its index or tags are at its end: it waits for the whole */
        unsigned long t0 = ms_now();
        on = base;
        struct got w = whole(f, NULL), g;
        check(w.outs > 0);

        /* the whole file through the buffer */
        snprintf(fin, sizeof fin, "%s", f);
        g = player(f, NULL);
        check(g.outs == w.outs && g.sum == w.sum);

        /* while it comes, its length known */
        g = stream((struct plan){ .total = 0 }, f, (uint32_t)w.len, NULL);
        if (g.outs != w.outs || g.sum != w.sum) fprintf(stderr, "%lu samples, the whole gives %lu\n", g.outs, w.outs);
        check(g.outs == w.outs && g.sum == w.sum);
        check(near(g.len, w.len, 2000) && near(g.bitrate, w.bitrate, w.bitrate / 20 + 2));
        check(late || !strcmp(g.title, w.title));
        size_t first = g.had_at_start;
        check(late ? first == plan.total : first < plan.total * 3 / 4);
        feed_end();
        check(!sl_stream_lost(lost, sizeof lost));

        /* its length not known, and how long it plays not either */
        g = stream((struct plan){ .no_length = true, .words = true }, f, 0, NULL);
        check(g.outs == w.outs && g.sum == w.sum);
        check(late || near(g.len, w.len, w.len / 3 + 2000));
        check(g.had_at_start == plan.total || g.title[0]);   /* the server's names, for one with no tags */
        feed_end();
        g = stream((struct plan){ .no_length = true }, f, (uint32_t)w.len, NULL);
        check(g.outs == w.outs && g.sum == w.sum && near(g.len, w.len, 2000));
        feed_end();
        /* and it is far longer than was reckoned, and all here before the player has room for it */
        g = stream((struct plan){ .no_length = true, .low = true, .kbps = 400000 }, f, 0, NULL);
        if (g.outs != w.outs) fprintf(stderr, "%lu samples, the whole gives %lu\n", g.outs, w.outs);
        check(g.outs == w.outs && g.sum == w.sum);
        feed_end();

        /* a skip of a minute ahead (or to 3/4), past what has arrived, then one back */
        char conf[128];
        unsigned long to = w.len * 3 / 4;
        snprintf(conf, sizeof conf, "wait=2000:seek=%lu:wait=30000:seek=%lu", to, w.len / 10);
        struct got ws = whole(f, conf);
        g = stream((struct plan){ .total = 0 }, f, (uint32_t)w.len, conf);
        check(g.outs == ws.outs && g.sum == ws.sum && ws.sum != w.sum);
        feed_end();

        if (!late) {
            /* the network goes for longer than what is buffered lasts, and comes back */
            g = stream((struct plan){ .stop_at = .6, .stop_ms = 1200 }, f, (uint32_t)w.len, NULL);
            check(g.outs == w.outs && g.sum == w.sum);
            feed_end();
            check(!sl_stream_lost(lost, sizeof lost));

            /* it is lost: what is here plays, then it ends, and it is said */
            g = stream((struct plan){ .fail_at = .6, .words = true }, f, (uint32_t)w.len, NULL);
            check(g.outs < w.outs && g.outs > 0);
            feed_end();
            check(sl_stream_lost(lost, sizeof lost) && !strcmp(lost, "A name") && !sl_stream_lost(NULL, 0));
            check(access(fin, F_OK) && !sl_stream_of(fin));

            /* a stop while it waits */
            pthread_t t;
            pthread_create(&t, NULL, stopper, NULL);
            g = stream((struct plan){ .stop_at = .6, .stop_ms = -1 }, f, (uint32_t)w.len, NULL);
            unsigned long took = ms_now() - stop_took;
            pthread_join(t, NULL);
            check(took < 300 && g.outs < w.outs);
            feed_end();
            sl_stream_lost(NULL, 0);
        }
        printf("ok %-22s %7.1f s, %8lu samples, started with %3lu%% here, %lu ms\n", base, w.len / 1000.0, w.outs,
                (unsigned long)(first * 100 / plan.total), ms_now() - t0);
        check(worst < 400);                  /* the buffer's longest answer to a stop or a skip */
        return 0;
    }

    /* the network never comes back: given up after a while, not while paused */
    on = "quiet";
    const char *f = argv[2];
    struct got w = whole(f, NULL), g;
    unsigned long t = ms_now();
    g = stream((struct plan){ .stop_at = .6, .stop_ms = -1 }, f, (uint32_t)w.len, NULL);
    check(g.outs < w.outs && ms_now() - t >= SL_STREAM_QUIET_MS && ms_now() - t < SL_STREAM_QUIET_MS + 6000);
    check(sl_stream_lost(NULL, 0));
    feed_end();

    /* another song behind the one that waits: its tags and its music are read all the same, and a close is answered */
    on = "next";
    feed_start((struct plan){ .stop_at = .6, .stop_ms = -1 }, f, (uint32_t)w.len);
    while (!sl_stream_ready(feed_id)) sleep(1);
    int a = bufopen(fin, 0, TYPE_PACKET_AUDIO, NULL), id = bufopen(f, 0, TYPE_ID3, NULL);
    check(a > 0);
    if (id > 0) {                        /* there is room for both */
        for (t = ms_now(); !was_finished(id);) { sleep(1); check(ms_now() - t < 5000); }
        int b = bufopen(f, 0, TYPE_PACKET_AUDIO, NULL);
        if (b > 0) for (t = ms_now(); buf_handle_remaining(b) && buf_used() < memn / 2;) { sleep(1); check(ms_now() - t < 5000); }
        check(bufclose(b) && bufclose(id));
    }
    check(buf_handle_remaining(a) > 0);
    check(bufclose(a));
    feed_end();
    /* one that goes before its tags are read: passed over, not waited for */
    id = bufopen("/nowhere/song.flac", 0, TYPE_ID3, NULL);
    for (t = ms_now(); !was_finished(id);) { sleep(1); check(ms_now() - t < 3000); }
    bufclose(id);
    check(worst < 400);
    printf("stream play test: ok (the buffer's longest answer took %lu ms)\n", worst);
    return 0;
}
