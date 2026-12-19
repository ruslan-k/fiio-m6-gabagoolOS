/* The radio globe: the world to spin, the country under the ring tuned in. Its map is made once on a
 * Mac (sloppy-dev/gen-globe.swift: Natural Earth's countries, radio-browser.info's stations) and read
 * from .rockbox/globe/ while the page is open; all of it is given back when the page closes. Soft
 * green land on a lit sea, a night side to the right where stations glow, a rim of air, stars,
 * paper clouds and a face that blinks. Included by sloppy.c after the stations it tunes. */

#define GL_DIR ROCKBOX_DIR "/globe/"
#define GL_R 176                              /* the globe's radius */
#define GL_CW W                               /* its canvas: the page's width */
#define GL_CH 392
#define GL_CX (GL_CW / 2)
#define GL_CY 196
#define GL_BG 0x0e1a26                        /* the night sky, in every theme */
#define GL_CARD 0x1b2836
#define GL_SLICE (256 * 1024)                 /* the map read a slice a tick */
#define GL_LANGS 14

struct gl_country { char iso[3]; float lat, lon; const char *name[GL_LANGS]; };
static struct
{
    lv_obj_t *page, *img, *name, *line, *play, *next, *eyes[2], *face;
    lv_obj_t *cloud[5];
    lv_timer_t *timer;
    lv_image_dsc_t dsc;
    uint16_t *px;                             /* the canvas */
    int16_t *v;                               /* the disc's pixels: x, y, z of each, x 32767 */
    int32_t *at;                              /* and where each sits in the canvas */
    uint32_t *rc; float rc_lat;               /* each one's place on the map at this tilt (row x 1024 + column, the spin
                                               * added after): worked out again only when the tilt changes */
    uint8_t *lit, *dusk;                      /* its light, and how far into the night side, once a page */
    int n;
    int32_t *edge; uint8_t *edge_a; int nedge;   /* the disc's last pixel, part covered */
    int32_t *rim; uint8_t *rim_a; int nrim;      /* the rim of air on the day side */
    uint8_t *file; int fd; size_t got, size;     /* the map, as read */
    const uint16_t *tex; const uint8_t *kind, *who; int w, h;
    char *ctext; struct gl_country *cty; int ncty;
    float *dot; int ndots;                       /* sin lat, cos lat, sin lon, cos lon a station */
    float lat0, lon0, vlon, vlat;                /* the view, and a flick's speed (radians a millisecond) */
    bool dirty, pressed;
    lv_point_t last; uint32_t last_ms, still_ms;
    int under, tuned, pick;                      /* the country under the ring, the one tuned, its station */
    bool want_play, playing_asked;
    float go_lat, go_lon; uint32_t go_at;        /* Surprise me: where to, and since when */
    float from_lat, from_lon;
    uint32_t blink_at;
    float cloud_x;
} gl;
static uint16_t gl_row[1025];                 /* asin: the map's row for y from -1 to 1 */

static float gl_atan2(float y, float x)       /* within 0.01 degree, no library */
{
    float ax = fabsf(x), ay = fabsf(y), mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return y < 0 ? -r : r;
}
static uint16_t gl_565(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }
static uint16_t gl_mix(uint16_t a, uint16_t b, int t)   /* t of 256 toward b */
{
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)((ar + ((br - ar) * t >> 8)) << 11 | (ag + ((bg - ag) * t >> 8)) << 5 | (ab + ((bb - ab) * t >> 8)));
}

/* the country at a latitude and longitude, from the map's plane of countries; -1 none */
static int gl_who(float lat, float lon)
{
    if (!gl.who) return -1;
    float u = lon / 6.2831853f + 0.5f;
    u -= floorf(u);
    int x = (int)(u * gl.w) & (gl.w - 1), y = (int)((0.5f - lat / 3.1415927f) * gl.h);
    y = y < 0 ? 0 : y >= gl.h ? gl.h - 1 : y;
    return (int)gl.who[y * gl.w + x] - 1;
}

