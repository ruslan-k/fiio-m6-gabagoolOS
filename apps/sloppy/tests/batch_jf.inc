/* Jellyfin and Emby beside Subsonic, on the same pages, cache and settings (sloppy_subjob.inc's
 * sj_jf_ part). Included from ui_test.c after batch_abs.inc, using batch_sub.inc's helpers and
 * clients. jf_tests() in the suite; SLOPPY_JF_TESTS=1 alone; audit screen subsonic-jellyfin. A
 * Jellyfin of our own answers on 127.0.0.1 over a real socket (as an Emby only under /emby), to
 * sl_net_http_req. */
#define JF_PW "pw \"q\" \\ &x"            /* a quote and a backslash: the JSON escapes them */
#define JF_TAIL "e5f60718293a4b5c6d7e8f90"   /* a key: the sign-ins so far in 8 hex, then this */
#define JF_UID "4f1e2d3c4b5a69788796a5b4c3d2e1f0"

static struct {
    int port, lfd;
    pthread_t thr;
    bool up;
    pthread_mutex_t mu;
    /* what it saw */
    int reqs, auths, pw_bodies, user_gets, streams, universals, range_from_max, fav_posts, fav_dels, played, art_gets, logouts, revoked;
    bool tok_in_query, emby_hdr_seen;
    char last_q[1200], last_auth[400], last_dev[40], last_univ[600], last_dl[600], last_fav[200], last_played[300];
    /* how it acts */
    bool emby, drop_once;
    /* the keys that stand, as Jellyfin keeps them: a sign-in ends the older ones of its DeviceId */
    struct { char dev[40], tok[40]; } live[16];
    int n_live, issued;
} jfv = { .mu = PTHREAD_MUTEX_INITIALIZER };
static int jf_live(const char *tok, size_t n)
{
    for (int i = 0; i < jfv.n_live; i++) if (strlen(jfv.live[i].tok) == n && !strncmp(jfv.live[i].tok, tok, n)) return i;
    return -1;
}
static void jf_live_drop(int i) { memmove(&jfv.live[i], &jfv.live[i + 1], (size_t)(--jfv.n_live - i) * sizeof *jfv.live); }
static int jf_artist_of(int a) { return (a - 1) % 12 + 1; }
static int jf_songs_in(int a) { return a == 1 ? 6 : 4; }
static long long jf_size(int n) { return 60000 + n * 1000; }        /* the file as it is */
static long long jf_tsize(int n) { return 30000 + n * 100; }        /* made smaller */
static void jf_album_name(char *b, size_t n, int a) { if (a == 1) snprintf(b, n, "Caf\\u00e9 Kite"); else snprintf(b, n, "Album %d", a); }
static size_t jf_artist_json(char *o, size_t cap, int k)
{
    return (size_t)snprintf(o, cap, "{\"Name\":\"Artist %d\",\"ServerId\":\"sv\",\"Id\":\"ar%d\",\"Type\":\"MusicArtist\",\"UserData\":{\"PlayCount\":0,"
                            "\"IsFavorite\":%s,\"Played\":false},\"ImageTags\":{\"Primary\":\"ta%d\"},\"BackdropImageTags\":[]}", k, k, k == 1 ? "true" : "false", k);
}
static size_t jf_album_json(char *o, size_t cap, int a)
{
    char al[64];
    jf_album_name(al, sizeof al, a);
    int k = jf_artist_of(a);
    return (size_t)snprintf(o, cap, "{\"Name\":\"%s\",\"ServerId\":\"sv\",\"Id\":\"al%d\",\"ChildCount\":%d,\"ProductionYear\":%d,\"IsFolder\":true,"
                            "\"Type\":\"MusicAlbum\",\"UserData\":{\"PlayCount\":0,\"IsFavorite\":%s,\"Played\":false},\"Artists\":[\"Artist %d\"],"
                            "\"ArtistItems\":[{\"Name\":\"Artist %d\",\"Id\":\"ar%d\"}],\"AlbumArtist\":\"Artist %d\",\"AlbumArtists\":[{\"Name\":\"Artist %d\",\"Id\":\"ar%d\"}],"
                            "\"ImageTags\":{\"Primary\":\"t%d\"},\"BackdropImageTags\":[],\"LocationType\":\"FileSystem\"}",
                            al, a, jf_songs_in(a), 2000 + a % 26, a == 3 ? "true" : "false", k, k, k, k, k, k, a);
}
/* a guest artist first, the album's after: the album's wins, for the name and the id */
static size_t jf_song_json(char *o, size_t cap, int a, int n)
{
    char al[64];
    jf_album_name(al, sizeof al, a);
    int k = jf_artist_of(a), disc = a == 1 && n > 3 ? 2 : 1, track = a == 1 && n > 3 ? n - 3 : n;
    return (size_t)snprintf(o, cap, "{\"Name\":\"Song %d\",\"ServerId\":\"sv\",\"Id\":\"s%d-%d\",\"RunTimeTicks\":%lld,\"ProductionYear\":2021,"
                            "\"IndexNumber\":%d,\"ParentIndexNumber\":%d,\"IsFolder\":false,\"Type\":\"Audio\",\"UserData\":{\"IsFavorite\":%s,\"Played\":true},"
                            "\"Artists\":[\"Guest %d\",\"Artist %d\"],\"ArtistItems\":[{\"Name\":\"Guest %d\",\"Id\":\"gu%d\"}],\"Album\":\"%s\",\"AlbumId\":\"al%d\","
                            "\"AlbumPrimaryImageTag\":\"t%d\",\"AlbumArtist\":\"Artist %d\",\"AlbumArtists\":[{\"Name\":\"Artist %d\",\"Id\":\"ar%d\"}],"
                            "\"ImageTags\":{},\"Container\":\"%s\",\"MediaType\":\"Audio\"}",
                            n, a, n, (long long)(180 + n * 7) * 10000000LL, track, disc, a == 3 && n == 1 ? "true" : "false", n, k, n, n, al, a, a, k, k, k,
                            a == 2 ? "mov,mp4,m4a,m4b" : a == 3 ? "dts" : "flac");
}
static size_t jf_playlist_json(char *o, size_t cap, int p)
{
    return (size_t)snprintf(o, cap, "{\"Name\":\"%s\",\"Id\":\"p%d\",\"ChildCount\":%d,\"Type\":\"Playlist\",\"MediaType\":\"Audio\",\"ImageTags\":{\"Primary\":\"tp\"},"
                            "\"UserData\":{\"IsFavorite\":false}}", p == 1 ? "Late Night Drive" : "Morning", p, p == 1 ? 5 : 0);
}
static size_t jf_end(char *o, size_t cap, size_t k, int total, int start)
{
    return k + (size_t)snprintf(o + k, cap - k, "],\"TotalRecordCount\":%d,\"StartIndex\":%d}", total, start);
}
static bool jf_has(const char *q, const char *key, const char *want) { char v[300]; return sb_q(q, key, v, sizeof v) && !strcmp(v, want); }
/* a request's answer: its status, its body in o */
static size_t jf_body(const char *method, const char *path, const char *q, const char *req, const char *rb, char *o, size_t cap, int *status, const char **ctype)
{
    char v[300], id[64];
    size_t k = 0;
    *status = 200;
    *ctype = "application/json; charset=utf-8";
    if (!strncmp(path, "/rest/", 6)) { *status = 404; *ctype = "text/html"; return (size_t)snprintf(o, cap, "<html>Not found</html>"); }
    if (!strcmp(path, "/System/Info/Public"))
        return jfv.emby ? (size_t)snprintf(o, cap, "{\"LocalAddress\":\"http://10.0.0.2:8096\",\"ServerName\":\"box\",\"Version\":\"4.8.10\",\"Id\":\"e1e1\"}")
                        : (size_t)snprintf(o, cap, "{\"LocalAddress\":\"http://10.0.0.2:8096\",\"ServerName\":\"box\",\"Version\":\"10.10.3\","
                                           "\"ProductName\":\"Jellyfin Server\",\"OperatingSystem\":\"\",\"Id\":\"f00d\",\"StartupWizardCompleted\":true}");
    const char *h = strcasestr(req, jfv.emby ? "\r\nX-Emby-Authorization: " : "\r\nAuthorization: ");
    if (!jfv.emby && (strcasestr(req, "\r\nX-Emby-") || sb_q(q, "api_key", v, sizeof v))) jfv.emby_hdr_seen = true;
    if (!strcmp(path, "/Users/AuthenticateByName") && !strcmp(method, "POST"))
    {
        jfv.auths++;
        if (strstr(rb, "\"Pw\"")) jfv.pw_bodies++;
        jfv.last_auth[0] = jfv.last_dev[0] = '\0';
        if (h)
        {
            h = strchr(h + 2, ':') + 2;
            snprintf(jfv.last_auth, sizeof jfv.last_auth, "%.*s", (int)strcspn(h, "\r\n"), h);
            const char *d = strstr(jfv.last_auth, "DeviceId=\"");
            if (d) snprintf(jfv.last_dev, sizeof jfv.last_dev, "%.*s", (int)strcspn(d + 10, "\""), d + 10);
        }
        char u[64] = "", pw[64] = "";
        av_json_str(rb, "Username", u, sizeof u);
        av_json_str(rb, "Pw", pw, sizeof pw);
        if (strcmp(u, "listener") || strcmp(pw, JF_PW) || !strstr(jfv.last_auth, "Client=\"GabagoolOS\"") || !jfv.last_dev[0])
        { *status = 401; *ctype = "text/plain"; return (size_t)snprintf(o, cap, "Error processing request."); }
        /* the device's older keys end here (Jellyfin's SessionManager does so), and a new one is made */
        for (int i = jfv.n_live - 1; i >= 0; i--) if (!strcmp(jfv.live[i].dev, jfv.last_dev)) { jf_live_drop(i); jfv.revoked++; }
        if (jfv.n_live == (int)(sizeof jfv.live / sizeof *jfv.live)) jf_live_drop(0);
        snprintf(jfv.live[jfv.n_live].dev, sizeof jfv.live[0].dev, "%s", jfv.last_dev);
        snprintf(jfv.live[jfv.n_live].tok, sizeof jfv.live[0].tok, "%08x" JF_TAIL, (unsigned)++jfv.issued);
        return (size_t)snprintf(o, cap, "{\"User\":{\"Name\":\"listener\",\"ServerId\":\"sv\",\"Id\":\"" JF_UID "\",\"Policy\":{\"IsAdministrator\":false}},"
                                "\"SessionInfo\":{\"Id\":\"se1\",\"UserId\":\"" JF_UID "\",\"DeviceId\":\"%s\"},\"AccessToken\":\"%s\",\"ServerId\":\"sv\"}",
                                jfv.last_dev, jfv.live[jfv.n_live++].tok);
    }
    if (sscanf(path, "/Items/%63[^/]/Images/Primary", id) == 1)
    {
        /* pictures: no key */
        jfv.art_gets++;
        h_make_png();
        *ctype = "image/png";
        if (h_png_n > cap) { *status = 500; return 0; }
        memcpy(o, h_png, h_png_n);
        return h_png_n;
    }
    /* the rest: the key in its header, never in the address */
    const char *t = NULL;
    size_t tn = 0;
    if (jfv.emby) { if ((t = strcasestr(req, "\r\nX-Emby-Token: "))) { t += 16; tn = strcspn(t, "\r\n"); } }
    else if (h && (t = strstr(h, "Token=\""))) { t += 7; tn = strcspn(t, "\""); }
    if (sb_q(q, "ApiKey", v, sizeof v) || sb_q(q, "api_key", v, sizeof v) || strstr(q, JF_TAIL)) jfv.tok_in_query = true;
    int at = t ? jf_live(t, tn) : -1;
    if (at < 0) { *status = 401; *ctype = "text/plain"; return 0; }
    if (!strcmp(path, "/Sessions/Logout") && !strcmp(method, "POST")) { jfv.logouts++; jf_live_drop(at); *status = 204; return 0; }
    snprintf(jfv.last_q, sizeof jfv.last_q, "%s?%s", path, q);
    if (!strcmp(path, "/Users/" JF_UID)) { jfv.user_gets++; return (size_t)snprintf(o, cap, "{\"Name\":\"listener\",\"Id\":\"" JF_UID "\"}"); }
    if (!strncmp(path, "/UserFavoriteItems/", 19) || (!strncmp(path, "/Users/" JF_UID "/FavoriteItems/", 7 + 32 + 15)))
    {
        if (!strcmp(method, "POST")) jfv.fav_posts++; else if (!strcmp(method, "DELETE")) jfv.fav_dels++;
        snprintf(jfv.last_fav, sizeof jfv.last_fav, "%s %s", method, path);
        return (size_t)snprintf(o, cap, "{\"IsFavorite\":%s}", strcmp(method, "DELETE") ? "true" : "false");
    }
    if (!strncmp(path, "/UserPlayedItems/", 17) || !strncmp(path, "/Users/" JF_UID "/PlayedItems/", 7 + 32 + 13))
    {
        jfv.played++;
        snprintf(jfv.last_played, sizeof jfv.last_played, "%s %s?%s", method, path, q);
        return (size_t)snprintf(o, cap, "{\"Played\":true}");
    }
    k = (size_t)snprintf(o, cap, "{\"Items\":[");
    if (!strcmp(path, "/Artists/AlbumArtists"))
    {
        for (int a = 1; a <= 12; a++) { if (a > 1) o[k++] = ','; k += jf_artist_json(o + k, cap - k, a); }
        return jf_end(o, cap, k, 12, 0);
    }
    if (!strcmp(path, "/Artists"))
    {
        bool hit = jf_has(q, "SearchTerm", "kite") || jf_has(q, "Filters", "IsFavorite");
        if (hit) k += jf_artist_json(o + k, cap - k, 1);
        return jf_end(o, cap, k, hit, 0);
    }
    if (!strcmp(path, "/Playlists/p1/Items"))
    {
        static const int pick[5][2] = { { 3, 1 }, { 4, 2 }, { 5, 3 }, { 1, 4 }, { 6, 1 } };
        for (int i = 0; i < 5; i++) { if (i) o[k++] = ','; k += jf_song_json(o + k, cap - k, pick[i][0], pick[i][1]); }
        return jf_end(o, cap, k, 5, 0);
    }
    if (strcmp(path, "/Items")) { *status = 404; *ctype = "text/plain"; return 0; }
    char type[40] = "", ids[64] = "";
    sb_q(q, "IncludeItemTypes", type, sizeof type);
    if (sb_q(q, "Ids", ids, sizeof ids))
    {
        int n = 0, x;
        if (sscanf(ids, "al%d", &x) == 1 && x >= 1 && x <= 90) { k += jf_album_json(o + k, cap - k, x); n = 1; }
        else if (sscanf(ids, "ar%d", &x) == 1 && x >= 1 && x <= 12) { k += jf_artist_json(o + k, cap - k, x); n = 1; }
        else if (sscanf(ids, "p%d", &x) == 1 && x >= 1 && x <= 2) { k += jf_playlist_json(o + k, cap - k, x); n = 1; }
        return jf_end(o, cap, k, n, 0);
    }
    if (!strcmp(type, "Playlist"))
    {
        k += jf_playlist_json(o + k, cap - k, 1); o[k++] = ','; k += jf_playlist_json(o + k, cap - k, 2);
        return jf_end(o, cap, k, 2, 0);
    }
    if (!strcmp(type, "MusicAlbum"))
    {
        int n = 0, r = 0;
        if (sb_q(q, "AlbumArtistIds", v, sizeof v) && sscanf(v, "ar%d", &r) == 1)
        { for (int a = 1; a <= 90; a++) if (jf_artist_of(a) == r) { if (n++) o[k++] = ','; k += jf_album_json(o + k, cap - k, a); } }
        else if (sb_q(q, "SearchTerm", v, sizeof v)) { if (!strcasecmp(v, "kite")) { k += jf_album_json(o + k, cap - k, 1); n = 1; } }
        else if (jf_has(q, "Filters", "IsFavorite")) { k += jf_album_json(o + k, cap - k, 3); n = 1; }
        else
        {
            int start = sb_q(q, "StartIndex", v, sizeof v) ? atoi(v) : 0, lim = sb_q(q, "Limit", v, sizeof v) ? atoi(v) : 90;
            for (int a = start + 1, i = 0; a <= 90 && i < lim; a++, i++) { if (i) o[k++] = ','; k += jf_album_json(o + k, cap - k, a); }
            return jf_end(o, cap, k, 90, start);
        }
        return jf_end(o, cap, k, n, 0);
    }
    if (!strcmp(type, "Audio"))
    {
        int n = 0, a = 0;
        if (sb_q(q, "ParentId", v, sizeof v) && sscanf(v, "al%d", &a) == 1)
            for (int s = 1; s <= jf_songs_in(a); s++) { if (n++) o[k++] = ','; k += jf_song_json(o + k, cap - k, a, s); }
        else if (jf_has(q, "Filters", "IsPlayed"))
        {
            /* played last first: albums 5, 7 and 2, once each */
            static const int pick[5][2] = { { 5, 1 }, { 5, 2 }, { 7, 1 }, { 5, 3 }, { 2, 1 } };
            for (int i = 0; i < 5; i++) { if (n++) o[k++] = ','; k += jf_song_json(o + k, cap - k, pick[i][0], pick[i][1]); }
        }
        else if (jf_has(q, "Filters", "IsFavorite")) { k += jf_song_json(o + k, cap - k, 3, 1); n = 1; }
        else if (jf_has(q, "SearchTerm", "kite")) for (int s = 1; s <= 3; s++) { if (n++) o[k++] = ','; k += jf_song_json(o + k, cap - k, 1, s); }
        return jf_end(o, cap, k, n, 0);
    }
    return jf_end(o, cap, k, 0, 0);
}
static void *jf_serve(void *unused)
{
    (void)unused;
    static char req[8192];
    size_t cap = 2 * 1024 * 1024;
    char *body = malloc(cap);
    for (;;)
    {
        int c = accept(jfv.lfd, NULL, NULL);
        if (c < 0 && errno == EINTR) continue;
        if (c < 0) break;
        size_t n = 0;
        char *hend = NULL;
        while (n + 1 < sizeof req)
        {
            ssize_t r = recv(c, req + n, sizeof req - 1 - n, 0);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            n += (size_t)r;
            req[n] = '\0';
            if (!hend) hend = strstr(req, "\r\n\r\n");
            if (hend)
            {
                const char *cl = strcasestr(req, "\r\nContent-Length:");
                size_t want = cl && cl < hend ? (size_t)atol(cl + 17) : 0;
                if (n >= (size_t)(hend + 4 - req) + want) break;
            }
        }
        req[n] = '\0';
        char method[16] = "", full[1600] = "";
        sscanf(req, "%15s %1599s", method, full);
        pthread_mutex_lock(&jfv.mu);
        jfv.reqs++;
        char *qm = strchr(full, '?');
        const char *q = qm ? qm + 1 : "";
        if (qm) *qm = '\0';
        /* an Emby here answers under /emby only */
        const char *path = full;
        bool there = !jfv.emby || (!strncmp(full, "/emby/", 6) && (path = full + 5));
        int status = 200, a = 0, k = 0;
        const char *ctype = "application/json";
        size_t len = 0;
        char head[600], v[300], what[16] = "";
        head[0] = '\0';
        if (!there) { status = 404; len = (size_t)snprintf(body, cap, "Not found"); ctype = "text/plain"; }
        else if (sscanf(path, "/Audio/s%d-%d/%15[a-z]", &a, &k, what) == 3)
        {
            /* a song: the key in the address, by its name for each; the bytes say where they are */
            bool key = sb_q(q, jfv.emby ? "api_key" : "ApiKey", v, sizeof v) && jf_live(v, strlen(v)) >= 0;
            bool univ = !strcmp(what, "universal");
            if (univ) snprintf(jfv.last_univ, sizeof jfv.last_univ, "%s", q);
            else snprintf(jfv.last_dl, sizeof jfv.last_dl, "%s?%s", path, q);
            if (!key) { status = 401; ctype = "text/plain"; }
            else
            {
                long long total = univ ? jf_tsize(k) : jf_size(k), from = 0, to = total - 1;
                const char *rg = strcasestr(req, "\nRange: bytes=");
                if (univ) jfv.universals++; else jfv.streams++;
                if (rg && !univ)
                {
                    sscanf(rg + 14, "%lld-%lld", &from, &to);
                    if (to >= total) to = total - 1;
                    if (from > jfv.range_from_max) jfv.range_from_max = (int)from;
                    status = from >= total ? 416 : 206;
                }
                if (status != 416)
                {
                    len = (size_t)(to - from + 1);
                    for (size_t i = 0; i < len; i++) body[i] = (char)((from + (long long)i) * 7 % 251);
                    if (jfv.drop_once && from > 0) { jfv.drop_once = false; len /= 2; status = -1; }   /* cut off half way */
                }
                if (status == 206) snprintf(head, sizeof head, "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %lld-%lld/%lld\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                                            from, from + (long long)len - 1, total, len);
                ctype = univ ? "audio/mpeg" : "audio/flac";
            }
        }
        else len = jf_body(method, path, q, req, hend ? hend + 4 : "", body, cap, &status, &ctype);
        if (status == -1)
        {
            snprintf(head, sizeof head, "HTTP/1.1 206 Partial Content\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", len * 2);
            sb_write_all(c, head, strlen(head));
            sb_write_all(c, body, len);
        }
        else
        {
            if (status != 206) snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                                        status, status == 200 ? "OK" : "Error", ctype, len);
            sb_write_all(c, head, strlen(head));
            sb_write_all(c, body, len);
        }
        pthread_mutex_unlock(&jfv.mu);
        close(c);
    }
    free(body);
    return NULL;
}
static void jf_start(void)
{
    if (jfv.up) return;
    jfv.lfd = sb_listen(&jfv.port);
    assert(!listen(jfv.lfd, 16));
    assert(!pthread_create(&jfv.thr, NULL, jf_serve, NULL));
    jfv.up = true;
}

