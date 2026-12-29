/* Sound out over USB-C (usb-out-hiby.c, usb-out-port.h) on a made-up /sys
 * and /dev: earphones in and out, a computer, a power bank, sleep. Mocks
 * prove the decisions, not the R1's port. */
#include <assert.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <ftw.h>

#include "usb-out-hiby.c"

volatile long current_tick = 1000;
const unsigned long hw_freq_sampr[HW_NUM_FREQ] = { 192000, 176400, 96000, 88200, 48000, 44100 };
void hiby_debug_log(const char *f, ...) { va_list a; va_start(a, f); printf("  log: "); vprintf(f, a); printf("\n"); va_end(a); }
static int traces;
void usb_trace(const char *f, ...) { va_list a; traces++; va_start(a, f); printf("  trace: "); vprintf(f, a); printf("\n"); va_end(a); }
static unsigned power_now;

bool sysfs_get_string(const char *path, char *b, int n)
{
    if (!strcmp(path, POWER_IN)) { snprintf(b, n, "%u", power_now); return true; }
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(b, n, f) != NULL;
    fclose(f);
    if (ok) b[strcspn(b, "\n")] = '\0';
    return ok;
}
static int role_writes;
static char last_set[2][24];             /* the last two things written, the newest second */
bool sysfs_set_string(const char *path, char *s)
{
    strcpy(last_set[0], last_set[1]); snprintf(last_set[1], sizeof last_set[1], "%s", s);
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fputs(s, f); fclose(f);
    role_writes++;
    return true;
}

/* the card */
static int card_opens = 1, card_bits = 16, card_low;   /* card_low: only 48 kHz */
struct _pcm { int x; }; static struct _pcm the_pcm;
int snd_pcm_open(snd_pcm_t **p, const char *n, int s, int m)
{ (void)s; (void)m; assert(!strcmp(n, "hw:1,0")); *p = &the_pcm; return card_opens ? 0 : -16; }
int snd_pcm_close(snd_pcm_t *p) { (void)p; return 0; }
const char *snd_strerror(int e) { (void)e; return "error"; }
static struct _hw { int x; } hw;
int snd_pcm_hw_params_malloc(snd_pcm_hw_params_t **p) { *p = &hw; return 0; }
void snd_pcm_hw_params_free(snd_pcm_hw_params_t *p) { (void)p; }
int snd_pcm_hw_params_any(snd_pcm_t *p, snd_pcm_hw_params_t *h) { (void)p; (void)h; return 0; }
int snd_pcm_hw_params_test_rate(snd_pcm_t *p, snd_pcm_hw_params_t *h, unsigned r, int d)
{ (void)p; (void)h; (void)d; return r == 48000 || (!card_low && (r == 44100 || r == 96000)) ? 0 : -22; }
int snd_pcm_hw_params_test_format(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_format_t f)
{ (void)p; (void)h; return f == SND_PCM_FORMAT_S16_LE || (f == SND_PCM_FORMAT_S24_3LE && card_bits == 24) ? 0 : -22; }

