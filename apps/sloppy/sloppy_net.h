/* GabagoolOS networking: Wi-Fi, the clock, file transfer, AirPlay and DLNA.
 * Plain POSIX, no Rockbox headers: every call here that blocks runs on a
 * raw pthread, and the Rockbox side only uses the non-blocking ones. */
#ifndef SLOPPY_NET_H
#define SLOPPY_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SL_WIFI_MAX 24

struct sl_wifi_status {
    bool on;                 /* the radio is up */
    bool connected;          /* associated and has an address */
    char ssid[33];
    char ip[16];
};

struct sl_wifi_ap {
    char ssid[33];
    int signal;              /* dBm */
    bool secure;
    bool saved;
};

/* Wi-Fi (blocking) */
bool sl_net_wifi_power(bool on);
void sl_net_wifi_status(struct sl_wifi_status *s);
int  sl_net_wifi_scan(struct sl_wifi_ap *aps, int max);
void sl_net_wifi_cancel_scan(void);
const char *sl_net_wifi_last_error(void);
const char *sl_net_wifi_detail(void);      /* kernel detail for the last failure, or "" */
bool sl_net_wifi_radio_missing(void);      /* no wlan0: detached at boot (never blocks) */
bool sl_net_ssh_active(void);              /* established SSH on port 22/2222 (M6) */
bool sl_net_wifi_connect(const char *ssid, const char *psk);
/* the same, for a network typed in by hand: hidden ones answer only a
 * probe that names them (wpa_supplicant's scan_ssid) */
bool sl_net_wifi_connect_ex(const char *ssid, const char *psk, bool hidden);
bool sl_net_wifi_forget(const char *ssid);

/* Which wireless chip: X1600EN (0x4a00) and X1600HN (0x4900) have an AIC8800D40,
 * which needs the 2.0-based boot menu's driver; without it both radios say why.
 * Never blocks: one small sysfs read, kept. -1 when the kernel does not say. */
int  sl_net_soc_id(void);
const char *sl_net_soc_name(int id);       /* "X1600E", "X1600EN", "X1600HN" or "unknown" */
bool sl_net_wireless_aic(void);            /* an AIC8800 unit, driven or not */
int  sl_net_aic_state(void);               /* 1 HiBy 2.0's AIC driver is ready, 0 not on this system, -1 failed to load */
bool sl_net_wireless_unsupported(void);    /* an AIC8800 unit this system cannot drive */
void sl_net_wireless_probe(char *out, size_t n);   /* for sloppy.log: the id, the chip, the SDIO drivers */
int  sl_net_soc_parse(const char *s);       /* the file's text: "0x4a00", "4a00" or 18944 */
extern int sl_net_soc_fake;                /* the harness's stand-in id; -1 reads the kernel */
extern int sl_net_aic_fake;                /* the harness's stand-in sl_net_aic_state(); -2 looks */

/* The card's root as the C library sees it ("/" to Rockbox) */
const char *sl_net_card_root(void);

/* Set the clock from the internet; true when it was set (blocking) */
bool sl_net_ntp(void);

/* A web address's text into out (blocking): its length, or -1 when it
 * did not come; longer answers are cut at cap - 1 */
int sl_net_get(const char *url, char *out, size_t cap);

/* Lyrics for one song from LRCLIB, as .lrc text in out (blocking); false
 * when it has none or the network did not answer */

/* The certificate a home server showed first is remembered, one for all its ports: forget this address's */
void sl_net_tls_forget(const char *url);
bool sl_net_same_host(const char *a, const char *b);   /* two web addresses, whatever their ports */

/* The stock transfer page off port 4399, if an older version left it running (blocking) */
void sl_net_share_stop(void);

/* AirPlay receiver. Start/stop block; the rest never does. The stream is
 * 44.1 kHz 16-bit stereo. */
bool sl_net_airplay_start(const char *name);
void sl_net_airplay_stop(void);
size_t sl_net_airplay_read(int16_t *dst, size_t frames);
uint32_t sl_net_airplay_idle_ms(void);   /* since the last audio arrived */
struct sl_airplay_song { char title[160], artist[160], album[160], cover[96]; };   /* cover: a JPEG in memory's own folder, "" none */
bool sl_net_airplay_song(struct sl_airplay_song *s);   /* true: the phone said something new, now in s */
unsigned char *sl_net_airplay_cover(const char *path, int *n);

/* DLNA renderer. Commands are for the Rockbox thread to carry out; the
 * Rockbox thread reports back what is playing. */
