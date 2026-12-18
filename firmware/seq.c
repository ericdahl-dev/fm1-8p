/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p sequencer core (seq.h, #36). The clock: each frame adds tempo x SEQ_PPQ (tenths of a BPM x
 * steps a beat) to acc, and a step is fs x 600 of it (fs frames a second x 60 s x 10 tenths), so a step
 * starts on the first frame acc reaches it, exactly, with the remainder carried: no drift, no float,
 * and only 32-bit sums and divides. */
#include "seq.h"

/* the main loop's stores land in this order for the interrupt (play.c's BARRIER): a compiler barrier,
 * enough on the FM-1's one core, where the interrupt only ever runs between two instructions */
#define BARRIER() __asm__ volatile("" ::: "memory")

#ifdef FM1_HANDOFF_TEST
void (*handoff_gap)(const char *where, uint32_t n);
#endif

static uint32_t take_in(seq *s);
static void ask_close(seq *s);
static uint32_t ask_open(seq *s);
static uint32_t queued_closed(const seq *s);
static void load_now(seq *s, const seq_pattern *p);

static void edit_begin(seq *s)
{
    (void)take_in(s);                           /* an edit is of the pattern playing (#324) */
    s->editing = 1;                             /* the interrupt leaves `edit` alone until edit_end */
    BARRIER();                                  /* set before any store to `edit` */
    HANDOFF_GAP("edit", 1);
}

static void edit_end(seq *s)
{
    BARRIER();                                  /* every store to `edit` before it's published */
    s->edits++;
    s->editing = 0;
}

void seq_pattern_empty(seq_pattern *p)
{
    uint32_t i, k;
    p->length = SEQ_STEPS;
    p->gate_pct = SEQ_GATE_DEF;
    p->swing_pct = SEQ_SWING_DEF;
    p->tempo = SEQ_TEMPO_DEF;
    for (i = 0; i < SEQ_STEPS; i++) {
        p->step[i].kind = SEQ_REST;
        p->step[i].n = 0;
        p->step[i].vel = SEQ_VEL_DEF;
        for (k = 0; k < SEQ_NOTES; k++)
            p->step[i].note[k] = 0;
        p->step[i].bend = 0;
        p->step[i].mod = 0;
        p->step[i].glide = 0;
    }
}

void seq_init(seq *s)
{
    seq_pattern_empty(&s->edit);
    s->run = s->stored = s->edit;
    s->ask = s->took = s->took_pattern = s->took_seen = s->adopted = s->edit_base = 0;
    s->ask_kind = SEQ_ASK_NONE;
    s->editing = 0;
    s->edits = s->edits_seen = 0;
    s->ask_play = s->ask_stop = s->play_seen = s->stop_seen = 0;
    s->ask_last = SEQ_LAST_STOP;
    s->want = 0;
    s->transpose = s->run_transpose = 0;
    s->key_transpose = 0;
    s->pos = s->acc = s->gated = 0;
    s->n_sounding = 0;
    s->cur_bend = s->cur_mod = 0;
    s->from_bend = s->from_mod = s->to_bend = s->to_mod = 0;
    s->glide_on = s->glide_next = 0;
    s->playing = 0;
    s->step_now = -1;
    s->steps = 0;
    s->clk_src = SEQ_CLK_AUTO;
    s->clk_pending = s->clk_running = s->clk_armed = s->clk_started = 0;
    s->clk_pend_t = 0;
    seq_meter_init(&s->meter);
    s->ext = s->ext_inc = s->ext_t0 = s->ext_cont = s->ext_hold = 0;
    s->blk_seq = s->blk_t = s->blk_u = s->blk_inc = s->blk_fs = 0;
    s->upos = s->fs = 0;
    s->out_want = s->out_on = s->out_block = 0;
    s->out_acc = s->out_ticks = s->out_sent = s->out_flush = s->out_w = s->out_r = 0;
    s->out_mw = s->out_mr = 0;
}

/* interrupt: a start or stop out, after the ticks counted so far */
static void out_put(seq *s, uint8_t st)
{
    if (s->out_w - s->out_r >= SEQ_OUT_EV)
        return;                                 /* (the main loop gone for 8 transport changes: dropped) */
    s->out_ev[s->out_w % SEQ_OUT_EV].st = st;
    s->out_ev[s->out_w % SEQ_OUT_EV].at = s->out_ticks;
    BARRIER();
    s->out_w++;
}

/* interrupt: the host time (SEQ_CLK_HZ) of frame f of this block, from its start (seq_block_time):
 * exact to a host tick, so the spacing doesn't drift at any rate (#306) */
static uint32_t out_at(const seq *s, uint32_t f, uint32_t fs)
{
    return s->blk_t + f * (SEQ_CLK_HZ / fs) + f * (SEQ_CLK_HZ % fs) / fs;
}

/* interrupt: a clock out tick falls due at frame f of this block: its time first, then the count that
 * hands it to the main loop (#306) */
static void out_tick(seq *s, uint32_t f, uint32_t fs)
{
    s->out_due[s->out_ticks % SEQ_OUT_DUE] = out_at(s, f, fs);
    BARRIER();
    s->out_ticks++;
}

/* interrupt: its own clock moved on by `frames` from frame t of this block, inc a frame (as acc counts
 * it): the clock out's ticks that fell due, 24 a quarter, unswung (a step is fs x 600 of acc at 50 %: six
 * ticks), each at the frame it falls on (#306). Moved with acc, step by step, so a tempo change at a
 * step's start can't drift it from the steps */
