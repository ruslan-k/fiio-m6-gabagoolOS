/* GabagoolOS internals. GPLv2+. */
/* bug reports */
/* Nothing here leaves the player by itself: the user makes a report and posts it.
 * Reports go public, so every line is scrubbed: no Bluetooth or Wi-Fi addresses,
 * network names, accounts, tokens, keys or server addresses. File names stay. */

/* What was last asked for, so a slow moment says what it was part of. */
static char sl_doing[64] = "starting";
static void sl_doing_is(const char *what, const char *detail)
{
    if (detail && detail[0]) snprintf(sl_doing, sizeof sl_doing, "%s: %s", what, detail);
    else snprintf(sl_doing, sizeof sl_doing, "%s", what);
}

/* Record lag: main-loop passes over 50 ms, overrun waits of the music's threads and
 * audio underruns, with what was happening. On until switched off; off is a 0 in the
 * file, kept across a restart (an old file holding an end time reads as on). */
#define LAG_FILE ROCKBOX_DIR "/gabagool/lag-until"
#define LAG_MS 50
static bool lag_rec = true;
static void lag_load(void)
{
    char b[24] = "";
    int fd = open(LAG_FILE, O_RDONLY);
    if (fd < 0) return;
    int n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n > 0) { b[n] = '\0'; lag_rec = atol(b) != 0; }
}
static void lag_set(int on)
{
    lag_rec = on;
    if (on) { remove(LAG_FILE); sl_log("lag: recording, every pass over %d ms and every underrun", LAG_MS); return; }
    int fd = open(LAG_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { write(fd, "0\n", 2); close(fd); }
    sl_log("lag: recording off");
}
static bool lag_on(void) { return lag_rec; }
/* a few lines a second at most: a slow screen should not fill the card */
static bool lag_room(void)
{
    static uint32_t from;
    static int lines, held;
    uint32_t now = sl_ms();
    if ((int32_t)(now - from) >= 10000)
    {
        if (held) sl_log("lag: %d more not written", held);
        from = now; lines = held = 0;
    }
    if (lines >= 30) { held++; return false; }
    lines++;
    return true;
}
static const char *lag_audio_now(char *b, size_t n)
{
    int st = audio_status();
    snprintf(b, n, "%s%s", !(st & AUDIO_STATUS_PLAY) ? "stopped" : (st & AUDIO_STATUS_PAUSE) ? "paused" : "playing",
             (st & AUDIO_STATUS_PLAY) ? (sl_out_is_bt() ? " over Bluetooth" : sl_usbc_on() ? " over USB-C" : " on the jack") : "");
    return b;
}
/* a main-loop pass: how long, and the step that took most of it */
static void lag_pass(uint32_t ms, const char *step, uint32_t step_ms)
{
    if (ms <= LAG_MS || !lag_on() || !lag_room()) return;
    char a[32];
    sl_log("lag: %u ms pass, %u ms in %s, doing %s; %s, %ld KiB free; slowest timer %p (%u ms)", (unsigned)ms, (unsigned)step_ms, step,
           sl_doing, lag_audio_now(a, sizeof a), sl_mem_available_kb(), lv_timer_slowest_cb, (unsigned)lv_timer_slowest_ms);
}
/* What held a wait up: our thread that ran longest without yielding, the player's CPU
 * time and pages read back in. A long wait with none of those was the system. */
#if defined(HIBY_R1) && !defined(SIMULATOR)
#include <sys/resource.h>
extern volatile unsigned long thread_longest_run_us;
extern const char * volatile thread_longest_run_name;
static struct rusage lag_ru;
static void lag_wait_begin(void)
{
    thread_longest_run_us = 0;
    getrusage(RUSAGE_SELF, &lag_ru);
}
static void lag_wait_why(char *b, size_t n)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    long cpu_us = (ru.ru_utime.tv_sec - lag_ru.ru_utime.tv_sec + ru.ru_stime.tv_sec - lag_ru.ru_stime.tv_sec) * 1000000L
                  + ru.ru_utime.tv_usec - lag_ru.ru_utime.tv_usec + ru.ru_stime.tv_usec - lag_ru.ru_stime.tv_usec;
    const char *who = thread_longest_run_name;
    snprintf(b, n, " (longest turn: '%s' %lu ms; the player's CPU %ld ms, %ld pages read back)",
             who ? who : "?", thread_longest_run_us / 1000, cpu_us / 1000, ru.ru_majflt - lag_ru.ru_majflt);
}
#else
static void lag_wait_begin(void) {}
static void lag_wait_why(char *b, size_t n) { (void)n; b[0] = '\0'; }
#endif
/* a wait the player's other threads (the music, the database) overran */
static void lag_wait(uint32_t asked_ms, uint32_t slept_ms)
{
    if (slept_ms <= asked_ms + LAG_MS || !lag_on() || !lag_room()) return;
    char a[32], why[128];
    lag_wait_why(why, sizeof why);
    sl_log("lag: asked to wait %u ms, the music's threads held on for %u%s, doing %s; %s", (unsigned)asked_ms,
           (unsigned)slept_ms, why, sl_doing, lag_audio_now(a, sizeof a));
}
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
unsigned int pcm_alsa_get_rate(void);
unsigned int pcm_alsa_get_xruns(void);
unsigned int pcm_alsa_trouble(char *buf, size_t size);
int pcm_alsa_state(void);
#else
static unsigned lag_test_xruns;
static unsigned int pcm_alsa_get_xruns(void) { return lag_test_xruns; }
static unsigned int pcm_alsa_get_rate(void) { return 44100; }
#endif
static unsigned lag_xruns_seen;
static void lag_audio(void)
{
    unsigned x = pcm_alsa_get_xruns();
    if (x == lag_xruns_seen) return;
    unsigned d = x - lag_xruns_seen;
    lag_xruns_seen = x;
    if (!lag_on() || !lag_room()) return;
    char a[32];
    /* the decoded music low: the decoder was starved here (the UI, the card);
     * not low: the output or the Bluetooth link lost it on the way */
    /* what else ran just before: the card's flush, a Bluetooth command */
    long bt_ago = -1;
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    if (hiby_bt_spawn_at)
    {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        bt_ago = t.tv_sec * 1000L + t.tv_nsec / 1000000L - hiby_bt_spawn_at;
    }
#endif
    sl_log("lag: %u audio underrun%s (%u in all), %u Hz, music buffer %s, doing %s; %s, %ld KiB free; "
           "card flushed %u ms ago in %u ms, a Bluetooth command %ld ms ago, screen %s", d, d == 1 ? "" : "s",
           x, pcm_alsa_get_rate(), pcmbuf_is_lowdata() ? "low" : "not low", sl_doing, lag_audio_now(a, sizeof a),
           sl_mem_available_kb(), (unsigned)(sl_ms() - card_sync_at), (unsigned)card_sync_took, bt_ago,
           wallpaper_screen_dark ? "off" : "on");
}