/* ---- helpers */
static char jf_url_s[64];
static int jf_n(const int *p) { pthread_mutex_lock(&jfv.mu); int n = *p; pthread_mutex_unlock(&jfv.mu); return n; }
static void jf_setup(void)
{
    sb_setup();                           /* the folder, the worker's idle, batch_sub's clients for covers and songs */
    jf_start();
    sl_net_req_fake = NULL;               /* our own client, to the server above */
    snprintf(jf_url_s, sizeof jf_url_s, "127.0.0.1:%d", jfv.port);
    pthread_mutex_lock(&jfv.mu); jfv.emby = jfv.drop_once = false; pthread_mutex_unlock(&jfv.mu);
}
/* the server's page: a new one (id 0) with the address typed, or a saved one; Sign in or Test connection */
static void jf_signin(uint32_t id, const char *user, const char *pw, bool save)
{
    while (npages > 1) { page_pop(); frame(300); }
    sub_edit_page(id); frame(300);
    if (!id) lv_textarea_set_text(sub_url_ta, jf_url_s);
    lv_textarea_set_text(sub_user_ta, user);
    lv_textarea_set_text(sub_pass_ta, pw);
    sb_seq0 = sub_st.test_seq;
    if (save) sub_save_cb(NULL); else sub_test_cb(NULL);
    sb_wait(sb_test_came, 60000);
}
static void jf_open(void) { sb_view = sb_top(); sb_wait(sb_answered, 60000); }
static bool jf_cached_wait(uint32_t srv, const char *id, char *rb, size_t n)
{
    uint64_t t0 = h_ms();
    while (h_ms() - t0 < 60000 && !sl_sub_cached(srv, id, rb, n)) { sub_poll(); frame(30); usleep(10000); }
    return sl_sub_cached(srv, id, rb, n);
}
static void jf_hex(char *out, const char *s) { for (; *s; s++, out += 2) sprintf(out, "%02x", (unsigned char)*s); *out = '\0'; }
/* the song's line in cache.tsv: its starred column (the eighth) */
static int jf_starred_on_card(const char *id)
{
    char p[600], line[2048], pat[80];
    snprintf(p, sizeof p, H_ROOT "%s", SL_SUB_STATE "/cache.tsv");
    snprintf(pat, sizeof pat, "\t%s\t", id);
    FILE *f = fopen(p, "r");
    int st = -1;
    while (f && fgets(line, sizeof line, f))
        if (strstr(line, pat)) { unsigned x[7]; int s; if (sscanf(line, "%x\t%u\t%u\t%u\t%u\t%u\t%u\t%d", &x[0], &x[1], &x[2], &x[3], &x[4], &x[5], &x[6], &s) == 8) st = s; }
    if (f) fclose(f);
    return st;
}

