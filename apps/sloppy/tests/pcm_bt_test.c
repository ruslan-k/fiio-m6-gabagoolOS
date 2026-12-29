/* The ALSA output (pcm-alsa.c with the HiBy hooks) on a pretend Bluetooth PCM
 * with 500 ms queued behind our ring. Music frames carry their own index, so a
 * repeat or skip shows apart from a pause. Mocks prove logic, not the radio. */
#include <assert.h>
#include <math.h>
#include "pcm_low.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "alsa/asoundlib.h"
#include "system.h"
#include "pcm.h"

void hiby_debug_log(const char *format, ...);
unsigned long pcm_sampr = 44100;

/* the device */
#define RATE 44100
#define SERVER_FRAMES 22050             /* 500 ms behind the ring */
#define QCAP (1 << 18)
static volatile int closed_gone;      /* a gone PCM was asked to drop or close */
struct fake_pcm {
    snd_pcm_state_t st;
    int nonblock;
    long buf, period, start_th, q;      /* q: frames queued, ring + server */
    int32_t fifo[QCAP];                 /* the index each queued frame carries, -1 silence */
    unsigned head;
    long last_us;
    double carry;
    volatile int gone;                  /* the headphones went: Drop and Close never answer */
    int bt;                             /* opened as a Bluetooth PCM */
    int is_open;
    int usb, wide;                      /* a USB card; it was set to 32-bit samples */
};
static pthread_mutex_t dev_lock = PTHREAD_MUTEX_INITIALIZER;
static struct fake_pcm *dev;
static long heard_last = -1, heard_jumps, heard_repeats, heard_music, repeat_frames;
static long last_music_us, first_after_us;
static long expect_from = -1;           /* a seek: the next index heard may jump here */
static long old_after_flush;            /* frames from before a flush heard after it */
static int flushed;

static long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000L + t.tv_nsec / 1000;
}
/* the speaker plays what time allows */
static void advance(struct fake_pcm *p)
{
    long t = now_us();
    if (p->st != SND_PCM_STATE_RUNNING) { p->last_us = t; return; }
    p->carry += (t - p->last_us) * (double)RATE / 1e6;
    p->last_us = t;
    long n = (long)p->carry;
    p->carry -= n;
    for (; n > 0 && p->q > 0; n--, p->q--)
    {
        int32_t v = p->fifo[p->head++ % QCAP];
        if (v < 0) continue;
        heard_music++;
        last_music_us = t;
        if (flushed && v < expect_from) old_after_flush++;
        if (expect_from >= 0 && v >= expect_from)
        {
            if (!first_after_us) first_after_us = t;
            heard_last = v; expect_from = -1;
            continue;
        }
        if (heard_last >= 0 && expect_from < 0)
        {
            if (v <= heard_last)
            {
                /* the frames heard between the delay call and the drop
                 * play twice: tolerated up to 5 ms, counted */
                if (heard_last - v + 1 > repeat_frames) repeat_frames = heard_last - v + 1;
                if (heard_last - v + 1 > RATE / 200) heard_repeats++;
            }
            else if (v > heard_last + 1) { if (!heard_jumps) printf("  skip: %ld -> %d\n", heard_last, v); heard_jumps++; }
        }
        heard_last = v;
    }
}
static long ring_q(struct fake_pcm *p) { return p->q > SERVER_FRAMES ? p->q - SERVER_FRAMES : 0; }

