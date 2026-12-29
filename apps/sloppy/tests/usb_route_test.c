/* Sound out over USB-C as the R1 builds it (HIBY_R1): plug, route, level,
 * rate, unplug, through the real sl_bt_volume_follow, bt_route_to_local,
 * audiohw_set_volume and hiby_pcm_play_rate. The port (usb_out_test) and the
 * samples (pcm_bt_test) have tests of their own; here both are pretended. */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pcm-alsa-hiby.c"

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ARRAYLEN(a) (sizeof (a) / sizeof *(a))
#define HAVE_SLOPPY_UI
#define HAVE_HIBY_BLUETOOTH
static int log_lines;
void hiby_debug_log(const char *f, ...) { va_list a; va_start(a, f); printf("  log: "); vprintf(f, a); printf("\n"); va_end(a); log_lines++; }

static struct { int volume, sloppy_jack_volume, sloppy_bt_volume, sloppy_volume_on_bt, sloppy_dac_volume, sloppy_usbc_volume,
                sloppy_usbc_dev[4], sloppy_usbc_vol[4]; } global_status = { -200, 1, 1, 0, 1, 1, { 0 }, { 1, 1, 1, 1 } };
static struct { int sloppy_usbc_out, sloppy_usbc_limit, sloppy_dac_limit, sloppy_bt_limit, sloppy_jack_limit, sloppy_usbc_step, sloppy_dac_step,
                sloppy_bt_step, sloppy_volume_step, volume_limit, play_frequency, sloppy_line_out, sloppy_gain, sloppy_digital_max; }
    global_settings = { 1, 100, 100, 100, 100, 1, 1, 1, 1, 0, 0, 0, 1, 0 };

/* the port */
static const char *plugged; static char port_key[20]; static int port_change, port_bits = 24, refuses;
static unsigned port_top = 48000;
bool usb_out_tick(bool on, bool awake) { (void)awake; if (!on && plugged) { plugged = NULL; return true; } int c = port_change; port_change = 0; return c; }
const char *usb_out_device(void) { return plugged; }
const char *usb_out_name(void) { return "Earphones"; }
const char *usb_out_key(void) { return port_key; }
int usb_out_bits(void) { return port_bits; }
unsigned usb_out_rate(unsigned r) { return MIN(r, port_top); }
void usb_out_refused(void) { plugged = NULL; }
static int port_let_go;
void usb_out_sleep(void) { port_let_go++; }
static void plug(const char *key) { strcpy(port_key, key); plugged = "plughw:1,0"; port_change = 1; }
static void unplug(void) { plugged = NULL; port_change = 1; }

/* the output */
static char playing_to[40] = "plughw:0,0";
static int width, gain = 1, jack_level;   /* gain: what the device's samples are turned down by; 1: silent */
bool hiby_pcm_on_usb(void) { return !strcmp(playing_to, "plughw:1,0"); }
int pcm_alsa_switch_playback_device(const char *d) { if (refuses && !strcmp(d, "plughw:1,0")) return -1; snprintf(playing_to, sizeof playing_to, "%s", d); return 0; }
void pcm_alsa_usb_width(int bits) { width = bits; gain = 1; }
void pcm_alsa_usb_volume(int l, int r) { assert(l == r && l <= 0); gain = l; }
static bool hw_init = true;
static int vol_l_hw, vol_r_hw;
static void alsa_controls_set_ints(const char *n, int c, long *v) { (void)n; (void)c; jack_level = (int)*v; }
static void hiby_notify_bt_absvol(int v) { (void)v; }
#define logf(...) do { } while (0)

/* the player */
static bool playing = true, jack_in; static int jack_kicks, song = 44100, mixer = 44100;
enum { AUDIO_STATUS_PLAY = 1 };
static int audio_status(void) { return playing; }
static void audio_pause(void) { playing = false; }
static bool headphones_inserted(void) { return jack_in; }
static bool bt_kernel_ok(void) { return true; }
static bool bt_kick_pending, bt_pause_pending;
static void bt_kick_audio_if_playing(void) { jack_kicks++; }
static const char *bt_playback_dev; static char bt_active_codec[8];
#define BT_LOCAL_PLAYBACK_DEVICE "plughw:0,0"
static void audio_set_playback_frequency(unsigned f) { assert(!f); mixer = (int)hiby_pcm_play_rate(song); }

/* the interface */
enum { SOUND_VOLUME }; enum { NS_MUSIC, NOTE_INFO, NA_NONE }; enum { SL_POWER_DARK = 9 };
#define SL_BT_FIRST_VOLUME_PCT 50
static struct { int mode; } sl_power;
static char said[128];
static void toast(const char *s) { snprintf(said, sizeof said, "%s", s); }
static void notify_ex(int a, int b, int c, int d, const char *i, const char *s) { (void)a; (void)b; (void)c; (void)d; (void)i; toast(s); }
static const char *sl_tr(const char *s) { return s; }
static bool is_playing(void) { return playing; }
static void remote_apply(void) { }
static void statusbar_update(void) { }
static void sl_log(const char *f, ...) { (void)f; }
static void snd_out_follow(const char *key);
static char sound_of[24];
static void snd_out_follow(const char *key) { snprintf(sound_of, sizeof sound_of, "%s", key); }
static int sound_min(int s) { (void)s; return -1000; }
static int sound_max(int s) { (void)s; return 0; }
static int sound_numdecimals(int s) { (void)s; return 1; }
static int volume_from_pct(int p) { return -1000 + p * 10; }
static const char *sl_bt_routed_mac(void) { return hiby_pcm_get_bt_mac(); }
static void setvol(void);

void sloppy_usbc_refused(void);
#include "route.inc"                     /* cut from the sources by run-usb-out-test.sh */

