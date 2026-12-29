/* How far a volume key moves the level, in steps of 0.5 dB. A press is always the step chosen in Settings; a hold
 * goes on by the clock, faster once it has lasted: down quicker than up, and never far in one go, however late the
 * screen gets to a key. Earphones on USB-C know no hold: held, they press again every 0.17 s, so presses that
 * close count as one hold. */
#ifndef SLOPPY_VOLHOLD_H
#define SLOPPY_VOLHOLD_H
#include <stdbool.h>
#include <stdint.h>

#define SL_VOL_AGAIN_MS 230    /* a press this soon after the last: still held */
#define SL_VOL_FAST_MS  600
#define SL_VOL_RATE     20     /* a second, at first: 10 dB */
#define SL_VOL_RATE_UP  26
#define SL_VOL_RATE_DN  44
#define SL_VOL_GO_UP    6      /* in one go: 3 dB */
#define SL_VOL_GO_DN    9

struct sl_vol_hold { uint32_t since, last; int dir, owed; };   /* owed: thousandths of a step not moved yet */

/* 0: nothing yet, the next repeat does it */
static inline int sl_vol_hold_move(struct sl_vol_hold *h, int dir, bool repeat, uint32_t now, int step)
{
    uint32_t gap = now - h->last;
    if (dir != h->dir || (!repeat && gap > SL_VOL_AGAIN_MS) || gap > 2000)
    {
        *h = (struct sl_vol_hold){ now, now, dir, 0 };
        return step;
    }
    h->last = now;
    int most = dir > 0 ? SL_VOL_GO_UP : SL_VOL_GO_DN;
    if (most < step) most = step;
    if (!repeat && now - h->since < SL_VOL_FAST_MS) return step;   /* or somebody quick */
    if (gap > 180) gap = 180;
    h->owed += (int)gap * (now - h->since < SL_VOL_FAST_MS ? SL_VOL_RATE : dir > 0 ? SL_VOL_RATE_UP : SL_VOL_RATE_DN);
    int n = h->owed / 1000;
    n -= n % step;
    if (n > most) { n = most; h->owed = 0; }
    else h->owed -= n * 1000;
    if (!repeat && n < step) { n = step; h->owed = 0; }      /* a press always counts */
    return n;
}
#endif
