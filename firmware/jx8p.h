/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's JX-8P tone converter on the device: an APR message (a tone, as a JX-8P or PG-8X sends it)
 * as a patch, as tools/jx8p.py converts it (its tables, generated, firmware/jx8p_tables.h). Plain C,
 * integers only, no host code. */
#ifndef JX8P_H
#define JX8P_H
#include <stdint.h>
#include "patches.h"

#define JX8P_APR_LEN 67u                /* F0 41 35 0n 21 20 01, 59 data bytes, F7 */
#define JX8P_APR_DATA 59u               /* the tone: its name (10 bytes) then its parameters */

/* The tone in an APR message's data bytes d as a patch t: its name and every field. */
void jx8p_tone(const uint8_t d[JX8P_APR_DATA], patch *t);

/* DCO LFO DEPTH (DCO-1's and DCO-2's): a JX-8P byte's depth in cents, 4.72 cents a step, 127 = 599
 * (tools/jx8p.py's table); a MIDI CC takes the same law (#386). */
int32_t jx8p_lfo_pitch_cents(uint32_t byte);
/* The byte whose depth that law gives last at or below cents: 0 below the first, 127 at or above the last. */
uint32_t jx8p_lfo_pitch_byte(int32_t cents);

#endif
