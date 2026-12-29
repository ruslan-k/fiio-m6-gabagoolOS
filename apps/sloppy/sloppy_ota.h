/* Software updates without hosting: a *.gbupdate at the card's top or from the phone remote is
 * checked (Ed25519 over the manifest, the version, SHA-256 of the zip and every file), staged in
 * /.rockbox/update/stage and swapped in by a journal a power cut leaves rolled forward on the next
 * start. Replaced files wait in /.rockbox/update/prev; a shell script at the card's top restores
 * them from the boot menu if the new build never starts. Only .rockbox program files the manifest
 * names are written. File: "GBUPDATE" 01 00 00 00, u32 LE manifest length, u32 LE signature length
 * (64), manifest (JSON), signature, then the zip (sloppy-dev/ota/make-update.py). Checks run on
 * their own thread; the UI waits only for the swap (renames). GPLv2+. */
#ifndef SLOPPY_OTA_H
#define SLOPPY_OTA_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* This build's version: what an update must be newer than. Raise it with
 * every release (make-update.py's --version is the next one). */
/* an Ed25519 signature (64 bytes) by the key (32), checked with the system's OpenSSL */
bool sl_ota_signed(const unsigned char *key, const unsigned char *sig, const void *msg, size_t n);
#define SL_VERSION "1.6.6"

#define SL_OTA_EXT ".gbupdate"
#define SL_OTA_DIR "/.rockbox/update"          /* under the card's root */
#define SL_OTA_UNDO "GabagoolOS - undo update.sh"   /* at the card's top while a swap can be undone */
#define SL_OTA_HEALTHY_MS 20000u               /* a new build up this long is kept */

enum {
    SL_OTA_NONE,         /* nothing found (or not looked yet) */
    SL_OTA_LOOKING,      /* reading the card's top */
    SL_OTA_FOUND,        /* a newer, signed update: version, size, notes */
    SL_OTA_REJECTED,     /* why says what; nothing on the card changed */
    SL_OTA_WORKING,      /* checking and staging: phase, done of total */
    SL_OTA_READY,        /* staged and checked: restart to finish */
    SL_OTA_RECEIVING,    /* coming in from the phone remote */
};
enum {
    SL_OTA_OK,
    SL_OTA_E_NOKEY,      /* this build has no release key: it installs nothing */
    SL_OTA_E_NOCRYPTO,   /* the player's OpenSSL can't check Ed25519 */
    SL_OTA_E_NOTOURS,    /* not a GabagoolOS update, or the signature is wrong */
    SL_OTA_E_OLDER,      /* not newer than this build */
    SL_OTA_E_MINFROM,    /* needs min_from first */
    SL_OTA_E_DAMAGED,    /* a hash, a size or the zip is wrong */
    SL_OTA_E_SPACE,      /* need bytes more free */
    SL_OTA_E_USB,        /* USB mode stopped it */
    SL_OTA_E_CARD,       /* a write failed */
    SL_OTA_E_PATH,       /* the manifest names a file it may not write */
    SL_OTA_E_STOPPED,    /* cancelled */
};
enum { SL_OTA_PH_ZIP = 1, SL_OTA_PH_COMPARE, SL_OTA_PH_UNPACK };
/* The boot menu: an update may carry .rockbox/bootmenu/r1.upt and bootmenu.txt ("menu <SHA-256 of
 * its /usr/bin/bootloader.rb>", "size <r1.upt's bytes>"). When another menu runs, it goes in as
 * HiBy's Firmware update does: r1.upt at the card's top, bootmode.sh Recovery, a restart (~40 s). */
#define SL_OTA_BM_DIR "/.rockbox/bootmenu"      /* under the card's root */
enum {
    SL_OTA_BM_NONE,      /* none carried, or the one running is it */
    SL_OTA_BM_DUE,       /* carried and not running: offer it */
    SL_OTA_BM_FAILED,    /* put in for this start, and the old one still runs */
};
/* Online: the latest release's small text at a fixed address, then its update file, fetched where
 * the phone remote's goes and checked the same way. The text only says what to fetch; nothing in it
 * is trusted. */
#define SL_OTA_FEED_BASE "https://github.com/SmallGaps/gabagoolOS/releases/latest/download/"
#define SL_OTA_FEED_NAME "gabagoolOS-update.txt"
enum {
    SL_OTA_NET_IDLE,     /* not asked */
    SL_OTA_NET_CHECKING,
    SL_OTA_NET_LATEST,   /* net_version is the newest, and this build has it */
    SL_OTA_NET_NEWER,    /* net_version (net_size bytes) can be downloaded */
    SL_OTA_NET_DOWNLOADING,
    SL_OTA_NET_FAILED,   /* no answer, or one that made no sense */
};

struct sl_ota_status {
    unsigned seq;                /* moves with every change */
    int state, why;
    bool key, crypto;            /* a release key in this build; Ed25519 there */
    char version[16];            /* the update's */
    char min_from[16], build_date[16];
    char file[96];               /* its name at the card's top, "" when from the remote */
    uint64_t size;               /* the update file */
    uint64_t need;               /* E_SPACE: how much more */
    int files, changed;          /* in the manifest; differing from what is on the card */
    bool boot_menu;              /* needs_boot_menu: the page says a boot menu comes after the restart */
    int phase;                   /* SL_OTA_PH_* while WORKING */
    uint64_t done, total;        /* bytes */
    uint64_t rx, rx_total;       /* RECEIVING */
    char notes[1200];            /* What's new, in the language asked for (English when it has none) */
    /* what is installed */
    bool prev;                   /* Previous version can put prev_version back */
    char prev_version[16];
    bool trial;                  /* this start is the first on a new version, not kept yet */
    char updated_to[16];         /* set once a swap is kept: the banner's version */
    bool restart;                /* the start found a swap half done: restart to finish */
    int bm;                      /* SL_OTA_BM_*: the boot menu the card carries, against the one running */
    bool bm_picture;             /* the one running puts up the start picture itself (from 1.6.6) */
    char bm_built[11];           /* the day the one running was built, "2026-12-19", or "" (HiBy's own) */
    bool bm_brings_picture;      /* the one the card carries does, by its check note */
    bool bm_ask;                 /* a question at the start is due: the card's check note says for whom ("ask everyone",
                                  * or "ask older": only where the one running is on the note's list of older ones) */
    int bm_id;                   /* the one the card carries, as sloppy_bootmenu_asked remembers it */
    /* online */
    int net;                     /* SL_OTA_NET_* */
    char net_version[16];
    uint64_t net_size;
    char net_notes[1200];        /* What's new in net_version, from the feed, in the language asked for */
    bool from_net;               /* what came in (RECEIVING, then FOUND) was downloaded, not sent from the remote */
};

/* At start, before anything else of ours reads the card: a journal left by
 * a swap is finished (rolled forward, back only when a staged file is
 * gone) and the undo script removed when nothing waits to be undone. */
void sl_ota_boot(void);
/* the interface: sl_ota_lang picks the notes' language ("en", "he", ...) */
void sl_ota_lang(const char *code);
void sl_ota_scan(void);                 /* look at the card's top again (quiet: on the worker) */
bool sl_ota_install(void);              /* check and stage what was found */
void sl_ota_cancel(void);
void sl_ota_status(struct sl_ota_status *s);
void sl_ota_hold(bool hold);            /* USB mode: a check stops, its staged half removed; an upload ends */
bool sl_ota_busy(void);                 /* the worker is running */
void sl_ota_healthy(void);              /* SL_OTA_HEALTHY_MS up on a trial: kept, the undo script goes */
void sl_ota_seen(void);                 /* the banner was shown: updated_to clears */
/* The swap, on the way to a restart: staged files in, theirs to prev, the
 * player's program last. 0 when done (restart now); else SL_OTA_E_*. */
int  sl_ota_swap(void);
/* Previous version: prev back over what the last update put in. */
int  sl_ota_revert(void);
/* the phone remote's upload, from the server thread: begin answers 0 or
 * an HTTP status (403 no key, 409 busy, 503 USB mode, 507 card full) */
int  sl_ota_upload_begin(uint64_t len);
bool sl_ota_upload_write(const void *b, size_t n);   /* false: stop (USB mode, write failed) */
void sl_ota_upload_end(bool complete);  /* complete: checked like a file at the top */
/* online, on a thread of their own: ask for the newest release; fetch it
 * (net NEWER) into the updater, which then finds it as from the remote */
void sl_ota_check_online(void);
bool sl_ota_download(void);
void sl_ota_net_cancel(void);
/* the boot menu (bm DUE or FAILED): r1.upt to the top and HiBy's recovery
 * chosen for the next start. 0: restart now; else nothing changed. Checked first: the whole file
 * against its checksum (44 MB: seconds), that it is for the R1 and fits its flash; the menu
 * running now is kept as r1.upt.previous. The battery is the caller's (SL_OTA_BM_BATTERY). */
#define SL_OTA_BM_BATTERY 50
int  sl_ota_bootmenu_go(void);
/* the feed's text: its version, file name and size, false when it is not one */
bool sl_ota_feed_notes(const char *t, const char *lang, char *out, size_t n);
bool sl_ota_feed_parse(const char *t, char *ver, size_t vn, char *file, size_t fn, uint64_t *size);

#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
/* the tests: a release key and the library to load, the version running,
 * free space, and a power cut after n journal steps (0: none) */
extern unsigned char sl_ota_test_key[32];
extern bool sl_ota_test_key_set;
extern const char *sl_ota_crypto_lib;
extern char sl_ota_running[16];
extern long long sl_ota_free_fake;
extern int sl_ota_cut_after;
extern int sl_ota_steps;                /* journal steps the last swap or recovery took */
extern int sl_ota_slow_ms;              /* a pause per piece checked, so USB mode can land mid-way */
extern bool sl_ota_test_frozen;         /* the audit's screens: the status stays as forced */
extern const char *sl_ota_bm_running, *sl_ota_bm_tool, *sl_ota_bm_flag, *sl_ota_bm_parts;   /* the menu running, HiBy's bootmode.sh, mtd5, /proc/mtd */
void sl_ota_test_force(const struct sl_ota_status *s);
size_t sl_ota_test_static_bytes(void);
void sl_ota_test_reset(void);           /* the worker stopped, the state and OpenSSL forgotten (not the card) */
#endif
#endif