/* the world as it faces the screen now */
static void gl_draw(void)
{
    static const uint16_t night = 0x0063;     /* (4, 12, 30) */
    uint16_t sea[256], seadark = gl_565(20, 60, 110), seasun = gl_565(80, 160, 220);
    for (int l = 0; l < 256; l++) { int f = l * 115 / 100; sea[l] = gl_mix(seadark, seasun, f > 255 ? 255 : f); }
    if (gl.tex && gl.rc_lat != gl.lat0)
    {
        float ct = (float)cos(gl.lat0), st = (float)sin(gl.lat0);
        for (int i = 0; i < gl.n; i++)
        {
            float x = gl.v[3 * i] * (1 / 32767.f), y = gl.v[3 * i + 1] * (1 / 32767.f), z = gl.v[3 * i + 2] * (1 / 32767.f);
            float yw = y * ct + z * st, z1 = z * ct - y * st;
            int row = gl_row[(int)(yw * 512) + 512];
            int col = (int)((gl_atan2(x, z1) * (1 / 6.2831853f) + 64.5f) * gl.w) & (gl.w - 1);
            gl.rc[i] = (uint32_t)(row * gl.w + col);
        }
        gl.rc_lat = gl.lat0;
    }
    float turn = gl.lon0 * (1 / 6.2831853f);
    int spin = (int)((turn - floorf(turn)) * gl.w);   /* the spin: the same columns along for every pixel */
    for (int i = 0; i < gl.n; i++)
    {
        int lit = gl.lit[i];
        uint16_t c;
        if (gl.tex)
        {
            uint32_t rc = gl.rc[i];
            int k = (int)((rc & ~(uint32_t)(gl.w - 1)) | ((rc + (uint32_t)spin) & (uint32_t)(gl.w - 1)));
            if (!gl.kind[k]) c = sea[lit];
            else
            {
                int m = 184 + lit * 82 / 255;     /* 0.72 to 1.04 */
                uint16_t t = gl.tex[k];
                int r = (t >> 11) * m >> 8, g = ((t >> 5) & 63) * m >> 8, b = (t & 31) * m >> 8;
                c = (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
            }
        }
        else c = sea[lit];                     /* the map still on its way: the sea alone */
        if (gl.dusk[i]) c = gl_mix(c, night, gl.dusk[i]);   /* a soft night side on the right */
        gl.px[gl.at[i]] = c;
    }
    for (int i = 0; i < gl.nedge; i++) gl.px[gl.edge[i]] = gl_mix(gl_565(14, 26, 38), gl.px[gl.edge[i]], gl.edge_a[i]);
    uint16_t air = gl_565(190, 236, 255);
    for (int i = 0; i < gl.nrim; i++) gl.px[gl.rim[i]] = gl_mix(gl.px[gl.rim[i]], air, gl.rim_a[i]);
    /* the stations: white on the day side with a little shadow, warm lights on the night side;
     * none under the face */
    float ct = (float)cos(gl.lat0), st = (float)sin(gl.lat0);
    float cl0 = (float)cos(gl.lon0), sl0 = (float)sin(gl.lon0);
    int fx = GL_CX - 104, fy = GL_CY + 38;
    for (int i = 0; i < gl.ndots; i++)
    {
        const float *p = gl.dot + 4 * i;
        float cd = p[3] * cl0 + p[2] * sl0, sd = p[2] * cl0 - p[3] * sl0;   /* cos and sin of (lon - lon0) */
        float xw = p[1] * sd, yw = p[0], z1 = p[1] * cd;
        float y = yw * ct - z1 * st, z = yw * st + z1 * ct;
        if (z < 0.1f) continue;
        int sx = GL_CX + (int)(GL_R * xw), sy = GL_CY - (int)(GL_R * y);
        if ((sx - fx) * (sx - fx) + (sy - fy) * (sy - fy) < 64 * 64) continue;
        bool dark = xw > 0.18f;
        for (int dy = -3; dy <= 3; dy++)
            for (int dx = -3; dx <= 3; dx++)
            {
                int qx = sx + dx, qy = sy + dy, rr = dx * dx + dy * dy;
                if (qx < 0 || qy < 0 || qx >= GL_CW || qy >= GL_CH) continue;
                uint16_t *q = &gl.px[qy * GL_CW + qx];
                if (dark) { if (rr <= 2) *q = gl_mix(*q, 0xff97, 230); else if (rr <= 9) *q = gl_mix(*q, 0xff12, 60); }
                else if (rr <= 3) *q = gl_mix(*q, 0xffdd, 240);
                else if (rr <= 8 && dx >= 0 && dy >= 0) *q = gl_mix(*q, gl_565(16, 40, 70), 120);
            }
    }
    gl.dirty = false;
    lv_obj_invalidate(gl.img);
}

/* the disc's pixels, their edge, the rim, the stars: once a page */
static bool gl_tables(void)
{
    int cap = (int)(3.1416f * (GL_R + 1) * (GL_R + 1)) + 64;
    gl.v = malloc((size_t)cap * 3 * sizeof *gl.v);
    gl.at = malloc((size_t)cap * sizeof *gl.at);
    gl.rc = malloc((size_t)cap * sizeof *gl.rc);
    gl.lit = malloc((size_t)cap); gl.dusk = malloc((size_t)cap);
    gl.rc_lat = 99;                           /* none worked out yet */
    gl.edge = malloc(8 * GL_R * sizeof *gl.edge); gl.edge_a = malloc(8 * GL_R);
    gl.rim = malloc(64 * GL_R * sizeof *gl.rim); gl.rim_a = malloc(64 * GL_R);
    if (!gl.v || !gl.at || !gl.rc || !gl.lit || !gl.dusk || !gl.edge || !gl.edge_a || !gl.rim || !gl.rim_a) return false;
    uint16_t bg = gl_565(14, 26, 38);
    for (int i = 0; i < GL_CW * GL_CH; i++) gl.px[i] = bg;
    gl.n = gl.nedge = gl.nrim = 0;
    for (int py = 0; py < GL_CH; py++)
        for (int px = 0; px < GL_CW; px++)
        {
            float x = (px + 0.5f - GL_CX) / GL_R, y = -(py + 0.5f - GL_CY) / GL_R, r2 = x * x + y * y, r = sqrtf(r2);
            float cover = GL_R + 0.5f - r * GL_R;   /* how much of the pixel the disc covers */
            if (cover <= 0) continue;
            float z = r2 < 1 ? sqrtf(1 - r2) : 0;
            if (gl.n < cap)
            {
                gl.v[3 * gl.n] = (int16_t)(x > 1 ? 32767 : x < -1 ? -32767 : x * 32767);
                gl.v[3 * gl.n + 1] = (int16_t)(y > 1 ? 32767 : y < -1 ? -32767 : y * 32767);
                gl.v[3 * gl.n + 2] = (int16_t)(z * 32767);
                int lit = (int)((x * -0.55f + y * 0.6f + z * 0.58f) * 255);   /* light from the top left */
                gl.lit[gl.n] = (uint8_t)(lit < 0 ? 0 : lit > 255 ? 255 : lit);
                float d = (x - 0.18f) / 0.42f;
                d = d < 0 ? 0 : d > 1 ? 1 : d;
                gl.dusk[gl.n] = (uint8_t)(d * d * (3 - 2 * d) * 0.78f * 255);
                gl.at[gl.n++] = py * GL_CW + px;
            }
            if (cover < 1 && gl.nedge < 8 * GL_R) { gl.edge[gl.nedge] = py * GL_CW + px; gl.edge_a[gl.nedge++] = (uint8_t)(cover * 255); }
            /* the rim: a band 5 px wide inside the edge, from the lower left round the top, fading at its ends */
            float band = r * GL_R - (GL_R - 5);
            if (band > -0.5f && band < 5.5f && gl.nrim < 64 * GL_R)
            {
                float ang = (float)atan2(-y, x);      /* the screen's way round: 0 east, growing clockwise */
                if (ang < 0) ang += 6.2831853f;
                float t = (ang - 3.1415927f * 0.62f) / (3.1415927f * 1.05f);
                if (t > 0 && t < 1)
                {
                    float a = 0.5f * (float)sqrt(sin(3.1415927 * t)) * (band < 0 ? band + 0.5f : band > 5 ? 5.5f - band : 1);
                    gl.rim[gl.nrim] = py * GL_CW + px; gl.rim_a[gl.nrim++] = (uint8_t)(a * 255);
                }
            }
        }
    /* stars, a fixed scatter round the globe */
    uint32_t seed = 17;
    for (int i = 0; i < 46; i++)
    {
        seed = seed * 1103515245u + 12345u; int sx = (int)(seed >> 8) % GL_CW;
        seed = seed * 1103515245u + 12345u; int sy = (int)(seed >> 8) % GL_CH;
        seed = seed * 1103515245u + 12345u; int a = 70 + (int)(seed >> 8) % 120;
        int dx = sx - GL_CX, dy = sy - GL_CY;
        if (dx * dx + dy * dy < (GL_R + 14) * (GL_R + 14)) continue;
        gl.px[sy * GL_CW + sx] = gl_mix(bg, gl_565(220, 235, 255), a);
        if (i % 3 == 0 && sx + 1 < GL_CW) gl.px[sy * GL_CW + sx + 1] = gl_mix(bg, gl_565(220, 235, 255), a / 2);
    }
    for (int i = 0; i <= 1024; i++)
    {
        float yy = (i - 512) / 512.0f;
        if (yy > 1) yy = 1;
        int row = (int)((0.5 - asin(yy) / 3.1415927) * 512);
        gl_row[i] = (uint16_t)(row < 0 ? 0 : row > 511 ? 511 : row);
    }
    return true;
}

/* countries.txt: code, latitude, longitude, then the names */
static void gl_countries(void)
{
    int fd = open(GL_DIR "countries.txt", O_RDONLY);
    if (fd < 0) return;
    off_t size = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
    gl.ctext = size > 0 && size < 256 * 1024 ? malloc((size_t)size + 1) : NULL;
    if (!gl.ctext || read(fd, gl.ctext, (size_t)size) != size) { close(fd); free(gl.ctext); gl.ctext = NULL; return; }
    close(fd);
    gl.ctext[size] = '\0';
    int lines = 0;
    for (char *c = gl.ctext; *c; c++) lines += *c == '\n';
    gl.cty = calloc((size_t)lines + 1, sizeof *gl.cty);
    if (!gl.cty) return;
    for (char *line = gl.ctext, *next; line && *line && gl.ncty <= lines; line = next)
    {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        char *f[3 + GL_LANGS];
        int nf = 0;
        for (char *s = line; nf < 3 + GL_LANGS; nf++) { f[nf] = s; s = strchr(s, '\t'); if (!s) { nf++; break; } *s++ = '\0'; }
        if (nf < 4 || strlen(f[0]) != 2) continue;
        struct gl_country *c = &gl.cty[gl.ncty++];
        memcpy(c->iso, f[0], 3);
        c->lat = strtof(f[1], NULL) * 0.017453293f;
        c->lon = strtof(f[2], NULL) * 0.017453293f;
        for (int k = 0; k < GL_LANGS; k++) c->name[k] = 3 + k < nf ? f[3 + k] : f[3];
    }
}
static const char *gl_name(int k)
{
    int l = global_settings.sloppy_language;
    return k < 0 || k >= gl.ncty ? "" : gl.cty[k].name[l >= 0 && l < GL_LANGS ? l : 0];
}
static void gl_dots(void)
{
    int fd = open(GL_DIR "dots.bin", O_RDONLY);
    if (fd < 0) return;
    off_t size = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
    int n = size > 0 && size < 64 * 1024 ? (int)(size / 4) : 0;
    int16_t *raw = n ? malloc((size_t)n * 4) : NULL;
    gl.dot = n ? malloc((size_t)n * 4 * sizeof *gl.dot) : NULL;
    if (raw && gl.dot && read(fd, raw, (size_t)n * 4) == n * 4)
    {
        for (int i = 0; i < n; i++)
        {
            float la = raw[2 * i] * 0.00017453293f, lo = raw[2 * i + 1] * 0.00017453293f;
            float *p = gl.dot + 4 * i;
            p[0] = (float)sin(la); p[1] = (float)cos(la); p[2] = (float)sin(lo); p[3] = (float)cos(lo);
        }
        gl.ndots = n;
    }
    free(raw);
    close(fd);
}

/* the station the card shows is the one playing */
static bool gl_on_air(void) { return st_on() && st_list && st_n && !strcmp(st_now.url, st_list[gl.pick % st_n].url); }
/* the card under the globe: the country under the ring, then its station */
static void gl_card(void)
{
    if (!gl.name) return;
    label_if_changed(gl.name, gl.under >= 0 ? gl_name(gl.under) : sl_tr("Spin the globe to a country"));
    const char *line;
    char b[160];
    if (gl.under < 0) line = sl_tr("Drag to turn the world");
    else if (!wf_online()) line = sl_tr("Not connected to Wi-Fi");
    else if (gl.under != gl.tuned || st_loading) line = sl_tr("Finding stations\xe2\x80\xa6");
    else if (!st_list || !st_n) line = sl_tr("No stations here yet");
    else
    {
        const struct st_station *s = &st_list[gl.pick % st_n];
        if (s->about[0]) { snprintf(b, sizeof b, "%s \xc2\xb7 %s", s->name, s->about); line = b; }
        else line = s->name;
    }
    label_if_changed(gl.line, line);
    bool can = wf_online() && gl.under >= 0 && gl.under == gl.tuned && !st_loading && st_list && st_n;
    lv_obj_update_flag(gl.play, LV_OBJ_FLAG_HIDDEN, !can);
    if (can)                                          /* its station on air: Stop in its place */
        label_if_changed(lv_obj_get_child(gl.play, 0), sl_tr(gl_on_air() ? LV_SYMBOL_STOP "  Stop" : LV_SYMBOL_PLAY "  Play"));
    lv_obj_update_flag(gl.next, LV_OBJ_FLAG_HIDDEN, !can || st_n < 2);
}
/* the country under the ring: its stations asked for (as a search, so the radio page shows them too) */
static void gl_tune(void)
{
    if (gl.under < 0 || gl.under == gl.tuned || st_loading || !wf_online()) return;
    char url[160];
    gl.tuned = gl.under;
    gl.pick = 0;
    free(st_list); st_list = NULL; st_n = 0;
    st_kind = ST_FOUND;
    strlcpy(st_query, gl_name(gl.under), sizeof st_query);
    snprintf(url, sizeof url, ST_API "bycountrycodeexact/%s?" ST_Q, gl.cty[gl.under].iso);
    st_load(url);
    sl_log("globe: %s under the ring", gl.cty[gl.under].iso);
}
static void gl_play_cb(lv_event_t *e)
{
    (void)e;
    if (gl_on_air()) st_end(NULL);
    else if (st_list && st_n) st_play(gl.pick % st_n);
    gl_card();
}
static void gl_next_cb(lv_event_t *e)
{
    (void)e;
    if (!st_list || !st_n) return;
    gl.pick = (gl.pick + 1) % st_n;
    st_play(gl.pick);
    gl_card();
}
static void gl_surprise_cb(lv_event_t *e)
{
    (void)e;
    if (!gl.ncty) return;
    int k = (int)(sl_ms() * 2654435761u >> 8) % gl.ncty;
    /* not the ice, and a country whose middle is its own land (a small island's sits in the sea) */
    for (int tries = 0; tries < 64 && (fabsf(gl.cty[k].lat) > 1.1f || gl_who(gl.cty[k].lat, gl.cty[k].lon) != k); tries++)
        k = (k + 37) % gl.ncty;
    gl.from_lat = gl.lat0; gl.from_lon = gl.lon0;
    gl.go_lat = gl.cty[k].lat; gl.go_lon = gl.cty[k].lon;
    while (gl.go_lon - gl.from_lon > 3.1415927f) gl.go_lon -= 6.2831853f;   /* the short way round */
    while (gl.go_lon - gl.from_lon < -3.1415927f) gl.go_lon += 6.2831853f;
    gl.go_at = lv_tick_get() | 1;
    gl.vlon = gl.vlat = 0;
    gl.want_play = true;
}

static void gl_drag_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    uint32_t now = lv_tick_get();
    if (code == LV_EVENT_PRESSED) { gl.pressed = true; gl.last = p; gl.last_ms = now; gl.vlon = gl.vlat = 0; gl.go_at = 0; }
    else if (code == LV_EVENT_PRESSING && gl.pressed)
    {
        int dx = p.x - gl.last.x, dy = p.y - gl.last.y;
        uint32_t dt = now - gl.last_ms;
        if (!dx && !dy) return;
        gl.lon0 -= dx / (float)GL_R;
        if (abs(dy) * 2 > abs(dx)) gl.lat0 += dy / (float)GL_R;   /* a sideways spin keeps its tilt (and the tilt's map) */
        else dy = 0;
        gl.lat0 = gl.lat0 > 1.2f ? 1.2f : gl.lat0 < -1.2f ? -1.2f : gl.lat0;
        if (dt) { gl.vlon = -dx / (float)GL_R / dt; gl.vlat = dy / (float)GL_R / dt; }
        gl.last = p; gl.last_ms = now;
        gl.dirty = true;
    }
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
    {
        gl.pressed = false;
        if (now - gl.last_ms > 80) gl.vlon = gl.vlat = 0;   /* held still before letting go: no flick */
        gl.still_ms = now;
    }
}

