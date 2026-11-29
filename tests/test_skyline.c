/* PLAY's art and the boot screen's in each theme's own (Membrane's sunset, Eric 2026-11-29; Night Panel's
 * skyline with a laser line, Eric 2026-11-27), drawn from docs/ui/mockups/skyline_art.h (made by skyline.py
 * --table) a canvas strip at a time, as draw.c draws them, on the theme's bg, must give the mockup's pixels:
 * the art rows' FNV-1a hash as skyline.py draws them (render.py's PNGs are those pixels; Membrane's PLAY
 * badge text is drawn over them by draw.c). */
#include "../firmware/skyline.h"
#include "../firmware/ui_map.h"
#include "../docs/ui/mockups/skyline_art.h"

static uint16_t sky_fb[240 * 240];
static int32_t sky_oy, sky_rows;              /* the canvas strip: screen rows sky_oy .. sky_oy + sky_rows - 1 */
static uint32_t sky_calls;

static void sky_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t xx, yy;                           /* canvas coordinates, clipped to the strip as cv_rect does */
    sky_calls++;
    for (yy = y < 0 ? 0 : y; yy < y + h && yy < sky_rows; yy++)
        for (xx = x < 0 ? 0 : x; xx < x + w && xx < 240; xx++)
            sky_fb[(sky_oy + yy) * 240 + xx] = c;
}

/* screen's art in strips (top, rows) on bg, then the hash of rows top .. top + n - 1 */
static uint32_t sky_draw_hash(uint32_t screen, uint8_t theme, uint16_t bg, const int32_t (*strip)[2],
                              uint32_t strips, int32_t top, int32_t n)
{
    uint32_t s, v = 0x811C9DC5u;
    int32_t i;
    for (i = 0; i < 240 * 240; i++)
        sky_fb[i] = 0x1234u;                  /* anything not drawn shows */
    for (s = 0; s < strips; s++) {
        sky_oy = strip[s][0];
        sky_rows = strip[s][1];
        for (i = 0; i < 240 * sky_rows; i++)
            sky_fb[sky_oy * 240 + i] = bg;    /* cv_begin's clear */
        skyline_draw(screen, theme, sky_oy, sky_rows, sky_rect);
    }
    for (i = top * 240; i < (top + n) * 240; i++) {
        v = (v ^ (sky_fb[i] & 0xFFu)) * 0x01000193u;
        v = (v ^ (uint32_t)(sky_fb[i] >> 8)) * 0x01000193u;
    }
    return v;
}

/* Eric (2026-11-29): "old graphics in membrane and skyline in night panel". The theme picks its art, and
 * the boot screen's text sits under it where that art's layout puts it: the sunset's rows from before the
 * skyline (#416: 156, 186, 214, 222), the skyline's moved up (150, 180, 208, 220). */
TT_TEST(skyline_each_theme_draws_its_own_art)
{
    TT_CHECK_EQ(skyline_art(UI_MEMBRANE.sky), (uint32_t)SKYLINE_ART_SUNSET);
    TT_CHECK_EQ(skyline_art(UI_NIGHT_PANEL.sky), (uint32_t)SKYLINE_ART_SKYLINE);
    TT_CHECK_EQ(skyline_boot_text(UI_MEMBRANE.sky)[0], 156u);
    TT_CHECK_EQ(skyline_boot_text(UI_MEMBRANE.sky)[1], 186u);
    TT_CHECK_EQ(skyline_boot_text(UI_MEMBRANE.sky)[2], 214u);
    TT_CHECK_EQ(skyline_boot_text(UI_MEMBRANE.sky)[3], 222u);
    TT_CHECK_EQ(skyline_boot_text(UI_NIGHT_PANEL.sky)[0], 150u);
    TT_CHECK_EQ(skyline_boot_text(UI_NIGHT_PANEL.sky)[1], 180u);
    TT_CHECK_EQ(skyline_boot_text(UI_NIGHT_PANEL.sky)[2], 208u);
    TT_CHECK_EQ(skyline_boot_text(UI_NIGHT_PANEL.sky)[3], 220u);
}