static void out_adv(seq *s, uint32_t t, uint32_t frames, uint32_t inc, uint32_t xi)
{
    uint32_t unit = s->fs * 100u, d = frames * inc, dist, n = 0;
    if (!s->out_on || xi)
        return;
    for (dist = unit - s->out_acc; dist <= d; dist += unit, n++)
        out_tick(s, t + (dist + inc - 1u) / inc, s->fs);     /* (the frame acc reaches it on) */
    s->out_acc += d - n * unit;
}

/* main loop: a followed clock's byte to pass on (dropped past SEQ_OUT_M untaken) */
static void out_pass(seq *s, uint8_t st)
{
    uint32_t i = s->out_mw % SEQ_OUT_M;
    if (s->out_mw - s->out_mr >= SEQ_OUT_M)
        return;
    s->out_m[i].t = s->out_ticks;               /* (what the interrupt had counted and put by now: those go */
    BARRIER();                                  /* out first) */
    s->out_m[i].w = s->out_w;
    s->out_m[i].st = st;
    s->out_mw++;
}

void seq_clock_out_stop(seq *s)
{
    s->out_block = 1;                           /* (a PLAY asked and not yet taken starts no clock out) */
    BARRIER();
    HANDOFF_GAP("out_stop", 0);
    /* the let-go's stop is the main loop's, sent now (nothing drains after a release). out_block is the
     * gate: while it is set the interrupt neither writes out_on nor sends a start or stop, so an
     * interrupt taking a pending stop or restart anywhere in here leaves out_on for us (#349) */
    if (!s->out_on) {
        s->out_flush = s->out_ticks;            /* #306: the interrupt ended the run (a stop it queued, behind
                                                 * ticks not due yet): they and it go in this drain */
        return;
    }
    HANDOFF_GAP("out_stop", 1);
    s->out_on = 0;                              /* (the interrupt counts and stops no more for this run) */
    BARRIER();
    s->out_flush = s->out_ticks;                /* #306: its ticks not due yet go in this drain too */
    out_pass(s, 0xFCu);
}

void seq_set_clock_out(seq *s, uint32_t on)
{
    s->out_want = (uint8_t)(on != 0);
}

/* main loop: the next own-clock tick to send (number out_sent) is due by now (#306). t: out_ticks as
 * this take read it, once. Past SEQ_OUT_DUE ticks behind, its time is gone (the main loop stalled): now */
static int out_due_now(const seq *s, uint32_t t, uint32_t now)
{
    HANDOFF_GAP("out_take", 1);                 /* (between the count's read and its slot's) */
    if ((int32_t)(t - s->out_sent) > (int32_t)SEQ_OUT_DUE || (int32_t)(s->out_flush - s->out_sent) > 0)
        return 1;
    return (int32_t)(now - s->out_due[s->out_sent % SEQ_OUT_DUE]) >= 0;
}

int seq_clock_out_take(seq *s, uint8_t *st, uint32_t now)
{
    uint32_t t = s->out_ticks, w;               /* the ticks, then the events: an event put after this */
    int m = s->out_mr != s->out_mw;             /* read is stamped at or after t, so never goes before them */
    BARRIER();
    w = s->out_w;
    if (s->out_r != w && (!m || (int32_t)(s->out_r - s->out_m[s->out_mr % SEQ_OUT_M].w) < 0)) {
        BARRIER();                              /* (the event's fields after its index) */
        if ((int32_t)(s->out_ev[s->out_r % SEQ_OUT_EV].at - s->out_sent) > 0) {
            if (!out_due_now(s, t, now))
                return 0;                       /* (it waits behind them: the order kept) */
            *st = 0xF8u;                        /* the ticks before it, then it */
            s->out_sent++;
            return 1;
        }
        *st = s->out_ev[s->out_r % SEQ_OUT_EV].st;
        BARRIER();
        s->out_r++;
        return 1;
    }
    if (m) {                                    /* one the main loop queued: the ticks counted before it, then it */
        if ((int32_t)(s->out_m[s->out_mr % SEQ_OUT_M].t - s->out_sent) > 0) {
            if (!out_due_now(s, t, now))
                return 0;
            *st = 0xF8u;
            s->out_sent++;
            return 1;
        }
        *st = s->out_m[s->out_mr % SEQ_OUT_M].st;
        s->out_mr++;
        return 1;
    }
    if ((int32_t)(t - s->out_sent) > 0 && out_due_now(s, t, now)) {
        *st = 0xF8u;
        s->out_sent++;
        return 1;
    }
    return 0;
}

uint32_t seq_length(const seq *s)
{
    return s->edit.length;
}

void seq_set_length(seq *s, uint32_t length)
{
    edit_begin(s);
    s->edit.length = (uint8_t)(length < 1u ? 1u : length > SEQ_STEPS ? SEQ_STEPS : length);
    edit_end(s);
}

const seq_step *seq_get_step(const seq *s, uint32_t i)
{
    return i < SEQ_STEPS ? &s->edit.step[i] : 0;
}

void seq_write_step(seq *s, uint32_t i, const uint8_t *notes, uint32_t n, uint32_t vel, int32_t bend,
                    int32_t mod, uint32_t glide)
{
    seq_step *st;
    uint32_t k;
    if (i >= SEQ_STEPS)
        return;
    edit_begin(s);                              /* (one publish: the interrupt takes all of it or none) */
    st = &s->edit.step[i];
    n = n > SEQ_NOTES ? SEQ_NOTES : n;
    for (k = 0; k < n; k++)
        st->note[k] = (uint8_t)(notes[k] & 0x7Fu);
    st->n = (uint8_t)n;
    st->vel = (uint8_t)(vel < 1u ? 1u : vel > 127u ? 127u : vel);
    st->kind = n ? SEQ_NOTES_ON : SEQ_REST;
    st->bend = (int16_t)(bend < -8192 ? -8192 : bend > 8191 ? 8191 : bend);
    st->mod = (uint8_t)(mod < 0 ? 0 : mod > 127 ? 127 : mod);
    st->glide = (uint8_t)(glide != 0);
    edit_end(s);
}

