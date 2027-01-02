/* SPDX-License-Identifier: GPL-3.0-only
 * Derived from player/src/hardware/display/m6_decon.c at a58ddc0b0a363408150b06b0f62150d08f34a52d.
 * Experimental LVGL-independent M6 display transport; not yet device-tested.
 * Single owner/thread only. Do not use under stock Android or concurrently with
 * the existing Compas display owner. Keep the original driver unchanged.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "m6_display.h"
#include "m6_decon_abi.h"
#include "m6_pixels.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

static inline void m6_rgb565_to_rgba_row(uint8_t *dst, const uint16_t *src, unsigned count) {
    unsigned col = 0;
#ifdef __ARM_NEON
    const uint8x8_t alpha = vdup_n_u8(255);
    /* Bit-exact 8-op NEON RGB565->RGBA8888 (vshrn + vsri replicates MSBs into
     * LSBs identically to (v<<3)|(v>>2) and (v<<2)|(v>>4)), 2x unrolled for
     * Cortex-A53 dual-issue throughput. */
    for (; col + 16 <= count; col += 16) {
        __builtin_prefetch(src + col + 32, 0, 0);
        uint16x8_t px0 = vld1q_u16(src + col);
        uint16x8_t px1 = vld1q_u16(src + col + 8);
        uint8x8_t r0 = vshrn_n_u16(px0, 8);
        uint8x8_t g0 = vshrn_n_u16(vshlq_n_u16(px0, 5), 8);
        uint8x8_t b0 = vshrn_n_u16(vshlq_n_u16(px0, 11), 8);
        uint8x8_t r1 = vshrn_n_u16(px1, 8);
        uint8x8_t g1 = vshrn_n_u16(vshlq_n_u16(px1, 5), 8);
        uint8x8_t b1 = vshrn_n_u16(vshlq_n_u16(px1, 11), 8);
        uint8x8x4_t rgba0, rgba1;
        rgba0.val[0] = vsri_n_u8(r0, r0, 5);
        rgba0.val[1] = vsri_n_u8(g0, g0, 6);
        rgba0.val[2] = vsri_n_u8(b0, b0, 5);
        rgba0.val[3] = alpha;
        rgba1.val[0] = vsri_n_u8(r1, r1, 5);
        rgba1.val[1] = vsri_n_u8(g1, g1, 6);
        rgba1.val[2] = vsri_n_u8(b1, b1, 5);
        rgba1.val[3] = alpha;
        vst4_u8(dst + col * 4, rgba0);
        vst4_u8(dst + (col + 8) * 4, rgba1);
    }
    for (; col + 8 <= count; col += 8) {
        uint16x8_t px = vld1q_u16(src + col);
        uint8x8_t r8 = vshrn_n_u16(px, 8);
        uint8x8_t g8 = vshrn_n_u16(vshlq_n_u16(px, 5), 8);
        uint8x8_t b8 = vshrn_n_u16(vshlq_n_u16(px, 11), 8);
        uint8x8x4_t rgba;
        rgba.val[0] = vsri_n_u8(r8, r8, 5);
        rgba.val[1] = vsri_n_u8(g8, g8, 6);
        rgba.val[2] = vsri_n_u8(b8, b8, 5);
        rgba.val[3] = alpha;
        vst4_u8(dst + col * 4, rgba);
    }
#endif
    for (; col < count; col++)
        m6_rgb565_rgba(src[col], dst + col * 4);
}

#define W 480
#define H 800
#define BYTES (W*H*4)
struct surface { int fd, handle, fence; uint8_t *pixels; struct m6_dirty dirty; };
struct m6_display {
    pthread_mutex_t lock;
    pthread_cond_t bl_cond;
    pthread_t bl_thread;
    int bl_thread_on, bl_stop, bl_want, bl_busy;
    const uint16_t *fb_base;
    size_t fb_stride;
    int ion, fb, active, failed, blanked, shadow_valid;
    unsigned frames, retired;
    uint8_t *shadow;
    struct surface s[2];
    /* frame pacing, 1 ms buckets to 64: what the panel actually got */
    unsigned hist[64];
    unsigned long long worst_us, last_us;
    /* Where the slow frames go. Wall time inside retire() is the fence wait:
     * if slow frames hold long polls, the display is the one not freeing the
     * buffer; if the polls are short, the stall is somewhere else. */
    unsigned long long retire_us, retire_worst;
    unsigned retire_n, retire_long;      /* long = 2 ms or more */
};