/* its mixer: the earphones' level, a switch, a microphone's */
static int no_scale;
static struct { const char *name; int type; long min, max, zero, v[2]; } ctls[] = {
    { "PCM Playback Switch", SND_CTL_ELEM_TYPE_BOOLEAN, 0, 1, 1, { 0, 0 } },
    { "PCM Playback Volume", SND_CTL_ELEM_TYPE_INTEGER, 0, 100, 90, { 20, 20 } },
    { "Mic Playback Volume", SND_CTL_ELEM_TYPE_INTEGER, 0, 100, 90, { 7, 7 } },
    { "Mic Capture Volume", SND_CTL_ELEM_TYPE_INTEGER, 0, 100, 90, { 8, 8 } },
};
struct _list { int x; }; struct _id { int i; }; struct _info { int i; }; struct _value { int i; long v[2]; }; struct _ctl { int x; };
static struct _ctl ctl_; static struct _list list_; static struct _id id_; static struct _info info_; static struct _value value_;
int snd_ctl_open(snd_ctl_t **c, const char *n, int m) { (void)m; assert(!strcmp(n, "hw:1")); *c = &ctl_; return 0; }
int snd_ctl_close(snd_ctl_t *c) { (void)c; return 0; }
int snd_ctl_elem_list_malloc(snd_ctl_elem_list_t **p) { *p = &list_; return 0; }
int snd_ctl_elem_id_malloc(snd_ctl_elem_id_t **p) { *p = &id_; return 0; }
int snd_ctl_elem_info_malloc(snd_ctl_elem_info_t **p) { *p = &info_; return 0; }
int snd_ctl_elem_value_malloc(snd_ctl_elem_value_t **p) { *p = &value_; return 0; }
void snd_ctl_elem_list_free(snd_ctl_elem_list_t *p) { (void)p; }
void snd_ctl_elem_id_free(snd_ctl_elem_id_t *p) { (void)p; }
void snd_ctl_elem_info_free(snd_ctl_elem_info_t *p) { (void)p; }
void snd_ctl_elem_value_free(snd_ctl_elem_value_t *p) { (void)p; }
int snd_ctl_elem_list(snd_ctl_t *c, snd_ctl_elem_list_t *l) { (void)c; (void)l; return 0; }
unsigned snd_ctl_elem_list_get_count(const snd_ctl_elem_list_t *l) { (void)l; return 4; }
int snd_ctl_elem_list_alloc_space(snd_ctl_elem_list_t *l, unsigned n) { (void)l; (void)n; return 0; }
void snd_ctl_elem_list_free_space(snd_ctl_elem_list_t *l) { (void)l; }
const char *snd_ctl_elem_list_get_name(const snd_ctl_elem_list_t *l, unsigned i) { (void)l; return ctls[i].name; }
void snd_ctl_elem_list_get_id(const snd_ctl_elem_list_t *l, unsigned i, snd_ctl_elem_id_t *id) { (void)l; id->i = (int)i; }
void snd_ctl_elem_info_set_id(snd_ctl_elem_info_t *f, const snd_ctl_elem_id_t *id) { f->i = id->i; }
int snd_ctl_elem_info(snd_ctl_t *c, snd_ctl_elem_info_t *f) { (void)c; (void)f; return 0; }
int snd_ctl_elem_info_is_writable(const snd_ctl_elem_info_t *f) { (void)f; return 1; }
int snd_ctl_elem_info_get_type(const snd_ctl_elem_info_t *f) { return ctls[f->i].type; }
long snd_ctl_elem_info_get_max(const snd_ctl_elem_info_t *f) { return ctls[f->i].max; }
long snd_ctl_elem_info_get_min(const snd_ctl_elem_info_t *f) { return ctls[f->i].min; }
unsigned snd_ctl_elem_info_get_count(const snd_ctl_elem_info_t *f) { (void)f; return 2; }
int snd_ctl_convert_from_dB(snd_ctl_t *c, const snd_ctl_elem_id_t *id, long db, long *v, int x)
{ (void)c; (void)x; assert(db == 0); *v = ctls[id->i].zero; return no_scale ? -22 : 0; }
void snd_ctl_elem_value_set_id(snd_ctl_elem_value_t *v, const snd_ctl_elem_id_t *id) { v->i = id->i; }
void snd_ctl_elem_value_set_integer(snd_ctl_elem_value_t *v, unsigned c, long x) { v->v[c] = x; }
void snd_ctl_elem_value_set_boolean(snd_ctl_elem_value_t *v, unsigned c, long x) { v->v[c] = x; }
int snd_ctl_elem_write(snd_ctl_t *c, snd_ctl_elem_value_t *v) { (void)c; memcpy(ctls[v->i].v, v->v, sizeof v->v); return 1; }

