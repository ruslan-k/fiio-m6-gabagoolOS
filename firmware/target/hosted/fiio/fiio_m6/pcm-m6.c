/***************************************************************************
 * PCM output for the FiiO M6 straight into the ALSA character device.
 *
 * The M6 image has no usable dynamic ALSA binding: linking pcm-alsa.c pulls
 * libasound.so.2 and the musl loader then dies (SIGSEGV, SEGV_ACCERR) before
 * main() ever runs. The kernel side works fine through the raw ALSA ABI on
 * /dev/snd/pcmC0D0p, so talk to that and keep the player free of sound libs.
 *
 * The AArch32 compat kernel accepts snd_pcm_hw_params at 604 bytes.
 * Hand-built constraint sets are rejected with EINVAL, so the setup comes from
 * SNDRV_PCM_IOCTL_HW_REFINE and only format, access and buffer size are
 * narrowed before HW_PARAMS. The stream is RW_INTERLEAVED with the geometry the
 * stock Android stack uses (period 4096, buffer 16384, start_threshold 3
 * periods, avail_min 1) and writes go through WRITEI; that stack is the only
 * configuration verified audible on this board.
 ****************************************************************************/
#include "autoconf.h"

#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>

#include "system.h"
#include "debug.h"
#include "kernel.h"
#include "panic.h"
#include "audio.h"
#include "metadata.h"
#include "m6_bt.h"
#include "m6_display.h"

#ifndef SYS_clock_gettime
#define SYS_clock_gettime 263   /* arm EABI time32; some musl headers hide it */
#endif

/* This kernel logs an entire register dump for each unsupported time64 syscall.
 * shortcut: ARM time32 ends in 2038; use a time64-capable kernel before then. */
_Static_assert(sizeof(long) == 4 && sizeof(time_t) == 8 &&
               SYS_clock_gettime == 263, "M6 kernel clock ABI");
int __clock_gettime64(clockid_t clock_id, struct timespec *ts)
{
    int32_t old[2];
    if (syscall(SYS_clock_gettime, clock_id, old) < 0)
        return -1;
    ts->tv_sec = old[0];
    ts->tv_nsec = old[1];
    return 0;
}

#include "pcm.h"
#include "pcm-internal.h"
#include "pcm_mixer.h"
#include "pcm_sampr.h"
#include "audiohw.h"
#include "pcm-alsa.h"
#include "pcm_m6_mixer.h"
#include "logf.h"

#ifndef M6_PCM_DEVICE
#define M6_PCM_DEVICE "/dev/snd/pcmC0D0p"
#endif

#define M6_CHANNELS 2
#define M6_FRAME_BYTES 4
/* Hardware HW_REFINE allows period up to 16384 and buffer up to 65536 frames
 * (256 KiB).  8192 / 32768 (186 ms / 743 ms at 44.1 kHz) halves PDMA IRQs
 * (10.8 -> 5.4/s) and lets dark-screen playback pace at ~4 Hz while keeping
 * lit-screen latency snappy; falls back to 4096 / 16384 if refused. */
#define M6_PERIOD_FRAMES 8192
#define M6_BUFFER_FRAMES 32768
#define M6_PERIOD_FALLBACK 4096
#define M6_BUFFER_FALLBACK 16384

/* Subset of the Linux 3.18 sound/asound.h ABI. The kernel encodes this
 * structure's size into the ioctl request, so every field must match exactly. */
#define M6_MASK_BITS 256
#define M6_MASK_WORDS (M6_MASK_BITS / 32)

struct m6_mask {
    unsigned int bits[M6_MASK_WORDS];
};

struct m6_interval {
    unsigned int min, max;
    unsigned int openmin:1, openmax:1, integer:1, empty:1;
};

struct m6_hw_params {
    unsigned int flags;
    struct m6_mask masks[3];        /* ACCESS..SUBFORMAT */
    struct m6_mask mres[5];
    struct m6_interval intervals[12]; /* SAMPLE_BITS(8)..TICK_TIME(19) */
    struct m6_interval ires[9];
    unsigned int rmask, cmask, info, msbits, rate_num, rate_den;
    unsigned long fifo_size;
    unsigned char reserved[64];
};

struct m6_sw_params {
    int tstamp_mode;
    unsigned int period_step, sleep_min;
    unsigned long avail_min, xfer_align, start_threshold, stop_threshold,
                  silence_threshold, silence_size, boundary;
    unsigned char reserved[64];
};

struct m6_xferi {
    long result;
    const void *buf;
    unsigned long frames;
};
struct m6_sync_ptr {
    uint32_t flags;
    union { struct { int32_t state, pad; uint32_t hw_ptr; } status; uint8_t raw[64]; } s;
    union { struct { uint32_t appl_ptr, avail_min; } control; uint8_t raw[64]; } c;
};
struct m6_channel_info { uint32_t channel, offset, first, step; };
_Static_assert(sizeof(struct m6_hw_params) == 604 &&
               sizeof(struct m6_sw_params) == 104 &&
               sizeof(struct m6_sync_ptr) == 132 &&
               sizeof(struct m6_channel_info) == 16, "M6 AArch32 PCM ABI");

#define M6_IOCTL_HW_REFINE     _IOWR('A', 0x10, struct m6_hw_params)
#define M6_IOCTL_HW_PARAMS     _IOWR('A', 0x11, struct m6_hw_params)
#define M6_IOCTL_SW_PARAMS     _IOWR('A', 0x13, struct m6_sw_params)
#define M6_IOCTL_HW_FREE       _IO('A', 0x12)
#define M6_IOCTL_SYNC_PTR      _IOWR('A', 0x23, struct m6_sync_ptr)
#define M6_IOCTL_CHANNEL_INFO  _IOR('A', 0x32, struct m6_channel_info)
#define M6_IOCTL_WRITEI        _IOW('A', 0x50, struct m6_xferi)
#define M6_IOCTL_PREPARE       _IO('A', 0x40)
#define M6_IOCTL_START         _IO('A', 0x42)
#define M6_IOCTL_DROP          _IO('A', 0x43)
_Static_assert(sizeof(struct m6_xferi) == 12 &&
               M6_IOCTL_WRITEI == 0x400c4150, "M6 ARM32 WRITEI ABI");
