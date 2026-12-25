/*
 * osc_div32.c - engine/osc.c with FM_BLEP_DIV32, its names prefixed d32_
 * (tests/osc_div32.h). Linked into the tests beside the default build.
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 */
#include "osc_div32.h" /* the types and the d32_ prototypes, before the renames */

#define FM_BLEP_DIV32 1

#define fm_osc_pitch_inc d32_fm_osc_pitch_inc
#define fm_osc_reset d32_fm_osc_reset
#define fm_osc_set_inc d32_fm_osc_set_inc
#define fm_osc_pair_reset d32_fm_osc_pair_reset
#define fm_osc_pair_set_wave d32_fm_osc_pair_set_wave
#define fm_osc_pair_set_width d32_fm_osc_pair_set_width
#define fm_osc_pair_set_tune d32_fm_osc_pair_set_tune
#define fm_osc_pair_set_level d32_fm_osc_pair_set_level
#define fm_osc_pair_set_pitch d32_fm_osc_pair_set_pitch
#define fm_osc_pair_set_sync d32_fm_osc_pair_set_sync
#define fm_osc_pair_set_xmod d32_fm_osc_pair_set_xmod
#define fm_osc_pair_set_ring d32_fm_osc_pair_set_ring
#define fm_osc_pair_set_pitch_mod d32_fm_osc_pair_set_pitch_mod
#define fm_osc_pair_set_pw_mod d32_fm_osc_pair_set_pw_mod
#define fm_osc_pair_next d32_fm_osc_pair_next
#define fm_osc_pair_render d32_fm_osc_pair_render
#define fm_osc_pair_render_glide d32_fm_osc_pair_render_glide

/* not in osc_div32.h: declared here, as osc.h (already included) won't again */
uint32_t d32_fm_osc_pitch_inc(int32_t pitch, uint32_t sample_rate);
void d32_fm_osc_reset(fm_osc *o);

#include "../engine/osc.c"

uint32_t d32_blep_x(uint32_t n, uint32_t d)
{
    return blep_x(n, d);
}
