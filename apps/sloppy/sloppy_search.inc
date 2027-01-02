/* GabagoolOS search. GPLv2+. Included by sloppy.c after the history.
 * Results narrow as each letter is added: artists, albums, then a bounded
 * list of songs. */
#include "sloppy_search_state.h"
#include "sloppy_swipe_type.h"

#define SQ_BAR_H 72
#define SQ_KB_H KB_H
#define SQ_SONGS_MAX 300

/* A magnifying glass, drawn: a ring and a stubby handle. The symbol font
 * has no search glyph, and the eye that stood in for it read as "view". */
static lv_obj_t *sq_glass(lv_obj_t *parent, uint32_t color)
{
    static const lv_point_precise_t handle[] = { { 15, 15 }, { 21, 21 } };
    lv_obj_t *g = box(parent);
    lv_obj_set_size(g, 24, 24);
    lv_obj_t *ring = box(g);
    lv_obj_set_size(ring, 18, 18);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 3, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(color), 0);
    lv_obj_t *h = lv_line_create(g);
    lv_line_set_points(h, handle, 2);
    lv_obj_set_style_line_width(h, 4, 0);
    lv_obj_set_style_line_rounded(h, true, 0);
    lv_obj_set_style_line_color(h, lv_color_hex(color), 0);
    return g;
}

static lv_obj_t *sq_page, *sq_body, *sq_ta, *sq_kb, *sq_pad, *sq_pad_box;
static struct kb *sq_kbd;              /* the keyboard (sloppy_kb.inc); sq_kb is its root */
static bool sq_drawing;
static lv_obj_t *sq_ink[24];           /* one line object per drawn stroke */
static lv_point_precise_t *sq_ink_pts[24];
static int sq_ink_n[24];
static char sq_text[SL_Q_MAX];
static bool sq_kb_shown;
static lv_timer_t *sq_timer;           /* debounced search, and letter recognition */
static uint32_t sq_search_at, sq_recognize_at;
static struct sl_pt *sq_pts;           /* the strokes being drawn */
static int sq_npts, sq_stroke;
static struct sl_p_template *sq_templates;
static int sq_ntemplates;

/* Search covers music, or (Settings' search bubble) the settings themselves */
enum { SQ_SCOPE_MUSIC, SQ_SCOPE_SETTINGS };
static int sq_scope;

static bool search_hides_mini(void)
{
    return sq_page && sq_kb_shown && npages && pages[npages - 1] == sq_page;
}

/* results */
/* Ephemeral pre-folded search arena kept while the Search page is open
 * and freed in sq_deleted(). */
struct sq_idx_arena {
    unsigned epoch;
    int n_tracks, n_albums;
    const struct sl_track *tracks_ptr;
    const struct sl_album *albums_ptr;
    const char *first_title, *last_title;
    char *pool;
    size_t pool_n, pool_cap;
    uint32_t *alb_ar, *alb_ti, *tr_ti, *tr_ar;
};
static struct sq_idx_arena sq_idx;
static void sq_idx_free(void)
{
    free(sq_idx.pool);
    free(sq_idx.alb_ar);
    free(sq_idx.alb_ti);
    free(sq_idx.tr_ti);
    free(sq_idx.tr_ar);
    memset(&sq_idx, 0, sizeof sq_idx);
}
static uint32_t sq_idx_add(const char *s, bool *ok)
{
    if (!*ok || !s || !s[0]) return 0;
    char buf[256];
    int len = sl_q_fold(s, buf, sizeof buf);
    if (len <= 0) return 0;
    size_t need = (size_t)len + 1;
    if (sq_idx.pool_n + need > sq_idx.pool_cap)
    {
        size_t nc = sq_idx.pool_cap ? sq_idx.pool_cap * 2 : 16384;
        while (nc < sq_idx.pool_n + need) nc *= 2;
        char *np = realloc(sq_idx.pool, nc);
        if (!np) { *ok = false; return 0; }
        sq_idx.pool = np;
        sq_idx.pool_cap = nc;
    }
    uint32_t off = (uint32_t)sq_idx.pool_n;
    memcpy(sq_idx.pool + off, buf, need);
    sq_idx.pool_n += need;
    return off;
}
static bool sq_idx_ensure(void)
{
    int nt = sl_lib.n_tracks, na = sl_lib.n_albums;
    if (nt <= 0 || na <= 0) return false;
    const char *ft = sl_lib.tracks[0].title, *lt = sl_lib.tracks[nt - 1].title;
    if (sq_idx.pool && sq_idx.epoch == lib_epoch &&
        sq_idx.n_tracks == nt && sq_idx.n_albums == na &&
        sq_idx.tracks_ptr == sl_lib.tracks && sq_idx.albums_ptr == sl_lib.albums &&
        sq_idx.first_title == ft && sq_idx.last_title == lt)
        return true;
    sq_idx_free();
    sq_idx.pool_cap = (size_t)(nt * 20 + na * 32 + 4096);
    sq_idx.pool = malloc(sq_idx.pool_cap);
    sq_idx.alb_ar = malloc((size_t)na * sizeof *sq_idx.alb_ar);
    sq_idx.alb_ti = malloc((size_t)na * sizeof *sq_idx.alb_ti);
    sq_idx.tr_ti = malloc((size_t)nt * sizeof *sq_idx.tr_ti);
    sq_idx.tr_ar = calloc((size_t)nt, sizeof *sq_idx.tr_ar);
    if (!sq_idx.pool || !sq_idx.alb_ar || !sq_idx.alb_ti || !sq_idx.tr_ti || !sq_idx.tr_ar)
    { sq_idx_free(); return false; }
    sq_idx.pool[0] = '\0';
    sq_idx.pool_n = 1;
    bool ok = true;
    for (int a = 0; a < na && ok; a++)
    {
        sq_idx.alb_ar[a] = sq_idx_add(sl_lib.albums[a].artist, &ok);
        sq_idx.alb_ti[a] = sq_idx_add(sl_lib.albums[a].title, &ok);
        if ((a & 511) == 511) yield();
    }
    for (int i = 0; i < nt && ok; i++)
    {
        const struct sl_track *tr = &sl_lib.tracks[i];
        sq_idx.tr_ti[i] = sq_idx_add(tr->title, &ok);
        if (tr->artist && tr->artist[0])
        {
            char own[256];
            int len = sl_q_fold(tr->artist, own, sizeof own);
            const char *aar = sq_idx.pool + sq_idx.alb_ar[tr->album];
            if (len > 0 && strcmp(own, aar) != 0)
            {
                size_t need = (size_t)len + 1;
                if (sq_idx.pool_n + need > sq_idx.pool_cap)
                {
                    size_t nc = sq_idx.pool_cap * 2;
                    while (nc < sq_idx.pool_n + need) nc *= 2;
                    char *np = realloc(sq_idx.pool, nc);
                    if (!np) { ok = false; break; }
                    sq_idx.pool = np;
                    sq_idx.pool_cap = nc;
                }
                sq_idx.tr_ar[i] = (uint32_t)sq_idx.pool_n;
                memcpy(sq_idx.pool + sq_idx.pool_n, own, need);
                sq_idx.pool_n += need;
            }
        }
        if ((i & 511) == 511) yield();
    }
    if (!ok) { sq_idx_free(); return false; }
    sq_idx.epoch = lib_epoch;
    sq_idx.n_tracks = nt;
    sq_idx.n_albums = na;
    sq_idx.tracks_ptr = sl_lib.tracks;
    sq_idx.albums_ptr = sl_lib.albums;
    sq_idx.first_title = ft;
    sq_idx.last_title = lt;
    return true;
}

static int *sq_scores;
static int sq_cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    if (sq_scores[x] != sq_scores[y]) return sq_scores[y] - sq_scores[x];
    return strcasecmp(sl_lib.tracks[x].title, sl_lib.tracks[y].title);
}

static void sq_artist_cb(lv_event_t *e) { artist_page((int)(intptr_t)lv_event_get_user_data(e)); }
static void sq_album_cb(lv_event_t *e) { album_page((int)(intptr_t)lv_event_get_user_data(e)); }