#define M6_SYNC_HWSYNC         1u
#define M6_SYNC_READ_APPL      2u
#define M6_SYNC_READ_AVAIL     4u
#define M6_STATE_PREPARED      2
#define M6_STATE_RUNNING       3
#define M6_STATE_XRUN          4

#define M6_MASK_ACCESS      0   /* verified against the kernel: word 1 of the reply */
#define M6_MASK_FORMAT      1   /* word 9 of the reply */
#define M6_MASK_CHANNELS    2   /* param 10 - SAMPLE_BITS 8 */
#define M6_MASK_RATE        3   /* param 11 - SAMPLE_BITS 8 */
#define M6_MASK_PERIOD_SIZE 5   /* param 13 - SAMPLE_BITS 8 */
#define M6_MASK_PERIODS     7   /* param 15 - SAMPLE_BITS 8 */
#define M6_MASK_BUFFER_SIZE 9   /* BUFFER_SIZE param 17 - SAMPLE_BITS 8; 10 is bytes */
#define M6_FIRST_INTERVAL   0   /* the two constants above are already array indices */
#define M6_FMT_S16_LE       2
#define M6_ACCESS_MMAP_INTERLEAVED 0
#define M6_ACCESS_RW_INTERLEAVED   3   /* Linux 3.18 asound.h, mask bit 0x8 */

static void m6_mask_set(struct m6_mask *m, unsigned int bit)
{
    m->bits[bit / 32] |= 1u << (bit % 32);
}

static int dsp_fd = -1;
/* The driver's only 2-channel access mode is MMAP_INTERLEAVED (acc bit 0). */
static void *ring = MAP_FAILED;
static size_t ring_length;
static unsigned int stream_rate;
static unsigned int period_frames;
static unsigned int buffer_frames, boundary;

static const uint8_t *pending_addr;
static size_t pending_size;
static bool active, started, draining, first_chunk, in_callback, need_reprepare;
static pthread_mutex_t pcm_mtx;
static pthread_cond_t pcm_cond = PTHREAD_COND_INITIALIZER;
static unsigned int xruns;
static unsigned long frames_written;
/* What actually leaves us, not what we asked ALSA to play: the peak of the
 * samples copied into the ring, sampled every 16th frame so the cost stays
 * invisible, with the time it was last updated so a stale value cannot be
 * mistaken for current audio. */
static volatile int pcm_peak;
static volatile long long pcm_peak_ms;
static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}
static int m6_amp_state = -1;
static void m6_amp_power(bool on)
{
    int want = on ? 1 : 0;
    if (m6_amp_state == want)
        return;
    static const struct m6_mixer_item on_item  = { "DAC_AMP_POWER_TEST", "On" };
    static const struct m6_mixer_item off_item = { "DAC_AMP_POWER_TEST", "Off" };
    m6_mixer_apply(on ? &on_item : &off_item, 1);
    m6_amp_state = want;
}
int m6_pcm_peak_get(int *age_ms)
{
    int peak = pcm_peak;
    long long t = pcm_peak_ms;
    if (age_ms) *age_ms = t ? (int)(mono_ms() - t) : -1;
    return peak;
}
/* The last chunk as it was handed to the ring, for a dump that can be read
 * on the host: "is the tone in the bytes we write" has to be answerable
 * without guessing from registers. */
static uint8_t dump_buf[16384];
static size_t dump_len;
/* Bluetooth audio tap: the writer thread hands the finished chunk here on its
 * way to the card, so an A2DP source can play the same samples the DAC gets.
 * Non-blocking by construction -- the audio thread must never wait on a reader,
 * so a missing reader or a full pipe drops the chunk instead of stalling.
 * Cached so the common case is one atomic load, not an open() per period.
 *
 * A reader that disappears kills the process with SIGPIPE by default; this
 * player died that way once. Block the signal for the duration of the write
 * instead of blocking it process-wide, so nothing else here is affected. */
#define M6_BT_TAP_FIFO "/usr/data/m6-bt-pcm"
#define M6_BT_TAP_RETRY_MS 1000   /* a missing reader, not a per-period syscall */
static int bt_tap_fd = -1;
static int bt_tap_tried;
static long bt_tap_retry_at;
static uint64_t bt_resamp_phase;
static int16_t bt_resamp_prev[2];
static unsigned int bt_resamp_rate;
/* Observability: there is no gdb on this device, so the only way to see what
 * this function does is to let it leave a trace behind. Updated on the audio
 * thread, read by anyone through /usr/data/m6-tap-state. */
extern void sl_log(const char *fmt, ...);
static void m6_tap_state(const char *what, long a, long b)
{
    static int told;
    bool milestone = strcmp(what, "opened") == 0 || strcmp(what, "lost-reader") == 0;
    if (!milestone && told >= 3) return;   /* once it works, say so once */
    told++;
    sl_log("bt-tap: %s calls=%ld fd=%d errno=%ld bytes=%ld", what, a, bt_tap_fd, b, (long)0);
}

