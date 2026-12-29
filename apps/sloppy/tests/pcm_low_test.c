/* 24-bit sound to a USB-C DAC (pcm_low.h): the DSP's output, the song
 * buffer with its wrap, and the mixer, all three the real code. What comes
 * out as word and low bits together must be the song, bit for bit. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "pcmbuf.c"
#undef MIN_BUFFER_SIZE
#include "pcm_mixer.c"
#include "dsp_sample_output.c"
#undef assert
#define assert(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

/* ---- the rest of the player */
struct user_settings global_settings;
static struct sample_io_data io[CODEC_IDX_VOICE + 1];
struct dsp_config *dsp_get_config(unsigned int id) { return (void *)&io[id]; }
unsigned int dsp_get_id(const struct dsp_config *d) { return (const struct sample_io_data *)d - io; }
static bool dma_on;
static pcm_play_callback_type out_get; static pcm_status_callback_type out_status;
static const void *out_at; static size_t out_size;
void pcm_play_lock(void) {} void pcm_play_unlock(void) {}
bool pcm_is_playing(void) { return dma_on; }
void pcm_set_frequency(unsigned int f) { (void)f; }
unsigned int pcm_get_frequency(void) { return 44100; }
void pcm_play_data(pcm_play_callback_type g, pcm_status_callback_type st, const void *start, size_t size)
{ out_get = g; out_status = st; out_at = start; out_size = size; dma_on = true; }
void pcm_play_stop(void) { dma_on = false; }
void audio_pcmbuf_position_callback(unsigned long e, off_t o, unsigned int k) { (void)e; (void)o; (void)k; }
void audio_pcmbuf_track_change(bool p) { (void)p; }
bool audio_pcmbuf_may_play(void) { return true; }
void audio_pcmbuf_sync_position(void) {}
void pcm_alsa_output_pause(bool p) { (void)p; }
void pcm_alsa_output_flush(void) {}
void debugf(const char *f, ...) { (void)f; }
void pcm_do_peak_calculation(struct pcm_peaks *p, bool a, const void *d, int n) { (void)p; (void)a; (void)d; (void)n; }
void **find_array_ptr(void **arr, void *ptr) { while (*arr && *arr != ptr) arr++; return arr; }
int remove_array_ptr(void **arr, void *ptr)
{
    arr = find_array_ptr(arr, ptr);
    if (!*arr) return -1;
    while ((arr[0] = arr[1])) arr++;
    return 0;
}
int tick_add_task(void (*f)(void)) { (void)f; return 0; }
int tick_remove_task(void (*f)(void)) { (void)f; return 0; }

/* the next period as the output takes it: 32 bits */
static int out_take(int32_t *to)
{
    assert(dma_on);
    const int16_t *w = out_at; const uint16_t *l = pcm_low_of(out_at);
    int n = out_size / 2;
    assert(l);
    for (int i = 0; i < n; i++) to[i] = (int32_t)((uint32_t)(uint16_t)w[i] << 16 | l[i]);
    out_get(&out_at, &out_size); out_status(PCM_DMAST_STARTED);
    return n;
}

static uint32_t seed = 7;
static int32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return (int32_t)seed; }

/* songs' samples in the DSP's own form (27 fraction bits), n frames of them, through its output */
static int32_t l_in[1 << 20], r_in[1 << 20];
static long made;
static void song(long n)
{
    while (n > 0)
    {
        int count = n < 1000 ? n : 1000;
        int16_t *p = pcmbuf_request_buffer(&count);
        if (!p) return;
        if (count > n) count = n;
        if (count > 777) count = 777;            /* nothing in step with the chunks */
        int32_t *in[2] = { l_in + made, r_in + made };
        for (int i = 0; i < count; i++) { in[0][i] = rnd() >> 4; in[1][i] = rnd() >> 4; }
        struct dsp_buffer src = { .remcount = count }, dst = { .bufcount = count };
        src.p32[0] = in[0]; src.p32[1] = in[1]; dst.p16out = p;
        src.format.num_channels = 2; src.format.output_scale = WORD_FRACBITS + 1 - NATIVE_DEPTH; src.format.version = 1;
        if (io[CODEC_IDX_AUDIO].output_version != 1) dsp_sample_output_format_change(&io[CODEC_IDX_AUDIO], &src.format);
        io[CODEC_IDX_AUDIO].outcount = count;
        io[CODEC_IDX_AUDIO].output_samples(&io[CODEC_IDX_AUDIO], &src, &dst);
        pcmbuf_write_complete(count, 0, 0);
        made += count; n -= count;
    }
}

