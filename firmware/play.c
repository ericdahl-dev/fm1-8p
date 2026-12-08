/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "play.h"

/* A compiler barrier: the stores (or loads) before it are done before those after it. The main loop
 * and the audio interrupt share one core, so this is all the queue needs: an entry is written before
 * the head that publishes it, and read after the head that says it is there. */
#define BARRIER() __asm__ volatile("" ::: "memory")

static void load_stored(play *p);

const patch *play_patch(const play *p) { return p->patch; }

uint32_t play_prog(const play *p) { return patch_now_prog(&p->now); }

void play_prog_name(const play *p, char *name)
{
    patch_now_name(&p->now, name);
}

patch_now *play_program(play *p)
{
    return &p->now;
}

#define PC_P 64u                        /* the P group's first PC, as before bank B */
#define PC_B (PC_P + PATCH_COUNT)       /* bank B's first PC */

uint32_t play_pc_prog(uint32_t pc)
{
    if (pc < STORE_A_SLOTS)
        return pc;
    if (pc < PC_B)
        return PLAY_PROG_P + (pc - PC_P);
    if (pc < PC_B + (STORE_USER_SLOTS - STORE_A_SLOTS))
        return STORE_A_SLOTS + (pc - PC_B);
    return PLAY_PROGS;
}

uint32_t play_prog_pc(uint32_t q)
{
    if (q < STORE_A_SLOTS)
        return q;
    if (q < PLAY_PROG_P)
        return PC_B + (q - STORE_A_SLOTS);
    if (q < PLAY_PROGS)
        return PC_P + (q - PLAY_PROG_P);
    return 128u;
}

int play_load_prog(play *p, uint32_t q)
{
    static store_patch s;                       /* main loop only */
    uint32_t f;
    if (q >= PLAY_PROGS)
        return -1;
    if (q >= PLAY_PROG_P) {
        play_load_patch(p, q - PLAY_PROG_P);
        return 0;
    }
    if (patch_now_slot_read(&p->now, q, &s) != 0)
        return -1;
    p->loading = 1;
    BARRIER();
    for (f = 0; f < FM_PARAM_COUNT; f++)
        p->stored[f] = s.v[f];
    load_stored(p);
    patch_now_set(&p->now, q, s.name);
    play_load_end(p);
    return 0;
}

void play_attach_store(play *p, store_lib *lib, const store_io *io)
{
    patch_now_attach(&p->now, lib, io);
    p->io = io;
}

void play_attach_patterns(play *p, pat_lib *lib)
{
    p->plib_attached = lib;
}

uint32_t play_store_tick(play *p)
{
    if (patch_now_read_tick(&p->now)) {         /* the user slots' banks: here, not in init (#185) */
        p->store_read++;
        return 1;
    }
    if (p->plib_attached && p->io) {            /* the pattern slots', then slot 0 into the sequencer */
        pat_lib_load_bank(p->plib_attached, p->io, p->store_bank);
        p->store_read++;
        if (++p->store_bank == PAT_SLOTS / STORE_BANK_SLOTS) {
            p->plib = p->plib_attached;
            p->plib_attached = 0;
            p->store_bank = 0;
            pattern_attach(&p->pat, p->plib, p->io);   /* and the running slot (0) loads */
        }
        return 1;
    }
    return 0;
}

uint32_t play_store_pending(const play *p)
{
    return patch_now_pending(&p->now) || (p->plib_attached && p->io);
}

uint32_t play_store_progress(const play *p)
{
    return p->store_read;
}

pattern_now *play_patterns(play *p)
{
    return &p->pat;
}

int play_delete(play *p, uint32_t dest)
{
    return patch_now_slot_clear(&p->now, dest);   /* what plays stays, no longer a saved patch */
}

uint32_t play_silent(const play *p)
{
    return p->sounding == 0 && p->head == p->tail && !seq_playing(&p->seq);
}

seq *play_seq(play *p)
{
    return &p->seq;
}

void play_snapshot(const play *p, const char *name, store_patch *s)
{
    uint32_t i;
    for (i = 0; i < FM_PARAM_COUNT; i++)
        s->v[i] = p->comparing ? p->edit[i] : p->target[i];
    for (i = 0; i < STORE_NAME_LEN && name[i]; i++)
        s->name[i] = name[i];
    for (; i <= STORE_NAME_LEN; i++)
        s->name[i] = 0;
}