static lv_obj_t *sq_result_row_in(lv_obj_t *parent, const char *t1, const char *t2, int album, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *r = box(parent);
    lv_obj_add_style(r, &st_row, 0);
    lv_obj_add_style(r, &st_row_pr, LV_STATE_PRESSED);
    lv_obj_set_size(r, lv_pct(100), 78);
    lv_obj_t *c;
    if (album >= 0) c = cover(r, album, 58, false);
    else
    {
        /* a playlist: its tile, rounded as a cover is */
        c = lit_square(r, SW_PLAYLIST_COLOR, 58);
        lv_obj_set_style_radius(c, sl_zune() ? 0 : SL_R_SM, 0);
        lv_obj_center(text(c, LV_SYMBOL_LIST, &sl_sym_28, 0xfefefe));
    }
    sl_align(c, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_t *a = text(r, t1, &ss_semibold_23, 0xffffff);
    sl_place(a, 80, 10);
    lv_obj_set_size(a, W - 28 - 120, 29);
    lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
    lv_obj_t *b = text(r, t2, &ss_regular_18, C_SUB);
    sl_place(b, 80, 42);
    lv_obj_set_size(b, W - 28 - 120, 24);
    lv_label_set_long_mode(b, LV_LABEL_LONG_DOT);
    lv_obj_t *ch = text(r, sl_chevron(), &sl_sym_22, 0xffffff);
    sl_align(ch, LV_ALIGN_RIGHT_MID, -10, 0);
    on_click(r, cb, (void *)ud);
    return r;
}
static lv_obj_t *sq_result_row(const char *t1, const char *t2, int album, lv_event_cb_t cb, intptr_t ud)
{
    return sq_result_row_in(sq_body, t1, t2, album, cb, ud);
}

/* "See all": every artist or album the last search found, past the four
 * it shows (an artist is its first index in albums_by_artist) */
#define SQ_ALL_MAX 120               /* a grid of covers, not a virtual one: kept small for the R1 */
static int *sq_all_artists, *sq_all_albums, sq_n_all_artists, sq_n_all_albums;
static void sq_artist_line(int k, char *b, size_t n)
{
    int albums_n = 0;
    const char *name = sl_lib.albums[sl_lib.albums_by_artist[k]].artist;
    while (k + albums_n < sl_lib.n_albums && !strcasecmp(sl_lib.albums[sl_lib.albums_by_artist[k + albums_n]].artist, name))
        albums_n++;
    char a[40];
    snprintf(b, n, "%s \xc2\xb7 %s", sl_tr("Artist"), sl_count(a, sizeof a, albums_n, "%s album", "%s albums"));
}
static void sq_see_all_cb(lv_event_t *e)
{
    bool artists = (intptr_t)lv_event_get_user_data(e) == 0;
    int n = artists ? sq_n_all_artists : sq_n_all_albums;
    lv_obj_t *p, *body = page_new(artists ? "Artists" : "Albums", &p);
    char b[96];
    snprintf(b, sizeof b, "\xe2\x80\x9c%s\xe2\x80\x9d \xc2\xb7 %d", sq_text, n);
    section(body, b);
    if (artists)
        for (int i = 0; i < n; i++)
        {
            int k = sq_all_artists[i];
            sq_artist_line(k, b, sizeof b);
            sq_result_row_in(body, sl_lib.albums[sl_lib.albums_by_artist[k]].artist, b, sl_lib.albums_by_artist[k], sq_artist_cb, k);
        }
    else album_grid(body, sq_all_albums, n);
    page_push(p);
}
static void sq_see_all_row(int n, bool artists)
{
    char b[96];
    snprintf(b, sizeof b, "%s %d %s", sl_tr("See all"), n, artists ? sl_tr_count(n, "artist", "artists") : sl_tr_count(n, "album", "albums"));
    lv_obj_t *r = box(sq_body);
    lv_obj_set_size(r, lv_pct(100), 52);
    lv_obj_t *l = text(r, b, &ss_semibold_21, C_ACCENT);
    sl_align(l, LV_ALIGN_LEFT_MID, 10, 0);
    sl_align(text(r, sl_chevron(), &sl_sym_22, C_ACCENT), LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_set_style_bg_color(r, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_10, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, SL_R_MD, 0);
    on_click(r, sq_see_all_cb, (void *)(intptr_t)(artists ? 0 : 1));
}

/* settings index */
/* Every choice by the name it has on its page (the words hold the older names), where it is ('/' between
 * pages), and what opens it. page: the name is the page's own, nothing on it to point at. */
struct sq_setting { const char *name, *where, *words; intptr_t code; bool page; };
static const struct sq_setting sq_settings[] = {
    { "Bluetooth", "Settings", "headphones pair speaker audio output codec", ACT_BLUETOOTH, true },
    { "Wi-Fi", "Settings", "internet network airplay dlna transfer clock", 0x20012, true },
    { "What the cable does", "USB and car", "usb dac transfer files charge only charging phone computer adb debugging time and power", 0x20034, false },
    { "Car mode", "USB and car", "car vehicle drive driving usb power auto play resume turn off big buttons time and power", 0x20034, false },
    { "Accounts", "Settings", "accounts login sign in services", 0x20033, true },
    { "Scrobbling", "Accounts", "listenbrainz last.fm lastfm scrobble scrobbler log token listens", 0x2001b, true },
    { "Bring back lost plays", "Accounts/Scrobbling", "listening history missing lost plays restore recover import scrobbler log last.fm listenbrainz", 0x20030, true },
    { "Send to Last.fm", "Accounts/Scrobbling", "last.fm lastfm scrobble sign in account qr", 0x2001b, false },
    { "Music servers", "Accounts", "subsonic opensubsonic navidrome jellyfin emby airsonic gonic server stream offline download audiobookshelf abs audiobook sync", 0x2002a, true },
    { "Receive with LocalSend", "Wi-Fi", "localsend airdrop send phone receive transfer qr code upload", 0x20026, true },
    { "Transfer music", "Wi-Fi", "upload browser computer drag drop folder qr code", 0x20026, true },
    { "Equalizer", "Sound", "eq bands presets bass treble peq parametric preamp autoeq apo hiby json playback", 0x20001, true },
    { "Tone", "Sound", "bass treble balance", 0x20037, true },
    { "Bass", "Sound/Tone", "low end tone", 0x20037, false },
    { "Treble", "Sound/Tone", "high end tone", 0x20037, false },
    { "Balance", "Sound/Tone", "left right tone", 0x20037, false },
    { "Tone tuning", "Sound/Tone", "mseb warm warmer bright brighter temperature deep bass texture thickness vocals sibilance air hiby", 0x2001f, true },
    { "ReplayGain", "Sound", "loudness normalize preamp clipping", 0x20038, true },
    { "Preamp", "Sound/ReplayGain", "replaygain preamp loudness", 0x20038, false },
    { "Prevent clipping", "Sound/ReplayGain", "replaygain distortion", 0x20038, false },
    { "Stereo width", "Sound/Stereo and crossfeed", "soundfield wide narrow", 0x20039, false },
    { "Mono", "Sound/Stereo and crossfeed", "mono one channel single ear left right stereo soundfield", 0x20039, false },
    { "Swap left and right", "Sound/Stereo and crossfeed", "channels swap sides soundfield", 0x20039, false },
    { "Crossfeed", "Sound/Stereo and crossfeed", "soundfield headphones impulse response speakers", 0x20039, false },
    { "Volume and outputs", "Sound", "volume maximum limit loudness usb dac computer usb-c", 0x2003a, true },
    { "Volume button step", "Sound/Volume and outputs", "keys increment step db", 0x2003a, false },
    { "Fixed power-on volume", "Sound/Volume and outputs", "boot start fixed power-on volume", 0x2003a, false },
    { "Headphone jack", "Sound/Volume and outputs", "gain low high output", 0x2003a, false },
    { "Line out", "Sound/Volume and outputs", "line out lineout amplifier amp speakers fixed volume", 0x2003a, false },
    { "Maximum digital volume", "Sound/Volume and outputs", "gain output digital maximum", 0x2003a, false },
    { "Sound through USB-C", "Sound/Volume and outputs", "usb-c earphones headphones dongle adapter dac out", 0x2003a, false },
    { "DAC", "Sound", "dac filter hi-res sharp slow nos non-oversampling oversampling", 0x2003b, true },
    { "Dither to 16-bit", "Sound/DAC", "dither hi-res bits", 0x2003b, false },
    { "DSD gain compensation (+6 dB)", "Sound/DAC", "dsd gain louder", 0x2003b, false },
    { "Untouched", "Sound", "untouched bit perfect bitperfect bypass pure direct", 0x2000d, false },
    { "Signal path", "Sound", "signal path chain what happens sample rate", 0x2003c, true },
    { "Interface sounds", "Sound", "sound effects taps clicks game notification", 0x2000a, true },
    { "Crossfade", "Playback", "fade gap gapless skip overlap", 0x20002, false },
    { "Also when I skip a song", "Playback", "crossfade skip next", 0x20002, false },
    { "Play through albums", "Playback", "next album what plays next", 0x20002, false },
    { "Play through folders", "Playback", "next folder what plays next", 0x20002, false },
    { "Open Now Playing when a song starts", "Playback", "now playing opens by itself", 0x20002, false },
    { "Playback speed", "Playback", "faster slower pitch audiobook sound", 0x20002, false },
    { "Rewind after a pause", "Playback", "audiobook podcast back resume", 0x20002, false },
    { "Sleep timer", "Playback", "sleep timer stop music minutes end of song", 0x2003d, true },
    { "Library", "Settings", "songs albums artists music library options", 0x2001e, true },
    { "Update library", "Library", "update database scan rescan new music", 0x2001e, false },
    { "Look for changes at start-up", "Library", "scan auto update new songs", 0x2001e, false },
    { "Folders to scan", "Library", "leave out folders exclude skip", 0x20024, true },
    { "Lyrics and covers", "Library", "lyrics lrclib lrc words covers cover art album art musicbrainz download fetch", 0x20025, true },
    { "Split artists", "Library", "featuring feat guests several artists library options", 0x2001e, false },
    { "Split on", "Library", "separator semicolon feat artists", 0x20022, true },
    { "Keep together", "Library", "band names whole one artist", 0x20023, true },
    { "Split genres", "Library", "genre separator", 0x2001e, false },
    { "Join compilations", "Library", "various artists album folder library options", 0x2001e, false },
    { "Ignore The, A and An", "Library", "sort articles the beatles order", 0x2001e, false },
    { "Allow deleting files", "Library", "delete remove files", 0x2001e, false },
    { "Themes", "Customization", "theme look looks style save switch zule preset", 0x2002f, true },
    { "Happy Holiday mode", "Customization", "snow santa winter christmas holiday flakes snowing xmas december", 0x20003, false },
    { "Colors and corners", "Customization", "colours theme dark light true black oled navy blue charcoal gray grey colour color", 0x20004, true },
    { "Accent color", "Customization/Colors and corners", "colour wheel tint", 0x20005, true },
    { "Cards and buttons", "Customization/Colors and corners", "corners corner shape square soft round rounder sharp cards", 0x20004, false },
    { "Round home tiles", "Customization/Colors and corners", "rounded corners tiles home layout square", 0x20004, false },
    { "Round screen corners", "Customization/Colors and corners", "rounded corners screen corners round square edges phone", 0x20004, false },
    { "Text", "Customization", "text size font large bigger smaller", 0x20014, true },
    { "Status bar", "Customization", "clock battery volume time top", 0x20035, true },
    { "Clock position", "Customization/Status bar", "clock left centre center middle right time place", 0x20035, false },
    { "Battery percentage", "Customization/Status bar", "battery percent number", 0x20035, false },
    { "Over Now Playing too", "Customization/Status bar", "show the status bar now playing clock", 0x20035, false },
    { "Home", "Customization", "home layout cards tiles list screen", 0x20009, true },
    { "Arrange the home", "Customization/Home", "order hide show tiles apps move", 0x20009, false },
    { "Keep apps in one folder", "Customization/Home", "apps games folder playroom", 0x20009, false },
    { "Home wallpaper", "Customization", "background picture photo screenshot your own custom", 0x20043, true },
    { "Now Playing", "Customization", "now playing style layout glass classic black panel centred centered blur waveform", 0x20016, true },
    { "Cover button", "Customization/Now Playing", "tape cassette turntable vinyl departures board hidden", 0x20016, false },
    { "Show the album", "Customization/Now Playing", "album line title artist record song lines three", 0x20016, false },
    { "Colors from the cover", "Customization/Now Playing", "colours cover seek bar heart color", 0x20016, false },
    { "Lock screen", "Customization", "lock screen off disable swipe unlock no lock wake straight player cover art", 0x2000b, false },
    { "Lock wallpaper", "Customization", "background lock screen picture photo screenshot your own custom", 0x20044, true },
    { "Control Center", "Customization", "notification center shortcuts control centre quick panel pull down", 0x2000f, true },
    { "Compact", "Customization/Control Center", "control center panel layout cover big small slim player style", 0x2000f, false },
    { "Open from anywhere on Home", "Customization/Control Center", "slide swipe pull down gesture home screen top control centre center panel", 0x2000f, false },
    { "Notification history", "Customization/Control Center", "notifications toasts banners history alerts messages", 0x2000f, false },
    { "Music pages", "Customization", "music albums artists look", 0x20036, true },
    { "Album page", "Customization/Music pages", "album layout big cover color library options", 0x20036, false },
    { "Quality badges", "Customization/Music pages", "hi-res lossless lossy cd dsd flac badge covers library options", 0x20036, false },
    { "Show artist", "Customization/Music pages", "album grid artist name covers library options", 0x20036, false },
    { "Loved songs", "Customization/Music pages", "heart star favourite favorite love", 0x20036, false },
    { "Arrange Music", "Customization/Music pages", "order hide show music menu", 0x20036, false },
    { "Cover Flow", "Customization", "vertical horizontal upright sideways albums other way left right", 0x2001a, true },
    { "Lyrics color", "Customization/Lyrics", "colour sung line", 0x20011, true },
    { "Lyrics size", "Customization/Lyrics", "lyrics text bigger smaller font large", 0x20011, false },
    { "Settings layout", "Customization/Settings", "list tiles grid boxes squares rows", 0x2001d, true },
    { "Big icons", "Customization/Settings", "large larger bigger size icons rows tiles settings", 0x2001d, false },
    { "Choices", "Customization/Settings", "options buttons blocks bar list tick one line pills segments picker", 0x2001d, false },
    { "Settings icon", "Customization/Settings", "cog skull gear", 0x2001d, false },
    { "Start picture", "Customization", "boot logo bootlogo splash start up startup picture photo image own custom", 0x2002d, true },
    { "Turn-off screen", "Customization", "turn off power off shutdown shut down goodbye see you soon picture gif none restart logo", 0x20032, true },
    { "Power menu", "Customization/Turn-off screen", "power off sheet full screen restart sleep timer hold button shutdown", 0x20032, false },
    { "Screensaver", "Customization", "screen saver idle floating cover square album clock burn in always on display", 0x20028, true },
    { "USB mode screen", "Customization", "usb computer dog gabagool classic plug picture", 0x2002c, true },
    { "Brightness", "Screen", "dim darker night dark screen backlight light display", 0x2000c, false },
    { "Turn off after", "Screen", "screen sleep timeout display off lock", 0x2000c, false },
    { "Lock now", "Screen", "lock screen off now", 0x2000c, false },
    { "Double tap to wake", "Screen", "touch tap twice wake screen off dark keys", 0x2000c, false },
    { "Upside down", "Screen", "rotate rotation turn 180 flip upside down orientation left handed keys other side", 0x2000c, false },
    { "Screen lock", "Screen", "screen lock security pin passcode pattern code unlock", 0x20061, true },
    { "Passcode", "Screen/Screen lock", "pin code password digits unlock security", 0x20061, false },
    { "Pattern", "Screen/Screen lock", "pattern gesture dots grid draw unlock security", 0x20061, false },
    { "Play key", "Buttons and gestures", "buttons play key press twice hold", 0x2000e, false },
    { "Next key", "Buttons and gestures", "buttons next key hold previous twice book", 0x2000e, false },
    { "Headset and Bluetooth controls", "Buttons and gestures", "headset controls remote bluetooth wired", 0x2000e, false },
    { "Keys work with the screen off", "Buttons and gestures", "locked lock screen dark next previous skip track volume buttons keys without waking", 0x2000e, false },
    { "Swipe left for Now Playing", "Buttons and gestures", "gesture swipe right left edge open slide sideways", 0x2000e, false },
    { "Pull down to refresh", "Buttons and gestures", "pull refresh gesture home", 0x2000e, false },
    { "Low Battery Mode", "Battery and power", "battery saver low power", 0x20010, false },
    { "Charge to", "Battery and power", "charge care limit 80 95 full battery", 0x20010, false },
    { "Gentle charging", "Battery and power", "slow charge current battery", 0x20010, false },
    { "Charging light", "Battery and power", "led light charging", 0x20010, false },
    { "LED indicator", "Battery and power", "led light", 0x20010, false },
    { "Auto power off", "Battery and power", "shutdown idle sleep timer turn off", 0x20010, false },
    { "Sleep when the screen is off", "Battery and power", "deep sleep standby suspend", 0x20010, false },
    { "Battery history", "Battery and power", "battery log graph drain hours left voltage history usage", 0x20010, false },
    { "Language", "Language and time", "english spanish french german hebrew arabic chinese", 0x20013, true },
    { "Keyboards", "Language and time", "keyboard layout globe second language qwertz azerty pinyin hebrew arabic russian", 0x20020, true },
    { "Swipe typing", "Language and time/Keyboards", "glide keyboard gesture type", 0x20020, false },
    { "Predictive (T9)", "Language and time/Keyboards", "t9 phone keypad numbers multi tap multitap predictive old nokia twelve keys", 0x20020, false },
    { "Time zone", "Language and time/Time and date", "timezone city clock", 0x2003f, false },
    { "Set the time", "Language and time/Time and date", "clock date hour by hand", 0x2003f, false },
    { "24-hour clock", "Language and time/Time and date", "time 24-hour 12-hour automatic", 0x2003f, false },
    { "Software update", "System", "update upgrade firmware version new install gbupdate previous rollback undo ota", 0x2002b, true },
    { "Add-ons", "System", "addon addons store download themes wallpapers packs sources plugin", 0x20031, true },
    { "Bug reports", "System", "bug report send crash problem issue log", 0x20041, true },
    { "Send crash reports", "System/Bug reports", "crash freeze automatic report", 0x20041, false },
    { "Record lag", "System/Bug reports", "slow lag stutter log", 0x20041, false },
    { "Reset all settings", "System/Reset", "defaults factory restore", 0x20019, true },
    { "Erase GabagoolOS data", "System/Reset", "factory reset erase wipe clear history taste cache start fresh new", 0x20027, true },
    { "Open Classic Rockbox", "System/Advanced", "rockbox classic menus", ACT_CLASSIC, true },
    { "Start menu", "System/Advanced", "dual boot screen boot menu hiby tools", 0x20015, true },
    { "About", "System", "about version credits licence license source code small gaps sloppyjoo tyelam tape rockbox lvgl gpl", 0x2002e, true },
    { "Spotify playlists", "Playlists", "spotify import match top artists", 0x20018, true },
    { "Tailscale", "Connections", "tailscale vpn remote wd korraos mesh tailnet tunnel qr", 0x20060, true },
#if defined(FIIO_M6_LINUX)
    { "Charge to", "Battery and power", "battery care charge limit stop 80 85 90 full hysteresis", 0x20010, false },
    { "Gentle charging", "Battery and power", "battery care slow 250 ma siop heat wear", 0x20010, false },
#endif
};
/* names a page had up to 1.6, found by them in every language, and what has it now */
static const struct { const char *was, *name; } sq_was[] = {
    { "Volume", "Volume and outputs" }, { "Power-on volume", "Fixed power-on volume" }, { "Gain", "Headphone jack" },
    { "DAC filter", "DAC" }, { "Sound effects", "Interface sounds" }, { "Colours", "Colors and corners" },
    { "Corners", "Cards and buttons" }, { "Rounded corners", "Round screen corners" }, { "Home layout", "Home" },
    { "Lock screen player", "Lock screen" }, { "Now Playing style", "Now Playing" }, { "Text size", "Text" },
    { "Phone keypad (T9)", "Predictive (T9)" }, { "Screen sleep", "Turn off after" }, { "Buttons", "Play key" },
    { "Headset controls", "Headset and Bluetooth controls" }, { "Notification Center", "Control Center" },
    { "Notifications", "Notification history" }, { "Clock", "24-hour clock" }, { "Battery", "Battery percentage" },
    { "USB", "What the cable does" }, { "Update database", "Update library" }, { "Dual boot screen", "Start menu" },
};
static bool sq_setting_hit(const struct sq_setting *st, char *words[], int nw)
{
    char name[128], both[192], rest[192], was[96] = "";
    sl_q_fold(sl_tr(st->name), name, sizeof name);
    snprintf(both, sizeof both, "%s %s", st->words, st->name);
    sl_q_fold(both, rest, sizeof rest);
    for (unsigned k = 0; k < ARRAYLEN(sq_was); k++)
        if (!strcmp(sq_was[k].name, st->name)) sl_q_fold(sl_tr(sq_was[k].was), was, sizeof was);
    return sl_q_score(words, nw, name, rest, was) > 0;
}
/* The label with these words on a page, as the page has them: Zule and a card's title write in capitals */
static lv_obj_t *sq_find_label(lv_obj_t *o, const char *s, const char *caps)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(o, &lv_label_class))
    {
        const char *t = lv_label_get_text(o);
        char kept[160];                  /* a row's name keeps its last word on the line (set_bind_tail) */
        if (!strcasecmp(t, s) || !strcmp(t, caps) || !strcmp(t, set_bind_tail(s, kept, sizeof kept))) return o;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    {
        lv_obj_t *l = sq_find_label(lv_obj_get_child(o, i), s, caps);
        if (l) return l;
    }
    return NULL;
}
static void sq_lit_step(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0); }
static void sq_lit_done(lv_anim_t *a)
{
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_BG_OPA, 0);
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_BG_COLOR, 0);
}
/* a result opens its page at the choice itself, its row lit for a moment */
static bool sq_point_at(const char *name)
{
    char caps[160];
    lv_obj_t *body = lv_obj_get_child(pages[npages - 1], 1);
    const char *s = sl_tr(name);
    lv_obj_t *r = sq_find_label(body, s, set_caps(s, caps, sizeof caps));
    if (!r) return false;
    lv_obj_update_layout(body);
    while (lv_obj_get_parent(r) != body && lv_obj_get_width(r) < SET_INNER) r = lv_obj_get_parent(r);
    lv_obj_scroll_to_view_recursive(r, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_ACCENT), 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, r);
    lv_anim_set_exec_cb(&a, sq_lit_step);
    lv_anim_set_values(&a, LV_OPA_50, LV_OPA_TRANSP);
    lv_anim_set_delay(&a, 500);
    lv_anim_set_early_apply(&a, true);
    lv_anim_set_duration(&a, 900);
    lv_anim_set_completed_cb(&a, sq_lit_done);
    lv_anim_start(&a);
    return true;
}
static void sq_setting_cb(lv_event_t *e)
{
    const struct sq_setting *st = &sq_settings[(intptr_t)lv_event_get_user_data(e)];
    int n = npages;
    card_row_open(st->code);
    if (!st->page && npages > n) sq_point_at(st->name);
}
/* a result wears the icon of the row it is under */
static const struct set_entry *sq_setting_entry(const struct sq_setting *st)
{
    for (unsigned k = 0; k < ARRAYLEN(set_entries); k++)
        if (set_entries[k].act == st->code) return &set_entries[k];
    for (unsigned k = 0; k < ARRAYLEN(set_custom_entries); k++)
        if (set_custom_entries[k].act == st->code) return &set_custom_entries[k];
    for (unsigned k = 0; k < ARRAYLEN(set_entries); k++)
        if (!strncmp(set_entries[k].name, st->where, strcspn(st->where, "/")) && !set_entries[k].name[strcspn(st->where, "/")]) return &set_entries[k];
    return &set_entries[ARRAYLEN(set_entries) - 1];   /* System's cog */
}
/* "Sound/Tone" as it is read: Sound > Tone, each page by its own name */
static const char *sq_setting_where(const char *where, char *b, size_t n)
{
    char part[48];
    b[0] = '\0';
    for (const char *s = where; *s; )
    {
        size_t l = strcspn(s, "/");
        snprintf(part, sizeof part, "%.*s", (int)l, s);
        if (b[0]) strlcat(b, " > ", n);
        strlcat(b, sl_tr(part), n);
        s += l + (s[l] == '/');
    }
    return b;
}
/* A screenful at once and the rest over the next ticks: all of them in one go held the screen long enough
 * for a quick tap on the next letter to come and go unseen */