enum sl_dlna_cmd_type { SL_DLNA_NONE, SL_DLNA_LOAD, SL_DLNA_PLAY, SL_DLNA_PAUSE,
                        SL_DLNA_STOP, SL_DLNA_SEEK, SL_DLNA_VOLUME, SL_DLNA_NEXT };
struct sl_dlna_cmd {
    int type;
    long value;              /* SEEK: ms, VOLUME: percent, LOAD: ms to start at */
    char path[128];          /* LOAD: the song, as Rockbox names it (it may still be coming), "" it cannot be played (value 1: the card is full);
                              * NEXT: the one that follows it, "" none after all */
    char title[96];
};
struct sl_dlna_state {
    int playing;             /* 0 stopped, 1 playing, 2 paused */
    long elapsed_ms, length_ms;
    int volume;              /* percent */
    unsigned no;             /* the number in its name (SL_CAST_DIR "/cast-<no>.flac") */
    bool other;              /* the player plays something of its own */
};
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
extern int sl_net_dlna_test_port;     /* a test's: this computer alone hears of it */
extern bool sl_net_test_full;         /* a test's: no room for a song on the card */
#endif
bool sl_net_dlna_start(const char *name);
void sl_net_dlna_stop(void);
bool sl_net_dlna_poll(struct sl_dlna_cmd *cmd);
void sl_net_dlna_report(const struct sl_dlna_state *st);
bool sl_net_dlna_busy(void);          /* what a phone sent is on its way */

/* Scrobbling: one worker thread does every file write and request. None of these
 * block, except sl_net_scrobble_flush (up to ms) and sl_net_scrobble_hold (a write). */
#include "sloppy_recall_state.h"
enum { SL_SCROB_UNTESTED, SL_SCROB_TESTING, SL_SCROB_GOOD, SL_SCROB_BAD, SL_SCROB_NO_ANSWER };
struct sl_scrobble_status {
    int queued;              /* listens waiting on the card for ListenBrainz */
    int sent;                /* listens it accepted since start-up */
    uint32_t last_sent;      /* UNIX time of the last accepted request; 0 none yet */
    bool has_token, token_bad;
    int test;                /* SL_SCROB_*: the last token check */
    char user[48];           /* the ListenBrainz name the token belongs to */
    char error[72];          /* the last problem in fixed words; "" none */
    unsigned test_seq;       /* moves when a token check ends */
    unsigned fail_seq;       /* moves on a problem worth telling the user */
    /* Last.fm */
    int lfm;                 /* SL_LFM_OUT, SL_LFM_IN or SL_LFM_LOST (Last.fm ended the session) */
    int lfm_queued, lfm_sent;
    uint32_t lfm_last_sent;
    bool lfm_keyless;        /* this build carries no API key */
    char lfm_user[48];       /* the account signed in */
    char lfm_error[72];      /* the last problem, in fixed words */
    int lfm_auth;            /* SL_LFM_AUTH_*: a sign-in under way */
    char lfm_url[160];       /* SL_LFM_AUTH_WAIT: the address the phone opens */
    unsigned lfm_auth_seq, lfm_fail_seq;
};
enum { SL_LFM_OUT, SL_LFM_IN, SL_LFM_LOST };
enum { SL_LFM_AUTH_IDLE, SL_LFM_AUTH_TOKEN, SL_LFM_AUTH_WAIT, SL_LFM_AUTH_CHECKING, SL_LFM_AUTH_OK, SL_LFM_AUTH_FAILED };
void sl_net_scrobble_start(void);
void sl_net_scrobble_config(bool listenbrainz, bool log, bool lastfm);
/* Last.fm: a sign-in with a phone (a QR code of the address in lfm_url) or
 * with a name and password, a sign-in given up, signing out */
