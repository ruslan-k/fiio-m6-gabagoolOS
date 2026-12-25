/* Generated helper: the real parse_flac_album_art() body from
 * lib/rbcodec/metadata/flac.c, compiled by flac_picture_test.c with stubs.
 * Regenerate after changing the parser. Not built into the player. */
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