static volatile int usb_gone;           /* the USB-C earphones are out */
static int jack_asked, jack_takes = 32;     /* the jack's own card, asked by its hw name */
int snd_pcm_hw_params_test_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, snd_pcm_format_t f) { (void)pcm; (void)p; return f == SND_PCM_FORMAT_S32_LE && jack_takes == 32 ? 0 : -22; }
static int refuse_wide; static volatile bool jack_wide;
static int32_t usb_peak;                /* what reached them: the loudest sample */
static volatile bool usb_check; static volatile long usb_wrong; /* samples whose bits under the 16 are not the song's */
#define LOW_OF(v, c) ((uint16_t)((v) * 40503u + (c) * 999u))
int snd_pcm_open(snd_pcm_t **pcm, const char *name, snd_pcm_stream_t s, int mode)
{
    (void)s; (void)mode;
    if (usb_gone && !strncmp(name, "plughw:1", 8)) return -ENODEV;
    struct fake_pcm *p = calloc(1, sizeof *p);
    p->usb = !strncmp(name, "plughw:1", 8);
    if (!strcmp(name, "hw:0,0") && mode) { jack_asked++; assert(dev == NULL || !dev->is_open); }
    p->is_open = 1;
    p->st = SND_PCM_STATE_OPEN;
    p->bt = !strncmp(name, "bluealsa", 8);
    pthread_mutex_lock(&dev_lock); dev = p; pthread_mutex_unlock(&dev_lock);
    *pcm = p;
    return 0;
}
int snd_pcm_close(snd_pcm_t *pcm)
{
    pcm->is_open = 0;
    if (pcm->gone) { closed_gone = 1; for (;;) sleep(1); }
    return 0;
}
int snd_pcm_nonblock(snd_pcm_t *pcm, int nb) { pcm->nonblock = nb; return 0; }
static int jack_now;                    /* the jack section: a blocking PCM that may be drained */
static int fail_setup;                  /* this many set-ups fail, leaving the device open */
int snd_pcm_drain(snd_pcm_t *pcm)
{
    assert(!pcm->bt || !"a Bluetooth PCM is never drained");
    pthread_mutex_lock(&dev_lock);
    if (pcm->st != SND_PCM_STATE_OPEN) { pcm->head += pcm->q; pcm->q = 0; pcm->st = SND_PCM_STATE_SETUP; }
    pthread_mutex_unlock(&dev_lock);
    return 0;
}
int snd_pcm_resume(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&dev_lock);
    int was = pcm->st == SND_PCM_STATE_SUSPENDED;
    if (was) pcm->st = SND_PCM_STATE_PREPARED;   /* a driver that cannot resume: prepared afresh, the queue gone */
    if (was) { pcm->head += pcm->q; pcm->q = 0; }
    pthread_mutex_unlock(&dev_lock);
    return was ? 0 : -ENOSYS;
}
int snd_pcm_drop(snd_pcm_t *pcm)
{
    if (pcm->gone) { closed_gone = 1; for (;;) sleep(1); }
    pthread_mutex_lock(&dev_lock);
    advance(pcm);
    pcm->head += pcm->q; pcm->q = 0;     /* the plugin's Drop empties BlueALSA's FIFO too */
    pcm->st = SND_PCM_STATE_SETUP;
    pthread_mutex_unlock(&dev_lock);
    return 0;
}
int snd_pcm_prepare(snd_pcm_t *pcm) { pthread_mutex_lock(&dev_lock); pcm->st = SND_PCM_STATE_PREPARED; pthread_mutex_unlock(&dev_lock); return 0; }
int snd_pcm_start(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&dev_lock);
    if (pcm->st == SND_PCM_STATE_PREPARED) { pcm->st = SND_PCM_STATE_RUNNING; pcm->last_us = now_us(); }
    pthread_mutex_unlock(&dev_lock);
    return 0;
}
snd_pcm_state_t snd_pcm_state(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&dev_lock); advance(pcm); snd_pcm_state_t s = pcm->st; pthread_mutex_unlock(&dev_lock);
    return s;
}
const char *snd_pcm_state_name(snd_pcm_state_t s) { (void)s; return "state"; }
int snd_pcm_recover(snd_pcm_t *pcm, int err, int silent) { (void)err; (void)silent; return snd_pcm_prepare(pcm); }
snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *pcm, const void *buf, snd_pcm_uframes_t n)
{
    pthread_mutex_lock(&dev_lock);
    advance(pcm);
    if (pcm->st == SND_PCM_STATE_OPEN || pcm->st == SND_PCM_STATE_SETUP) { pthread_mutex_unlock(&dev_lock); return -EBADFD; }
    if (pcm->st == SND_PCM_STATE_SUSPENDED) { pthread_mutex_unlock(&dev_lock); return -ESTRPIPE; }
    long room = pcm->buf - ring_q(pcm);
    if (room <= 0) { pthread_mutex_unlock(&dev_lock); assert(pcm->nonblock || jack_now); return -EAGAIN; }
    long k = (long)n < room ? (long)n : room;
    const int16_t *s = buf;
    static int16_t narrow[2 * 4096];
    if (pcm->usb && usb_gone) { pcm->st = SND_PCM_STATE_DISCONNECTED; pthread_mutex_unlock(&dev_lock); return -ENODEV; }
    if (pcm->wide)
    {
        const int32_t *w = buf;
        assert(pcm->wide && k <= 4096);
        for (long i = 0; i < 2 * k; i++)
        {
            int32_t a = w[i] < 0 ? -(w[i] + 1) : w[i];
            if (a > usb_peak) usb_peak = a;
            long v = (long)(w[i & ~1] >> 16) - 1 + ((long)(w[i | 1] >> 16) << 15);
            if (usb_check) { if (pcm_low_on ? (w[i] & 0xffff) != LOW_OF(v, i & 1) : (w[i] & 0xffff) != 0) usb_wrong++; }
            narrow[i] = (int16_t)(w[i] >> 16);
        }
        s = narrow;
    }
    for (long i = 0; i < k; i++)
    {
        int32_t v = s[2 * i] ? (int32_t)(((uint16_t)s[2 * i + 1] << 15) | ((uint16_t)s[2 * i] - 1)) : -1;
        pcm->fifo[(pcm->head + pcm->q++) % QCAP] = v;
    }
    if (pcm->st == SND_PCM_STATE_PREPARED && ring_q(pcm) + (pcm->q < SERVER_FRAMES ? pcm->q : SERVER_FRAMES) >= pcm->start_th)
    { pcm->st = SND_PCM_STATE_RUNNING; pcm->last_us = now_us(); }
    pthread_mutex_unlock(&dev_lock);
    return k;
}
snd_pcm_sframes_t snd_pcm_readi(snd_pcm_t *pcm, void *buf, snd_pcm_uframes_t n) { (void)pcm; (void)buf; (void)n; return -EIO; }
snd_pcm_sframes_t snd_pcm_avail_update(snd_pcm_t *pcm)
{
    pthread_mutex_lock(&dev_lock); advance(pcm); long a = pcm->buf - ring_q(pcm);
    if (pcm->st == SND_PCM_STATE_SUSPENDED) a = -ESTRPIPE;
    else if (pcm->st == SND_PCM_STATE_OPEN || pcm->st == SND_PCM_STATE_SETUP) a = -EBADFD;
    pthread_mutex_unlock(&dev_lock);
    return a;
}
int snd_pcm_delay(snd_pcm_t *pcm, snd_pcm_sframes_t *d)
{
    pthread_mutex_lock(&dev_lock); advance(pcm); *d = pcm->q; pthread_mutex_unlock(&dev_lock);
    return 0;
}
const char *snd_strerror(int err) { (void)err; return "error"; }
static snd_pcm_hw_params_t hwp; static snd_pcm_sw_params_t swp;
int snd_pcm_hw_params_malloc(snd_pcm_hw_params_t **p) { *p = &hwp; return 0; }
void snd_pcm_hw_params_free(snd_pcm_hw_params_t *p) { (void)p; }
int snd_pcm_hw_params_any(snd_pcm_t *pcm, snd_pcm_hw_params_t *p) { (void)pcm; (void)p; return 0; }
int snd_pcm_hw_params_set_access(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, snd_pcm_access_t a) { (void)pcm; (void)p; (void)a; return 0; }
int snd_pcm_hw_params_set_format(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, snd_pcm_format_t f) { (void)p; pcm->wide = f == SND_PCM_FORMAT_S32_LE; assert(pcm->wide == pcm->usb || (jack_wide && !pcm->bt)); return 0; }
int snd_pcm_hw_params_set_channels(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned c) { (void)pcm; (void)p; (void)c; return 0; }
int snd_pcm_hw_params_set_rate_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, unsigned *r, int *dir) { (void)pcm; (void)p; (void)dir; if (!jack_now) *r = RATE; return 0; }
int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, snd_pcm_uframes_t *v) { (void)p; pcm->buf = (long)*v; return 0; }
int snd_pcm_hw_params_set_period_size_near(snd_pcm_t *pcm, snd_pcm_hw_params_t *p, snd_pcm_uframes_t *v, int *dir) { (void)p; (void)dir; pcm->period = (long)*v; return 0; }
int snd_pcm_hw_params(snd_pcm_t *pcm, snd_pcm_hw_params_t *p)
{
    (void)p;
    if (refuse_wide && pcm->wide) { pcm->st = SND_PCM_STATE_OPEN; return -EINVAL; }
    if (fail_setup > 0) { fail_setup--; pcm->st = SND_PCM_STATE_OPEN; return -ENOMEM; }   /* as ALSA leaves a set-up that failed */
    pcm->st = SND_PCM_STATE_SETUP;
    return 0;
}
int snd_pcm_sw_params_malloc(snd_pcm_sw_params_t **p) { *p = &swp; return 0; }
void snd_pcm_sw_params_free(snd_pcm_sw_params_t *p) { (void)p; }
int snd_pcm_sw_params_current(snd_pcm_t *pcm, snd_pcm_sw_params_t *p) { (void)pcm; (void)p; return 0; }
int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *pcm, snd_pcm_sw_params_t *p, snd_pcm_uframes_t v) { (void)p; pcm->start_th = (long)v; return 0; }
int snd_pcm_sw_params_set_avail_min(snd_pcm_t *pcm, snd_pcm_sw_params_t *p, snd_pcm_uframes_t v) { (void)pcm; (void)p; (void)v; return 0; }
int snd_pcm_sw_params(snd_pcm_t *pcm, snd_pcm_sw_params_t *p) { (void)pcm; (void)p; return 0; }
int snd_pcm_format_set_silence(snd_pcm_format_t f, void *buf, unsigned n) { (void)f; memset(buf, 0, n * 4); return 0; }
snd_pcm_t *snd_async_handler_get_pcm(snd_async_handler_t *h) { (void)h; return NULL; }

