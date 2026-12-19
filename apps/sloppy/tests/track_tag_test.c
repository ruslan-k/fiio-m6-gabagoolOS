/* Track numbers from Vorbis, FLAC and APE tags (parse_tag) read in base 10:
 * "08" and "09" were octal and read as no number, "010" as 8. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "metadata.h"
#include "metadata_common.h"

/* what metadata_common.c needs and this test never reaches */
long getid3v2len(int fd) { (void)fd; return 0; }
long parse_replaygain(const char *key, const char *value, struct mp3entry *e) { (void)key; (void)value; (void)e; return 0; }
ssize_t sim_read(int fd, void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
off_t sim_lseek(int fd, off_t o, int w) { (void)fd; (void)o; (void)w; return -1; }
int string_option(const char *option, const char *const oplist[], bool ignore_case)
{
    for (int i = 0; oplist[i]; i++)
        if (!(ignore_case ? strcasecmp : strcmp)(oplist[i], option)) return i;
    return -1;
}
#define CHECK(c) do { if (!(c)) { printf("FAIL: %s (line %d)\n", #c, __LINE__); exit(1); } } while (0)

static int track(const char *name, const char *value, enum tagtype type)
{
    struct mp3entry id3;
    char buf[64];
    memset(&id3, 0, sizeof id3);
    id3.tracknum = -1;
    char v[32];
    strcpy(v, value);
    parse_tag(name, v, &id3, buf, sizeof buf, type);
    return id3.tracknum;
}

int main(void)
{
    CHECK(track("TRACKNUMBER", "08", TAGTYPE_VORBIS) == 8);
    CHECK(track("TRACKNUMBER", "09", TAGTYPE_VORBIS) == 9);
    CHECK(track("TRACKNUMBER", "010", TAGTYPE_VORBIS) == 10);
    CHECK(track("TRACKNUMBER", "3", TAGTYPE_VORBIS) == 3);
    CHECK(track("TRACKNUMBER", "0x10", TAGTYPE_VORBIS) == -1);
    CHECK(track("Track", "09/12", TAGTYPE_APE) == 9);
    CHECK(track("Track", "07", TAGTYPE_APE) == 7);
    puts("PASS: track numbers 08, 09, 010, 09/12 read in base 10");
    return 0;
}