#define SQ_SET_FIRST 12
#define SQ_SET_MORE 5
static int sq_set_next;                /* where the list goes on, 0: it is whole */
static void sq_run_settings(char *words[], int nw)
{
    int shown = 0, from = sq_set_next;
    lv_obj_t *g = from ? lv_obj_get_child(sq_body, 0) : NULL;
    char both[160];
    sq_set_next = 0;
    for (int i = from; i < (int)ARRAYLEN(sq_settings); i++)
    {
        const struct sq_setting *st = &sq_settings[i];
        if (nw && !sq_setting_hit(st, words, nw)) continue;
        if (shown == (from ? SQ_SET_MORE : SQ_SET_FIRST)) { sq_set_next = i; break; }
        if (!g) g = set_group(sq_body, NULL);
        const struct set_entry *se = sq_setting_entry(st);
        set_action_sub(g, se->sym, se->tint, st->name, sq_setting_where(st->where, both, sizeof both), sq_setting_cb, (void *)(intptr_t)i);
        shown++;
    }
    if (!shown && !from)
    {
        char b[64];
        snprintf(b, sizeof b, "Nothing matches \"%s\"", sq_text);
        opt_note(sq_body, b);
    }
}

/* playlists by name: the folder read once a search page, kept while it is open */
static char **sq_pls;
static int sq_pls_n = -1;
static void sq_pls_free(void)
{
    for (int i = 0; i < sq_pls_n; i++) free(sq_pls[i]);
    free(sq_pls);
    sq_pls = NULL;
    sq_pls_n = -1;
}
static void sq_playlist_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char full[MAX_PATH];
    if (i >= 0 && i < sq_pls_n && pls_full(full, sizeof full, sq_pls[i])) pls_page(full);
}
#define SQ_PLS_SHOWN 6
static void sq_run_playlists(char *words[], int nw)
{
    if (sq_pls_n < 0) sq_pls_n = pls_list_names(&sq_pls);
    int hit[SQ_PLS_SHOWN], n = 0, all = 0;
    char f[256], nm[MAX_PATH];
    for (int i = 0; i < sq_pls_n; i++)
    {
        strlcpy(nm, pls_base(sq_pls[i]), sizeof nm);
        char *dot = strrchr(nm, '.');
        if (dot && dot != nm) *dot = '\0';
        sl_q_fold(nm, f, sizeof f);
        if (!sl_q_score(words, nw, f, "", "")) continue;
        if (n < SQ_PLS_SHOWN) hit[n++] = i;
        all++;
    }
    if (!n) return;
    char b[64], num[16];
    if (all > n) snprintf(b, sizeof b, sl_tr("PLAYLISTS · %d OF %s"), n, sl_fmt_count(num, sizeof num, all));
    else snprintf(b, sizeof b, sl_tr("PLAYLISTS · %d"), n);
    section(sq_body, b);
    for (int k = 0; k < n; k++)
    {
        strlcpy(nm, pls_base(sq_pls[hit[k]]), sizeof nm);
        char *dot = strrchr(nm, '.');
        if (dot && dot != nm) *dot = '\0';
        lv_obj_t *r = sq_result_row("", "Playlist", -1, sq_playlist_cb, hit[k]);
        lv_label_set_text(lv_obj_get_child(r, 1), nm);   /* its name: never translated */
    }
}
static void sq_run(void)
{
    uint32_t started = sl_ms();
    if (!sq_set_next) lv_obj_clean(sq_body);
    char q[SL_Q_MAX], *words[6];
    sl_q_fold(sq_text, q, sizeof q);
    int nw = sl_q_words(q, words);
    if (sq_scope == SQ_SCOPE_SETTINGS) { sq_run_settings(words, nw); return; }
    if (!nw) return;
    int n = sl_lib.n_tracks;
    int *scores = calloc(n ? n : 1, sizeof *scores);
    int *songs = malloc((n ? n : 1) * sizeof *songs);
    int *album_hit = calloc(sl_lib.n_albums ? sl_lib.n_albums : 1, sizeof *album_hit);
    if (!scores || !songs || !album_hit)
    { free(scores); free(songs); free(album_hit); toast_warn("Not enough memory to search"); return; }

    bool have_idx = sq_idx_ensure();
    char t[256], ar[256], al[256];
    int count = 0, folded_album = -1;
    if (have_idx)
    {
        const char *pool = sq_idx.pool;
        int na = sl_lib.n_albums;
        uint8_t *alb_w = malloc((size_t)(na ? na : 1) * 6);
        if (alb_w)
        {
            for (int a = 0; a < na; a++)
            {
                const char *af = pool + sq_idx.alb_ar[a];
                const char *bf = pool + sq_idx.alb_ti[a];
                for (int w = 0; w < nw; w++)
                {
                    int asc = sl_q_word_score(af, words[w]);
                    int bsc = asc ? 0 : sl_q_word_score(bf, words[w]);
                    alb_w[a * 6 + w] = (uint8_t)(asc ? 5 + asc : bsc ? 2 + bsc : 0);
                }
            }
        }
        for (int i = 0; i < n; i++)
        {
            int a = sl_lib.tracks[i].album;
            const char *tf = pool + sq_idx.tr_ti[i];
            int s = 0;
            if (alb_w)
            {
                const uint8_t *aw = &alb_w[a * 6];
                for (int w = 0; w < nw; w++)
                {
                    int tsc = sl_q_word_score(tf, words[w]);
                    int best = tsc ? 10 + tsc : aw[w];
                    if (!best) { s = 0; break; }
                    s += best;
                }
            }
            else
                s = sl_q_score(words, nw, tf, pool + sq_idx.alb_ar[a], pool + sq_idx.alb_ti[a]);
            if (sq_idx.tr_ar[i])
            {
                int own_s = sl_q_score(words, nw, tf, pool + sq_idx.tr_ar[i], pool + sq_idx.alb_ti[a]);
                if (own_s > s) s = own_s;
            }
            if (s) { scores[i] = s; songs[count++] = i; }
        }
        free(alb_w);
    }
    else
    {
        /* Fallback when arena could not be allocated: fold on the fly */
        for (int i = 0; i < n; i++)
        {
            const struct sl_track *tr = &sl_lib.tracks[i];
            sl_q_fold(tr->title, t, sizeof t);
            if (tr->album != folded_album)
            {
                folded_album = tr->album;
                sl_q_fold(sl_lib.albums[tr->album].artist, ar, sizeof ar);
                sl_q_fold(sl_lib.albums[tr->album].title, al, sizeof al);
            }
            int s;
            if (tr->artist)                     /* its own artist finds it too: a guest, a compilation */
            {
                char own[256];
                sl_q_fold(tr->artist, own, sizeof own);
                s = sl_q_score(words, nw, t, own, al);
                int as_album = sl_q_score(words, nw, t, ar, al);
                if (as_album > s) s = as_album;
            }
            else s = sl_q_score(words, nw, t, ar, al);
            if (s) { scores[i] = s; songs[count++] = i; }
            if ((i & 511) == 511) yield();
        }
    }
    /* artists and albums whose own names match (ar and al are reused) */
    /* four of each are shown; up to SQ_ALL_MAX kept for "See all" */
    free(sq_all_artists);
    free(sq_all_albums);
    sq_all_artists = malloc(SQ_ALL_MAX * sizeof *sq_all_artists);
    sq_all_albums = malloc(SQ_ALL_MAX * sizeof *sq_all_albums);
    sq_n_all_artists = sq_n_all_albums = 0;
    int artist_k[4], n_artists = 0, albums[4], n_albums = 0, all_artists = 0, all_albums = 0;
    for (int k = 0; k < sl_lib.n_albums; k++)
    {
        int ai = sl_lib.albums_by_artist[k];
        const struct sl_album *a = &sl_lib.albums[ai];
        if (k && !strcasecmp(a->artist, sl_lib.albums[sl_lib.albums_by_artist[k - 1]].artist)) continue;
        const char *af = have_idx ? (sq_idx.pool + sq_idx.alb_ar[ai]) : (sl_q_fold(a->artist, ar, sizeof ar), ar);
        if (!sl_q_score(words, nw, af, "", "")) continue;
        if (n_artists < 4) artist_k[n_artists++] = k;
        if (sq_all_artists && sq_n_all_artists < SQ_ALL_MAX) sq_all_artists[sq_n_all_artists++] = k;
        all_artists++;
    }
    for (int k = 0; k < sl_lib.n_albums; k++)
    {
        int a = sl_lib.albums_by_title[k];
        const char *bf = have_idx ? (sq_idx.pool + sq_idx.alb_ti[a]) : (sl_q_fold(sl_lib.albums[a].title, al, sizeof al), al);
        if (!sl_q_score(words, nw, bf, "", "") || album_hit[a]) continue;
        album_hit[a] = 1;
        if (n_albums < 4) albums[n_albums++] = a;
        if (sq_all_albums && sq_n_all_albums < SQ_ALL_MAX) sq_all_albums[sq_n_all_albums++] = a;
        all_albums++;
    }
    free(album_hit);
    int total_songs = count, sorted_n = count;
    if (count > SQ_SONGS_MAX)
    {
        int bucket[128] = {0};
        for (int k = 0; k < count; k++)
        {
            int sc = scores[songs[k]];
            if (sc > 127) sc = 127;
            if (sc > 0) bucket[sc]++;
        }
        int acc = 0, cutoff = 1;
        for (int sc = 127; sc >= 1; sc--)
        {
            acc += bucket[sc];
            if (acc >= SQ_SONGS_MAX) { cutoff = sc; break; }
        }
        sorted_n = 0;
        for (int k = 0; k < count; k++)
            if (scores[songs[k]] >= cutoff) songs[sorted_n++] = songs[k];
    }
    sq_scores = scores;
    if (sorted_n > 1) qsort(songs, sorted_n, sizeof *songs, sq_cmp);
    free(scores);

    char b[96];
    if (n_artists)
    {
        section(sq_body, "ARTISTS");
        for (int i = 0; i < n_artists; i++)
        {
            int k = artist_k[i];
            sq_artist_line(k, b, sizeof b);
            sq_result_row(sl_lib.albums[sl_lib.albums_by_artist[k]].artist, b, sl_lib.albums_by_artist[k], sq_artist_cb, k);
        }
        if (all_artists > n_artists && sq_n_all_artists) sq_see_all_row(all_artists, true);
    }
    if (n_albums)
    {
        section(sq_body, "ALBUMS");
        for (int i = 0; i < n_albums; i++)
            sq_result_row(sl_lib.albums[albums[i]].title, sl_lib.albums[albums[i]].artist, albums[i],
                          sq_album_cb, albums[i]);
        if (all_albums > n_albums && sq_n_all_albums) sq_see_all_row(all_albums, false);
    }
    int pls_before = (int)lv_obj_get_child_count(sq_body);
    sq_run_playlists(words, nw);
    bool any_pls = (int)lv_obj_get_child_count(sq_body) > pls_before;
    if (total_songs)
    {
        int shown = total_songs < SQ_SONGS_MAX ? total_songs : SQ_SONGS_MAX;
        if (total_songs > shown) snprintf(b, sizeof b, sl_tr("SONGS · BEST %d OF %d"), shown, total_songs);
        else snprintf(b, sizeof b, sl_tr("SONGS · %d"), total_songs);
        section(sq_body, b);
        int *list = realloc(songs, shown * sizeof *songs);
        if (!list) list = songs;
        songs = NULL;
        struct song_list_view *v = song_list(sq_body, list, shown, SL_LIST_CUSTOM);
        if (v) v->owned = list; else free(list);
    }
    free(songs);
    if (!total_songs && !n_artists && !n_albums && !any_pls)
    {
        snprintf(b, sizeof b, "Nothing matches \"%s\"", sq_text);
        lv_obj_t *e = text(sq_body, b, &ss_regular_18, C_SUB);
        lv_obj_set_style_pad_all(e, 10, 0);
    }
    lv_obj_scroll_to_y(sq_body, 0, LV_ANIM_OFF);
    sl_log("search \"%s\": %d songs, %d artists, %d albums in %lu ms", sq_text, total_songs, n_artists, n_albums,
           (unsigned long)(sl_ms() - started));
}

