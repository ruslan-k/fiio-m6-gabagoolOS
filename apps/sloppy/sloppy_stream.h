/* GabagoolOS: songs that play while they come down. A download (a music
 * server's song, what a phone casts) tells here how much of its file is on
 * the card; the player's buffering (apps/buffering.c) asks how far it may
 * read, and waits there instead of taking the end of the part for the end
 * of the song. Plain POSIX, no Rockbox headers. Nothing here waits. GPLv2+. */
#ifndef SLOPPY_STREAM_H
#define SLOPPY_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SL_STREAMS 4
#ifndef SL_STREAM_QUIET_MS
#define SL_STREAM_QUIET_MS 60000u         /* nothing for this long while the song waits: it is given up */
#endif

struct sl_stream_words { const char *title, *artist, *album; };   /* for a file whose tags are at its end */

/* the download's side, any thread. path: the song's name as Rockbox gives it;
 * real, part: where its bytes are until it is whole, for the C library and for
 * Rockbox. total: its length, -1 not known; est: about how long, for then;
 * ms: how long it plays, 0 not known. The id, 0 when there is no room. The
 * same song again goes on with the same id. */
int  sl_stream_begin(const char *path, const char *real, const char *part, long long total, long long est, uint32_t ms,
                     const struct sl_stream_words *w);
void sl_stream_name(int id, const char *path);         /* its kind is known now: another name, before the player hears of it */
void sl_stream_total(int id, long long total);
void sl_stream_have(int id, long long have);          /* whole bytes on the card, from the first on */
void sl_stream_end(int id, bool whole);               /* whole: before its file takes its own name */
void sl_stream_let_go(int id);                        /* not wanted any more: what is here still plays, nothing is said */
long long sl_stream_known(int id);                    /* its length, -1 not known */
int  sl_stream_of(const char *path);                  /* the one coming, or 0 */
int  sl_stream_was(const char *path);                 /* the one that is whole now, or 0: its words are still known */
bool sl_stream_ready(int id);                         /* enough is here for the song to start; once said it stays so */
bool sl_stream_over(int id);                          /* its file starts again from nothing; false: the player reads it, so its bytes stay */
bool sl_stream_lost(char *title, size_t n);           /* once for each song that stopped half way */
bool sl_stream_waits(void);                           /* a song stands still for more of it, a second or longer */
void sl_stream_drop_all(void);                        /* USB mode: the card goes */

/* the player's side */
#define SL_STREAM_ALL (-1)                            /* no limit: it is all here, or it is no stream */
#define SL_STREAM_END (-2)                            /* no more will come */
bool sl_stream_where(const char *path, char *part, size_t n);   /* its part's name while it comes */
long long sl_stream_size(int id, long long real);     /* its whole length, or a guess no shorter than it */
bool sl_stream_guess(int id);                         /* that length is a guess */
void sl_stream_tagged(int id);                        /* its tags are read now */
bool sl_stream_reckoned(const char *path);            /* they were read while its length was a guess: what they say of its end is no good */
long long sl_stream_room(int id, long long at);       /* bytes to read from there: 0 wait, or one of the above */
bool sl_stream_go(int id, long long at);              /* a song that ran dry there may go on */
bool sl_stream_starved(int id, bool paused);          /* asked while it waits; false: it is given up */
uint32_t sl_stream_ms(int id);
bool sl_stream_word(int id, int which, char *out, size_t n);    /* 0 title, 1 artist, 2 album */

#endif
