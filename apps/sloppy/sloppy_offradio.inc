/* Offline Radio: Mood Radio, Genre Radio, Artist Radio & Library Mix on the
 * player's own SD library (100% offline).
 *
 * Uses the KorraOS server-synced album-level catalog (SL_SUB_RADIO_CATALOG:
 * homonym-safe enriched Moods, Top-100 Genres/Styles, and Similar Artists)
 * matched by album folder path, with automatic local tag fallback for any
 * unsynced albums or when no server is configured.
 *
 * Also exposes the live synced Server Mood list to Server -> Radio so both
 * Server and Offline Radio stay in sync with the server's enriched tags. */

#define OFR_MAX_MOODS   64
#define OFR_MAX_GENRES  128
#define OFR_MIX_COUNT   50

enum { OFR_MIX_LIBRARY = 0, OFR_MIX_MOOD = 1, OFR_MIX_GENRE = 2, OFR_MIX_ARTIST = 3 };

struct ofr_mood {
    char slug[36];
    char label[48];
    uint32_t srv_count;
    uint32_t loc_count;
    uint32_t color;
};

struct ofr_genre {
    char name[64];
    uint32_t srv_count;
    uint32_t loc_count;
};

struct ofr_album_meta {
    uint32_t mood_off;   /* pipe-separated lowercase mood slugs in ofr.pool (0 = empty) */
    uint32_t style_off;  /* pipe-separated styles/genres in ofr.pool */
    uint32_t sim_off;    /* pipe-separated similar artist names in ofr.pool */
    uint32_t akey_off;   /* homonym-safe artist key (e.g. mb:<uuid>) in ofr.pool */
    uint16_t bpm;
    uint8_t  from_server;
};

struct ofr_builtin_mood {
    const char *slug, *label, *keywords;
    uint32_t color;
};

static const struct ofr_builtin_mood ofr_builtins[] = {
    { "chill",       "Chill",
      "chill|ambient|downtempo|lo-fi|lofi|trip-hop|triphop|chillout|lounge|bossa|dream pop|dreampop|shoegaze|new age|dub|balearic|chillwave|easy listening|relax|calm|mellow|soothing|peaceful|laid-back|tranquil|trippy",
      0x0aa9c7 },
    { "energetic",   "Energetic",
      "energetic|rock|punk|metal|drum and bass|drum & bass|dnb|techno|house|edm|electro|dance|hardcore|ska|funk|disco|power|up-tempo|breakbeat|big beat|trance|rave|fierce|driving|aggressive|brutal|intense|explosive|fiery|cathartic",
      0xf0872e },
    { "focus",       "Focus",
      "focus|study|instrumental|classical|piano|ambient|soundtrack|score|minimal|post-rock|post rock|neoclassical|idm|baroque|chamber|modern classical|drone|meditative|hypnotic|atmospheric",
      0x2f9e8f },
    { "melancholic", "Melancholic",
      "melanchol|sad|shoegaze|slowcore|emo|goth|darkwave|blues|post-punk|post punk|grunge|doom|folk|singer-songwriter|ballad|dream pop|chamber pop|wistful|somber|bittersweet|depressive|gloomy|bleak|poignant|reflective|yearning",
      0x697da5 },
    { "dark",        "Dark",
      "dark|industrial|ebm|witch house|black metal|sludge|doom|post-metal|blackened|goth|darkwave|noise|dark ambient|trip-hop|synthwave|coldwave|minimal wave|brooding|ominous|intense|sinister|haunting|eerie|bleak|creepy|confrontational|grim|menacing",
      0x7c3aed },
    { "upbeat",      "Upbeat",
      "upbeat|happy|joy|summer|pop|funk|disco|soul|reggae|ska|indie pop|synthpop|nu-disco|motown|swing|tropical|afrobeat|groove|party|feel-good|bright|sunny|uplifting|good natured|cheerful|playful|lively",
      0x34b84e },
    { "late-night",  "Late Night",
      "late night|nocturn|jazz|trip-hop|downtempo|deep house|r&b|rnb|neo-soul|lo-fi|lofi|ambient|synthwave|chillwave|acid jazz|smooth|velvet|midnight|vaporwave|dub techno|intimate|sensual|lush",
      0x6366f1 },
    { "workout",     "Workout",
      "workout|gym|hip-hop|hip hop|rap|trap|metal|hard rock|punk|hardcore|sludge|techno|house|dnb|drum and bass|big beat|breakbeat|industrial|aggressive|hype|driving|pump|furious",
      0xe5484d },
};

static uint32_t ofr_mood_color(const char *slug)
{
    for (size_t i = 0; i < ARRAYLEN(ofr_builtins); i++)
        if (!strcasecmp(ofr_builtins[i].slug, slug)) return ofr_builtins[i].color;
    static const uint32_t pal[] = {
        0x7c3aed, 0x0aa9c7, 0xf0872e, 0x34b84e, 0xe0479b, 0x6366f1, 0xd97706, 0x2f9e8f, 0xe5484d, 0x697da5
    };
    unsigned h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)slug; p && *p; p++)
        h = (h ^ (unsigned)tolower(*p)) * 16777619u;
    return pal[h % ARRAYLEN(pal)];
}

static struct {
    bool loaded;
    unsigned loaded_lib_epoch;
    unsigned loaded_meta_seq;
    int loaded_n_albums;
    bool has_server_catalog;
    int synced_albums;
    char ver[36];

    struct ofr_mood moods[OFR_MAX_MOODS];
    int n_moods;

    struct ofr_genre genres[OFR_MAX_GENRES];
    int n_genres;

    struct ofr_album_meta *albums;
    int n_albums;

    char *pool;
    size_t pool_n, pool_cap;

    /* Separate lightweight cache for Server -> Radio moods (works even before sl_lib) */
    unsigned srv_meta_seq;
    bool srv_loaded;
    struct ofr_mood srv_moods[OFR_MAX_MOODS];
    int n_srv_moods;
} ofr;

static uint32_t ofr_pool_add(const char *s)
{
    if (!s || !s[0]) return 0;
    size_t len = strlen(s) + 1;
    if (!ofr.pool)
    {
        ofr.pool_cap = 16384;
        ofr.pool = malloc(ofr.pool_cap);
        if (!ofr.pool) { ofr.pool_cap = 0; return 0; }
        ofr.pool[0] = '\0';
        ofr.pool_n = 1;
    }
    if (ofr.pool_n + len > ofr.pool_cap)
    {
        size_t nc = ofr.pool_cap * 2;
        while (nc < ofr.pool_n + len) nc *= 2;
        char *np = realloc(ofr.pool, nc);
        if (!np) return 0;
        ofr.pool = np;
        ofr.pool_cap = nc;
    }
    uint32_t off = (uint32_t)ofr.pool_n;
    memcpy(ofr.pool + off, s, len);
    ofr.pool_n += len;
    return off;
}

