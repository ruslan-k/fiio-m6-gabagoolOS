#!/bin/sh
# The player as a computer's DAC: 24 and 32-bit samples, 352.8 and 384 kHz.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-usbdac.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir "$work/inc"
cat > "$work/inc/config.h" <<'EOH'
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define HAVE_PCM_LOW_BITS
#define MIN(a, b) ((a) < (b) ? (a) : (b))
EOH
printf '#define HZ 100\n#define sleep(ticks) ((void)(ticks))\n' > "$work/inc/kernel.h"
printf 'typedef void (*pcm_play_callback_type)(const void **, size_t *);\n' > "$work/inc/pcm.h"
cat > "$work/inc/pcm_mixer.h" <<'EOH'
enum pcm_mixer_channel { PCM_MIXER_CHAN_USBAUDIO };
#define MIX_AMP_UNITY 0x10000
void mixer_set_frequency(unsigned int); void mixer_channel_stop(enum pcm_mixer_channel);
void mixer_channel_set_amplitude(enum pcm_mixer_channel, unsigned int);
void mixer_channel_play_data(enum pcm_mixer_channel, pcm_play_callback_type, const void *, size_t);
EOH
printf '#define HW_NUM_FREQ 6\n#define SAMPR_48 48000\n#define SAMPR_176 176400\n#define SAMPR_192 192000\nextern const unsigned long hw_freq_sampr[HW_NUM_FREQ];\n' > "$work/inc/pcm_sampr.h"
printf 'bool usb_audio_get_active(void);\n' > "$work/inc/usb.h"
printf 'bool pcm_alsa_jack_wide(bool on);\n' > "$work/inc/pcm-alsa-hiby.h"
printf '#define logf(...) do { } while (0)\n' > "$work/inc/logf.h"
: > "$work/inc/system.h"; : > "$work/inc/thread.h"
# the sources by a copy: their own folder's headers would come first
cp "$repo/firmware/target/hosted/hiby/usb-dac-hiby.c" "$repo/firmware/target/hosted/hiby/usb-dac-hiby.h" "$repo/firmware/export/pcm_low.h" "$work/"
${CC:-cc} -std=gnu99 -Wall -Wextra -Wno-unused-parameter -g -fsanitize=${SANITIZERS:-address,undefined} \
    -I"$work/inc" -I"$work" "$test_dir/usb_dac_test.c" -o "$work/usb-dac-test" -lpthread -lm
ASAN_OPTIONS=detect_leaks=0 "$work/usb-dac-test"

# "Charge as a USB DAC": the charge current's own functions, over a pretend chip
cut_fn() { awk -v s="$2" 'index($0, s) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$repo/$1"; }
pm=firmware/target/hosted/hiby/powermgmt-axp2101.c
{
    grep '^#define AXP2101_ICC_STOCK' "$repo/$pm" | sed "s|\"/usr.*|\"$work/stock\"|"
    cut_fn $pm 'static int axp2101_icc_stock(void)'
    awk '/^static bool charging_held;/ { on = 1 } /plugging a charger into a player that is off/ { exit } on' "$repo/$pm" | sed '$d'
} > "$work/charge.inc"
${CC:-cc} -std=gnu99 -Wall -Wextra -Wno-sign-compare -g -fsanitize=${SANITIZERS:-address,undefined} -I"$work" \
    "$test_dir/charge_hold_test.c" -o "$work/charge-hold-test"
ASAN_OPTIONS=detect_leaks=0 "$work/charge-hold-test"
