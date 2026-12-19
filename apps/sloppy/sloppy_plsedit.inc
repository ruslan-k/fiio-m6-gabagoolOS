/* edit a playlist */
/* Saved at once, the file kept as it was written: its UTF-8 mark and #EXTM3U
 * head, line ends, each song's #EXTINF lines, and songs the library doesn't
 * know. Rows come PE_SHOW at a time; a move stays among those shown. */
#define PE_BYTES (1024 * 1024)
#define PE_SHOW 200
static struct
{
    struct sdl d;
    char *text, path[MAX_PATH], dir[MAX_PATH];
    int len, head, tail;                 /* the bytes before the first song's lines; from the end of the last */
    int *at, *end, *track, n, shown;     /* each song: its lines in text, its library song or -1 */
    bool crlf, changed;
    lv_obj_t *more;
} pe;
static void pe_free(void)
{
    free(pe.text); free(pe.at); free(pe.end); free(pe.track); free(pe.d.rows);
    pe.text = NULL; pe.at = pe.end = pe.track = NULL; pe.d.rows = NULL;
    pe.n = pe.shown = 0;
}
/* the file in memory, its songs found; false when it can't be (too big, or
 * more songs than a playlist page holds) */
static bool pe_read(const char *path)
{
    pe_free();
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    off_t size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || size > PE_BYTES || lseek(fd, 0, SEEK_SET) != 0) { close(fd); return false; }
    pe.text = malloc((size_t)size + 1);
    pe.at = malloc(PLS_MAX * sizeof *pe.at);
    pe.end = malloc(PLS_MAX * sizeof *pe.end);
    pe.track = malloc(PLS_MAX * sizeof *pe.track);
    pe.d.rows = malloc(PE_SHOW * 26 * sizeof *pe.d.rows);   /* PLS_MAX shown at most */
    bool ok = pe.text && pe.at && pe.end && pe.track && pe.d.rows && read(fd, pe.text, (size_t)size) == size;
    close(fd);
    if (!ok) { pe_free(); return false; }
    pe.text[size] = '\0';
    pe.len = (int)size;
    strlcpy(pe.path, path, sizeof pe.path);
    strlcpy(pe.dir, path, sizeof pe.dir);
    char *slash = strrchr(pe.dir, '/');
    if (slash) *slash = '\0';
    pe.crlf = false;
    pe.head = pe.tail = 0;
    int p = (unsigned char)pe.text[0] == 0xef && (unsigned char)pe.text[1] == 0xbb && (unsigned char)pe.text[2] == 0xbf ? 3 : 0;
    int lines = -1;                      /* where this song's own lines (#EXTINF) began */
    char line[MAX_PATH], full[MAX_PATH];
    while (p < pe.len)
    {
        int ls = p;
        while (p < pe.len && pe.text[p] != '\n') p++;
        int le = p;
        if (p < pe.len) p++;
        if (le > ls && pe.text[le - 1] == '\r') { le--; pe.crlf = true; }
        int s = ls;
        while (s < le && (pe.text[s] == ' ' || pe.text[s] == '\t')) s++;
        if (s == le) continue;
        if (pe.text[s] == '#')
        {
            if (!pe.n && lines < 0 && (!strncasecmp(pe.text + s, "#EXTM3U", 7) || !strncasecmp(pe.text + s, "#PLAYLIST", 9)))
                continue;                /* the file's own head */
            if (lines < 0) lines = ls;
            continue;
        }
        if (pe.n == PLS_MAX) { pe_free(); return false; }
        if (!pe.n) pe.head = lines >= 0 ? lines : ls;
        pe.at[pe.n] = lines >= 0 ? lines : ls;
        pe.end[pe.n] = le;
        size_t k = (size_t)(le - s) < sizeof line - 1 ? (size_t)(le - s) : sizeof line - 1;
        memcpy(line, pe.text + s, k);
        line[k] = '\0';
        pls_line_path(pe.dir, line, full, sizeof full);
        pe.track[pe.n++] = sl_lib_find_path(full);
        pe.tail = p;
        lines = -1;
    }
    if (!pe.n) pe.head = pe.tail = pe.len;
    return true;
}
/* written whole beside it, then put in its place */
static bool pe_write(void)
{
    char tmp[MAX_PATH + 8];
    snprintf(tmp, sizeof tmp, "%s.new", pe.path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    const char *nl = pe.crlf ? "\r\n" : "\n";
    int nll = pe.crlf ? 2 : 1;
    bool ok = write(fd, pe.text, pe.head) == pe.head;
    for (int i = 0; ok && i < pe.n; i++)
        ok = write(fd, pe.text + pe.at[i], pe.end[i] - pe.at[i]) == pe.end[i] - pe.at[i] && write(fd, nl, nll) == nll;
    if (ok && pe.tail < pe.len) ok = write(fd, pe.text + pe.tail, pe.len - pe.tail) == pe.len - pe.tail;
    if (close(fd) < 0) ok = false;
    if (!ok || rename(tmp, pe.path) < 0) { remove(tmp); return false; }
    pe.changed = true;
    return true;
}
static void pe_fill(void);
static void pe_move(struct sdl *d, int a, int b)
{
    (void)d;
    if (a < 0 || a >= pe.n || b < 0 || b >= pe.n || a == b) return;
    int at = pe.at[a], end = pe.end[a], t = pe.track[a];
    int from = a < b ? a + 1 : b, to = a < b ? a : b + 1, k = a < b ? b - a : a - b;
    memmove(&pe.at[to], &pe.at[from], (size_t)k * sizeof *pe.at);
    memmove(&pe.end[to], &pe.end[from], (size_t)k * sizeof *pe.end);
    memmove(&pe.track[to], &pe.track[from], (size_t)k * sizeof *pe.track);
    pe.at[b] = at; pe.end[b] = end; pe.track[b] = t;
    if (!pe_write()) toast_warn("Could not save the playlist");
}
static void pe_remove_cb(lv_event_t *e)
{
    lv_obj_t *r = lv_obj_get_parent(lv_event_get_current_target(e));
    if (pe.d.drag) return;
    int i = 0;
    while (i < pe.d.n && pe.d.rows[i] != r) i++;
    if (i == pe.d.n) return;
    int k = pe.n - i - 1;
    memmove(&pe.at[i], &pe.at[i + 1], (size_t)k * sizeof *pe.at);
    memmove(&pe.end[i], &pe.end[i + 1], (size_t)k * sizeof *pe.end);
    memmove(&pe.track[i], &pe.track[i + 1], (size_t)k * sizeof *pe.track);
    pe.n--;
    if (pe.shown > pe.n) pe.shown = pe.n;
    if (!pe_write()) toast_warn("Could not save the playlist");
    pe_fill();
}
static void pe_row(int i)
{
    int h = pe.d.row_h, lw = SET_INNER - SL_INSET - 52 - 48 - 2 * SL_SP_S;
    lv_obj_t *r = pe.d.rows[pe.d.n++] = set_row_box(pe.d.in, h);
    int t = pe.track[i];
    char name[MAX_PATH];
    if (t < 0)
    {
        int s = pe.end[i];
        while (s > pe.at[i] && pe.text[s - 1] != '\n' && pe.text[s - 1] != '/' && pe.text[s - 1] != '\\') s--;
        size_t k = (size_t)(pe.end[i] - s) < sizeof name - 1 ? (size_t)(pe.end[i] - s) : sizeof name - 1;
        memcpy(name, pe.text + s, k);
        name[k] = '\0';
    }
    int lh = lv_font_get_line_height(&ss_semibold_21), lh2 = lv_font_get_line_height(&ss_regular_18);
    lv_obj_t *a = text(r, t >= 0 ? sl_lib.tracks[t].title : name, &ss_semibold_21, C_TEXT);
    lv_obj_set_width(a, lw);
    label_lines(a, 1);                   /* a long title cut, not wrapped over its artist */
    set_align(a);
    set_place(a, SL_INSET, (h - lh - lh2) / 2, lw);
    lv_obj_t *b = text(r, t >= 0 ? sl_track_artist(t) : sl_tr("Not in your library"), &ss_regular_18, C_SUB);
    lv_obj_set_width(b, lw);
    label_lines(b, 1);
    set_align(b);
    set_place(b, SL_INSET, (h - lh - lh2) / 2 + lh, lw);
    lv_obj_t *x = icon_btn(r, LV_SYMBOL_CLOSE, 48, pe_remove_cb, NULL);
    sl_align(x, LV_ALIGN_RIGHT_MID, -52, 0);
    sdl_handle(r, &pe.d);
    set_sep(pe.d.in, r, SL_INSET);
}
static void pe_fill(void)
{
    sdl_clean(&pe.d);
    pe.d.n = 0;
    for (int i = 0; i < pe.shown; i++) pe_row(i);
    if (pe.more) lv_obj_update_flag(pe.more, LV_OBJ_FLAG_HIDDEN, pe.shown >= pe.n);
}
static void pe_more_cb(lv_event_t *e)
{
    (void)e;
    if (pe.d.drag) return;
    pe.shown = pe.shown + PE_SHOW < pe.n ? pe.shown + PE_SHOW : pe.n;
    pe_fill();
}
/* back on the playlist's page: drawn again from the file, where it was */
static void pe_redo_async(void *u)
{
    (void)u;
    if (!npages || pages[npages - 1] != pls_page_obj) return;
    lv_obj_t *old = pls_page_obj;
    char path[MAX_PATH];
    strlcpy(path, pls_path, sizeof path);
    lv_obj_t *p = pls_page_build(path);
    if (!p) { pls_back_to_list(); return; }  /* every song taken out */
    pages[npages - 1] = p;
    lv_obj_move_foreground(p);
    if (mini) lv_obj_move_foreground(mini);
    lv_obj_delete(old);
}
static void pe_gone(lv_event_t *e)
{
    (void)e;
    sdl_gone(&pe.d);
    pe_free();
    pe.more = NULL;
    if (pe.changed) lv_async_call(pe_redo_async, NULL);
    pe.changed = false;
}
static void pls_edit_page(lv_event_t *e)
{
    (void)e;
    if (!pe_read(pls_path)) { toast_warn("This playlist is too long to edit here"); return; }
    lv_obj_t *p, *body = page_new(pls_name, &p);
    lv_obj_add_event_cb(p, pe_gone, LV_EVENT_DELETE, NULL);
    opt_note(body, "Drag a song by its handle to move it. The cross takes it out of the playlist, not off the card. Changes are saved as you make them.");
    pe.d.body = body;
    pe.d.row_h = LV_MAX(SET_ROW_H, lv_font_get_line_height(&ss_semibold_21) + lv_font_get_line_height(&ss_regular_18) + 2 * SET_PAD_V);
    pe.d.drag = NULL;
    pe.d.moved = pe_move;
    pe.d.fill = pe_fill;
    pe.changed = false;
    pe.d.in = set_group(body, "SONGS");
    pe.shown = pe.n < PE_SHOW ? pe.n : PE_SHOW;
    pe.more = set_group(body, NULL);
    set_action(pe.more, LV_SYMBOL_DOWN, 0x66738a, "Show more songs", NULL, pe_more_cb, NULL);
    pe_fill();
    page_push(p);
}