/* The vendor ioctl returns 0 to mean "no fence", not -1, and 0 is a live
 * descriptor in this process (inherited /dev/null). Treat both as "nothing to
 * wait on", and never hand 0 to close(): that would close stdin. A positive
 * descriptor the driver has already reaped is also nothing to wait for. */
static int fence_take(int fd) {
    if (fd <= 0) return -1;
    if (fcntl(fd,F_GETFD)<0) return -1;
    return fd;
}

static int retire_locked(struct surface *s);

/* The timers exist to answer "is the fence wait the frame time?", which it was.
 * Keep them behind a switch so a release build does not pay two clock reads
 * per frame for a question that is already answered. */
static int perf_stats(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("M6_PERF_STATS"); on = (e && *e == '1'); }
    return on;
}

static int retire(struct m6_display *d, struct surface *s) {
    if (s->fence < 0) return 0;
    if (!perf_stats()) return retire_locked(s);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int rc = retire_locked(s);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    /* Signed: tv_nsec alone goes negative when the second rolls over. */
    long long dt = (long long)(t1.tv_sec - t0.tv_sec) * 1000000ll
                 + (long long)(t1.tv_nsec - t0.tv_nsec) / 1000ll;
    if (dt < 0) dt = 0;
    d->retire_us += (unsigned long long)dt;
    d->retire_n++;
    if ((unsigned long long)dt > d->retire_worst) d->retire_worst = (unsigned long long)dt;
    if (dt >= 2000) d->retire_long++;
    return rc;
}

static int retire_locked(struct surface *s) {
    if (perf_stats()) {
        char path[64], name[128];
        snprintf(path, sizeof path, "/proc/self/fd/%d", s->fence);
        ssize_t n = readlink(path, name, sizeof name - 1);
        if (n < 0) {
            /* Fence already reaped by the driver: nothing left to wait for. */
            close(s->fence); s->fence = -1;
            return 0;
        }
        name[n] = 0;
        if (!strstr(name, "sync_fence") && !strstr(name, "sync-file")) {
            fprintf(stderr, "M6 retire unexpected fd=%d name=%s\n", s->fence, name);
            errno = EINVAL; return -1;
        }
    } else if (fcntl(s->fence, F_GETFD) < 0) {
        s->fence = -1;
        return 0;
    }
    struct pollfd p={.fd=s->fence,.events=POLLIN};
    int r; do {r=poll(&p,1,2000);} while(r<0 && errno==EINTR);
    if (r > 0 && (p.revents & POLLNVAL)) {
        s->fence = -1;
        return 0;
    }
    if(r<=0 || !(p.revents&POLLIN) || (p.revents&(POLLERR|POLLNVAL))) {
        fprintf(stderr,"M6 retire failed fd=%d poll=%d revents=%x\n",s->fence,r,p.revents);
        return -1;
    }
    close(s->fence);s->fence=-1;
    return 0;
}

