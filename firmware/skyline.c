/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "skyline.h"
#include "../docs/ui/mockups/skyline_art.h"

/* (C99: no _Static_assert) the theme indexes ui_map.c uses are skyline.py's */
typedef char skyline_membrane_is_0[SKYLINE_MEMBRANE == SKY_THEME_MEMBRANE ? 1 : -1];
typedef char skyline_night_panel_is_1[SKYLINE_NIGHT_PANEL == SKY_THEME_NIGHT_PANEL ? 1 : -1];

static const struct { const uint8_t (*f)[5]; uint32_t n; } FILLS[2][SKY_THEMES] = {
    {{SKY_PLAY_MEMBRANE, SKY_PLAY_MEMBRANE_N}, {SKY_PLAY_NIGHT_PANEL, SKY_PLAY_NIGHT_PANEL_N}},
    {{SKY_BOOT_MEMBRANE, SKY_BOOT_MEMBRANE_N}, {SKY_BOOT_NIGHT_PANEL, SKY_BOOT_NIGHT_PANEL_N}},
};

/* Each fill in skyline.py's order (later ones paint over earlier), those that reach rows oy .. oy + rows - 1
 * only: a strip costs its own fills. */
void skyline_draw(uint32_t screen, uint8_t theme, int32_t oy, int32_t rows, skyline_rect_fn rect)
{
    const uint32_t th = theme < SKY_THEMES ? theme : 0u;
    const uint8_t (*f)[5] = FILLS[screen == SKYLINE_BOOT][th].f;
    const uint32_t n = FILLS[screen == SKYLINE_BOOT][th].n;
    const uint16_t *pal = SKY_PAL[th];
    uint32_t i;
    for (i = 0; i < n; i++) {
        const int32_t y = f[i][1], h = f[i][3];
        if (y + h <= oy || y >= oy + rows)
            continue;
        rect(f[i][0], y - oy, f[i][2], h, pal[f[i][4]]);
    }
}

/* the theme's art, as render.py's THEMES name it (skyline.py's ARTS order is skyline.h's) */
static const uint8_t ART[SKY_THEMES] = {SKY_ART_MEMBRANE, SKY_ART_NIGHT_PANEL};

uint32_t skyline_art(uint8_t theme)
{
    return ART[theme < SKY_THEMES ? theme : 0u];
}

const uint8_t *skyline_boot_text(uint8_t theme)
{
    return SKY_BOOT_TEXT[theme < SKY_THEMES ? theme : 0u];
}