/* Tap to sound: from a play, resume, skip or list start to the song's clock moving,
 * logged while lag is recorded. A skip waits for the new song, a restart for the clock
 * to go back. An upper bound: a loop pass and 40 ms of sound late at most. */
static struct { uint32_t at, changed, drew_ms, waited_ms, list_ms, stop_ms; unsigned long el, first_el; const char *what; bool skip, first; char path[MAX_PATH]; } heard;
/* What the audio thread did since the start was asked for: each message and how long
 * handling it held the thread. apps/playback.c reports from its own thread (Rockbox's
 * threads take turns: no lock). Said only when the sound came late. */
#define HEARD_SLOW_MS 1000   /* a start with its cover waiting runs about 1.3 s */
static struct { uint32_t at; long id; unsigned ms; } heard_steps[20];
static int heard_nsteps;
void sl_audio_step(long id, unsigned ms)
{
    if (!heard.at || heard_nsteps >= (int)(sizeof heard_steps / sizeof heard_steps[0])) return;
    if (id == SYS_TIMEOUT && ms < 50) return;              /* the thread's idle beat */
    heard_steps[heard_nsteps].at = sl_ms() - heard.at;
    heard_steps[heard_nsteps].id = id;
    heard_steps[heard_nsteps++].ms = ms;
}
static const char *heard_step_name(long id)
{
    switch (id)
    {
    case Q_AUDIO_PLAY: return "play";
    case Q_AUDIO_STOP: return "stop";
    case Q_AUDIO_SKIP: return "skip";
    case Q_AUDIO_TRACK_CHANGED: return "track changed";
    case Q_AUDIO_FILL_BUFFER: return "fill buffer";
    case Q_AUDIO_BUFFERING: return "buffering";
    case Q_AUDIO_FINISH_LOAD_TRACK: return "tags read";
    case Q_AUDIO_HANDLE_FINISHED: return "handle read";
    case Q_AUDIO_CODEC_SEEK_COMPLETE: return "seek done";
    case Q_AUDIO_CODEC_COMPLETE: return "codec done";
    case SYS_TIMEOUT: return "idle";
    default: return NULL;
    }
}
static void heard_slow(unsigned long ms)
{
    char b[480];
    int n = snprintf(b, sizeof b, "play: slow start (%lu ms): the song changed after %u ms; the audio thread:", ms, (unsigned)heard.changed);
    for (int i = 0; i < heard_nsteps && n < (int)sizeof b - 40; i++)
    {
        const char *name = heard_step_name(heard_steps[i].id);
        if (name) n += snprintf(b + n, sizeof b - n, " +%u %s %u ms,", (unsigned)heard_steps[i].at, name, heard_steps[i].ms);
        else n += snprintf(b + n, sizeof b - n, " +%u #%ld %u ms,", (unsigned)heard_steps[i].at, heard_steps[i].id, heard_steps[i].ms);
    }
    if (!heard_nsteps) n += snprintf(b + n, sizeof b - n, " nothing told");
    else if (n > 0 && b[n - 1] == ',') b[--n] = '\0';
    if (n < (int)sizeof b - 60)
        snprintf(b + n, sizeof b - n, "; the interface drew %u ms and waited %u ms",
                 (unsigned)heard.drew_ms, (unsigned)heard.waited_ms);
    sl_log("%s", b);
}
/* A start sounds once the PCM buffer holds half a second of the new song
 * (apps/pcmbuf.c), and the decoder only runs while this loop waits: while a start
 * waits for its sound, the loop sleeps instead of drawing. */