static void jf_tests(void)
{
    struct mp3entry track0 = test_track;
    int status0 = test_status;
    bool conn0 = wf_st.connected;
    jf_setup();
    sb_reset();
    wf_st.connected = true; sl_sub_online(true);
    /* ---- the reader, a byte at a time and in sevens: escapes, a surrogate pair, a song's nested
     * artists, its favourite and pictures, ticks past 2^31, a container list, a folder skipped, nulls */
    {
        static const char js[] = "{\"Items\":[{\"Name\":\"Caf\\u00e9 \\\"Q\\\" \\ud83c\\udfb5\",\"ServerId\":\"x\",\"Id\":\"s1\",\"RunTimeTicks\":3000000000,"
            "\"IndexNumber\":3,\"ParentIndexNumber\":null,\"Type\":\"Audio\",\"UserData\":{\"IsFavorite\":true,\"Key\":\"k\"},\"Artists\":[\"Guest\",\"Main\"],"
            "\"ArtistItems\":[{\"Name\":\"Guest\",\"Id\":\"g1\"}],\"AlbumArtist\":\"Main\",\"AlbumArtists\":[{\"Name\":\"Main\",\"Id\":\"m1\"},{\"Name\":\"Other\",\"Id\":\"m2\"}],"
            "\"Album\":\"A\\/B\",\"AlbumId\":\"al9\",\"AlbumPrimaryImageTag\":\"t\",\"ImageTags\":{\"Primary\":\"own\"},\"Container\":\"mov,mp4,m4a,m4b\","
            "\"MediaStreams\":[{\"Codec\":\"aac\",\"Id\":\"no\"}]},"
            "{\"Name\":\"A folder\",\"Id\":\"f1\",\"Type\":\"Folder\"},"
            "{\"Name\":\"Two\",\"Id\":\"s2\",\"Type\":\"Audio\",\"RunTimeTicks\":-5,\"Container\":\"flac\",\"ImageTags\":{\"Primary\":\"x\"},\"UserData\":{\"IsFavorite\":false}}],"
            "\"TotalRecordCount\":3,\"StartIndex\":0}";
        static const size_t slices[] = { 1, 7, 4096 };
        for (int i = 0; i < 3; i++)
        {
            struct sl_sub_list l;
            assert(sl_sub_test_jf_parse(js, slices[i], SL_SUB_SONG, &l) == 3);
            assert(l.n == 2 && !strcmp(sl_sub_s(&l, l.it[0].title), "Caf\xc3\xa9 \"Q\" \xf0\x9f\x8e\xb5") && !strcmp(sl_sub_s(&l, l.it[0].id), "s1"));
            assert(l.it[0].kind == SL_SUB_SONG && l.it[0].dur == 300 && l.it[0].track == 3 && !l.it[0].disc && l.it[0].starred);
            assert(!strcmp(sl_sub_s(&l, l.it[0].artist), "Main") && !strcmp(sl_sub_s(&l, l.it[0].artist_id), "m1") && !strcmp(sl_sub_s(&l, l.it[0].album), "A/B"));
            assert(!strcmp(sl_sub_s(&l, l.it[0].cover), "al9") && !strcmp(sl_sub_s(&l, l.it[0].suffix), "m4a"));
            assert(!strcmp(sl_sub_s(&l, l.it[1].id), "s2") && !l.it[1].dur && !l.it[1].starred && !strcmp(sl_sub_s(&l, l.it[1].suffix), "flac") &&
                   !strcmp(sl_sub_s(&l, l.it[1].cover), "s2"));
            sl_sub_list_free(&l);
        }
    }
    printf("PASS: jellyfin: the answers' reader in any slices (escapes, nested artists, ticks past 2^31, m4a out of a container list).\n");

    /* ---- nothing goes out until a server is added: Wi-Fi up and down, the page, idle */
    {
        subsonic_page(); frame(300);
        assert(h_text_ci(h_top(), "Add your Navidrome, Jellyfin, Emby or Subsonic server"));
        while (npages > 1) { page_pop(); frame(300); }
        sub_servers_page(); frame(300);
        assert(h_text_ci(h_top(), "Navidrome, Jellyfin, Emby, Subsonic and more"));
        while (npages > 1) { page_pop(); frame(300); }
        for (int i = 0; i < 3; i++) { wf_st.connected = false; sl_sub_online(false); sub_poll(); frame(100); wf_st.connected = true; sl_sub_online(true); sub_poll(); frame(100); }
        uint64_t t0 = h_ms();
        while (h_ms() - t0 < 10000) { sub_poll(); frame(60); usleep(20000); }
        assert(jf_n(&jfv.reqs) == 0 && !sl_sub_busy());
    }
    printf("PASS: jellyfin: with no server saved, Wi-Fi going up and down and 10 s idle ask nothing of anyone.\n");

    /* ---- signing in: found after Subsonic's ping, a wrong password, the headers, what is kept */
    struct sl_sub_server srv;
    char dev0[40];
    {
        jf_signin(0, "listener", "wrong", true);
        assert(sub_st.test_err == SL_SUB_E_AUTH && !sl_sub_server(0, NULL) && h_text_ci(sub_edit_obj, "Wrong user name or password."));
        assert(strstr(jfv.last_auth, "MediaBrowser Client=\"GabagoolOS\", Device=\"HiBy R1\", DeviceId=\"") && strstr(jfv.last_auth, "Version=\"") &&
               !strstr(jfv.last_auth, "Token=") && strlen(jfv.last_dev) == 16);
        /* Test connection: it says what it found, and keeps nothing, not even a key on the server */
        int live0 = jf_n(&jfv.n_live), out0 = jf_n(&jfv.logouts);
        jf_signin(0, "listener", JF_PW, false);
        assert(!sub_st.test_err && sub_st.test_family == SL_SUB_JELLYFIN && !sl_sub_server(0, NULL));
        assert(jf_n(&jfv.logouts) == out0 + 1 && jf_n(&jfv.n_live) == live0);
        assert(h_text_ci(sub_edit_obj, "Connected: Jellyfin 10.10.3"));
        int auths0 = jf_n(&jfv.auths);
        jf_signin(0, "listener", JF_PW, true);
        assert(!sub_st.test_err && sub_st.test_saved && jf_n(&jfv.auths) == auths0 + 1);
        assert(sl_sub_server(0, &srv) && srv.family == SL_SUB_JELLYFIN && !strcmp(srv.name, "Jellyfin") && !strcmp(srv.version, "10.10.3") &&
               !strcmp(srv.kind, "Jellyfin") && !srv.open && !srv.api_key);
        snprintf(dev0, sizeof dev0, "%s", jfv.last_dev);
        /* the key, our ids; the password neither as it is nor in hex; the file the owner's only */
        struct stat st;
        char p[600], hx[200];
        snprintf(p, sizeof p, H_ROOT "%s", SL_SUB_STATE "/servers.tsv");
        assert(!stat(p, &st) && (st.st_mode & 077) == 0);
        jf_hex(hx, JF_TAIL);
        assert(h_has(SL_SUB_STATE "/servers.tsv", hx) && h_has(SL_SUB_STATE "/servers.tsv", JF_UID) && h_has(SL_SUB_STATE "/servers.tsv", dev0));
        jf_hex(hx, JF_PW);
        assert(!h_has(SL_SUB_STATE "/servers.tsv", hx) && !h_has(SL_SUB_STATE "/servers.tsv", "pw \"q\"") && !h_has("/.rockbox/gabagool/sloppy.log", "pw \"q\""));
        /* read again from the card: the same, its kind kept */
        sl_sub_test_forget();
        struct sl_sub_server again;
        assert(sl_sub_server(0, &again) && again.id == srv.id && again.family == SL_SUB_JELLYFIN && !strcmp(again.url, srv.url));
        /* its page: the password heading, the hint and the note of these servers */
        sub_edit_page(srv.id); frame(300);
        assert(h_text_ci(sub_edit_obj, "PASSWORD") && !h_text_ci(sub_edit_obj, "PASSWORD OR API KEY") && h_text_ci(sub_edit_obj, "Jellyfin 10.10.3") &&
               h_text_ci(sub_edit_obj, "Jellyfin and Emby see the password once"));
        while (npages > 1) { page_pop(); frame(300); }
        /* signed in again: the same device, its old key ended and the new one kept */
        int rv0 = jf_n(&jfv.revoked);
        jf_signin(srv.id, "listener", JF_PW, true);
        assert(!sub_st.test_err && !strcmp(jfv.last_dev, dev0) && jf_n(&jfv.revoked) == rv0 + 1);
        /* Test connection with the password typed: a device of its own, signed out after; the saved key still stands */
        out0 = jf_n(&jfv.logouts);
        jf_signin(srv.id, "listener", JF_PW, false);
        assert(!sub_st.test_err && strcmp(jfv.last_dev, dev0) && jf_n(&jfv.revoked) == rv0 + 1 && jf_n(&jfv.logouts) == out0 + 1);
        assert(h_text_ci(sub_edit_obj, "Connected: Jellyfin 10.10.3"));
        /* a test with no password checks the saved key, and sends none */
        int pw0 = jf_n(&jfv.pw_bodies), users0 = jf_n(&jfv.user_gets);
        jf_signin(srv.id, "listener", "", false);
        assert(!sub_st.test_err && jf_n(&jfv.pw_bodies) == pw0 && jf_n(&jfv.user_gets) == users0 + 1);
        assert(sl_sub_server(0, &srv) && srv.family == SL_SUB_JELLYFIN);
    }
    printf("PASS: jellyfin: found where Subsonic is not; a wrong password says so and keeps nothing; MediaBrowser header with our device; key, user id and device id 0600, the password never; signing in again keeps the device and ends its old key; a test with the password signs in as another device and out, the saved key standing; a test with no password sends none.\n");

    /* ---- the server's page in every language and text size, new and saved: each hint whole in its field;
     * on first look the password clear of the keyboard and the address still in view; Sign in and Save
     * whole on the wide key, on every keyboard */
    {
        int lang0 = global_settings.sloppy_language, step0 = sl_text_step, looks = 0, keys = 0, worst = 0;
        for (int lang = 0; lang <= SL_LANG_LAST; lang++)
            for (int step = 0; step < SL_TEXT_STEPS; step++)
                for (int saved = 0; saved < 2; saved++)
                {
                    global_settings.sloppy_language = lang; sl_text_step = step;
                    while (npages > 1) { page_pop(); frame(300); }
                    sub_edit_page(saved ? srv.id : 0); frame(300);
                    struct kb *kb = kb_of_page(sub_edit_obj);
                    assert(kb);
                    lv_obj_t *fields[3] = { sub_url_ta, sub_user_ta, sub_pass_ta };
                    for (int i = 0; i < 3; i++)
                    {
                        if (lv_textarea_get_text(fields[i])[0]) continue;   /* the hint shows only in an empty field */
                        lv_point_t z;
                        lv_text_get_size(&z, lv_textarea_get_placeholder_text(fields[i]),
                                         lv_obj_get_style_text_font(fields[i], LV_PART_TEXTAREA_PLACEHOLDER), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                        if (z.x > lv_obj_get_content_width(fields[i]))
                            printf("jellyfin page %s, text %d, %s: hint \"%s\" %d px in a field of %d\n", sl_lang_code(lang), step, saved ? "saved" : "new",
                                   lv_textarea_get_placeholder_text(fields[i]), (int)z.x, (int)lv_obj_get_content_width(fields[i]));
                        assert(z.x <= lv_obj_get_content_width(fields[i]));
                    }
                    lv_area_t k, pw, url, body;
                    lv_obj_get_coords(kb->root, &k);
                    lv_obj_get_coords(sub_pass_ta, &pw);
                    lv_obj_get_coords(sub_url_ta, &url);
                    lv_obj_get_coords(lv_obj_get_parent(lv_obj_get_parent(sub_url_ta)), &body);
                    if (pw.y2 >= k.y1 || url.y1 < body.y1)
                        printf("jellyfin page %s, text %d, %s: password %d..%d, keyboard from %d, address from %d, page from %d\n", sl_lang_code(lang), step,
                               saved ? "saved" : "new", (int)pw.y1, (int)pw.y2, (int)k.y1, (int)url.y1, (int)body.y1);
                    assert(pw.y2 < k.y1 && url.y1 >= body.y1);
                    looks++;
                    if (step) continue;   /* the keyboard keeps one size */
                    for (int lay = 0; lay < KB_N; lay++)
                    {
                        kb_switch(kb, lay);
                        for (int i = 0; i < kb->nk; i++)
                        {
                            struct kb_key *kk = &kb->k[i];
                            if (kk->act != KA_ENTER) continue;
                            int w = lv_obj_get_width(kk->o), lw = lv_obj_get_width(kk->l);
                            if (lv_label_get_long_mode(kk->l) == LV_LABEL_LONG_DOT || lw > w - 2 * SL_SP_S)
                                printf("jellyfin page %s, keyboard %s: \"%s\" %d px on a key of %d\n", sl_lang_code(lang), kb_defs[lay].name,
                                       lv_label_get_text(kk->l), lw, w);
                            assert(lv_label_get_long_mode(kk->l) != LV_LABEL_LONG_DOT && lw <= w - 2 * SL_SP_S);
                            if (!keys || w - lw < worst) worst = w - lw;
                            keys++;
                        }
                        lv_area_t last;
                        lv_obj_get_coords(kb->k[kb->nk - 1].o, &last);
                        assert(last.x2 <= k.x2);
                    }
                    kb_switch(kb, kb_chosen(0));
                }
        if (getenv("SLOPPY_JF_SHOTS"))   /* SLOPPY_JF_SHOTS=<dir>: both pages in Hebrew, dark and light, Standard and Largest */
        {
            int theme0 = global_settings.sloppy_theme;
            for (int th = 0; th < 2; th++)
                for (int step = 0; step < SL_TEXT_STEPS; step += SL_TEXT_STEPS - 1)
                    for (int saved = 0; saved < 2; saved++)
                    {
                        global_settings.sloppy_language = 4; sl_text_step = step; global_settings.sloppy_theme = th;
                        appearance_reload(NULL); frame(600);
                        while (npages > 1) { page_pop(); frame(300); }
                        sub_edit_page(saved ? srv.id : 0); frame(300);
                        if (!saved) { lv_textarea_set_text(sub_url_ta, "jellyfin.local:8096"); lv_textarea_set_text(sub_user_ta, "listener"); }
                        char nm[400];
                        snprintf(nm, sizeof nm, "%s/jellyfin-%s__hebrew-%s%s.ppm", getenv("SLOPPY_JF_SHOTS"), saved ? "signed-in" : "sign-in",
                                 th ? "light" : "dark", step ? "-largest-text" : "");
                        shot(nm);
                    }
            global_settings.sloppy_theme = theme0; global_settings.sloppy_language = lang0; sl_text_step = step0;
            appearance_reload(NULL); frame(600);
        }
        global_settings.sloppy_language = lang0; sl_text_step = step0;
        while (npages > 1) { page_pop(); frame(300); }
        printf("PASS: jellyfin: a server's page, new and saved, in %d looks (every language and text size): the hints whole, the password clear of the keyboard and the address in view on first look; Sign in and Save whole on %d wide keys, every keyboard (the closest with %d px to spare).\n",
               looks, keys, worst);
    }

    /* ---- browsing */
    {
        while (npages > 1) { page_pop(); frame(300); }
        subsonic_page(); frame(200);
        jf_open();
        assert(sb_view->l.n == SL_SUB_PAGE_N && strstr(jfv.last_q, "SortBy=DateCreated") && h_text_ci(h_top(), "Album 3"));
        sub_link_open(0);
        jf_open();
        assert(sb_view->what == SL_SUB_Q_ARTISTS && sb_view->l.n == 12 && sb_view->l.it[0].kind == SL_SUB_ARTIST && h_text_ci(h_top(), "Artist 12"));
        page_pop(); frame(300);
        sub_artist_page("ar1", "Artist 1");
        jf_open();
        assert(!sb_view->l.err && sb_view->l.head.kind == SL_SUB_ARTIST && !strcmp(sl_sub_s(&sb_view->l, sb_view->l.head.title), "Artist 1"));
        assert(sb_view->l.n == 8 && sb_view->l.it[0].kind == SL_SUB_ALBUM && strstr(jfv.last_q, "AlbumArtistIds=ar1") && strstr(jfv.last_q, "SortBy=ProductionYear,SortName"));
        page_pop(); frame(300);
        /* albums, 40 a page, as the server counts them */
        sub_link_open(1);
        jf_open();
        assert(sb_view->l.n == SL_SUB_PAGE_N && sb_view->l.more);
        for (int pg = 1; pg <= 2; pg++)
        {
            h_click(h_row(h_top(), "More  " LV_SYMBOL_RIGHT));
            sb_wait(sb_answered, 60000);
            char si[16];
            assert(sb_q(strchr(jfv.last_q, '?') + 1, "StartIndex", si, sizeof si) && atoi(si) == 40 * pg);
            assert(sb_view->l.n == (pg == 1 ? 40 : 10) && sb_view->l.more == (pg == 1));
        }
        sub_order_pick(1);                /* Recently played: the songs played last, as their albums */
        sb_wait(sb_answered, 60000);
        assert(sb_view->l.n == 3 && !strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[0].id), "al5") && !strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[1].id), "al7") &&
               !strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[2].id), "al2") && !sb_view->l.more && strstr(jfv.last_q, "SortBy=DatePlayed"));
        assert(!strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[0].title), "Album 5") && !strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[0].cover), "al5"));
        sub_order_pick(2);
        sb_wait(sb_answered, 60000);
        assert(strstr(jfv.last_q, "SortBy=Random"));
        sub_order_pick(4);
        sb_wait(sb_answered, 60000);
        assert(strstr(jfv.last_q, "SortBy=SortName") && !strstr(jfv.last_q, "Filters="));
        sub_order_pick(3);
        sb_wait(sb_answered, 60000);
        assert(strstr(jfv.last_q, "Filters=IsFavorite") && sb_view->l.n == 1 && !sb_view->l.more);
        page_pop(); frame(300);
        /* an album: its head (cover, name, artist, year), its songs by disc and track */
        sub_album_page("al1", "Kite");
        jf_open();
        const struct sl_sub_list *l = &sb_view->l;
        assert(!l->err && l->n == 6 && l->head.kind == SL_SUB_ALBUM && !strcmp(sl_sub_s(l, l->head.title), "Caf\xc3\xa9 Kite") &&
               !strcmp(sl_sub_s(l, l->head.artist), "Artist 1") && l->head.year == 2001 && !strcmp(sl_sub_s(l, l->head.cover), "al1") && l->head.count == 6);
        for (int i = 0; i < 6; i++) assert(l->it[i].disc == (i < 3 ? 1 : 2) && l->it[i].track == i % 3 + 1 && l->it[i].dur == (uint32_t)(180 + (i + 1) * 7));
        assert(!strcmp(sl_sub_s(l, l->it[0].artist_id), "ar1") && h_text_ci(h_top(), "Caf\xc3\xa9 Kite") && h_text_ci(h_top(), "DISC 2"));
        page_pop(); frame(300);
        if (getenv("SLOPPY_JF_SHOTS"))   /* SLOPPY_JF_SHOTS=<dir>: the album in Hebrew, dark and light, Standard and Largest */
        {
            int lang0 = global_settings.sloppy_language, step0 = sl_text_step, theme0 = global_settings.sloppy_theme;
            for (int th = 0; th < 2; th++)
                for (int step = 0; step < SL_TEXT_STEPS; step += SL_TEXT_STEPS - 1)
                {
                    global_settings.sloppy_language = 4; sl_text_step = step; global_settings.sloppy_theme = th;
                    appearance_reload(NULL); frame(600);
                    while (npages > 1) { page_pop(); frame(300); }
                    subsonic_page(); frame(200); jf_open();
                    sub_album_page("al1", "Kite"); jf_open();
                    char nm[400];
                    snprintf(nm, sizeof nm, "%s/jellyfin-browse-album__hebrew-%s%s.ppm", getenv("SLOPPY_JF_SHOTS"), th ? "light" : "dark", step ? "-largest-text" : "");
                    shot(nm);
                }
            global_settings.sloppy_language = lang0; sl_text_step = step0; global_settings.sloppy_theme = theme0;
            appearance_reload(NULL); frame(600);
            while (npages > 1) { page_pop(); frame(300); }
            subsonic_page(); frame(200); jf_open();
        }
        sub_link_open(2);
        jf_open();
        assert(sb_view->l.n == 2 && h_text_ci(h_top(), "Late Night Drive"));
        page_pop(); frame(300);
        sub_playlist_page("p1", "Late Night Drive");
        jf_open();
        {
            static const char *const order[5] = { "s3-1", "s4-2", "s5-3", "s1-4", "s6-1" };
            assert(sb_view->l.n == 5 && sb_view->l.head.kind == SL_SUB_PLAYLIST && sb_view->l.head.count == 5);
            for (int i = 0; i < 5; i++) assert(!strcmp(sl_sub_s(&sb_view->l, sb_view->l.it[i].id), order[i]));
        }
        page_pop(); frame(300);
        sub_list_page(SL_SUB_Q_SEARCH, "kite", "kite");
        jf_open();
        assert(sb_view->l.n == 5 && sb_view->l.it[0].kind == SL_SUB_ARTIST && sb_view->l.it[1].kind == SL_SUB_ALBUM && sb_view->l.it[4].kind == SL_SUB_SONG &&
               h_text_ci(h_top(), "Artist 1") && h_text_ci(h_top(), "Song 3"));
        page_pop(); frame(300);
        sub_link_open(3);
        jf_open();
        assert(sb_view->what == SL_SUB_Q_STARRED && sb_view->l.n == 3 && sb_view->l.it[2].starred);
        page_pop(); frame(300);
        sub_list_page(SL_SUB_Q_ALBUM, "al999", "Gone");
        jf_open();
        assert(sb_view->l.err == SL_SUB_E_NOTFOUND && h_text_ci(h_top(), "It's no longer on the server."));
        while (npages > 1) { page_pop(); frame(300); }
        sb_wait(sb_idle, 60000);
        assert(jf_n(&jfv.art_gets) > 0 && sl_sub_art_have("al3"));
        pthread_mutex_lock(&jfv.mu);
        assert(!jfv.tok_in_query && !jfv.emby_hdr_seen);
        pthread_mutex_unlock(&jfv.mu);
    }
    printf("PASS: jellyfin: artists, an artist's albums by year, albums by order paged 40 by the server's count, recently played as albums, an album of two discs from its head, a playlist in its order, search, starred, a missing album; covers with no key; the key never in a list's address.\n");

    /* ---- songs onto the card: the file as it is, or made smaller, by the quality */
    char rb[400], want[400];
    {
        struct sl_sub_prefs pf0, pf;
        sl_sub_prefs(&pf0);
        pf = pf0; pf.quality = SL_SUB_Q_ORIGINAL; sl_sub_prefs_set(&pf);
        sub_album_page("al1", "Kite");
        jf_open();
        int idx[1] = { 0 };
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1);
        assert(jf_cached_wait(srv.id, "s1-1", rb, sizeof rb));
        snprintf(want, sizeof want, "%s/Artist 1/Caf\xc3\xa9 Kite/01 Song 1.flac", SB_FOLDER);
        assert(!strcmp(rb, want) && sb_is(rb, jf_size(1)) && strstr(jfv.last_dl, "/Audio/s1-1/stream") && strstr(jfv.last_dl, "static=true") &&
               strstr(jfv.last_dl, "ApiKey=") && strstr(jfv.last_dl, JF_TAIL));
        struct stat st;
        char cov[400];
        snprintf(cov, sizeof cov, "%s/Artist 1/Caf\xc3\xa9 Kite/cover.jpg", SB_FOLDER);
        /* the cover is asked for once the song is in, with nothing said to be on: waited for itself */
        for (int i = 0; i < 2000 && !(h_file(cov, &st) && st.st_size > 100); i++) { sub_poll(); frame(30); usleep(10000); }
        sb_wait(sb_idle, 60000);
        assert(h_file(cov, &st) && st.st_size > 100 && h_has(SL_SUB_STATE "/cache.tsv", "\ts1-1\t"));
        /* disc 2 */
        idx[0] = 4;
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s1-5", rb, sizeof rb) && strstr(rb, "/2-02 Song 5.flac"));
        while (npages > 1) { page_pop(); frame(300); }
        /* cut off half way: on from where it was, by Range */
        pthread_mutex_lock(&jfv.mu); jfv.drop_once = true; jfv.range_from_max = 0; pthread_mutex_unlock(&jfv.mu);
        sub_album_page("al4", "Album 4");
        jf_open();
        idx[0] = 0;
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s4-1", rb, sizeof rb));
        assert(sb_is(rb, jf_size(1)) && jf_n(&jfv.range_from_max) >= sbv.slice);
        /* MP3 320: the universal address, an MP3 */
        pf.quality = SL_SUB_Q_MP3; sl_sub_prefs_set(&pf);
        idx[0] = 1;
        int u0 = jf_n(&jfv.universals);
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s4-2", rb, sizeof rb));
        assert(strstr(rb, "/02 Song 2.mp3") && sb_is(rb, jf_tsize(2)) && jf_n(&jfv.universals) == u0 + 1 && strstr(jfv.last_univ, "Container=mp3") &&
               strstr(jfv.last_univ, "MaxStreamingBitrate=320000") && strstr(jfv.last_univ, "TranscodingProtocol=http") && strstr(jfv.last_univ, "ApiKey=") && strstr(jfv.last_univ, JF_TAIL));
        /* Opus 128 */
        pf.quality = SL_SUB_Q_OPUS; sl_sub_prefs_set(&pf);
        idx[0] = 2;
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s4-3", rb, sizeof rb));
        assert(strstr(rb, "/03 Song 3.opus") && strstr(jfv.last_univ, "AudioCodec=opus") && strstr(jfv.last_univ, "TranscodingContainer=ogg") &&
               strstr(jfv.last_univ, "MaxStreamingBitrate=128000"));
        while (npages > 1) { page_pop(); frame(300); }
        /* Original: a file Rockbox can't play comes as an MP3; an m4a out of a container list as it is */
        pf.quality = SL_SUB_Q_ORIGINAL; sl_sub_prefs_set(&pf);
        sub_album_page("al3", "Album 3");
        jf_open();
        idx[0] = 0;
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s3-1", rb, sizeof rb));
        assert(strstr(rb, "/01 Song 1.mp3") && sb_is(rb, jf_tsize(1)) && strstr(jfv.last_univ, "AudioCodec=mp3"));
        while (npages > 1) { page_pop(); frame(300); }
        sub_album_page("al2", "Album 2");
        jf_open();
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(srv.id, "s2-1", rb, sizeof rb));
        assert(strstr(rb, "/01 Song 1.m4a") && sb_is(rb, jf_size(1)) && strstr(jfv.last_dl, "/Audio/s2-1/stream"));
        while (npages > 1) { page_pop(); frame(300); }
        sl_sub_prefs_set(&pf0);
        sb_wait(sb_idle, 60000);
    }
    printf("PASS: jellyfin: Original brings the file as it is (static, resumed by Range) with its cover beside it; MP3 320 and Opus 128 come made smaller by the server; a file Rockbox can't play comes as an MP3.\n");

    /* ---- star and unstar; a play counted while offline is told once Wi-Fi is back */
    {
        sub_ses_end();
        sl_sub_session_new();
        int p0 = jf_n(&jfv.fav_posts), d0 = jf_n(&jfv.fav_dels);
        struct sl_sub_status s;
        sl_sub_status(&s);
        unsigned ss = s.star_seq;
        assert(sl_sub_star(SL_SUB_SONG, "s1-1", true));
        for (int i = 0; i < 3000 && s.star_seq == ss; i++) { sub_poll(); frame(20); usleep(5000); sl_sub_status(&s); }
        assert(!s.star_err && jf_n(&jfv.fav_posts) == p0 + 1 && !strcmp(jfv.last_fav, "POST /UserFavoriteItems/s1-1") && jf_starred_on_card("s1-1") == 1);
        ss = s.star_seq;
        assert(sl_sub_star(SL_SUB_SONG, "s1-1", false));
        for (int i = 0; i < 3000 && s.star_seq == ss; i++) { sub_poll(); frame(20); usleep(5000); sl_sub_status(&s); }
        assert(!s.star_err && jf_n(&jfv.fav_dels) == d0 + 1 && !strcmp(jfv.last_fav, "DELETE /UserFavoriteItems/s1-1") && jf_starred_on_card("s1-1") == 0);
        wf_st.connected = false; sl_sub_online(false);
        assert(sl_sub_cached(srv.id, "s1-1", rb, sizeof rb));
        int pl0 = jf_n(&jfv.played);
        assert(sl_sub_scrobble(rb, 1792576800u, false));      /* playing now: not theirs to hear */
        assert(sl_sub_scrobble(rb, 1792576800u, true));
        sl_sub_status(&s);
        assert(s.scrobbles == 1 && h_has(SL_SUB_STATE "/scrobbles.tsv", "s1-1"));
        wf_st.connected = true; sl_sub_online(true);
        uint64_t t0 = h_ms();
        while (h_ms() - t0 < 40000 && jf_n(&jfv.played) == pl0) { sub_poll(); frame(30); usleep(10000); }
        sb_wait(sb_idle, 60000);
        sl_sub_status(&s);
        assert(jf_n(&jfv.played) == pl0 + 1 && !s.scrobbles && strstr(jfv.last_played, "POST /UserPlayedItems/s1-1?") &&
               strstr(jfv.last_played, "DatePlayed=2026-10-21T10%3A00%3A00Z"));
    }
    printf("PASS: jellyfin: star and unstar (POST and DELETE, the card's mark follows); a play counted offline waits on the card and is told as played once Wi-Fi is back; now playing is not sent.\n");

    /* ---- offline: the card's albums show and play; kept offline survives clearing; removing the server */
    {
        sub_ses_end();
        sl_sub_session_new();
        sub_album_page("al5", "Album 5");
        jf_open();
        sub_keep_apply(1);
        uint64_t t0 = h_ms();
        while (h_ms() - t0 < 60000 && !sb_idle()) { sub_poll(); frame(30); usleep(10000); }
        assert(sl_sub_pinned(SL_SUB_ALBUM, "al5"));
        while (npages > 1) { page_pop(); frame(300); }
        wf_st.connected = false; sl_sub_online(false);
        sub_poll(); frame(100);
        sub_offline_page(); frame(200);
        jf_open();
        assert(sb_view->l.n >= 4 && h_text_ci(h_top(), "Caf\xc3\xa9 Kite") && h_text_ci(h_top(), "Album 5"));
        while (npages > 1) { page_pop(); frame(300); }
        sub_album_page("al1", "Kite");
        jf_open();
        assert(!sb_view->l.err && sb_view->l.offline && sb_view->l.n == 2);
        test_status = 0;
        sub_play(sb_view, -1, false);
        for (int i = 0; i < 400 && !sub_ses.pl_n; i++) { sub_poll(); frame(20); }
        assert(sub_ses.pl_n == 2 && test_status == AUDIO_STATUS_PLAY);
        while (npages > 1) { page_pop(); frame(300); }
        sub_ses_end();
        sl_sub_session_new();
        assert(sl_sub_clear());
        for (int n = 1; n <= 4; n++) { char id[16]; snprintf(id, sizeof id, "s5-%d", n); assert(sl_sub_cached(srv.id, id, NULL, 0)); }
        assert(!sl_sub_cached(srv.id, "s1-1", NULL, 0));
        wf_st.connected = true; sl_sub_online(true);
        int files = sb_count_files(SB_FOLDER);
        assert(files >= 4 && sl_sub_remove(srv.id) && !sl_sub_server(0, NULL));
        char hx[80];
        jf_hex(hx, JF_TAIL);
        assert(!h_has(SL_SUB_STATE "/servers.tsv", hx) && sb_count_files(SB_FOLDER) == files);
    }
    printf("PASS: jellyfin: offline, Downloaded lists its albums and an album plays from the card; one kept offline survives removing the rest; removing the server takes its key and leaves the songs.\n");

    /* ---- Emby: under /emby, its own headers, api_key in a download's address */
    {
        sb_reset();
        wf_st.connected = true; sl_sub_online(true);
        pthread_mutex_lock(&jfv.mu); jfv.emby = true; pthread_mutex_unlock(&jfv.mu);
        jf_signin(0, "listener", JF_PW, true);
        struct sl_sub_server e;
        assert(!sub_st.test_err && sub_st.test_family == SL_SUB_EMBY && sl_sub_server(0, &e) && e.family == SL_SUB_EMBY);
        size_t ul = strlen(e.url);
        assert(ul > 5 && !strcmp(e.url + ul - 5, "/emby") && !strcmp(e.name, "Emby") && !strcmp(e.version, "4.8.10"));
        static const char emby_auth[] = "Emby Client=\"GabagoolOS\", Device=\"HiBy R1\", DeviceId=\"";
        assert(!strncmp(jfv.last_auth, emby_auth, sizeof emby_auth - 1) && strlen(jfv.last_dev) == 16);
        sub_list_page(SL_SUB_Q_ARTISTS, "", "Artists");
        jf_open();
        assert(sb_view->l.n == 12);
        sub_album_page("al6", "Album 6");
        jf_open();
        int idx[1] = { 0 };
        assert(sl_sub_fetch(&sb_view->l, idx, 1, sl_sub_session_new()) == 1 && jf_cached_wait(e.id, "s6-1", rb, sizeof rb));
        assert(strstr(jfv.last_dl, "api_key=") && strstr(jfv.last_dl, JF_TAIL) && !strstr(jfv.last_dl, "ApiKey="));
        struct sl_sub_status s;
        sl_sub_status(&s);
        unsigned ss = s.star_seq;
        assert(sl_sub_star(SL_SUB_SONG, "s6-1", true));
        for (int i = 0; i < 3000 && s.star_seq == ss; i++) { sub_poll(); frame(20); usleep(5000); sl_sub_status(&s); }
        assert(!s.star_err && !strcmp(jfv.last_fav, "POST /Users/" JF_UID "/FavoriteItems/s6-1"));
        assert(!jfv.tok_in_query);
        while (npages > 1) { page_pop(); frame(300); }
        sb_wait(sb_idle, 60000);
        pthread_mutex_lock(&jfv.mu); jfv.emby = false; pthread_mutex_unlock(&jfv.mu);
    }
    printf("PASS: emby: found under /emby and saved there, its X-Emby headers, api_key in a download's address only, its own favourites path.\n");

    /* ---- memory: open and close its pages, and what stays after */
    {
        sb_reset();
        wf_st.connected = true; sl_sub_online(true);
        jf_signin(0, "listener", JF_PW, true);
        while (npages > 1) { page_pop(); frame(300); }
        sb_wait(sb_idle, 60000);
        for (int i = 0; i < 10; i++) { sub_poll(); frame(100); }
        malloc_statistics_t m0, m1;
        for (int round = 0; round < 21; round++)
        {
            if (round == 1) malloc_zone_statistics(NULL, &m0);   /* after the first: covers and caches made once */
            subsonic_page(); jf_open();
            sub_album_page("al1", "Kite"); jf_open();
            sub_list_page(SL_SUB_Q_ARTISTS, "", "Artists"); jf_open();
            sub_playlist_page("p1", "Late Night Drive"); jf_open();
            while (npages > 1) { page_pop(); frame(120); }
            sb_wait(sb_idle, 60000);
        }
        for (int i = 0; i < 10; i++) { sub_poll(); frame(100); }
        malloc_zone_statistics(NULL, &m1);
        long after = ((long)m1.size_in_use - (long)m0.size_in_use) / 1024;
        printf("jellyfin: memory: the worker's state %u bytes; %ld KB left after 20 rounds of its pages\n", (unsigned)sl_sub_test_static_bytes(), after);
#if !__has_feature(address_sanitizer)
        assert(after < 48);
#endif
    }
    printf("PASS: jellyfin: memory back to where it was after its pages open and close 20 times.\n");
    while (npages > 1) { page_pop(); frame(300); }
    if (np_open) { np_hide(0); frame(500); }
    if (acts_open_now) { acts_close(); frame(300); }
    sub_ses_end();
    sl_sub_session_new();
    sb_reset();
    sb_wait(sb_idle, 60000);
    test_track = track0; test_status = status0;
    started = 0;
    wf_st.connected = conn0; sl_sub_online(conn0);
    sl_net_http_fake = NULL; sl_net_dl_fake = NULL;
    tagcache_set_folder_excluded(sl_sub_folder, false);   /* as the suite had it */
}