void seq_set_step(seq *s, uint32_t i, const uint8_t *notes, uint32_t n, uint32_t vel)
{
    seq_write_step(s, i, notes, n, vel, 0, 0, 0);
}

void seq_set_step_vel(seq *s, uint32_t i, uint32_t vel)
{
    if (i >= SEQ_STEPS || s->edit.step[i].kind != SEQ_NOTES_ON)
        return;
    edit_begin(s);
    s->edit.step[i].vel = (uint8_t)(vel < 1u ? 1u : vel > 127u ? 127u : vel);
    edit_end(s);
}

void seq_set_step_bend_mod(seq *s, uint32_t i, int32_t bend, int32_t mod, uint32_t glide)
{
    seq_step *st;
    if (i >= SEQ_STEPS)
        return;
    edit_begin(s);
    st = &s->edit.step[i];
    st->bend = (int16_t)(bend < -8192 ? -8192 : bend > 8191 ? 8191 : bend);
    st->mod = (uint8_t)(mod < 0 ? 0 : mod > 127 ? 127 : mod);
    st->glide = (uint8_t)(glide != 0);
    edit_end(s);
}

void seq_clear_step(seq *s, uint32_t i)
{
    if (i >= SEQ_STEPS)
        return;
    edit_begin(s);
    s->edit.step[i].kind = SEQ_REST;
    s->edit.step[i].n = 0;
    edit_end(s);
}

void seq_toggle_tie(seq *s, uint32_t i)
{
    if (i >= SEQ_STEPS)
        return;
    edit_begin(s);
    s->edit.step[i].kind = s->edit.step[i].kind == SEQ_TIE ? SEQ_REST : SEQ_TIE;
    s->edit.step[i].n = 0;
    edit_end(s);
}

void seq_set_transpose(seq *s, int32_t semis)
{
    s->transpose = semis < -SEQ_TRANSPOSE_MAX ? -SEQ_TRANSPOSE_MAX
                   : semis > SEQ_TRANSPOSE_MAX ? SEQ_TRANSPOSE_MAX : semis;
}

int32_t seq_transpose(const seq *s)
{
    return s->transpose;
}

void seq_set_key_transpose(seq *s, uint32_t on)
{
    s->key_transpose = (uint8_t)(on != 0);
}

uint32_t seq_key_transpose(const seq *s)
{
    return s->key_transpose;
}

uint32_t seq_tempo(const seq *s)
{
    return s->edit.tempo;
}

void seq_set_tempo(seq *s, uint32_t tenths_bpm)
{
    edit_begin(s);
    s->edit.tempo = (uint16_t)(tenths_bpm < SEQ_TEMPO_MIN ? SEQ_TEMPO_MIN
                               : tenths_bpm > SEQ_TEMPO_MAX ? SEQ_TEMPO_MAX : tenths_bpm);
    edit_end(s);
}

void seq_set_gate(seq *s, uint32_t pct)
{
    edit_begin(s);
    s->edit.gate_pct = (uint8_t)(pct < SEQ_GATE_MIN ? SEQ_GATE_MIN : pct > 100u ? 100u : pct);
    edit_end(s);
}

void seq_set_swing(seq *s, uint32_t pct)
{
    edit_begin(s);
    s->edit.swing_pct = (uint8_t)(pct < 50u ? 50u : pct > 75u ? 75u : pct);
    edit_end(s);
}

void seq_toggle_glide(seq *s, uint32_t i)
{
    if (i >= SEQ_STEPS)
        return;
    edit_begin(s);                              /* the takeover first: the step is the running one's */
    if (s->edit.step[i].kind == SEQ_NOTES_ON)
        s->edit.step[i].glide = (uint8_t)!s->edit.step[i].glide;
    edit_end(s);
}

int32_t seq_bend_pct(int32_t bend)
{
    return bend < 0 ? -((-bend * 100 + 4096) / 8192) : (bend * 100 + 4095) / 8191;
}

int32_t seq_pct_bend(int32_t pct)
{
    return pct < 0 ? pct * 8192 / 100 : pct * 8191 / 100;
}

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void seq_nudge(seq *s, uint32_t what, uint32_t i, int32_t delta)
{
    seq_step *st;
    edit_begin(s);                              /* the takeover first: the value is the running one's */
    st = i < SEQ_STEPS ? &s->edit.step[i] : 0;
    switch (what) {
    case SEQ_NUDGE_TEMPO:
        s->edit.tempo = (uint16_t)clamp((int32_t)s->edit.tempo + delta, SEQ_TEMPO_MIN, SEQ_TEMPO_MAX);
        break;
    case SEQ_NUDGE_LENGTH:
        s->edit.length = (uint8_t)clamp((int32_t)s->edit.length + delta, 1, SEQ_STEPS);
        break;
    case SEQ_NUDGE_SWING:
        s->edit.swing_pct = (uint8_t)clamp((int32_t)s->edit.swing_pct + delta, 50, 75);
        break;
    case SEQ_NUDGE_GATE:
        s->edit.gate_pct = (uint8_t)clamp((int32_t)s->edit.gate_pct + delta, SEQ_GATE_MIN, 100);
        break;
    default:                                    /* a step's: only a note or chord */
        if (!st || st->kind != SEQ_NOTES_ON)
            break;
        if (what == SEQ_NUDGE_VEL)
            st->vel = (uint8_t)clamp((int32_t)st->vel + delta, 1, 127);
        else if (what == SEQ_NUDGE_BEND_PCT)
            st->bend = (int16_t)seq_pct_bend(clamp(seq_bend_pct(st->bend) + delta, -100, 100));
        else if (what == SEQ_NUDGE_MOD)
            st->mod = (uint8_t)clamp((int32_t)st->mod + delta, 0, 127);
        else if (what == SEQ_NUDGE_MOVE)
            st->glide = (uint8_t)((int32_t)st->glide + delta > 0);
        break;
    }
    edit_end(s);
}

