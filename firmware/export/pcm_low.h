/***************************************************************************
 * GabagoolOS
 *
 * Sound is 16-bit words all the way from the DSP to the output. For a DAC
 * that takes more, the 16 bits under each word travel beside them: a buffer
 * of song samples (the PCM buffer's, the mixer's) registers a plane of the
 * same shape, found by the address of the samples. A sample is then
 * (word << 16) | low. Samples from anywhere else have no plane, and are 16
 * bits as ever.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
#ifndef PCM_LOW_H
#define PCM_LOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { PCM_LOW_BUFFER, PCM_LOW_MIXER, PCM_LOW_USB_DAC, PCM_LOW_PLANES };

struct pcm_low_plane
{
    const char *from;                    /* the words */
    size_t      size;                    /* their bytes, and the plane's */
    uint16_t   *low;
};

extern struct pcm_low_plane pcm_low_planes[PCM_LOW_PLANES];
extern volatile bool pcm_low_on;         /* the output wants them */

/* Under the PCM lock: on starts from planes of zeros, since what is in the
 * buffers was written without them */
void pcm_low_set(bool on);

/* The low bits of the samples at p; NULL: they have none */
static inline uint16_t *pcm_low_of(const void *p)
{
    for (int i = 0; i < PCM_LOW_PLANES; i++)
    {
        const struct pcm_low_plane *pl = &pcm_low_planes[i];
        size_t at = (uintptr_t)p - (uintptr_t)pl->from;
        if (pl->low && at < pl->size)
            return pl->low + at / sizeof (uint16_t);
    }
    return NULL;
}

/* The same bytes of a plane as of the words at p, to zero */
static inline void pcm_low_zero(const void *p, size_t bytes)
{
    uint16_t *low = pcm_low_on ? pcm_low_of(p) : NULL;
    if (low)
        memset(low, 0, bytes);
}

#endif /* PCM_LOW_H */
