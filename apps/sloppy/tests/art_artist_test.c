/* An artist's photo (sl_artist_photo_start in sloppy_art.c) on the Mac, with the
 * real stb_image and real folders. Build like art_wall_test.c, or run
 * run-art-artist-test.sh, with a card folder the script fills. */
#include "sloppy_art.c"
const char *volatile sl_at_where;   /* the hang watchdog's breadcrumb, in sloppy.c */
#include <sys/time.h>
#include <stdio.h>
#undef open
#undef close
#undef read
#undef write
#undef mkdir
#undef remove
#undef rename
#undef lseek
#undef fsync
#undef assert
#define assert(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static char root[256], cover[512];
const char *sl_net_card_root(void) { return root; }
static const char *at(const char *p, char *b) { if (!strncmp(p, "/.rockbox", 9)) { snprintf(b, 512, "%s%s", root, p); return b; } return p; }
int sim_open(const char *p, int f, ...) { char b[512]; return open(at(p,b), f, 0666); }
int sim_close(int fd) { return close(fd); }
ssize_t sim_read(int fd, void *b, size_t n) { return read(fd, b, n); }
ssize_t sim_write(int fd, const void *b, size_t n) { return write(fd, b, n); }
off_t sim_lseek(int fd, off_t o, int w) { return lseek(fd, o, w); }
int sim_fsync(int fd) { return fsync(fd); }
int sim_remove(const char *p) { char b[512]; return remove(at(p,b)); }
int sim_rename(const char *a, const char *c) { char b[512], d[512]; return rename(at(a,b), at(c,d)); }
int sim_mkdir(const char *p) { char b[512]; return mkdir(at(p,b), 0777); }
bool sim_file_exists(const char *p) { char b[512]; struct stat st; return !stat(at(p,b), &st); }
bool sim_dir_exists(const char *p) { char b[512]; struct stat st; return !stat(at(p,b), &st) && S_ISDIR(st.st_mode); }
#undef opendir
#undef readdir
#undef closedir
#undef rmdir
#undef dirent
int sim_rmdir(const char *p) { char b[512]; return rmdir(at(p,b)); }
DIR *sim_opendir(const char *p) { char b[512]; return opendir(at(p,b)); }
struct sim_dirent *sim_readdir(DIR *d)
{
    static struct sim_dirent e; struct dirent *h = readdir(d);
    if (!h) return NULL;
    memset(&e, 0, sizeof e); strlcpy(e.d_name, h->d_name, sizeof e.d_name); return &e;
}
int sim_closedir(DIR *d) { return closedir(d); }
struct sl_lib sl_lib;
static int logged_big, logged_file;   /* the memory rule said no; the file was too big to read */
void sl_log(const char *f, ...) { va_list ap; va_start(ap, f); if (strstr(f, "needs")) logged_big++; if (strstr(f, "too big")) logged_file++; vfprintf(stderr, f, ap); va_end(ap); fputc('\n', stderr); }
bool get_metadata(struct mp3entry *id3, int fd, const char *path) { (void)id3; (void)fd; (void)path; return true; }
bool search_albumart_files(const struct mp3entry *id3, const char *s, char *b, int n) { (void)id3; (void)s; snprintf(b, n, "%s", cover); return true; }
int clip_jpeg_fd(int fd, int t, unsigned long s, struct bitmap *bm, int m, int f, const struct custom_format *c, bool (*x)(int, int)) { (void)fd;(void)t;(void)s;(void)bm;(void)m;(void)f;(void)c;(void)x; return -1; }
int clip_png_fd(int fd, int p, int s, struct bitmap *bm, int m, int f) { (void)fd;(void)p;(void)s;(void)bm;(void)m;(void)f; return -1; }
int clip_png_ogg_fd(int fd, int p, struct bitmap *bm, int m, int f) { (void)fd;(void)p;(void)bm;(void)m;(void)f; return -1; }
int read_png_fd(int fd, struct bitmap *bm, int m, int f) { (void)fd;(void)bm;(void)m;(void)f; return -1; }
int read_bmp_fd(int fd, struct bitmap *bm, int m, int f, const struct custom_format *c) { (void)fd;(void)bm;(void)m;(void)f;(void)c; return -1; }
int read_jpeg_fd(int fd, int t, struct bitmap *bm, int m, int f, const struct custom_format *c, bool (*x)(int, int)) { (void)fd;(void)t;(void)bm;(void)m;(void)f;(void)c;(void)x; return -4; }   /* progressive: not implemented */
void *lv_event_get_target(lv_event_t *e) { (void)e; return NULL; }
void *lv_event_get_user_data(lv_event_t *e) { (void)e; return NULL; }
void lv_fs_drv_init(lv_fs_drv_t *d) { memset(d, 0, sizeof *d); }
void lv_fs_drv_register(lv_fs_drv_t *d) { (void)d; }
void lv_image_cache_drop(const void *s) { (void)s; }
lv_obj_t *lv_image_create(lv_obj_t *p) { (void)p; return NULL; }
void lv_image_set_src(lv_obj_t *o, const void *s) { (void)o; (void)s; }
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t c, lv_event_code_t f, void *u) { (void)o;(void)c;(void)f;(void)u; return NULL; }
void lv_obj_add_flag(lv_obj_t *o, lv_obj_flag_t f) { (void)o; (void)f; }
void lv_obj_center(lv_obj_t *o) { (void)o; }
lv_style_value_t lv_obj_get_style_prop(const lv_obj_t *o, lv_part_t p, lv_style_prop_t q) { (void)o;(void)p;(void)q; lv_style_value_t v = {0}; return v; }
bool lv_obj_remove_event_cb(lv_obj_t *o, lv_event_cb_t c) { (void)o; (void)c; return true; }
/* the scaled covers' poll (sloppy_art.c): never started here */
uint32_t lv_obj_remove_event_cb_with_user_data(lv_obj_t *o, lv_event_cb_t c, void *u) { (void)o; (void)c; (void)u; return 0; }
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t period, void *u) { (void)cb; (void)period; (void)u; return NULL; }
void lv_obj_set_style_clip_corner(lv_obj_t *o, bool v, lv_style_selector_t s) { (void)o;(void)v;(void)s; }
void lv_obj_set_style_radius(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o;(void)v;(void)s; }
const size_t JPEG_DECODE_OVERHEAD = 0;
/* no cover thread here: the UI makes them (create_thread fails) */
unsigned int create_thread(void (*fn)(void), void *st, size_t sz, unsigned fl, const char *nm IF_PRIO(, int pr) IF_COP(, unsigned int co))
{ (void)fn; (void)st; (void)sz; (void)fl; (void)nm; IF_PRIO((void)pr;) IF_COP((void)co;) return 0; }
void semaphore_init(struct semaphore *s, int m, int st) { (void)s; (void)m; (void)st; }
int semaphore_wait(struct semaphore *s, int t) { (void)s; (void)t; return 0; }
void semaphore_release(struct semaphore *s) { (void)s; }
void yield(void) {}
unsigned sleep(unsigned t) { (void)t; return 0; }