int play_save(play *p, uint32_t dest, const store_patch *s)
{
    uint32_t i;
    int same = 1;
    if (patch_now_slot_write(&p->now, dest, s) != 0)
        return -1;
    for (i = 0; i < FM_PARAM_COUNT; i++)
        same &= (p->comparing ? p->edit[i] : p->target[i]) == s->v[i];
    if (same) {                                 /* what plays is what was saved: the slot's patch */
        for (i = 0; i < FM_PARAM_COUNT; i++)
            p->stored[i] = s->v[i];
        patch_now_set(&p->now, dest, s->name);
    }
    return 0;
}

uint32_t play_prog_step(const play *p, uint32_t from, int32_t clicks)
{
    return patch_now_step(&p->now, from, clicks);
}

int play_init(play *p)
{
    uint32_t i;
    p->head = p->tail = 0;
    p->lost = p->lost_seen = 0;
    p->last_note = -1;
    p->oct = 0;
    p->loading = p->loads = p->loads_seen = 0;
    p->io = 0;
    p->sounding = 0;
    for (i = 0; i < 4u; i++)
        p->voiced[i] = 0;
    p->voiced_upto = p->voiced_gen = 0;
    for (i = 0; i < PLAY_KEYS; i++) {
        p->key_on_at[i] = 0;
        p->key_queued[i] = 0;
    }
    p->comparing = 0;
    p->live_mod = 0;
    seq_init(&p->seq);
    p->plib = p->plib_attached = 0;
    p->store_bank = p->store_read = 0;
    pattern_init(&p->pat, &p->seq);
    patch_now_init(&p->now, PLAY_PROG_P + PATCH_SOUNDTRACK, PATCHES[PATCH_SOUNDTRACK].name);   /* no slots */
    if (fm_engine_init(&p->engine, PLAY_FS, PLAY_VOICES) != FM_OK ||
        fm_engine_set_output_shift(&p->engine, FM_OUT_SHIFT_DEVICE) != FM_OK)   /* the module's gain (#342) */
        return -1;
    p->patch = &PATCHES[PATCH_SOUNDTRACK];
    patch_values(p->patch, p->stored);
    for (i = 0; i < FM_PARAM_COUNT; i++) {
        if (fm_engine_set_param(&p->engine, (uint16_t)i, p->stored[i]) != FM_OK)
            return -1;
        p->target[i] = p->stored[i];
    }
    for (i = 0; i < PLAY_PARAM_WORDS; i++)
        p->asked[i] = 0;
    return 0;
}

/* Main loop: one event into the queue. When it is full the event is dropped and counted: the next
 * render then lets the pedal up, lets every note go and centers the bend, so a lost pedal-up, note
 * off or bend center never leaves the synth stuck. */
static void put(play *p, uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t h = p->head;
    if (d1 > 127u || d2 > 127u)                 /* not MIDI data */
        return;
    if (h - p->tail >= PLAY_QUEUE) {
        p->lost = p->lost + 1u;
        return;
    }
    p->queue[h % PLAY_QUEUE] = st << 16 | d1 << 8 | d2;
    HANDOFF_GAP("put", 1);
    BARRIER();
    p->head = h + 1u;                           /* after the entry: the ISR never reads it early */
    if (st == 0x90u && d2 != 0u)                /* queued: it will sound */
        p->last_note = (int32_t)d1;
}

/* Audio interrupt: one event into the engine. */
static void apply(play *p, uint32_t ev)
{
    uint8_t d1 = (uint8_t)(ev >> 8 & 0x7Fu), d2 = (uint8_t)(ev & 0x7Fu);
    switch (ev >> 16) {
    case 0x90u: fm_engine_note_on(&p->engine, d1, d2); break;
    case 0x80u: fm_engine_note_off(&p->engine, d1); break;
    case 0xB0u:
        if (d1 == 1u || d1 == 121u)             /* the live wheel, for a stopping sequencer (#42) */
            p->live_mod = d1 == 1u ? d2 : 0u;
        fm_engine_controller(&p->engine, d1, d2);
        break;
    case 0xE0u: fm_engine_pitch_bend(&p->engine, (uint16_t)(d2 << 7 | d1)); break;
    default: break;
    }
}

void play_note(play *p, uint32_t note, uint32_t vel)
{
    put(p, 0x90u, note, vel);
}

void play_midi(play *p, uint32_t st, uint32_t d1, uint32_t d2)
{
    switch (st & 0xF0u) {
    case 0x90u:
    case 0x80u:
    case 0xB0u:
    case 0xE0u: put(p, st & 0xF0u, d1, d2); break;
    default: break;
    }
}