void seq_play(seq *s)
{
    s->out_block = 0;                           /* (#286: a PLAY after a let-go sends again) */
    if (s->clk_src == SEQ_CLK_MIDI || (s->clk_src == SEQ_CLK_AUTO && seq_meter_present(&s->meter))) {
        s->want = 1;                            /* #38: the clock's in charge, so this arms (the interrupt
                                                 * acts on asks only); a second press (seq_stop) disarms.
                                                 * MIDI: it starts on a MIDI start or continue. AUTO, with a
                                                 * clock coming: on its next tick, from step 1 (Eric: many
                                                 * send clock and never a start) */
        s->clk_armed = 1;
        if (s->clk_src == SEQ_CLK_AUTO)
            s->clk_pending = 1;
        return;
    }
    s->ask_last = SEQ_LAST_PLAY_AT(s->ask_play + 1u);   /* first: till its count, a stop to the interrupt */
    s->ext = 0;                                 /* (its own clock) */
    s->ext_cont = 0;                            /* (a PLAY is from step 1, not a continue asked before, #380) */
    s->clk_pending = 0;                         /* (a start come in with no clock: nothing to wait for) */
    s->want = 1;
    BARRIER();                                  /* the wish before the ask: never an ask with an old one */
    HANDOFF_GAP("play", 1);
    s->ask_play++;
}

void seq_stop(seq *s)
{
    if (s->out_on && s->ext) {                  /* #286: a followed run's stop goes out after the ticks passed
                                                 * on (the main loop's queue, in order); its own run's, the
                                                 * interrupt sends after its own ticks */
        out_pass(s, 0xFCu);
        s->out_on = 0;
    }
    s->clk_armed = 0;
    s->clk_pending = 0;
    s->clk_running = 0;
    s->ask_last = SEQ_LAST_STOP;
    s->want = 0;
    BARRIER();
    HANDOFF_GAP("stop", 0);
    s->ask_stop++;
    HANDOFF_GAP("stop", 1);
    ask_close(s);
    (void)take_in(s);                           /* (one the interrupt took already) */
    if (queued_closed(s)) {                     /* stopping with one queued: it loads at once */
        s->adopted = s->ask & ~1u;
        load_now(s, &s->next);
    }
    s->ask_kind = SEQ_ASK_NONE;
    (void)ask_open(s);
}

/* The queued-pattern handoff's steps (#324): close, sync, write, open. Closed (`ask` odd), the
 * interrupt takes nothing, so what it took is known (sync) before `next` and `ask_kind` change. */
static void ask_close(seq *s)
{
    HANDOFF_GAP("ask", 0);                      /* (still open: the caller decided before this) */
    s->ask = s->ask | 1u;
    BARRIER();                                  /* closed before anything after it */
    HANDOFF_GAP("ask", 1);
}

static uint32_t ask_open(seq *s)
{
    uint32_t a = s->ask + 1u;                   /* the next even one */
    if (a == 0u)
        a = 2u;                                 /* (0 is "no ask yet") */
    HANDOFF_GAP("ask", 3);
    BARRIER();                                  /* every store to next and ask_kind before it */
    s->ask = a;
    return a;
}

/* closed: the ask being replaced is still queued (not taken, not a cancel) */
static uint32_t queued_closed(const seq *s)
{
    return s->ask_kind == SEQ_ASK_PATTERN && s->took != (s->ask & ~1u);
}

/* a takeover the main loop hasn't seen: the edit buffer and the stored copy become what was taken */
static uint32_t take_in(seq *s)
{
    uint32_t t = s->took_pattern;
    if (t == s->took_seen)
        return 0;
    s->took_seen = t;
    s->editing = 1;                             /* (as edit_begin, without its sync) */
    BARRIER();
    s->edit = s->next;                          /* what the interrupt took: `next` changes only after a sync */
    s->edit_base = t;
    edit_end(s);
    s->stored = s->next;
    s->adopted = t;
    return 1;
}

static void load_now(seq *s, const seq_pattern *p)
{
    edit_begin(s);
    s->edit = *p;
    s->edit_base = s->took_pattern;             /* an edit of what plays */
    edit_end(s);
    s->stored = *p;
}

uint32_t seq_load_pattern(seq *s, const seq_pattern *p)
{
    ask_close(s);
    (void)take_in(s);
    HANDOFF_GAP("ask", 2);
    if (s->want && s->playing) {                /* playing: queued for the end of the pass */
        s->next = *p;
        s->ask_kind = SEQ_ASK_PATTERN;
        return ask_open(s);
    }
    s->ask_kind = SEQ_ASK_NONE;
    (void)ask_open(s);
    load_now(s, p);
    return 0;
}

uint32_t seq_requeue(seq *s, const seq_pattern *p)
{
    ask_close(s);
    (void)take_in(s);
    HANDOFF_GAP("ask", 2);
    if (queued_closed(s)) {
        s->next = *p;
        return ask_open(s);
    }
    s->ask_kind = SEQ_ASK_NONE;                 /* (taken or canceled: nothing to queue again) */
    (void)ask_open(s);
    return 0;
}

uint32_t seq_next_queued(const seq *s)
{
    return s->ask_kind == SEQ_ASK_PATTERN && s->took != s->ask;
}

void seq_cancel_next(seq *s)
{
    ask_close(s);
    (void)take_in(s);
    HANDOFF_GAP("ask", 2);
    s->ask_kind = SEQ_ASK_NONE;
    (void)ask_open(s);
}