static bool heard_waiting(void)
{
    int st = audio_status();
    return heard.at && (st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE);
}
static void heard_pass(uint32_t drew_ms, uint32_t waited_ms)
{
    if (!heard.at) return;
    heard.drew_ms += drew_ms;
    heard.waited_ms += waited_ms;
}
static void heard_ask(const char *what, bool skip)
{
    struct mp3entry *id3 = (audio_status() & AUDIO_STATUS_PLAY) ? audio_current_track() : NULL;
    heard.at = sl_ms();
    heard.changed = 0;
    heard.drew_ms = heard.waited_ms = heard.list_ms = heard.stop_ms = 0;
    heard_nsteps = 0;
    heard.what = what;
    heard.skip = skip;
    heard.first = false;
    snprintf(heard.path, sizeof heard.path, "%s", id3 ? id3->path : "");
    heard.el = id3 ? id3->elapsed : 0;
}
/* A cover put off until its song was open (apps/playback.c tells, from the
 * audio thread) and how long making it held that thread: said from here. */
static struct { unsigned ms; bool made, told; } heard_cover = { 0, false, true };
void sl_audio_cover(unsigned ms, bool made)
{
    heard_cover.ms = ms;
    heard_cover.made = made;
    heard_cover.told = false;
}
static const char *still_says(char *b, size_t n);
static void heard_before(uint32_t list_ms, uint32_t stop_ms)
{
    heard.list_ms = list_ms;
    heard.stop_ms = stop_ms;
}
static void heard_poll(void)
{
    if (!heard_cover.told)
    {
        heard_cover.told = true;
        if (lag_on()) sl_log("play: the cover was made after the sound, in %u ms%s", heard_cover.ms,
                             heard_cover.made ? "" : " (no picture came of it)");
    }
    if (!heard.at) return;
    uint32_t ms = sl_ms() - heard.at;
    if (ms > 10000)
    {
        if (lag_on()) { char b[400]; sl_log("play: no sound 10 s after %s; %s", heard.what, still_says(b, sizeof b)); heard_slow(ms); }
        heard.at = 0;
        return;
    }
    int st = audio_status();
    struct mp3entry *id3 = audio_current_track();
    if (!id3 || !(st & AUDIO_STATUS_PLAY) || (st & AUDIO_STATUS_PAUSE)) return;
    if (!heard.changed && strcmp(id3->path, heard.path)) heard.changed = ms ? ms : 1;   /* 0 is "not yet" */
    if (heard.skip && !strcmp(id3->path, heard.path) && id3->elapsed + 1000 > heard.el) return;
    if (!heard.first || id3->elapsed < heard.first_el)
    {
        heard.first = true;
        heard.first_el = id3->elapsed;
        return;
    }
    if (id3->elapsed < heard.first_el + 40) return;
    if (lag_on() && (heard.list_ms || heard.stop_ms))
        sl_log("play: sound within %lu ms of %s; before that its list took %u ms and the old song's stop %u ms",
               (unsigned long)ms, heard.what, (unsigned)heard.list_ms, (unsigned)heard.stop_ms);
    else if (lag_on()) sl_log("play: sound within %lu ms of %s", (unsigned long)ms, heard.what);
    if (lag_on() && ms >= HEARD_SLOW_MS) heard_slow(ms);
    heard.at = 0;
}

/* The output found no sound while a song played (pcmbuf_dry_count): logged with what
 * the buffer held, at most once in 10 s. A dropout plays silence, not an ALSA underrun. */
static void dry_poll(void)
{
    static unsigned seen;
    static uint32_t said_at;
    static bool said;
    unsigned n = pcmbuf_dry_count;
    if (n == seen) return;
    if (!is_playing()) { seen = n; return; }    /* the end of a list, a stop: not a dropout */
    if (said && (int32_t)(sl_ms() - said_at) < 10000) return;
    said = true;
    said_at = sl_ms();
    if (lag_on()) sl_log("audio: the output ran dry %u time%s while a song played (the music's buffer %s, %s)", n - seen, n - seen == 1 ? "" : "s",
                         pcmbuf_is_starved() ? "empty, refilling" : "filling again", sl_doing);
    seen = n;
}
/* Playing, but the song's time has not moved for 5 s: logged once a stretch with the
 * output's and audio thread's state, again when it moves, plus what the output noted
 * going wrong (firmware/target/hosted/pcm-alsa.c). Otherwise every part believes it plays. */