static void gl_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();                      /* the screen's clock: all of this is motion drawn */
    static uint32_t was;
    uint32_t dt = was && now - was < 200 ? now - was : 33;
    was = now;
    /* the map, a slice a tick */
    if (gl.fd >= 0)
    {
        ssize_t r = read(gl.fd, gl.file + gl.got, gl.size - gl.got < GL_SLICE ? gl.size - gl.got : GL_SLICE);
        if (r > 0) gl.got += (size_t)r;
        if (r <= 0 || gl.got == gl.size)
        {
            close(gl.fd); gl.fd = -1;
            if (gl.got == gl.size && !memcmp(gl.file, "SLGW", 4))
            {
                gl.w = gl.file[4] | gl.file[5] << 8; gl.h = gl.file[6] | gl.file[7] << 8;
                if (gl.w == 1024 && gl.h == 512 && gl.size == 8 + (size_t)gl.w * gl.h * 4)
                {
                    gl.tex = (const uint16_t *)(gl.file + 8);
                    gl.kind = gl.file + 8 + (size_t)gl.w * gl.h * 2;
                    gl.who = gl.kind + (size_t)gl.w * gl.h;
                    gl.dirty = true;
                }
            }
            if (!gl.tex) sl_log("globe: the map would not read (%u of %u bytes)", (unsigned)gl.got, (unsigned)gl.size);
        }
    }
    /* Surprise me: there in a second, easing out */
    if (gl.go_at)
    {
        float k = (now - gl.go_at) / 1000.0f;
        if (k >= 1) { k = 1; gl.go_at = 0; gl.still_ms = now - 600; }
        float e = 1 - (1 - k) * (1 - k) * (1 - k);
        gl.lat0 = gl.from_lat + (gl.go_lat - gl.from_lat) * e;
        gl.lon0 = gl.from_lon + (gl.go_lon - gl.from_lon) * e;
        gl.dirty = true;
    }
    /* a flick slows to a stop */
    else if (!gl.pressed && (fabsf(gl.vlon) > 0.00002f || fabsf(gl.vlat) > 0.00002f))
    {
        gl.lon0 += gl.vlon * dt;
        gl.lat0 += gl.vlat * dt;
        gl.lat0 = gl.lat0 > 1.2f ? 1.2f : gl.lat0 < -1.2f ? -1.2f : gl.lat0;
        float keep = (float)pow(0.94, dt / 16.0);   /* double: the R1's library has no powf of the build's age */
        gl.vlon *= keep; gl.vlat *= keep;
        if (fabsf(gl.vlon) <= 0.00002f && fabsf(gl.vlat) <= 0.00002f) { gl.vlon = gl.vlat = 0; gl.still_ms = now; }
        gl.dirty = true;
    }
    if (gl.dirty)
    {
        gl_draw();
        int k = gl_who(gl.lat0, gl.lon0);
        for (int i = 0; k < 0 && i < 8; i++)            /* on a shore: the land beside it */
            k = gl_who(gl.lat0 + 0.05f * (float)sin(i * 0.785), gl.lon0 + 0.05f * (float)(cos(i * 0.785) / cos(gl.lat0)));
        gl.under = k;
    }
    /* still for 0.7 s: the country under the ring tuned in */
    bool moving = gl.pressed || gl.go_at || gl.vlon || gl.vlat;
    if (!moving && gl.under >= 0 && gl.under != gl.tuned && now - gl.still_ms > 700) gl_tune();
    if (gl.want_play && gl.under == gl.tuned && !st_loading && st_list && st_n && !moving)
    {
        gl.want_play = false;
        st_play(gl.pick);
    }
    /* the clouds drift east, fading out near the edge; the face blinks now and then */
    gl.cloud_x += dt * 0.004f;
    static const int16_t cy[5] = { -118, -150, 40, 128, 20 }, cx0[5] = { -110, 70, 120, -60, -150 };
    for (int i = 0; i < 5; i++)
    {
        float x = cx0[i] + (float)fmod(gl.cloud_x * (1 + i * 0.15), 2 * GL_R + 60);
        if (x > GL_R + 30) x -= 2 * GL_R + 60;
        float d = sqrtf(x * x + cy[i] * cy[i]) / GL_R, a = 0.88f * (1 - d) * 4;
        a = a < 0 ? 0 : a > 0.88f ? 0.88f : a;
        lv_obj_set_pos(gl.cloud[i], GL_CX + (int)x - 31, GL_CY + cy[i] - 25);
        lv_obj_set_style_opa(gl.cloud[i], (lv_opa_t)(a * 255), 0);
    }
    uint32_t tick = lv_tick_get();                     /* the screen's clock: a blink is something drawn */
    if (tick - gl.blink_at > 4200) gl.blink_at = tick;
    bool shut = tick - gl.blink_at < 130;
    for (int i = 0; i < 2; i++) lv_obj_set_height(gl.eyes[i], shut ? 4 : 26);
    gl_card();
}