uint32_t seq_main_tick(seq *s)
{
    return take_in(s);
}

uint32_t seq_adopted(const seq *s)
{
    return s->adopted;
}

/* the same pattern, as played: settings, and each step's kind, velocity and the notes it has */
static int same_pattern(const seq_pattern *a, const seq_pattern *b)
{
    uint32_t i, k;
    if (a->length != b->length || a->tempo != b->tempo || a->swing_pct != b->swing_pct ||
        a->gate_pct != b->gate_pct)
        return 0;
    for (i = 0; i < SEQ_STEPS; i++) {
        const seq_step *x = &a->step[i], *y = &b->step[i];
        if (x->kind != y->kind || x->n != y->n || x->vel != y->vel || x->bend != y->bend ||
            x->mod != y->mod || x->glide != y->glide)
            return 0;
        for (k = 0; k < x->n && k < SEQ_NOTES; k++)
            if (x->note[k] != y->note[k])
                return 0;
    }
    return 1;
}

uint32_t seq_pattern_is_empty(const seq_pattern *p)
{
    uint32_t i;
    if (p->length != SEQ_STEPS || p->tempo != SEQ_TEMPO_DEF || p->swing_pct != SEQ_SWING_DEF ||
        p->gate_pct != SEQ_GATE_DEF)                /* (as seq_pattern_empty sets them, compared as same_pattern) */
        return 0;
    for (i = 0; i < SEQ_STEPS; i++) {
        const seq_step *x = &p->step[i];
        if (x->kind != SEQ_REST || x->n != 0 || x->vel != SEQ_VEL_DEF || x->bend != 0 || x->mod != 0 ||
            x->glide != 0)
            return 0;
    }
    return 1;
}

uint32_t seq_edited(const seq *s)
{
    return !same_pattern(&s->edit, &s->stored);
}

void seq_mark_saved(seq *s)
{
    s->stored = s->edit;
}

uint32_t seq_playing(const seq *s)
{
    return s->want || s->playing;
}

int32_t seq_step_now(const seq *s)
{
    return s->step_now;
}

uint32_t seq_steps(const seq *s)
{
    return s->steps;
}

/* ---- #38, external MIDI clock (main loop) ----
 * The clock's ticks reach the module in the main loop (fm1-dock's midi()), late and jittered by as much as
 * a render block, so the steps don't start on them. Each tick is stamped on the host counter, and the
 * interrupt stamps each block's start on it too, with where its clock (upos, units since the start's tick
 * 0) had got to. The tick meter (seq_meter.c, #449) measures the ticks and turns the distance between the
 * steps and the ticks into the rate they play at (ext_inc); seq keeps the transport and writes ext_inc.
 * The steps still start on exact frames. */

void seq_set_clock_source(seq *s, uint32_t src)
{
    s->clk_src = (uint8_t)(src <= SEQ_CLK_MIDI ? src : SEQ_CLK_AUTO);
    if (s->clk_armed && !s->clk_running && s->clk_src == SEQ_CLK_MIDI) {
        s->clk_pending = 0;                     /* armed, now MIDI: a start or continue starts it, not a tick
                                                 * (one come in within the same tick is dropped: send again) */
        return;
    }
    if (s->clk_armed && !s->clk_running && s->clk_src == SEQ_CLK_AUTO) {
        if (seq_meter_present(&s->meter)) {
            if (!s->clk_pending)                /* armed, now AUTO: on the clock's next tick, from step 1, */
                s->clk_pending = 1;             /* or a start or continue come in already, as it says */
        } else {
            s->clk_armed = 0;                   /* (AUTO with no clock coming: its own, now) */
            s->want = 0;
            seq_play(s);
        }
        return;
    }
    if (s->clk_src != SEQ_CLK_INT)
        return;
    s->clk_pending = 0;                         /* INT: the clock is ignored from now */
    if (s->clk_armed) {                         /* (waiting for it: nothing to wait for) */
        s->clk_armed = 0;
        s->want = 0;
    }
    if (s->clk_running) {                       /* playing on it: on, on the pattern's own tempo, from
                                                 * where it is (the interrupt's next block) */
        s->clk_running = 0;
        s->ext = 0;
        BARRIER();
        s->ext_hold = 0;
    }
}

/* the block stamped last, read whole: its host time, clock, rate and fs */
static void block_read(const seq *s, uint32_t *t, uint32_t *u, uint32_t *inc, uint32_t *fs)
{
    uint32_t a;
    do {
        a = s->blk_seq;
        BARRIER();
        *t = s->blk_t;
        HANDOFF_GAP("blk", 1);
        *u = s->blk_u;
        *inc = s->blk_inc;
        *fs = s->blk_fs;
        BARRIER();
    } while ((a & 1u) || a != s->blk_seq);
}

