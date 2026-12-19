#ifndef FAKE_KERNEL_H
#define FAKE_KERNEL_H
/* the tick pcm-alsa.c reads to prepare a set-up-but-stopped stream again once a second */
#define HZ 100
extern volatile long current_tick;
#define TIME_BEFORE(a, b) ((long)((a) - (b)) < 0)
#endif