static inline const char *ofr_str(uint32_t off)
{
    return (ofr.pool && off > 0 && off < ofr.pool_n) ? (ofr.pool + off) : "";
}

static uint64_t ofr_fnv1a_lower(const char *s, size_t n)
{
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

static bool ofr_icontains(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (!strncasecmp(p, needle, nlen)) return true;
    return false;
}

/* Exact case-insensitive match of a token inside a '|'- or ';'-delimited string */
static bool ofr_list_has_exact(const char *list, const char *tok)
{
    if (!list || !list[0] || !tok || !tok[0]) return false;
    size_t tlen = strlen(tok);
    const char *p = list;
    while (*p)
    {
        const char *sep = p;
        while (*sep && *sep != '|' && *sep != ';') sep++;
        const char *q = p;
        size_t len = (size_t)(sep - p);
        while (len > 0 && *q == ' ') { q++; len--; }
        while (len > 0 && q[len - 1] == ' ') len--;
        if (len == tlen && !strncasecmp(q, tok, tlen)) return true;
        if (!*sep) break;
        p = sep + 1;
    }
    return false;
}

/* Append unique '|'/';'-separated tokens from src into dst (separated by '; ') */
static void ofr_append_unique_tokens(char *dst, size_t dsz, const char *src)
{
    if (!dst || !dsz || !src || !src[0]) return;
    const char *p = src;
    while (*p)
    {
        const char *sep = p;
        while (*sep && *sep != '|' && *sep != ';') sep++;
        const char *q = p;
        size_t len = (size_t)(sep - p);
        while (len > 0 && *q == ' ') { q++; len--; }
        while (len > 0 && q[len - 1] == ' ') len--;
        if (len > 0 && len < 64)
        {
            char tok[64];
            memcpy(tok, q, len);
            tok[len] = '\0';
            if (!ofr_list_has_exact(dst, tok))
            {
                size_t dl = strlen(dst);
                if (dl + (dl ? 2 : 0) + len + 1 < dsz)
                {
                    if (dl) { dst[dl++] = ';'; dst[dl++] = ' '; }
                    memcpy(dst + dl, tok, len + 1);
                }
            }
        }
        if (!*sep) break;
        p = sep + 1;
    }
}

static bool ofr_kw_match(const char *hay, const char *kw_pipe)
{
    if (!hay || !hay[0] || !kw_pipe || !kw_pipe[0]) return false;
    const char *p = kw_pipe;
    while (*p)
    {
        const char *bar = strchr(p, '|');
        size_t len = bar ? (size_t)(bar - p) : strlen(p);
        if (len > 0 && len < 64)
        {
            char kw[64];
            memcpy(kw, p, len);
            kw[len] = '\0';
            if (ofr_icontains(hay, kw)) return true;
        }
        if (!bar) break;
        p = bar + 1;
    }
    return false;
}

static bool ofr_genre_usable(const char *g)
{
    if (!g || !g[0]) return false;
    if (!strcasecmp(g, "Other") || !strcasecmp(g, "Unknown") || !strncasecmp(g, "<Untagged", 9)) return false;
    /* Reject bare numeric ID3v1 leftovers like "9" or "(138)" */
    const char *p = g;
    if (*p == '(') p++;
    bool all_dig = *p != '\0';
    while (*p && *p != ')') { if (!isdigit((unsigned char)*p)) { all_dig = false; break; } p++; }
    if (all_dig) return false;
    return true;
}

static int ofr_cmp_genre_alpha(const void *a, const void *b)
{
    const struct ofr_genre *ga = a, *gb = b;
    return strcasecmp(ga->name, gb->name);
}

/* Lightweight read of server Moods only (for Server -> Radio even before local lib ready) */
static void ofr_srv_moods_ensure(void)
{
    unsigned mseq = sl_sub_radio_meta_seq();
    if (ofr.srv_loaded && ofr.srv_meta_seq == mseq) return;
    ofr.srv_loaded = true;
    ofr.srv_meta_seq = mseq;
    ofr.n_srv_moods = 0;

    int fd = open(SL_SUB_RADIO_CATALOG, O_RDONLY);
    if (fd >= 0)
    {
        char line[512];
        struct sl_lbuf lb;
        sl_lbuf_init(&lb, fd);
        if (sl_lbuf_line(&lb, line, sizeof line) > 0 && !strncmp(line, "KRC1\t", 5))
        {
            while (sl_lbuf_line(&lb, line, sizeof line) > 0)
            {
                if (line[0] == 'M' && line[1] == '\t')
                {
                    if (ofr.n_srv_moods >= OFR_MAX_MOODS) continue;
                    char *p = line + 2;
                    char *t1 = strchr(p, '\t');
                    if (!t1) continue;
                    *t1++ = '\0';
                    char *t2 = strchr(t1, '\t');
                    if (!t2) continue;
                    *t2++ = '\0';
                    if (!p[0] || !t1[0]) continue;
                    struct ofr_mood *m = &ofr.srv_moods[ofr.n_srv_moods++];
                    memset(m, 0, sizeof *m);
                    snprintf(m->slug, sizeof m->slug, "%.35s", p);
                    snprintf(m->label, sizeof m->label, "%.47s", t1);
                    m->srv_count = (uint32_t)strtoul(t2, NULL, 10);
                    m->color = ofr_mood_color(m->slug);
                }
                else if (line[0] == 'A' && line[1] == '\t')
                    break; /* all M lines come before A lines */
            }
        }
        close(fd);
    }

    /* Fallback to the 8 core moods when on a non-KorraOS server or before first sync */
    if (!ofr.n_srv_moods)
    {
        for (size_t i = 0; i < ARRAYLEN(ofr_builtins) && ofr.n_srv_moods < OFR_MAX_MOODS; i++)
        {
            struct ofr_mood *m = &ofr.srv_moods[ofr.n_srv_moods++];
            memset(m, 0, sizeof *m);
            snprintf(m->slug, sizeof m->slug, "%s", ofr_builtins[i].slug);
            snprintf(m->label, sizeof m->label, "%s", ofr_builtins[i].label);
            m->color = ofr_builtins[i].color;
        }
    }
}

static int ofr_server_mood_count(void)
{
    ofr_srv_moods_ensure();
    return ofr.n_srv_moods;
}

static const struct ofr_mood *ofr_server_mood_at(int i)
{
    ofr_srv_moods_ensure();
    return (i >= 0 && i < ofr.n_srv_moods) ? &ofr.srv_moods[i] : NULL;
}

static void ofr_free(void)
{
    free(ofr.albums); ofr.albums = NULL; ofr.n_albums = 0;
    free(ofr.pool);   ofr.pool = NULL;   ofr.pool_n = ofr.pool_cap = 0;
    ofr.n_moods = 0;
    ofr.n_genres = 0;
    ofr.has_server_catalog = false;
    ofr.synced_albums = 0;
    ofr.ver[0] = '\0';
    ofr.loaded = false;
}

/* Extract folder relative to the configured sync folder (e.g. "/Music/Albums/X/Y/" -> "Albums/X/Y") */
static void ofr_album_rel_folder(int al_idx, const char *dest_prefix, char *out, size_t n)
{
    out[0] = '\0';
    if (al_idx < 0 || al_idx >= sl_lib.n_albums) return;
    const struct sl_album *al = &sl_lib.albums[al_idx];
    if (al->n_tracks <= 0 || !al->tracks) return;
    int t0 = al->tracks[0];
    if (t0 < 0 || t0 >= sl_lib.n_tracks) return;
    const char *dir = sl_lib.dirs[sl_lib.tracks[t0].dir];
    if (!dir || !dir[0]) return;

    const char *p = dir;
    if (dest_prefix && dest_prefix[0])
    {
        size_t plen = strlen(dest_prefix);
        while (plen > 0 && dest_prefix[plen - 1] == '/') plen--;
        if (plen > 0 && !strncasecmp(p, dest_prefix, plen) && p[plen] == '/')
            p += plen + 1;
    }
    if (p == dir && !strncasecmp(p, "/Music/", 7)) p += 7;
    while (*p == '/') p++;
    size_t len = strlen(p);
    while (len > 0 && p[len - 1] == '/') len--;
    if (len >= n) len = n - 1;
    memcpy(out, p, len);
    out[len] = '\0';
}

struct ofr_cat_row {
    uint64_t folder_h;
    uint32_t folder_off;
    uint32_t akey_off;
    uint32_t mood_off;
    uint32_t style_off;
    uint32_t sim_off;
    uint16_t bpm;
};

static void ofr_ensure_loaded(void)
{
    unsigned mseq = sl_sub_radio_meta_seq();
    if (ofr.loaded && ofr.loaded_lib_epoch == lib_epoch &&
        ofr.loaded_meta_seq == mseq && ofr.loaded_n_albums == sl_lib.n_albums)
        return;

    ofr_free();
    ofr.loaded = true;
    ofr.loaded_lib_epoch = lib_epoch;
    ofr.loaded_meta_seq = mseq;
    ofr.loaded_n_albums = sl_lib.n_albums;
    ofr.n_albums = sl_lib.n_albums;
    if (sl_lib.n_albums <= 0) return;

    ofr.albums = calloc((size_t)sl_lib.n_albums, sizeof *ofr.albums);
    if (!ofr.albums) { ofr.n_albums = 0; return; }

    /* Temporary table of server catalog album rows indexed by normalized folder_rel */
    struct ofr_cat_row *rows = NULL;
    int nrows = 0, cap_rows = 0;
    int *htab = NULL;
    size_t hcap = 0;

    int fd = open(SL_SUB_RADIO_CATALOG, O_RDONLY);
    if (fd >= 0)
    {
        char line[1200];
        struct sl_lbuf lb;
        sl_lbuf_init(&lb, fd);
        if (sl_lbuf_line(&lb, line, sizeof line) > 0 && !strncmp(line, "KRC1\t", 5))
        {
            char *vp = line + 5, *vt = strchr(vp, '\t');
            if (vt) *vt = '\0';
            snprintf(ofr.ver, sizeof ofr.ver, "%.35s", vp);
            ofr.has_server_catalog = true;

            while (sl_lbuf_line(&lb, line, sizeof line) > 0)
            {
                if (line[0] == 'M' && line[1] == '\t')
                {
                    if (ofr.n_moods >= OFR_MAX_MOODS) continue;
                    char *p = line + 2;
                    char *t1 = strchr(p, '\t');
                    if (!t1) continue;
                    *t1++ = '\0';
                    char *t2 = strchr(t1, '\t');
                    if (!t2) continue;
                    *t2++ = '\0';
                    if (!p[0] || !t1[0]) continue;
                    struct ofr_mood *m = &ofr.moods[ofr.n_moods++];
                    memset(m, 0, sizeof *m);
                    snprintf(m->slug, sizeof m->slug, "%.35s", p);
                    snprintf(m->label, sizeof m->label, "%.47s", t1);
                    m->srv_count = (uint32_t)strtoul(t2, NULL, 10);
                    m->color = ofr_mood_color(m->slug);
                }
                else if (line[0] == 'G' && line[1] == '\t')
                {
                    if (ofr.n_genres >= OFR_MAX_GENRES) continue;
                    char *p = line + 2;
                    char *t1 = strchr(p, '\t');
                    if (!t1) continue;
                    *t1++ = '\0';
                    if (!p[0]) continue;
                    struct ofr_genre *g = &ofr.genres[ofr.n_genres++];
                    memset(g, 0, sizeof *g);
                    snprintf(g->name, sizeof g->name, "%.63s", p);
                    g->srv_count = (uint32_t)strtoul(t1, NULL, 10);
                }
                else if (line[0] == 'A' && line[1] == '\t')
                {
                    char *cols[7] = { 0 };
                    char *p = line + 2;
                    for (int c = 0; c < 7; c++)
                    {
                        cols[c] = p;
                        char *t = strchr(p, '\t');
                        if (!t) break;
                        *t++ = '\0';
                        p = t;
                    }
                    if (!cols[0] || !cols[0][0]) continue;
                    if (nrows >= cap_rows)
                    {
                        int nc = cap_rows ? cap_rows * 2 : 256;
                        struct ofr_cat_row *nr = realloc(rows, (size_t)nc * sizeof *nr);
                        if (!nr) break;
                        rows = nr; cap_rows = nc;
                    }
                    struct ofr_cat_row *r = &rows[nrows++];
                    r->folder_h = ofr_fnv1a_lower(cols[0], strlen(cols[0]));
                    r->folder_off = ofr_pool_add(cols[0]);
                    r->akey_off   = ofr_pool_add(cols[1]);
                    r->mood_off   = ofr_pool_add(cols[2]);
                    r->style_off  = ofr_pool_add(cols[3]);
                    r->sim_off    = ofr_pool_add(cols[4]);
                    r->bpm        = cols[6] ? (uint16_t)atoi(cols[6]) : 0;
                }
            }
        }
        close(fd);
    }

    /* Build open-addressing hash over catalog rows by folder_rel */
    if (nrows > 0)
    {
        hcap = 256;
        while (hcap < (size_t)nrows * 2 + 16) hcap *= 2;
        htab = malloc(hcap * sizeof *htab);
        if (htab)
        {
            for (size_t i = 0; i < hcap; i++) htab[i] = -1;
            for (int i = 0; i < nrows; i++)
            {
                size_t slot = (size_t)(rows[i].folder_h & (hcap - 1));
                while (htab[slot] >= 0) slot = (slot + 1) & (hcap - 1);
                htab[slot] = i;
            }
        }
    }

    /* If no server catalog moods loaded, populate the 8 built-in local moods */
    if (!ofr.n_moods)
    {
        for (size_t i = 0; i < ARRAYLEN(ofr_builtins) && ofr.n_moods < OFR_MAX_MOODS; i++)
        {
            struct ofr_mood *m = &ofr.moods[ofr.n_moods++];
            memset(m, 0, sizeof *m);
            snprintf(m->slug, sizeof m->slug, "%s", ofr_builtins[i].slug);
            snprintf(m->label, sizeof m->label, "%s", ofr_builtins[i].label);
            m->color = ofr_builtins[i].color;
        }
    }

    struct sl_sub_sync_cfg scfg;
    sl_sub_sync_cfg_get(&scfg);
    const char *dest_prefix = scfg.dest[0] ? scfg.dest : "/Music";

    /* Open-addressing lookup tables for mood slugs and genre names with
     * per-album seen stamps (O(tokens) instead of O(moods+genres) scans). */
    int mht[128], ght[512];
    uint32_t mseen[OFR_MAX_MOODS], gseen[OFR_MAX_GENRES];
    for (int i = 0; i < 128; i++) mht[i] = -1;
    for (int i = 0; i < 512; i++) ght[i] = -1;
    memset(mseen, 0, sizeof mseen);
    memset(gseen, 0, sizeof gseen);
    for (int mi = 0; mi < ofr.n_moods; mi++)
    {
        uint64_t mh = ofr_fnv1a_lower(ofr.moods[mi].slug, strlen(ofr.moods[mi].slug));
        size_t slot = (size_t)(mh & 127u);
        while (mht[slot] >= 0) slot = (slot + 1) & 127u;
        mht[slot] = mi;
    }
    for (int gi = 0; gi < ofr.n_genres; gi++)
    {
        uint64_t gh = ofr_fnv1a_lower(ofr.genres[gi].name, strlen(ofr.genres[gi].name));
        size_t slot = (size_t)(gh & 511u);
        while (ght[slot] >= 0) slot = (slot + 1) & 511u;
        ght[slot] = gi;
    }

    /* Match every local album by exact relative folder path (homonym-safe), else local fallback */
    char rel[320];
    for (int a = 0; a < sl_lib.n_albums; a++)
    {
        const struct sl_album *al = &sl_lib.albums[a];
        struct ofr_album_meta *am = &ofr.albums[a];
        int hit = -1;
        if (htab && nrows > 0)
        {
            ofr_album_rel_folder(a, dest_prefix, rel, sizeof rel);
            if (rel[0])
            {
                uint64_t fh = ofr_fnv1a_lower(rel, strlen(rel));
                size_t slot = (size_t)(fh & (hcap - 1));
                while (htab[slot] >= 0)
                {
                    int ri = htab[slot];
                    if (rows[ri].folder_h == fh && !strcasecmp(ofr_str(rows[ri].folder_off), rel))
                    { hit = ri; break; }
                    slot = (slot + 1) & (hcap - 1);
                }
            }
        }

        if (hit >= 0)
        {
            am->mood_off  = rows[hit].mood_off;
            am->style_off = rows[hit].style_off;
            am->sim_off   = rows[hit].sim_off;
            am->akey_off  = rows[hit].akey_off;
            am->bpm       = rows[hit].bpm;
            am->from_server = 1;
            ofr.synced_albums++;
        }
        else if (al->genre && ofr_genre_usable(al->genre))
        {
            /* Local fallback: normalize multi-valued genre tags & derive moods */
            char norm_g[256] = "";
            const char *gp = al->genre;
            while (*gp)
            {
                while (*gp && (*gp == ' ' || *gp == ';' || *gp == '|' || *gp == ',' || *gp == '/')) gp++;
                if (!*gp) break;
                const char *ge = gp;
                while (*ge && *ge != ';' && *ge != '|' && *ge != ',' && *ge != '/') ge++;
                size_t gl = (size_t)(ge - gp);
                while (gl > 0 && gp[gl - 1] == ' ') gl--;
                if (gl > 0 && gl < 64)
                {
                    char tok[64];
                    memcpy(tok, gp, gl);
                    tok[gl] = '\0';
                    if (ofr_genre_usable(tok))
                        ofr_append_unique_tokens(norm_g, sizeof norm_g, tok);
                }
                gp = ge;
            }
            if (norm_g[0]) am->style_off = ofr_pool_add(norm_g);
            char mslugs[200] = "";
            size_t ml = 0;
            for (size_t mi = 0; mi < ARRAYLEN(ofr_builtins); mi++)
            {
                if (ofr_kw_match(al->genre, ofr_builtins[mi].keywords))
                {
                    int w = snprintf(mslugs + ml, sizeof mslugs - ml, "%s%s",
                                     ml ? "|" : "", ofr_builtins[mi].slug);
                    if (w > 0 && ml + (size_t)w < sizeof mslugs) ml += (size_t)w;
                }
            }
            if (mslugs[0]) am->mood_off = ofr_pool_add(mslugs);
        }

        if (ts_blocked_album(a) || al->n_tracks <= 0) continue;

        uint32_t stamp = (uint32_t)a + 1;

        /* Tally local track counts per Mood */
        const char *ms = ofr_str(am->mood_off);
        if (ms[0])
        {
            const char *mp = ms;
            while (*mp)
            {
                const char *sep = mp;
                while (*sep && *sep != '|' && *sep != ';') sep++;
                const char *mq = mp;
                size_t mlen = (size_t)(sep - mp);
                while (mlen > 0 && *mq == ' ') { mq++; mlen--; }
                while (mlen > 0 && mq[mlen - 1] == ' ') mlen--;
                if (mlen > 0 && mlen < sizeof ofr.moods[0].slug)
                {
                    uint64_t mh = ofr_fnv1a_lower(mq, mlen);
                    size_t slot = (size_t)(mh & 127u);
                    while (mht[slot] >= 0)
                    {
                        int mi = mht[slot];
                        if (!strncasecmp(ofr.moods[mi].slug, mq, mlen) && ofr.moods[mi].slug[mlen] == '\0')
                        {
                            if (mseen[mi] != stamp)
                            {
                                mseen[mi] = stamp;
                                ofr.moods[mi].loc_count += (uint32_t)al->n_tracks;
                            }
                            break;
                        }
                        slot = (slot + 1) & 127u;
                    }
                }
                if (!*sep) break;
                mp = sep + 1;
            }
        }

        /* Tally local track counts per Genre (and build local genres when no server catalog) */
        const char *st = ofr_str(am->style_off);
        if (st[0])
        {
            const char *sp = st;
            while (*sp)
            {
                const char *sep = sp;
                while (*sep && *sep != '|' && *sep != ';') sep++;
                const char *sq = sp;
                size_t slen = (size_t)(sep - sp);
                while (slen > 0 && *sq == ' ') { sq++; slen--; }
                while (slen > 0 && sq[slen - 1] == ' ') slen--;
                if (slen > 0 && slen < 64)
                {
                    uint64_t gh = ofr_fnv1a_lower(sq, slen);
                    size_t slot = (size_t)(gh & 511u);
                    int gi = -1;
                    while (ght[slot] >= 0)
                    {
                        int cand = ght[slot];
                        if (!strncasecmp(ofr.genres[cand].name, sq, slen) && ofr.genres[cand].name[slen] == '\0')
                        { gi = cand; break; }
                        slot = (slot + 1) & 511u;
                    }
                    if (gi >= 0)
                    {
                        if (gseen[gi] != stamp)
                        {
                            gseen[gi] = stamp;
                            ofr.genres[gi].loc_count += (uint32_t)al->n_tracks;
                        }
                    }
                    else if (!ofr.has_server_catalog && ofr.n_genres < OFR_MAX_GENRES)
                    {
                        gi = ofr.n_genres++;
                        struct ofr_genre *g = &ofr.genres[gi];
                        memset(g, 0, sizeof *g);
                        memcpy(g->name, sq, slen);
                        g->name[slen] = '\0';
                        g->loc_count = (uint32_t)al->n_tracks;
                        gseen[gi] = stamp;
                        ght[slot] = gi;
                    }
                }
                if (!*sep) break;
                sp = sep + 1;
            }
        }
    }

    free(htab);
    free(rows);

    /* Keep only moods/genres with >= 1 playable local track */
    int wm = 0;
    for (int i = 0; i < ofr.n_moods; i++)
        if (ofr.moods[i].loc_count > 0) ofr.moods[wm++] = ofr.moods[i];
    ofr.n_moods = wm;

    int wg = 0;
    for (int i = 0; i < ofr.n_genres; i++)
        if (ofr.genres[i].loc_count > 0) ofr.genres[wg++] = ofr.genres[i];
    ofr.n_genres = wg;
    if (ofr.n_genres > 1)
        qsort(ofr.genres, (size_t)ofr.n_genres, sizeof ofr.genres[0], ofr_cmp_genre_alpha);

    sl_log("offradio: ready (%s, %d/%d albums synced, %d moods, %d genres)",
           ofr.has_server_catalog ? "server" : "local",
           ofr.synced_albums, sl_lib.n_albums, ofr.n_moods, ofr.n_genres);
}

/* ---- Weighted diversity-preserving offline station builder ---- */
static uint32_t ofr_rng_state = 0x51a7c0deu;
static uint32_t ofr_rand(void)
{
    ofr_rng_state = ofr_rng_state * 1664525u + 1013904223u;
    return ofr_rng_state >> 8;
}

static uint32_t ofr_artist_hash(const char *artist)
{
    if (!artist || !artist[0]) return 0;
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)artist; *p; p++)
        h = (h ^ (unsigned)tolower(*p)) * 16777619u;
    return h ? h : 1;
}