void sl_net_lastfm_signin_phone(void);
void sl_net_lastfm_signin_password(const char *user, const char *pass);
void sl_net_lastfm_signin_cancel(void);
void sl_net_lastfm_signout(void);
void sl_net_lastfm_reload_keys(void);              /* re-check card key files without rebooting */
extern const char *sl_lastfm_key, *sl_lastfm_secret;   /* "" until the card's keys file is read, and without one */
extern unsigned sl_lastfm_poll_ms;
void sl_net_scrobble_token(const char *token);     /* "" forgets it */
void sl_net_scrobble_online(bool up);              /* Wi-Fi connected */
void sl_net_scrobble_hold(bool hold);              /* USB mode: hands off the card (a DLNA download too) */
bool sl_net_scrobble_add(const struct sl_listen *l);
void sl_net_scrobble_now(const struct sl_listen *l);
void sl_net_scrobble_test(void);
void sl_net_scrobble_status(struct sl_scrobble_status *s);
bool sl_net_scrobble_busy(void);                   /* online scrobble flush in progress: pause Wi-Fi rest/sleep */
bool sl_net_scrobble_message(char *out, size_t n); /* a line for the log */
void sl_net_scrobble_poll(void);                   /* the simulator's worker runs here */
bool sl_net_scrobble_flush(int ms);                /* listens handed over are on the card */
/* "Bring back lost plays", on the same worker: a look counts the plays one place has and the history has
 * not and writes nothing; add puts what it found in. look takes songs (malloc'd, one per library song)
 * and lets go of them. drop: given up, or done with. */
enum { SL_RECALL_CARD, SL_RECALL_LASTFM, SL_RECALL_LISTENBRAINZ, SL_RECALL_SOURCES };
enum { SL_RECALL_IDLE, SL_RECALL_LOOKING, SL_RECALL_FOUND, SL_RECALL_ADDING, SL_RECALL_ADDED, SL_RECALL_REMOVING, SL_RECALL_REMOVED, SL_RECALL_FAILED };
struct sl_recall_status {
    int state, src;
    int checked;             /* listens read so far */
    int found, added, unknown;   /* unknown: of songs not in the library now */
    int removed;
    uint32_t from, to;       /* the found plays' first and last time */
    bool no_log, not_utc;    /* card: nothing to look in, or another player's, its times not UTC */
    bool cut;                /* ListenBrainz: there are listens older than those looked at */
    const char *error;       /* SL_RECALL_FAILED: why, in fixed words */
};
/* 0 leaves Last.fm out of it (its row, its words, its requests). Since 1 December 2026 Last.fm answers
 * user.getRecentTracks only to a key whose owner has Pro (error 33 to the others); scrobbling needs none */
#ifndef SL_RECALL_LASTFM_ON
#define SL_RECALL_LASTFM_ON 0
#endif
extern unsigned sl_recall_gap_ms;
void sl_net_recall_look(int src, struct sl_hr_song *songs, int n);
void sl_net_recall_add(void);
void sl_net_recall_drop(void);
void sl_net_recall_undo(void);     /* the plays the adds brought go out again */
int sl_net_recall_added(void);     /* how many of them there are */
void sl_net_recall_status(struct sl_recall_status *s);
void sl_net_history_lock(bool on);   /* around the UI's own writes to plays.dat: an add ends with a rename over it */
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
/* the tests answer requests: returns the HTTP status, -1 for no answer */
extern int (*sl_net_scrobble_fake)(const char *url, const char *auth, const char *body, char *out, size_t cap);
#endif

/* A GET for the library jobs: text into out, or bytes into the file at
 * path; the HTTP status, -1 with no answer. Blocking: a worker thread's. */
int sl_net_http_get(const char *url, const char *ua, char *out, size_t cap, const char *path, int timeout_ms);
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
extern int (*sl_net_http_fake)(const char *url, char *out, size_t cap, const char *path);   /* the tests' internet */
#endif
/* A GET read as it comes: sink gets the body a slice at a time (false
 * from it ends the request, as do *stop and timeout_ms of silence). The
 * HTTP status, -1 with no answer. Blocking: a worker thread's. */
#define SL_NET_UNPROVEN (-2)               /* the server could not prove who it is: nothing was sent */
int sl_net_http_stream_checked(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                               void *ctx, volatile bool *stop);   /* for addresses that carry a secret; or SL_NET_UNPROVEN */
bool sl_net_tls_checked(void);            /* HTTPS here can tell who a server is */
int sl_net_http_stream(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                       void *ctx, volatile bool *stop);
/* The same for public things (a feed, its picture): OpenSSL with the server checked,
 * up to seven redirects to any host; wget without OpenSSL. why (may be NULL): for the log. */
int sl_net_http_stream_follow(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                              void *ctx, volatile bool *stop, char *why, size_t why_cap);
/* A download that runs by itself (wget -c: a part on the card is carried
 * on). Start and poll never block; poll says 0 while it comes, then the
 * HTTP status (200/206 whole, -1 failed). Stop kills it, the part kept. */
struct sl_net_dl { int pid, fd, status; size_t n; char report[1024], url[512], path[400]; void *job;
                   int stream; bool full, changed; };   /* the song it is, for the player; the card is full; the server has another song there now */