/* the mixer */
/* Rockbox's mixer as the driver sees it: the next buffer of the song, or
 * silence while the channel is paused. */
static volatile int src_playing = 1;
static long src_next;                   /* the index the next music frame carries */
static int16_t src_buf[2][1024 * 2];
static uint16_t src_low[2][1024 * 2];   /* the bits under them, for a DAC of 24 (pcm_low.h) */
struct pcm_low_plane pcm_low_planes[PCM_LOW_PLANES] = { [PCM_LOW_MIXER] = { (const char *)src_buf, sizeof src_buf, src_low[0] } };
volatile bool pcm_low_on;
static bool dsp_low;
void pcm_low_set(bool on) { pcm_low_on = on; }
void dsp_sample_output_low(bool on) { dsp_low = on; }
static int src_k;
bool pcm_play_dma_complete_callback(enum pcm_dma_status status, const void **addr, size_t *size)
{
    (void)status;
    int16_t *b = src_buf[src_k ^= 1];
    for (int i = 0; i < 1024; i++)
    {
        if (src_playing)
        {
            long v = src_next++;
            b[2 * i] = (int16_t)((v & 0x7fff) + 1);
            b[2 * i + 1] = (int16_t)(v >> 15);
            src_low[src_k][2 * i] = LOW_OF(v, 0); src_low[src_k][2 * i + 1] = LOW_OF(v, 1);
        }
        else b[2 * i] = b[2 * i + 1] = 0;
    }
    *addr = b; *size = sizeof src_buf[0];
    return true;
}
enum pcm_dma_status pcm_play_dma_status_callback(enum pcm_dma_status status) { return status; }
volatile long current_tick;
static volatile bool mixer_playing;   /* Rockbox takes playback as on: the jack section's */
bool pcm_is_playing(void) { return mixer_playing; }