/* Count overlapping '|'- or ';'-separated tokens between two style/mood strings */
static int ofr_style_overlap(const char *s1, const char *s2)
{
    if (!s1 || !s1[0] || !s2 || !s2[0]) return 0;
    int hits = 0;
    const char *p = s1;
    while (*p)
    {
        const char *sep = p;
        while (*sep && *sep != '|' && *sep != ';') sep++;
        const char *q = p;
        size_t len = (size_t)(sep - p);
        while (len > 0 && *q == ' ') { q++; len--; }
        while (len > 0 && q[len - 1] == ' ') len--;
        if (len > 0 && len < 64)
        {
            char tok[64];
            memcpy(tok, q, len);
            tok[len] = '\0';
            if (ofr_list_has_exact(s2, tok)) hits++;
        }
        if (!*sep) break;
        p = sep + 1;
    }
    return hits;
}

static int ofr_build_mix(int kind, const char *arg, int *out, int max_out)
{
    ofr_ensure_loaded();
    if (!sl_lib.n_albums || !sl_lib.n_tracks || !ofr.albums || !out || max_out <= 0) return 0;

    ofr_rng_state ^= (uint32_t)sl_ms() ^ (uint32_t)current_tick * 2654435761u;

    int na = sl_lib.n_albums;
    uint16_t *aw = calloc((size_t)na, sizeof *aw);
    uint32_t *ah = calloc((size_t)na, sizeof *ah);
    uint8_t *used_t = calloc((size_t)(sl_lib.n_tracks + 7) / 8 + 1, 1);
    if (!aw || !ah || !used_t) { free(aw); free(ah); free(used_t); return 0; }

    /* Gather seed metadata for Artist Radio */
    char seed_styles[512] = "", seed_moods[256] = "", seed_sim[512] = "", seed_akey[64] = "";
    int seed_year_sum = 0, seed_year_n = 0;
    uint32_t seed_name_h = (kind == OFR_MIX_ARTIST && arg && arg[0]) ? ofr_artist_hash(arg) : 0;

    if (kind == OFR_MIX_ARTIST && arg && arg[0])
    {
        for (int a = 0; a < na; a++)
        {
            const struct sl_album *al = &sl_lib.albums[a];
            if (!al->artist || strcasecmp(al->artist, arg)) continue;
            const struct ofr_album_meta *am = &ofr.albums[a];
            if (!seed_akey[0] && am->akey_off) snprintf(seed_akey, sizeof seed_akey, "%.63s", ofr_str(am->akey_off));
            /* If artist is a homonym with different MBIDs, keep seed profile coherent */
            if (seed_akey[0] && am->akey_off && strcmp(seed_akey, ofr_str(am->akey_off))) continue;
            if (am->style_off) ofr_append_unique_tokens(seed_styles, sizeof seed_styles, ofr_str(am->style_off));
            if (am->mood_off)  ofr_append_unique_tokens(seed_moods,  sizeof seed_moods,  ofr_str(am->mood_off));
            if (am->sim_off)   ofr_append_unique_tokens(seed_sim,    sizeof seed_sim,    ofr_str(am->sim_off));
            if (al->year > 0) { seed_year_sum += al->year; seed_year_n++; }
        }
    }
    int seed_year = seed_year_n ? seed_year_sum / seed_year_n : 0;

    int eligible = 0;
    for (int a = 0; a < na; a++)
    {
        const struct sl_album *al = &sl_lib.albums[a];
        if (al->n_tracks <= 0 || !al->tracks || ts_blocked_album(a)) continue;
        ah[a] = ofr_artist_hash(al->artist);
        const struct ofr_album_meta *am = &ofr.albums[a];
        int w = 0;

        if (kind == OFR_MIX_LIBRARY)
        {
            w = 100;
        }
        else if (kind == OFR_MIX_MOOD && arg && arg[0])
        {
            const char *ms = ofr_str(am->mood_off);
            if (ofr_list_has_exact(ms, arg)) w = 100;
        }
        else if (kind == OFR_MIX_GENRE && arg && arg[0])
        {
            const char *st = ofr_str(am->style_off);
            if (ofr_list_has_exact(st, arg)) w = 100;
        }
        else if (kind == OFR_MIX_ARTIST && arg && arg[0])
        {
            bool same_name = (ah[a] == seed_name_h && al->artist && !strcasecmp(al->artist, arg));
            bool diff_homonym = (same_name && seed_akey[0] && am->akey_off && strcmp(seed_akey, ofr_str(am->akey_off)));
            if (same_name && !diff_homonym)
            {
                w = 160;
            }
            else if (!diff_homonym)
            {
                const char *st = ofr_str(am->style_off);
                const char *ms = ofr_str(am->mood_off);
                const char *sm = ofr_str(am->sim_off);
                int ov_s = ofr_style_overlap(seed_styles, st);
                int ov_m = ofr_style_overlap(seed_moods, ms);
                bool ext_sim = (al->artist && ofr_list_has_exact(seed_sim, al->artist)) ||
                               ofr_list_has_exact(sm, arg);
                if (ext_sim && (ov_s > 0 || ov_m > 0 || !seed_styles[0] || !st[0]))
                    w += 130;
                w += ov_s * 45 + ov_m * 18;
                if (w > 0 && seed_year > 0 && al->year > 0 && abs(al->year - seed_year) <= 5)
                    w += 15;
            }
        }

        if (w <= 0) continue;
        double tg = ts_artist_guess(a);
        if (tg > 0.6) w = w * 13 / 10;
        else if (tg < 0.4) w = w * 6 / 10;
        if (w < 1) w = 1;
        if (w > 60000) w = 60000;
        aw[a] = (uint16_t)w;
        eligible++;
    }

    if (!eligible) { free(aw); free(ah); free(used_t); return 0; }

    /* Diversity-preserving weighted sequencer (no repeat artist within last 4, no repeat album within last 2) */
    uint32_t recent_art[4] = { 0, 0, 0, 0 };
    int recent_alb[2] = { -1, -1 };
    int out_n = 0;

    while (out_n < max_out)
    {
        int picked_album = -1;
        for (int pass = 0; pass < 3 && picked_album < 0; pass++)
        {
            uint64_t total_w = 0;
            for (int a = 0; a < na; a++)
            {
                if (!aw[a]) continue;
                if (pass < 2 && (a == recent_alb[0] || a == recent_alb[1])) continue;
                if (pass == 0 && ah[a])
                {
                    bool dup_a = false;
                    for (int r = 0; r < 4; r++) if (recent_art[r] == ah[a]) { dup_a = true; break; }
                    if (dup_a) continue;
                }
                total_w += aw[a];
            }
            if (!total_w) continue;
            uint64_t roll = ((uint64_t)ofr_rand() << 16 | ofr_rand()) % total_w;
            uint64_t acc = 0;
            for (int a = 0; a < na; a++)
            {
                if (!aw[a]) continue;
                if (pass < 2 && (a == recent_alb[0] || a == recent_alb[1])) continue;
                if (pass == 0 && ah[a])
                {
                    bool dup_a = false;
                    for (int r = 0; r < 4; r++) if (recent_art[r] == ah[a]) { dup_a = true; break; }
                    if (dup_a) continue;
                }
                acc += aw[a];
                if (roll < acc) { picked_album = a; break; }
            }
        }
        if (picked_album < 0) break;

        /* Pick an unplayed track from picked_album */
        const struct sl_album *al = &sl_lib.albums[picked_album];
        int start = (int)(ofr_rand() % (uint32_t)al->n_tracks);
        int chosen = -1;
        for (int k = 0; k < al->n_tracks; k++)
        {
            int t = al->tracks[(start + k) % al->n_tracks];
            if (t >= 0 && t < sl_lib.n_tracks && !(used_t[t >> 3] & (1u << (t & 7))))
            { chosen = t; break; }
        }
        if (chosen < 0)
        {
            aw[picked_album] = 0; /* album exhausted */
            continue;
        }
        used_t[chosen >> 3] |= (uint8_t)(1u << (chosen & 7));
        out[out_n++] = chosen;
        memmove(&recent_art[1], &recent_art[0], 3 * sizeof recent_art[0]);
        recent_art[0] = ah[picked_album];
        recent_alb[1] = recent_alb[0];
        recent_alb[0] = picked_album;
    }

    free(aw);
    free(ah);
    free(used_t);
    return out_n;
}

