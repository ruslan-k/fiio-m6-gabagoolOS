/* Apps from add-ons: a small Lua engine with a fence round it. One app at a time, on a thread of its
 * own: it draws a list of shapes the page paints, is told of touches and keys, keeps files in one folder
 * of its own, and asks the page for anything else. Memory, time, files and drawing are all bounded; no
 * network, no other files, no compiled code, no way to reach the player's memory.
 * Off in this version (SL_APPS 0): then nothing of it is in the player at all. */
#ifndef SLOPPY_SCRIPT_H
#define SLOPPY_SCRIPT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef SL_APPS
#define SL_APPS 0
#endif

#define SL_SCRIPT_MEM   (2 * 1024 * 1024)
#define SL_SCRIPT_MS    10000            /* the longest one call into it may take */
#define SL_SCRIPT_KEEP  (8 * 1024 * 1024) /* its files, together */
#define SL_SCRIPT_FILES 64
#define SL_SCRIPT_READ  (512 * 1024)     /* one file read or written at once */
#define SL_SCRIPT_SRC   (256 * 1024)
#define SL_SCRIPT_CMDS  1500             /* shapes on the screen */
#define SL_SCRIPT_TEXT  16384            /* and their words, bytes */

/* what an app may be allowed, as its manifest asks and its page tells */
enum { SL_MAY_MUSIC_READ = 1, SL_MAY_MUSIC_CONTROL = 2, SL_MAY_LIBRARY = 4, SL_MAY_NOTIFY = 8 };

enum { SL_SCRIPT_OFF, SL_SCRIPT_RUNNING, SL_SCRIPT_DONE, SL_SCRIPT_FAILED };
enum { SL_DRAW_RECT, SL_DRAW_FRAME, SL_DRAW_LINE, SL_DRAW_CIRCLE, SL_DRAW_TEXT };
struct sl_script_cmd {
    uint8_t op, size, align;             /* text: 0 small, 1 middle, 2 large, 3 huge; 0 left, 1 centre, 2 right */
    uint8_t r;                           /* a corner's radius, a line's width */
    int16_t x, y, w, h;                  /* a line: to w, h; a circle: w its radius */
    uint32_t color;                      /* 0xRRGGBB */
    uint16_t text;                       /* where its words start */
};
struct sl_script_view {
    uint32_t back;
    int n;
    struct sl_script_cmd cmd[SL_SCRIPT_CMDS];
    char text[SL_SCRIPT_TEXT];
};

enum { SL_TOUCH_DOWN, SL_TOUCH_MOVE, SL_TOUCH_UP };

/* a question for the page, which answers on its own thread */
enum { SL_ASK_NOW, SL_ASK_PLAY, SL_ASK_PAUSE, SL_ASK_NEXT, SL_ASK_PREV, SL_ASK_VOLUME, SL_ASK_SONGS, SL_ASK_SONG, SL_ASK_NOTIFY };
struct sl_script_ask {
    int what, arg;
    char text[200];
    /* the answer */
    bool ok, playing;
    int number, elapsed, length, volume; /* seconds; 0 to 100 */
    char title[200], artist[200], album[200];
};

bool sl_script_start(const char *main_lua, const char *keep_dir, unsigned may, int w, int h);
void sl_script_stop(void);               /* asked to end: soon after, state says so */
int  sl_script_state(char *why, size_t n); /* SL_SCRIPT_*; what went wrong, in the app maker's words */
bool sl_script_collect(void);            /* ended: its memory back; false while it still runs */
void sl_script_touch(int phase, int x, int y);
void sl_script_key(const char *name);
bool sl_script_keys(void);               /* it has a key(): the play and next buttons are its own */
const struct sl_script_view *sl_script_look(void);   /* the newest picture, or NULL when it is the last one again. Not asked for a second (the screen dark, another page over it): no ticks */
bool sl_script_asked(struct sl_script_ask *q);       /* a question waits: answered with */
void sl_script_answer(const struct sl_script_ask *q);
#endif
