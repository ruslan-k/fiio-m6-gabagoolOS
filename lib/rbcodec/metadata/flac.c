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
#include "platform.h"

#include "metadata.h"
#include "metadata_common.h"
#include "metadata_parsers.h"
#include "logf.h"

#ifdef HAVE_ALBUMART

bool parse_flac_album_art(unsigned char *buf, int bytes_read, enum mp3_aa_type *type, int *picframe_pos)
{
    *type = AA_TYPE_UNKNOWN;
    *picframe_pos = 4; /* skip picture type */
    int mime_length, description_length;
    int pos = 4;

    /* Every length comes from the file: compare by subtraction so a hostile
     * or truncated block can neither read past the buffer nor overflow.
     * Need both mime_length and description_length (8 bytes after type). */
    if (bytes_read < pos + 8)
    {
        logf("flac picture length invalid!");
        return false;
    }

    mime_length = get_long_be(&buf[pos]);
    pos += 4;

    if (mime_length < 0 || mime_length > bytes_read - pos)
    {
        logf("flac picture mime length invalid!");
        return false;
    }

    const char *mime = (const char *)buf + pos;
    if (mime_length >= 6 && memcmp(mime, "image/", 6) == 0)
    {
        /* the MIME has no terminator: compare its tail by length */
        const char *sub = mime + 6;
        int sub_len = mime_length - 6;
        if ((sub_len == 4 && memcmp(sub, "jpeg", 4) == 0)
            || (sub_len == 3 && memcmp(sub, "jpg", 3) == 0))
            *type = AA_TYPE_JPG;
        else if (sub_len == 3 && memcmp(sub, "png", 3) == 0)
            *type = AA_TYPE_PNG;
    }
    pos += mime_length;             /* FLAC stores no padding for this field */

    if (bytes_read - pos < 4)
    {
        logf("flac picture description length missing!");
        return false;
    }
    description_length = get_long_be(&buf[pos]);
    pos += 4;

    /* 16 = picture width, height, colour depth, colours used */
    /* 16 = picture width, height, colour depth, colours used */
    if (bytes_read - pos < 16 || description_length < 0
        || description_length > bytes_read - pos - 16)
    {
        logf("flac picture description length invalid!");
        return false;
    }
    pos += description_length + 16;
    *picframe_pos = pos;
    return true;
}

#endif /* HAVE_ALBUMART */