/* ---- Offline Radio UI pages ---- */
static lv_obj_t *ofr_hub_obj;
static unsigned ofr_hub_meta_seq;

static void ofr_hub_deleted(lv_event_t *e) { if (lv_event_get_current_target(e) == ofr_hub_obj) ofr_hub_obj = NULL; }
static void ofr_hub_page_at(bool replace);
static void ofr_moods_page(void);
static void ofr_genres_page(void);
static void ofr_artists_page(void);
static void ofr_station_page(int kind, const char *arg, const char *title, bool replace);

/* Station state kept for Play / Shuffle / Track tap / New Mix */
static struct {
    int kind;
    char arg[96];
    char title[96];
    int tracks[OFR_MIX_COUNT];
    int n;
} ofr_st;

static void ofr_station_play_cb(lv_event_t *e)
{
    intptr_t mode = (intptr_t)lv_event_get_user_data(e);
    if (ofr_st.n <= 0) return;
    if (mode < 0) play_list(ofr_st.tracks, ofr_st.n, 0, mode == -2);
    else if (mode < ofr_st.n) play_list(ofr_st.tracks, ofr_st.n, (int)mode, false);
}

static void ofr_station_remix_cb(lv_event_t *e)
{
    (void)e;
    char arg[96], title[96];
    snprintf(arg, sizeof arg, "%s", ofr_st.arg);
    snprintf(title, sizeof title, "%s", ofr_st.title);
    ofr_station_page(ofr_st.kind, arg, title, true);
}