int m6_display_close(struct m6_display *d) {
    if(!d)return 0;
    pthread_mutex_lock(&d->lock);
    if(d->bl_thread_on) {
        d->bl_stop=1;
        pthread_cond_signal(&d->bl_cond);
        pthread_mutex_unlock(&d->lock);
        pthread_join(d->bl_thread,NULL);
        pthread_mutex_lock(&d->lock);
        d->bl_thread_on=0;
    }
    if(d->frames) {
        struct m6_win_config_data off;memset(&off,0,sizeof off);off.fence=off.fd_odma=-1;
        if(ioctl(d->fb,M6_IOCTL_WIN_CONFIG,&off)<0) {perror("M6 disable");d->failed=1;}
        off.fence=fence_take(off.fence);
        if(off.fence>0) {struct surface tmp={.fence=off.fence};{static struct m6_display sink;if(retire(&sink,&tmp)<0){close(off.fence);d->failed=1;}}}
    }
    for(int i=0;i<2;i++) {
        int pending=d->s[i].fence>=0;
        static struct m6_display sink2;
        if(retire(&sink2,&d->s[i])<0 && d->s[i].fence>=0) {close(d->s[i].fence);d->failed=1;}
        else if(pending)++d->retired;
        if(d->s[i].pixels!=MAP_FAILED && munmap(d->s[i].pixels,BYTES)<0)d->failed=1;
        if(d->s[i].fd>=0)close(d->s[i].fd);
        if(d->s[i].handle) {
            struct m6_ion_handle h={.handle=d->s[i].handle};
            if(ioctl(d->ion,M6_ION_IOC_FREE,&h)<0){perror("M6 ION FREE");d->failed=1;}
        }
    }
    if(d->fb>=0)close(d->fb);
    if(d->ion>=0)close(d->ion);
    fprintf(stderr,"M6_DISPLAY_CLOSED frames=%u retired=%u failed=%d\n",d->frames,d->retired,d->failed);
    int result=d->failed?-1:0;
    pthread_mutex_unlock(&d->lock);
    pthread_cond_destroy(&d->bl_cond);
    pthread_mutex_destroy(&d->lock);
    free(d->shadow);free(d);
    return result;
}
static int present_surface(struct m6_display *d, const uint16_t *fb_base, size_t fb_stride) {
    int index=d->active<0?0:1-d->active;
    struct surface *s=&d->s[index];
    /* Wait for the buffer we are about to write into, not for the one we
     * just stopped displaying. With two surfaces `index` is the buffer
     * submitted on the previous frame, so its fence is the only one that
     * matters; blocking on the other one after the submit serialised the
     * wait with the render and cost a measured 9.6 ms every frame.
     * Refusing with EBUSY here also ended the player, which a busy back
     * buffer never deserved. */
    if(s->fence>=0) {if(retire(d,s)<0) return -1;}
    struct m6_dirty *r=&s->dirty;
    if(r->x2>=0) {
        unsigned rw = (unsigned)(r->x2 - r->x1 + 1);
        if (fb_base) {
            for (int y = r->y1; y <= r->y2; y++) {
                m6_rgb565_to_rgba_row(s->pixels + ((size_t)y * W + (size_t)r->x1) * 4,
                                      fb_base + (size_t)y * fb_stride + (size_t)r->x1,
                                      rw);
            }
        } else if (d->shadow) {
            for (int y = r->y1; y <= r->y2; y++) {
                size_t offset = ((size_t)y * W + (size_t)r->x1) * 4;
                memcpy(s->pixels + offset, d->shadow + offset, rw * 4);
            }
        }
    }
    r->x2=-1;
    struct m6_ion_fd sync={.handle=s->handle,.fd=s->fd};
    if(ioctl(d->ion,M6_ION_IOC_SYNC,&sync)<0){perror("M6 ION_SYNC");return -1;}
    struct m6_win_config_data config;memset(&config,0,sizeof config);
    config.fence=config.fd_odma=-1;
    struct m6_win_config *c=&config.config[0];
    c->state=M6_WIN_BUFFER;c->fd_idma[0]=s->fd;c->fd_idma[1]=c->fd_idma[2]=-1;
    c->fence_fd=-1;c->plane_alpha=255;c->blending=M6_BLENDING_NONE;
    c->idma_type=1;c->format=M6_FMT_RGBA_8888;
    c->src=(struct m6_frame){0,0,W,H,W,H};c->dst=c->src;
    if(d->active>=0 && d->s[d->active].fence>=0 &&
       fcntl(d->s[d->active].fence,F_GETFD)<0) {
        close(d->s[d->active].fence);d->s[d->active].fence=-1;
    }
    if(ioctl(d->fb,M6_IOCTL_WIN_CONFIG,&config)<0){
        perror("M6 WIN_CONFIG");
        /* The DECON stops answering when Android's framework is taken down
           around it (m6-hosted-run.sh stops the framework, 2026-12-07:
           "M6 WIN_CONFIG: Bad file descriptor" at frame 191, and EBADF is not
           a fence problem — our fb0 fd was never closed by us). Retrying a
           dead transport every frame only fills the log. Mark the display
           failed and return 0: lcd-m6.c exits the player on any negative
           return, and a dead panel must not take playback with it. The open
           failure still exits, so a missing DECON is reported as before. */
        d->failed=1;
        return 0;   /* the caller treats <0 as "stop the player": frames are all we lose */
    }
    ++d->frames;
    /* A present with no fence returns -1 and cost the player its life once
       (M6, 2026-12-05: "M6 display present: No such file or directory" then
       exit). WIN_CONFIG already succeeded, so the frame is on its way; a
       missing fence only means there is nothing to wait on. Neither case is
       fatal — the same rule the dead-fence path below follows. */
    config.fence=fence_take(config.fence);
    s->fence=config.fence;
    if(d->active>=0) {
        /* The previous surface keeps its fence until it is reused above; no
         * wait here. Only a fence the driver already reaped is closed. */
        if(d->s[d->active].fence>=0 && fcntl(d->s[d->active].fence,F_GETFD)<0) {
            close(d->s[d->active].fence);d->s[d->active].fence=-1;
        }
        ++d->retired;
    }
    d->active=index;
    /* Frame interval histogram, 1 ms buckets up to 64.  Sampled on *every*
     * present: measuring only on the printed frames measured 100-frame gaps,
     * which pinned the whole histogram into the last bucket.  The first
     * interval is dropped because there is no previous present to subtract.
     * Behind M6_PERF_STATS: two clock reads per frame is not a cost a release
     * should carry for a measurement that has already been taken. */
    if(perf_stats())
    {
        struct timespec ts;
        if(clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        {
            unsigned long long now = (unsigned long long)ts.tv_sec * 1000000ull +
                                     (unsigned long long)ts.tv_nsec / 1000ull;
            if(d->last_us != 0)
            {
                unsigned long long dt = now - d->last_us;
                unsigned b = (unsigned)(dt / 1000u);
                if(b > 63u) b = 63u;
                ++d->hist[b];
                if(dt > d->worst_us) d->worst_us = dt;
            }
            d->last_us = now;
        }
    }
    if(d->frames==1 || d->frames%100==0)
    {
        if (!perf_stats())
            fprintf(stderr,"M6_PRESENT frames=%u\n", d->frames);
        else
            fprintf(stderr,"M6_PRESENT frames=%u h<16=%u h16=%u h17=%u h33=%u h50=%u worst_us=%llu retire_avg=%llu retire_worst=%llu retire_long=%u/%u\n",
                d->frames,
                d->hist[1]+d->hist[2]+d->hist[3]+d->hist[5]+d->hist[6]+d->hist[7]+d->hist[8]+
                d->hist[9]+d->hist[10]+d->hist[11]+d->hist[12]+d->hist[13]+d->hist[14]+d->hist[15],
                d->hist[16], d->hist[17], d->hist[33], d->hist[50],
                (unsigned long long)d->worst_us,
                d->retire_n ? d->retire_us / d->retire_n : 0ull,
                d->retire_worst, d->retire_long, d->retire_n);
    }
    return 0;
}
static int present(struct m6_display *d) {
    return present_surface(d, NULL, 0);
}
#define M6_CAPTURE "/run/m6-lcd"
static char capture_path[256];

/* One path for the host to reach into the player: a line on this FIFO either
 * "shot <name>" (awaited by the UI thread, the shadow is the only copy of the
 * glass) or taps/keys, queued and fed back through button_read_device. */
struct m6_cmd m6_pending;
/* 1 = shot requested (cmd 4 or capture_path), 2 = waiting for present. */
volatile int m6_shot;

static int m6_cmd_pipe_enabled(void) {
    static int on = -1;
    if (on < 0)
        on = (getenv("M6_CANDIDATE") != NULL || getenv("M6_CMD") != NULL) ? 1 : 0;
    return on;
}

static int cmd_read(struct m6_cmd *out) {
    if (!m6_cmd_pipe_enabled()) return 0;
    int fd = open(M6_CAPTURE, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    char want[128];
    ssize_t got = read(fd, want, sizeof want - 1);
    close(fd);
    if (got <= 0) return 0;
    want[got] = 0;
    want[strcspn(want, "\n")] = 0;
    char name[64];
    int x, y, code;
    if (sscanf(want, "shot %63[a-zA-Z0-9._-]", name) == 1 &&
        name[0] != '.' && !strstr(name, "..")) {
        snprintf(capture_path, sizeof capture_path, "/run/%s", name);
        out->kind = 4;
        return 1;
    }
    if (!strcmp(want, "tap")) { out->kind = 1; return 1; }
    if (sscanf(want, "tap %d %d", &x, &y) == 2 && x >= 0 && y >= 0 &&
        x < W && y < H) { out->kind = 2; out->x = x; out->y = y; return 1; }
    if (!sscanf(want, "key %x", &code)) return 0;
    static const struct { int code; uint8_t value; } keys[] = {
        { KEY_POWER, 0 }, { KEY_LEFT, 1 }, { KEY_RIGHT, 2 },
        { KEY_UP, 3 }, { KEY_DOWN, 4 },
    };
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++)
        if (keys[i].code == code) { out->kind = 3; out->value = keys[i].value; return 1; }
    return 0;
}

static int capture_write(const uint8_t *p, size_t n) {
    if (!capture_path[0]) return 0;
    FILE *f = fopen(capture_path, "wb");
    if (!f) { fprintf(stderr, "M6_CAPTURE_OPEN_FAILED %s\n", capture_path); capture_path[0] = 0; return 0; }
    size_t wrote = fwrite(p, 1, n, f);
    fclose(f);
    if (wrote != n) { unlink(capture_path); capture_path[0] = 0; return 0; }
    fprintf(stderr, "M6_CAPTURED %s %zu\n", capture_path, n);
    capture_path[0] = 0;
    return 1;
}

static uint8_t *ensure_shadow(struct m6_display *d) {
    if (d->shadow) return d->shadow;
    d->shadow = calloc(1, BYTES);
    if (!d->shadow) return NULL;
    for (int i = 3; i < BYTES; i += 4) d->shadow[i] = 255;
    return d->shadow;
}

static void *m6_blank_worker(void *);

struct m6_display *m6_display_open(void) {
    struct m6_display *d=calloc(1,sizeof *d);if(!d)return NULL;
    pthread_mutex_init(&d->lock,NULL);
    pthread_cond_init(&d->bl_cond,NULL);
    d->ion=d->fb=d->active=-1;
    for(int i=0;i<2;i++) {d->s[i].fd=d->s[i].fence=-1;d->s[i].pixels=MAP_FAILED;d->s[i].dirty=(struct m6_dirty){0,0,W-1,H-1};}
    /* d->shadow (1.5 MiB) is allocated lazily only if legacy m6_display_update
     * or debug frame capture is requested; LVGL direct mode never needs it. */
    d->ion=open("/dev/ion",O_RDWR|O_CLOEXEC);if(d->ion<0)goto fail;
    for(int i=0;i<2;i++) {
        struct m6_ion_alloc a={.len=BYTES,.heap_id_mask=1};
        if(ioctl(d->ion,M6_ION_IOC_ALLOC,&a)<0)goto fail;
        d->s[i].handle=a.handle;
        struct m6_ion_fd shared={.handle=a.handle,.fd=-1};
        if(ioctl(d->ion,M6_ION_IOC_SHARE,&shared)<0)goto fail;
        d->s[i].fd=shared.fd;
        d->s[i].pixels=mmap(NULL,BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,shared.fd,0);
        if(d->s[i].pixels==MAP_FAILED)goto fail;
    }
    d->fb=open("/dev/graphics/fb0",O_RDWR|O_CLOEXEC);if(d->fb<0)goto fail;
    if(ioctl(d->fb,FBIOBLANK,FB_BLANK_UNBLANK)<0)goto fail;
    {
        pthread_attr_t attr;
        if(pthread_attr_init(&attr)==0) {
            pthread_attr_setstacksize(&attr,64*1024);
            d->bl_thread_on = pthread_create(&d->bl_thread,&attr,m6_blank_worker,d)==0;
            pthread_attr_destroy(&attr);
        }
    }
    fprintf(stderr,"M6_DISPLAY_READY 480x800 RGB565->RGBA ION=2\n");
    return d;
fail:
    perror("M6 display init");d->failed=1;m6_display_close(d);return NULL;
}

int m6_display_update(struct m6_display *d, unsigned x, unsigned y,
                      unsigned width, unsigned height, const uint16_t *pixels,
                      size_t stride_pixels) {
    if(!d || !pixels || !width || !height || x>=W || y>=H ||
       width>W-x || height>H-y || stride_pixels<width ||
       (height>1 && stride_pixels>(SIZE_MAX/sizeof(uint16_t)-width)/(height-1))) {
        errno=EINVAL;return -1;
    }
    pthread_mutex_lock(&d->lock);
    if(d->failed){pthread_mutex_unlock(&d->lock);errno=EIO;return -1;}
    if(!ensure_shadow(d)){pthread_mutex_unlock(&d->lock);errno=ENOMEM;return -1;}
    for(unsigned row=0;row<height;row++)
        m6_rgb565_to_rgba_row(d->shadow+((size_t)(y+row)*W+x)*4,
                              pixels+(size_t)row*stride_pixels, width);
    d->shadow_valid = 1;
    for(int i=0;i<2;i++)
        m6_dirty_add(&d->s[i].dirty,x,y,x+width-1,y+height-1);
    pthread_mutex_unlock(&d->lock);
    return 0;
}

static void m6_bl_power_write(int off) {
    const char *v = off ? "4" : "0";
    if (lseek(71, 0, SEEK_SET) >= 0) { ssize_t w = write(71, v, 1); (void)w; }
}

/* Push the latest frame into BOTH ION surfaces and wait for the first
 * surface's release fence (one vsync) so DECON has physically scanned out
 * the woken frame onto the LCD glass before PWM turns on. */
static void present_and_sync_locked(struct m6_display *d) {
    for (int i = 0; i < 2; i++)
        m6_dirty_add(&d->s[i].dirty, 0, 0, W - 1, H - 1);
    int rc;
    if (d->fb_base)
        rc = present_surface(d, d->fb_base, d->fb_stride);
    else if (d->frames && d->shadow_valid)
        rc = present(d);
    else
        return;
    if (rc < 0 || d->failed || d->active < 0)
        return;
    int first = d->active;
    m6_dirty_add(&d->s[1 - first].dirty, 0, 0, W - 1, H - 1);
    if (d->fb_base)
        (void)present_surface(d, d->fb_base, d->fb_stride);
    else
        (void)present(d);
    if (d->s[first].fence >= 0 && fcntl(d->s[first].fence, F_GETFD) >= 0) {
        struct pollfd p = { .fd = d->s[first].fence, .events = POLLIN };
        int r;
        do { r = poll(&p, 1, 80); } while (r < 0 && errno == EINTR);
        if (r > 0 && (p.revents & (POLLIN | POLLNVAL))) {
            close(d->s[first].fence);
            d->s[first].fence = -1;
        }
    }
}

static void *m6_blank_worker(void *arg) {
    struct m6_display *d = arg;
    pthread_mutex_lock(&d->lock);
    for (;;) {
        while (!d->bl_stop && d->bl_want == d->blanked)
            pthread_cond_wait(&d->bl_cond, &d->lock);
        if (d->bl_stop) break;
        int want = d->bl_want;
        if (want) {
            /* Close stale release fences under lock, then run FBIOBLANK unlocked
             * so the UI thread never blocks 750-1300 ms on DECON/MIPI powerdown. */
            for (int i = 0; i < 2; i++) {
                if (d->s[i].fence >= 0) {
                    close(d->s[i].fence);
                    d->s[i].fence = -1;
                    ++d->retired;
                }
            }
            d->blanked = 1;
            d->bl_busy = 1;
            m6_bl_power_write(1);
            pthread_mutex_unlock(&d->lock);
            (void)ioctl(d->fb, FBIOBLANK, FB_BLANK_POWERDOWN);
            pthread_mutex_lock(&d->lock);
            d->bl_busy = 0;
        } else {
            d->bl_busy = 1;
            pthread_mutex_unlock(&d->lock);
            int rc = ioctl(d->fb, FBIOBLANK, FB_BLANK_UNBLANK);
            pthread_mutex_lock(&d->lock);
            if (rc == 0) {
                d->blanked = 0;
                /* Present the freshest frame into both ION surfaces and wait
                 * one vsync BEFORE turning PWM backlight on (no flash). */
                if (!d->bl_want && !d->failed) {
                    present_and_sync_locked(d);
                    m6_bl_power_write(0);
                }
            } else {
                /* Retry penalty avoided: keep current blanked state on failure. */
                d->bl_want = d->blanked;
            }
            d->bl_busy = 0;
        }
    }
    pthread_mutex_unlock(&d->lock);
    return NULL;
}

static volatile int g_display_blanked;

int m6_display_is_blanked(void) {
    return __atomic_load_n(&g_display_blanked, __ATOMIC_ACQUIRE);
}

int m6_display_blank(struct m6_display *d, int blank) {
    if (!d) { errno = EINVAL; return -1; }
    int rc = 0, saved_errno = 0;
    pthread_mutex_lock(&d->lock);
    if (d->failed) { saved_errno = EIO; rc = -1; goto out; }
    int want = blank ? 1 : 0;
    __atomic_store_n(&g_display_blanked, want, __ATOMIC_RELEASE);
    if (d->bl_thread_on) {
        if (d->bl_want != want) {
            d->bl_want = want;
            if (want) {
                m6_bl_power_write(1);   /* cut PWM light immediately on dark */
            } else if (!d->blanked && !d->bl_busy) {
                present_and_sync_locked(d);
                m6_bl_power_write(0);
            }
            pthread_cond_signal(&d->bl_cond);
        }
        goto out;
    }
    if (want == d->blanked) goto out;
    if (want) {
        /* Active surface's release fence only signals once replaced or blanked,
         * so blank DECON first instead of stalling 2 s in retire(). */
        if (ioctl(d->fb, FBIOBLANK, FB_BLANK_POWERDOWN) < 0) {
            saved_errno = errno; rc = -1; goto out;
        }
        for (int i = 0; i < 2; i++) {
            if (d->s[i].fence >= 0) {
                close(d->s[i].fence);
                d->s[i].fence = -1;
                ++d->retired;
            }
        }
        d->blanked = 1;
        goto out;
    }
    if (ioctl(d->fb, FBIOBLANK, FB_BLANK_UNBLANK) < 0) {
        saved_errno = errno; rc = -1; goto out;
    }
    d->blanked = 0;
    for (int i = 0; i < 2; i++)
        m6_dirty_add(&d->s[i].dirty, 0, 0, W - 1, H - 1);
    if (d->frames && d->shadow_valid && present(d) < 0) { d->failed = 1; saved_errno = errno; rc = -1; }
out:
    pthread_mutex_unlock(&d->lock);
    if (rc < 0) errno = saved_errno;
    return rc;
}

int m6_display_unblanking(struct m6_display *d) {
    if (!d) return 0;
    pthread_mutex_lock(&d->lock);
    int u = d->bl_thread_on && !d->bl_want && (d->blanked || d->bl_busy);
    pthread_mutex_unlock(&d->lock);
    return u;
}

int m6_display_present(struct m6_display *d) {
    if(!d){errno=EINVAL;return -1;}
    pthread_mutex_lock(&d->lock);
    if(d->failed){pthread_mutex_unlock(&d->lock);errno=EIO;return -1;}
    if(d->blanked || d->bl_busy || d->bl_want){pthread_mutex_unlock(&d->lock);return 0;}
    if(present(d)<0){int e=errno;d->failed=1;pthread_mutex_unlock(&d->lock);errno=e;return -1;}
    /* A frame the driver refused (EBUSY during a surface swap) must not
       swallow a command the host already left on the pipe. */
    int pending_shot = m6_shot == 2;
    if (capture_path[0] || pending_shot || !cmd_read(&m6_pending)) {
        if (!pending_shot) m6_shot = 0;
        if (d->shadow) capture_write(d->shadow, BYTES);
    }
    pthread_mutex_unlock(&d->lock);
    return 0;
}

int m6_display_present_rgb565(struct m6_display *d, unsigned x, unsigned y,
                              unsigned width, unsigned height,
                              const uint16_t *fb_base, size_t stride_pixels) {
    if (!d || !fb_base || !width || !height || x >= W || y >= H ||
        width > W - x || height > H - y || stride_pixels < W) {
        errno = EINVAL;
        return -1;
    }
    pthread_mutex_lock(&d->lock);
    if (d->failed) { pthread_mutex_unlock(&d->lock); errno = EIO; return -1; }
    d->fb_base = fb_base;
    d->fb_stride = stride_pixels;
    for (int i = 0; i < 2; i++)
        m6_dirty_add(&d->s[i].dirty, (int)x, (int)y, (int)(x + width - 1), (int)(y + height - 1));
    if (d->blanked || d->bl_busy || d->bl_want) {
        pthread_mutex_unlock(&d->lock);
        return 0;
    }
    if (present_surface(d, fb_base, stride_pixels) < 0) {
        int e = errno;
        d->failed = 1;
        pthread_mutex_unlock(&d->lock);
        errno = e;
        return -1;
    }
    int pending_shot = m6_shot == 2;
    if (capture_path[0] || pending_shot || !cmd_read(&m6_pending)) {
        if (!pending_shot) m6_shot = 0;
        if (capture_path[0] && ensure_shadow(d)) {
            for (unsigned row = 0; row < H; row++)
                m6_rgb565_to_rgba_row(d->shadow + (size_t)row * W * 4,
                                      fb_base + (size_t)row * stride_pixels, W);
            d->shadow_valid = 1;
            capture_write(d->shadow, BYTES);
        }
    }
    pthread_mutex_unlock(&d->lock);
    return 0;
}
