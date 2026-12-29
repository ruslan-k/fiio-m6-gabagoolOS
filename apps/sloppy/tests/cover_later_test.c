/* A cover made after its song sounds (buf_bitmap_reserve/_load), with the real
 * buffer code, decoder and scaler: byte for byte bufopen()'s picture, its room
 * stays put while decoding, and a failed one gives the room back. */
#include <setjmp.h>
#include <stdio.h>
#include "../../buffering.c"
#undef open
#undef close
#undef read
#undef lseek
#undef assert
#define assert(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#include <sys/stat.h>

/* the file layer */
int sim_open(const char *p, int f, ...) { return open(p, f, 0666); }
int sim_close(int fd) { return close(fd); }
ssize_t sim_read(int fd, void *b, size_t n) { return read(fd, b, n); }
off_t sim_lseek(int fd, off_t o, int w) { return lseek(fd, o, w); }
off_t filesize(int fd) { struct stat st; return fstat(fd, &st) ? -1 : st.st_size; }   /* file.h names it the simulator's */
void __assert(const char *file, int line, const char *expr) { fprintf(stderr, "%s:%d: %s\n", file, line, expr); abort(); }

/* The buffering thread, run to its next wait each time something is sent
 * or posted to it: Rockbox's threads take turns, and this is its turn. */
volatile long current_tick;
static struct queue_event evq[16];
static int evn;
static intptr_t reply;
static jmp_buf back;
static int list_held;                    /* llist_mutex, counted */
static int in_turn;                      /* inside the buffering thread's turn */
static void ev_take(struct queue_event *ev) { *ev = evq[0]; memmove(evq, evq + 1, --evn * sizeof evq[0]); }
void queue_wait(struct event_queue *q, struct queue_event *ev) { (void)q; if (!evn) longjmp(back, 1); ev_take(ev); }
void queue_wait_w_tmo(struct event_queue *q, struct queue_event *ev, int t) { (void)t; queue_wait(q, ev); }
bool queue_empty(const struct event_queue *q) { (void)q; return !evn; }
void queue_reply(struct event_queue *q, intptr_t v) { (void)q; reply = v; }
static void turn(void)
{
    jmp_buf keep;
    memcpy(keep, back, sizeof keep);
    assert(!list_held);                  /* it would wait for the list here, as the player's does */
    in_turn++;
    if (!setjmp(back)) buffering_thread();
    in_turn--;
    memcpy(back, keep, sizeof keep);
}
void queue_post(struct event_queue *q, long id, intptr_t data)
{
    (void)q;
    assert(evn < 16);
    evq[evn].id = id; evq[evn++].data = data;
}
intptr_t queue_send(struct event_queue *q, long id, intptr_t data) { queue_post(q, id, data); reply = 0; turn(); return reply; }
void queue_init(struct event_queue *q, bool r) { (void)q; (void)r; }
void queue_enable_queue_send(struct event_queue *q, struct queue_sender_list *s, unsigned int id) { (void)q; (void)s; (void)id; }
unsigned int create_thread(void (*f)(void), void *st, size_t n, unsigned fl, const char *name)
{ (void)f; (void)st; (void)n; (void)fl; (void)name; return 1; }
void mutex_init(struct mutex *m) { (void)m; }
void mutex_lock(struct mutex *m) { (void)m; list_held++; }
void mutex_unlock(struct mutex *m) { (void)m; list_held--; }
void send_event(unsigned short id, void *data) { (void)id; (void)data; }
bool get_metadata_ex(struct mp3entry *id3, int fd, const char *f, int flags) { (void)id3; (void)fd; (void)f; (void)flags; return true; }
void wipe_mp3entry(struct mp3entry *id3) { memset(id3, 0, sizeof *id3); }
void sl_meta_total(int fd, off_t total) { (void)fd; (void)total; }
int audio_status(void) { return 0; }
void copy_mp3entry(struct mp3entry *d, const struct mp3entry *s) { memcpy(d, s, sizeof *d); }
void adjust_mp3entry(struct mp3entry *e, void *d, const void *o) { (void)e; (void)d; (void)o; }
unsigned sleep(unsigned t) { (void)t; return 0; }