/* the input */
static void sq_changed(void)
{
    sq_search_at = lv_tick_get() + 140;          /* let a quick run of taps finish */
    if (sq_timer) lv_timer_resume(sq_timer);
}
/* the field's words, as the results read them */
static void sq_ta_cb(lv_event_t *e)
{
    (void)e;
    if (!sq_ta) return;
    strlcpy(sq_text, sl_ta_text(sq_ta), sizeof sq_text);
    pl_utf8_trim(sq_text);
    sq_changed();
}

static bool sq_add(const char *s)
{
    size_t n = strlen(sq_text), k = strlen(s);
    if (!sq_ta || n + k >= sizeof sq_text - 1) return false;
    if (!strcmp(s, " ") && (!n || sq_text[n - 1] == ' ')) return false;
    lv_textarea_set_cursor_pos(sq_ta, LV_TEXTAREA_CURSOR_LAST);
    lv_textarea_add_text(sq_ta, s);
    sfx_play(SFX_TAP);
    return true;
}

static void sq_backspace(void)
{
    if (!sq_ta || !sq_text[0]) return;
    lv_textarea_set_cursor_pos(sq_ta, LV_TEXTAREA_CURSOR_LAST);
    lv_textarea_delete_char(sq_ta);
    sfx_play(SFX_UI_BACK);
}