static void clock_tick(seq *s, uint32_t t)
{
    uint32_t bt, bu, binc, fs, inc;
    int held;
    uint8_t blocked;
    t = seq_meter_tick(&s->meter, t, &held);
    block_read(s, &bt, &bu, &binc, &fs);
    if (s->clk_pending) {                       /* the start's tick 0 */
        s->ask_last = SEQ_LAST_PLAY_AT(s->ask_play + 1u);   /* first: an ask pending now is no start */
        BARRIER();
        s->ext_cont = s->clk_pending == 2u;
        blocked = s->out_block;                 /* #364: out_block is the gate (#349): while it is set the */
        s->out_block = 1;                       /* interrupt neither writes out_on nor sends a start or stop, */
        BARRIER();                              /* so out_on and the own run's stop are ours till the latch */
        if (s->out_on) {                        /* #286: its own run (or the last) stops first, and off (not */
            HANDOFF_GAP("clock_start", 0);      /* `playing`: a gated interrupt may have stopped the run and */
            s->out_on = 0;                      /* left out_on for us) */
            BARRIER();
            out_pass(s, 0xFCu);
        }
        HANDOFF_GAP("clock_start", 1);
        s->clk_started = 1;
        s->clk_pending = 0;
        s->ext_t0 = t;
        s->ext_inc = seq_meter_start(&s->meter, s->edit.tempo, fs);   /* (with no length yet, the pattern's
                                                 * tempo's till a second tick) */
        s->ext = 1;
        BARRIER();                              /* (following now: the interrupt counts no ticks of its own) */
        HANDOFF_GAP("clock_start", 2);
        s->clk_running = 1;
        s->clk_armed = 0;
        s->want = 1;
        BARRIER();                              /* the rate and tick 0 before the ask */
        s->ask_play++;
        HANDOFF_GAP("clock_start", 3);
        BARRIER();                              /* #286: G14 latched after the ask, so a stop ask still */
        s->out_block = blocked;                 /* pending can't find it on and switch it off; the gate back */
        BARRIER();                              /* as it was (let go stays let go) */
        s->out_on = (uint8_t)(s->out_want && !blocked);
        if (s->out_on)
            out_pass(s, s->ext_cont ? 0xFBu : 0xFAu);
        HANDOFF_GAP("clock_start", 4);
        s->ext_hold = 0;                        /* (the interrupt takes the ask before it would step) */
        return;
    }
    if (s->clk_running && !s->clk_pending)
        s->ext_hold = 0;                        /* (a tick: on again) */
    if (s->clk_running) {                       /* where the steps were at this tick, against it (a
                                                 * held-up tick: counted, the rate left as it is) */
        inc = seq_meter_follow(&s->meter, t, bt, bu, binc, fs, held);
        if (inc)
            s->ext_inc = inc;
    }
}

void seq_clock_in(seq *s, uint32_t st, uint32_t t)
{
    if (s->clk_src == SEQ_CLK_INT)
        return;
    switch (st) {
    case 0xF8u:
        clock_tick(s, t);
        if (s->clk_running && s->out_on)
            out_pass(s, 0xF8u);                 /* #286: passed on as it came, once (Eric, Q2) */
        break;
    case 0xFAu:                                 /* from step 1, on the next tick */
        s->clk_pending = 1;
        s->clk_pend_t = t;
        if (s->clk_running)
            s->ext_hold = 1;                    /* (playing: no next step till then) */
        break;
    case 0xFBu:                                 /* on from where it stopped, on the next tick (with no
                                                 * start before it, nowhere: from step 1) */
        if (!s->clk_running)
            s->clk_pending = s->clk_started ? 2u : 1u, s->clk_pend_t = t;
        break;
    case 0xFCu:
        s->clk_pending = 0;
        if (s->clk_running || s->clk_armed) {
            s->clk_running = 0;
            s->clk_armed = 0;
            seq_stop(s);
        }
        break;
    default: break;
    }
}

void seq_clock_poll(seq *s, uint32_t t)
{
    uint32_t when;
    if (!seq_meter_present(&s->meter)) {        /* AUTO, a start with no clock after it: given up on (no
                                                 * clock is its own clock); MIDI waits on */
        if (s->clk_pending && !s->clk_running && s->clk_src == SEQ_CLK_AUTO && t - s->clk_pend_t > SEQ_METER_GONE_MIN)
            s->clk_pending = 0;
        return;
    }
    when = seq_meter_poll(&s->meter, t);
    if (s->clk_running && when != SEQ_METER_ON_TIME)
        s->ext_hold = 1;                        /* a tick late: no step past the clock's (till one comes) */
    if (when != SEQ_METER_GONE)
        return;
    s->clk_pending = 0;                         /* gone: a transport it ran stops (Eric: as MIDI stop) */
    if (s->clk_running || (s->clk_armed && s->clk_src == SEQ_CLK_AUTO)) {
        s->clk_running = 0;                     /* (AUTO armed for its next tick: that won't come, so
                                                 * disarmed as by a stop; MIDI armed waits on, by spec) */
        seq_stop(s);
    }
}

uint32_t seq_clock_external(const seq *s)
{
    if (s->clk_src != SEQ_CLK_AUTO)
        return s->clk_src == SEQ_CLK_MIDI;
    if (s->want && !s->clk_running && !s->clk_armed && !s->clk_pending)
        return 0;                               /* AUTO playing its own clock: a clock come in since doesn't take
                                                 * over without a start, so the steps are still its own (Codex) */
    return seq_meter_present(&s->meter) || s->clk_running;
}

uint32_t seq_clock_tempo(const seq *s)
{
    return seq_meter_tempo(&s->meter);
}

uint32_t seq_clock_tempo_whole(const seq *s)
{
    return seq_meter_tempo_whole(&s->meter);
}

uint32_t seq_waiting(const seq *s)
{
    return s->clk_armed || (s->clk_pending && !s->clk_running);   /* (PLAY armed, or a start in with no tick) */
}

void seq_block_time(seq *s, uint32_t t)
{
    s->blk_seq++;                               /* odd: being written */
    BARRIER();
    s->blk_t = t;
    s->blk_u = s->upos;
    s->blk_inc = s->ext ? s->ext_inc : 0;
    s->blk_fs = s->fs;
    BARRIER();
    s->blk_seq++;
}

/* ---- the audio interrupt ---- */

/* the step playing's length in clock units: a step is fs x 600, and with swing the steps pair up, the
 * first of a pair (pos 0, 2, ...) 2 x swing % of a step long, the second the rest */
static uint32_t step_len(const seq *s, uint32_t fs)
{
    uint32_t first = fs * 12u * s->run.swing_pct;
    return s->pos & 1u ? fs * 1200u - first : first;
}

