/* Album shuffle: whole albums in a random order, each album's songs in disc and track order.
 * GPLv2+. A song's key is its album (or folder, unknown to the library), its place in it and the
 * album's rank, mixed from the seed: never from the list's order, so a resume lays the list out as
 * it was. Integers only (floats are slow on the R1); tests/album_shuffle_test.c runs it on its own. */

struct sl_as {
    uint32_t rank;      /* the album's place: sl_as_rank */
    uint32_t grp;       /* the album: a library album's number, or a folder's hash with the top bit set */
    uint32_t sub;       /* its place in the album: disc << 16 | track */
    uint32_t tie;       /* the same place twice: the song's number, or its file name's hash */
    int at;             /* where it is in the list now */
};

static uint32_t sl_as_hash(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n && s[i]; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h;
}
/* an album's rank: its number mixed with the seed, so the albums come in
 * a different order for each seed */
static uint32_t sl_as_rank(uint32_t grp, unsigned seed)
{
    uint32_t x = grp * 0x9e3779b9u ^ (uint32_t)seed;
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
/* A song the library doesn't know, by its path: its folder is its album,
 * and the number its file name starts with its track ("1-03 x.flac" is
 * disc 1, track 3; "07 x.flac" track 7). */
static void sl_as_key_path(struct sl_as *e, const char *path, int at)
{
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
    uint32_t a = 0, b = 0;
    const char *c = name;
    while (*c >= '0' && *c <= '9' && a < 10000) a = a * 10 + (uint32_t)(*c++ - '0');
    if (c > name && c - name <= 2 && (*c == '-' || *c == '.') && c[1] >= '0' && c[1] <= '9')
    {
        for (c++; *c >= '0' && *c <= '9' && b < 10000; c++) b = b * 10 + (uint32_t)(*c - '0');
        e->sub = a << 16 | b;           /* disc and track */
    }
    else e->sub = 1u << 16 | (a & 0xffff);
    e->grp = sl_as_hash(path, (size_t)(name - path)) | 0x80000000u;
    e->tie = sl_as_hash(name, strlen(name));
    e->at = at;
}
/* A library song: its album, disc and track */
static void sl_as_key_song(struct sl_as *e, int album, int disc, int num, int song, int at)
{
    e->grp = (uint32_t)album & 0x7fffffffu;
    e->sub = (uint32_t)(disc > 0 ? disc : 1) << 16 | ((uint32_t)num & 0xffff);
    e->tie = (uint32_t)song;
    e->at = at;
}
/* at least two albums: one album laid out is only that album in order */
static bool sl_as_groups(const struct sl_as *e, int n)
{
    for (int i = 1; i < n; i++)
        if (e[i].grp != e[0].grp) return true;
    return false;
}
static int sl_as_cmp(const void *pa, const void *pb)
{
    const struct sl_as *a = pa, *b = pb;
    if (a->rank != b->rank) return a->rank < b->rank ? -1 : 1;
    if (a->grp != b->grp) return a->grp < b->grp ? -1 : 1;
    if (a->sub != b->sub) return a->sub < b->sub ? -1 : 1;
    if (a->tie != b->tie) return a->tie < b->tie ? -1 : 1;
    return 0;
}
/* Lay e[0..n) out with seed: order[k] is then the place (e[].at) of the
 * song to play k-th. Returns where the album of the song at cur_at starts
 * in that order (0 when it isn't there). e is sorted in place. */
static int sl_as_layout(struct sl_as *e, int n, unsigned seed, int cur_at, int *order)
{
    for (int i = 0; i < n; i++) e[i].rank = sl_as_rank(e[i].grp, seed);
    qsort(e, (size_t)n, sizeof *e, sl_as_cmp);
    int first = 0;
    for (int k = 0; k < n; k++)
    {
        order[k] = e[k].at;
        if (e[k].at == cur_at)
            for (first = k; first > 0 && e[first - 1].grp == e[k].grp; first--) ;
    }
    return first;
}
