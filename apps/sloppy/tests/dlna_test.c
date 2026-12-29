/* The DLNA player (sloppy_net.c) with a pretend Rockbox beside it, which reads
 * a song the way the player's buffer does; dlna_phone.py is the phone, and
 * tells on stdin what a finger on the player does, and when the song may go on:
 * nothing here has to happen in time. run-dlna-test.sh. */
#undef assert
#include "../sloppy_net.c"

#define RATE 150                          /* bytes of a song for a millisecond */
void sl_log(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt); fputs("log ", stdout); vprintf(fmt, a); va_end(a); puts("");
}
static uint32_t crc(uint32_t c, const unsigned char *b, size_t n)
{
    for (c = ~c; n--; b++) { c ^= *b; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xedb88320u & -(c & 1)); }
    return ~c;
}
static char list[8][128];
static int n_list, at_list, fd = -1, id, volume = 50;
static bool playing, paused, own;
static bool held, hold_next;             /* the song stands still although it plays: now, from the next one's start */
static long long pos, len;
static uint32_t sum;
static bool open_song(void)
{
    char real[400], part[400];
    const char *path = list[at_list];
    if (fd >= 0) close(fd);
    snprintf(real, sizeof real, "%s%s", net_root(), path);
    id = 0;
    fd = open(real, O_RDONLY);
    if (fd < 0)
    {
        id = sl_stream_of(path);
        if (sl_stream_where(path, part, sizeof part)) { snprintf(real, sizeof real, "%s%s", net_root(), part); fd = open(real, O_RDONLY); }
    }
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) { printf("cannot %s\n", path); return false; }
    char word[96] = "";
    int was = id ? id : sl_stream_was(path);
    sl_stream_word(was, 0, word, sizeof word);
    len = id ? sl_stream_size(id, st.st_size) : st.st_size;
    pos = 0; sum = 0;
    printf("song %s %s \"%s\"\n", path, id ? "coming" : "here", word);
    return true;
}
static void stop(void)
{
    if (playing) puts("stopped");
    if (fd >= 0) close(fd);
    fd = -1;
    playing = paused = false;
}
static void play_on(int ms)
{
    static unsigned char b[RATE * 200];
    long long want = (long long)ms * RATE;
    while (want > 0)
    {
        long long room = id ? sl_stream_room(id, pos) : SL_STREAM_ALL;
        if (room == 0) { if (!sl_stream_starved(id, false)) { puts("given up"); stop(); } return; }
        if (id && !sl_stream_go(id, pos)) return;
        long long k = want < (long long)sizeof b ? want : (long long)sizeof b;
        if (room > 0 && k > room) k = room;
        ssize_t r = room == SL_STREAM_END ? 0 : pread(fd, b, (size_t)k, (off_t)pos);
        if (r <= 0)
        {
            printf("end %s %lld %08x\n", list[at_list], pos, sum);
            if (++at_list >= n_list || !open_song()) { stop(); return; }
            puts("gapless");
            if (hold_next) { hold_next = false; held = true; return; }
            continue;
        }
        sum = crc(sum, b, (size_t)r);
        pos += r;
        want -= r;
        if (id) len = sl_stream_size(id, len);
    }
}
int main(int argc, char **argv)
{
    char line[64];
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 2) return 2;
    sl_net_dlna_test_port = atoi(argv[1]);
    sl_net_follow_real = true;
    if (!sl_net_dlna_start("Test")) { puts("no start"); return 1; }
    puts("up");
    fcntl(0, F_SETFL, O_NONBLOCK);
    uint32_t was = net_ms();
    for (;;)
    {
        ssize_t r = read(0, line, sizeof line - 1);
        if (r == 0) break;
        for (ssize_t i = 0; i < r; i++) switch (line[i])
        {
            case 'o': stop(); own = true; break;          /* another song, of the player's own */
            case 'q': own = false; break;
            case 's': stop(); break;
            case 'p': paused = !paused; break;
            case 'h': held = true; break;
            case 'n': hold_next = true; held = false; break;
            case 'g': held = false; break;
            case 'u': net_card_held = true; dl_let_go(); stop(); puts("card away"); break;
            case 'b': net_card_held = false; break;
            case 'f': sl_net_test_full = true; puts("card full"); break;
            case 'r': sl_net_test_full = false; break;
        }
        struct sl_dlna_cmd c;
        while (sl_net_dlna_poll(&c)) switch (c.type)
        {
            case SL_DLNA_LOAD:
                if (!c.path[0]) { puts(c.value ? "sorry, full" : "sorry"); break; }
                own = false;
                stop();
                snprintf(list[0], sizeof list[0], "%s", c.path);
                n_list = 1; at_list = 0;
                playing = open_song();
                pos = c.value * RATE;
                if (c.value) printf("from %ld\n", c.value);
                break;
            case SL_DLNA_NEXT:
                if (!playing) break;
                n_list = at_list + 1;
                printf("next %s\n", c.path);
                if (n_list == 8) { memmove(list, list + 4, sizeof *list * 4); n_list -= 4; at_list -= 4; }
                if (c.path[0]) snprintf(list[n_list++], sizeof list[0], "%s", c.path);
                break;
            case SL_DLNA_PLAY: paused = false; break;
            case SL_DLNA_PAUSE: paused = playing; break;
            case SL_DLNA_STOP: stop(); break;
            case SL_DLNA_SEEK: pos = c.value * RATE; printf("seek %ld\n", c.value); break;
            case SL_DLNA_VOLUME: if (playing) { volume = (int)c.value; printf("volume %d\n", volume); } break;
        }
        uint32_t now = net_ms();
        if (playing && !paused && !held) play_on((int)(now - was));
        was = now;
        struct sl_dlna_state st = { .volume = volume, .other = own };
        if (playing)
        {
            st.playing = paused ? 2 : 1;
            st.elapsed_ms = (long)(pos / RATE);
            st.length_ms = (long)(len / RATE);
            st.no = (unsigned)strtoul(strstr(list[at_list], "/cast-") + 6, NULL, 10);
        }
        sl_net_dlna_report(&st);
        usleep(20000);
    }
    stop();
    sl_net_dlna_stop();
    puts("down");
    return 0;
}