TT_TEST(skyline_play_slot_is_the_mockups_pixels_in_both_themes)
{
    static const int32_t SLOT[1][2] = {{78, 60}};   /* draw.c's slot canvas: rows 78..137 */
    TT_CHECK_EQ(UI_MEMBRANE.bg, SKY_BG_MEMBRANE);
    TT_CHECK_EQ(UI_NIGHT_PANEL.bg, SKY_BG_NIGHT_PANEL);
    TT_CHECK_EQ(sky_draw_hash(SKYLINE_PLAY, UI_MEMBRANE.sky, UI_MEMBRANE.bg, SLOT, 1, SKY_PLAY_TOP, SKY_PLAY_ROWS),
                SKY_PLAY_MEMBRANE_HASH);
    TT_CHECK_EQ(sky_draw_hash(SKYLINE_PLAY, UI_NIGHT_PANEL.sky, UI_NIGHT_PANEL.bg, SLOT, 1, SKY_PLAY_TOP,
                              SKY_PLAY_ROWS), SKY_PLAY_NIGHT_PANEL_HASH);
    TT_CHECK_EQ(SKY_PLAY_NIGHT_PANEL_HASH, 0x894025D3u);  /* Night Panel's skyline as #416 drew it */
    TT_CHECK_EQ(SKY_PLAY_MEMBRANE_HASH, 0xBD3DD4E9u);     /* Membrane's sunset bands as before #416 */
}

TT_TEST(skyline_boot_art_is_the_mockups_pixels_in_both_themes)
{
    static const int32_t BOOT[2][2] = {{0, 80}, {80, 60}};   /* draw.c's boot strips over the art: rows 0..139 */
    TT_CHECK_EQ(sky_draw_hash(SKYLINE_BOOT, UI_MEMBRANE.sky, UI_MEMBRANE.bg, BOOT, 2, SKY_BOOT_TOP, SKY_BOOT_ROWS),
                SKY_BOOT_MEMBRANE_HASH);
    TT_CHECK_EQ(sky_draw_hash(SKYLINE_BOOT, UI_NIGHT_PANEL.sky, UI_NIGHT_PANEL.bg, BOOT, 2, SKY_BOOT_TOP,
                              SKY_BOOT_ROWS), SKY_BOOT_NIGHT_PANEL_HASH);
    TT_CHECK_EQ(SKY_BOOT_NIGHT_PANEL_HASH, 0x93D2CE05u);  /* Night Panel's skyline as #416 drew it */
    TT_CHECK_EQ(SKY_BOOT_MEMBRANE_HASH, 0x98B3B065u);     /* Membrane's sunset bands as before #416 */
}

/* A strip costs its own fills only: those that reach none of its rows aren't drawn (each is a cv_rect call
 * on the device). Night Panel's PLAY slot takes all 204; its boot art's 147 take 87 in rows 0..79 and 69 in
 * 80..139 (9 cross row 80); the text strips below the art take none. Membrane's sunset is six bands on
 * each: the boot's top four in rows 0..79, the fourth crossing row 80, so three in 80..139. */
static uint32_t sky_strip_calls(uint32_t screen, uint8_t theme, int32_t oy, int32_t rows)
{
    sky_calls = 0;
    sky_oy = oy;
    sky_rows = rows;
    skyline_draw(screen, theme, oy, rows, sky_rect);
    return sky_calls;
}

TT_TEST(skyline_strips_draw_only_the_fills_that_reach_them)
{
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_PLAY, SKYLINE_NIGHT_PANEL, 78, 60), (uint32_t)SKY_PLAY_NIGHT_PANEL_N);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_NIGHT_PANEL, 0, 80), 87u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_NIGHT_PANEL, 80, 60), 69u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_NIGHT_PANEL, 140, 64), 0u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_NIGHT_PANEL, 204, 36), 0u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_PLAY, SKYLINE_MEMBRANE, 78, 60), 6u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_MEMBRANE, 0, 80), 4u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_MEMBRANE, 80, 60), 3u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_MEMBRANE, 140, 64), 0u);
    TT_CHECK_EQ(sky_strip_calls(SKYLINE_BOOT, SKYLINE_MEMBRANE, 204, 36), 0u);
}

static void run_skyline_tests(void)
{
    TT_RUN(skyline_each_theme_draws_its_own_art);
    TT_RUN(skyline_strips_draw_only_the_fills_that_reach_them);
    TT_RUN(skyline_play_slot_is_the_mockups_pixels_in_both_themes);
    TT_RUN(skyline_boot_art_is_the_mockups_pixels_in_both_themes);
}
