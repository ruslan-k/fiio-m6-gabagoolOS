/* Generated from lib/rbcodec/metadata/vorbis.c; not built into the player. */
size_t base64_decode(const char *in, size_t in_len, unsigned char *out)
{
    size_t i = 0;
    unsigned int val = 0;   /* four sextets / never reset: a signed shift here is undefined */
    size_t len = 0;

    while (i < in_len)
    {
        if (in[i] == '=') //is it padding?
        {
            switch (i & 3)
            {
                case 2:
                    out[len++] = (val >> 4) & 0xFF;
                break;
                case 3:
                    out[len++] = (val >> 10) & 0xFF;
                out[len++] = (val >>  2) & 0xFF;
                break;
            }
            break;
        }
        /* Every target needs the bounds check, not just the simulator: a
         * code below '+' wraps unsigned and would index past the table.
         * Also a picture's last read runs into the next comment's length bytes. */
        int index = (unsigned char)in[i] - B64_START_CHAR;
        if (index < 0 || index >= (int)ARRAYLEN(b64_codes) || b64_codes[index] < 0)
        {
            DEBUGF("Invalid base64 char: '%c', char code: %i.\n", in[i], in[i]);
            break;
        }
        val = (val << 6) | b64_codes[index];

        if ((++i & 3) == 0)
        {
            out[len++] = (val >> 16) & 0xFF;
            out[len++] = (val >> 8) & 0xFF;
            out[len++] = val & 0xFF;
            val = 0;
        }
    }
    return len;
}
