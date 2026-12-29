/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 * $Id$
 *
 * Copyright (C) 2005 Dave Chapman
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
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <inttypes.h>
#include <errno.h>
#ifndef EINTR
#define EINTR 4
#endif
#include "platform.h"

#include "metadata.h"
#include "metadata_common.h"
#include "metadata_parsers.h"


#include "logf.h"

//NOTE: buf size must be >= 92 bytes
int get_ogg_format_and_move_to_comments(int fd, unsigned char *buf)
{
    /* 92 bytes is enough for both Vorbis and Speex headers */
    if ((lseek(fd, 0, SEEK_SET) < 0) || (read(fd, buf, 92) < 92))
    {
        return AFMT_UNKNOWN;
    }

    /* All Ogg streams start with OggS */
    if (memcmp(buf, "OggS", 4) != 0)
    {
        return AFMT_UNKNOWN;
    }

    /* Check for format magic and then get metadata */
    if (memcmp(&buf[29], "vorbis", 6) == 0)
    {
        /* Comments are in second Ogg page (byte 58 onwards for Vorbis) */
        if (lseek(fd, 58, SEEK_SET) < 0)
        {
            return AFMT_UNKNOWN;
        }
        return AFMT_OGG_VORBIS;
    }
    else if (memcmp(&buf[28], "Speex   ", 8) == 0)
    {
        uint32_t header_size = get_long_le(&buf[60]);

        /* Comments are in second Ogg page (byte 108 onwards for Speex) */
        if (lseek(fd, 28 + header_size, SEEK_SET) < 0)
        {
            return AFMT_UNKNOWN;
        }

        return AFMT_SPEEX;
    }
    else if (memcmp(&buf[28], "OpusHead", 8) == 0)
    {
        /* Comments are in second Ogg page (byte 108 onwards for Speex) */
        if (lseek(fd, 47, SEEK_SET) < 0)
        {
            DEBUGF("Could not seek to ogg");
            return AFMT_UNKNOWN;
        }
        return AFMT_OPUS;
    }
    /* Unsupported format, try to print the marker, catches Ogg/FLAC at least */
    DEBUGF("Unsupported format in Ogg stream: %16s\n", &buf[28]);
    return AFMT_UNKNOWN;
}

/* Read exactly len bytes unless EOF, retrying short reads and EINTR. */
static bool ogg_read_full(int fd, void *dst, int len)
{
    unsigned char *p = dst;
    long r;

    while (len > 0)
    {
        do
            r = read(fd, p, len);
        while (r < 0 && errno == EINTR);

        if (r <= 0)
            return false;

        p += r;
        len -= r;
    }

    return true;
}

/* Classify a candidate found by the tail scan: 0 = not a page header,
 * 1 = valid page that ends exactly at EOF (the last page), 2 = valid page.
 * Audio payload and trailing tags can contain the letters "OggS", so the
 * bytes are checked instead of trusted. The CRC is not verified: a fake page
 * would also have to end exactly at EOF here, which a payload coincidence
 * cannot do. */
static int ogg_page_kind(int fd, off_t pos, off_t filesize)
{
    unsigned char hdr[27 + 255];
    off_t remaining;
    off_t body = 0;
    int nsegs;
    int k;

    if (pos < 0)
        return 0;

    remaining = filesize - pos;   /* subtraction: a huge offset cannot overflow */
    if (remaining < 27)
        return 0;

    if (lseek(fd, pos, SEEK_SET) < 0)
        return 0;

    if (!ogg_read_full(fd, hdr, 27))
        return 0;

    if (memcmp(hdr, "OggS", 4) != 0 || hdr[4] != 0)
        return 0;

    /* Zero-segment pages are legal Ogg but carry no granule; accepting them
     * lets a tag block that merely starts with "OggS" win over the real last
     * page. No audio page in a single stream is empty. */
    nsegs = hdr[26];
    if (nsegs <= 0 || !ogg_read_full(fd, &hdr[27], nsegs))
        return 0;

    for (k = 0; k < nsegs; k++)
        body += hdr[27 + k];

    /* pos + header + body == EOF, as a subtraction so no offset overflows. */
    return ((off_t)(27 + nsegs) + body == remaining) ? 1 : 2;
}

/* A simple parser to read vital metadata from an Ogg Vorbis file. 
 * Can also handle parsing Ogg Speex files for metadata. Returns
 * false if metadata needed by the codec couldn't be read.
 */
