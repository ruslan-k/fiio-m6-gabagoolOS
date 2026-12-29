/* the few of Linux's input numbers remote_key_test.c needs, for a Mac */
#pragma once
#include <stdint.h>
typedef uint16_t __u16; typedef int32_t __s32;
struct input_event { long sec, usec; __u16 type, code; __s32 value; };
#define EV_SYN 0
#define EV_KEY 1
#define EV_ABS 3
#define SYN_REPORT 0
#define KEY_VOLUMEDOWN 114
#define KEY_VOLUMEUP 115
#define KEY_POWER 116
#define KEY_PAUSE 119
#define KEY_NEXTSONG 163
#define KEY_PLAYPAUSE 164
#define KEY_PREVIOUSSONG 165
#define KEY_REWIND 168
#define KEY_PLAYCD 200
#define KEY_PAUSECD 201
#define KEY_PLAY 207
#define KEY_FASTFORWARD 208
#define KEY_MAX 767
#define BTN_TOUCH 330
#define ABS_X 0
#define ABS_Y 1
#define ABS_MT_POSITION_X 53
#define ABS_MT_POSITION_Y 54
#define EVIOCGKEY(n) (n)