static void gl_free(void)
{
    if (gl.timer) { lv_timer_delete(gl.timer); gl.timer = NULL; }
    if (gl.fd >= 0) close(gl.fd);
    gl.fd = -1;
    free(gl.px); free(gl.v); free(gl.at); free(gl.rc); free(gl.lit); free(gl.dusk); free(gl.edge); free(gl.edge_a); free(gl.rim); free(gl.rim_a);
    free(gl.file); free(gl.ctext); free(gl.cty); free(gl.dot);
    gl.px = NULL; gl.v = NULL; gl.at = NULL; gl.rc = NULL; gl.lit = gl.dusk = NULL; gl.edge = NULL; gl.edge_a = NULL; gl.rim = NULL; gl.rim_a = NULL;
    gl.file = NULL; gl.ctext = NULL; gl.cty = NULL; gl.dot = NULL;
    gl.tex = NULL; gl.kind = gl.who = NULL;
    gl.ncty = gl.ndots = gl.n = 0;
    gl.page = gl.img = gl.name = gl.line = NULL;
}
static void gl_page_deleted(lv_event_t *e) { if (lv_event_get_target(e) == gl.page) { gl_free(); mini_update(); } }

/* a paper cloud: three puffs on a flat base */
static lv_obj_t *gl_cloud(lv_obj_t *parent)
{
    lv_obj_t *c = box(parent);
    lv_obj_set_size(c, 64, 40);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    static const int8_t px[3][3] = { { -14, -7, 11 }, { 3, -11, 14 }, { 18, -6, 9 } };
    lv_obj_t *base = box(c);
    lv_obj_set_size(base, 62, 13);
    lv_obj_set_pos(base, 1, 24);
    for (int i = 0; i < 4; i++)
    {
        lv_obj_t *o = i ? box(c) : base;
        if (i) { lv_obj_set_size(o, 2 * px[i - 1][2], 2 * px[i - 1][2]); lv_obj_set_pos(o, 32 + px[i - 1][0] - px[i - 1][2], 30 + px[i - 1][1] - px[i - 1][2]); }
        lv_obj_set_style_radius(o, i ? LV_RADIUS_CIRCLE : 6, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(0xf4faff), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    }
    return c;
}

static void globe_page(void)
{
    if (gl.page) return;
    int there = open(GL_DIR "world.bin", O_RDONLY);
    if (there >= 0) close(there);
    if (there < 0) { toast_warn("The globe's map isn't on the card. Copy the .rockbox folder from the download again"); return; }
    if (!sl_mem_room(4096, "the radio globe")) { toast_warn("Not enough memory for the globe right now"); return; }
    memset(&gl, 0, sizeof gl);
    gl.fd = -1; gl.under = gl.tuned = -1;
    gl.lat0 = 0.66f; gl.lon0 = 0.217f;                /* Europe and Africa first, as the mockup */
    gl.px = malloc(GL_CW * GL_CH * 2);
    if (!gl.px || !gl_tables()) { gl_free(); toast_warn("Not enough memory for the globe right now"); return; }
    gl_countries();
    gl_dots();
    gl.fd = open(GL_DIR "world.bin", O_RDONLY);
    gl.size = 8 + 1024 * 512 * 4;
    gl.file = gl.fd >= 0 ? malloc(gl.size) : NULL;
    if (!gl.file && gl.fd >= 0) { close(gl.fd); gl.fd = -1; }

    lv_obj_t *p, *body = page_new("Spin the globe", &p);
    gl.page = p;
    lv_obj_add_event_cb(p, gl_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_bg_color(p, lv_color_hex(GL_BG), 0);
    lv_obj_t *hdr = lv_obj_get_child(p, 0);              /* white words and back arrow on the night sky, in every theme */
    for (uint32_t i = 0; i < lv_obj_get_child_count(hdr); i++)
    {
        lv_obj_t *o = lv_obj_get_child(hdr, (int32_t)i);
        lv_obj_set_style_text_color(o, lv_color_white(), 0);
        for (uint32_t k = 0; k < lv_obj_get_child_count(o); k++) lv_obj_set_style_text_color(lv_obj_get_child(o, (int32_t)k), lv_color_white(), 0);
    }
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_layout(body, LV_LAYOUT_NONE);            /* everything where it is put, over the globe */
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_image_dsc_t *d = &gl.dsc;
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = GL_CW; d->header.h = GL_CH; d->header.stride = GL_CW * 2;
    d->data = (const uint8_t *)gl.px; d->data_size = GL_CW * GL_CH * 2;
    gl.img = lv_image_create(body);
    lv_image_set_src(gl.img, d);
    lv_obj_set_pos(gl.img, 0, 0);
    lv_obj_add_flag(gl.img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(gl.img, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(gl.img, gl_drag_cb, LV_EVENT_ALL, NULL);
    for (int i = 0; i < 5; i++) gl.cloud[i] = gl_cloud(body);
    /* the face: it stays where it is while the world turns under it */
    gl.face = box(body);
    lv_obj_set_size(gl.face, 120, 70);
    lv_obj_set_pos(gl.face, GL_CX - 104 - 60, GL_CY + 38 - 38);
    lv_obj_remove_flag(gl.face, LV_OBJ_FLAG_CLICKABLE);
    for (int s = 0; s < 2; s++)
    {
        lv_obj_t *cheek = box(gl.face);
        lv_obj_set_size(cheek, 34, 22);
        lv_obj_set_pos(cheek, s ? 120 - 34 : 0, 38);
        lv_obj_set_style_radius(cheek, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(cheek, lv_color_hex(0xee7092), 0);
        lv_obj_set_style_bg_opa(cheek, 110, 0);
        gl.eyes[s] = box(gl.face);
        lv_obj_set_size(gl.eyes[s], 26, 26);
        lv_obj_align(gl.eyes[s], LV_ALIGN_TOP_MID, s ? 30 : -30, 13);
        lv_obj_set_style_radius(gl.eyes[s], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(gl.eyes[s], lv_color_hex(0x102846), 0);
        lv_obj_set_style_bg_opa(gl.eyes[s], 235, 0);
        lv_obj_set_style_clip_corner(gl.eyes[s], true, 0);
        lv_obj_t *shine = box(gl.eyes[s]);
        lv_obj_set_size(shine, 8, 8);
        lv_obj_set_pos(shine, 6, 5);
        lv_obj_set_style_radius(shine, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(shine, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(shine, 242, 0);
    }
    lv_obj_t *smile = lv_arc_create(gl.face);
    lv_obj_remove_style(smile, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(smile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(smile, 40, 30);
    lv_obj_align(smile, LV_ALIGN_TOP_MID, 0, 22);
    lv_arc_set_bg_angles(smile, 30, 150);
    lv_obj_set_style_arc_width(smile, 5, 0);
    lv_obj_set_style_arc_color(smile, lv_color_hex(0x102846), 0);
    lv_obj_set_style_arc_rounded(smile, true, 0);
    lv_obj_set_style_arc_opa(smile, 0, LV_PART_INDICATOR);
    /* the ring: what is under it is tuned in */
    for (int k = 0; k < 2; k++)
    {
        lv_obj_t *ring = box(body);
        lv_obj_set_size(ring, 44 - 2 * k, 44 - 2 * k);
        lv_obj_set_pos(ring, GL_CX - 22 + k, GL_CY - 22 + k);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, k ? 3 : 6, 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(k ? 0xffffff : 0x102846), 0);
        lv_obj_set_style_border_opa(ring, k ? LV_OPA_COVER : 150, 0);
        lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    }
    /* Surprise me, then the card: the country, its station, Play and Next */
    lv_obj_t *chip = box(body);
    lv_obj_set_size(chip, LV_SIZE_CONTENT, 44);
    lv_obj_set_style_pad_hor(chip, 18, 0);
    lv_obj_set_pos(chip, SL_GUTTER, GL_CH + 4);
    lv_obj_set_style_radius(chip, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(GL_CARD), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(0x26384a), LV_STATE_PRESSED);
    press_motion(chip);
    lv_obj_center(text_light(chip, "Surprise me", &ss_semibold_21));
    on_click(chip, gl_surprise_cb, NULL);
    lv_obj_t *card = box(body);
    lv_obj_set_size(card, W - 2 * SL_GUTTER, LV_SIZE_CONTENT);
    lv_obj_set_pos(card, SL_GUTTER, GL_CH + 60);
    lv_obj_set_style_radius(card, SL_R_LG, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(GL_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(card, 16, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);      /* the words grow with the text size, the keys under them */
    lv_obj_set_style_pad_row(card, 4, 0);
    gl.name = text_light(card, "", &ss_semibold_26);
    lv_obj_set_width(gl.name, lv_pct(100));
    label_lines(gl.name, 1);
    set_align(gl.name);
    gl.line = text(card, "", &ss_regular_18, 0xb6c2cf);
    lv_obj_set_style_text_color(gl.line, lv_color_hex(0xb6c2cf), 0);
    lv_obj_set_width(gl.line, lv_pct(100));
    label_lines(gl.line, 2);
    set_align(gl.line);
    lv_obj_t *keys = box(card);
    lv_obj_set_size(keys, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(keys, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(keys, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(keys, 8, 0);
    lv_obj_set_style_pad_top(keys, 6, 0);
    gl.play = mn_pill(keys, LV_SYMBOL_PLAY "  Play", 120, 44, true, gl_play_cb, NULL);
    gl.next = mn_pill(keys, LV_SYMBOL_NEXT, 56, 44, false, gl_next_cb, NULL);
    gl.dirty = true;
    gl.blink_at = lv_tick_get() - 1000;
    gl.timer = lv_timer_create(gl_tick, 33, NULL);
    gl_tick(NULL);
    page_push(p);
    mini_update();
}
static void gl_open_cb(lv_event_t *e) { (void)e; globe_page(); }
static bool gl_on_top(void) { return gl.page && npages && pages[npages - 1] == gl.page; }
