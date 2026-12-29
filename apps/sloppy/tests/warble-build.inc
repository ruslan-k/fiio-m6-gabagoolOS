# Rockbox's own warble player, built for the R1's config on a Mac with a
# stand-in SDL. Read in (.) by the tests that run the real codecs, with
# $repo, $work, $san (the sanitizer flags or nothing) and $conf (configure's).
mkdir -p "$work/bin" "$work/build" "$work/stub"
# Xcode's ASan runtime: the Command Line Tools' hangs before main on macOS 27
[ -d /Applications/Xcode.app ] && export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
unset SDKROOT || true
sdk=$(xcrun --show-sdk-path)
cat > "$work/bin/gcc" <<EOF
#!/bin/bash
[ "\$1" = --version ] && { echo "gcc (clang) 15.0"; exit 0; }
a=(); for x in "\$@"; do [ "\$x" = -lasan ] || a+=("\$x"); done
exec clang -isysroot "$sdk" -w "\${a[@]}"
EOF
printf '#!/bin/sh\nexec "%s/bin/gcc" -E "$@"\n' "$work" > "$work/bin/cpp"
printf '#!/bin/sh\neval in=\\${$(($#-1))}; eval out=\\${$#}\n[ "$in" = "$out" ] || cp "$in" "$out"\n' > "$work/bin/objcopy"
printf '#!/bin/sh\ncase "$1" in --cflags) echo "-I%s/stub";; --version) echo 2.0.99;; esac\n' "$work" > "$work/bin/sdl-config"
ln -s sdl-config "$work/bin/sdl2-config"
ln -s gcc "$work/bin/gcc-15"; ln -s cpp "$work/bin/cpp-15"
for t in gcc-ar gcc-ar-15; do ln -s "$(xcrun -f ar)" "$work/bin/$t"; done
chmod +x "$work/bin/"*
# warble writes to a file here: SDL's audio is never opened
cat > "$work/stub/SDL.h" <<'EOF'
#include <stdlib.h>
#include <stdint.h>
typedef struct SDL_sem SDL_sem;
typedef uint16_t Uint16; typedef uint8_t Uint8; typedef uint32_t Uint32;
typedef struct { int freq; Uint16 format; Uint8 channels, silence; Uint16 samples, padding; Uint32 size;
                 void (*callback)(void *, Uint8 *, int); void *userdata; } SDL_AudioSpec;
#define SDL_INIT_AUDIO 0x10
#define AUDIO_S16SYS 0x8010
static inline int SDL_Init(int f) { (void)f; return -1; }
static inline const char *SDL_GetError(void) { return "no SDL"; }
static inline SDL_sem *SDL_CreateSemaphore(int v) { (void)v; abort(); }
static inline int SDL_SemPost(SDL_sem *s) { (void)s; abort(); }
static inline int SDL_SemWait(SDL_sem *s) { (void)s; abort(); }
static inline void SDL_DestroySemaphore(SDL_sem *s) { (void)s; }
static inline int SDL_OpenAudio(SDL_AudioSpec *a, SDL_AudioSpec *b) { (void)a; (void)b; return -1; }
static inline void SDL_PauseAudio(int p) { (void)p; }
static inline void SDL_CloseAudio(void) {}
static inline void SDL_Quit(void) {}
static inline void SDL_LockAudio(void) {}
static inline void SDL_UnlockAudio(void) {}
static inline void SDL_Delay(Uint32 ms) { (void)ms; }
EOF
cat > "$work/stub/endian.h" <<'EOF'
#include <machine/endian.h>
#include <libkern/OSByteOrder.h>
#define htobe16(x) OSSwapHostToBigInt16(x)
#define htole16(x) OSSwapHostToLittleInt16(x)
#define be16toh(x) OSSwapBigToHostInt16(x)
#define le16toh(x) OSSwapLittleToHostInt16(x)
#define htobe32(x) OSSwapHostToBigInt32(x)
#define htole32(x) OSSwapHostToLittleInt32(x)
#define be32toh(x) OSSwapBigToHostInt32(x)
#define le32toh(x) OSSwapLittleToHostInt32(x)
#define htobe64(x) OSSwapHostToBigInt64(x)
#define htole64(x) OSSwapHostToLittleInt64(x)
#define be64toh(x) OSSwapBigToHostInt64(x)
#define le64toh(x) OSSwapLittleToHostInt64(x)
EOF
printf '#define bswap_16(x) __builtin_bswap16(x)\n#define bswap_32(x) __builtin_bswap32(x)\n#define bswap_64(x) __builtin_bswap64(x)\n' > "$work/stub/byteswap.h"
printf '#include <stdio.h>\n#include <stdlib.h>\nvoid __assert(const char *f, int l, const char *e) { fprintf(stderr, "ROCKBOX ASSERT: %%s:%%d: %%s\\n", f, l, e); abort(); }\n' > "$work/stub/assert.c"
# the convolver lives with the apps (sloppy_ir_dsp.c), and is never turned on here
printf 'static long none(void) { return 0; }\nconst struct { int id; long (*configure)(void); const char *name; } CONVOLVER_proc_db_entry = { -1, none, "CONVOLVER" };\n' >> "$work/stub/assert.c"
# where a song's low bits go for a USB-C DAC (pcm_mixer.c): there is none here
printf '#include <stddef.h>\n#include <stdint.h>\n#include "pcm_low.h"\nstruct pcm_low_plane pcm_low_planes[PCM_LOW_PLANES];\n' > "$work/stub/low.c"
clang -I"$repo/firmware/export" -c "$work/stub/low.c" -o "$work/stub/low.o"
clang -c "$work/stub/assert.c" -o "$work/stub/assert.o" && ar rc "$work/stub/libassertshim.a" "$work/stub/assert.o" "$work/stub/low.o"
export PATH="$work/bin:$PATH"
B="$work/build"
(cd "$B" && CC=gcc "$repo/tools/configure" --target=hibyr1 --type=w $conf >configure.log 2>&1)
sed -i '' -e "s|^export GCCOPTS=.*|export GCCOPTS= -Wno-pointer-sign -fno-builtin -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DMAP_ANONYMOUS=0x1000 -Wno-implicit-function-declaration -g -O1 -fno-omit-frame-pointer $san -fPIC -I\$(ROOTDIR)/lib/skin_parser|" \
    -e "s|^export LDOPTS=.*|export LDOPTS=-lpthread -lm -ldl $san -L$work/stub -lassertshim|" \
    -e 's|^export GLOBAL_LDOPTS=.*|export GLOBAL_LDOPTS=|' \
    -e "s|^export SHARED_LDFLAGS=.*|export SHARED_LDFLAGS=-dynamiclib $san -Wl,-no_warn_duplicate_libraries|" "$B/Makefile"
# the SID codec (gcc's nested functions) does not build with clang: not needed here
(cd "$B" && make -k -j8 >make.log 2>&1) || true
[ -x "$B/warble.hibyr1" ] || { echo "FAIL: warble did not build (see make.log)"; cp "$B/make.log" "${TMPDIR:-/tmp}/sloppy-decode-make.log"; exit 1; }