static void ofr_station_page(int kind, const char *arg, const char *title, bool replace)
{
    ofr_st.kind = kind;
    snprintf(ofr_st.arg, sizeof ofr_st.arg, "%s", arg ? arg : "");
    snprintf(ofr_st.title, sizeof ofr_st.title, "%s", title ? title : "Offline Radio");
    ofr_st.n = ofr_build_mix(kind, ofr_st.arg, ofr_st.tracks, OFR_MIX_COUNT);

    lv_obj_t *p, *body = page_new(ofr_st.title, &p);
    header_button(p, LV_SYMBOL_REFRESH, ofr_station_remix_cb, NULL);

    if (ofr_st.n <= 0)
    {
        sl_empty(body, IC_SONGS, 72, "No matching songs.", "Try another mood, genre or artist.", 32);
        if (replace) page_replace(p, false); else page_push(p);
        return;
    }

    uint64_t total_ms = 0;
    for (int i = 0; i < ofr_st.n; i++)
        if (sl_lib.tracks[ofr_st.tracks[i]].len > 0)
            total_ms += (uint64_t)sl_lib.tracks[ofr_st.tracks[i]].len;
    unsigned mins = (unsigned)((total_ms + 30000u) / 60000u);
    char b[96], c1[40], c2[32];
    sl_count(c1, sizeof c1, ofr_st.n, "%s song", "%s songs");
    if (mins >= 60) snprintf(c2, sizeof c2, "%uh %um", mins / 60, mins % 60);
    else snprintf(c2, sizeof c2, "%u min", mins ? mins : 1);
    snprintf(b, sizeof b, "%s  \xc2\xb7  %s", c1, c2);
    lv_obj_t *m = text(body, b, &ss_regular_16, C_SUB);
    lv_obj_set_width(m, lv_pct(100));
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *pl = box(body);
    lv_obj_set_size(pl, lv_pct(100), 72);
    lv_obj_set_flex_flow(pl, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(pl, 12, 0);
    lv_obj_set_style_pad_hor(pl, 6, 0);
    lv_obj_set_style_pad_top(pl, 4, 0);
    if (sl_ui_rtl()) lv_obj_set_style_base_dir(pl, LV_BASE_DIR_RTL, 0);
    lv_obj_t *go = mn_pill(pl, LV_SYMBOL_PLAY "  Play", 10, SL_PILL_H, true, ofr_station_play_cb, (void *)(intptr_t)-1);
    lv_obj_set_flex_grow(go, 1);
    lv_obj_t *sh = mn_pill(pl, LV_SYMBOL_SHUFFLE "  Shuffle", 10, SL_PILL_H, false, ofr_station_play_cb, (void *)(intptr_t)-2);
    lv_obj_set_flex_grow(sh, 1);
    lv_obj_set_style_transform_pivot_x(go, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_x(sh, lv_pct(50), 0);

    song_list(body, ofr_st.tracks, ofr_st.n, SL_LIST_CUSTOM);

    if (replace) page_replace(p, false); else page_push(p);
}

static void ofr_mood_pick_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ofr_ensure_loaded();
    if (idx < 0 || idx >= ofr.n_moods) return;
    char title[72];
    snprintf(title, sizeof title, "%s Radio", ofr.moods[idx].label);
    ofr_station_page(OFR_MIX_MOOD, ofr.moods[idx].slug, title, false);
}

static void ofr_moods_page(void)
{
    ofr_ensure_loaded();
    lv_obj_t *p, *body = page_new("Mood Radio", &p);
    if (!ofr.n_moods)
    {
        sl_empty(body, IC_SONGS, 72, "No moods yet.", "Sync with Server or add genre tags to your music.", 32);
        page_push(p);
        return;
    }
    char hd[48];
    snprintf(hd, sizeof hd, "%d MOODS", ofr.n_moods);
    lv_obj_t *g = set_group(body, hd);
    for (int i = 0; i < ofr.n_moods; i++)
    {
        char cnt[40];
        sl_count(cnt, sizeof cnt, (int)ofr.moods[i].loc_count, "%s song", "%s songs");
        set_link_sub(g, LV_SYMBOL_AUDIO, ofr.moods[i].color, ofr.moods[i].label,
                     cnt, NULL, ofr_mood_pick_cb, (void *)(intptr_t)i);
    }
    page_push(p);
}

static void ofr_genre_pick_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ofr_ensure_loaded();
    if (idx < 0 || idx >= ofr.n_genres) return;
    char title[80];
    snprintf(title, sizeof title, "%s Radio", ofr.genres[idx].name);
    ofr_station_page(OFR_MIX_GENRE, ofr.genres[idx].name, title, false);
}

