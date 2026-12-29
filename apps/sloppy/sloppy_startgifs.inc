/* GabagoolOS: the start GIFs it comes with. GPLv2+. A release carries them in .rockbox/start-gifs; each is copied
 * once into your picture folder (SL_PIC_FOLDER; those an early 1.6.6 put into /Bootlogo stay and count as there), a
 * piece at a time after a start. What was dealt with is listed in
 * .rockbox/gabagool/start-gifs.txt, "<size> <name>" a line (0: the owner had a file of that name, left alone), so
 * one that is deleted stays deleted. They never count as "the first picture in the folder": only chosen by name
 * does one show, and until then the built-in poster, or the owner's own picture, does. */
#include <sys/statvfs.h>
static const char *sg_from = ROCKBOX_DIR "/start-gifs";
#define SG_LIST  ROCKBOX_DIR "/gabagool/start-gifs.txt"
#define SG_PIECE (64 * 1024)             /* copied a tick */
#define SG_SPARE (32ll << 20)            /* left free on the card: with less, they wait for a later start */
static long long sg_free_fake = -1;      /* the tests' */
static struct { lv_timer_t *timer; char name[sizeof global_settings.sloppy_bootlogo]; long long size, at; int put; } sg;

static long long sg_free(void)
{
    if (sg_free_fake >= 0) return sg_free_fake;
    struct statvfs v;
    const char *root = sl_net_card_root();
    if (!root || statvfs(root[0] ? root : "/", &v)) return 0;
    return (long long)v.f_bavail * (long long)v.f_frsize;
}
static long long sg_size(const char *path)     /* -1: no such file */
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    long long n = lseek(fd, 0, SEEK_END);
    close(fd);
    return n;
}
static void sg_read(char *list, size_t n)
{
    int fd = open(SG_LIST, O_RDONLY);
    ssize_t r = fd >= 0 ? read(fd, list, n - 1) : 0;
    if (fd >= 0) close(fd);
    list[r > 0 ? r : 0] = 0;
}
/* is name in the list, with this size (-1: with any)? */
static bool sg_listed(const char *list, const char *name, long long size)
{
    size_t n = strlen(name);
    for (const char *l = list; *l;)
    {
        char *end;
        long long was = strtoll(l, &end, 10);
        size_t len = strcspn(l, "\n");
        if (end > l && *end == ' ' && (size_t)(l + len - end - 1) == n && !strncasecmp(end + 1, name, n) && (size < 0 || was == size)) return true;
        l += len + (l[len] == '\n');
    }
    return false;
}
/* A file of either folder that is one of these: as it was put there, or as this release carries it (the list may be
 * gone, or not written yet). The owner's own file of the same name has another size. */
static bool sg_ours(const char *list, const char *name, long long size)
{
    const char *x = strrchr(name, '.');
    if (!x || strcasecmp(x, ".gif") || size <= 0) return false;
    if (sg_listed(list, name, size)) return true;
    char p[MAX_PATH];
    return snprintf(p, sizeof p, "%s/%s", sg_from, name) < (int)sizeof p && sg_size(p) == size;
}
static bool sg_note(const char *name, long long size)
{
    char l[sizeof sg.name + 32];
    int n = snprintf(l, sizeof l, "%lld %s\n", size, name);
    mkdir(ROCKBOX_DIR "/gabagool");
    int fd = open(SG_LIST, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) return false;
    bool ok = write(fd, l, (size_t)n) == n;
    fsync(fd);
    return close(fd) == 0 && ok;
}
static void sg_path(char *b, size_t n, const char *name) { snprintf(b, n, "%s/" SL_PIC_FOLDER "/%s", bootlogo_root, name); }
/* the next one to copy, in sg; false: none is left, or it can't be now */
static bool sg_next(void)
{
    static char list[4096];
    char p[MAX_PATH];
    sg_read(list, sizeof list);
    DIR *d = opendir(sg_from);
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while (!found && (e = readdir(d)))
    {
        const char *x = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !x || strcasecmp(x, ".gif") || strlen(e->d_name) >= sizeof sg.name) continue;
        struct dirinfo info = dir_get_info(d, e);
        if ((info.attribute & ATTR_DIRECTORY) || info.size <= 0 || sg_listed(list, e->d_name, -1)) continue;
        sg_path(p, sizeof p, e->d_name);
        long long there = sg_size(p);
        if (there < 0)                   /* from 1.6.6, and its list lost */
        {
            snprintf(p, sizeof p, "%s/Bootlogo/%s", bootlogo_root, e->d_name);
            if (sg_size(p) == (long long)info.size) there = (long long)info.size;
        }
        if (there >= 0)
        {   /* there already: ours from before the list, or the owner's, which stays as it is */
            if (!sg_note(e->d_name, there == (long long)info.size ? there : 0)) break;
            continue;
        }
        strlcpy(sg.name, e->d_name, sizeof sg.name);
        sg.size = (long long)info.size;
        sg.at = 0;
        found = true;
    }
    closedir(d);
    if (found && sg_free() < sg.size + SG_SPARE)
    {
        sl_log("start GIFs: too little room on the card, left for another start");
        return false;
    }
    return found;
}
static void sg_tick(lv_timer_t *t)
{
    static bool going;
    char from[MAX_PATH], tmp[MAX_PATH], to[MAX_PATH];
    sg_path(tmp, sizeof tmp, ".new-start-gif");
    if (!going)
    {
        if (!(going = sg_next()))
        {
            if (sg.put) sl_log("start GIFs: %d put into " SL_PIC_FOLDER, sg.put);
            sg.put = 0;
            sg.timer = NULL;
            lv_timer_delete(t);
            return;
        }
        sg_path(to, sizeof to, "");
        to[strlen(to) - 1] = 0;
        mkdir(to);
        remove(tmp);
    }
    /* a piece, with nothing left open after it: the card can go to a computer at any time */
    snprintf(from, sizeof from, "%s/%s", sg_from, sg.name);
    char *b = malloc(SG_PIECE);
    int in = b ? open(from, O_RDONLY) : -1, out = in >= 0 ? open(tmp, O_WRONLY | O_CREAT | O_APPEND, 0666) : -1;
    size_t want = (size_t)LV_MIN(sg.size - sg.at, SG_PIECE);
    bool ok = out >= 0 && lseek(out, 0, SEEK_END) == sg.at && lseek(in, sg.at, SEEK_SET) == sg.at &&
              read(in, b, want) == (ssize_t)want && write(out, b, want) == (ssize_t)want;
    sg.at += (long long)want;
    bool whole = sg.at == sg.size;
    if (ok && whole) fsync(out);
    if (in >= 0) close(in);
    if (out >= 0 && close(out) != 0) ok = false;
    free(b);
    if (ok && !whole) return;
    going = false;
    if (ok)
    {
        sg_path(to, sizeof to, sg.name);
        ok = sg_size(to) < 0 && rename(tmp, to) == 0;   /* before the list: cut between the two, it is known by its size */
        if (ok) { sg.put++; ok = sg_note(sg.name, sg.size); }
    }
    if (!ok)
    {
        sl_log("start GIFs: %s could not be copied, left for another start", sg.name);
        remove(tmp);
        sg.timer = NULL;
        lv_timer_delete(t);
    }
}
static void sg_start(void) { if (!sl_trouble_start && !sg.timer) sg.timer = lv_timer_create(sg_tick, 40, NULL); }
static void sg_start_tick(lv_timer_t *t) { (void)t; sg_start(); }