static void m6_pcm_bt_tap(const void *p, size_t len)
{
    /* Zero syscalls when Bluetooth is off or failed: never probe or open the
     * FIFO during wired-only playback, and close any lingering descriptor as
     * soon as Bluetooth shuts down. */
    enum m6_bt_state bt = m6_bt_get();
    if (bt == M6_BT_OFF || bt == M6_BT_FAILED)
    {
        if (bt_tap_fd >= 0)
        {
            close(bt_tap_fd);
            bt_tap_fd = -1;
        }
        bt_tap_tried = 0;
        bt_tap_retry_at = 0;
        bt_resamp_phase = 0;
        bt_resamp_rate = 0;
        return;
    }

    static long calls;
    calls++;
    if (!bt_tap_tried)
    {
        long now = mono_ms();
        if (now < bt_tap_retry_at) return;
        bt_tap_fd = openat(AT_FDCWD, M6_BT_TAP_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        int open_errno = errno;
        /* ENXIO: the FIFO exists but the stack is not reading yet. Retry on a
         * wall-clock interval, not once per period: a closed tap used to cost
         * an openat() 40+ times a second for the whole session. */
        bt_tap_tried = (bt_tap_fd >= 0);
        if (!bt_tap_tried) bt_tap_retry_at = now + M6_BT_TAP_RETRY_MS;
        m6_tap_state(bt_tap_fd >= 0 ? "opened" : "open-failed", calls, (long)open_errno);
    }
    if (bt_tap_fd < 0) return;

    /* A2DP SBC negotiates 44100 Hz; if Rockbox is playing a 48 kHz (or other
     * non-44.1 kHz) track natively to the ES9018, linearly resample to 44100 Hz
     * for the Bluetooth tap so pitch stays accurate and the FIFO never overflows. */
    int16_t resamp_buf[4096 * 2];
    const uint8_t *src = (const uint8_t *)p;
    size_t rem = len - (len % M6_FRAME_BYTES);
    if (stream_rate && stream_rate != 44100u && rem >= M6_FRAME_BYTES)
    {
        if (bt_resamp_rate != stream_rate)
        {
            bt_resamp_rate = stream_rate;
            bt_resamp_phase = 0;
            bt_resamp_prev[0] = bt_resamp_prev[1] = 0;
        }
        const int16_t *in = (const int16_t *)src;
        unsigned int in_frames = (unsigned int)(rem / M6_FRAME_BYTES);
        uint64_t step = ((uint64_t)stream_rate << 16) / 44100u;
        unsigned int out_frames = 0;
        uint64_t limit = (uint64_t)in_frames << 16;
        while (bt_resamp_phase < limit && out_frames < 4096u)
        {
            unsigned int idx = (unsigned int)(bt_resamp_phase >> 16);
            int32_t frac = (int32_t)(bt_resamp_phase & 0xffffu);
            int32_t l0 = idx == 0 ? bt_resamp_prev[0] : in[(idx - 1u) * 2u];
            int32_t r0 = idx == 0 ? bt_resamp_prev[1] : in[(idx - 1u) * 2u + 1u];
            int32_t l1 = in[idx * 2u];
            int32_t r1 = in[idx * 2u + 1u];
            resamp_buf[out_frames * 2u]     = (int16_t)(l0 + (((l1 - l0) * frac) >> 16));
            resamp_buf[out_frames * 2u + 1] = (int16_t)(r0 + (((r1 - r0) * frac) >> 16));
            out_frames++;
            bt_resamp_phase += step;
        }
        bt_resamp_phase -= limit;
        bt_resamp_prev[0] = in[(in_frames - 1u) * 2u];
        bt_resamp_prev[1] = in[(in_frames - 1u) * 2u + 1u];
        src = (const uint8_t *)resamp_buf;
        rem = (size_t)out_frames * M6_FRAME_BYTES;
    }

    sigset_t pipe_set, old_set;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set);

    /* Write in atomic PIPE_BUF-bounded, frame-aligned chunks (<= 4096 bytes,
     * multiple of M6_FRAME_BYTES=4) so a partial write can never split an
     * S16 stereo frame across the FIFO.  On EAGAIN (pipe full), drop the rest
     * of this period immediately so the audio thread never stalls. */
    int lost = 0;
    int w_errno = 0;
    ssize_t last_w = 0;
    while (rem > 0)
    {
        size_t chunk = rem > 4096 ? 4096 : rem;
        ssize_t w = write(bt_tap_fd, src, chunk);
        w_errno = errno;
        last_w = w;
        if (w < 0)
        {
            if (w_errno == EPIPE || w_errno == ENXIO)
                lost = 1;
            break;
        }
        if ((size_t)w < chunk)
            break;
        src += chunk;
        rem -= chunk;
    }

    m6_tap_state(last_w < 0 ? (w_errno == EAGAIN ? "overrun" : "write-failed") : "wrote",
                 calls, last_w < 0 ? (long)w_errno : (long)len);

    if (lost)
    {
        close(bt_tap_fd);
        bt_tap_fd = -1;
        bt_tap_tried = 0;      /* a reader that comes back re-arms the tap */
        bt_tap_retry_at = mono_ms() + M6_BT_TAP_RETRY_MS;
        m6_tap_state("lost-reader", calls, (long)w_errno);
    }

    sigpending(&pipe_set);
    if (sigismember(&pipe_set, SIGPIPE) == 1)
        sigwaitinfo(&pipe_set, NULL);   /* consume it; it must not fire on unblock */
    pthread_sigmask(SIG_SETMASK, &old_set, NULL);
}

int m6_pcm_dump(const char *path)
{
    size_t n = dump_len;
    if (!n) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -2;
    size_t w = fwrite(dump_buf, 1, n, f);
    fclose(f);
    return (int)w;
}

static int m6_pcm_diag_on(void)
{
    static int on = -1;
    if (on < 0)
        on = (getenv("M6_CMD") != NULL || getenv("M6_CANDIDATE") != NULL) ? 1 : 0;
    return on;
}