/* the made-up system */
static void put(const char *path, const char *text)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s%s", USB_OUT_ROOT, path);
    for (char *s = p + strlen(USB_OUT_ROOT) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
    FILE *f = fopen(p, "w"); assert(f); fputs(text, f); fputc('\n', f); fclose(f);
}
static int rm1(const char *p, const struct stat *s, int t, struct FTW *f) { (void)s; (void)t; (void)f; return remove(p); }
static void gone(const char *path) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s%s", USB_OUT_ROOT, path); if (remove(p)) nftw(p, rm1, 8, FTW_DEPTH | FTW_PHYS); }
static void unplug(void)
{
    gone("/sys/bus/usb/devices/1-1"); gone("/sys/bus/usb/devices/1-1:1.0"); gone("/sys/bus/usb/devices/1-1:1.3");
    gone("/sys/class/sound/card1"); gone("/dev/snd/pcmC1D0p"); gone("/sys/devices/otg/usb1/1-1");
}
/* the interfaces after the first: 1 sound, 3 keys */
static void plug(const char *number, const char *cls)
{
    char side[8] = "";                    /* the R1's kernel sees nothing until it is told to be the host */
    assert(sysfs_get_string(PORT_SIDE, side, sizeof side) && !strcmp(side, "host"));
    put("/sys/bus/usb/devices/1-1/bDeviceClass", "00");
    put("/sys/bus/usb/devices/1-1/bNumInterfaces", " 2");
    put("/sys/bus/usb/devices/1-1/devnum", number);
    put("/sys/bus/usb/devices/1-1:1.0/bInterfaceClass", cls);
    put("/sys/bus/usb/devices/1-1:1.3/bInterfaceClass", "03");
    if (strcmp(cls, "01")) return;
    put("/sys/devices/otg/usb1/1-1/product", "AB13X USB Audio");
    put("/sys/devices/otg/usb1/1-1/idVendor", "001f");
    put("/sys/devices/otg/usb1/1-1/idProduct", "0b21");
    put("/sys/devices/otg/usb1/1-1/1-1:1.0/sound/card1/id", "Audio");
    put("/sys/class/sound/keep", "");
    assert(!symlink("../../devices/otg/usb1/1-1/1-1:1.0/sound/card1", USB_OUT_ROOT "/sys/class/sound/card1"));
    put("/dev/snd/pcmC1D0p", "");
}
static const char *role(void) { static char b[24]; sysfs_get_string(PORT_ROLE, b, sizeof b); return b; }
static const char *side(void) { static char b[24]; sysfs_get_string(PORT_SIDE, b, sizeof b); return b; }
/* a Sink, and the controller let go of first: the role is written last */
static bool a_sink(void) { return !strcmp(role(), "Sink") && !strcmp(side(), "none") && !strcmp(last_set[0], "none") && !strcmp(last_set[1], "Sink"); }
static bool a_host(void) { return !strcmp(role(), "NormalDRP") && !strcmp(side(), "host"); }
static bool awake = true, on = true;
/* ms of the UI loop; how many times a DAC came or went */
static int run(long ms)
{
    int n = 0;
    for (long t = 0; t < ms; t += 10) { current_tick++; n += usb_out_tick(on, awake); }
    return n;
}
#define PASS(s) printf("PASS: %s\n", s)