static void sq_clear_cb(lv_event_t *e)
{
    (void)e;
    if (!sq_text[0] || !sq_ta) return;
    lv_textarea_set_text(sq_ta, "");
    sfx_play(SFX_UI_BACK);
    if (sq_kbd) kb_bar_clear(sq_kbd);
}

/* Glide words from the library's titles, artists and albums, read a few
 * hundred tracks per tick while the page is open so a first glide never
 * waits for all of it. */
static bool sq_kb_more(struct kb *kb)
{
    if (sq_search_at || anims_moving()) return true;
    if (kb->voc_more == 0)
        for (int i = 0; i < (int)ARRAYLEN(sq_settings); i++)
        {
            st_vocab_add_w(&kb->geo, &kb->voc, sl_tr(sq_settings[i].name), 40);
            st_vocab_add_w(&kb->geo, &kb->voc, sq_settings[i].words, 40);
        }
    if (sq_scope != SQ_SCOPE_MUSIC) return false;
    int at = kb->voc_more, end = at + 300, last_album = -1;
    for (; at < sl_lib.n_tracks && at < end; at++)
    {
        const struct sl_track *t = &sl_lib.tracks[at];
        /* a word in the library counts as much as a common word, so names glide */
        if (!st_vocab_add_w(&kb->geo, &kb->voc, t->title, 60)) return false;   /* full */
        if (t->album != last_album)
        {
            last_album = t->album;
            st_vocab_add_w(&kb->geo, &kb->voc, sl_lib.albums[t->album].title, 60);
            st_vocab_add_w(&kb->geo, &kb->voc, sl_lib.albums[t->album].artist, 60);
        }
    }
    kb->voc_more = at;
    return at < sl_lib.n_tracks;
}