static void setvol(void) { global_status.volume = MIN(global_status.volume, global_settings.volume_limit); audiohw_set_volume(global_status.volume, global_status.volume); }
static void loop(void) { said[0] = 0; sl_bt_volume_follow(); }
#define PASS(s) printf("PASS: %s\n", s)

int main(void)
{
    jack_in = true; setvol(); loop();
    assert(jack_level == 40 && !hiby_pcm_on_usb());

    song = 96000; plug("usb-001f:0b21"); loop();
    assert(hiby_pcm_on_usb() && width == 24 && gain == -300 && global_status.volume == -300 && mixer == 48000 && jack_level == 40);
    assert(!strcmp(said, "Playing through Earphones") && !strcmp(sound_of, "usb-001f:0b21") && playing);
    PASS("plugged in: the song goes to them, quietly, at a rate they have; the jack's own level is not touched");

    global_status.volume = 0; setvol(); loop(); assert(gain == 0);
    unplug(); loop();
    assert(!hiby_pcm_on_usb() && playing && mixer == 96000 && global_status.volume == -200 && jack_level == 40);
    PASS("pulled with wired ones in: the song plays on through the jack, at the jack's level and its own rate");

    plug("usb-001f:0b21"); loop(); assert(gain == 0 && mixer == 48000);
    global_status.volume = -300; setvol(); loop();
    global_settings.sloppy_jack_limit = 90; unplug(); sloppy_usbc_pulled();   /* a game is on */
    assert(port_let_go == 1);            /* open to a computer or a charger: nothing makes the port's turns in a game */
    assert(!hiby_pcm_on_usb() && playing && mixer == 96000 && global_status.volume == -200 && jack_level == 40);
    for (int i = 0; i < 40; i++) { global_status.volume = MIN(global_status.volume + 10, 0); setvol(); }
    assert(global_status.volume == -100 && jack_level == 20);
    loop(); assert(global_status.sloppy_volume_on_bt == 0 && global_status.volume == -100);
    global_settings.sloppy_jack_limit = 100; global_status.volume = -200;
    plug("usb-001f:0b21"); loop(); assert(gain == -300);
    global_status.volume = 0; setvol(); loop(); unplug(); loop();
    PASS("pulled in a game: the keys are the jack's at once, within its maximum, and the pair's level is as it was left");

    plug("usb-05ac:110a"); loop(); assert(gain == -300);
    global_status.volume = -400; setvol(); loop();
    plug("usb-001f:0b21"); loop(); assert(gain == 0 && global_status.volume == 0);
    plug("usb-05ac:110a"); loop(); assert(gain == -400);
    plug("usb-9999:0001"); loop(); assert(gain == -400 && global_status.volume <= -300);
    PASS("each pair its own level; one not met before starts at -30 dB or less, also right after a loud one");

    jack_in = false; unplug(); loop();
    assert(!playing && !strcmp(said, "Paused. USB-C headphones unplugged."));
    playing = true; plug("usb-05ac:110a"); loop();
    global_settings.sloppy_usbc_out = 0; loop();
    assert(!playing && !hiby_pcm_on_usb() && !said[0]);
    global_settings.sloppy_usbc_out = 1; playing = true;
    PASS("nothing in the jack: pulled out it pauses and says so; switched off it pauses and says nothing");

    hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01"); hiby_pcm_set_bt_rate(44100);
    pcm_alsa_switch_playback_device("bluealsa:x"); loop();
    port_bits = 16; plug("usb-001f:0b21"); loop();
    assert(!strcmp(playing_to, "bluealsa:x") && width == 16 && gain == 1 && !said[0]);
    hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01"); bt_route_to_local(); loop();
    assert(hiby_pcm_on_usb() && gain == 0 && mixer == 48000 && global_status.sloppy_volume_on_bt == 3);
    PASS("plugged in under Bluetooth: it plays on, and its end finds the width, the level and the rate told");

    hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01"); pcm_alsa_switch_playback_device("bluealsa:x"); loop();
    global_status.volume = -100; setvol(); loop(); assert(global_status.sloppy_volume_on_bt == 1);
    plug("usb-05ac:110a"); loop(); assert(gain == 1);
    sloppy_bt_lost();                     /* the headphones are gone, a game is on */
    assert(hiby_pcm_on_usb() && gain == -400 && mixer == 48000 && global_status.volume == -400 && global_status.sloppy_bt_volume == -100);
    loop(); assert(gain == -400 && global_status.sloppy_volume_on_bt == 3 && global_status.sloppy_jack_volume == -200);
    hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01"); pcm_alsa_switch_playback_device("bluealsa:x"); loop();
    global_status.volume = 0; setvol(); loop(); plug("usb-7777:0001"); loop();
    sloppy_bt_lost(); assert(gain == -300);
    PASS("Bluetooth lost in a game with a pair in: they play at their own level, a new pair at -30 dB");

    unplug(); loop(); playing = true; jack_in = true; refuses = 1; plug("usb-05ac:110a"); loop();
    assert(!strcmp(playing_to, "plughw:0,0") && !usb_out_device() && !said[0] && global_status.sloppy_volume_on_bt == 0);
    PASS("one that will not play: the jack goes on, and nothing claims otherwise");
    refuses = 0; hiby_pcm_set_bt_mac("AA:BB:CC:DD:EE:01"); pcm_alsa_switch_playback_device("bluealsa:x"); loop();
    global_status.volume = 0; setvol(); loop(); plug("usb-05ac:110a"); loop(); refuses = 1;
    sloppy_bt_lost();
    assert(!strcmp(playing_to, "plughw:0,0") && global_status.sloppy_volume_on_bt == 0 && global_status.volume == -200 && jack_level == 40);
    PASS("nor in a game, after Bluetooth: the jack plays at its own level, not the pair's");
    return 0;
}