int main(void)
{
    put("/sys/devices/platform/tcs1421/tcs1421_cfg", "Sink");
    put("/sys/devices/platform/apb/10000000.otg_new_phy/sw_switch_hsotg", "");
    put("/sys/bus/usb/devices/usb1/bDeviceClass", "09");
    put("/sys/bus/usb/devices/1-0:1.0/bInterfaceClass", "09");
    unplug();

    assert(run(1000) == 0 && a_host() && usb_out_owns_port() && !usb_out_hosting() && !usb_out_device());
    PASS("awake with nothing plugged in the port looks for earphones, the root hub is no device");

    /* a computer over a USB-C to USB-C cable (a test R1 and a Mac, Dec 26): it powers a Sink some 0.7 s after it
     * became one, and a dual role port never. The screen stays lit. */
    int longest = 0, said;
    for (long begin = 0; begin < 6000; begin += 330)
    {
        run(begin);                       /* the cable goes in at any moment of the port's turns */
        long sink = 0, took = 0;
        for (; took < 10000 && !power_now; took += 10)
        {
            run(10);
            sink = strcmp(role(), "Sink") ? 0 : sink + 10;
            power_now = sink >= 700;
        }
        assert(power_now && took <= 6000);
        if (took > longest) longest = (int)took;
        run(500); assert(a_sink());
        run(30000); assert(a_sink() && port.state == USB_OUT_AWAY);
        power_now = 0; run(1500); assert(a_host());
    }
    printf("a computer with the screen lit: charging after %d ms at most\n", longest);
    PASS("a computer is seen with the screen lit, and stays");

    longest = 0;                          /* earphones: there once the port has been the host for 0.4 s */
    for (long begin = 0; begin < 6000; begin += 330)
    {
        run(begin);
        long host = 0, took = 0;
        bool in = false;
        for (; took < 10000 && !usb_out_device(); took += 10)
        {
            run(10);
            host = a_host() ? host + 10 : 0;
            if (!in && host >= 400) { plug("40", "01"); in = true; }
        }
        assert(usb_out_device() && took <= 3000);
        if (took > longest) longest = (int)took;
        run(20000); assert(usb_out_device() && a_host());
        unplug(); run(500); assert(a_host());
    }
    printf("earphones: found after %d ms at most\n", longest);
    said = traces; run(60000);
    assert(traces == said);
    PASS("earphones are found whenever they go in, are never let go of, and the turns are not written down");
    while (!a_host()) run(10);

    card_opens = 0; plug("2", "01");
    assert(run(1000) == 0 && usb_out_hosting() && !usb_out_device());
    card_opens = 1;
    assert(run(500) == 1 && !strcmp(usb_out_device(), "plughw:1,0"));
    assert(!strcmp(usb_out_name(), "AB13X USB Audio") && !strcmp(usb_out_key(), "usb-001f:0b21") && usb_out_bits() == 16);
    assert(ctls[0].v[0] == 1 && ctls[1].v[0] == 90 && ctls[1].v[1] == 90 && ctls[2].v[0] == 7 && ctls[3].v[0] == 8);
    PASS("earphones are found once their card opens, their own level at 0 dB, their microphone's untouched");
    assert(usb_out_rate(44100) == 44100 && usb_out_rate(88200) == 96000 && usb_out_rate(192000) == 96000 && usb_out_rate(22050) == 44100);

    awake = false; power_now = 1;         /* our own power read as a charger's changes nothing */
    assert(run(5000) == 0 && usb_out_device() && a_host());
    power_now = 0;
    PASS("they play on with the screen dark");

    unplug(); plug("3", "01");            /* out and in between two looks: a new card under the same name */
    assert(run(1000) == 2 && usb_out_device());
    PASS("a quick replug is seen");
    assert(!usb_out_gone());

    unplug();                             /* a game is on: nobody ticks */
    assert(usb_out_gone() && !usb_out_hosting());
    PASS("pulled with nobody looking: known at once, and a charger or a computer is not taken for the player's own power");
    awake = true;
    run(500); plug("30", "01"); run(1000); assert(usb_out_device());

    usb_out_refused();                    /* its card opens and then will not play */
    assert(!usb_out_device() && run(20000) == 0 && !usb_out_device() && usb_out_hosting());
    unplug(); run(500); plug("31", "01"); assert(run(1000) == 1 && usb_out_device());
    PASS("one that will not play is left alone until it is plugged in again");

    ctls[1].v[0] = ctls[1].v[1] = 20; no_scale = 1;
    unplug(); run(500); plug("32", "01"); run(1000); assert(usb_out_device() && ctls[1].v[0] == 20);
    no_scale = 0;
    PASS("a level with no dB scale is never pushed to its top");
    awake = true;
    unplug();
    assert(run(500) == 1 && !usb_out_device() && !usb_out_hosting() && a_host());
    PASS("unplugged, the port looks again");

    card_low = 1; card_bits = 24; plug("4", "01"); assert(run(1000) == 1);
    assert(usb_out_bits() == 24 && usb_out_rate(44100) == 48000 && usb_out_rate(192000) == 48000 && usb_out_rate(96000) == 48000);
    PASS("a DAC of one rate gets every song at it");
    usb_out_sleep();
    assert(a_sink());
    unplug(); awake = false;
    assert(run(2000) == 1 && a_sink());
    PASS("asleep the port is a Sink, so a charger wakes and charges the player");
    awake = true; run(500); assert(a_host());
    for (int ms = 0; ms < 8000; ms += 100)   /* Doom or classic Rockbox opened at any moment of the turns: no more looks */
    {
        run(100); usb_out_sleep();
        assert(a_sink() && usb_out_owns_port());
        int wrote = role_writes; usb_out_sleep(); assert(role_writes == wrote);
        run(ms);                             /* and back */
    }
    run(8000); bool looked = false;
    for (int i = 0; i < 50; i++) { run(100); looked |= a_host(); }
    assert(looked);
    PASS("a program that makes no turns leaves the port open to a computer, and the looking goes on after it");
    while (!a_host()) run(100);

    power_now = 1; assert(run(500) == 0 && a_sink());   /* a computer needs the R1's other side, at once */
    int w = role_writes;
    assert(run(20000) == 0 && role_writes == w);
    awake = false; run(5000); assert(role_writes == w); awake = true;
    PASS("a computer's cable: the R1 is its device within half a second, and is left so");
    power_now = 0; run(2000);

    plug("5", "08"); run(1000);           /* a computer that became the R1's device, or a stick */
    assert(a_sink() && !usb_out_device());
    unplug(); power_now = 1; run(60000);
    assert(a_sink());
    power_now = 0; run(2500);
    assert(a_host());
    PASS("a computer the wrong way round is let take the other side, until its cable is out");

    int turns = 0;                        /* a keyboard: tried again, ever more rarely */
    for (int i = 0; i < 120; i++)
    {
        if (a_host()) { plug("6", "03"); turns++; } else unplug();
        run(1000);
    }
    printf("a device with no sound: asked %d times in two minutes\n", turns);
    assert(turns >= 3 && turns <= 8);
    unplug(); run(200000);

    power_now = 1; run(500); assert(a_sink());
    power_now = 0; run(2500); assert(a_host());
    PASS("a charger or a power bank charges the player, and out again the port looks");

    plug("7", "01"); assert(run(1000) == 1);
    on = false;
    assert(run(500) == 1 && a_sink() && !usb_out_owns_port() && !usb_out_device());
    w = role_writes; run(5000); assert(role_writes == w);
    PASS("switched off, the port is a Sink and left alone");
    return 0;
}
