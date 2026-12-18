/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Text helpers (text.h, #451). */
#include "text.h"

char *put_u(char *s, uint32_t v)
{
    char d[10];                         /* UINT32_MAX has 10 digits */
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

char *put_s(char *s, const char *t)
{
    while (*t)
        *s++ = *t++;
    *s = 0;
    return s;
}