static struct row_view *ofr_genres_view;
static void ofr_genres_deleted(lv_event_t *e) { if (lv_event_get_user_data(e) == ofr_genres_view) ofr_genres_view = NULL; }
static lv_obj_t *ofr_genre_row(struct row_view *v, int i)
{
    if (i < 0 || i >= ofr.n_genres) return box(v->host);
    char cnt[40];
    sl_count(cnt, sizeof cnt, (int)ofr.genres[i].loc_count, "%s song", "%s songs");
    lv_obj_t *r = card_row(v->host, ofr.genres[i].name, cnt, 0);
    lv_obj_remove_event_cb(r, card_row_cb);
    on_click(r, ofr_genre_pick_cb, (void *)(intptr_t)i);
    return r;
}
static const char *ofr_az_genre_key(int i) { return (i >= 0 && i < ofr.n_genres) ? ofr.genres[i].name : ""; }
static void ofr_az_genre_jump(struct az_state *r, int i, bool final)
{
    (void)r; (void)final;
    if (ofr_genres_view)
        lv_obj_scroll_to_y(ofr_genres_view->body, lv_obj_get_y(ofr_genres_view->host) + i * ofr_genres_view->pitch, LV_ANIM_OFF);
}
static int ofr_az_genre_first(struct az_state *r)
{
    (void)r;
    if (!ofr_genres_view) return 0;
    return (lv_obj_get_scroll_y(ofr_genres_view->body) - lv_obj_get_y(ofr_genres_view->host) + ofr_genres_view->pitch / 2) / ofr_genres_view->pitch;
}

