/* The player as a computer's DAC (usb-dac-hiby.c) on a pretend /dev/uac_sa:
 * every bit the driver hands over goes to the mixer, 352.8 and 384 kHz are
 * halved. Mocks prove the samples, not the R1's driver. */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>
#define open  dac_open
#define read  dac_read
#define ioctl dac_ioctl
#define close dac_close
static int dac_open(const char *path, int flags), dac_ioctl(int fd, unsigned long what, int *st), dac_close(int fd);
static ssize_t dac_read(int fd, void *buf, size_t n);
#include "usb-dac-hiby.c"

const unsigned long hw_freq_sampr[HW_NUM_FREQ] = { 192000, 176400, 96000, 88200, 48000, 44100 };
struct pcm_low_plane pcm_low_planes[PCM_LOW_PLANES];
volatile bool pcm_low_on;
static bool wide;
bool pcm_alsa_jack_wide(bool on) { return wide = on; }
static unsigned mixer_rate; static pcm_play_callback_type feed;
void mixer_set_frequency(unsigned int r) { mixer_rate = r; }
void mixer_channel_set_amplitude(enum pcm_mixer_channel c, unsigned int a) { (void)c; assert(a == MIX_AMP_UNITY); }
void mixer_channel_play_data(enum pcm_mixer_channel c, pcm_play_callback_type f, const void *s, size_t n) { (void)c; (void)s; (void)n; feed = f; }
void mixer_channel_stop(enum pcm_mixer_channel c) { (void)c; feed = NULL; }

/* the computer: a count in every bit, or a tone */
static volatile int host_rate = 44100;
static volatile double tone; static uint32_t sent;
static int32_t word(uint32_t n, int c) { return (int32_t)((n + 1) * 2654435761u) ^ (c ? 0x5a5a5a5a : 0); }
static int dac_open(const char *p, int f) { (void)f; assert(!strcmp(p, "/dev/uac_sa")); sent = 0; return 7; }
static int dac_close(int fd) { assert(fd == 7); return 0; }
static int dac_ioctl(int fd, unsigned long w, int *st) { assert(fd == 7 && w == 1); st[0] = 1; st[1] = host_rate; st[2] = 32; return 0; }
static ssize_t dac_read(int fd, void *buf, size_t n)
{
    int32_t *b = buf;
    assert(fd == 7 && n % 8 == 0);
    for (size_t i = 0; i < n / 8; i++, sent++)
        for (int c = 0; c < 2; c++)
            b[2 * i + c] = tone ? (int32_t)lrint(1.5e9 * sin(2 * M_PI * tone * sent / host_rate)) : word(sent, c);
    return (ssize_t)n;
}
/* the next chunk as the mixer reads it: the words and what lies under them */
static void take(int32_t *out)
{
    const void *p; size_t n;
    for (int i = 0; i < 1000 && dac_head - dac_tail < DAC_CHUNK_FRAMES; i++) usleep(1000);
    feed(&p, &n);
    assert(n == DAC_CHUNK_FRAMES * 4);
    const uint16_t *low = pcm_low_of(p);
    assert(low);
    for (int i = 0; i < 2 * DAC_CHUNK_FRAMES; i++) out[i] = ((const int16_t *)p)[i] * 65536 + low[i];
}
static double level(int rate, double f)
{
    static int32_t b[2 * DAC_CHUNK_FRAMES];
    double sum = 0; long n = 0;
    host_rate = rate; tone = f;
    assert(usb_dac_start());
    for (int k = 0; k < 40; k++) { take(b); if (k > 1) for (int i = 0; i < DAC_CHUNK_FRAMES; i++, n++) { assert(b[2 * i] == b[2 * i + 1]); sum += (double)b[2 * i] * b[2 * i]; } }
    usb_dac_stop();
    return 10 * log10(sum / n / (1.5e9 * 1.5e9 / 2));
}

int main(void)
{
    static int32_t b[2 * DAC_CHUNK_FRAMES];
    assert(usb_dac_start() && wide && mixer_rate == 44100);
    uint32_t at = 0;
    for (int k = 0; k < 200; k++)
    {
        take(b);
        for (int i = 0; i < DAC_CHUNK_FRAMES; i++, at++) assert(b[2 * i] == word(at, 0) && b[2 * i + 1] == word(at, 1));
    }
    printf("PASS: every one of 32 bits arrives, none lost or twice.\n");
    host_rate = 192000;
    for (int i = 0; i < 3000 && !usb_dac_follow_rate(); i++) { take(b); usleep(100); }
    assert(mixer_rate == 192000);
    usb_dac_stop();
    assert(!wide && !feed);
    printf("PASS: the rate follows the computer, and the jack is as before at the end.\n");

    double in = level(384000, 1000), top = level(384000, 40000), fold = level(384000, 176000), fold2 = level(352800, 160000);
    printf("384 kHz played at %u: 1 kHz %.3f dB, 40 kHz %.3f dB; 176 kHz %.1f dB; at 352.8, 160 kHz %.1f dB\n", 192000, in, top, fold, fold2);
    assert(fabs(in) < 0.01 && fabs(top) < 0.05 && fold < -95 && fold2 < -75 && mixer_rate == 176400);
    printf("PASS: 352.8 and 384 kHz play at half the rate, cleanly.\n");
    return 0;
}
