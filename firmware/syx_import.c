/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's SysEx import (firmware/syx_import.h). */
#include "syx_import.h"
#include "jx8p.h"

#define BANKS STORE_BANKS

void syx_init(syx_import *im)
{
    im->size = im->got = im->first = im->open = im->dirty = 0;
    im->count = im->dropped = im->failed = im->saved = im->refused = im->quiet = 0;
}

static uint32_t rd32(const uint8_t *b)
{
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

/* a slot as the panel numbers it, bank A 11..88 (two digits 1..8) or bank B 11..48 sent as 111..148,
 * as 0..95, or -1 */
static int32_t slot_index(uint32_t n)
{
    uint32_t b = n >= 100u, hi = n % 100u / 10u, lo = n % 10u;
    if (n >= 200u || hi < 1u || hi > (b ? 4u : 8u) || lo < 1u || lo > 8u)
        return -1;
    return (int32_t)(b * STORE_A_SLOTS + (hi - 1u) * 8u + lo - 1u);
}

/* the message at f[i] (an F0): its length up to and with its F7, or 0 when another F0 or the file's
 * end comes first */
static uint32_t msg_len(const uint8_t *f, uint32_t size, uint32_t i)
{
    uint32_t j;
    for (j = i + 1u; j < size; j++) {
        if (f[j] == 0xF7u)
            return j - i + 1u;
        if (f[j] >= 0x80u)                      /* (a status byte inside: F0 again, or anything else) */
            return 0;
    }
    return 0;
}

/* 1 when the message at m (len bytes, F0 .. F7) says it is a JX-8P tone: F0 41 35 0n 21 20 01 (other
 * Roland messages are skipped, as tools/jx8p.py skips them); is_apr: and has a tone's 67 bytes */
static int is_apr_head(const uint8_t *m, uint32_t len)
{
    return len >= 8u && m[1] == 0x41u && m[2] == 0x35u && (m[3] & 0xF0u) == 0 && m[4] == 0x21u &&
           m[5] == 0x20u && m[6] == 0x01u;
}
static int is_apr(uint32_t len) { return len == JX8P_APR_LEN; }

/* The whole file checked, then (put) its tones into the slots: the tones, or -SYX_E_* */
static int32_t tones(syx_import *im, play *p, int put)
{
    uint32_t i = 0, n = 0;
    while (i < im->size) {
        const uint8_t *m = im->buf + i;
        uint32_t len;
        if (*m != 0xF0u) {                      /* (between messages: skipped) */
            i++;
            continue;
        }
        len = msg_len(im->buf, im->size, i);
        if (!len)
            return -SYX_E_GARBLED;
        if (is_apr_head(m, len)) {
            if (!is_apr(len))
                return -SYX_E_GARBLED;
            if (put) {
                uint32_t s = im->first + n;
                if (s < STORE_USER_SLOTS) {
                    patch t;
                    store_patch sp;
                    uint32_t c;
                    jx8p_tone(m + 7, &t);
                    for (c = 0; c < STORE_NAME_LEN && t.name[c]; c++)   /* (10 at most: an APR's) */
                        sp.name[c] = t.name[c];
                    for (; c <= STORE_NAME_LEN; c++)
                        sp.name[c] = '\0';
                    patch_values(&t, sp.v);
                    store_slot_put(p->lib, s, &sp);
                    im->dirty |= 1u << (s / STORE_BANK_SLOTS);
                    im->count++;
                    if (s == p->prog)
                        p->prog_gone = 1;   /* what plays stays, no longer the slot's patch */
                } else
                    im->dropped++;
            }
            n++;
        }
        i += len;
    }
    return (int32_t)n;
}

static int take(syx_import *im, play *p, const uint8_t *m, uint32_t n, int busy)
{
    int32_t r;
    if (!n)
        return SYX_E_FRAME;
    switch (m[0]) {
    case 'B':
        im->open = 0;
        if (n < 9u)
            return SYX_E_FRAME;
        if (busy || !p->lib || !p->io || im->dirty)
            return SYX_E_BUSY;
        if (rd32(m + 1) > SYX_FILE_MAX)
            return SYX_E_BIG;
        if (slot_index(rd32(m + 5)) < 0)
            return SYX_E_SLOT;
        im->size = rd32(m + 1);
        im->first = (uint32_t)slot_index(rd32(m + 5));
        im->got = 0;
        im->open = 1;
        return SYX_OK;
    case 'D': {
        uint32_t at, k;
        if (!im->open)
            return SYX_E_ORDER;
        if (n < 5u) {
            im->open = 0;
            return SYX_E_FRAME;
        }
        at = rd32(m + 1);
        k = n - 5u;
        if (at > im->got) {                     /* a gap: a chunk lost */
            im->open = 0;
            return SYX_E_ORDER;
        }
        if (at > im->size || k > im->size - at) {
            im->open = 0;
            return SYX_E_BIG;
        }
        for (n = 0; n < k; n++)                 /* (a chunk sent again: the same bytes again) */
            im->buf[at + n] = m[5u + n];
        if (at + k > im->got)
            im->got = at + k;
        return SYX_OK;
    }
    case 'E':
        if (!im->open)
            return SYX_E_ORDER;
        im->open = 0;
        if (im->got < im->size)
            return SYX_E_SHORT;
        if (busy || !p->lib || !p->io || im->dirty)
            return SYX_E_BUSY;
        r = tones(im, p, 0);
        if (r < 0)
            return (int)-r;
        if (r == 0)
            return SYX_E_NONE;
        im->count = im->dropped = im->failed = im->saved = 0;
        (void)tones(im, p, 1);
        return SYX_OK;
    default:
        im->open = 0;
        return SYX_E_FRAME;
    }
}

int syx_data(syx_import *im, play *p, const uint8_t *m, uint32_t n, int busy)
{
    int rc = take(im, p, m, n, busy);
    im->quiet = rc == SYX_E_ORDER && im->refused;
    if (n && m[0] == 'B' && rc == SYX_OK)
        im->refused = 0;
    else if (rc)
        im->refused = 1;
    return rc;
}

/* A bank's write failed: the slots hold what flash has, when flash still has the bank; when the
 * write took the bank with it (erased, then not written), RAM keeps them, their only copy (the next
 * save into the bank writes them). The slot playing, if in it, no longer holds its sound. */
static void write_failed(syx_import *im, play *p, uint32_t b)
{
    im->failed = 1;
    if (!store_bank_in_flash(p->io, b))
        return;
    store_lib_load_bank(p->lib, p->io, b);
    if (p->prog < STORE_USER_SLOTS && p->prog / STORE_BANK_SLOTS == b)
        p->prog_gone = 1;
}

uint32_t syx_tick(syx_import *im, play *p)
{
    uint32_t b;
    if (!im->dirty || !play_silent(p))
        return SYX_TICK_NONE;
    for (b = 0; !(im->dirty >> b & 1u); b++)
        ;
    im->dirty &= ~(1u << b);
    if (store_bank_save(p->lib, p->io, b) != 0)
        write_failed(im, p, b);
    else
        im->saved |= 1u << b;
    if (im->dirty)
        return SYX_TICK_NONE;                   /* (the next bank on a later pass: one stall each) */
    return im->failed ? SYX_TICK_FAILED : SYX_TICK_WRITTEN;
}

void syx_flush(syx_import *im, play *p)
{
    uint32_t b;
    im->open = 0;
    for (b = 0; b < BANKS; b++)
        if (im->dirty >> b & 1u && store_bank_save(p->lib, p->io, b) != 0)
            write_failed(im, p, b);
    im->dirty = 0;
}

/* n's digits at s: past them */
static char *put_u(char *s, uint32_t n)
{
    if (n >= 10u)
        s = put_u(s, n / 10u);
    *s++ = (char)('0' + n % 10u);
    return s;
}

static char *put_s(char *s, const char *t)
{
    while (*t)
        *s++ = *t++;
    return s;
}

/* user slot s (0..95) as the panel numbers it into t, A11..A88 or B11..B48; -> past it */
static char *panel(char *t, uint32_t s)
{
    uint32_t i = s < STORE_A_SLOTS ? s : s - STORE_A_SLOTS;
    *t++ = s < STORE_A_SLOTS ? 'A' : 'B';
    *t++ = (char)('1' + i / 8u);
    *t++ = (char)('1' + i % 8u);
    return t;
}

void syx_note(const syx_import *im, char *s)
{
    if (im->failed || !im->count) {
        *put_s(s, im->saved ? "IMPORT PART SAVED" : "IMPORT NOT SAVED") = '\0';
        return;
    }
    s = put_s(s, "IMPORTED ");
    s = put_u(s, im->count);
    *s++ = ' ';
    s = panel(s, im->first);
    *s++ = '-';
    *panel(s, im->first + im->count - 1u) = '\0';
}

const char *syx_refusal(int code)
{
    switch (code) {
    case SYX_E_SLOT: return "IMPORT: NO SLOT (A11..B48)";
    case SYX_E_GARBLED: return "IMPORT: BAD FILE";
    case SYX_E_NONE: return "IMPORT: NO JX-8P TONES";
    case SYX_E_BUSY: return "IMPORT: BUSY, TRY AGAIN";
    case SYX_E_BIG: return "IMPORT: FILE TOO BIG";
    default: return "IMPORT: SEND BROKE OFF";   /* a frame out of order, or the file cut short */
    }
}