bool sl_net_dl_start(struct sl_net_dl *d, const char *url, const char *ua, const char *path);
/* The same for an address that carries a password or token (Subsonic, Jellyfin,
 * Audiobookshelf): HTTPS goes through OpenSSL on a thread of its own, the server
 * proving who it is first; wget only for plain http. */
bool sl_net_dl_start_checked(struct sl_net_dl *d, const char *url, const char *ua, const char *path);
/* ...and for a podcast's episode: http or https through OpenSSL whenever the
 * player has it, a long chain of trackers' redirects followed to any host */
bool sl_net_dl_start_follow(struct sl_net_dl *d, const char *url, const char *ua, const char *path);
/* A song that plays while it comes (sloppy_stream.h: id, from sl_stream_begin): our own socket
 * for http and https. What it gets is told there as it is written; dropped Wi-Fi and a server
 * that stops are tried again from where it was for a minute, a server that sends it from the
 * start again is compared with what is here. least: fewer bytes than this without a length
 * are a song cut short, not a whole one (0 not known). The owner ends the stream itself. */
struct sl_net_song { int id; long long least; const char *headers; bool any_host, not_self, allow_tailscale, has_creds; };
bool sl_net_dl_start_song(struct sl_net_dl *d, const char *url, const char *ua, const char *path, const struct sl_net_song *w);
void sl_net_dl_why(const struct sl_net_dl *d, char *out, size_t cap);   /* after a failed end: what went wrong */
int  sl_net_dl_poll(struct sl_net_dl *d);
void sl_net_dl_stop(struct sl_net_dl *d);
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
extern size_t sl_net_http_fake_len;      /* a fake's answer of bytes: their count (0: text, strlen) */
/* the tests' downloads: called each poll with the part's size so far; 0 more to come
 * (it adds a slice to path), else the status it ends with */
extern int (*sl_net_dl_fake)(const char *url, const char *path, long long have);
extern bool sl_net_follow_real;          /* the _follow ones over a real socket (a test's own server), not the fakes */
#endif

/* One request of any method over our own socket. headers: "Name: value\r\n" lines;
 * the body goes to sink a slice at a time. Same-host redirects only (310 otherwise).
 * HTTP status, -1 with no answer. Blocking, *stop heard within a second. */
struct sl_net_req {
    const char *method, *url, *ua, *headers, *body, *ctype;
    int timeout_ms;
    volatile bool *stop;
    bool (*sink)(void *ctx, const char *data, size_t n);
    void *ctx;
    long long date;
    bool https_failed;
    bool cert_bad;                        /* the server could not prove who it is: nothing was sent */
    int status;                           /* the answer's status, set before its body reaches sink */
    bool any_cert;                        /* set: no secret goes out and what comes back is checked otherwise (a signed update) */
    const char *trace;                    /* set: each step of the way is logged under this name */
    bool any_host;                        /* its headers are no sign-in: redirects may lead to another host */
    bool public_only;                     /* an address a stranger may have written: never into loopback, home network, or Tailnet */
    bool https_only;                      /* refuse plaintext http:// (even on redirect) */
    bool allow_tailscale;                 /* explicitly configured home server: may route via Tailscale proxy */
    bool has_creds;                       /* carries auth secret in URL/headers: never redirect cross-host or downgrade */
    char why[96];                         /* after a failure: what went wrong ("" otherwise) */
    int stall_ms;                         /* set: how long the body may stand still, when not timeout_ms */
    bool not_self, self;                  /* set: no address of this player itself; it was one */
    long long length, range_at, range_of; /* the answer's: its length, where a 206 starts, of how many; -1 not told */
    char type[48];                        /* its Content-Type */
};
int sl_net_http_req(struct sl_net_req *r);
bool sl_net_ip_public(const char *ip);    /* an address out on the internet, not the home network's or the player's own */
bool sl_net_clock_shift(long secs);       /* the clock, system and hardware, moved by secs */
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
extern int (*sl_net_req_fake)(struct sl_net_req *r);   /* the tests' own answers (NULL: the socket) */
#endif

/* where downloads land, relative to the Rockbox root */
#ifndef SL_RB_DIR
#ifdef ROCKBOX_DIR
#define SL_RB_DIR ROCKBOX_DIR
#elif defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
#define SL_RB_DIR "/.gabagoolos-m6"
#else
#define SL_RB_DIR "/.rockbox"
#endif
#endif
#define SL_CAST_DIR SL_RB_DIR "/gabagool"