extern volatile long sl_audio_in, sl_audio_in_at;   /* apps/playback.c */
#define STILL_MS 5000
static struct { unsigned long el; uint32_t since; bool told; } still;
static const char *still_says(char *b, size_t n)
{
    long in = sl_audio_in;
    const char *name = in ? heard_step_name(in) : NULL;
    int k = snprintf(b, n, "the audio thread %s", in ? "has been in " : "is waiting, for ");
    if (in && name) k += snprintf(b + k, n - k, "'%s' for ", name);
    else if (in) k += snprintf(b + k, n - k, "#%ld for ", in);
    k += snprintf(b + k, n - k, "%ld ms; the music's buffer is %s", (long)(current_tick - sl_audio_in_at) * (1000 / HZ),
                  pcmbuf_is_lowdata() ? "low" : "not low");
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    static const char *const states[] = { "open, not set up", "set up, not prepared", "prepared", "running", "underrun",
                                          "draining", "paused", "suspended", "disconnected" };
    int ps = pcm_alsa_state();
    char why[112];
    unsigned troubles = pcm_alsa_trouble(why, sizeof why);
    k += snprintf(b + k, n - k, "; the output is %s at %u Hz, %s", ps == -2 ? "busy (its lock is held)" : ps < 0 ? "closed" : ps < 9 ? states[ps] : "in an unknown state",
                  pcm_alsa_get_rate(), pcm_is_playing() ? "taken as playing" : "not taken as playing");
    if (troubles) snprintf(b + k, n - k, "; its last trouble of %u: %s", troubles, why);
#endif
    return b;
}
static void still_poll(void)
{
#if defined(HIBY_LINUX) && !defined(SIMULATOR)
    /* a trouble that goes on is noted every second: a line each 10 s at most */
    static unsigned troubles_told;
    static uint32_t trouble_at;
    char why[112];
    unsigned troubles = pcm_alsa_trouble(why, sizeof why);
    if (troubles != troubles_told && (!trouble_at || sl_ms() - trouble_at >= 10000))
    {
        sl_log("audio: %s (%u since the last line)", why, troubles - troubles_told);
        troubles_told = troubles;
        trouble_at = sl_ms() | 1;
    }
#endif
    int st = audio_status();
    struct mp3entry *id3 = (st & AUDIO_STATUS_PLAY) && !(st & AUDIO_STATUS_PAUSE) ? audio_current_track() : NULL;
    uint32_t now = sl_ms();
    if (!id3 || id3->elapsed != still.el)
    {
        if (still.told) sl_log("play: the time moves again, %u s after it stopped", (unsigned)((now - still.since) / 1000));
        still.el = id3 ? id3->elapsed : 0;
        still.since = now;
        still.told = false;
        return;
    }
    if (still.told || now - still.since < STILL_MS) return;
    still.told = true;
    char a[32], b[400];
    sl_log("play: %s, but the time has stood at %lu:%02lu for %u s; %s", lag_audio_now(a, sizeof a),
           still.el / 60000, still.el / 1000 % 60, (unsigned)((now - still.since) / 1000), still_says(b, sizeof b));
}

