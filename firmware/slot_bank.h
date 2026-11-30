/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p slot banks: 64 slots of a flash record each, 32 to one of fm1-dock's banks, kept in RAM as
 * flash has them. The user patches (patch_store.h, banks 1 and 2) and the patterns (pattern_store.h,
 * banks 3 and 4) are two of them; each store brings its first bank's idx and its record codec. This
 * module owns the rest: loading a bank, a slot's place and its index check, and the save that leaves
 * RAM as flash has it when the write fails. Plain C, no host code; the module glue passes the flash. */
#ifndef SLOT_BANK_H
#define SLOT_BANK_H
#include <stdint.h>

#define SB_SLOT_BYTES 248u              /* one slot's record */
#define SB_BANK_SLOTS 32u
#define SB_BANKS 2u
#define SB_SLOTS (SB_BANKS * SB_BANK_SLOTS)
#define SB_BANK_BYTES (SB_BANK_SLOTS * SB_SLOT_BYTES)

/* The flash, as fm1-dock's bank_load_n / bank_save_n (hb_module.h) or a test's fake: load gives the
 * bytes read (-1: no such bank), save 0 or -1. */
typedef struct {
    int (*load)(void *ctx, uint32_t idx, void *p, uint32_t n);
    int (*save)(void *ctx, uint32_t idx, const void *p, uint32_t n);
    void *ctx;
} store_io;

/* The slots in RAM: each bank's image as it is in flash. */
typedef struct {
    uint8_t img[SB_BANKS][SB_BANK_BYTES];
} slot_bank;

/* Writes a slot's record into rec (SB_SLOT_BYTES), from what a store's caller passed (a, b). */
typedef void (*sb_encode)(uint8_t *rec, const void *a, const void *b);

/* Bank b (0, 1) from flash bank idx base + b; a bank not there, or a short one: empty slots. */
void sb_load_bank(slot_bank *k, const store_io *io, uint32_t base, uint32_t b);
/* Slot s's record (SB_SLOT_BYTES), or NULL for a slot past the last. */
const uint8_t *sb_slot(const slot_bank *k, uint32_t s);
/* Slot s becomes enc's record, or (enc NULL) empty: zeros, as a bank never saved reads; then its bank
 * to flash: 0, or -1 when s is past the last or the write failed (the slot is then as it was). */
int sb_slot_set(slot_bank *k, const store_io *io, uint32_t base, uint32_t s, sb_encode enc,
                const void *a, const void *b);
/* Slot s becomes enc's record (enc not NULL) in RAM only (an import's many slots, then each bank
 * written once); a slot past the last takes nothing. */
void sb_slot_put(slot_bank *k, uint32_t s, sb_encode enc, const void *a, const void *b);
/* Bank b (0, 1) to flash bank base + b as RAM has it: 0, or -1 when b is past the last or the write
 * failed. */
int sb_bank_save(const slot_bank *k, const store_io *io, uint32_t base, uint32_t b);
/* 1 when flash holds bank base + b (b 0, 1): saved once, and not taken by a failed write since. */
int sb_bank_in_flash(const store_io *io, uint32_t base, uint32_t b);

#endif