static void sq_ink_clear(void)
{
    for (int i = 0; i < 24; i++)
    {
        if (sq_ink[i]) lv_obj_delete(sq_ink[i]);
        sq_ink[i] = NULL;
        free(sq_ink_pts[i]);
        sq_ink_pts[i] = NULL;
        sq_ink_n[i] = 0;
    }
    sq_npts = sq_stroke = 0;
}

static void sq_recognize(void)
{
    if (!sq_templates)
    {
        sq_templates = malloc(SL_P_MAX_TEMPLATES * sizeof *sq_templates);
        if (sq_templates) sq_ntemplates = sl_p_templates(sq_templates, SL_P_MAX_TEMPLATES);
    }
    char best[3];
    uint32_t started = sl_ms();
    int found = sq_templates && sq_npts >= 2 ? sl_p_recognize(sq_pts, sq_npts, sq_templates, sq_ntemplates, best) : 0;
    sl_log("scribble: %d points, %d strokes -> %c (%lu ms)", sq_npts, sq_stroke, found ? best[0] : '?',
           (unsigned long)(sl_ms() - started));
    sq_ink_clear();
    if (!found) return;
    char one[2] = { best[0], 0 };
    if (!sq_add(one)) return;
    /* the runners-up in the keyboard's bar, to fix a misread with one tap */
    if (!sq_kbd) return;
    kb_bar_clear(sq_kbd);
    for (int i = 1; i < found && sq_kbd->nsug < 3; i++)
        if (best[i] >= 'A' && best[i] <= 'Z') { sq_kbd->sug[sq_kbd->nsug][0] = best[i]; sq_kbd->sug[sq_kbd->nsug++][1] = '\0'; }
    sq_kbd->sug_letter = sq_kbd->nsug > 0;
    kb_bar_show(sq_kbd);
}