bool get_ogg_metadata(int fd, struct mp3entry* id3)
{

    /* An Ogg File is split into pages, each starting with the string 
     * "OggS". Each page has a timestamp (in PCM samples) referred to as
     * the "granule position".
     *
     * An Ogg Vorbis has the following structure:
     * 1) Identification header (containing samplerate, numchannels, etc)
     * 2) Comment header - containing the Vorbis Comments
     * 3) Setup header - containing codec setup information
     * 4) Many audio packets...
     *
     * An Ogg Speex has the following structure:
     * 1) Identification header (containing samplerate, numchannels, etc)
     *    Described in this page: (http://www.speex.org/manual2/node7.html)
     * 2) Comment header - containing the Vorbis Comments
     * 3) Many audio packets.
     */

    /* Use the path name of the id3 structure as a temporary buffer. */
    unsigned char* buf = (unsigned char *)id3->path;
    long comment_size;
    long last_serial = 0;
    long serial, r;
    int i;

    id3->codectype = get_ogg_format_and_move_to_comments(fd, buf);

    switch (id3->codectype)
    {
        case AFMT_OGG_VORBIS:
            id3->frequency = get_long_le(&buf[40]);
            id3->vbr = true;
            break;
        case AFMT_SPEEX:
            id3->frequency = get_slong(&buf[64]);
            id3->vbr = get_long_le(&buf[88]);
            break;
        case AFMT_OPUS:
            id3->frequency = 48000;
            id3->vbr = true;
            // FIXME handle an actual channel mapping table
            break;
        default:
            return false;
    }

    id3->filesize = sl_meta_filesize(fd);
    
    /* We need to ensure the serial number from this page is the same as the
     * one from the last page (since we only support a single bitstream).
     */
    serial = get_long_le(&buf[14]);
    long remaining = 0;
    comment_size = read_vorbis_tags(fd, id3, remaining);

    /* We now need to search for the last page in the file - identified by 
     * by ('O','g','g','S',0) and retrieve totalsamples.
     */

    /* A page is always <= 65 kB, but id3->path is only MAX_PATH bytes, so the
     * tail is walked in windows and every hit is validated where it is found.
     * 1 MB of tail also covers a file followed by a large tag block; reading
     * the tail into that buffer in one go ended after a single window and
     * lost the last page (found on the M6: 93 kB file, header 4 kB before the
     * end). */
    off_t filesize = (off_t)id3->filesize;
    off_t tail_start = filesize - MIN((off_t)(1024 * 1024), filesize);
    off_t pos, cand_eof = -1, cand_any = -1;
    int carry = 0;

    if (tail_start < 0 || lseek(fd, tail_start, SEEK_SET) < 0)
        return false;

    for (pos = tail_start; pos < filesize; pos += r)
    {
        int want = (int)MIN((off_t)((int)sizeof(id3->path) - carry),
                            filesize - pos);

        /* ogg_page_kind() seeks and reads on this same fd, so the window
         * offset is restored before every read instead of trusting it. */
        if (lseek(fd, pos, SEEK_SET) < 0)
            break;

        do
            r = read(fd, &buf[carry], want);
        while (r < 0 && errno == EINTR);
        if (r <= 0)
            break;

        int have = carry + r;
        for (i = 0; i + 4 <= have; i++)
        {
            if (buf[i] != 'O' || memcmp(&buf[i], "OggS", 4) != 0)
                continue;

            switch (ogg_page_kind(fd, pos - carry + i, filesize))
            {
                case 1: cand_eof = pos - carry + i; break;
                case 2: cand_any = pos - carry + i; break;
            }
        }

        carry = have < 3 ? have : 3;
        memmove(buf, &buf[have - carry], carry);
    }

    /* A page that ends at EOF is the last page; with trailing tag data there
     * is none, so the newest valid page is used instead. */
    if (cand_eof >= 0)
        pos = cand_eof;
    else if (cand_any >= 0)
        pos = cand_any;
    else
        return false;

    if (lseek(fd, pos, SEEK_SET) < 0 || !ogg_read_full(fd, buf, 27))
        return false;

    /* Granule position is 64-bit. Reject it when it cannot be represented or
     * is the -1 marker used on pages without a completed packet. */
    uint32_t gran_hi = get_long_le(&buf[10]);
    uint32_t gran_lo = get_long_le(&buf[6]);
    if (gran_hi != 0 || gran_lo == 0xffffffffu)
        return false;

    id3->samples = gran_lo;
    last_serial = get_long_le(&buf[14]);

    if (id3->frequency <= 0)
    {
        logf("ogg sample rate is zero");
        return false;
    }

    /* This file has mutiple vorbis bitstreams (or is corrupt). */
    /* FIXME we should display an error here. */
    if (serial != last_serial)
    {
        logf("serialno mismatch");
        logf("%ld", serial);
        logf("%ld", last_serial);
        return false;
    }

    if (!id3->frequency)                 /* damaged: no division by zero, which kills the player on MIPS */
        return false;
    id3->length = ((int64_t) id3->samples * 1000) / id3->frequency;
    if (id3->length <= 0)
    {
        logf("ogg length invalid!");
        return false;
    }
    
    id3->bitrate = (((int64_t) id3->filesize - comment_size) * 8) / id3->length;
    
    return true;
}