static uint32_t put(seq_event *ev, uint32_t cnt, uint32_t at, uint32_t note, uint32_t vel)
{
    if (cnt < SEQ_EVENTS) {
        ev[cnt].at = (uint16_t)at;
        ev[cnt].kind = SEQ_EV_NOTE;
        ev[cnt].note = (uint8_t)note;
        ev[cnt].vel = (uint8_t)vel;
        ev[cnt].value = 0;
        cnt++;
    }
    return cnt;
}

/* a bend or mod value at frame `at` (#42) */
static uint32_t put_ctl(seq_event *ev, uint32_t cnt, uint32_t at, uint32_t kind, int32_t value)
{
    if (cnt < SEQ_EVENTS) {
        ev[cnt].at = (uint16_t)at;
        ev[cnt].kind = (uint8_t)kind;
        ev[cnt].note = ev[cnt].vel = 0;
        ev[cnt].value = (int16_t)value;
        cnt++;
    }
    return cnt;
}

/* the bend and mod as `b` and `m` now: sent when they differ from the last (`force`: always) */
static uint32_t send_ctl(seq *s, seq_event *ev, uint32_t cnt, uint32_t at, int32_t b, int32_t m, int force)
{
    if (force || b != s->cur_bend)
        cnt = put_ctl(ev, cnt, at, SEQ_EV_BEND, b);
    if (force || m != s->cur_mod)
        cnt = put_ctl(ev, cnt, at, SEQ_EV_MOD, m);
    s->cur_bend = b;
    s->cur_mod = m;
    return cnt;
}

void seq_apply_event(fm_engine *e, const seq_event *ev, uint32_t live_mod)
{
    if (ev->kind == SEQ_EV_BEND)
        fm_engine_pitch_bend(e, (uint16_t)(ev->value + 8192));
    else if (ev->kind == SEQ_EV_MOD)
        fm_engine_controller(e, 1, (uint8_t)(ev->value == SEQ_MOD_LIVE ? live_mod & 127u : (uint32_t)ev->value));
    else if (ev->vel)
        fm_engine_note_on(e, ev->note, ev->vel);
    else
        fm_engine_note_off(e, ev->note);
}

/* every note the sequencer has on, let go at frame `at` */
static uint32_t let_go(seq *s, seq_event *ev, uint32_t cnt, uint32_t at)
{
    uint32_t k;
    for (k = 0; k < s->n_sounding; k++)
        cnt = put(ev, cnt, at, s->sounding[k], 0);
    s->n_sounding = 0;
    return cnt;
}

/* step `pos` starts at frame `at`: an edit published whole is taken first */
static uint32_t start_step(seq *s, seq_event *ev, uint32_t cnt, uint32_t at, uint32_t voices)
{
    const seq_step *st;
    uint32_t k, n;
    if (s->edits != s->edits_seen && !s->editing && s->edit_base == s->took_pattern) {   /* (#324) */
        s->run = s->edit;
        s->edits_seen = s->edits;
    }
    if (s->pos >= s->run.length) {             /* the end of a pass */
        s->pos = 0;
        uint32_t a = s->ask;
        if (!(a & 1u) && a != s->took) {        /* an open ask not acted on (#324) */
            if (s->ask_kind == SEQ_ASK_PATTERN) {   /* the queued pattern takes over (#40) */
                s->run = s->next;
                s->edits_seen = s->edits;       /* (an edit to the old one is dropped with it) */
                s->took_pattern = a;
            }
            s->took = a;
        }
    }
    s->run_transpose = s->transpose;            /* (a transpose plays from a step's start) */
    if (s->glide_on) {                          /* the last step's glide arrives, exactly */
        cnt = send_ctl(s, ev, cnt, at, s->to_bend, s->to_mod, 0);
        s->glide_on = 0;
    }
    st = &s->run.step[s->pos];
    if (st->kind != SEQ_TIE)
        cnt = let_go(s, ev, cnt, at);           /* (offs before ons, at the same frame) */
    if (st->kind == SEQ_NOTES_ON) {
        if (st->glide) {                        /* GLIDE: from where they are, over the step */
            s->from_bend = s->cur_bend;
            s->from_mod = s->cur_mod;
            s->to_bend = st->bend;
            s->to_mod = st->mod;
            s->glide_on = 1;
            s->glide_next = 0;                  /* (set by the render loop: a step's first update) */
        } else {                                /* JUMP: now, before its notes */
            cnt = send_ctl(s, ev, cnt, at, st->bend, st->mod, 1);
        }
        for (k = n = 0; k < st->n && n < voices; k++) {
            int32_t note = (int32_t)st->note[k] + s->run_transpose;
            if (note < 0 || note > 127)
                continue;                       /* pushed out of range: left out */
            cnt = put(ev, cnt, at, (uint32_t)note, st->vel);
            s->sounding[n++] = (uint8_t)note;   /* as played: its off matches */
        }
        s->n_sounding = (uint8_t)n;
    }
    s->gated = 0;
    s->step_now = (int32_t)s->pos;
    s->steps++;
    return cnt;
}