static void sq_pad_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !sq_pts) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    lv_area_t a;
    lv_obj_get_coords(sq_pad, &a);
    int x = pt.x - a.x1, y = pt.y - a.y1;
    if (code == LV_EVENT_PRESSED)
    {
        if (sq_stroke >= 24) return;
        sq_ink_pts[sq_stroke] = malloc(128 * sizeof(lv_point_precise_t));
        sq_ink[sq_stroke] = lv_line_create(sq_pad);
        lv_obj_set_style_line_width(sq_ink[sq_stroke], 8, 0);
        lv_obj_set_style_line_rounded(sq_ink[sq_stroke], true, 0);
        lv_obj_set_style_line_color(sq_ink[sq_stroke], lv_color_hex(C_ACCENT), 0);
        sq_ink_n[sq_stroke] = 0;
        sq_recognize_at = 0;
        if (sq_kbd) kb_bar_clear(sq_kbd);
    }
    if ((code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) && sq_stroke < 24)
    {
        if (sq_npts && sq_pts[sq_npts - 1].stroke == sq_stroke &&
            abs((int)sq_pts[sq_npts - 1].x - x) + abs((int)sq_pts[sq_npts - 1].y - y) < 3) return;
        if (sq_npts < SL_P_MAX_IN)
        {
            sq_pts[sq_npts].x = (float)x; sq_pts[sq_npts].y = (float)y; sq_pts[sq_npts].stroke = sq_stroke;
            sq_npts++;
        }
        int k = sq_ink_n[sq_stroke];
        if (sq_ink_pts[sq_stroke] && k < 128)
        {
            sq_ink_pts[sq_stroke][k].x = x; sq_ink_pts[sq_stroke][k].y = y;
            sq_ink_n[sq_stroke] = k + 1;
            lv_line_set_points(sq_ink[sq_stroke], sq_ink_pts[sq_stroke], k + 1);
        }
    }
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
    {
        if (sq_stroke < 24) sq_stroke++;
        sq_recognize_at = lv_tick_get() + 650;    /* time for the next stroke of the letter */
        if (sq_timer) lv_timer_resume(sq_timer);
    }
}

static void sq_tick(lv_timer_t *t)
{
    uint32_t now = lv_tick_get();
    bool waiting = false;
    if (sq_recognize_at)
    {
        if ((int32_t)(now - sq_recognize_at) >= 0) { sq_recognize_at = 0; sq_recognize(); }
        else waiting = true;
    }
    if (sq_search_at)
    {
        if ((int32_t)(now - sq_search_at) >= 0) { sq_search_at = sq_set_next = 0; sq_run(); }
        else waiting = true;
    }
    else if (sq_set_next) sq_run();
    if (!waiting && !sq_set_next) lv_timer_pause(t);
}

static void sq_layout(void)
{
    int top = SB_H + 66 + SQ_BAR_H;
    int bottom = sq_kb_shown ? H - SQ_KB_H : H;
    lv_obj_set_pos(sq_body, 0, top);
    lv_obj_set_size(sq_body, W, bottom - top);
    lv_obj_set_style_pad_bottom(sq_body, sq_kb_shown ? 16 : 110, 0);
    lv_obj_update_flag(sq_kb, LV_OBJ_FLAG_HIDDEN, !sq_kb_shown);
    if (sq_kb_shown) mini_hide();
    if (!sq_kb_shown && mini && !np_open) mini_update();
}

static void sq_show_kb(bool on)
{
    if (sq_kb_shown == on) return;
    sq_kb_shown = on;
    sq_layout();
    if (on) return;
    lv_obj_update_layout(sq_body);       /* the rows that were under the keys, before the next frame */
    lv_obj_send_event(sq_body, LV_EVENT_SCROLL, NULL);
}
static void sq_bar_cb(lv_event_t *e) { (void)e; sq_show_kb(true); }
static void sq_hide_cb(lv_event_t *e) { (void)e; sq_show_kb(false); }
static void sq_scroll_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_active()) sq_show_kb(false);   /* browsing results: give them the room */
}