static void pcm_peak_scan(const uint8_t *p, unsigned int frames)
{
    const int16_t *s = (const int16_t *)p;
    int peak = pcm_peak;
    for (unsigned int i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++)
        {
            int v = s[i * 2 + c];
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
    pcm_peak = peak;
    pcm_peak_ms = mono_ms();
}
static const char *playback_dev = M6_PCM_DEVICE;

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int m6_open(const char *path)
{
    /* Power up the ES9018Q2C DAC/headphone amp rail before opening PCM. */
    m6_amp_power(true);

    /* Rockbox's open() rewrites /dev/... to the card root; the PCM node is
       outside it, so go straight to the kernel with openat(). */
    int fd = openat(AT_FDCWD, path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;

    static const unsigned int geom[2][2] = {
        { M6_PERIOD_FRAMES,   M6_BUFFER_FRAMES },
        { M6_PERIOD_FALLBACK, M6_BUFFER_FALLBACK },
    };
    struct m6_hw_params p;
    bool params_ok = false;
    for (int g = 0; g < 2 && !params_ok; g++)
    {
        /* Ask for the whole closed range so the kernel fills in what it can do;
         * a zeroed struct is an empty range and comes back EINVAL. */
        memset(&p, 0xff, sizeof p);
        for (int i = 0; i < 12; i++)
        {
            p.intervals[i].min = 0;
            p.intervals[i].max = 0xffffffffu;
            p.intervals[i].openmin = p.intervals[i].openmax = 0;
            p.intervals[i].integer = p.intervals[i].empty = 0;
        }
        p.flags = p.cmask = p.info = p.msbits = p.rate_num = p.rate_den = p.fifo_size = 0;
        memset(p.reserved, 0, sizeof p.reserved);

        if (ioctl(fd, M6_IOCTL_HW_REFINE, &p) < 0)
        {
            fprintf(stderr, "M6 pcm: HW_REFINE failed: %d\n", errno);
            goto fail;
        }

        /* Keep only what the writer thread emits; everything else stays open. */
        memset(p.masks[M6_MASK_FORMAT].bits, 0, sizeof p.masks[M6_MASK_FORMAT].bits);
        memset(p.masks[M6_MASK_ACCESS].bits, 0, sizeof p.masks[M6_MASK_ACCESS].bits);
        m6_mask_set(&p.masks[M6_MASK_FORMAT], M6_FMT_S16_LE);
        m6_mask_set(&p.masks[M6_MASK_ACCESS], M6_ACCESS_MMAP_INTERLEAVED);
        p.intervals[M6_MASK_PERIOD_SIZE].min = geom[g][0];
        p.intervals[M6_MASK_PERIOD_SIZE].max = geom[g][0];
        p.intervals[M6_MASK_BUFFER_SIZE].min = geom[g][1];
        p.intervals[M6_MASK_BUFFER_SIZE].max = geom[g][1];
        p.intervals[M6_MASK_BUFFER_SIZE + 1].min = geom[g][1] * M6_FRAME_BYTES;
        p.intervals[M6_MASK_BUFFER_SIZE + 1].max = geom[g][1] * M6_FRAME_BYTES;

        if (ioctl(fd, M6_IOCTL_HW_PARAMS, &p) == 0)
            params_ok = true;
    }
    if (!params_ok)
    {
        fprintf(stderr, "M6 pcm: HW_PARAMS failed: %d\n", errno);
        goto fail;
    }

    stream_rate = p.intervals[M6_MASK_RATE].min;
    period_frames = p.intervals[M6_MASK_PERIOD_SIZE].min;
    buffer_frames = p.intervals[M6_MASK_BUFFER_SIZE].min;
    if ((p.info & 3) != 3 || p.masks[M6_MASK_ACCESS].bits[0] != 1 ||  /* MMAP_INTERLEAVED */
        p.intervals[M6_MASK_CHANNELS].min != 2 ||
        p.intervals[M6_MASK_CHANNELS].max != 2 ||
        !stream_rate || stream_rate != pcm_sampr || !period_frames ||
        buffer_frames < 4 * period_frames || buffer_frames > 65536 ||
        p.intervals[10].min != buffer_frames * M6_FRAME_BYTES)
    {
        fprintf(stderr, "M6 pcm: unsupported layout rate=%u requested=%lu period=%u buffer=%u bytes=%u\n",
                stream_rate, pcm_sampr, period_frames, buffer_frames, p.intervals[10].min);
        goto fail;
    }
    for (unsigned int i = 0; i < M6_CHANNELS; i++)
    {
        struct m6_channel_info ch = { .channel = i };
        if (ioctl(fd, M6_IOCTL_CHANNEL_INFO, &ch) < 0 ||
            ch.offset || ch.first != i * 16 || ch.step != 32)
        {
            fprintf(stderr, "M6 pcm: unsupported channel layout\n");
            goto fail;
        }
    }
    struct m6_sw_params sw = {0};
    sw.period_step = 1;
    sw.start_threshold = 2 * period_frames;
    sw.stop_threshold = 0xffffffffu;
    sw.avail_min = 1;
    sw.xfer_align = 1;
    if (ioctl(fd, M6_IOCTL_SW_PARAMS, &sw) < 0)
        goto fail;
    boundary = sw.boundary;
    if (!boundary || boundary < buffer_frames || boundary % buffer_frames)
        goto fail;
    if (ioctl(fd, M6_IOCTL_SW_PARAMS, &sw) < 0 || sw.boundary != boundary)
        goto fail;

    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0)
        goto fail;
    ring_length = ((size_t)buffer_frames * M6_FRAME_BYTES + page - 1) / page * page;
    ring = mmap(NULL, ring_length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (ring == MAP_FAILED)
    {
        fprintf(stderr, "M6 pcm: mmap failed: %d\n", errno);
        goto fail;
    }

    return fd;
fail:
    if (ring != MAP_FAILED)
    {
        munmap(ring, ring_length);
        ring = MAP_FAILED;
    }
    close(fd);
    return -1;
}

static int m6_sync(struct m6_sync_ptr *s, unsigned int flags)
{
    s->flags = flags;
    return ioctl(dsp_fd, M6_IOCTL_SYNC_PTR, s);
}

/* Why the last DMA stop came in: Rockbox stops the stream itself when the
 * track ends, and that stop must not be logged as a stream fault. */
#define M6_DMSTOP_NONE          0
#define M6_DMSTOP_SOURCE_ENDED  1
#define M6_DMSTOP_OTHER         2
static int dma_stop_reason = M6_DMSTOP_NONE;

static int m6_queued(const struct m6_sync_ptr *s, unsigned int *queued)
{
    uint32_t hw = s->s.status.hw_ptr, appl = s->c.control.appl_ptr;
    if (hw >= boundary || appl >= boundary)
        return -1;
    uint32_t q = ((uint64_t)appl + boundary - hw) % boundary;
    if (q > buffer_frames)
        return -1;
    *queued = q;
    return 0;
}

/* Hardware ran past the application pointer.  Only a deficit inside the
 * last two seconds is a normal underrun; anything else is a dead stream. */
static int m6_underrun(const struct m6_sync_ptr *s)
{
    uint32_t hw = s->s.status.hw_ptr, appl = s->c.control.appl_ptr;
    if (!boundary || !stream_rate || hw >= boundary || appl >= boundary ||
        s->s.status.state != M6_STATE_RUNNING)
        return 0;
    uint64_t behind = ((uint64_t)hw + boundary - appl) % boundary;
    return behind > 0 && behind <= (uint64_t)stream_rate * 2;
}

/* Two rearms without five seconds of fresh audio is a storm, not a stall. */
static unsigned rearm_streak;
static unsigned long rearm_frames;
static unsigned long drain_ms;

static void m6_release_audio_locked(void)
{
    if (dsp_fd >= 0)
    {
        ioctl(dsp_fd, M6_IOCTL_DROP, 0);
        if (ring != MAP_FAILED && ring_length)
            munmap(ring, ring_length);
        ring = MAP_FAILED;
        ring_length = 0;
        ioctl(dsp_fd, M6_IOCTL_HW_FREE, 0);
        close(dsp_fd);
        dsp_fd = -1;
        started = false;
        fprintf(stderr, "M6 pcm: idle release (ES9018 shutdown)\n");
    }
    m6_amp_power(false);
}

static void m6_wait_cond_ms(long ms)
{
    if (ms < 1) ms = 1;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
    {
        ts.tv_sec += ms / 1000;
        ts.tv_nsec += (ms % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L)
        {
            ts.tv_sec += 1;
            ts.tv_nsec -= 1000000000L;
        }
        pcm_play_lock();
        if (active && !draining && !need_reprepare)
            pthread_cond_timedwait(&pcm_cond, &pcm_mtx, &ts);
        pcm_play_unlock();
    }
    else
        sleep_ms(ms);
}

static volatile int sleep_close_req;

bool m6_pcm_sleep_close(void)
{
    pcm_play_lock();
    __atomic_store_n(&sleep_close_req, 0, __ATOMIC_RELEASE);
    bool closed = false;
    if (!active && !draining && (dsp_fd >= 0 || m6_amp_state != 0))
    {
        m6_release_audio_locked();
        closed = true;
    }
    pcm_play_unlock();
    return closed;
}

/* Non-blocking request for the writer thread to power down ES9018Q2C/PCM once
 * idle: avoids blocking the UI thread on pcm_mtx or ALSA mixer ioctls when
 * entering dark screen. */
void m6_pcm_sleep_close_async(void)
{
    __atomic_store_n(&sleep_close_req, 1, __ATOMIC_RELEASE);
    if (pthread_mutex_trylock(&pcm_mtx) == 0)
    {
        pthread_cond_signal(&pcm_cond);
        pthread_mutex_unlock(&pcm_mtx);
    }
}

static bool bt_pacing;
static int64_t bt_t0_ns;
static uint64_t bt_paced_frames;
static unsigned int bt_paced_rate;

static void *writer_thread(void *arg)
{
    pthread_setname_np(pthread_self(), "m6pcm");   /* /proc/<tid>/comm, for attribution */
    (void)arg;
    for (;;)
    {
        pcm_play_lock();
        while (!active && !draining)
        {
            bt_pacing = false;
            if (__atomic_exchange_n(&sleep_close_req, 0, __ATOMIC_ACQ_REL))
            {
                if (dsp_fd >= 0 || m6_amp_state != 0)
                    m6_release_audio_locked();
            }
            if (dsp_fd >= 0)
            {
                struct timespec ts;
                if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
                {
                    /* Keep ES9018Q2C warm for 15 s while screen is lit so UI
                     * clicks never clip or cycle the DAC rail; drop to 3 s as
                     * soon as the panel blanks to preserve dark idle draw. */
                    ts.tv_sec += m6_display_is_blanked() ? 3 : 15;
                    int rc = pthread_cond_timedwait(&pcm_cond, &pcm_mtx, &ts);
                    if (rc == ETIMEDOUT && !active && !draining && dsp_fd >= 0)
                        m6_release_audio_locked();
                    continue;
                }
            }
            pthread_cond_wait(&pcm_cond, &pcm_mtx);
        }

        /* Bluetooth-only pacing: while A2DP is streaming, close /dev/snd/pcmC0D0p
         * and power down the ES9018Q2C amp so 148f0000.lpass hardware-suspends
         * (0 PDMA IRQs, no wired DAC/amp current). Pace the FIFO at exact
         * CLOCK_MONOTONIC cadence (~25 Hz) matching m6-bt-a2dp's own clock. */
        if (m6_bt_get() == M6_BT_STREAMING)
        {
            if (dsp_fd >= 0 || m6_amp_state != 0)
                m6_release_audio_locked();
            if (draining)
            {
                draining = false;
                started = false;
                drain_ms = 0;
                bt_pacing = false;
                pcm_play_unlock();
                continue;
            }
            if (need_reprepare)
            {
                need_reprepare = false;
                bt_pacing = false;
            }
            unsigned int rate = (unsigned int)pcm_sampr;
            if (!rate) rate = 44100u;
            stream_rate = rate;
            bool preroll_burst = false;
            unsigned int want_frames = 0;
            if (!bt_pacing || bt_paced_rate != rate)
            {
                bt_pacing = true;
                bt_paced_rate = rate;
                bt_t0_ns = mono_ns();
                bt_paced_frames = 0;
                preroll_burst = true;
                /* 180 ms preroll (> 80 ms BT ring pre-fill) for instant audio
                 * with healthy cushion against Wi-Fi IRQ / UI scheduling jitter. */
                want_frames = (unsigned int)((uint64_t)rate * 180u / 1000u);
            }
            else
            {
                int64_t elapsed = mono_ns() - bt_t0_ns;
                uint64_t due_total = 0;
                if (elapsed > 0)
                {
                    uint64_t sec = (uint64_t)elapsed / 1000000000ULL;
                    uint64_t rem = (uint64_t)elapsed % 1000000000ULL;
                    due_total = sec * rate + (rem * rate) / 1000000000ULL;
                }
                if (due_total > bt_paced_frames + rate / 4u)
                {
                    /* Resync after suspend or long stall without bursting */
                    bt_t0_ns = mono_ns();
                    bt_paced_frames = 0;
                    due_total = (uint64_t)rate * 40u / 1000u;
                }
                if (due_total > bt_paced_frames)
                    want_frames = (unsigned int)(due_total - bt_paced_frames);
            }

            unsigned int sent_frames = 0;
            while (active && want_frames > 0)
            {
                if (!pending_size)
                {
                    const void *addr = NULL;
                    size_t size = 0;
                    in_callback = true;
                    bool more = pcm_play_dma_complete_callback(PCM_DMAST_OK, &addr, &size);
                    in_callback = false;
                    dma_stop_reason = more ? M6_DMSTOP_NONE : M6_DMSTOP_SOURCE_ENDED;
                    if (more && active && addr && size && !(size % M6_FRAME_BYTES))
                    {
                        pending_addr = addr;
                        pending_size = size;
                    }
                    else
                    {
                        if (more && active)
                            pcm_play_stop_int();
                        break;
                    }
                }
                unsigned int n = (unsigned int)(pending_size / M6_FRAME_BYTES);
                if (n > want_frames) n = want_frames;
                if (n > 1024u) n = 1024u; /* <= PIPE_BUF and inside m6_pcm_bt_tap resamp_buf */
                if (m6_pcm_diag_on())
                {
                    pcm_peak_scan(pending_addr, n);
                    size_t bytes = (size_t)n * M6_FRAME_BYTES;
                    if (bytes > sizeof(dump_buf)) bytes = sizeof(dump_buf);
                    memcpy(dump_buf, pending_addr, bytes);
                    dump_len = bytes;
                }
                m6_pcm_bt_tap(pending_addr, (size_t)n * M6_FRAME_BYTES);
                frames_written += n;
                pending_addr += (size_t)n * M6_FRAME_BYTES;
                pending_size -= (size_t)n * M6_FRAME_BYTES;
                want_frames -= n;
                sent_frames += n;
                if (!pending_size)
                {
                    if (first_chunk)
                        first_chunk = false;
                    else
                        pcm_play_dma_status_callback(PCM_DMAST_STARTED);
                }
            }
            if (!preroll_burst)
                bt_paced_frames += sent_frames;
            pcm_play_unlock();
            m6_wait_cond_ms(20);
            continue;
        }

        bt_pacing = false;

        if (dsp_fd < 0)
        {
            const char *dev = playback_dev;
            if (!dev || dev[0] != '/')
                dev = M6_PCM_DEVICE;
            /* Open ES9018Q2C (~230 ms kernel power-up) on m6pcm without
             * holding pcm_mtx so UI sfx_play() / transport never stalls. */
            pcm_play_unlock();
            int fd = m6_open(dev);
            int open_errno = errno;
            pcm_play_lock();
            if (fd < 0)
            {
                fprintf(stderr, "M6 pcm: open \"%s\" -> fd=%d errno=%d\n", dev, fd, open_errno);
                if (active) pcm_play_stop_int();
                draining = started = need_reprepare = false;
                pcm_play_unlock();
                sleep_ms(20);
                continue;
            }
            dsp_fd = fd;
            if (!active && !draining)
            {
                need_reprepare = false;
                pcm_play_unlock();
                continue;
            }
            need_reprepare = true;
        }

        if (need_reprepare)
        {
            need_reprepare = false;
            started = false;
            ioctl(dsp_fd, M6_IOCTL_DROP, 0);
            if (ioctl(dsp_fd, M6_IOCTL_PREPARE, 0) < 0)
            {
                fprintf(stderr, "M6 pcm: PREPARE failed: %d\n", errno);
                if (active) pcm_play_stop_int();
                draining = false;
                pcm_play_unlock();
                continue;
            }
        }

        struct m6_sync_ptr s = {0};
        unsigned int queued = 0;
        int sync_rc = m6_sync(&s, M6_SYNC_HWSYNC | M6_SYNC_READ_APPL | M6_SYNC_READ_AVAIL);
        if (sync_rc < 0 ||
            m6_queued(&s, &queued) < 0 ||
            (s.s.status.state != M6_STATE_PREPARED &&
             s.s.status.state != M6_STATE_RUNNING))
        {
            /* Ending a track costs one idle ioctl that fails on a stopped
             * stream; nothing was dropped, so this is not an XRUN. */
            if (!draining) xruns++;
            /* The application pointer fell behind a still-running hardware
             * pointer: an underrun, not a dead stream.  Re-arm the same fd
             * and let the writer refill; ending the track here is what made
             * a 0.6 s scheduling stall silence the rest of the song. */
            if (!draining && sync_rc == 0 && active && m6_underrun(&s) &&
                rearm_streak < 2 &&
                ioctl(dsp_fd, M6_IOCTL_DROP, 0) == 0 &&
                ioctl(dsp_fd, M6_IOCTL_PREPARE, 0) == 0)
            {
                if (frames_written - rearm_frames > (unsigned long)stream_rate * 5)
                    rearm_streak = 0;
                rearm_streak++;
                rearm_frames = frames_written;
                started = false;
                fprintf(stderr, "M6 pcm: underrun rearm state=%d hw=%u appl=%u frames=%lu streak=%u\n",
                        s.s.status.state, s.s.status.hw_ptr,
                        s.c.control.appl_ptr, frames_written, rearm_streak);
                pcm_play_unlock();
                continue;
            }
            if (!draining && dma_stop_reason != M6_DMSTOP_SOURCE_ENDED)
                fprintf(stderr, "M6 pcm: stream error state=%d errno=%d draining=%d active=%d pending=%zu frames=%lu hw=%u appl=%u boundary=%u\n",
                        s.s.status.state, errno, draining, active, pending_size, frames_written,
                        s.s.status.hw_ptr, s.c.control.appl_ptr, boundary);
            if (active) pcm_play_stop_int();
            draining = false;
            ioctl(dsp_fd, M6_IOCTL_DROP, 0);
            pcm_play_unlock();
            continue;
        }

        if (draining)
        {
            /* let the device play out what is already queued, then drop */
            if (!queued)
            {
                draining = false;
                started = false;
                drain_ms = 0;
                ioctl(dsp_fd, M6_IOCTL_DROP, 0);
            }
            else if (!started)
            {
                /* A source shorter than the start threshold would otherwise
                 * sit in PREPARED and never be heard. */
                if (ioctl(dsp_fd, M6_IOCTL_START, 0) == 0)
                    started = true;
                else
                {
                    fprintf(stderr, "M6 pcm: drain START failed errno=%d\n", errno);
                    draining = false;
                    started = false;
                    ioctl(dsp_fd, M6_IOCTL_DROP, 0);
                }
            }
            else if (drain_ms && mono_ms() - drain_ms > 1000)
            {
                fprintf(stderr, "M6 pcm: drain watchdog\n");
                draining = false;
                started = false;
                ioctl(dsp_fd, M6_IOCTL_DROP, 0);
            }
            pcm_play_unlock();
            if (queued) sleep_ms(1);
            continue;
        }

        bool dark = m6_display_is_blanked() != 0;
        /* While lit, keep target near ~2.25 periods (~418 ms at 8192/44.1k) so
         * software volume changes feel snappy. While dark, fill 7/8 of the
         * 32768-frame ring (~650 ms) and pace at ~4 Hz with 2 full periods
         * (~371 ms) of hardware XRUN headroom. */
        unsigned int target = dark ? (buffer_frames * 7u / 8u)
                                   : (2u * period_frames + period_frames / 4u);
        if (target > buffer_frames - period_frames / 4u)
            target = buffer_frames * 7u / 8u;
        bool copied = false;
        if (queued < target)
        {
            if (!pending_size)
            {
                const void *addr = NULL;
                size_t size = 0;
                in_callback = true;
                bool more = pcm_play_dma_complete_callback(PCM_DMAST_OK, &addr, &size);
                in_callback = false;
                if (!more)
                {
                    dma_stop_reason = M6_DMSTOP_SOURCE_ENDED;
                }
                else
                    dma_stop_reason = M6_DMSTOP_NONE;
                if (more && active && addr && size && !(size % M6_FRAME_BYTES))
                {
                    pending_addr = addr;
                    pending_size = size;
                }
                else if (more && active)
                    pcm_play_stop_int();
            }
            if (active && pending_size)
            {
                unsigned int n = pending_size / M6_FRAME_BYTES;
                unsigned int avail = target - queued;
                if (n > avail) n = avail;
                unsigned int pos = s.c.control.appl_ptr % buffer_frames;
                if (n > buffer_frames - pos)
                    n = buffer_frames - pos;
                /* Mute wired DAC output while an A2DP stream is open so audio
                 * routes exclusively to Bluetooth, while keeping the ALSA DMA
                 * clock running at 44.1 kHz.  Disconnecting restores wired
                 * output on the very next period with no stream restart. */
                if (m6_bt_get() == M6_BT_STREAMING)
                    memset((uint8_t *)ring + (size_t)pos * M6_FRAME_BYTES,
                           0, (size_t)n * M6_FRAME_BYTES);
                else
                    memcpy((uint8_t *)ring + (size_t)pos * M6_FRAME_BYTES,
                           pending_addr, (size_t)n * M6_FRAME_BYTES);
                if (m6_pcm_diag_on())
                {
                    pcm_peak_scan(pending_addr, n);
                    size_t bytes = (size_t)n * M6_FRAME_BYTES;
                    if (bytes > sizeof(dump_buf)) bytes = sizeof(dump_buf);
                    memcpy(dump_buf, pending_addr, bytes);
                    dump_len = bytes;
                }
                m6_pcm_bt_tap(pending_addr, (size_t)n * M6_FRAME_BYTES);
                __atomic_thread_fence(__ATOMIC_RELEASE);
                s.c.control.appl_ptr = ((uint64_t)s.c.control.appl_ptr + n) % boundary;
                if (m6_sync(&s, M6_SYNC_READ_AVAIL) < 0)
                {
                    xruns++;
                    pcm_play_stop_int();
                }
                else
                {
                    frames_written += n;
                    pending_addr += (size_t)n * M6_FRAME_BYTES;
                    pending_size -= (size_t)n * M6_FRAME_BYTES;
                    queued += n;
                    copied = true;
                    if (!pending_size)
                    {
                        if (first_chunk)
                            first_chunk = false;
                        else
                            pcm_play_dma_status_callback(PCM_DMAST_STARTED);
                    }
                }
            }
        }
        if (active && !started && queued >= 2 * period_frames)
        {
            if (ioctl(dsp_fd, M6_IOCTL_START, 0) == 0)
            {
                started = true;
            }
            else
            {
                fprintf(stderr, "M6 pcm: START failed: %d\n", errno);
                pcm_play_stop_int();
                draining = false;
                started = false;
                drain_ms = 0;
                pcm_play_unlock();
                continue;
            }
        }
        pcm_play_unlock();
#ifdef M6_TEST_XRUN
        {
            static bool injected;
            if (!injected && frames_written >= 441000)
            {
                injected = true;
                fprintf(stderr, "M6 pcm: TEST injecting 850ms starvation\n");
                sleep_ms(850);
            }
        }
#endif
        if (queued >= target && stream_rate)
        {
            /* Keep >=2 periods (~371 ms at 8192/44.1k) of hardware headroom in
             * the dark (~4 Hz wakeups, -66% vs 85 ms) and >=1.25 periods while
             * lit (~85 ms wakeups). Wait on pcm_cond so skip/stop wake instantly. */
            unsigned int floor_frames = dark ? (2u * period_frames)
                                             : (period_frames + period_frames / 4u);
            unsigned int margin = queued > floor_frames ? queued - floor_frames : 0;
            long ms = (long)((uint64_t)margin * 1000u / stream_rate);
            long max_sleep = dark ? 250 : 85;
            if (ms > max_sleep) ms = max_sleep;
            if (ms < 1) ms = 1;
            m6_wait_cond_ms(ms);
        }
        else if (!copied)
            sleep_ms(1);
    }
    return NULL;
}

void pcm_alsa_set_playback_device(const char *device)
{
    playback_dev = device;
}

static int writer_started;

/* The card is not always openable when the supervisor starts the player at
 * boot.  Keep the first open attempt in init, but try again when playback
 * actually begins instead of staying silent for the whole session. */
static int m6_start_audio(void)
{
    const char *dev = playback_dev;
    if (!dev || dev[0] != '/')
        dev = M6_PCM_DEVICE;

    if (dsp_fd < 0)
    {
        dsp_fd = m6_open(dev);
        int open_errno = errno;
        if (dsp_fd < 0)
            fprintf(stderr, "M6 pcm: open \"%s\" -> fd=%d errno=%d\n", dev, dsp_fd, open_errno);
    }
    if (writer_started)
        return dsp_fd >= 0 ? 0 : -1;

    pthread_t th;
    if (pthread_create(&th, NULL, writer_thread, NULL) == 0)
    {
        pthread_detach(th);
        writer_started = 1;
        return dsp_fd >= 0 ? 0 : -1;
    }

    logf("M6 pcm: writer thread failed");
    if (dsp_fd >= 0)
    {
        ioctl(dsp_fd, M6_IOCTL_HW_FREE, 0);
        close(dsp_fd);
        dsp_fd = -1;
    }
    return -1;
}

void pcm_play_dma_init(void)
{
    logf("PCM DMA Init");

    audiohw_preinit();

    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&pcm_mtx, &attr);
    pthread_mutexattr_destroy(&attr);

    m6_start_audio(); /* the player runs without audio if this fails */
}

void pcm_play_lock(void) { pthread_mutex_lock(&pcm_mtx); }
void pcm_play_unlock(void) { pthread_mutex_unlock(&pcm_mtx); }

void pcm_dma_apply_settings(void) { }

void pcm_play_dma_start(const void *addr, size_t size)
{
    pcm_play_lock();
    if (!writer_started)
        m6_start_audio();
    if (!writer_started || !addr || !size || (size % M6_FRAME_BYTES))
    {
        pcm_play_unlock();
        return;
    }
    /* Never call m6_open() / DROP / PREPARE on the caller (UI) thread:
     * ES9018Q2C power-up takes ~230 ms in kernel. Let m6pcm prepare it. */
    pending_addr = addr;
    pending_size = size;
    active = first_chunk = true;
    need_reprepare = true;
    draining = started = false;
    drain_ms = 0;
    dma_stop_reason = M6_DMSTOP_NONE;
    pthread_cond_signal(&pcm_cond);
    pcm_play_unlock();
}

void pcm_play_dma_stop(void)
{
    pcm_play_lock();
    fprintf(stderr, "M6 pcm: dma_stop callback=%d active=%d started=%d draining=%d\n",
            in_callback, active, started, draining);
    active = false;
    pending_addr = NULL;
    pending_size = 0;
    if (in_callback)
    {
        draining = true;
        drain_ms = mono_ms();
    }
    else
    {
        draining = started = need_reprepare = false;
        if (dsp_fd >= 0) ioctl(dsp_fd, M6_IOCTL_DROP, 0);
    }
    pthread_cond_signal(&pcm_cond);
    pcm_play_unlock();
}

void pcm_play_dma_postinit(void)
{
    audiohw_postinit();

#ifdef AUDIOHW_NEEDS_INITIAL_UNMUTE
    audiohw_mute(false);
#endif
}

unsigned int pcm_alsa_get_rate(void) { return frames_written ? stream_rate : 0; }
unsigned int pcm_alsa_get_xruns(void) { return xruns; }
