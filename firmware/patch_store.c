/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p patch storage: the user slots, a record each (patch_codec.c), in fm1-dock's banks. */
#include "patch_store.h"

typedef char store_a_slot_is_a_record[STORE_SLOT_BYTES == PATCH_REC_BYTES ? 1 : -1];

static const uint8_t IDX[STORE_BANKS] = { 1u, 2u, 5u };   /* fm1-dock's bank idx of banks 0..2 */

/* the slot bank's view of l */
static slot_bank view(const store_lib *l)
{
    slot_bank k;
    k.img = (uint8_t (*)[SB_BANK_BYTES])(l ? l->img : 0);
    k.banks = STORE_BANKS;
    k.idx = IDX;
    return k;
}

void store_lib_load_bank(store_lib *l, const store_io *io, uint32_t b)
{
    slot_bank k = view(l);
    sb_load_bank(&k, io, b);
}

void store_lib_load(store_lib *l, const store_io *io)
{
    uint32_t b;
    for (b = 0; b < STORE_BANKS; b++)
        store_lib_load_bank(l, io, b);
}

int store_slot_read(const store_lib *l, uint32_t s, store_patch *p)
{
    slot_bank k = view(l);
    const uint8_t *rec = sb_slot(&k, s);
    return rec ? store_decode(rec, STORE_SLOT_BYTES, p) : -1;
}

int store_slot_used(const store_lib *l, uint32_t s)
{
    slot_bank k = view(l);
    const uint8_t *rec = sb_slot(&k, s);
    return rec && store_is_record(rec, STORE_SLOT_BYTES);
}

/* a patch's record, for the slot bank */
static void patch_rec(uint8_t *rec, const void *p, const void *unused)
{
    (void)unused;
    (void)store_encode(p, rec);
}

int store_slot_write(store_lib *l, const store_io *io, uint32_t s, const store_patch *p)
{
    slot_bank k = view(l);
    return sb_slot_set(&k, io, s, patch_rec, p, 0);
}

int store_slot_clear(store_lib *l, const store_io *io, uint32_t s)
{
    slot_bank k = view(l);
    return sb_slot_set(&k, io, s, 0, 0, 0);
}

void store_slot_put(store_lib *l, uint32_t s, const store_patch *p)
{
    slot_bank k = view(l);
    sb_slot_put(&k, s, patch_rec, p, 0);
}

int store_bank_save(const store_lib *l, const store_io *io, uint32_t b)
{
    slot_bank k = view(l);
    return sb_bank_save(&k, io, b);
}

int store_bank_in_flash(const store_io *io, uint32_t b)
{
    slot_bank k = view(0);
    return sb_bank_in_flash(&k, io, b);
}