/* the scrubber */
static bool rp_hex(char c) { return isxdigit((unsigned char)c); }
static bool rp_word(char c) { return isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.'; }
/* one line, in place: what could name a person, a place or an account goes */
/* A page's title that is one of our own phrases. The rest are somebody's: a network, headphones, a server. */
static const char *sl_tr_find(const char *s, int lang);
static bool rp_ours(const char *t) { return t && t[0] && sl_tr_find(t, 1) != NULL; }
/* a server's name, bare, on the lines that name them: ours and the services everybody uses stay */
static size_t rp_host(const char *line, const char *p)
{
    static const char *const known[] = { "github.com", "githubusercontent.com", "smallgapsstudio.com", "audioscrobbler.com",
                                         "last.fm", "listenbrainz.org", "apple.com" };
    static const char *const after[] = { " not reached", " connected after", " could not prove", " showed a different" };
    static const char *const before[] = { "answer's head from ", " from ", "did not go to ", "(" };
    size_t n = 0;
    while (rp_word(p[n]) || p[n] == ':') n++;
    while (n && (p[n - 1] == ':' || p[n - 1] == '.')) n--;
    if (n < 2) return 0;
    for (unsigned i = 0; i < ARRAYLEN(known); i++)
    {
        size_t k = strlen(known[i]);
        if (n >= k && !strncasecmp(p + n - k, known[i], k) && (n == k || p[n - k - 1] == '.')) return 0;
    }
    for (unsigned i = 0; i < ARRAYLEN(after); i++) if (!strncmp(p + n, after[i], strlen(after[i]))) return n;
    bool dot = memchr(p, '.', n) != NULL;
    for (unsigned i = 0; i < ARRAYLEN(before); i++)
    {
        size_t k = strlen(before[i]);
        if ((size_t)(p - line) >= k && !strncmp(p - k, before[i], k) && (dot || !strncmp(p + n, " after ", 7))) return n;
    }
    return 0;
}
static void sl_report_scrub(char *s, size_t cap)
{
    char out[1024];
    size_t o = 0;
    bool hosts = strstr(s, "tls: ") || strstr(s, "tailscale: ") || strstr(s, "mdns: ") || strstr(s, " not reached") || strstr(s, " connected after ") || strstr(s, " could not prove who") ||
                 strstr(s, "answer's head from ") || strstr(s, ": HTTP ") || strstr(s, "did not go to ") || strstr(s, "asked for again from ");
    static const char *const keys[] = { "password", "passwd", "psk", "token", "secret", "apikey", "api_key", "key",
                                        "ssid", "user", "username", "session", "sk", "name", "email", "bearer", "basic", "authorization" };
    /* Bluetooth, Wi-Fi and accounts: what they quote is a device's or a network's name */
    bool quoted = !strncmp(s, "bluetooth", 9) || !strncmp(s, "btrx", 4) || !strncmp(s, "wifi", 4) ||
                  !strncmp(s, "wireless", 8) || !strncmp(s, "scrobble", 8) || !strncmp(s, "subsonic", 8) ||
                  !strncmp(s, "remote", 6) || !strncmp(s, "dlna", 4) || strstr(s, "] bluetooth") ||
                  strstr(s, "] btrx") || strstr(s, "] wifi") || strstr(s, "] scrobble") || strstr(s, "] subsonic");
    for (size_t i = 0; s[i] && o + 16 < sizeof out; )
    {
        const char *p = s + i;
        /* what the player was doing: a page whose title is not a phrase of ours (logs of older builds hold them) */
        if (!strncmp(p, "a page: ", 8) && (i == 0 || p[-1] == ' '))
        {
            size_t e = 8;
            /* the line goes on with the music's state or the memory */
            while (p[e] && strncmp(p + e, "; stopped", 9) && strncmp(p + e, "; paused", 8) && strncmp(p + e, "; playing", 9) &&
                   !(p[e] == ',' && p[e + 1] == ' ' && isdigit((unsigned char)p[e + 2]))) e++;
            char t[128];
            snprintf(t, sizeof t, "%.*s", (int)(e - 8), p + 8);
            while (e > 8 && isspace((unsigned char)p[e - 1])) e--;
            t[LV_MIN(e - 8, sizeof t - 1)] = '\0';
            if (t[0] && !rp_ours(t))
            {
                o += snprintf(out + o, sizeof out - o, "a page: <name>");
                i += e;
                if (o >= sizeof out) { o = sizeof out - 1; break; }
                continue;
            }
        }
        if (hosts && rp_word(*p) && (i == 0 || !rp_word(p[-1])))
        {
            size_t n = rp_host(s, p);
            if (n)
            {
                o += snprintf(out + o, sizeof out - o, "<server>");
                i += n;
                if (o >= sizeof out) { o = sizeof out - 1; break; }
                continue;
            }
        }
        /* an address: aa:bb:cc:dd:ee:ff, or BlueZ's dev_AA_BB_... */
        bool mac = true;
        for (int k = 0; k < 17 && mac; k++)
            mac = k % 3 == 2 ? (p[k] == ':' || p[k] == '_' || p[k] == '-') : rp_hex(p[k]);
        if (mac && !rp_hex(p[17]) && (i == 0 || !rp_hex(p[-1])))
        {
            o += snprintf(out + o, sizeof out - o, "xx:xx:xx:xx:xx:xx");
            i += 17;
            continue;
        }
        /* a web address, a server's or a station's: its host and path go */
        if (!strncmp(p, "http://", 7) || !strncmp(p, "https://", 8))
        {
            o += snprintf(out + o, sizeof out - o, "<address>");
            while (s[i] && s[i] != ' ' && s[i] != ')' && s[i] != '"' && s[i] != '\'' && s[i] != ',') i++;
            continue;
        }
        /* an e-mail address */
        if (rp_word(*p) && (i == 0 || !rp_word(p[-1])))
        {
            size_t j = i;
            while (rp_word(s[j])) j++;
            if (s[j] == '@' && rp_word(s[j + 1]))
            {
                for (j++; rp_word(s[j]); j++);
                o += snprintf(out + o, sizeof out - o, "<email>");
                i = j;
                continue;
            }
        }
        /* an IPv4 address */
        if (isdigit((unsigned char)*p) && (i == 0 || !rp_word(p[-1])))
        {
            int dots = 0;
            size_t j = i;
            while (isdigit((unsigned char)s[j]) || (s[j] == '.' && isdigit((unsigned char)s[j + 1]))) dots += s[j++] == '.';
            if (dots == 3 && !rp_word(s[j]))
            {
                o += snprintf(out + o, sizeof out - o, "x.x.x.x");
                i = j;
                continue;
            }
        }
        /* key=value, key: value, "key":"value" */
        if (isalpha((unsigned char)*p) && (i == 0 || !rp_word(p[-1])))
        {
            size_t j = i;
            while (isalnum((unsigned char)s[j]) || s[j] == '_') j++;
            size_t kl = j - i;
            bool secret = false;
            for (unsigned k = 0; k < ARRAYLEN(keys) && !secret; k++)
                secret = strlen(keys[k]) == kl && !strncasecmp(p, keys[k], kl);
            size_t v = j;
            if (secret && s[v] == '"') v++;
            if (secret && (s[v] == '=' || s[v] == ':'))
            {
                v++;
                while (s[v] == ' ' || s[v] == '"' || s[v] == '\'') v++;
                if (s[v])
                {
                    /* the value grows into its stand-in: a line full of short ones has no room left */
                    if (o + (v - i) + sizeof "<hidden>" + 16 > sizeof out) break;
                    memcpy(out + o, p, v - i);
                    o += v - i;
                    o += snprintf(out + o, sizeof out - o, "<hidden>");
                    while (s[v] && s[v] != ' ' && s[v] != ',' && s[v] != '&' && s[v] != '"' && s[v] != '\'' && s[v] != ')') v++;
                    i = v;
                    continue;
                }
            }
        }
        /* a quoted name, on the lines that name devices and networks */
        if (quoted && (*p == '\'' || *p == '"'))
        {
            const char *e = strchr(p + 1, *p);
            if (e)
            {
                o += snprintf(out + o, sizeof out - o, "%c<name>%c", *p, *p);
                i = e - s + 1;
                continue;
            }
        }
        out[o++] = s[i++];
    }
    out[LV_MIN(o, sizeof out - 1)] = '\0';
    strlcpy(s, out, cap);
}

/* the report */
extern const char rbversion[];           /* the build: its commit and day */
static bool rp_put(int fd, const char *s) { return write(fd, s, strlen(s)) == (ssize_t)strlen(s); }
/* the last `tail` bytes of a file, line by line through the scrubber */
static void rp_file(int fd, const char *title, const char *path, long tail)
{
    char head[160];
    snprintf(head, sizeof head, "\n----- %s -----\n", title);
    rp_put(fd, head);
    int in = open(path, O_RDONLY);
    if (in < 0) { rp_put(fd, "(none)\n"); return; }
    long size = lseek(in, 0, SEEK_END);
    long from = size > tail ? size - tail : 0;
    lseek(in, from, SEEK_SET);
    static char buf[4096], line[1024];
    size_t ln = 0;
    bool skip = from > 0;                /* a line cut in two at the start: from the next */
    int n;
    while ((n = read(in, buf, sizeof buf)) > 0)
        for (int i = 0; i < n; i++)
        {
            char c = buf[i];
            if (c != '\n' && ln + 1 < sizeof line) { line[ln++] = c; continue; }
            if (c != '\n') continue;     /* an over-long line: its end goes */
            line[ln] = '\0';
            ln = 0;
            if (skip) { skip = false; continue; }
            sl_report_scrub(line, sizeof line);
            rp_put(fd, line);
            rp_put(fd, "\n");
        }
    if (ln && !skip) { line[ln] = '\0'; sl_report_scrub(line, sizeof line); rp_put(fd, line); rp_put(fd, "\n"); }
    close(in);
}
#ifndef SL_CARD_ROOT
#define SL_CARD_ROOT ""   /* the card is the R1's / (sloppy.c says so too, further down) */
#endif
/* Makes the report on the card's top and returns its path (in `path`). */
static bool sl_report_write(char *path, size_t n)
{
    struct tm *tm = get_time();
    snprintf(path, n, SL_CARD_ROOT "/gabagool-report-%04d-%02d-%02d-%02d%02d.txt", tm->tm_year + 1900, tm->tm_mon + 1,
             tm->tm_mday, tm->tm_hour, tm->tm_min);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { sl_log("report: %s not made, errno %d", path, errno); sloppy_card_error(errno); return false; }
    char b[512], a[32];
    unsigned long peak, rss = sl_perf_rss_kb(&peak);
    snprintf(b, sizeof b,
             "GabagoolOS bug report\n"
             "Version: %s (%s)\n"
             "Build: %s\n"
             "Player: FiiO M6, chip %s, wireless %s\n"
             "Made: %04d-%02d-%02d %02d:%02d, up %lu min\n"
             "Memory: %ld KiB free, the player %lu KiB (peak %lu), %ld KiB kept for the music\n"
             "Audio: %s, %u Hz, %u underruns since start\n"
             "Record lag: %s\n"
             "Doing: %s\n",
             SL_VERSION, SL_UPDATE_NAME, rbversion,
             sl_net_soc_name(sl_net_soc_id()), sl_net_wireless_aic() ? "AIC8800" : "Broadcom",
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min,
             (unsigned long)(current_tick / HZ / 60),
             sl_mem_available_kb(), rss, peak, sl_mem_floor_kb(),
             lag_audio_now(a, sizeof a), pcm_alsa_get_rate(), pcm_alsa_get_xruns(),
             lag_rec ? "on" : "off", sl_doing);
    sl_report_scrub(b, sizeof b);
    rp_put(fd, b);
    rp_file(fd, "crash.log (crashes and freezes, newest last)", ROCKBOX_DIR "/crash.log", 16 * 1024);
    rp_file(fd, "sloppy.prev2.log (two starts before)", ROCKBOX_DIR "/gabagool/sloppy.prev2.log", 32 * 1024);
    rp_file(fd, "sloppy.prev.log (the start before)", ROCKBOX_DIR "/gabagool/sloppy.prev.log", 64 * 1024);
    rp_file(fd, "sloppy.log (this start)", ROCKBOX_DIR "/gabagool/sloppy.log", 96 * 1024);
    /* a crash's report that waited for Wi-Fi: the start that ended badly,
     * further back than the two above */
    int pf = open(ROCKBOX_DIR "/gabagool/report-pending", O_RDONLY);
    if (pf >= 0)
    {
        char n[8] = "";
        int got = read(pf, n, sizeof n - 1);
        close(pf);
        int back = got > 0 ? atoi(n) : 1;
        if (back >= 3 && back <= 8)
        {
            char p[64], t[96];
            snprintf(p, sizeof p, ROCKBOX_DIR "/gabagool/sloppy.prev%d.log", back);
            snprintf(t, sizeof t, "sloppy.prev%d.log (the start that ended badly, %d starts before)", back, back);
            rp_file(fd, t, p, 64 * 1024);
        }
    }
    rp_put(fd, "\n----- end -----\n");
    close(fd);
    sl_log("report: made %s", path);
    return true;
}
static void report_make_cb(lv_event_t *e)
{
    (void)e;
    char path[MAX_PATH], b[160];
    if (!sl_report_write(path, sizeof path)) { toast_warn("The bug report could not be saved"); return; }
    const char *name = strrchr(path, '/');
    snprintf(b, sizeof b, sl_tr("Bug report saved on the card: %s"), name ? name + 1 : path);
    toast(b);
}

/* reports sent over Wi-Fi */
/* On the FiiO M6 fork, do not prompt or upload reports to upstream's HiBy R1
 * receiver; local bug reports on the SD card ("Make a bug report") stay enabled. */
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
static void rs_tick(void)
{
    sl_unclean_start = false;
}
#else
/* A report leaves the player only when asked: Send a report now, or Send crash reports
 * (off by default) on the next Wi-Fi. The scrubbed file goes over verified HTTPS to the
 * studio's receiver, which answers a short code for the issue; a sent file is removed. */
#define RS_URL "https://smallgapsstudio.com/gabagoolos/report"
#define RS_PENDING ROCKBOX_DIR "/gabagool/report-pending"
#define RS_CAP (240 * 1024)
static struct {
    pthread_t th;
    volatile bool busy, done;
    bool manual;
    int status;
    char path[MAX_PATH], code[24], why[96], answer[256];
} rs;
static int rs_retry_ms = 1000;           /* a second; the tests make it a millisecond */
static uint32_t rs_next_try;             /* a crash's report after a failed try: not before this */
static bool rs_sink(void *ctx, const char *d, size_t n)
{
    (void)ctx;
    size_t have = strlen(rs.answer);
    if (n > sizeof rs.answer - 1 - have) n = sizeof rs.answer - 1 - have;
    memcpy(rs.answer + have, d, n);
    rs.answer[have + n] = '\0';
    return true;
}
/* {"code":"GB-7K2Q"}: letters, digits and dashes only */
static void rs_code(const char *answer, char *out, size_t cap)
{
    out[0] = '\0';
    const char *c = strstr(answer, "\"code\"");
    if (!c || !(c = strchr(c + 6, '"'))) return;
    size_t n = 0;
    for (c++; *c && *c != '"' && n + 1 < cap; c++)
    {
        if (!isalnum((unsigned char)*c) && *c != '-') { n = 0; break; }
        out[n++] = *c;
    }
    out[n] = '\0';
}
static void *rs_run(void *unused)
{
    (void)unused;
    rs.status = -1;
    rs.why[0] = rs.answer[0] = '\0';
    char *body = malloc(RS_CAP + 1);
    int fd = body ? open(rs.path, O_RDONLY) : -1;
    ssize_t got = fd >= 0 ? read(fd, body, RS_CAP) : -1;
    if (fd >= 0) close(fd);
    if (got > 0)
    {
        body[got] = '\0';
        char ua[48];
        snprintf(ua, sizeof ua, "GabagoolOS/%s", SL_VERSION);
        struct sl_net_req r;
        memset(&r, 0, sizeof r);
        /* Wi-Fi just back from resting can be slow to resolve names: a failed
         * connection is retried four times in about half a minute before giving up */
        static const int wait_s[] = { 0, 3, 6, 10 };
        for (int k = 0; k < (int)ARRAYLEN(wait_s); k++)
        {
            if (wait_s[k]) usleep((useconds_t)wait_s[k] * rs_retry_ms * 1000);
            memset(&r, 0, sizeof r);
            r.method = "POST"; r.url = RS_URL; r.ua = ua; r.body = body; r.ctype = "text/plain; charset=utf-8";
            r.timeout_ms = 30000; r.sink = rs_sink;
            rs.answer[0] = '\0';
            rs.status = sl_net_http_req(&r);
            snprintf(rs.why, sizeof rs.why, "%s%s", k ? "after retries: " : "", r.why);
            if (rs.status > 0 || r.cert_bad) break;   /* an answer, or a server that can't prove itself: no point again */
        }
        rs_code(rs.answer, rs.code, sizeof rs.code);
    }
    else snprintf(rs.why, sizeof rs.why, "the report could not be read");
    free(body);
    rs.done = true;
    return NULL;
}
static bool rs_start(bool manual)
{
    if (rs.busy || !sl_report_write(rs.path, sizeof rs.path)) return false;
    rs.manual = manual;
    rs.done = false;
    rs.code[0] = '\0';
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);   /* the TLS handshake's own */
    rs.busy = pthread_create(&rs.th, &a, rs_run, NULL) == 0;
    pthread_attr_destroy(&a);
    if (!rs.busy) remove(rs.path);
    return rs.busy;
}
/* the code, big, to be given with the issue */
static void rs_sent_page(void)
{
    lv_obj_t *p, *body = page_new("Report sent", &p);
    lv_obj_t *c = lv_label_create(body);
    lv_label_set_text(c, rs.code);
    lv_obj_set_style_text_font(c, &ss_bold_56, 0);
    lv_obj_set_style_text_color(c, lv_color_hex(C_TEXT), 0);
    lv_obj_set_width(c, lv_pct(100));
    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(c, SL_INSET, 0);
    opt_note_centred(body, "Give this code with your GitHub issue or message, so your report can be found.");
    page_push(p);
}
static void rs_ask(void);
static void rs_tick(void)
{
    if (rs.busy && rs.done)
    {
        pthread_join(rs.th, NULL);
        rs.busy = false;
        bool ok = rs.status == 200 && rs.code[0];
        sl_log("report: %s, %s (HTTP %d%s%s)", rs.manual ? "sent when asked" : "a crash's, sent by itself", ok ? rs.code : "not sent",
               rs.status, rs.why[0] ? ", " : "", rs.why);
        if (ok || !rs.manual) remove(rs.path);   /* a failed one asked for stays on the card, to post by hand */
        if (ok && !rs.manual) remove(RS_PENDING);
        static int fails;                /* a crash's report: 10 min, then 20, 40... up to 5 h 20 min apart */
        if (!rs.manual) fails = ok ? 0 : fails + 1;
        if (!ok && !rs.manual) rs_next_try = sl_ms() + (10u * 60 * 1000 << (fails < 6 ? fails - 1 : 5));
        if (rs.manual)
        {
            if (ok) rs_sent_page();
            else toast_warn("The report could not be sent. It's on the card instead");
        }
        return;
    }
    if (!global_settings.sloppy_crash_asked && global_settings.sloppy_crash_send)
    {   /* turned on already: nothing to ask */
        global_settings.sloppy_crash_asked = 1;
        settings_save();
    }
    if (!global_settings.sloppy_crash_asked && !acts && npages == 1 && !lv_obj_has_flag(pages[0], LV_OBJ_FLAG_HIDDEN) &&
        !wallpaper_screen_dark && !sl_power_hides_ui() && !overlay_visible() && !qp_is_visible() && sl_ms() > 15000 && lib_ready())
        rs_ask();
    if (sl_unclean_start)
    {
        sl_unclean_start = false;
        if (global_settings.sloppy_crash_send)
        {
            int fd = open(RS_PENDING, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) { (void)!write(fd, "1", 1); close(fd); }   /* the start that ended badly: the one before */
        }
    }
    int fd;
    if (!rs.busy && global_settings.sloppy_crash_send && wf_st.connected && (fd = open(RS_PENDING, O_RDONLY)) >= 0 && !close(fd) &&
        (!rs_next_try || (int32_t)(sl_ms() - rs_next_try) >= 0))
        rs_start(false);
}
/* Once, after the first start of a version that has it: may reports go by
 * themselves? Asked on the home screen with nothing else up; either answer
 * (or none) means it is never asked again. Off unless they say yes. */
