#!/bin/sh
# Host test for the PICO-8 core (femto8 + z8lua + pxa + GabagoolOS glue).
# Runs plain -O2 and ASan/UBSan. Optional arg: path to Celeste.p8.png.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
p8="$repo/apps/sloppy/pico8"
celeste="${1:-}"
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-p8.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

# Minimal Rockbox stubs for p8_glue.c (POSIX open/read/write/close/rename/remove)
cat > "$work/system.h" <<'EOF'
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAX_PATH 260
EOF
cat > "$work/file.h" <<'EOF'
#pragma once
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
EOF
cat > "$work/string-extra.h" <<'EOF'
#pragma once
#include <string.h>
static inline size_t rb_strlcpy(char *d, const char *s, size_t n) {
    if (!n) return strlen(s);
    size_t l = strlen(s);
    size_t c = l < n - 1 ? l : n - 1;
    memcpy(d, s, c);
    d[c] = '\0';
    return l;
}
#ifndef strlcpy
#define strlcpy rb_strlcpy
#endif
EOF

# Minimal LVGL stub so we can decode .p8.png carts with LVGL's exact lodepng.c
cat > "$work/lv_stub.h" <<'EOF'
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define LV_USE_LODEPNG 1
#define LV_STDDEF_INCLUDE <stddef.h>
#define LV_ATTRIBUTE_EXTERN_DATA
#define LV_MEMSET memset
#define LV_MEMCPY memcpy
#define lv_memset memset
#define lv_memcpy memcpy
#define LV_ASSERT_MALLOC(x) do { (void)(x); } while (0)
#define LV_COLOR_FORMAT_ARGB8888 1
#define LODEPNG_NO_COMPILE_DISK
#define LODEPNG_NO_COMPILE_ANCILLARY_CHUNKS
#define LODEPNG_NO_COMPILE_ERROR_TEXT
#define LODEPNG_NO_COMPILE_CPP
#define LODEPNG_NO_COMPILE_ALLOCATORS
typedef struct {
    uint8_t *data;
    uint32_t data_size;
} lv_draw_buf_t;
typedef struct { int image_cache_draw_buf_handlers; } lv_global_stub_t;
static lv_global_stub_t lv_global_stub_val;
static inline lv_global_stub_t *LV_GLOBAL_DEFAULT(void) { return &lv_global_stub_val; }
static inline void *lv_malloc(size_t s) { return malloc(s); }
static inline void *lv_realloc(void *p, size_t s) { return realloc(p, s); }
static inline void lv_free(void *p) { free(p); }
static inline lv_draw_buf_t *lv_draw_buf_create_ex(const void *h, uint32_t w, uint32_t ht, int cf, uint32_t stride) {
    (void)h; (void)cf;
    lv_draw_buf_t *db = (lv_draw_buf_t *)calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->data_size = stride * ht;
    db->data = (uint8_t *)calloc(1, db->data_size ? db->data_size : 1);
    (void)w;
    if (!db->data) { free(db); return NULL; }
    return db;
}
static inline lv_draw_buf_t *lv_draw_buf_create_user(const void *h, uint32_t w, uint32_t ht, int cf, uint32_t stride) {
    return lv_draw_buf_create_ex(h, w, ht, cf, stride);
}
static inline void lv_draw_buf_destroy(lv_draw_buf_t *db) {
    if (!db) return;
    free(db->data);
    free(db);
}
EOF
sed 's|../../../lvgl.h|lv_stub.h|g' "$repo/lib/lvgl/src/libs/lodepng/lodepng.h" > "$work/lodepng.h"
sed -e 's|../../../lvgl.h|lv_stub.h|g' -e '/\.\.\/\.\.\/core\/lv_global\.h/d' \
    "$repo/lib/lvgl/src/libs/lodepng/lodepng.c" > "$work/lodepng_test.c"

core=$(find "$p8" -name '*.c' | sort)
build() {
    mkdir -p "$work/$1"
    for c in $core; do
        o="$work/$1/$(echo "${c#$p8/}" | tr / _).o"
        ${CC:-cc} -std=gnu99 -D_GNU_SOURCE $2 -I"$work" -I"$p8" -I"$p8/lua" -I"$p8/data" -I"$p8/lexaloffle" -c "$c" -o "$o"
    done
    ${CC:-cc} -std=gnu99 -D_GNU_SOURCE $2 -I"$work" -I"$p8" -I"$test_dir" -c "$test_dir/p8_test.c" -o "$work/$1/test.o"
    ${CC:-cc} $2 "$work/$1"/*.o -lm -o "$work/$1/p8-test"
}

build plain "-O2 -g"
mkdir -p "$work/card"
"$work/plain/p8-test" "$work/card" "$celeste"

build san "-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
mkdir -p "$work/card-san"
ASAN_OPTIONS=detect_leaks=0 "$work/san/p8-test" "$work/card-san" "$celeste" >/dev/null
echo "PASS: PICO-8 core under ASan + UBSan"