bool get_flac_metadata(int fd, struct mp3entry* id3)
{
    /* A simple parser to read vital metadata from a FLAC file - length,
     * frequency, bitrate etc. This code should either be moved to a
     * seperate file, or discarded in favour of the libFLAC code.
     * The FLAC stream specification can be found at
     * http://flac.sourceforge.net/format.html#stream
     */

    /* Use the trackname part of the id3 structure as a temporary buffer */
    unsigned char* buf = (unsigned char *)id3->path;
    bool last_metadata = false;
    bool rc = false;

    if (!skip_id3v2(fd, id3) || (read(fd, buf, 4) < 4))
    {
        return rc;
    }

    if (memcmp(buf, "fLaC", 4) != 0)
    {
        return rc;
    }

    while (!last_metadata)
    {
        unsigned long i;
        int type;

        if (read(fd, buf, 4) != 4)
        {
            return rc;
        }

        last_metadata = buf[0] & 0x80;
        type = buf[0] & 0x7f;
        /* The length of the block */
        i = (buf[1] << 16) | (buf[2] << 8) | buf[3];

        if (type == 0)       /* 0 is the STREAMINFO block */
        {
            unsigned long totalsamples;

            /* 34 bytes is the only legal STREAMINFO: the fields read below
             * live inside it, so a short block must not be trusted. */
            if (i != 34 || read(fd, buf, i) != (int)i)
            {
                return rc;
            }

            id3->vbr = true;   /* All FLAC files are VBR */
            id3->filesize = sl_meta_filesize(fd);
            id3->frequency = (buf[10] << 12) | (buf[11] << 4)
                | ((buf[12] & 0xf0) >> 4);
            rc = true;  /* Got vital metadata */

            /* totalsamples is a 36-bit field, but we assume <= 32 bits are used */
            totalsamples = get_long_be(&buf[14]);

            /* a damaged STREAMINFO (rate 0, or under a millisecond of
             * samples) divided by zero, which kills the player on MIPS */
            if (!id3->frequency)
                return false;
            if(totalsamples > 0)
            {
                /* Calculate track length (in ms) and estimate the bitrate (in kbit/s) */
                id3->length = ((int64_t) totalsamples * 1000) / id3->frequency;
                id3->bitrate = id3->length ? (id3->filesize * 8) / id3->length : 0;
            }
            else if (totalsamples == 0)
            {
                id3->length = 0;
                id3->bitrate = 0;
            }
            else
            {
                logf("flac length invalid!");
                return false;
            }

        }
        else if (type == 4)  /* 4 is the VORBIS_COMMENT block */
        {
            /* The next i bytes of the file contain the VORBIS COMMENTS. */
            if (read_vorbis_tags(fd, id3, i) == 0)
            {
                return rc;
            }
        }
#if defined(HAVE_ALBUMART) || defined(SIMULATOR)
        else if (type == 6) /* 6 is the PICTURE block */
        {
            if(!id3->has_embedded_albumart) /* only use the first PICTURE */
            {
                unsigned int buf_size = MIN(sizeof(id3->path), i);
                unsigned long block_size = i;   /* the PICTURE block before any of it is read */

                id3->albumart.pos = lseek(fd, 0, SEEK_CUR);

                int bytes_read = buf_size ? read(fd, buf, buf_size) : 0;
                if (bytes_read <= 0)
                    return rc;
                i -= bytes_read;

                int picframe_pos = 0;
                enum mp3_aa_type pic_type;
                if (!parse_flac_album_art(buf, bytes_read, &pic_type, &picframe_pos))
                    pic_type = AA_TYPE_UNKNOWN;   /* costs the cover, not the track */

                /* The picture's length follows its description. A long
                 * description puts it past what was read: read it from the
                 * file. (Its test was unsigned and always true, so the length
                 * came from past the buffer, and a song's start read megabytes
                 * of music as its picture, bug 0b.) */
                uint32_t pic_size = 0;
                bool have_size = false;
                if (pic_type != AA_TYPE_UNKNOWN
                    && picframe_pos > 0
                    && (unsigned long)picframe_pos + 4 <= block_size)
                {
                    if (picframe_pos + 4 <= bytes_read)
                    {
                        pic_size = get_long_be(&buf[picframe_pos]);
                        have_size = true;
                    }
                    else
                    {
                        unsigned char len4[4];
                        off_t here = lseek(fd, 0, SEEK_CUR);
                        if (lseek(fd, id3->albumart.pos + picframe_pos, SEEK_SET) >= 0
                            && read(fd, len4, 4) == 4)
                        {
                            pic_size = get_long_be(len4);
                            have_size = true;
                        }
                        if (lseek(fd, here, SEEK_SET) < 0)
                            return rc;
                    }
                }
                /* only a picture that lies inside its block, and inside
                 * the file (one cut short claims more than it holds) */
                if (have_size && pic_size > 0
                    && pic_size <= block_size - ((unsigned long)picframe_pos + 4)
                    && (off_t)(id3->albumart.pos + picframe_pos + 4 + pic_size) <= sl_meta_filesize(fd))
                {
                    id3->albumart.type = pic_type;
                    id3->has_embedded_albumart = true;
                    id3->albumart.size = pic_size;
                    id3->albumart.pos += picframe_pos + 4;
                }
            }

            if (lseek(fd, i, SEEK_CUR) < 0)
            {
                return rc;
            }
        }
#endif
        else if (!last_metadata)
        {
            /* Skip to next metadata block */
            if (lseek(fd, i, SEEK_CUR) < 0)
            {
                return rc;
            }
        }
    }

    return true;
}