/* Internet radio: an MP3 stream read by wget, decoded here (libmad, the
 * copy in mad/) into 16-bit stereo for the mixer. Start and stop do not
 * block; the state says how it is going. */
enum { SL_RADIO_OFF, SL_RADIO_CONNECTING, SL_RADIO_PLAYING, SL_RADIO_FAILED, SL_RADIO_ENDED };
bool sl_net_radio_start(const char *url);
void sl_net_radio_stop(void);
int  sl_net_radio_state(void);
unsigned sl_net_radio_rate(void);          /* Hz of what is decoded; 0 before the first frame */
size_t sl_net_radio_buffered(void);        /* frames waiting */
size_t sl_net_radio_read(int16_t *dst, size_t frames);
void sl_net_radio_why(char *out, size_t cap);
void sl_net_radio_title(char *out, size_t cap);   /* the song on air, as the station names it; "" when it does not */   /* after a failure: what came and what wget said */

/* Remote: a page a phone on the same Wi-Fi opens at this port. The server thread
 * hands each /api request to the interface (take), which answers with JSON (answer). */
#define SL_REMOTE_PORT 4400
bool sl_net_remote_start(void);
void sl_net_remote_stop(void);
bool sl_net_remote_on(void);
bool sl_net_remote_take(char *path, size_t pn, char *query, size_t qn);
void sl_net_remote_answer(const char *json);
/* The cover for /cover?k=key: bytes off..off+size of a Rockbox path (size < 0: to
 * the end), JPEG or PNG, maybe ID3-unsynchronised; key 0 none. Sent as is, the phone scales. */
#define SL_REMOTE_COVER_JPEG   1
#define SL_REMOTE_COVER_PNG    2
#define SL_REMOTE_COVER_UNSYNC 16
#define SL_REMOTE_COVER_MAX    (6L << 20)   /* bigger is not sent */
void sl_net_remote_cover(const char *path, long off, long size, int kind, unsigned key);
/* the app icon's accent and the ink on it; the icon as a PNG (the tests) */
void sl_net_remote_tint(uint32_t accent, uint32_t ink);
size_t sl_net_remote_icon(int size, unsigned char **png);
extern unsigned sl_net_remote_served;
/* Pairing: only a phone that typed the player's code may use the remote.
 * pair_code: the code to show and its serial; false when none waits. */
bool sl_net_remote_pair_code(char *code, size_t n, unsigned *serial);
void sl_net_remote_pair_cancel(void);
int sl_net_remote_paired(void);
void sl_net_remote_forget(void);
/* the value of key in a URL query, %XX and + undone; false when missing */
bool sl_net_query_param(const char *query, const char *key, char *out, size_t n);

/* Erase GabagoolOS data: delete .rockbox/gabagool-erased0..9 (set aside at the
 * start) on a thread of its own, at the lowest priority */
bool sl_net_erase_start(void);
bool sl_net_erase_busy(void);
int  sl_net_erase_count(void);             /* files deleted so far */

/* Tailscale userspace-networking client (proxied through 127.0.0.1:1055) */
#define SL_TS_MAX_PEERS 32
struct sl_ts_peer {
    char host[64];       /* short hostname, e.g. "korraos" */
    char dns[128];       /* MagicDNS FQDN, e.g. "korraos.tailnet.ts.net" */
    char ip[24];         /* 100.x.y.z */
    bool online;
};
struct sl_ts_status {
    bool installed, enabled, running, online;
    char state[32];      /* "Stopped", "NeedsLogin", "Running", ... */
    char proxy[48];      /* "127.0.0.1:1055" */
    char hostname[64];
    char dns[128];
    char ip[24];
    char auth_url[256];
    int n_peers;
    struct sl_ts_peer peers[SL_TS_MAX_PEERS];
};
bool sl_net_ts_status(struct sl_ts_status *out, bool refresh);
bool sl_net_ts_enable(bool on);
bool sl_net_ts_login(void);
bool sl_net_ts_authkey(const char *key);
bool sl_net_ts_logout(void);
bool sl_net_ts_peer_for_local(const char *local_host, char *ts_dns_out, size_t cap);
void sl_net_mdns_reset(void);

bool sl_net_lock_load(uint8_t *buf, size_t cap, size_t *len_out);
bool sl_net_lock_save(const uint8_t *buf, size_t len);
bool sl_net_lock_erase(void);
bool sl_net_random_bytes(uint8_t *out, size_t len);

#endif