int main(void)
{
    static char mem[4 << 20] __attribute__((aligned(4096)));
    static int32_t got[MAX_MIX_FRAME_SAMPLES * 2];
    dsp_sample_output_init(&io[CODEC_IDX_AUDIO]); dsp_sample_output_init(&io[CODEC_IDX_VOICE]);
    pcmbuf_sampr = 44100;
    size_t used = pcmbuf_init(mem + sizeof mem);
    assert(used < sizeof mem / 2 && !pcm_low_of(pcmbuf_buffer) && pcm_low_of(downmix_buf));
    pcmbuf_low_buffer(mem);
    assert(pcm_low_of(pcmbuf_buffer) == (void *)mem);

    /* a DAC of 24 bits: three buffers' worth, so it wraps */
    pcm_low_set(true); dsp_sample_output_low(true);
    mixer_channel_set_amplitude(PCM_MIXER_CHAN_PLAYBACK, MIX_AMP_UNITY);
    long heard = 0, total = 3 * pcmbuf_size / 4, silent = 0;
    song(100000); pcmbuf_play_start();
    while (heard < total)
    {
        song(4000);
        int n = out_take(got) / 2;
        for (int i = 0; i < n; i++)
        {
            if (!heard && !got[2 * i] && !got[2 * i + 1]) { silent++; continue; }
            assert(got[2 * i] == l_in[heard] * 16 && got[2 * i + 1] == r_in[heard] * 16);
            heard++;
        }
        assert(silent < 4096);
    }
    printf("PASS: %ld frames through the buffer (%zu bytes, it wrapped) and the mixer: all 28 bits of the DSP's samples.\n", heard, pcmbuf_size);

    /* past full scale: held at it, both ways */
    int32_t hot[2][4] = { { 1 << 27, 1 << 29, (1 << 27) - 1, 5 }, { -(1 << 27), -(1 << 29), -(1 << 27) - 1, -5 } };
    struct dsp_buffer src = { .remcount = 4 }, dst = { .bufcount = 4 };
    src.p32[0] = hot[0]; src.p32[1] = hot[1]; dst.p16out = pcmbuf_buffer;
    src.format.num_channels = 2; src.format.output_scale = 12;
    io[CODEC_IDX_AUDIO].outcount = 4; sample_output_low(&io[CODEC_IDX_AUDIO], &src, &dst);
    const int16_t *w = pcmbuf_buffer; const uint16_t *l = pcm_low_of(w);
#define AT(i) ((int32_t)((uint32_t)(uint16_t)w[i] << 16 | l[i]))
    assert(AT(0) == INT32_MAX && AT(2) == INT32_MAX && AT(4) == INT32_MAX - 15 && AT(6) == 80);
    assert(AT(1) == INT32_MIN && AT(3) == INT32_MIN && AT(5) == INT32_MIN && AT(7) == -80);

    /* turned down, and with a second channel (no low bits of its own) over it */
    static int16_t one[256], two[256]; static uint16_t one_low[256]; int16_t *mix = (int16_t *)downmix_buf[0];
    struct pcm_low_plane keep = pcm_low_planes[PCM_LOW_BUFFER];
    pcm_low_planes[PCM_LOW_BUFFER] = (struct pcm_low_plane){ (char *)one, sizeof one, one_low };
    for (int i = 0; i < 256; i++) { int32_t v = rnd(); one[i] = v >> 16; one_low[i] = v; two[i] = rnd() >> 16; }
    memset(active_channels, 0, sizeof active_channels);
    struct mixer_channel a = { .start = one, .amplitude = MIX_AMP_UNITY / 3 }, b = { .start = two, .amplitude = MIX_AMP_UNITY };
    active_channels[0] = &a; mix_low(mix, sizeof one); w = mix; l = pcm_low_of(w);
    for (int i = 0; i < 256; i++)
        assert(llabs(AT(i) - ((int64_t)(one[i] * 65536 + one_low[i]) * (MIX_AMP_UNITY / 3) / 65536)) <= 1);
    active_channels[1] = &b; mix_low(mix, sizeof one);
    for (int i = 0; i < 256; i++)
    {
        double want = (double)(one[i] * 65536 + one_low[i]) * (MIX_AMP_UNITY / 3) / 65536 + two[i] * 65536.0;
        want = want > INT32_MAX ? INT32_MAX : want < INT32_MIN ? INT32_MIN : want;
        assert(fabs(AT(i) - want) <= 1);
    }
    pcm_low_planes[PCM_LOW_BUFFER] = keep;
    printf("PASS: full scale is held, a fade and a sound over the song keep the low bits.\n");

    /* the DAC out again: the 16-bit output as it always was, and no bits left behind */
    static int16_t plain[8], now[8];
    pcm_low_set(false); dsp_sample_output_low(false);
    dsp_sample_output_format_change(&io[CODEC_IDX_AUDIO], &src.format);
    assert(io[CODEC_IDX_AUDIO].output_samples == sample_output_stereo);
    dst.p16out = plain; sample_output_stereo(&io[CODEC_IDX_AUDIO], &src, &dst);
    dst.p16out = now; io[CODEC_IDX_AUDIO].output_samples(&io[CODEC_IDX_AUDIO], &src, &dst);
    assert(!memcmp(plain, now, sizeof now));
    pcm_low_set(true);
    for (size_t i = 0; i < pcmbuf_low_size(); i++) assert(!mem[i]);
    pcmbuf_low_buffer(NULL);
    assert(!pcm_low_of(pcmbuf_buffer) && !pcm_low_of(mem));
    printf("PASS: without such a DAC the output is the 16-bit one, and the memory given back is not used.\n");
    return 0;
}
