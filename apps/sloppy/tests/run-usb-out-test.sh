#!/bin/sh
# Sound out over USB-C: the port's role and finding the card, on a made-up /sys.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-usbout.XXXXXX")
work=$(CDPATH= cd -- "$work" && pwd -P)
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/inc/alsa" "$work/root"
cat > "$work/inc/alsa/asoundlib.h" <<'EOH'
typedef struct _pcm snd_pcm_t; typedef struct _hw snd_pcm_hw_params_t; typedef struct _ctl snd_ctl_t;
typedef struct _list snd_ctl_elem_list_t; typedef struct _id snd_ctl_elem_id_t;
typedef struct _info snd_ctl_elem_info_t; typedef struct _value snd_ctl_elem_value_t;
typedef enum { SND_PCM_FORMAT_S16_LE = 2, SND_PCM_FORMAT_S24_LE = 6, SND_PCM_FORMAT_S32_LE = 10, SND_PCM_FORMAT_S24_3LE = 32 } snd_pcm_format_t;
enum { SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK = 1, SND_CTL_ELEM_TYPE_BOOLEAN = 1, SND_CTL_ELEM_TYPE_INTEGER = 2 };
int snd_pcm_open(snd_pcm_t **, const char *, int, int); int snd_pcm_close(snd_pcm_t *); const char *snd_strerror(int);
int snd_pcm_hw_params_malloc(snd_pcm_hw_params_t **); void snd_pcm_hw_params_free(snd_pcm_hw_params_t *);
int snd_pcm_hw_params_any(snd_pcm_t *, snd_pcm_hw_params_t *);
int snd_pcm_hw_params_test_rate(snd_pcm_t *, snd_pcm_hw_params_t *, unsigned, int);
int snd_pcm_hw_params_test_format(snd_pcm_t *, snd_pcm_hw_params_t *, snd_pcm_format_t);
int snd_ctl_open(snd_ctl_t **, const char *, int); int snd_ctl_close(snd_ctl_t *);
int snd_ctl_elem_list_malloc(snd_ctl_elem_list_t **); void snd_ctl_elem_list_free(snd_ctl_elem_list_t *);
int snd_ctl_elem_id_malloc(snd_ctl_elem_id_t **); void snd_ctl_elem_id_free(snd_ctl_elem_id_t *);
int snd_ctl_elem_info_malloc(snd_ctl_elem_info_t **); void snd_ctl_elem_info_free(snd_ctl_elem_info_t *);
int snd_ctl_elem_value_malloc(snd_ctl_elem_value_t **); void snd_ctl_elem_value_free(snd_ctl_elem_value_t *);
int snd_ctl_elem_list(snd_ctl_t *, snd_ctl_elem_list_t *); unsigned snd_ctl_elem_list_get_count(const snd_ctl_elem_list_t *);
int snd_ctl_elem_list_alloc_space(snd_ctl_elem_list_t *, unsigned); void snd_ctl_elem_list_free_space(snd_ctl_elem_list_t *);
const char *snd_ctl_elem_list_get_name(const snd_ctl_elem_list_t *, unsigned);
void snd_ctl_elem_list_get_id(const snd_ctl_elem_list_t *, unsigned, snd_ctl_elem_id_t *);
void snd_ctl_elem_info_set_id(snd_ctl_elem_info_t *, const snd_ctl_elem_id_t *); int snd_ctl_elem_info(snd_ctl_t *, snd_ctl_elem_info_t *);
int snd_ctl_elem_info_is_writable(const snd_ctl_elem_info_t *); int snd_ctl_elem_info_get_type(const snd_ctl_elem_info_t *);
long snd_ctl_elem_info_get_max(const snd_ctl_elem_info_t *); long snd_ctl_elem_info_get_min(const snd_ctl_elem_info_t *);
unsigned snd_ctl_elem_info_get_count(const snd_ctl_elem_info_t *);
int snd_ctl_convert_from_dB(snd_ctl_t *, const snd_ctl_elem_id_t *, long, long *, int);
void snd_ctl_elem_value_set_id(snd_ctl_elem_value_t *, const snd_ctl_elem_id_t *);
void snd_ctl_elem_value_set_integer(snd_ctl_elem_value_t *, unsigned, long);
void snd_ctl_elem_value_set_boolean(snd_ctl_elem_value_t *, unsigned, long); int snd_ctl_elem_write(snd_ctl_t *, snd_ctl_elem_value_t *);
EOH
echo '#include <stdbool.h>' > "$work/inc/config.h"
printf '#define HZ 100\nextern volatile long current_tick;\n#define TIME_BEFORE(a, b) ((long)((a) - (b)) < 0)\n' > "$work/inc/kernel.h"
printf '#define HW_NUM_FREQ 6\nextern const unsigned long hw_freq_sampr[HW_NUM_FREQ];\n' > "$work/inc/pcm_sampr.h"
printf 'bool sysfs_get_string(const char *, char *, int);\nbool sysfs_set_string(const char *, char *);\n' > "$work/inc/sysfs.h"
echo 'void usb_trace(const char *format, ...);' > "$work/inc/usb-hiby-gadget.h"
${CC:-cc} -std=gnu99 -Wall -Wextra -Wno-unused-parameter -g -fsanitize=${SANITIZERS:-address,undefined} \
    -DUSB_OUT_ROOT='"root"' -I"$work/inc" -idirafter "$repo/firmware/target/hosted/hiby" \
    "$test_dir/usb_out_test.c" -o "$work/usb-out-test"
cd "$work"   # the made-up root by a short path, as /sys is
ASAN_OPTIONS=detect_leaks=0 "$work/usb-out-test" > "$work/out" || { rc=$?; cat "$work/out"; exit $rc; }
grep -v '^  log:\|^  trace:' "$work/out"

# The way between them, as the R1 builds it: the functions cut from their files
cut_fn() { awk -v s="$2" 'index($0, s) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$repo/$1"; }
sl=apps/sloppy/sloppy_bluetooth.inc
{
    echo '#define HAVE_SLOPPY_UI'
    cut_fn firmware/target/hosted/hiby/hibylinux_codec.c 'void audiohw_set_volume('
    cut_fn apps/hiby_bluetooth.c 'void bt_route_to_local(void)'
    cut_fn $sl 'static bool sl_volume_valid('
    grep '^enum { SL_OUT_JACK' "$repo/$sl"
    cut_fn $sl 'static int sl_out_limit_pct('
    cut_fn $sl 'static void sl_out_limit_apply('
    grep '^#define SL_DAC_FIRST_DB' "$repo/$sl"
    echo 'static bool sl_usb_dac_on(void) { return false; }'
    cut_fn $sl 'static int *sl_out_level('
    cut_fn $sl 'static int sl_out_first_level('
    awk '/^static bool sl_usbc_demo;/ { on = 1 } /^static lv_obj_t [*]sl_bt_page_obj/ { exit } on' "$repo/$sl"
} > "$work/route.inc"
${CC:-cc} -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-unused-const-variable -g -fsanitize=${SANITIZERS:-address,undefined} \
    -DHIBY_R1 -DHIBY_LINUX -I"$work" -I"$test_dir/pcm_stubs" -I"$repo/firmware/target/hosted/hiby" \
    "$test_dir/usb_route_test.c" -o "$work/usb-route-test" -lpthread
ASAN_OPTIONS=detect_leaks=0 "$work/usb-route-test" > "$work/out" || { rc=$?; cat "$work/out"; exit $rc; }
grep -v '^  log:' "$work/out"
