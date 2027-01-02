/* Port header for GabagoolOS (pure C99, zero SDL, zero FreeRTOS). */
#ifndef P8_PORT_H
#define P8_PORT_H

#ifndef P8_GABAGOOL
#define P8_GABAGOOL 1
#endif

/* Avoid Rockbox/musl __assert mismatch on ARM32; all pointers are checked explicitly. */
#ifndef NDEBUG
#define NDEBUG 1
#endif

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wundef"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wold-style-definition"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wempty-body"
#endif

#include "p8_names.h"

#endif