void play_note_name(int32_t note, char *s)
{
    static const char NAME[12][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const char *p;
    int32_t octave;
    if (note < 0 || note > 127) {
        s[0] = '-', s[1] = '-', s[2] = 0;
        return;
    }
    for (p = NAME[note % 12]; *p; p++)
        *s++ = *p;
    octave = note / 12 - 1;
    if (octave < 0)
        *s++ = '-', octave = -octave;
    *s++ = (char)('0' + octave);
    *s = 0;
}

/* the engine's next value for id, which the ISR applies */
static void set_target(play *p, uint16_t id, int32_t value)
{
    uint32_t a;
    p->target[id] = value;
    BARRIER();                                  /* the value before its bit: the ISR never sees an old one */
    a = p->asked[id >> 5];                      /* (the read and the write of the |=, apart: the ISR may run */
    HANDOFF_GAP("asked", 1);                    /* between them, handoff_test.h) */
    p->asked[id >> 5] = a | 1u << (id & 31u);
}

void play_set_param(play *p, uint16_t id, int32_t value)
{
    const fm_param_info *in = fm_param_info_get(id);
    if (!in)
        return;
    value = value < in->min ? in->min : value > in->max ? in->max : value;
    if (p->comparing)                           /* into the edit buffer: it sounds after compare */
        p->edit[id] = value;
    else
        set_target(p, id, value);
}

int32_t play_get_param(const play *p, uint16_t id)
{
    return id < FM_PARAM_COUNT ? p->target[id] : 0;
}

/* Audio interrupt: the params the main loop set, into the engine: only those whose bit is set. (The
 * main loop's |= can put back a bit cleared here mid-way: that param is set again, the same value.) */
static void apply_params(play *p)
{
    uint32_t w, b;
    for (w = 0; w < PLAY_PARAM_WORDS; w++) {
        uint32_t bits = p->asked[w];
        p->asked[w] = 0;
        BARRIER();                              /* the values are read after their bits */
        for (b = w * 32u; bits; bits >>= 1, b++)
            if (bits & 1u)
                (void)fm_engine_set_param(&p->engine, (uint16_t)b, p->target[b]);
    }
}

/* A load in two steps, so a render between them applies none of it: begin writes the values while
 * `loading` keeps the ISR off the params; end publishes them, and the ISR's next block applies them
 * all, with the all notes off, before that block's note events. */
/* begin: p->stored holds the new patch; its changes into target, with `loading` keeping the ISR off */
static void load_stored(play *p)
{
    uint32_t f;
    for (f = 0; f < FM_PARAM_COUNT; f++)
        if (p->stored[f] != p->target[f]) {     /* only what changes: each set can retime an envelope */
            p->target[f] = p->stored[f];
            p->asked[f >> 5] = p->asked[f >> 5] | 1u << (f & 31u);
        }
}

void play_load_begin(play *p, uint32_t i)
{
    const patch *t = &PATCHES[i % PATCH_COUNT];
    p->loading = 1;
    BARRIER();                                  /* before any value: the ISR leaves the params alone */
    patch_values(t, p->stored);                 /* the stored patch is now this one */
    load_stored(p);
    p->patch = t;
    patch_now_set(&p->now, PLAY_PROG_P + i % PATCH_COUNT, t->name);
}

void play_load_end(play *p)
{
    BARRIER();                                  /* the values before the load that publishes them */
    p->loads = p->loads + 1u;
    BARRIER();
    p->loading = 0;
}

void play_load_patch(play *p, uint32_t i)
{
    play_load_begin(p, i);
    play_load_end(p);
}

int32_t play_last_note(const play *p) { return p->last_note; }

void play_octave(play *p, int32_t step)
{
    int32_t o = p->oct + step;
    p->oct = o < -2 ? -2 : o > 2 ? 2 : o;
}

void play_key_down(play *p, uint32_t k, uint32_t vel)
{
    if (k >= PLAY_KEYS)
        return;
    uint32_t h = p->head;
    p->held[k] = (uint8_t)((int32_t)PLAY_KEY0 + 12 * p->oct + (int32_t)k);
    play_note(p, p->held[k], vel ? vel : 100u);
    p->key_on_at[k] = h;                        /* (#452: its note on's place in the queue) */
    p->key_queued[k] = (uint8_t)(p->head != h);
}

void play_key_up(play *p, uint32_t k)
{
    if (k < PLAY_KEYS)
        play_note(p, p->held[k], 0);
}

int play_key_voiced(const play *p, uint32_t k)
{
    uint32_t g, word, upto;
    uint8_t note;
    if (k >= PLAY_KEYS || !p->key_queued[k])
        return 0;
    note = p->held[k];
    do {                                        /* a seqlock read: the record of one block, whole */
        g = p->voiced_gen;
        BARRIER();
        word = p->voiced[note >> 5];
        HANDOFF_GAP("voiced", 1);
        upto = p->voiced_upto;
        BARRIER();
    } while ((g & 1u) || g != p->voiced_gen);
    if ((int32_t)(upto - (p->key_on_at[k] + 1u)) < 0)
        return 1;                               /* its note on isn't in a published block yet */
    return (int)(word >> (note & 31u) & 1u);
}

uint32_t play_oct_led(const play *p, uint32_t button)
{
    return button == PLAY_OCT_DOWN ? p->oct < 0 : p->oct > 0;
}

void play_render(play *p, int32_t *out, uint32_t n)
{
    uint32_t i;
    uint32_t h = p->head, t = p->tail;          /* one read: the main loop may write it any time */
    if (n > PLAY_BLOCK)
        n = PLAY_BLOCK;
    if (!p->loading) {                          /* not part way through a load: its values are whole */
        if (p->loads != p->loads_seen) {        /* a load: all notes off with its params, one block */
            p->loads_seen = p->loads;
            fm_engine_controller(&p->engine, 123, 0);   /* they release, on the new patch's times */
            fm_engine_patch_loaded(&p->engine);         /* its notes start their envelopes from 0 (#396) */
        }
        apply_params(p);                        /* before the notes: a note played after a load sounds it */
    }
    BARRIER();                                  /* the entries are read after the head */
    for (; t != h; t++)
        apply(p, p->queue[t % PLAY_QUEUE]);
    BARRIER();                                  /* and done with before the tail frees them */
    p->tail = t;
    if (p->lost != p->lost_seen) {              /* some events were dropped: back to a safe state */
        p->lost_seen = p->lost;
        fm_engine_controller(&p->engine, 64, 0);        /* a lost pedal-up would hold every note */
        fm_engine_controller(&p->engine, 123, 0);       /* a lost note off would hang one */
        fm_engine_pitch_bend(&p->engine, 8192);         /* a lost center would leave it out of tune */
    }
    {                                           /* the sequencer's notes, each at its frame */
        uint32_t e, cnt = seq_render(&p->seq, n, PLAY_FS, PLAY_VOICES, p->seq_ev), at = 0;
        for (e = 0; e < cnt; e++) {
            if (p->seq_ev[e].at > at) {
                fm_engine_render(&p->engine, p->buf + 2u * at, p->seq_ev[e].at - at);
                at = p->seq_ev[e].at;
            }
            seq_apply_event(&p->engine, &p->seq_ev[e], p->live_mod);
        }
        fm_engine_render(&p->engine, p->buf + 2u * at, n - at);
    }
    p->sounding = fm_engine_active_voices(&p->engine);   /* (for play_silent) */
    {                                           /* the held notes, for the key LEDs (#452): kind C */
        uint32_t m[4], g = p->voiced_gen;
        fm_engine_held_notes(&p->engine, m);
        p->voiced_gen = g + 1u;                 /* odd: being written */
        BARRIER();
        p->voiced[0] = m[0];
        p->voiced[1] = m[1];
        p->voiced[2] = m[2];
        p->voiced[3] = m[3];
        p->voiced_upto = t;
        BARRIER();
        p->voiced_gen = g + 2u;
    }
    for (i = 0; i < 2u * n; i++)    /* at the module's gain already: the engine's output stage */
        out[i] += p->buf[i];
}

void play_compare_begin(play *p)
{
    uint32_t i;
    if (p->comparing)
        return;
    for (i = 0; i < FM_PARAM_COUNT; i++) {
        p->edit[i] = p->target[i];
        if (p->target[i] != p->stored[i])
            set_target(p, (uint16_t)i, p->stored[i]);
    }
    p->comparing = 1;
}

void play_compare_end(play *p)
{
    uint32_t i;
    if (!p->comparing)
        return;
    p->comparing = 0;
    for (i = 0; i < FM_PARAM_COUNT; i++)
        if (p->target[i] != p->edit[i])
            set_target(p, (uint16_t)i, p->edit[i]);
}

uint32_t play_edited(const play *p)
{
    uint32_t i;
    const volatile int32_t *buf = p->comparing ? p->edit : p->target;   /* compare: the buffer kept */
    if (patch_now_gone(&p->now))
        return 1;
    for (i = 0; i < FM_PARAM_COUNT; i++)
        if (buf[i] != p->stored[i])
            return 1;
    return 0;
}
