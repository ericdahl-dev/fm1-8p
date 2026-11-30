/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p slot banks (slot_bank.h). */
#include "slot_bank.h"

void sb_load_bank(slot_bank *k, const store_io *io, uint32_t base, uint32_t b)
{
    uint32_t i;
    if (b >= SB_BANKS)
        return;
    for (i = 0; i < SB_BANK_BYTES; i++)         /* no bank, or a short one: empty slots */
        k->img[b][i] = 0;
    (void)io->load(io->ctx, base + b, k->img[b], SB_BANK_BYTES);
}

/* slot s's record, or NULL past the last: the one index check */
static uint8_t *slot_at(slot_bank *k, uint32_t s)
{
    if (s >= SB_SLOTS)
        return 0;
    return k->img[s / SB_BANK_SLOTS] + SB_SLOT_BYTES * (s % SB_BANK_SLOTS);
}

const uint8_t *sb_slot(const slot_bank *k, uint32_t s)
{
    return slot_at((slot_bank *)k, s);
}

int sb_slot_set(slot_bank *k, const store_io *io, uint32_t base, uint32_t s, sb_encode enc,
                const void *a, const void *b)
{
    uint32_t i;
    uint8_t *rec = slot_at(k, s), was[SB_SLOT_BYTES];
    if (!rec)
        return -1;
    for (i = 0; i < SB_SLOT_BYTES; i++)
        was[i] = rec[i];
    if (enc)
        enc(rec, a, b);
    else
        for (i = 0; i < SB_SLOT_BYTES; i++)
            rec[i] = 0;
    if (sb_bank_save(k, io, base, s / SB_BANK_SLOTS) == 0)
        return 0;
    for (i = 0; i < SB_SLOT_BYTES; i++)         /* not written: RAM keeps what flash has */
        rec[i] = was[i];
    return -1;
}

void sb_slot_put(slot_bank *k, uint32_t s, sb_encode enc, const void *a, const void *b)
{
    uint8_t *rec = slot_at(k, s);
    if (rec)
        enc(rec, a, b);
}

int sb_bank_save(const slot_bank *k, const store_io *io, uint32_t base, uint32_t b)
{
    if (b >= SB_BANKS)
        return -1;
    return io->save(io->ctx, base + b, k->img[b], SB_BANK_BYTES);
}

int sb_bank_in_flash(const store_io *io, uint32_t base, uint32_t b)
{
    uint8_t none;
    return b < SB_BANKS && io->load(io->ctx, base + b, &none, 0) >= 0;
}
