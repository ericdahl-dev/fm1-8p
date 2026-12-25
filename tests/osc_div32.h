/*
 * osc_div32.h - engine/osc.c built a second time with FM_BLEP_DIV32 (the
 * polyBLEP's quotient by a 32-bit divide, #262), every name with a d32_
 * prefix, so one test binary holds both builds and can play one against the
 * other. The types are engine/osc.h's.
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 */
#ifndef FM_TESTS_OSC_DIV32_H
#define FM_TESTS_OSC_DIV32_H

#include "../engine/osc.h"

void d32_fm_osc_set_inc(fm_osc *o, uint32_t inc);
void d32_fm_osc_pair_reset(fm_osc_pair *p, uint32_t seed);
void d32_fm_osc_pair_set_wave(fm_osc_pair *p, uint8_t which, uint8_t wave);
void d32_fm_osc_pair_set_width(fm_osc_pair *p, uint8_t which, int32_t pct);
void d32_fm_osc_pair_set_tune(fm_osc_pair *p, uint8_t which, int32_t cents,
                              int32_t pitch, uint32_t sample_rate);
void d32_fm_osc_pair_set_level(fm_osc_pair *p, uint8_t which, int32_t level);
void d32_fm_osc_pair_set_pitch(fm_osc_pair *p, int32_t pitch, uint32_t sample_rate);
void d32_fm_osc_pair_set_sync(fm_osc_pair *p, uint8_t on);
void d32_fm_osc_pair_set_xmod(fm_osc_pair *p, int32_t depth);
void d32_fm_osc_pair_set_ring(fm_osc_pair *p, uint8_t on);
void d32_fm_osc_pair_set_pitch_mod(fm_osc_pair *p, int32_t oct1, int32_t oct2);
void d32_fm_osc_pair_set_pw_mod(fm_osc_pair *p, int32_t offset);
int32_t d32_fm_osc_pair_next(fm_osc_pair *p);
void d32_fm_osc_pair_render(fm_osc_pair *p, int32_t *out, uint32_t n);
int d32_fm_osc_pair_render_glide(fm_osc_pair *p, int32_t *out, uint32_t n, int32_t step);

/* The build's polyBLEP quotient itself: floor(n * 2^16 / d), for n < d. */
uint32_t d32_blep_x(uint32_t n, uint32_t d);

#endif /* FM_TESTS_OSC_DIV32_H */