/* Draw: a pad where the keys were, Delete, Space and the way back beside it */
static void sq_draw_key_cb(lv_event_t *e)
{
    const char *v = lv_event_get_user_data(e);
    if (!strcmp(v, "\x08")) sq_backspace();
    else if (!strcmp(v, " ")) sq_add(" ");
    else
    {
        sq_drawing = false;
        sq_ink_clear();
        if (sq_pad_box) { lv_obj_delete(sq_pad_box); sq_pad_box = NULL; sq_pad = NULL; }
        if (sq_kbd) { lv_obj_remove_flag(sq_kbd->keys, LV_OBJ_FLAG_HIDDEN); kb_bar_clear(sq_kbd); }
    }
}
static lv_obj_t *sq_side_key(lv_obj_t *parent, const char *label, const char *value, int y, int h)
{
    lv_obj_t *k = box(parent);
    lv_obj_set_size(k, 92, h);
    lv_obj_set_pos(k, W - KB_PAD_X - 92, y);
    lv_obj_set_style_radius(k, sl_zune() ? 0 : SL_R_SM, 0);
    kb_fn_face(k);
    lv_obj_t *l = text(k, label, &ss_semibold_18, C_TEXT);
    sl_fit(l);                           /* "Leertaste", "Espacio": inside the key */
    lv_obj_center(l);
    on_click(k, sq_draw_key_cb, (void *)value);
    lv_obj_remove_flag(k, LV_OBJ_FLAG_EVENT_BUBBLE);
    return k;
}
static void sq_draw_open(struct kb *kb)
{
    if (sq_drawing) return;
    sq_drawing = true;
    if (!sq_pts) sq_pts = malloc(SL_P_MAX_IN * sizeof *sq_pts);
    lv_obj_add_flag(kb->keys, LV_OBJ_FLAG_HIDDEN);
    kb_bar_clear(kb);
    int top = KB_TOP + KB_BAR_H, h = 4 * KB_KEY_H + 3 * KB_ROW_GAP;
    sq_pad_box = box(kb->root);
    lv_obj_set_size(sq_pad_box, W, KB_H - top);
    lv_obj_set_pos(sq_pad_box, 0, top);
    sq_pad = box(sq_pad_box);
    lv_obj_set_size(sq_pad, W - 2 * KB_PAD_X - 92 - KB_GAP, h);
    lv_obj_set_pos(sq_pad, KB_PAD_X, 0);
    lv_obj_set_style_radius(sq_pad, sl_zune() ? 0 : SL_R_LG, 0);
    lv_obj_set_style_bg_color(sq_pad, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(sq_pad, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(sq_pad, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_width(sq_pad, 2, 0);
    lv_obj_set_style_border_opa(sq_pad, LV_OPA_50, 0);
    lv_obj_add_flag(sq_pad, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_USER_1);   /* no back-swipe */
    lv_obj_remove_flag(sq_pad, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_event_cb(sq_pad, sq_pad_cb, LV_EVENT_ALL, NULL);
    lv_obj_t *hint = text(sq_pad, "Write a letter here", &ss_regular_18, C_SUB);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -SL_SP_S);
    int kh = (h - 2 * KB_ROW_GAP) / 3;
    sq_side_key(sq_pad_box, LV_SYMBOL_BACKSPACE, "\x08", 0, kh);
    sq_side_key(sq_pad_box, "Space", " ", kh + KB_ROW_GAP, kh);
    sq_side_key(sq_pad_box, kb_def_now(kb)->abc, "abc", 2 * (kh + KB_ROW_GAP), kh);
}

static void sq_deleted(lv_event_t *e)
{
    if (lv_event_get_current_target(e) != sq_page) return;
    if (sq_timer) lv_timer_delete(sq_timer);
    sq_timer = NULL;
    for (int i = 0; i < 24; i++) { free(sq_ink_pts[i]); sq_ink_pts[i] = NULL; sq_ink[i] = NULL; sq_ink_n[i] = 0; }
    free(sq_pts); sq_pts = NULL;
    free(sq_templates); sq_templates = NULL;
    sq_npts = sq_stroke = 0;
    sq_page = sq_body = sq_ta = sq_kb = sq_pad = sq_pad_box = NULL;
    sq_kbd = NULL;
    sq_drawing = false;
    sq_pls_free();
    /* Keep sq_idx cached across Search opens (validated against lib_epoch in
     * sq_idx_ensure(), reclaimed under memory pressure in sl_mem_release()). */
    sq_kb_shown = false;
}

static void search_page_in(int scope);
static void search_page(void) { search_page_in(SQ_SCOPE_MUSIC); }
static void settings_search_page(void) { search_page_in(SQ_SCOPE_SETTINGS); }
static void search_page_in(int scope)
{
    lv_obj_t *p;
    sq_scope = scope;
    sq_body = page_new(scope == SQ_SCOPE_SETTINGS ? "Search settings" : "Search", &p);
    sq_page = p;
    lv_obj_add_event_cb(p, sq_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sq_body, sq_scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);

    lv_obj_t *bar = box(p);
    lv_obj_set_size(bar, W - 28, SQ_BAR_H - 12);
    lv_obj_set_pos(bar, 14, SB_H + 66);
    lv_obj_set_style_radius(bar, SL_R_FULL, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    on_click(bar, sq_bar_cb, NULL);
    lv_obj_t *icon = sq_glass(bar, C_DIM);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 18, 0);
    /* the field: one line, its cursor the accent's */
    sq_ta = lv_textarea_create(bar);
    lv_textarea_set_one_line(sq_ta, true);
    lv_obj_set_size(sq_ta, W - 28 - 56 - 58, SQ_BAR_H - 12);
    lv_obj_align(sq_ta, LV_ALIGN_LEFT_MID, 48, 0);
    lv_obj_set_style_text_font(sq_ta, &ss_semibold_26, 0);
    lv_obj_set_style_text_color(sq_ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_color(sq_ta, lv_color_hex(C_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_bg_opa(sq_ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sq_ta, 0, 0);
    lv_obj_set_style_border_width(sq_ta, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(sq_ta, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_pad_hor(sq_ta, SL_SP_S, 0);
    lv_obj_set_style_pad_ver(sq_ta, (SQ_BAR_H - 12 - lv_font_get_line_height(&ss_semibold_26)) / 2, 0);
    lv_obj_set_style_border_color(sq_ta, lv_color_hex(C_ACCENT), LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(sq_ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(sq_ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_anim_duration(sq_ta, 0, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_base_dir(sq_ta, LV_BASE_DIR_AUTO, 0);
    sl_ta_hint(sq_ta, sl_tr(scope == SQ_SCOPE_SETTINGS ? "Search settings" : "Search your music"));
    if (sl_ui_rtl()) lv_obj_set_style_text_align(sq_ta, LV_TEXT_ALIGN_RIGHT, 0);
    lv_textarea_set_max_length(sq_ta, SL_Q_MAX - 8);
    lv_obj_add_state(sq_ta, LV_STATE_FOCUSED);
    lv_obj_remove_flag(sq_ta, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(sq_ta, sq_ta_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sq_ta, sq_bar_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *clear = box(bar);
    lv_obj_set_size(clear, 56, 56);
    lv_obj_align(clear, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_center(text(clear, LV_SYMBOL_CLOSE, &sl_sym_22, C_DIM));
    on_click(clear, sq_clear_cb, NULL);
    lv_obj_remove_flag(clear, LV_OBJ_FLAG_EVENT_BUBBLE);

    /* the keyboard, docked at the bottom: Draw beside its globe, a key to put it away */
    sq_text[0] = 0;
    sq_kbd = kb_attach(p, sq_ta, KB_SEARCH, sq_hide_cb, NULL);
    sq_kb = sq_kbd ? sq_kbd->root : box(p);
    if (sq_kbd)
    {
        sq_kbd->more = sq_kb_more;
        sq_kbd->on_draw = sq_draw_open;
        kb_build_keys(sq_kbd);                 /* with its Draw key */
    }
    sq_timer = lv_timer_create(sq_tick, 40, NULL);
    lv_timer_pause(sq_timer);
    sq_kb_shown = true;
    if (scope == SQ_SCOPE_MUSIC)
    {
        sq_idx_ensure();
        if (sq_pls_n < 0) sq_pls_n = pls_list_names(&sq_pls);
    }
    sq_layout();
    sq_set_next = 0;
    sq_run();
    if (sq_set_next) lv_timer_resume(sq_timer);
    page_push(p);
    if (sq_kbd)
    {
        lv_obj_update_layout(sq_kbd->keys);
        kb_voc_begin(sq_kbd);                  /* the words now, not at the first glide */
        if (kb_voc_building(sq_kbd)) lv_timer_resume(sq_kbd->timer);
    }
    mini_hide();
}

/* Settings' search bubble: only this one small object moves and resizes (no
 * page slides past), so it stays smooth on the R1's software renderer. */
#define SQB_W 180
#define SQB_H 46
static lv_obj_t *sqb;                  /* the growing bubble, on the top layer */
static lv_area_t sqb_from;
static void sqb_step(void *o, int32_t v)
{
    lv_obj_t *b = o;
    int tx = 14, ty = SB_H + 66, tw = W - 28, th = SQ_BAR_H - 12;
    int fw = lv_area_get_width(&sqb_from), fh = lv_area_get_height(&sqb_from);
    int w = fw + (tw - fw) * v / 1000, h = fh + (th - fh) * v / 1000;
    int x = sqb_from.x1 + (tx - sqb_from.x1) * v / 1000, y = sqb_from.y1 + (ty - sqb_from.y1) * v / 1000;
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, SL_R_FULL, 0);
}
static void sqb_kb_ty(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void sqb_done(lv_anim_t *a)
{
    (void)a;
    page_push_quiet = true;
    settings_search_page();
    if (sq_kb)
    {
        /* the keyboard comes up from below */
        lv_anim_t k;
        lv_anim_init(&k);
        lv_anim_set_var(&k, sq_kb);
        lv_anim_set_values(&k, SQ_KB_H, 0);
        lv_anim_set_duration(&k, SL_T_PAGE);
        lv_anim_set_path_cb(&k, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&k, sqb_kb_ty);
        lv_obj_set_style_translate_y(sq_kb, SQ_KB_H, 0);
        lv_anim_start(&k);
    }
    if (sqb) { lv_obj_delete(sqb); sqb = NULL; }
}
static void sqb_open_cb(lv_event_t *e)
{
    lv_obj_t *pill = lv_event_get_current_target(e);
    if (sqb || sq_page) return;
    lv_obj_get_coords(pill, &sqb_from);
    sqb = box(lv_layer_top());
    lv_obj_set_style_bg_color(sqb, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(sqb, LV_OPA_COVER, 0);
    lv_obj_t *ic = sq_glass(sqb, C_DIM);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 18, 0);
    sqb_step(sqb, 0);
    sfx_play(SFX_UI_OPEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sqb);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, SL_T_SLOW);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, sqb_step);
    lv_anim_set_completed_cb(&a, sqb_done);
    lv_anim_start(&a);
}
static void settings_search_pill(lv_obj_t *body)
{
    /* the width of the squares under it, rounded as they are */
    lv_obj_t *row = box(body);
    lv_obj_set_size(row, lv_pct(100), SL_PILL_H + SL_GUTTER);
    lv_obj_t *pill = box(row);
    lv_obj_set_size(pill, lv_pct(100), SL_PILL_H);
    lv_obj_align(pill, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(pill, sl_zune() ? 0 : SL_R_PILL, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(C_CARD_P), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(pill, lv_color_hex(C_SUB), 0);
    lv_obj_set_style_border_opa(pill, 36, 0);
    lv_obj_set_style_border_width(pill, sl_zune() ? 0 : 1, 0);
    press_motion(pill);
    lv_obj_t *ic = sq_glass(pill, C_SUB);
    lv_obj_align(ic, set_rtl() ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, set_rtl() ? -20 : 20, 0);
    lv_obj_t *l = text(pill, "Search settings", &ss_regular_21, C_SUB);
    lv_obj_align(l, set_rtl() ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, set_rtl() ? -56 : 56, 0);
    on_click(pill, sqb_open_cb, NULL);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_EVENT_BUBBLE);
}

/* Where a toast or banner settles: over content, never over a control or the
 * status bar (above the mini player or whatever holds the bottom; under the
 * header on Now Playing and the queue). +1 at the bottom, -1 at the top. */
static int sl_overlay_place(lv_obj_t *o, int top)
{
    if (cf_is_open()) { lv_obj_align(o, LV_ALIGN_TOP_MID, 0, top); return -1; }
    if (uq_open) { lv_obj_align(o, LV_ALIGN_TOP_MID, 0, UQ_TOP + 20 + 64 + SL_SP_XS); return -1; }   /* the sheet's header */
    if (np_open) { lv_obj_align(o, LV_ALIGN_TOP_MID, 0, 10 + BACK_D + SL_SP_S); return -1; }         /* the close button */
    int floor = H - SL_FLOAT;
    lv_area_t a;
    if (mini && !lv_obj_has_flag(mini, LV_OBJ_FLAG_HIDDEN)) { lv_obj_get_coords(mini, &a); floor = LV_MIN(floor, a.y1); }
    if (sel_bar) { lv_obj_get_coords(sel_bar, &a); floor = LV_MIN(floor, a.y1); }
    if (search_hides_mini()) floor = LV_MIN(floor, H - SQ_KB_H);
    if (kb_on_top()) floor = LV_MIN(floor, H - WF_KB_H);
    lv_obj_align(o, LV_ALIGN_BOTTOM_MID, 0, floor - H - SL_SP_S);
    return 1;
}