static void ofr_genres_page(void)
{
    ofr_ensure_loaded();
    lv_obj_t *p, *body = page_new("Genre Radio", &p);
    if (!ofr.n_genres)
    {
        sl_empty(body, IC_SONGS, 72, "No genres yet.", "Sync with Server or add genre tags to your music.", 32);
        page_push(p);
        return;
    }
    char hd[48];
    lv_obj_set_style_pad_right(body, AZ_PAD, 0);
    section(body, sl_count(hd, sizeof hd, ofr.n_genres, "%s GENRE", "%s GENRES"));
    struct row_view *v = row_view_new(body, ofr.n_genres, ofr_genre_row, NULL);
    if (v)
    {
        ofr_genres_view = v;
        lv_obj_add_event_cb(v->host, ofr_genres_deleted, LV_EVENT_DELETE, v);
        struct az_state *r = az_rail(p, body, ofr.n_genres, ofr_az_genre_key, ofr_az_genre_jump, NULL);
        if (r) { r->first = ofr_az_genre_first; az_here(r); }
    }
    page_push(p);
}

/* Unique artist index built from sl_lib.albums_by_artist */
struct ofr_art_entry {
    const char *name;
    int albums;
    int songs;
};
static struct ofr_art_entry *ofr_arts;
static int ofr_n_arts;
static unsigned ofr_arts_epoch;

static void ofr_artists_ensure(void)
{
    if (ofr_arts && ofr_arts_epoch == lib_epoch) return;
    free(ofr_arts); ofr_arts = NULL; ofr_n_arts = 0;
    ofr_arts_epoch = lib_epoch;
    if (!sl_lib.n_albums || !sl_lib.albums_by_artist) return;

    ofr_arts = malloc((size_t)sl_lib.n_albums * sizeof *ofr_arts);
    if (!ofr_arts) return;
    for (int i = 0; i < sl_lib.n_albums; i++)
    {
        int a = sl_lib.albums_by_artist[i];
        const struct sl_album *al = &sl_lib.albums[a];
        if (!al->artist || !al->artist[0] || ts_blocked_album(a) || al->n_tracks <= 0) continue;
        if (ofr_n_arts > 0 && !strcasecmp(ofr_arts[ofr_n_arts - 1].name, al->artist))
        {
            ofr_arts[ofr_n_arts - 1].albums++;
            ofr_arts[ofr_n_arts - 1].songs += al->n_tracks;
        }
        else
        {
            ofr_arts[ofr_n_arts].name = al->artist;
            ofr_arts[ofr_n_arts].albums = 1;
            ofr_arts[ofr_n_arts].songs = al->n_tracks;
            ofr_n_arts++;
        }
    }
}

