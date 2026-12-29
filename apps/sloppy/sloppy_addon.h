/* Add-ons: packs of themes, wallpapers and start pictures, and apps where they are on (SL_APPS), one file
 * each (*.gbaddon). A pack is data only, but for an app's main.lua, which sloppy_script.c fences in. Anyone may have made it, so nothing in it is trusted: it is read by code of its own
 * (never the updater's), every name, size and hash is checked, and it is unpacked into a new folder
 * that takes its place only once all of it is right. Nothing outside that folder is ever written.
 *   File: "GBADDON1", u32 LE manifest length, the manifest (JSON), then a zip with its files.
 *   Card: /.rockbox/gabagool/addons/<id>/, with addon.json beside the files.
 * A store is a folder on any HTTPS site: index.json and the packs beside it. Our own list is signed
 * (index.json.sig) with a key of its own; what another source says proves nothing about who made it.
 * Work happens on a thread of its own; the interface watches seq. GPLv2+. */
#ifndef SLOPPY_ADDON_H
#define SLOPPY_ADDON_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sloppy_net.h"
#include "sloppy_script.h"                /* SL_APPS, and what an app may */

#define SL_PIC_FOLDER "Gabagool Pictures"      /* your pictures, at the top of the card: the start, turning off, home and lock */
#define SL_ADDON_EXT ".gbaddon"
#define SL_ADDON_DIR SL_RB_DIR "/gabagool/addons"   /* under the card's root */
#define SL_ADDON_MAX 64                  /* installed at once */
#define SL_ADDON_FILES 64                /* in one pack */
#define SL_ADDON_NAME 64                 /* a file's name, no folders */
#define SL_ADDON_FILE_CAP (8u << 20)     /* one file */
#define SL_ADDON_PACK_CAP (32u << 20)    /* all of them, and the pack itself */

enum { SL_ADDON_THEME, SL_ADDON_WALLS, SL_ADDON_STARTS, SL_ADDON_APP, SL_ADDON_KINDS = SL_APPS ? 4 : 3 };
enum {
    SL_ADDON_OK,
    SL_ADDON_E_NOTONE,       /* not an add-on */
    SL_ADDON_E_KIND,         /* a kind this version doesn't know */
    SL_ADDON_E_FILES,        /* names a file it may not have, or too many, or too big */
    SL_ADDON_E_DAMAGED,      /* a size, a hash or the zip is wrong */
    SL_ADDON_E_SPACE,        /* the card is too full */
    SL_ADDON_E_CARD,         /* a write failed */
    SL_ADDON_E_MANY,         /* SL_ADDON_MAX installed already */
    SL_ADDON_E_STOPPED,      /* cancelled, or USB mode */
    SL_ADDON_E_NET,          /* no answer, or not the file */
    SL_ADDON_E_TLS,          /* this player can't tell who a server is: nothing is fetched */
    SL_ADDON_E_LIST,         /* the address answers, with something that is no list of add-ons */
    SL_ADDON_E_SIGN,         /* our list, not signed by us */
    SL_ADDON_E_LATER,        /* our list isn't open yet (no key in this build) */
};

struct sl_addon {
    char id[41];             /* a-z 0-9 . -: its folder */
    int kind;
    char name[64], author[48], version[16], about[400];   /* plain text: no control or picture characters */
    uint32_t size;           /* its files, unpacked */
    int files;
    bool pic;                /* in a store's list: it has a preview */
    unsigned may;            /* an app: what it asks for, SL_MAY_* */
};
enum { SL_ADDON_JOB_NONE, SL_ADDON_JOB_INSTALL, SL_ADDON_JOB_REMOVE, SL_ADDON_JOB_LIST, SL_ADDON_JOB_GET, SL_ADDON_JOB_PICTURE, SL_ADDON_JOB_COPY };
struct sl_addon_status {
    int job;                 /* the one running, or the last */
    unsigned seq;            /* moves with every change */
    bool busy;
    int why;                 /* the last job's end, SL_ADDON_* */
    uint32_t done, total;    /* bytes of the job running */
    char id[41];             /* the add-on the last job was about */
};

void sl_addon_boot(void);                /* what a power cut left half done is put right */
int  sl_addon_peek(const char *file, struct sl_addon *a);       /* reads only its manifest */
bool sl_addon_install(const char *file, bool remove_after);     /* on the thread; false: busy */
bool sl_addon_remove(const char *id);
void sl_addon_cancel(void);
void sl_addon_status(struct sl_addon_status *s);
void sl_addon_hold(bool hold);           /* USB mode: a job stops, its half removed, before this returns */
int  sl_addon_list(struct sl_addon *out, int max);              /* what is installed, by name */
bool sl_addon_get(const char *id, struct sl_addon *a);
/* the k-th file of an installed one that is a picture (preview.* left out), or its theme.txt */
bool sl_addon_picture(const char *id, int k, char *path, size_t n);
bool sl_addon_file(const char *id, const char *name, char *path, size_t n);
int  sl_addon_text(const char *id, const char *name, char *b, size_t n);   /* a small file of one, ended with a 0: its length, or -1 */
/* its k-th picture copied into the card's picture folder, on the thread;
 * the name it has there, once done (one there already of that name stays) */
bool sl_addon_to_bootlogo(const char *id, int k);
void sl_addon_copied(char *name, size_t n);
#if SL_APPS
#define SL_ADDON_DATA SL_RB_DIR "/gabagool/addon-data"   /* a folder for each app: it stays when the app goes, or a new one comes */
bool sl_addon_data(const char *id, char *path, size_t n);       /* the app's own, made if need be */
int  sl_addon_tries(const char *id, int set);                   /* how often in a row it ended badly; set 0 or more: write it first */
#endif
/* packs at the top of the card, put there by hand: the k-th's path */
bool sl_addon_on_card(int k, char *path, size_t n);

/* the store */
#define SL_STORE_URL "https://smallgapsstudio.com/gabagoolos/addons/"
#define SL_STORE_MAX 200                 /* add-ons in a list */
bool sl_store_ours_open(void);           /* this build knows our store's key; without it there is none to show */
bool sl_store_url_ok(const char *url);                          /* https://name/..., nothing odd in it */
bool sl_store_open(const char *url);     /* fetch the list at this address; NULL: ours. On the thread */
bool sl_store_holds(const char *url);    /* the list in hand is this address's, and not an empty one; NULL: ours */
int  sl_store_count(void);               /* of the list there now */
bool sl_store_item(int k, struct sl_addon *a);                  /* size: what comes down */
bool sl_store_get(int k);                /* download, check and install */
bool sl_store_picture(int k);            /* fetch its preview, to: */
void sl_store_picture_path(char *path, size_t n);
void sl_store_close(void);               /* the list's memory given back, a job of the store's stopped */
int  sl_ver_cmp(const char *a, const char *b);                  /* "1.10" is after "1.9" */
#endif