#include "pcm-alsa.c"
#include "pcm-alsa-hiby.c"

void hiby_debug_log(const char *format, ...)
{
    va_list ap; va_start(ap, format); printf("  log: "); vprintf(format, ap); printf("\n"); va_end(ap);
}

static void wait_ms(long ms) { usleep(ms * 1000); }
static long heard_count(void) { pthread_mutex_lock(&dev_lock); advance(dev); long n = heard_music; pthread_mutex_unlock(&dev_lock); return n; }

/* pause: how long the speaker goes on playing music after it */
static long pause_quiet_ms(bool hooks)
{
    long t0 = now_us();
    src_playing = 0;                     /* pcmbuf_pause(true): the channel stops feeding */
    if (hooks) pcm_alsa_output_pause(true);
    long seen = heard_count();
    for (int i = 0; i < 300; i++)        /* until 300 ms with no music */
    {
        wait_ms(10);
        long n = heard_count();
        if (n != seen) { seen = n; i = 0; }
    }
    pthread_mutex_lock(&dev_lock);
    long quiet = last_music_us > t0 ? (last_music_us - t0) / 1000 : 0;
    pthread_mutex_unlock(&dev_lock);
    return quiet;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01");
    pcm_alsa_set_playback_device("bluealsa:DEV=AA:BB:CC:DD:EE:01,PROFILE=a2dp");
    pcm_play_dma_init();
    static int16_t first[1024 * 2];
    pcm_play_lock();
    pcm_play_dma_start(first, 0);
    pcm_play_unlock();
    assert(dev && dev->nonblock);
    printf("ring %ld frames (%ld ms), period %ld, start at %ld; %d frames (500 ms) behind it\n",
           dev->buf, dev->buf * 1000 / RATE, dev->period, dev->start_th, SERVER_FRAMES);
    assert(dev->buf * 1000 / RATE >= 180 && dev->buf * 1000 / RATE <= 200);
    printf("PASS: a Bluetooth PCM is non-blocking, its ring 186 ms (rides out a squeeze, a skip still quick).\n");

    /* the delay the visualizers and the progress bar wait out */
    /* sampled every 100 ms for 1.5 s, the median taken: it is read four
     * times a second and a busy test machine dips now and then */
    unsigned seen[15];
    for (int i = 0; i < 15; i++)
    {
        wait_ms(100);
        seen[i] = hiby_out_delay_ms();
        for (int j = i; j > 0 && seen[j] < seen[j - 1]; j--) { unsigned t = seen[j]; seen[j] = seen[j - 1]; seen[j - 1] = t; }
    }
    unsigned d = seen[7];
    long q; pthread_mutex_lock(&dev_lock); advance(dev); q = dev->q; pthread_mutex_unlock(&dev_lock);
    printf("delay reported %u ms, queued now %ld ms\n", d, q * 1000 / RATE);
    assert(d >= 500 && d <= 800 && labs((long)d - q * 1000 / RATE) < 150);
    printf("PASS: the output's delay is measured (%u ms).\n", d);

    /* before: a pause without the drop plays on for the whole queue */
    long before = pause_quiet_ms(false);
    printf("pause without the drop: music for %ld ms after it\n", before);
    assert(before >= 500);
    src_playing = 1;
    wait_ms(1500);
    heard_repeats = heard_jumps = 0;

    /* after: quiet within 200 ms, then resumed with nothing lost or repeated */
    long after = pause_quiet_ms(true);
    printf("pause with the drop: music for %ld ms after it\n", after);
    assert(after <= 200);
    printf("PASS: pause goes quiet in %ld ms (was %ld ms).\n", after, before);
    wait_ms(1000);
    long last_before = heard_last;
    pcm_alsa_output_pause(false);        /* pcmbuf_pause(false): before the channel feeds again */
    src_playing = 1;
    wait_ms(1500);
    printf("resume: last heard before %ld, %ld skips, %ld repeats over 5 ms, longest overlap %ld frames\n",
           last_before, heard_jumps, heard_repeats, repeat_frames);
    assert(heard_jumps == 0 && heard_repeats == 0 && heard_last > last_before);
    printf("PASS: resume plays on from the frame heard last: no skip, no repeat over 5 ms.\n");

    /* a second pause while the first one's frames are still replaying */
    wait_ms(30);
    src_playing = 0; pcm_alsa_output_pause(true); wait_ms(5);
    pcm_alsa_output_pause(false); src_playing = 1;
    wait_ms(1200);
    printf("quick pause and resume: %ld skips, %ld repeats\n", heard_jumps, heard_repeats);
    assert(heard_jumps == 0 && heard_repeats == 0);

    /* a seek or a skip: the old audio goes, the new is heard at once */
    long t0 = now_us();
    pthread_mutex_lock(&dev_lock);
    expect_from = 1000000; first_after_us = 0;
    pthread_mutex_unlock(&dev_lock);
    pcm_play_lock(); src_next = 1000000; pcm_play_unlock();
    pcm_alsa_output_flush();             /* pcmbuf_play_stop() */
    pthread_mutex_lock(&dev_lock); flushed = 1; pthread_mutex_unlock(&dev_lock);
    for (int i = 0; i < 100 && !first_after_us; i++) wait_ms(5), heard_count();
    long seek_ms = first_after_us ? (first_after_us - t0) / 1000 : -1;
    printf("seek: new audio heard after %ld ms, %ld old frames after the flush\n", seek_ms, old_after_flush);
    assert(seek_ms >= 0 && seek_ms <= 200 && old_after_flush == 0);
    printf("PASS: a seek or skip is heard in %ld ms, nothing old after it.\n", seek_ms);

    /* gapless: over Bluetooth every track plays at the link's rate */
    hiby_pcm_set_bt_rate(44100);
    assert(hiby_pcm_play_rate(48000) == 44100 && hiby_pcm_play_rate(96000) == 44100);
    hiby_pcm_set_bt_mac(NULL);
    assert(hiby_pcm_play_rate(96000) == 96000);
    printf("PASS: over Bluetooth the mixer keeps the link's rate between tracks.\n");

    /* ---- the player's own output: a set-up that fails, a stream slept under ----
         * A failed set-up after a rate change must not leave the device open and
         * silent with the rate remembered as set (no sound until the next change). */
    {
        char why[128];
        jack_now = 1;
        assert(pcm_alsa_switch_playback_device("plughw:0,0") == 0);
        struct fake_pcm *jack = dev;
        assert(!jack->nonblock);
        mixer_playing = true; src_playing = 1;
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        long h0 = heard_count();
        for (int i = 0; i < 40 && heard_count() < h0 + RATE / 10; i++) { wait_ms(25); current_tick += 3; }
        assert(heard_count() >= h0 + RATE / 10);
        unsigned troubles = pcm_alsa_trouble(why, sizeof why);

        /* the next song is at 48 kHz and the set-up for it fails once */
        fail_setup = 1;
        pcm_play_lock(); pcm_play_dma_stop(); pcm_sampr = 48000; pcm_play_dma_start(first, 0); pcm_play_unlock();
        assert(jack->st == SND_PCM_STATE_OPEN);
        { int seen = -2; for (int i = 0; i < 200 && seen == -2; i++) { seen = pcm_alsa_state(); if (seen == -2) wait_ms(1); }   /* -2: the poll thread had the lock */
          assert(seen == SND_PCM_STATE_OPEN || seen == SND_PCM_STATE_SETUP || seen == SND_PCM_STATE_PREPARED || seen == SND_PCM_STATE_RUNNING); }
        assert(pcm_alsa_trouble(why, sizeof why) > troubles && strstr(why, "could not be set up") && strstr(why, "48000 Hz"));
        printf("the log would say: %s\n", why);
        h0 = heard_count();
        long t1 = now_us(), back_ms = -1;
        for (int i = 0; i < 160; i++)
        {
            wait_ms(25); current_tick += 3;
            if (heard_count() >= h0 + RATE / 10) { back_ms = (now_us() - t1) / 1000; break; }
        }
        printf("after a failed set-up for 48 kHz: music again after %ld ms\n", back_ms);
        assert(back_ms >= 0 && back_ms < 3000 && jack->st == SND_PCM_STATE_RUNNING);
        printf("PASS: a set-up that fails at a change of rate is asked again while the song plays: sound back in %ld ms (was: silent until the rate changed again).\n", back_ms);

        /* and a skip heals it at once: the failed rate is not remembered as set */
        fail_setup = 1;
        pcm_play_lock(); pcm_play_dma_stop(); pcm_sampr = 44100; pcm_play_dma_start(first, 0); pcm_play_unlock();
        assert(jack->st == SND_PCM_STATE_OPEN);
        pcm_play_lock(); pcm_play_dma_stop(); pcm_play_dma_start(first, 0); pcm_play_unlock();   /* Next, to a song at the same rate */
        assert(jack->st != SND_PCM_STATE_OPEN);
        h0 = heard_count();
        for (int i = 0; i < 40 && heard_count() < h0 + RATE / 10; i++) { wait_ms(25); current_tick += 3; }
        assert(heard_count() >= h0 + RATE / 10);
        printf("PASS: the song after a failed set-up sounds: the rate is not taken as set.\n");

        /* the system slept under the open stream: it takes nothing until resumed */
        troubles = pcm_alsa_trouble(why, sizeof why);
        pthread_mutex_lock(&dev_lock); advance(jack); jack->st = SND_PCM_STATE_SUSPENDED; pthread_mutex_unlock(&dev_lock);
        h0 = heard_count(); t1 = now_us(); back_ms = -1;
        for (int i = 0; i < 160; i++)
        {
            wait_ms(25); current_tick += 3;
            if (heard_count() >= h0 + RATE / 10) { back_ms = (now_us() - t1) / 1000; break; }
        }
        printf("after a suspend under playback: music again after %ld ms\n", back_ms);
        assert(back_ms >= 0 && back_ms < 2000);
        assert(pcm_alsa_trouble(why, sizeof why) > troubles && strstr(why, "suspended"));
        /* a start on a suspended stream goes on too */
        pthread_mutex_lock(&dev_lock); advance(jack); jack->st = SND_PCM_STATE_SUSPENDED; pthread_mutex_unlock(&dev_lock);
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        assert(jack->st == SND_PCM_STATE_RUNNING || jack->st == SND_PCM_STATE_PREPARED);
        printf("PASS: a stream the system slept under is resumed and plays on (%ld ms).\n", back_ms);
        /* ---- USB-C earphones: a card with no volume of its own ---- */
        pcm_play_lock(); pcm_play_dma_stop(); pcm_sampr = 44100; pcm_play_unlock();
        assert(!hiby_pcm_on_usb());
        pcm_alsa_usb_width(24);
        assert(pcm_alsa_switch_playback_device("plughw:1,0") == 0 && dev != jack && dev->usb && dev->wide && hiby_pcm_on_usb());
        struct fake_pcm *ear = dev;
        pcm_play_lock(); src_next = 0; pcm_play_dma_start(first, 0); pcm_play_unlock();
        wait_ms(300);
        assert(usb_peak == 0);
        printf("PASS: USB-C earphones start silent, until their own level is told.\n");
        pcm_alsa_usb_volume(0, 0);
        wait_ms(1500);                   /* the glide up is heard, past the queue: its samples carry no index */
        pthread_mutex_lock(&dev_lock); usb_wrong = 0; usb_check = true; heard_last = -1; heard_jumps = heard_repeats = 0; expect_from = -1; pthread_mutex_unlock(&dev_lock);
        h0 = heard_count();
        for (int i = 0; i < 40 && heard_count() < h0 + RATE / 2; i++) wait_ms(25);
        assert(heard_count() >= h0 + RATE / 2 && usb_wrong == 0 && pcm_low_on && dsp_low && heard_jumps == 0 && heard_repeats == 0);
        usb_check = false;
        printf("PASS: at full volume every sample reaches a 24-bit DAC bit for bit, the bits under the 16 with it.\n");
        /* one of 16 bits gets the song as the DSP rounds it */
        assert(pcm_alsa_switch_playback_device("plughw:0,0") == 0 && !pcm_low_on && !dsp_low && !frames_low);
        pcm_alsa_usb_width(16);
        assert(pcm_alsa_switch_playback_device("plughw:1,0") == 0 && !pcm_low_on && !dsp_low);
        pcm_alsa_usb_volume(0, 0);
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        wait_ms(1500); usb_wrong = 0; usb_check = true; wait_ms(300); usb_check = false;
        assert(usb_wrong == 0);
        assert(pcm_alsa_switch_playback_device("plughw:0,0") == 0);
        pcm_alsa_usb_width(24);
        assert(pcm_alsa_switch_playback_device("plughw:1,0") == 0 && pcm_low_on && dsp_low);
        ear = dev; pcm_alsa_usb_volume(0, 0);
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        printf("PASS: a 16-bit one gets 16 bits, and the wider sound comes and goes with the DAC.\n");

        /* the level itself, on the samples */
        int16_t loud[256 * 2]; int32_t *keep = usb_wide, out[256 * 2];
        for (int i = 0; i < 512; i++) loud[i] = i & 1 ? -32768 : 32767;
        pcm_play_lock(); usb_wide = out;
        for (int db = 0; db >= -1200; db -= 5)
        {
            pcm_alsa_usb_volume(db, db);
            for (int i = 0; i < 16; i++) hiby_usb_widen(loud, NULL, 256);
            double want = db <= -1200 ? 0 : 32767.0 * 65536 * exp(db / 200.0 * log(10));
            assert(fabs(out[510] - want) <= want * 1e-3 + 1 && (db < 0 || (out[510] == 32767 * 65536 && out[511] == INT32_MIN)));
        }
        pcm_alsa_usb_volume(-1200, -1200); for (int i = 0; i < 16; i++) hiby_usb_widen(loud, NULL, 256);
        pcm_alsa_usb_volume(0, 0); hiby_usb_widen(loud, NULL, 256);
        for (int i = 2, last = out[0]; i < 512; last = out[i], i += 2) assert(out[i] - last >= 0 && out[i] - last <= INT32_MAX / 64);
        usb_bits = 16;                   /* a 16-bit card: the average keeps what the cut would lose */
        pcm_alsa_usb_volume(-600, -600);
        for (int i = 0; i < 512; i++) loud[i] = 1500;      /* 1.5 of its steps, once turned down */
        for (int i = 0; i < 16; i++) hiby_usb_widen(loud, NULL, 256);
        double sum = 0; long n16 = 0;
        for (int k = 0; k < 400; k++) { hiby_usb_widen(loud, NULL, 256); for (int i = 0; i < 512; i++, n16++) sum += out[i] >> 16; }
        printf("a sample of 1.5 on a 16-bit card: %.3f on average\n", sum / n16);
        assert(fabs(sum / n16 - 1.5) < 0.02);
        usb_bits = 24; pcm_alsa_usb_volume(0, 0); usb_wide = keep; usb_gain_now[0] = usb_gain_now[1] = HIBY_USB_UNITY; pcm_play_unlock();
        printf("PASS: their volume is right from 0 to -120 dB, glides, and is dithered for a 16-bit card.\n");

        /* pulled out while it plays: nothing hangs, and the jack takes over */
        usb_gone = 1; wait_ms(100);
        assert(ear->st == SND_PCM_STATE_DISCONNECTED);
        t1 = now_us();
        assert(pcm_alsa_switch_playback_device("plughw:0,0") == 0 && dev != ear && !dev->usb && !hiby_pcm_on_usb());
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        assert(now_us() - t1 < 500000);
        h0 = heard_count();
        for (int i = 0; i < 40 && heard_count() < h0 + RATE / 10; i++) wait_ms(25);
        assert(heard_count() >= h0 + RATE / 10);
        /* gone between being found and being opened */
        assert(pcm_alsa_switch_playback_device("plughw:1,0") == -1 && !dev->usb && !hiby_pcm_on_usb());
        assert(pcm_alsa_switch_playback_device("plughw:0,0") == 0);
        printf("PASS: earphones pulled out while playing: the jack is back at once.\n");
        /* a computer's DAC: the jack in more than 16 bits, and back */
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        assert(!dev->wide && pcm_alsa_jack_wide(true) && dev->wide && !dev->usb && pcm_low_on && jack_asked == 1);
        pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
        wait_ms(400); usb_wrong = 0; usb_check = true; h0 = heard_count();
        for (int i = 0; i < 40 && heard_count() < h0 + RATE / 4; i++) wait_ms(25);
        usb_check = false; assert(heard_count() >= h0 + RATE / 4 && usb_wrong == 0);
        assert(!pcm_alsa_jack_wide(false) && !dev->wide && !pcm_low_on && !usb_wide && !frames_low);
        refuse_wide = 1;                 /* says it can, and then will not */
        assert(!pcm_alsa_jack_wide(true) && !dev->wide && snd_pcm_state(dev) != SND_PCM_STATE_OPEN);
        refuse_wide = 0; pcm_alsa_jack_wide(false);
        jack_bits = 0; jack_takes = 16;  /* an older driver */
        assert(!pcm_alsa_jack_wide(true) && !dev->wide && jack_asked == 2);
        pcm_alsa_jack_wide(false);
        jack = dev;
        printf("PASS: a computer's sound reaches the jack bit for bit in 24 bits; a card that takes 16 or refuses gets 16.\n");
        /* back to the headphones for what follows */
        pcm_play_lock(); pcm_play_dma_stop(); pcm_play_unlock();
        mixer_playing = false; jack_now = 0; pcm_sampr = 44100;
        assert(pcm_alsa_switch_playback_device("bluealsa:DEV=AA:BB:CC:DD:EE:01,PROFILE=a2dp") == 0 && dev != jack && dev->nonblock);
    }

    /* the headphones gone: BlueALSA never answers the drop or the close, and
         * the route back to the speaker must not wait for it (all Rockbox threads
         * share one OS thread) */
    pcm_alsa_set_playback_device("bluealsa:DEV=AA:BB:CC:DD:EE:01,PROFILE=a2dp");
    pcm_play_lock(); pcm_play_dma_start(first, 0); pcm_play_unlock();
    struct fake_pcm *bt = dev;
    bt->gone = 1;
    long s0 = now_us();
    pcm_alsa_switch_playback_device("hw:0,0");
    long switch_ms = (now_us() - s0) / 1000;
    for (int i = 0; i < 100 && !closed_gone; i++) wait_ms(5);
    printf("route back to the speaker with the headphones gone: %ld ms, close asked %d\n", switch_ms, closed_gone);
    assert(switch_ms < 500 && dev != bt && closed_gone);
    printf("PASS: a Bluetooth output that never closes doesn't hold the player.\n");
    _exit(0);                            /* its closing thread waits for good; the speaker's cleanup is no test */
}