static void ofr_artist_pick_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ofr_artists_ensure();
    if (idx < 0 || idx >= ofr_n_arts) return;
    char title[96];
    snprintf(title, sizeof title, "%s Radio", ofr_arts[idx].name);
    ofr_station_page(OFR_MIX_ARTIST, ofr_arts[idx].name, title, false);
}

static struct row_view *ofr_artists_view;
static void ofr_artists_deleted(lv_event_t *e) { if (lv_event_get_user_data(e) == ofr_artists_view) ofr_artists_view = NULL; }
static lv_obj_t *ofr_artist_row(struct row_view *v, int i)
{
    if (i < 0 || i >= ofr_n_arts) return box(v->host);
    char sub[64], c1[28], c2[28];
    sl_count(c1, sizeof c1, ofr_arts[i].albums, "%s album", "%s albums");
    sl_count(c2, sizeof c2, ofr_arts[i].songs, "%s song", "%s songs");
    snprintf(sub, sizeof sub, "%s  \xc2\xb7  %s", c1, c2);
    lv_obj_t *r = card_row(v->host, ofr_arts[i].name, sub, 0);
    lv_obj_remove_event_cb(r, card_row_cb);
    on_click(r, ofr_artist_pick_cb, (void *)(intptr_t)i);
    return r;
}
static const char *ofr_az_artist_key(int i) { return (i >= 0 && i < ofr_n_arts) ? ofr_arts[i].name : ""; }
static void ofr_az_artist_jump(struct az_state *r, int i, bool final)
{
    (void)r; (void)final;
    if (ofr_artists_view)
        lv_obj_scroll_to_y(ofr_artists_view->body, lv_obj_get_y(ofr_artists_view->host) + i * ofr_artists_view->pitch, LV_ANIM_OFF);
}
static int ofr_az_artist_first(struct az_state *r)
{
    (void)r;
    if (!ofr_artists_view) return 0;
    return (lv_obj_get_scroll_y(ofr_artists_view->body) - lv_obj_get_y(ofr_artists_view->host) + ofr_artists_view->pitch / 2) / ofr_artists_view->pitch;
}

static void ofr_artists_page(void)
{
    ofr_artists_ensure();
    lv_obj_t *p, *body = page_new("Artist Radio", &p);
    if (!ofr_n_arts)
    {
        sl_empty(body, IC_ARTISTS, 72, "No artists yet.", "Add music to your card first.", 32);
        page_push(p);
        return;
    }
    char hd[48];
    lv_obj_set_style_pad_right(body, AZ_PAD, 0);
    section(body, sl_count(hd, sizeof hd, ofr_n_arts, "%s ARTIST", "%s ARTISTS"));
    struct row_view *v = row_view_new(body, ofr_n_arts, ofr_artist_row, NULL);
    if (v)
    {
        ofr_artists_view = v;
        lv_obj_add_event_cb(v->host, ofr_artists_deleted, LV_EVENT_DELETE, v);
        struct az_state *r = az_rail(p, body, ofr_n_arts, ofr_az_artist_key, ofr_az_artist_jump, NULL);
        if (r) { r->first = ofr_az_artist_first; az_here(r); }
    }
    page_push(p);
}

static void ofr_refresh_cb(lv_event_t *e)
{
    (void)e;
    if (sl_sub_radio_meta_refresh())
        toast("Updating Mood & Genre tags from Server...");
    else if (!wf_online())
        toast("Offline: using saved tags");
    else
        toast("Add a KorraOS Server to sync enriched tags");
}

static void ofr_hub_open_cb(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e))
    {
        case 0: ofr_station_page(OFR_MIX_LIBRARY, "", "Library Mix", false); break;
        case 1: ofr_moods_page(); break;
        case 2: ofr_genres_page(); break;
        case 3: ofr_artists_page(); break;
    }
}

static void ofr_hub_page_at(bool replace)
{
    ofr_ensure_loaded();
    ofr_artists_ensure();
    ofr_hub_meta_seq = sl_sub_radio_meta_seq();

    /* Best-effort background refresh if online and no server catalog cached yet */
    if (!ofr.has_server_catalog && wf_online())
        (void)sl_sub_radio_meta_refresh();

    lv_obj_t *p, *body = page_new("Offline Radio", &p);
    ofr_hub_obj = p;
    lv_obj_add_event_cb(p, ofr_hub_deleted, LV_EVENT_DELETE, NULL);
    header_button(p, LV_SYMBOL_REFRESH, ofr_refresh_cb, NULL);

    lv_obj_t *g = set_group(body, "Stations");
    set_link(g, LV_SYMBOL_SHUFFLE, 0x8b5cf6, "Library Mix", NULL, ofr_hub_open_cb, (void *)0);

    g = set_group(body, "Browse");
    char ms[48], gs[48], as[48];
    snprintf(ms, sizeof ms, "%d %s", ofr.n_moods, ofr.n_moods == 1 ? "mood" : "moods");
    snprintf(gs, sizeof gs, "%d %s", ofr.n_genres, ofr.n_genres == 1 ? "genre" : "genres");
    snprintf(as, sizeof as, "%d %s", ofr_n_arts, ofr_n_arts == 1 ? "artist" : "artists");
    set_link_sub(g, LV_SYMBOL_AUDIO, 0x0aa9c7, "Mood Radio", ms, NULL, ofr_hub_open_cb, (void *)1);
    set_link_sub(g, LV_SYMBOL_LIST,  0x34b84e, "Genre Radio", gs, NULL, ofr_hub_open_cb, (void *)2);
    set_link_sub(g, LV_SYMBOL_OK,    0xf0872e, "Artist Radio", as, NULL, ofr_hub_open_cb, (void *)3);

    char note[128];
    if (ofr.has_server_catalog)
        snprintf(note, sizeof note, "Synced from Server: %d/%d albums enriched. Works 100%% offline.",
                 ofr.synced_albums, sl_lib.n_albums);
    else
        snprintf(note, sizeof note, "Using local file tags. Connect to Server to sync enriched Mood & Genre tags.");
    opt_note(body, note);

    if (replace) page_replace(p, false); else page_push(p);
}

static void ofr_poll(void)
{
    unsigned cur = sl_sub_radio_meta_seq();
    if (ofr_hub_obj && cur != ofr_hub_meta_seq)
    {
        ofr_hub_meta_seq = cur;
        if (npages && pages[npages - 1] == ofr_hub_obj)
            ofr_hub_page_at(true);
    }
}

static void offline_radio_page(void)
{
    if (page_bring_back(ofr_hub_obj)) return;
    ofr_hub_page_at(false);
}