uint32_t seq_render(seq *s, uint32_t n, uint32_t fs, uint32_t voices, seq_event *ev)
{
    uint32_t cnt = 0, t = 0, thr, inc, gate, target, j, next, glide, xi;
    s->fs = fs;
    if (s->ask_play != s->play_seen || s->ask_stop != s->stop_seen) {
        /* the latest ask wins: play (again, from step 1) or stop. It is ask_last, written first in each ask,
         * not `want`: an armed seq_play sets `want` with no ask of its own (#349, #373). A play wins only
         * when ask_last is a play whose count is the one now here: written before its count, a last ask
         * not yet counted is a stop to this block, whatever earlier counts are new (#377), and the next
         * block takes it. `want` must still be set, as a clock source change clears it with no ask */
        uint32_t go = s->ask_play != s->play_seen && s->ask_last == SEQ_LAST_PLAY_AT(s->ask_play) && s->want;
        s->play_seen = s->ask_play;
        s->stop_seen = s->ask_stop;
        cnt = let_go(s, ev, cnt, 0);
        if (go && s->ext) {                     /* #38: the clock's start (or continue) */
            uint32_t late;
            int32_t f = seq_frames_q8((int32_t)(s->blk_t - s->ext_t0), fs);   /* tick 0 was this long ago */
            f = f < 0 ? 0 : f;
            s->pos = s->ext_cont ? s->pos + 1u : 0;     /* (start_step wraps it at the length) */
            late = (uint32_t)(f >> 8) * s->ext_inc + (((uint32_t)f & 255u) * s->ext_inc >> 8);
            s->upos = late;
            s->acc = 0;
            s->cur_bend = s->cur_mod = 0;
            s->glide_on = 0;
            s->playing = 1;
            cnt = start_step(s, ev, cnt, 0, voices);
            thr = step_len(s, fs);
            s->acc = late < thr ? late : thr - 1u;  /* the step is as far on as tick 0 is gone */
        } else if (go) {
            if (!s->out_block) {                /* let go: out_on and its stop are the main loop's (#349) */
                if (s->playing && s->out_on)
                    out_put(s, 0xFCu);          /* #286: a restart: stop, then start (never two starts) */
                if (s->playing || !s->out_on) { /* #286: G14 as it is at the start */
                    s->out_on = s->out_want;
                    if (s->out_on) {
                        out_put(s, 0xFAu);      /* start, then the first tick, with step 1 */
                        s->out_acc = 0;
                        out_tick(s, 0, fs);
                    }
                } else {                        /* out_on with nothing playing: the main loop has sent this
                                                 * start and its tick 0 already (a followed start's, its source
                                                 * changed to INT before this block took it, #380): the clock
                                                 * from here, tick 1 a unit on */
                    s->out_acc = 0;
                }
            }
            s->pos = s->ext_cont ? s->pos + 1u : 0;     /* a continue asked (a followed one, its source changed
                                                 * to INT before this block, #380): on from the step after the
                                                 * last, as the followed branch; start_step wraps it */
            s->acc = 0;
            s->cur_bend = s->cur_mod = 0;       /* (a first GLIDE moves from center and 0) */
            s->glide_on = 0;
            s->playing = 1;
            cnt = start_step(s, ev, cnt, 0, voices);
        } else {
            if (!s->out_block) {                /* let go: out_on and its stop are the main loop's (#349) */
                if (s->out_on)
                    out_put(s, 0xFCu);          /* #286: stop (also of a start the main loop sent that never
                                                 * played, #380) */
                s->out_on = 0;
            }
            if (s->playing) {                   /* bend to center, mod to the live wheel (#42) */
                cnt = put_ctl(ev, cnt, 0, SEQ_EV_BEND, 0);
                cnt = put_ctl(ev, cnt, 0, SEQ_EV_MOD, SEQ_MOD_LIVE);
            }
            s->glide_on = 0;
            s->playing = 0;
            s->step_now = -1;
        }
    }
    if (!s->playing)
        return cnt;
    xi = s->ext ? s->ext_inc : 0;
    s->upos += n * xi;
    while (t < n) {
        inc = xi ? xi : (uint32_t)s->run.tempo * SEQ_PPQ;
        thr = step_len(s, fs);                  /* (at 50 % swing, fs x 600: every step alike) */
        gate = thr / 100u * s->run.gate_pct;
        next = s->run.step[s->pos + 1u < s->run.length ? s->pos + 1u : 0].kind;
        target = !s->gated && s->n_sounding && gate < thr && next != SEQ_TIE ? gate : thr;
        if (s->glide_on && !s->glide_next)
            s->glide_next = inc * SEQ_GLIDE_FRAMES;    /* (the step's first update) */
        glide = s->glide_on && s->glide_next < thr ? s->glide_next : thr;
        target = glide < target ? glide : target;
        if (target == thr && xi && s->ext_hold) {   /* a start is coming: wait at this step's end */
            uint32_t to = s->acc + (n - t) * inc;
            s->acc = to < thr ? to : thr - 1u;
            s->upos -= to - s->acc;             /* (the clock waits as the step does) */
            break;
        }
        j = s->acc >= target ? 0 : (target - s->acc + inc - 1u) / inc;
        if (j >= n - t) {                       /* not in this block */
            s->acc += (n - t) * inc;
            out_adv(s, t, n - t, inc, xi);
            break;
        }
        out_adv(s, t, j, inc, xi);
        t += j;
        s->acc += j * inc;
        if (target == glide && glide != thr) {  /* a GLIDE update: where the step's clock has got to */
            uint32_t q = s->acc / (thr >> 10);  /* 0..1024 of the step */
            q = q > 1024u ? 1024u : q;
            cnt = send_ctl(s, ev, cnt, t, s->from_bend + (s->to_bend - s->from_bend) * (int32_t)q / 1024,
                           s->from_mod + (s->to_mod - s->from_mod) * (int32_t)q / 1024, 0);
            s->glide_next += inc * SEQ_GLIDE_FRAMES;
        } else if (target != thr) {             /* the gate: this step's notes go */
            cnt = let_go(s, ev, cnt, t);
            s->gated = 1;
        } else {                                /* the next step */
            s->acc -= thr;
            s->pos++;
            cnt = start_step(s, ev, cnt, t, voices);
        }
    }
    return cnt;
}
