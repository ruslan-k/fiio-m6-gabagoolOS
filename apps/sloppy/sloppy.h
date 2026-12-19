/* GabagoolOS - touch-first interface for the FiiO M6, built on Rockbox. GPLv2+. */
#ifndef SLOPPY_H
#define SLOPPY_H
#include <stdbool.h>
/* Runs the GabagoolOS interface. Returns when the user opens the classic
 * Rockbox menus; the caller then continues into root_menu(). */
void sloppy_main(void);
/* early boot: draw the GabagoolOS splash, and record how long each stage takes */
void sloppy_boot_splash(void);
void sloppy_boot_mark(const char *stage);
void sloppy_boot_trace(const char *stage);
/* clean_shutdown(): draw the goodbye screen in place of Rockbox's text.
 * why: 0 power off, 1 battery low, 2 battery empty. False when the classic
 * UI owns the screen. */
bool sloppy_shutdown_screen(int why);
/* check_bootfile(): a new rockbox.r1 came onto the card in USB mode. True
 * when GabagoolOS takes it from here: it restarts into it once the USB
 * screen has gone. False when the classic UI owns the screen: it asks. */
bool sloppy_boot_changed(void);
/* a line in the breadcrumb log on the card, /.rockbox/gabagool/sloppy.log */
void sl_log(const char *fmt, ...);
/* a card error from any thread (errno): read-only (EROFS) asks for a check, once */
void sloppy_card_error(int err);
/* Rockbox drew a message box straight onto the screen (splash.c), shown for
 * ticks: the whole screen is drawn again a second after, so none of it stays */
void sl_splash_drawn(int ticks);
#endif
