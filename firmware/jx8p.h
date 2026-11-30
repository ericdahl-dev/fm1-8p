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

#endif
