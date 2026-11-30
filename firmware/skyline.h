/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PLAY's art and the boot screen's in each theme's own: Membrane's sunset (Eric, 2026-11-29), Night Panel's
 * skyline with a laser line (Eric, 2026-11-27). Baked from the mockup (docs/ui/mockups/skyline/skyline.py
 * --table makes docs/ui/mockups/skyline_art.h from render.py's drawing). */
#ifndef FM1_SKYLINE_H
#define FM1_SKYLINE_H

#include <stdint.h>

enum { SKYLINE_PLAY, SKYLINE_BOOT };            /* the screens: PLAY's slot, the boot screen's top */
enum { SKYLINE_MEMBRANE, SKYLINE_NIGHT_PANEL }; /* a theme (ui_theme's sky): its art and palette */
enum { SKYLINE_ART_SUNSET, SKYLINE_ART_SKYLINE };   /* the arts (render.py's THEMES' art) */

typedef void (*skyline_rect_fn)(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c);

/* screen's art in theme's art and colors, the part in screen rows oy .. oy + rows - 1, into a canvas whose
 * top is row oy (rect's y is the canvas's: screen y - oy; rect clips) */
void skyline_draw(uint32_t screen, uint8_t theme, int32_t oy, int32_t rows, skyline_rect_fn rect);

/* theme's art: SKYLINE_ART_SUNSET (PLAY's slot also takes the badge's name, drawn by draw.c) or
 * SKYLINE_ART_SKYLINE */
uint32_t skyline_art(uint8_t theme);

/* the boot screen's rows under theme's art: FM1-8P (D24), the device line, the load bar, the version */
const uint8_t *skyline_boot_text(uint8_t theme);

#endif