static void rs_ask_cb(lv_event_t *e)
{
    int yes = (int)(intptr_t)lv_event_get_user_data(e);
    acts_close();
    global_settings.sloppy_crash_send = yes;
    settings_save();
    sl_log("report: asked at start, %s", yes ? "yes, send them" : "no thanks");
    if (yes) toast("Thank you. Reports go by themselves now");
}
static void rs_ask(void)
{
    global_settings.sloppy_crash_asked = 1;
    settings_save();
    acts_begin();
    lyr_sheet_head("Help make GabagoolOS better", "GabagoolOS is still a work in progress, and we're working to fix it and make it better for you. "
                   "If something goes wrong, can it send us a report by itself? It's totally optional, and you can change it any time in Settings > System.");
    lv_obj_t *head = lv_obj_get_child(acts, 0), *title = lv_obj_get_child(head, 0);
    /* the title keeps clear of the heart, which sits in its corner (Arabic ran into it) */
    if (sl_ui_rtl()) lv_obj_set_style_pad_left(title, 40, 0); else lv_obj_set_style_pad_right(title, 40, 0);
    /* what goes along, before the answer: the line Bug reports has */
    lv_obj_t *what = text(head, "A report leaves out network names, passwords, accounts and server addresses. Song and file names stay, so we can see what played.", &ss_regular_16, C_SUB);
    lv_obj_set_width(what, lv_pct(100));
    lv_obj_set_style_pad_top(what, SL_SP_XS, 0);
    if (sl_ui_rtl()) lv_obj_set_style_text_align(what, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *heart = sl_icon(head, IC_HEART, 28, 0xe0455f, 0);
    if (heart) lv_obj_add_flag(heart, LV_OBJ_FLAG_FLOATING), lv_obj_align(heart, sl_ui_rtl() ? LV_ALIGN_TOP_LEFT : LV_ALIGN_TOP_RIGHT, 0, 0);
    acts_row_cb(LV_SYMBOL_OK, "Yes, send reports", rs_ask_cb, 1);
    acts_row_cb(LV_SYMBOL_CLOSE, "No thanks", rs_ask_cb, 0);
    acts_show();
}
static void rs_set(int on)
{
    global_settings.sloppy_crash_send = on;
    settings_save();
    if (!on) remove(RS_PENDING);
}
static void report_send_cb(lv_event_t *e)
{
    (void)e;
    if (rs.busy) { toast("The report is on its way"); return; }
    if (!wf_st.connected) { toast_warn("Connect to Wi-Fi first"); return; }
    if (rs_start(true)) toast("Sending the report");
    else toast_warn("The bug report could not be saved");
}
#endif
