/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Patch identity (#445), main loop only: the program playing, its name and whether its user slot still
 * holds what plays, and the user slots (patch_store.h) with their flash. As pattern_now is for the
 * patterns. Every write to a user slot goes through here, so a delete, an import or a bank read back
 * over the slot playing marks what plays no longer saved in one place; a save of what plays sets the
 * program (patch_now_set). The values themselves (stored, the edit buffer, compare) stay in play for now;
 * play asks this module which program plays and tells it when another one loads. Plain C, no host code. */
#ifndef FM1_8P_PATCH_NOW_H
#define FM1_8P_PATCH_NOW_H

#include <stdint.h>
#include "patches.h"
#include "patch_store.h"

/* Programs, as PRESETS goes through them: the user slots 0..95 (A11..A88, B11..B48), then P1.. (the
 * factory patches) from PLAY_PROG_P. */
#define PLAY_PROG_P STORE_USER_SLOTS
#define PLAY_PROGS (PLAY_PROG_P + PATCH_COUNT)

typedef struct {
    store_lib *lib;                     /* the user slots, NULL until all their banks are read */
    store_lib *lib_attached;            /* attached, being read (one bank a patch_now_read_tick) */
    const store_io *io;                 /* their flash */
    uint32_t bank;                      /* the next bank patch_now_read_tick reads */
    uint32_t prog;                      /* the program playing (PLAY_PROG_P + n: P n+1) */
    uint32_t gone;                      /* 1 when its slot no longer holds what plays (#303): edited */
    char name[STORE_NAME_LEN + 1u];     /* its name */
} patch_now;

/* No slots, program prog named `name` (cut to STORE_NAME_LEN) playing, saved. */
void patch_now_init(patch_now *n, uint32_t prog, const char *name);
/* At init: the user slots and their flash, not read yet (init stays fixed work). */
void patch_now_attach(patch_now *n, store_lib *lib, const store_io *io);
/* main loop, each draw until it gives 0: reads the attached slots' next bank (about 4 ms: one a call);
 * 1 when it read one, 0 when there is none to read. After the last, the slots are ready. */
uint32_t patch_now_read_tick(patch_now *n);
/* 1 when the slots are read and have their flash. */
uint32_t patch_now_ready(const patch_now *n);
/* 1 while attached slots wait to be read (patch_now_read_tick has a bank to read). */
uint32_t patch_now_pending(const patch_now *n);

/* Program q playing now, named `name`: a load, or a save of what plays into slot q. Saved again. */
void patch_now_set(patch_now *n, uint32_t q, const char *name);
uint32_t patch_now_prog(const patch_now *n);
/* its name into name (STORE_NAME_LEN + 1 chars), or as text that stays (the screen's) */
void patch_now_name(const patch_now *n, char *name);
const char *patch_now_name_text(const patch_now *n);
/* 1 when the program's slot was emptied or written over since it loaded: what plays is not saved. */
uint32_t patch_now_gone(const patch_now *n);
/* The program `clicks` steps from `from`, over the user slots that hold a patch and the P group,
 * wrapping. */
uint32_t patch_now_step(const patch_now *n, uint32_t from, int32_t clicks);

/* The user slots (patch_store.h's). Not read yet: none used, -1 for the rest (writes need the flash too). */
int patch_now_slot_used(const patch_now *n, uint32_t s);
int patch_now_slot_read(const patch_now *n, uint32_t s, store_patch *p);
/* s into slot s and its bank to flash: 0, or -1 (nothing changes then). The program playing stays as
 * it is: a save of what plays sets it (patch_now_set). */
int patch_now_slot_write(patch_now *n, uint32_t s, const store_patch *p);
/* Empties slot s (#303): 0, or -1 when the write failed (nothing changes then). */
int patch_now_slot_clear(patch_now *n, uint32_t s);
/* p into slot s in RAM only (an import's many, each bank then written once: patch_now_bank_save). */
void patch_now_slot_put(patch_now *n, uint32_t s, const store_patch *p);
/* Bank b to flash as RAM has it: 0, or -1. */
int patch_now_bank_save(const patch_now *n, uint32_t b);
/* 1 when flash holds bank b. */
int patch_now_bank_in_flash(const patch_now *n, uint32_t b);
/* Bank b read back from flash, when flash holds it (a write that failed: RAM as flash has it): 0, or -1
 * when flash does not (RAM keeps its slots, their only copy). */
int patch_now_bank_reload(patch_now *n, uint32_t b);

#endif
