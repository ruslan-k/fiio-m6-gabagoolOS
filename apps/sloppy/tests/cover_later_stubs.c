/* cover_later_test.c: what the buffer code and the JPEG decoder ask of the
 * rest of the player and the test does not use (PNG covers, pictures inside
 * Ogg and FLAC tags, debug output). Loosely typed: only the names matter. */
int clip_png_fd() { return -1; }
int clip_png_ogg_fd() { return -1; }
int read_png_fd() { return -1; }
int base64_decode() { return -1; }
long id3_unsynchronize() { return 0; }
int get_ogg_format_and_move_to_comments() { return 0; }
void ogg_file_init() { }
long ogg_file_read() { return -1; }
void debugf(const char *f, ...) { (void)f; }
void thread_thaw() { }
