/* GabagoolOS internals. GPLv2+. */
/* The add-on list's own key, public half (32 raw Ed25519 bytes): it signs our list and nothing else,
 * never an update. Unset, our list doesn't open. */
#ifndef SLOPPY_ADDON_KEY_H
#define SLOPPY_ADDON_KEY_H
#define SL_ADDON_KEY_SET 0
#define SL_ADDON_KEY { 0 }
#endif
