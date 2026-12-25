/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Text helpers for the screen's lines (#451), main loop only: each writes at s, puts a NUL after what it
 * wrote, and returns where that NUL is, so the next one writes over it and a line is built by chaining
 * them. Out of line in text.c (-Os on the FM-1): inlined, they cost the ui module 1.7 KB. None runs
 * from RAM text (engine/placement.h): no FM_HOT caller. */
#ifndef FM1_8P_TEXT_H
#define FM1_8P_TEXT_H

#include <stdint.h>

/* v in decimal */
char *put_u(char *s, uint32_t v);
/* the string t */
char *put_s(char *s, const char *t);

#endif
