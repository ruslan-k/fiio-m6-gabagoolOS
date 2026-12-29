#!/bin/bash
# Host end-to-end test for full-library Audiobookshelf sync (sloppy_absjob.inc):
#   - Compiles sloppy_net.c + sloppy_libjob.c under ASan/UBSan (when available)
#   - Sign-in, multi-page library discovery (>1 page), Cyrillic author/title
#   - >1500 chapters in expanded item JSON (proves SL_ABS_LIST_MAX > 1500)
#   - HTTP 206 Range resume from an existing .part file
#   - metadata.json, cover.jpg, ch/<key>.txt, books.tsv (whole=true)
#   - Incremental pass 2 skips all unchanged books (0 audio re-downloads)
#   - Mirror deletion pass 3 removes deleted book dir & books.tsv entry
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
MOCK_PID=""
cleanup() {
    if [ -n "$MOCK_PID" ]; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    rm -rf "$TMP"
}
trap cleanup EXIT

mkdir -p "$TMP/inc" "$TMP/card/.rockbox/gabagool/abs" "$TMP/card/Audiobooks"
: > "$TMP/inc/config.h"

# Rewrite hardcoded card root to getenv("CARD") in copies (matching run-net-link-test.sh)
sed 's#"/data/mnt/sd_0"#getenv("CARD")#' "$ROOT/apps/sloppy/sloppy_net.c" > "$TMP/sloppy_net.c"

cat > "$TMP/abs_sync_mock.py" <<'PY'
import json
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

state_file = sys.argv[1]
ready_file = sys.argv[2]

TRACK_A1 = b"A1" * 2048  # 4096 bytes
TRACK_A2 = b"A2" * 3072  # 6144 bytes
TRACK_B1 = b"B1" * 2560  # 5120 bytes
TRACK_C1 = b"C1" * 1024  # 2048 bytes
TRACK_H1 = b"H1" * 2048  # 4096 bytes (book with >300MB declared size? see below)
# Valid minimal JPEG header + bytes (>100 bytes)
FAKE_JPG = b"\xff\xd8\xff\xe0\x00\x10JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00" + (b"\x42" * 128) + b"\xff\xd9"

BOOKS = {
    "b1": {
        "id": "b1",
        "title": "Война и мир",
        "author": "Толстой Лев",
        "narrator": "Диктор",
        "desc": "Роман.",
        "dur": 7200.0,
        "tracks": [
            ("101", "part1.mp3", ".mp3", TRACK_A1, 3600.0),
            ("102", "part2.mp3", ".mp3", TRACK_A2, 3600.0),
        ],
        "chapters": 3,
    },
    "b2": {
        "id": "b2",
        "title": "Big Chapters",
        "author": "Jane Doe",
        "narrator": "Reader",
        "desc": "Many chapters test.",
        "dur": 16000.0,
        "tracks": [
            ("201", "book.m4b", ".m4b", TRACK_B1, 16000.0),
        ],
        "chapters": 1600,
    },
    "b3": {
        "id": "b3",
        "title": "To Remove",
        "author": "Old Author",
        "narrator": "",
        "desc": "",
        "dur": 600.0,
        "tracks": [
            ("301", "only.mp3", ".mp3", TRACK_C1, 600.0),
        ],
        "chapters": 1,
    },
}

lock = threading.Lock()
stats = {
    "removed_b3": False,
    "range_hits": 0,
    "range_header": "",
    "file_gets": 0,
    "item_gets": 0,
    "lib_pages": [],
    "huge_mode": False,
    "transient_503": 0,
}

def active_ids():
    ids = ["b1", "b2"]
    if not stats["removed_b3"]:
        ids.append("b3")
    return ids

def book_size(b):
    return sum(len(t[3]) for t in b["tracks"])

def mini_json(b):
    sz = book_size(b)
    return {
        "id": b["id"],
        "libraryId": "lib1",
        "mediaType": "book",
        "media": {
            "metadata": {
                "title": b["title"],
                "authorName": b["author"],
                "narratorName": b["narrator"],
            },
            "numChapters": b["chapters"],
            "numTracks": len(b["tracks"]),
            "duration": b["dur"],
            "size": sz,
        },
        "size": sz,
    }

