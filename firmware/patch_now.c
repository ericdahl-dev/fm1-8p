/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p patch identity (patch_now.h). */
#include "patch_now.h"

/* the program's name, at most STORE_NAME_LEN chars (play.c's loops, as they were) */
static void set_name(patch_now *n, const char *s)
{
    uint32_t i;
    for (i = 0; i < STORE_NAME_LEN && s[i]; i++)
        n->name[i] = s[i];
    for (; i <= STORE_NAME_LEN; i++)
        n->name[i] = 0;
}

void patch_now_init(patch_now *n, uint32_t prog, const char *name)
{
    n->lib = n->lib_attached = 0;
    n->io = 0;
    n->bank = 0;
    patch_now_set(n, prog, name);
}

void patch_now_attach(patch_now *n, store_lib *lib, const store_io *io)
{
    n->lib_attached = lib;
    n->io = io;
}

uint32_t patch_now_read_tick(patch_now *n)
{
    if (!n->lib_attached)
        return 0;
    store_lib_load_bank(n->lib_attached, n->io, n->bank);
    if (++n->bank == STORE_BANKS) {
        n->lib = n->lib_attached;
        n->lib_attached = 0;
        n->bank = 0;
    }
    return 1;
}

uint32_t patch_now_ready(const patch_now *n)
{
    return n->lib && n->io;
}

uint32_t patch_now_pending(const patch_now *n)
{
    return n->lib_attached != 0;
}

void patch_now_set(patch_now *n, uint32_t q, const char *name)
{
    n->prog = q;
    n->gone = 0;
    set_name(n, name);
}

uint32_t patch_now_prog(const patch_now *n) { return n->prog; }

void patch_now_name(const patch_now *n, char *name)
{
    uint32_t i;
    for (i = 0; i <= STORE_NAME_LEN; i++)
        name[i] = n->name[i];
}

const char *patch_now_name_text(const patch_now *n) { return n->name; }

uint32_t patch_now_gone(const patch_now *n) { return n->gone; }

uint32_t patch_now_step(const patch_now *n, uint32_t from, int32_t clicks)
{
    int32_t way = clicks > 0 ? 1 : -1;
    uint32_t q = from, k;
    for (; clicks; clicks -= way)
        for (k = 0; k < PLAY_PROGS; k++) {      /* the next program that holds a patch */
            q = (q + (way > 0 ? 1u : PLAY_PROGS - 1u)) % PLAY_PROGS;
            if (q >= PLAY_PROG_P || (n->lib && store_slot_used(n->lib, q)))
                break;
        }
    return q;
}

/* slot s, when it is the program playing, no longer holds what plays */
static void written_over(patch_now *n, uint32_t s)
{
    if (s == n->prog)
        n->gone = 1;
}

int patch_now_slot_used(const patch_now *n, uint32_t s)
{
    return n->lib && store_slot_used(n->lib, s);   /* (reads: the slots alone, as play's were) */
}

int patch_now_slot_read(const patch_now *n, uint32_t s, store_patch *p)
{
    return n->lib ? store_slot_read(n->lib, s, p) : -1;
}

int patch_now_slot_write(patch_now *n, uint32_t s, const store_patch *p)
{
    if (!patch_now_ready(n) || s >= STORE_USER_SLOTS)
        return -1;
    return store_slot_write(n->lib, n->io, s, p);
}

int patch_now_slot_clear(patch_now *n, uint32_t s)
{
    if (!patch_now_ready(n) || s >= STORE_USER_SLOTS || store_slot_clear(n->lib, n->io, s) != 0)
        return -1;
    written_over(n, s);                         /* what plays stays, no longer a saved patch */
    return 0;
}

void patch_now_slot_put(patch_now *n, uint32_t s, const store_patch *p)
{
    if (!patch_now_ready(n) || s >= STORE_USER_SLOTS)
        return;
    store_slot_put(n->lib, s, p);
    written_over(n, s);
}

int patch_now_bank_save(const patch_now *n, uint32_t b)
{
    return patch_now_ready(n) ? store_bank_save(n->lib, n->io, b) : -1;
}

int patch_now_bank_in_flash(const patch_now *n, uint32_t b)
{
    return n->io && store_bank_in_flash(n->io, b);
}

int patch_now_bank_reload(patch_now *n, uint32_t b)
{
    if (!patch_now_ready(n) || b >= STORE_BANKS || !store_bank_in_flash(n->io, b))
        return -1;
    store_lib_load_bank(n->lib, n->io, b);
    if (n->prog < STORE_USER_SLOTS && n->prog / STORE_BANK_SLOTS == b)
        n->gone = 1;
    return 0;
}
