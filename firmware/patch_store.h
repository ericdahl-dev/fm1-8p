/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p patch storage: the user's patches (#3, #48), a record each (patch_codec.h) in fm1-dock's flash.
 * Plain C, no host code: the module glue moves the banks, and the desktop tests run the rest. */
#ifndef PATCH_STORE_H
#define PATCH_STORE_H
#include <stdint.h>
#include "patch_codec.h"
#include "slot_bank.h"

#define STORE_SLOT_BYTES SB_SLOT_BYTES   /* one slot in a flash bank: 32 a bank */

/* The user slots (interaction.md): bank A 11..88 (slots 0..63) and bank B 11..48 (64..95), 32 to a
 * flash bank: fm1-dock's banks 1 and 2 (A) and 5 (B; the patterns have 3 and 4). */
#define STORE_BANKS 3u
#define STORE_BANK_SLOTS SB_BANK_SLOTS
#define STORE_USER_SLOTS (STORE_BANKS * STORE_BANK_SLOTS)
#define STORE_A_SLOTS 64u               /* bank A: 11..88; bank B from here */
#define STORE_BANK_BYTES SB_BANK_BYTES

/* The user slots in RAM: each bank's image as it is in flash (slot_bank.h). A slot past the last (96
 * and on) holds nothing: it reads empty, and a write or a delete there fails. */
typedef struct {
    uint8_t img[STORE_BANKS][STORE_BANK_BYTES];
} store_lib;

/* At power-on: the banks from flash (a bank not there: every slot empty). */
void store_lib_load(store_lib *l, const store_io *io);
/* One of them, b (0..2): a bank's read is a draw call's work (visual.md's 5 ms) */
void store_lib_load_bank(store_lib *l, const store_io *io, uint32_t b);
/* User slot s (0..95) into p: 0, or -1 when it is empty. */
int store_slot_read(const store_lib *l, uint32_t s, store_patch *p);
/* 1 when user slot s holds a patch */
int store_slot_used(const store_lib *l, uint32_t s);
/* p into user slot s, and its bank to flash: 0, or -1 when the write failed (the slot is then as
 * it was). */
int store_slot_write(store_lib *l, const store_io *io, uint32_t s, const store_patch *p);
/* Empties user slot s (#303), and its bank to flash: 0, or -1 when the write failed (the slot is
 * then as it was). */
int store_slot_clear(store_lib *l, const store_io *io, uint32_t s);
/* p into user slot s in RAM only (an import's many slots, then each bank written once) */
void store_slot_put(store_lib *l, uint32_t s, const store_patch *p);
/* user bank b (0..2) to flash as RAM has it: 0, or -1 when the write failed */
int store_bank_save(const store_lib *l, const store_io *io, uint32_t b);
/* 1 when flash holds user bank b (0..2): saved once, and not taken by a failed write since */
int store_bank_in_flash(const store_io *io, uint32_t b);

#endif