static const char *card(const char *rb, char *b) { snprintf(b, 700, "%s%s", root, rb); return b; }
static int run(uint32_t key, const char *dir, bool own, int w, int h, int shape, uint8_t **px)
{
    const char *dirs[1] = { dir }; bool o[1] = { own };
    *px = NULL;
    assert(sl_artist_photo_start(key, dirs, o, 1, w, h, shape) == SL_PIC_STARTED);
    int r, pw = 0, ph = 0;
    while (!(r = sl_artist_photo_poll(key, px, &pw, &ph))) usleep(2000);
    if (r == 1) assert(pw == w && ph == h && *px);
    return r;
}
static const char *kept(uint32_t key, int w, int h, char c, char *b)
{
    char rb[96]; snprintf(rb, sizeof rb, "/.rockbox/gabagool/artists/%08lx_%dx%d%c.bin", (unsigned long)key, w, h, c);
    return card(rb, b);
}
static unsigned red(uint16_t c) { return c >> 11; }
static unsigned green(uint16_t c) { return (c >> 5) & 63; }
static unsigned blue(uint16_t c) { return c & 31; }
static void put(const char *from, const char *to)   /* a picture into a folder of the card */
{
    char a[700], b[700], dir[700], c[2200];
    card(to, b); strlcpy(dir, b, sizeof dir); *strrchr(dir, '/') = '\0';
    snprintf(c, sizeof c, "mkdir -p '%s' && cp '%s' '%s'", dir, card(from, a), b); assert(!system(c));
}
static void gone(const char *rb) { char b[700]; unlink(card(rb, b)); }
/* a fetched picture, as the podcast and server workers decode one on their own thread */
static const unsigned char *fetched_in;
static int fetched_len, fetched;
static bool fetched_held;
static void *fetch(void *arg)
{
    (void)arg;
    int w, h;
    unsigned char *rgb = sl_art_rgb_load(fetched_in, fetched_len, &w, &h);
    fetched_held = rgb && w == 300 && !big_claim(BIG_COVER);   /* held while it is out */
    sl_art_rgb_free(rgb);
    __atomic_store_n(&fetched, rgb ? 1 : -1, __ATOMIC_RELEASE);
    return NULL;
}
int main(int argc, char **argv)
{
    snprintf(root, sizeof root, "%s", argc > 1 ? argv[1] : ".");
    char b[700], c[700];
    mkdir(card("/.rockbox", b), 0777); mkdir(card("/.rockbox/gabagool", b), 0777);
    uint8_t *px;
    struct stat st;
    /* artist.png in the artist's folder: a 600 x 400 picture, red in its middle
     * square, blue at the sides: 176 x 176 of red, round */
    put("/pics/wide.png", "/Music/Mira Sol/artist.png");
    int dec = artist_decodes;
    assert(run(1, "/Music/Mira Sol/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1 && artist_decodes == dec + 1);
    const uint16_t *col = (const uint16_t *)px; const uint8_t *a = px + 176 * 176 * 2;
    for (int i = 0; i < 176 * 176; i++) assert(red(col[i]) >= 28 && blue(col[i]) < 4);
    assert(a[88 * 176 + 88] == 255 && a[0] == 0 && a[175] == 0 && a[175 * 176] == 0 && a[176 * 176 - 1] == 0);
    { int soft = 0; for (int x = 0; x < 88; x++) if (a[88 * 176 + x] && a[88 * 176 + x] < 255) soft++;
      assert(soft == 1); }               /* one pixel of soft edge across the middle row's left side */
    { int whole = 0; for (int i = 0; i < 176 * 176; i++) whole += a[i] == 255;
      assert(whole > 176 * 176 * 3 / 4 - 400 && whole < 176 * 176 * 4 / 5); }   /* pi/4 of the square */
    free(px);
    assert(!stat(kept(1, 176, 176, 'r', b), &st) && st.st_size == (off_t)(sizeof(struct artist_head) + 176 * 176 * 3));
    printf("PASS: artist.png made 176 x 176, from its middle, round with a pixel's soft edge, and kept\n");
    /* again: read back, not decoded, the kept file untouched */
    time_t t0 = st.st_mtime; ino_t i0 = st.st_ino;
    sleep(1);
    assert(run(1, "/Music/Mira Sol/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1 && artist_decodes == dec + 1);
    assert(red(((uint16_t *)px)[88 * 176 + 88]) >= 28);
    free(px);
    assert(!stat(kept(1, 176, 176, 'r', b), &st) && st.st_mtime == t0 && st.st_ino == i0);
    /* a new photo under the same name: made again, from it */
    put("/pics/green.png", "/Music/Mira Sol/artist.png");
    assert(run(1, "/Music/Mira Sol/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1 && artist_decodes == dec + 2);
    assert(green(((uint16_t *)px)[88 * 176 + 88]) >= 56 && red(((uint16_t *)px)[88 * 176 + 88]) < 4);
    free(px);
    /* the photo gone: none, and nothing kept */
    gone("/Music/Mira Sol/artist.png");
    assert(run(1, "/Music/Mira Sol/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && !px);
    assert(stat(kept(1, 176, 176, 'r', b), &st));
    printf("PASS: kept one read back with no decode; a changed photo made again; a gone one takes its kept copy with it\n");
    /* any case; artist.* before folder.* in the same folder */
    put("/pics/wide.png", "/Music/Ada/Artist.PNG"); put("/pics/green.png", "/Music/Ada/folder.png");
    assert(run(2, "/Music/Ada/", true, 64, 64, SL_ARTIST_ROUND, &px) == 1 && red(((uint16_t *)px)[32 * 64 + 32]) >= 28); free(px);
    /* folder.* in a folder that is not the artist's own (an album's): not theirs */
    put("/pics/green.png", "/Music/Kai Ro/folder.png");
    assert(run(3, "/Music/Kai Ro/", false, 64, 64, SL_ARTIST_ROUND, &px) == -1);
    /* cover.jpg alone in their own folder: theirs; a JPEG photo */
    put("/pics/photo.jpg", "/Music/Lane/cover.jpg");
    assert(run(4, "/Music/Lane/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1);
    { long sum = 0; for (int i = 0; i < 176 * 176; i++) sum += green(((uint16_t *)px)[i]); assert(sum > 176 * 176); }
    free(px);
    printf("PASS: Artist.PNG found in any case and before folder.png; folder.png not taken from an album's folder; cover.jpg in the artist's own\n");
    /* no picture: a broken artist.jpg, notes.txt beside it; only the refusal kept, and it stands */
    snprintf(c, sizeof c, "mkdir -p '%s/Music/Broken' && printf 'not a picture' > '%s/Music/Broken/artist.jpg' && cp '%s/pics/notes.txt' '%s/Music/Broken/'",
             root, root, root, root); assert(!system(c));
    const off_t refusal = sizeof(struct artist_head) + 4;
    assert(run(5, "/Music/Broken/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1);
    assert(!stat(kept(5, 176, 176, 'r', b), &st) && st.st_size == refusal);
    { struct timeval old[2] = { { 1000, 0 }, { 1000, 0 } }; assert(!utimes(kept(5, 176, 176, 'r', b), old)); }
    assert(run(5, "/Music/Broken/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1);
    assert(!stat(kept(5, 176, 176, 'r', b), &st) && st.st_mtime == 1000 && st.st_size == refusal);   /* not written again */
    /* over the memory rule (this Mac has no meminfo: the rule's 12-megapixel limit): refused, said,
     * and not read again on the next visit; a new photo in its place is made */
    put("/pics/huge.png", "/Music/Huge/artist.png");
    int big = logged_big;
    assert(run(6, "/Music/Huge/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_big == big + 1);
    assert(!stat(kept(6, 176, 176, 'r', b), &st) && st.st_size == refusal);
    assert(run(6, "/Music/Huge/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_big == big + 1);
    put("/pics/green.png", "/Music/Huge/artist.png");
    dec = artist_decodes;
    assert(run(6, "/Music/Huge/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1 && artist_decodes == dec + 1); free(px);
    assert(!stat(kept(6, 176, 176, 'r', b), &st) && st.st_size == (off_t)(sizeof(struct artist_head) + 176 * 176 * 3));
    /* a file over the covers' 8 MB: refused by its size, before it is read */
    snprintf(c, sizeof c, "mkdir -p '%s/Music/Vast' && dd if=/dev/zero of='%s/Music/Vast/artist.jpg' bs=1048576 count=9 2>/dev/null", root, root);
    assert(!system(c));
    int file = logged_file;
    assert(run(10, "/Music/Vast/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_file == file + 1);
    assert(!stat(kept(10, 176, 176, 'r', b), &st) && st.st_size == refusal);
    assert(run(10, "/Music/Vast/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_file == file + 1);
    printf("PASS: a broken file, a too-big picture and a too-big file refused, not read again until changed\n");
    /* Zule's square: every pixel whole */
    put("/pics/wide.png", "/Music/Zed/artist.png");
    assert(run(7, "/Music/Zed/", true, 176, 176, SL_ARTIST_PLAIN, &px) == 1);
    for (int i = 0; i < 176 * 176; i++) assert(px[176 * 176 * 2 + i] == 255);
    free(px);
    assert(!stat(kept(7, 176, 176, 'p', b), &st));
    /* across the top, dimmed: a white picture kept at 55 %, every pixel whole */
    put("/pics/white.png", "/Music/Zed/artist.png");
    assert(run(7, "/Music/Zed/", true, 480, 240, SL_ARTIST_DIMMED, &px) == 1);
    { unsigned g = green(((uint16_t *)px)[120 * 480 + 240]); assert(g >= 32 && g <= 36 && px[480 * 240 * 2] == 255); }
    free(px);
    printf("PASS: square for Zule, and a wide one dimmed for words on it\n");
    /* one artist at a time; a page gone mid-way leaves nothing behind */
    put("/pics/photo.jpg", "/Music/Slow/artist.jpg");
    { const char *d1[1] = { "/Music/Slow/" }, *d2[1] = { "/Music/Mira Sol/" }; bool o[1] = { true };
      assert(sl_artist_photo_start(8, d1, o, 1, 176, 176, SL_ARTIST_ROUND) == SL_PIC_STARTED);
      assert(sl_artist_photo_start(9, d2, o, 1, 176, 176, SL_ARTIST_ROUND) == SL_PIC_BUSY);
      int w, h; assert(sl_artist_photo_poll(9, &px, &w, &h) == -1);   /* not the job it asked for */
      sl_artist_photo_drop(8);
      while (apj_state() == 1) usleep(2000);
      assert(!apj.px);                    /* freed by the thread, nobody to give it to */
      assert(sl_artist_photo_poll(8, &px, &w, &h) == -1);
      assert(sl_artist_photo_start(9, d2, o, 1, 176, 176, SL_ARTIST_ROUND) == SL_PIC_STARTED);
      sl_art_release();                   /* USB mode: waits for it, frees what it made */
      assert(apj_state() == 0 && !apj.px); }
    printf("PASS: a second artist waits its turn; a page left mid-way and USB mode leave nothing behind\n");
    /* a cover being decoded: the photo waits for it, then is made; a page left while it waits stops it */
    put("/pics/wide.png", "/Music/Turn/artist.png");
    { const char *d[1] = { "/Music/Turn/" }; bool o[1] = { true }; int w, h;
      assert(big_claim(BIG_COVER));
      assert(sl_artist_photo_start(11, d, o, 1, 176, 176, SL_ARTIST_ROUND) == SL_PIC_STARTED);
      usleep(200000);
      assert(sl_artist_photo_poll(11, &px, &w, &h) == 0);
      sl_artist_photo_drop(11);
      for (int i = 0; apj_state() == 1 && i < 500; i++) usleep(2000);
      assert(apj_state() == 2 && !apj.px && sl_artist_photo_poll(11, &px, &w, &h) == -1);
      assert(stat(kept(11, 176, 176, 'r', b), &st));          /* nothing made, nothing refused */
      dec = artist_decodes;
      assert(sl_artist_photo_start(11, d, o, 1, 176, 176, SL_ARTIST_ROUND) == SL_PIC_STARTED);
      usleep(200000);
      assert(sl_artist_photo_poll(11, &px, &w, &h) == 0 && artist_decodes == dec);
      big_free();                                              /* the cover is done */
      int r;
      while (!(r = sl_artist_photo_poll(11, &px, &w, &h))) usleep(2000);
      assert(r == 1 && artist_decodes == dec + 1 && art_big == BIG_FREE); free(px);
      /* and while the photo decodes, a cover can't start (it is picked again after) */
      assert(big_claim(BIG_PHOTO) && !big_claim(BIG_COVER)); big_free(); }
    printf("PASS: a photo waits for a cover being decoded, and stops waiting when its page goes\n");
    /* every big decode takes that turn: a picture in Files, a wallpaper and a fetched picture
     * (podcasts, servers, books) wait for a cover being decoded, and the fetched one keeps the
     * turn until it is given back */
    { FILE *f = fopen(card("/pics/green.png", b), "rb"); assert(f);
      static unsigned char in[1 << 16]; long n = (long)fread(in, 1, sizeof in, f); fclose(f); assert(n > 0 && n < (long)sizeof in);
      unsigned char *mine = malloc((size_t)n); memcpy(mine, in, (size_t)n);
      fetched_in = in; fetched_len = (int)n;
      uint16_t *p16; int w, h, iw, ih, r; pthread_t t;
      assert(big_claim(BIG_COVER));
      assert(sl_pic_start(mine, (int)n, 200, 200) == SL_PIC_STARTED);
      assert(sl_wall_start("/pics/green.png", "/.rockbox/gabagool/wall-test.bin", 48, 80) == SL_PIC_STARTED);
      assert(!pthread_create(&t, NULL, fetch, NULL));
      usleep(300000);
      assert(sl_pic_poll(&p16, &w, &h, &iw, &ih) == 0 && sl_wall_poll() == 0 && !__atomic_load_n(&fetched, __ATOMIC_ACQUIRE));
      big_free();                                              /* the cover is done: each in turn */
      while (!(r = sl_pic_poll(&p16, &w, &h, &iw, &ih))) usleep(2000);
      assert(r == 1 && w == 200 && h == 200); free(p16);
      while (!(r = sl_wall_poll())) usleep(2000);
      assert(r == 1);
      pthread_join(t, NULL);
      assert(fetched == 1 && fetched_held && art_big == BIG_FREE); }
    printf("PASS: a picture in Files, a wallpaper and a fetched picture wait for a cover being decoded too\n");
    /* Bluetooth streaming: the UI's floor is 6 MB (sl_art_keep_kb). A photo must leave that and
     * 1 MB more, so its decode never sets off the release of LVGL's image cache: half a MB over
     * is refused until there is room. A Files picture keeps the same rule. */
    put("/pics/green.png", "/Music/Floor/artist.png");
    { assert(!stat(card("/Music/Floor/artist.png", b), &st));
      long need = 300L * 300 * 9 / 1024 + (long)(st.st_size / 1024) + 176L * 176 * 3 / 1024;
      sl_art_keep_kb = 6144;
      art_mem_test_kb = 6144 + need + 512;
      int big = logged_big; dec = artist_decodes;
      assert(run(12, "/Music/Floor/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_big == big + 1 && artist_decodes == dec);
      assert(!stat(kept(12, 176, 176, 'r', b), &st) && st.st_size == refusal);
      assert(run(12, "/Music/Floor/", true, 176, 176, SL_ARTIST_ROUND, &px) == -1 && logged_big == big + 1);
      art_mem_test_kb = 6144 + need + 1024 + 64;
      assert(run(12, "/Music/Floor/", true, 176, 176, SL_ARTIST_ROUND, &px) == 1 && artist_decodes == dec + 1); free(px);
      /* the jack's floor, 5 MB: half a MB over it is not enough either, 1 MB is */
      sl_art_keep_kb = 5120; art_mem_test_kb = 5120 + 300L * 300 * 9 / 1024 + 512;
      FILE *f = fopen(card("/pics/green.png", b), "rb"); assert(f);
      static unsigned char in[1 << 16]; long n = (long)fread(in, 1, sizeof in, f); fclose(f);
      unsigned char *mine = malloc((size_t)n); memcpy(mine, in, (size_t)n);
      uint16_t *p16; int w, h, iw, ih, r;
      assert(sl_pic_start(mine, (int)n, 200, 200) == SL_PIC_TOO_BIG);
      art_mem_test_kb += 512 + (long)(n / 1024) + 64;
      mine = malloc((size_t)n); memcpy(mine, in, (size_t)n);
      assert(sl_pic_start(mine, (int)n, 200, 200) == SL_PIC_STARTED);
      while (!(r = sl_pic_poll(&p16, &w, &h, &iw, &ih))) usleep(2000);
      assert(r == 1); free(p16);
      art_mem_test_kb = 0; sl_art_keep_kb = 5120; }
    printf("PASS: a photo and a Files picture leave 1 MB over the floor, Bluetooth's or the jack's\n");
    /* the wallpaper maker shares the reading and cutting: art_wall_test still checks it */
    return 0;
}