def expanded_json(b):
    sz = book_size(b)
    tracks = []
    audio_files = []
    off = 0.0
    for idx, (ino, fn, ext, blob, dur) in enumerate(b["tracks"], 1):
        t = {
            "index": idx,
            "startOffset": off,
            "duration": dur,
            "title": fn,
            "contentUrl": f"/api/items/{b['id']}/file/{ino}",
            "mimeType": "audio/mpeg",
            "metadata": {"filename": fn, "ext": ext, "size": len(blob)},
        }
        af = {
            "index": idx,
            "ino": ino,
            "metadata": {"filename": fn, "ext": ext, "size": len(blob)},
        }
        tracks.append(t)
        audio_files.append(af)
        off += dur
    chapters = [
        {"id": i, "start": i * 10.0, "end": (i + 1) * 10.0, "title": f"Ch {i + 1}"}
        for i in range(b["chapters"])
    ]
    return {
        "id": b["id"],
        "libraryId": "lib1",
        "mediaType": "book",
        "media": {
            "id": "m-" + b["id"],
            "metadata": {
                "title": b["title"],
                "authorName": b["author"],
                "narratorName": b["narrator"],
                "description": b["desc"],
            },
            "coverPath": "/cover.jpg",
            "duration": b["dur"],
            "size": sz,
            "chapters": chapters,
            "audioFiles": audio_files,
            "tracks": tracks,
        },
        "size": sz,
    }

class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def send_json(self, code, obj):
        raw = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_POST(self):
        p = urlparse(self.path).path
        ln = int(self.headers.get("Content-Length", "0"))
        if ln:
            self.rfile.read(ln)
        if p == "/login":
            self.send_json(200, {
                "user": {
                    "id": "u1",
                    "username": "tester",
                    "token": "tok-legacy",
                    "accessToken": "tok-access-123",
                    "refreshToken": "tok-refresh-123",
                    "mediaProgress": [],
                },
                "userDefaultLibraryId": "lib1",
                "serverSettings": {"version": "2.39.0"},
            })
            return
        if p == "/api/authorize":
            self.send_json(200, {
                "user": {"id": "u1", "username": "tester"},
                "serverSettings": {"version": "2.39.0"},
            })
            return
        self.send_response(404)
        self.end_headers()

    def do_GET(self):
        u = urlparse(self.path)
        p = u.path
        qs = parse_qs(u.query)
        if p == "/status":
            self.send_json(200, {"isInit": True, "serverVersion": "2.39.0"})
            return
        if p == "/__test/stats":
            with lock:
                self.send_json(200, stats)
            return
        if p == "/__test/remove_b3":
            with lock:
                stats["removed_b3"] = True
            self.send_json(200, {"ok": True})
            return
        if p == "/__test/reset_counts":
            with lock:
                stats["file_gets"] = 0
                stats["item_gets"] = 0
                stats["lib_pages"] = []
            self.send_json(200, {"ok": True})
            return
        if self.headers.get("Authorization") != "Bearer tok-access-123":
            self.send_response(401)
            self.end_headers()
            return
        if p == "/api/me":
            self.send_json(200, {"id": "u1", "username": "tester", "mediaProgress": []})
            return
        if p == "/api/libraries":
            self.send_json(200, {
                "libraries": [
                    {"id": "lib-pod", "name": "Podcasts", "mediaType": "podcast"},
                    {"id": "lib1", "name": "Audiobooks", "mediaType": "book"},
                ]
            })
            return
        if p == "/api/libraries/lib1/items":
            page = int(qs.get("page", ["0"])[0])
            with lock:
                ids = active_ids()
                stats["lib_pages"].append(page)
            # Force multi-page pagination: page 0 returns 2 items, page 1 returns the rest
            if page == 0:
                slice_ids = ids[:2]
            elif page == 1:
                slice_ids = ids[2:]
            else:
                slice_ids = []
            self.send_json(200, {
                "results": [mini_json(BOOKS[i]) for i in slice_ids],
                "total": len(ids),
                "limit": 100,
                "page": page,
            })
            return
        if p.startswith("/api/items/") and p.endswith("/cover"):
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(FAKE_JPG)))
            self.end_headers()
            self.wfile.write(FAKE_JPG)
            return
        if p.startswith("/api/items/") and "/file/" in p:
            parts = p.split("/")
            bid, ino = parts[3], parts[5]
            b = BOOKS.get(bid)
            if not b:
                self.send_response(404)
                self.end_headers()
                return
            blob = None
            for t in b["tracks"]:
                if t[0] == ino:
                    blob = t[3]
                    break
            if blob is None:
                self.send_response(404)
                self.end_headers()
                return
            with lock:
                stats["file_gets"] += 1
                if bid == "b1" and ino == "102" and stats["transient_503"] == 0:
                    stats["transient_503"] = 1
                    inject_503 = True
                else:
                    inject_503 = False
            if inject_503:
                self.send_response(503)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Content-Length", "16")
                self.end_headers()
                self.wfile.write(b"restarting webd\n")
                return
            rng = self.headers.get("Range", "")
            if rng.startswith("bytes="):
                start = int(rng[6:].split("-")[0])
                with lock:
                    stats["range_hits"] += 1
                    stats["range_header"] = rng
                sub = blob[start:]
                self.send_response(206)
                self.send_header("Content-Type", "audio/mpeg")
                self.send_header("Content-Range", f"bytes {start}-{len(blob)-1}/{len(blob)}")
                self.send_header("Content-Length", str(len(sub)))
                self.end_headers()
                self.wfile.write(sub)
                return
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.send_header("Content-Length", str(len(blob)))
            self.end_headers()
            self.wfile.write(blob)
            return
        if p.startswith("/api/items/"):
            bid = p.split("/")[3]
            with lock:
                stats["item_gets"] += 1
                exists = bid in active_ids()
            if not exists:
                self.send_response(404)
                self.end_headers()
                return
            self.send_json(200, expanded_json(BOOKS[bid]))
            return
        if p.startswith("/api/me/progress/"):
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(404)
        self.end_headers()

srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
port = srv.server_address[1]
with open(ready_file, "w") as f:
    f.write(str(port))
srv.serve_forever()
PY

cat > "$TMP/abs_sync_test.c" <<'EOF'
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sloppy_net.h"
#include "sloppy_abs.h"

void sl_log(const char *fmt, ...) { (void)fmt; }
unsigned char *sl_art_rgb_load(const void *buf, int len, int *w, int *h)
{ (void)buf; (void)len; (void)w; (void)h; return NULL; }
void sl_art_rgb_free(unsigned char *p) { free(p); }

static uint32_t test_fnv(const char *s)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        h = (h ^ *p) * 16777619u;
    return h;
}

static void wait_abs_idle(void)
{
    for (int i = 0; i < 400; i++)
    {
        if (!sl_abs_busy()) return;
        usleep(20000);
    }
    fprintf(stderr, "TIMEOUT waiting for abs idle\n");
    exit(1);
}

static void wait_sync_done(struct sl_abs_sync_status *out)
{
    for (int i = 0; i < 600; i++)
    {
        sl_abs_sync_status(out);
        if (!out->running) return;
        usleep(20000);
    }
    fprintf(stderr, "TIMEOUT waiting for abs sync done\n");
    exit(1);
}

struct ctl_buf { char *buf; size_t cap, len; };
static bool ctl_sink(void *ctx, const char *data, size_t n)
{
    struct ctl_buf *c = ctx;
    if (c->len + n >= c->cap) n = c->cap - 1 - c->len;
    if (n) { memcpy(c->buf + c->len, data, n); c->len += n; c->buf[c->len] = '\0'; }
    return true;
}
static void http_ctl(int port, const char *path, char *buf, size_t cap)
{
    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%d%s", port, path);
    buf[0] = '\0';
    struct ctl_buf cb = { buf, cap, 0 };
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = "GET"; r.url = url; r.ua = SL_ABS_UA; r.timeout_ms = 5000;
    r.sink = ctl_sink; r.ctx = &cb;
    int code = sl_net_http_req(&r);
    assert(code == 200);
}

