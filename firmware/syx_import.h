/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's SysEx import: a file of JX-8P tones (APR messages, F0 41 35 0n 21 20 01 .. F7) from the
 * computer (fm1-dock's tools/dock.py send FILE --arg SLOT) into the user slots, from SLOT (A 11..88,
 * B 111..148) on.
 * The file comes in as fm1-dock's MODULE frames ('B' [size][arg], 'D' [at][bytes], 'E': hb_module.h),
 * is checked whole at 'E' and taken whole or not at all; then each flash bank it touched is written
 * once, when nothing sounds (a bank's save stalls the sound ~100 ms). Plain C, no host code. */
#ifndef SYX_IMPORT_H
#define SYX_IMPORT_H
#include <stdint.h>
#include "play.h"

#define SYX_FILE_MAX 16384u             /* a file's bytes at most (a 128-tone dump with its program writes: 9984) */

/* syx_data's answers: 0 taken, else why not (the code fm1-dock sends back to the computer) */
enum {
    SYX_OK = 0,
    SYX_E_FRAME = 1,                    /* not a frame of a file ('B', 'D', 'E') */
    SYX_E_ORDER = 2,                    /* 'D' or 'E' with no 'B', or a 'D' past what came */
    SYX_E_BIG = 3,                      /* the file is over SYX_FILE_MAX, or a 'D' past its size */
    SYX_E_SLOT = 4,                     /* --arg is no user slot: A 11..88, B 111..148 (0: none given) */
    SYX_E_GARBLED = 5,                  /* a message without its F7, or a tone that is not 67 bytes of 7-bit data */
    SYX_E_NONE = 6,                     /* no tone in the file */
    SYX_E_BUSY = 7,                     /* the slots are still being read, SAVE is open or waiting, or an import
                                         * still waits to be written */
    SYX_E_SHORT = 8                     /* 'E' before all of the file came */
};

typedef struct {
    uint8_t buf[SYX_FILE_MAX];
    uint32_t size;                      /* the file's size, from 'B' */
    uint32_t got;                       /* its bytes that came, from 0 */
    uint32_t first;                     /* the first user slot, 0..95 */
    uint32_t open;                      /* 1: a 'B' came, no 'E' yet */
    uint32_t dirty;                     /* bit b: user bank b (0..2) waits to be written */
    uint32_t count;                     /* the tones the last import put in */
    uint32_t dropped;                   /* and those past B48, left out */
    uint32_t failed;                    /* 1: a bank of the last import was not written */
    uint32_t saved;                     /* bit b: user bank b of the last import was written */
    uint32_t refused;                   /* 1: a frame was refused since the last 'B' taken */
    uint32_t quiet;                     /* 1: the last refusal only follows one before it (the rest of a
                                         * refused file, from a sender that goes on): not news */
} syx_import;

void syx_init(syx_import *im);
/* One MODULE frame m (n bytes), main loop. At 'E' the tones go into p's user slots in RAM (PRESETS
 * and program change find them at once) and their banks wait for syx_tick. busy: the UI can't take
 * one now (SAVE open or waiting). */
int syx_data(syx_import *im, play *p, const uint8_t *m, uint32_t n, int busy);

enum { SYX_TICK_NONE = 0, SYX_TICK_WRITTEN = 1, SYX_TICK_FAILED = 2 };
/* Main loop, often: while nothing sounds, a bank that waits is written. SYX_TICK_WRITTEN when the
 * last one is; SYX_TICK_FAILED when one failed (its slots then hold what flash has). */
uint32_t syx_tick(syx_import *im, play *p);

/* Switched away (release): every bank that waits is written now, sounding or not (the notes are cut
 * then, and the RAM slots go with the module); a file half sent is dropped. */
void syx_flush(syx_import *im, play *p);
/* After SYX_TICK_WRITTEN or _FAILED: the screen's note into s (24 bytes): "IMPORTED 32 11-48",
 * "IMPORT NOT SAVED", or with two banks and one written "IMPORT PART SAVED" */
void syx_note(const syx_import *im, char *s);
/* a refusal's reason (syx_data's code), as the screen says it */
const char *syx_refusal(int code);

#endif