/* The decoder gives way every few ticks (img_give_way, apps/recorder/resize.c):
 * here a tick goes by every 40 of its looks at the clock, and it runs as
 * thread 1 unless the test says another */
static unsigned int me = 1;
static int looks;
unsigned int thread_self(void) { if (++looks % 40 == 0) current_tick++; return me; }
static int hurry_after = -1, hurry_asks;
static bool hurry(void) { return hurry_after >= 0 && ++hurry_asks > hurry_after; }

/* The decoder's yields: what the rest of the player does meanwhile */
static void (*meanwhile)(void);
static int yields, yields_held;
void yield(void)
{
    if (in_turn) return;                 /* the buffering thread's own, between reads */
    yields++;
    if (list_held) yields_held++;
    if (meanwhile) { void (*m)(void) = meanwhile; meanwhile = NULL; m(); meanwhile = m; }
}

static char jpg[512], song[512];
static struct dim slot = { 480, 480 };
static int filler, room, audio;
static size_t room_at;
static off_t audio_end0, audio_end1;
static int packs;
/* While the picture is made: the song before goes (its handle closed) and
 * the buffer is packed, twice, and the song's audio is read on. */
static void during(void)
{
    if (yields == 3)
    {
        assert(!list_held);
        audio_end0 = find_handle(audio)->end;
        assert(bufclose(filler));
        queue_send(&buffering_queue, Q_START_FILL, audio);   /* packs the buffer, then reads the audio on */
        packs++;
        assert(find_handle(room) && find_handle(room)->data == room_at);   /* pinned: where it was */
    }
    if (yields == 6)
    {
        queue_send(&buffering_queue, Q_START_FILL, audio);
        packs++;
        audio_end1 = find_handle(audio)->end;
        assert(find_handle(room)->data == room_at);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    snprintf(jpg, sizeof jpg, "%s", argv[1]);
    snprintf(song, sizeof song, "%s", argv[2]);
    static char mem[3 * 1024 * 1024];
    buffering_init();
    assert(buffering_reset(mem, sizeof mem));

    /* the old way: the picture made as bufopen() returns, the list held all the while */
    struct bufopen_bitmap_data ud = { &slot, NULL };
    int old = bufopen(jpg, 0, TYPE_BITMAP, &ud);
    assert(old > 0);
    int old_yields = yields, old_held = yields_held;
    assert(old_yields > 5 && old_held == old_yields);
    assert(old_yields < 1000);           /* by the clock, not once a block (8,444 times a cover before) */
    struct bitmap *ob;
    assert(bufgetdata(old, 0, (void **)&ob) > 0 && ob->width > 0 && ob->height > 0 && ob->width <= 480 && ob->height <= 480);
    size_t px = (size_t)ob->width * ob->height * 2;
    unsigned char *want = malloc(px);
    memcpy(want, ob->data, px);
    int ow = ob->width, oh = ob->height;
    assert(bufclose(old));
    assert(!num_handles);

    /* the new way. A song before (to go later), then this song: its tags,
     * its picture's room, its audio. */
    char pad[4000];
    memset(pad, 7, sizeof pad);
    filler = bufalloc(pad, sizeof pad, TYPE_CUESHEET);
    int tags = bufalloc(pad, 2000, TYPE_CUESHEET);
    yields = yields_held = 0;
    room = buf_bitmap_reserve(&slot);
    assert(filler > 0 && tags > 0 && room > 0);
    assert(yields == 0);                 /* nothing decoded yet: the song can be opened at once */
    audio = bufopen(song, 0, TYPE_PACKET_AUDIO, NULL);
    assert(audio > 0);
    room_at = find_handle(room)->data;
    assert(find_handle(tags)->data < room_at && room_at < find_handle(audio)->data);   /* tags, picture, audio: bufopen's order */
    assert(find_handle(room)->filesize >= (off_t)(480 * 480 * 2 + sizeof(struct bitmap)));
    off_t song_size = find_handle(audio)->filesize;
    assert(song_size > 600 * 1024 && find_handle(audio)->end < song_size);

    meanwhile = during;
    assert(buf_bitmap_load(room, jpg, &ud));
    meanwhile = NULL;
    assert(yields >= old_yields - 2 && yields <= old_yields + 2);   /* the same work */
    assert(yields_held == 0);            /* and never with the list held */
    assert(packs == 2 && !find_handle(filler));
    assert(audio_end1 > audio_end0);     /* the audio was read on while the picture was made */
    assert(find_handle(room)->pinned == 0);

    struct bitmap *nb;
    assert(bufgetdata(room, 0, (void **)&nb) > 0);
    assert(nb->width == ow && nb->height == oh && !memcmp(nb->data, want, px));   /* the very same picture */

    /* made, it may move when the buffer is packed, and still reads right */
    queue_send(&buffering_queue, Q_START_FILL, audio);
    assert(find_handle(room)->data != room_at);
    assert(bufgetdata(room, 0, (void **)&nb) > 0);
    assert(nb->width == ow && nb->height == oh && !memcmp(nb->data, want, px));

    /* Given up for a key (img_set_hurry): the picture ends as a failed read
     * does, its room stays where it was and unpinned, and made again from
     * the start it is the same picture. Only the thread that asked gives up. */
    int again = buf_bitmap_reserve(&slot);
    assert(again > 0);
    size_t again_at = find_handle(again)->data;
    img_set_hurry(hurry);
    hurry_after = 100; hurry_asks = 0; yields = 0;
    assert(!buf_bitmap_load(again, jpg, &ud));
    assert(hurry_asks > 100 && hurry_asks < 200);   /* it stopped within one row of blocks (88 looks) of the first yes */   /* it stopped within a few rows of the first yes */
    assert(find_handle(again) && find_handle(again)->pinned == 0 && find_handle(again)->data == again_at);
    int gave_up_yields = yields;
    me = 2; hurry_after = 0; hurry_asks = 0;          /* another thread's picture (the interface's covers) is not given up */
    int other = buf_bitmap_reserve(&slot);
    assert(other > 0 && buf_bitmap_load(other, jpg, &ud) && hurry_asks == 0);
    assert(bufgetdata(other, 0, (void **)&nb) > 0 && !memcmp(nb->data, want, px));
    assert(bufclose(other));
    me = 1; hurry_after = -1;
    assert(buf_bitmap_load(again, jpg, &ud));
    img_set_hurry(NULL);
    assert(bufgetdata(again, 0, (void **)&nb) > 0);
    assert(nb->width == ow && nb->height == oh && !memcmp(nb->data, want, px));
    assert(bufclose(again));

    /* no picture to be made: said so, the room still there to give back */
    int bad = buf_bitmap_reserve(&slot);
    assert(bad > 0);
    assert(!buf_bitmap_load(bad, "/nowhere/at/all.jpg", &ud));
    assert(!buf_bitmap_load(bad, song, &ud));            /* not a picture */
    assert(find_handle(bad) && find_handle(bad)->pinned == 0);
    assert(bufclose(bad) && !find_handle(bad));
    assert(!buf_bitmap_load(bad, jpg, &ud));             /* a handle that has gone */
    assert(!buf_bitmap_load(audio, jpg, &ud));           /* not a picture's handle */

    /* a slot no buffer could hold is refused as bufopen() refuses it */
    struct dim huge = { 4000, 4000 };
    assert(buf_bitmap_reserve(&huge) == ERR_BITMAP_TOO_LARGE);
    /* and one that only has no room now says the buffer is full */
    while (bufalloc(pad, sizeof pad, TYPE_CUESHEET) > 0 && num_handles < BUF_MAX_HANDLES - 2) { }
    int more = buf_bitmap_reserve(&slot);
    assert(more > 0 || more == ERR_BUFFER_FULL);

    printf("PASS: cover made after the sound: %dx%d, the same %zu bytes as bufopen's; %d yields with the list held before, none held now; "
           "audio read on by %ld bytes meanwhile; its room held still through %d packs; given up for a key after %d yields and made again the same\n",
           ow, oh, px, old_held, (long)(audio_end1 - audio_end0), packs, gave_up_yields);
    return 0;
}
