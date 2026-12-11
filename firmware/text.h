/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Text helpers for the screen's lines (#451), main loop only: each writes at s, puts a NUL after what it
 * wrote, and returns where that NUL is, so the next one writes over it and a line is built by chaining
 * them. None runs from RAM text (engine/placement.h): no FM_HOT caller. */
#ifndef FM1_8P_TEXT_H
#define FM1_8P_TEXT_H

#include <stdint.h>

/* v in decimal */
static inline char *put_u(char *s, uint32_t v)
{
    char d[10];
    uint32_t n = 0;
    do {
        d[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n)
        *s++ = d[--n];
    *s = 0;
    return s;
}

/* the string t */
static inline char *put_s(char *s, const char *t)
{
    while (*t)
        *s++ = *t++;
    *s = 0;
    return s;
}

#endif