/* ---- the screen, for the audit and the shots: a Jellyfin server's own page */
static bool jf_au_dirty, jf_au_conn0;
static struct mp3entry jf_track0;
static void jf_au_reset(void)
{
    if (!jf_au_dirty) return;
    jf_au_dirty = false;
    sb_au_made = false;                   /* the servers are not batch_sub's any more */
    sub_ses_end();
    for (int i = 0; i < 100 && !sb_idle(); i++) { sub_poll(); frame(20); usleep(5000); }
    test_track = jf_track0;
    wf_st.connected = jf_au_conn0; sl_sub_online(jf_au_conn0);
    sl_net_http_fake = NULL; sl_net_dl_fake = NULL;
    tagcache_set_folder_excluded(sl_sub_folder, false);
}
static void jf_au(int which)
{
    if (!jf_au_dirty) { jf_au_dirty = true; jf_au_conn0 = wf_st.connected; jf_track0 = test_track; }
    jf_setup();
    wf_st.connected = true; sl_sub_online(true);
    sb_reset();
    sb_au_made = false;
    jf_signin(0, "listener", JF_PW, true);
    while (npages > 1) { page_pop(); frame(300); }
    pop_hide_now();                       /* "Signed in": the page, not the moment after */
    struct sl_sub_server s;
    if (which == 0 && sl_sub_server(0, &s)) sub_edit_page(s.id);
}