static int count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int n = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) if (line[0]) n++;
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    int port = atoi(argv[1]);
    assert(port > 0);

    const char *card = getenv("SL_NET_ROOT");
    assert(card && card[0]);

    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", port);

    /* Sign in */
    sl_abs_idle_ms = 200;
    sl_abs_online(true);
    assert(sl_abs_signin(url, "tester", "secret", true));
    for (int i = 0; i < 400; i++)
    {
        struct sl_abs_status as;
        sl_abs_status(&as);
        if (as.test_seq > 0) break;
        usleep(10000);
    }
    wait_abs_idle();
    struct sl_abs_server srv;
    assert(sl_abs_server(&srv));

    /* Configure sync: /Audiobooks, mirror deletions ON */
    struct sl_abs_sync_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.mode = SL_ABS_SYNC_OFF;
    cfg.delete_missing = true;
    snprintf(cfg.dest, sizeof cfg.dest, "/Audiobooks");
    assert(sl_abs_sync_cfg_set(&cfg));

    /* Pre-seed partial file for b1 track 1 (1000 bytes) to prove HTTP 206 resume */
    char pdir[512], pfile[600];
    snprintf(pdir, sizeof pdir, "%s/Audiobooks/Толстой Лев/Война и мир", card);
    assert(mkdir(pdir, 0777) == 0 || 1);
    char parent[512];
    snprintf(parent, sizeof parent, "%s/Audiobooks/Толстой Лев", card);
    assert(mkdir(parent, 0777) == 0 || 1);
    assert(mkdir(pdir, 0777) == 0 || 1);
    snprintf(pfile, sizeof pfile, "%s/01 part1.mp3.part", pdir);
    FILE *pf = fopen(pfile, "wb");
    assert(pf);
    for (int i = 0; i < 500; i++) assert(fwrite("A1", 1, 2, pf) == 2);
    fclose(pf);

    /* Pass 1: full library sync (multi-page: page 0 + page 1) */
    assert(sl_abs_sync_start());
    struct sl_abs_sync_status st;
    usleep(50000);
    wait_sync_done(&st);
    fprintf(stderr, "PASS1: books=%d/%d dl=%d skip=%d del=%d err=%d msg='%s'\n",
            st.done_books, st.total_books, st.downloaded, st.skipped, st.deleted, st.errors, st.msg);
    assert(st.total_books == 3 && st.done_books == 3 && st.downloaded == 3 && st.skipped == 0 && st.errors == 0);

    /* Verify resumed file exact content & size, metadata.json, cover.jpg */
    char full[600];
    struct stat sb;
    snprintf(full, sizeof full, "%s/01 part1.mp3", pdir);
    assert(stat(full, &sb) == 0 && sb.st_size == 4096);
    snprintf(full, sizeof full, "%s/02 part2.mp3", pdir);
    assert(stat(full, &sb) == 0 && sb.st_size == 6144);
    snprintf(full, sizeof full, "%s/metadata.json", pdir);
    assert(stat(full, &sb) == 0 && sb.st_size > 10);
    snprintf(full, sizeof full, "%s/cover.jpg", pdir);
    assert(stat(full, &sb) == 0 && sb.st_size > 100);
    snprintf(full, sizeof full, "%s/01 part1.mp3.part", pdir);
    assert(stat(full, &sb) != 0);
    snprintf(full, sizeof full, "%s/.ab_durations.tsv", pdir);
    assert(stat(full, &sb) == 0 && sb.st_size > 10);
    {
        FILE *df = fopen(full, "r");
        assert(df != NULL);
        char dbuf[512] = "";
        size_t dr = fread(dbuf, 1, sizeof dbuf - 1, df);
        fclose(df);
        dbuf[dr] = '\0';
        assert(strncmp(dbuf, "ABDUR1\n", 7) == 0);
        assert(strstr(dbuf, "01 part1.mp3\t3600000\n") != NULL);
        assert(strstr(dbuf, "02 part2.mp3\t3600000\n") != NULL);
    }

    /* Verify >1500 chapters stored cleanly for b2 */
    char ch_path[600];
    snprintf(ch_path, sizeof ch_path, "%s/.rockbox/gabagool/abs/ch/%08x.txt", card, (unsigned)test_fnv("b2/"));
    int nch = count_lines(ch_path);
    fprintf(stderr, "b2 chapters written: %d\n", nch);
    assert(nch == 1600);

    /* Verify books.tsv records */
    struct sl_abs_book bk;
    assert(sl_abs_book("b1", "", &bk) && bk.whole && bk.files == 2 && bk.size == 10240);
    assert(sl_abs_book("b2", "", &bk) && bk.whole && bk.files == 1 && bk.size == 5120);
    assert(sl_abs_book("b3", "", &bk) && bk.whole && bk.files == 1 && bk.size == 2048);

    char ctl[1024];
    http_ctl(port, "/__test/stats", ctl, sizeof ctl);
    fprintf(stderr, "STATS1: %s\n", ctl);
    assert(strstr(ctl, "\"range_hits\": 1") != NULL);
    assert(strstr(ctl, "\"range_header\": \"bytes=1000-\"") != NULL);
    assert(strstr(ctl, "\"lib_pages\": [0, 1]") != NULL);
    assert(strstr(ctl, "\"transient_503\": 1") != NULL);

    /* Pass 2: incremental skip (0 item gets, 0 file gets) */
    http_ctl(port, "/__test/reset_counts", ctl, sizeof ctl);
    assert(sl_abs_sync_start());
    usleep(50000);
    wait_sync_done(&st);
    fprintf(stderr, "PASS2: books=%d/%d dl=%d skip=%d del=%d err=%d msg='%s'\n",
            st.done_books, st.total_books, st.downloaded, st.skipped, st.deleted, st.errors, st.msg);
    assert(st.total_books == 3 && st.downloaded == 0 && st.skipped == 3 && st.deleted == 0 && st.errors == 0);
    http_ctl(port, "/__test/stats", ctl, sizeof ctl);
    fprintf(stderr, "STATS2: %s\n", ctl);
    assert(strstr(ctl, "\"file_gets\": 0") != NULL);
    assert(strstr(ctl, "\"item_gets\": 0") != NULL);

    /* Pass 3: remove b3 on server -> mirror deletion removes local folder & books.tsv entry */
    http_ctl(port, "/__test/remove_b3", ctl, sizeof ctl);
    http_ctl(port, "/__test/reset_counts", ctl, sizeof ctl);
    assert(sl_abs_sync_start());
    usleep(50000);
    wait_sync_done(&st);
    fprintf(stderr, "PASS3: books=%d/%d dl=%d skip=%d del=%d err=%d msg='%s'\n",
            st.done_books, st.total_books, st.downloaded, st.skipped, st.deleted, st.errors, st.msg);
    assert(st.total_books == 2 && st.downloaded == 0 && st.skipped == 2 && st.deleted == 1 && st.errors == 0);
    assert(!sl_abs_book("b3", "", &bk));
    assert(sl_abs_book("b1", "", &bk) && bk.whole);
    assert(sl_abs_book("b2", "", &bk) && bk.whole);
    snprintf(full, sizeof full, "%s/Audiobooks/Old Author/To Remove", card);
    assert(stat(full, &sb) != 0);

    sl_abs_test_forget();
    printf("abs sync host test OK\n");
    return 0;
}
EOF

if [ "$(uname)" = "Darwin" ]; then
    UNDEF="-Wl,-undefined,dynamic_lookup"
else
    UNDEF="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy"
fi
CFLAGS_EXTRA="${CFLAGS:-}"
if [ -z "$CFLAGS_EXTRA" ]; then
    CFLAGS_EXTRA="-fsanitize=address,undefined"
fi

${CC:-cc} -std=gnu99 -g -O1 -w $CFLAGS_EXTRA -DSLOPPY_NET_TEST \
    -I"$TMP/inc" -I"$ROOT/apps/sloppy" \
    "$TMP/abs_sync_test.c" \
    "$TMP/sloppy_net.c" \
    "$ROOT/apps/sloppy/sloppy_libjob.c" \
    -o "$TMP/abs_sync_test" $UNDEF -lpthread -lm -ldl

python3 "$TMP/abs_sync_mock.py" "$TMP/mock.state" "$TMP/mock.port" &
MOCK_PID=$!
for _ in $(seq 1 100); do
    [ -s "$TMP/mock.port" ] && break
    sleep 0.05
done
PORT="$(cat "$TMP/mock.port")"
SL_NET_ROOT="$TMP/card" "$TMP/abs_sync_test" "$PORT"
