# Clean-room GPLv2+ Bluetooth Classic A2DP Source daemon for FiiO M6.
#
# Build ARM musl binary for FiiO M6:
#   make arm
# Run host unit tests (including ffmpeg SBC decode SNR verification):
#   make test

CC      ?= gcc
ARM_CC  ?= $(HOME)/m6-build/output/host/bin/arm-buildroot-linux-musleabihf-gcc
CFLAGS  ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE
LDFLAGS ?= -lm

SRCS = m6_sbc.c m6_bt_hci.c m6_bt_l2cap.c m6_bt_a2dp.c m6_bt_ctl.c m6_bt_bes.c m6_bt_brands.c m6_bt_batt.c m6_bt_ble.c m6_bt_main.c
LIB_SRCS = m6_sbc.c m6_bt_hci.c m6_bt_l2cap.c m6_bt_a2dp.c m6_bt_ctl.c m6_bt_bes.c m6_bt_brands.c m6_bt_batt.c m6_bt_ble.c
HDRS = m6_sbc.h m6_bt_hci.h m6_bt_l2cap.h m6_bt_a2dp.h m6_bt_ctl.h m6_bt_bes.h m6_bt_brands.h m6_bt_batt.h m6_bt_ble.h

.PHONY: all host arm test clean

all: host

host: m6-bt-a2dp.host

m6-bt-a2dp.host: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@

arm: m6-bt-a2dp

m6-bt-a2dp: $(SRCS) $(HDRS)
	$(ARM_CC) $(CFLAGS) -Os -s -ffunction-sections -fdata-sections -Wl,--gc-sections $(SRCS) $(LDFLAGS) -o $@
	@ls -lh $@

test_m6_bt: test_m6_bt.c $(LIB_SRCS) $(HDRS)
	$(CC) $(CFLAGS) test_m6_bt.c $(LIB_SRCS) $(LDFLAGS) -o $@

test: test_m6_bt
	./test_m6_bt

clean:
	rm -f m6-bt-a2dp m6-bt-a2dp.host test_m6_bt
