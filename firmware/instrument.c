/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's instrument (instrument.h): the order fm1-dock's hooks drive ui, play, seq, the settings and
 * the importer in, one function per hook; the host's outputs are its inst_host_* functions. */
#include "instrument.h"
#include "ui_seq.h"

/* the keys' LEDs, as ui_key_led says (SEQ view's steps, the playhead, the keypad, held keys): sent when
 * one changes, and all on a full pass */
static void inst_key_leds(inst *I, uint32_t all)
{
    uint32_t k;
    for (k = 0; k < PLAY_KEYS; k++) {
        uint32_t v = ui_key_led(&I->u, k, (int)(I->keys_down >> k & 1u));
        if (all || I->key_sent[k] != v) {
            I->key_sent[k] = (uint8_t)v;
            inst_host_key_led(k, v);
        }
    }
}

/* OCT- / OCT+: lit off center; an SMK-37's outer keys go on from key 0's note */
static void inst_octave_shown(inst *I)
{
    inst_host_led(INST_BTN_OCT_DOWN, play_oct_led(&I->p, PLAY_OCT_DOWN));
    inst_host_led(INST_BTN_OCT_UP, play_oct_led(&I->p, PLAY_OCT_UP));
    inst_host_key_base((int32_t)PLAY_KEY0 + 12 * I->p.oct);
}

/* the section buttons and EDIT, as ui_led says (sent when one changes, and all on a full pass) */
static void inst_page_leds(inst *I, uint32_t all)
{
    static const uint8_t BTN[] = {UI_BTN_SEL, UI_BTN_ENV, UI_BTN_LFO, UI_BTN_FX, UI_BTN_EDIT, UI_BTN_GLO,
                                  UI_BTN_SEQ, UI_BTN_PLAY, UI_BTN_REC};
    uint32_t i;
    for (i = 0; i < sizeof BTN; i++) {
        uint32_t v = ui_led(&I->u, BTN[i]);
        if (all || I->led_sent[BTN[i]] != v) {
            I->led_sent[BTN[i]] = (uint8_t)v;
            inst_host_led(BTN[i], v);
        }
    }
}

/* G22 CC SEND: a knob turn out as its CC on G12's channel, at most one every UI_CC_OUT_MS (ui_cc_out);
 * asked after each event and each pass, so the last value of a fast turn still goes */
static void inst_cc_send(inst *I)
{
    uint32_t cc, v, pc;
    if (ui_cc_out(&I->u, inst_host_ms(), &cc, &v))
        inst_host_midi(ui_midi_out(&I->u, 0xB0u), cc, v);
    if (ui_pc_out(&I->u, &pc))                  /* G41 SEND or BOTH: a panel load as its PC */
        inst_host_midi(ui_midi_out(&I->u, 0xC0u), pc, 0);
}

/* G14 CLOCK OUT (#286): the clock, start and stop due, sent. Only the main loop may send, so this runs at
 * the start of every pass and after a clock byte comes in (inst_midi): a tick waits at most a pass */
static void inst_clock_out(inst *I)
{
    uint8_t b;
    while (seq_clock_out_take(play_seq(&I->p), &b))
        inst_host_midi(b, 0, 0);
}

/* G31 VELOCITY CURVE: the host's sensing at its own defaults but the curve, sent when it changes */
static void sense_curve(inst *I)
{
    uint32_t c = ui_sense_curve(&I->u);
    if (c == I->curve_sent)
        return;
    I->curve_sent = c;
    inst_host_sense(c);
}

/* A SysEx import (syx_import.c) waiting to be written: written when silent, its note shown */
static void import_tick(inst *I)
{
    char s[24];
    uint32_t t = syx_tick(&I->imp, &I->p);
    if (t == SYX_TICK_NONE)
        return;
    syx_note(&I->imp, s);
    ui_note(&I->u, s, inst_host_ms());
    inst_host_log(t == SYX_TICK_WRITTEN ? "fm1-8p: import written, tones" : "fm1-8p: import NOT written, tones",
                  I->imp.count);
}

int inst_init(inst *I, const store_io *flash, const settings_io *set)
{
    I->keys_down = 0;
    I->set = set;
    I->set_loaded = 0;                          /* read on the first pass, as the slots */
    I->curve_sent = UI_SENSE_CURVE_HOST;        /* (the host starts each module at its own curve) */
    I->full_held = 0;
    syx_init(&I->imp);
    if (play_init(&I->p) != 0)
        return 1;
    if (flash) {                                /* (a host before the banks: no user or pattern slots) */
        play_attach_store(&I->p, &I->lib, flash);   /* read on the first passes: init stays fixed work */
        play_attach_patterns(&I->p, &I->plib);
    }
    ui_init(&I->u, &I->p);
    ui_boot_begin(&I->u);                       /* the boot screen first (#50) */
    inst_octave_shown(I);
    inst_page_leds(I, 1);
    inst_key_leds(I, 1);
    return 0;
}

void inst_key(inst *I, uint32_t k, int down, int32_t vel)
{
    if (k >= PLAY_KEYS)
        return;                                 /* (an SMK-37's keys past the FM-1's 27) */
    if (ui_key(&I->u, k, down, inst_host_ms())) {
        inst_key_leds(I, 0);                    /* the keypad (SEL held), or a step key (SEQ view): no sound */
        return;
    }
    if (down) {                                 /* vel: 0 an unsensed key (G32's, then) */
        play_key_down(&I->p, k, ui_key_velocity(&I->u, vel));
        I->keys_down |= 1u << k;
        ui_chord_note(&I->u, I->p.held[k], ui_key_velocity(&I->u, vel), 1);   /* (a chord for SEQ view) */
        inst_key_leds(I, 0);
        I->out_st[k] = (uint8_t)ui_midi_out(&I->u, 0x80u);   /* (its note-off on the same channel, G12 changed or not) */
        inst_host_midi(ui_midi_out(&I->u, 0x90u), I->p.held[k], ui_key_velocity(&I->u, vel));
        return;
    }
    play_key_up(&I->p, k);
    I->keys_down &= ~(1u << k);
    ui_chord_note(&I->u, I->p.held[k], 0, 0);
    inst_key_leds(I, 0);
    inst_host_midi(I->out_st[k] ? I->out_st[k] : ui_midi_out(&I->u, 0x80u), I->p.held[k], 0);
}

void inst_panel(inst *I, uint32_t ev, int32_t arg)
{
    uint32_t id = ev & 0xFFu, kind = ev & 0xFF000000u;
    if (kind == UI_EV_BTN_DOWN) {
        if ((id == INST_BTN_OCT_DOWN || id == INST_BTN_OCT_UP) && !I->u.boot) {   /* (the boot: a skip only) */
            play_octave(&I->p, id == INST_BTN_OCT_UP ? 1 : -1);
            inst_octave_shown(I);               /* then to the pages too: it cancels the PRESETS warning */
        }
    } else if (kind != UI_EV_BTN_UP && kind != UI_EV_ENC) {
        return;                                 /* a key's pressure, ...: nothing for the pages */
    }
#ifdef FM1_DEBUG
    inst_host_log("fm1-8p TRAIL ev kind/arg/id", (ev & 0xFF0000FFu) | ((uint32_t)arg & 0xFFFFu) << 8);
#endif
    ui_event(&I->u, ev, arg, inst_host_ms());   /* pages and knobs */
    inst_cc_send(I);
    inst_page_leds(I, 0);
    inst_key_leds(I, 0);                        /* (the keypad while SEL is held, SEQ view's steps) */
}

/* a CC on the map sets its parameter as a knob would (firmware/ui.c, #49); the rest reaches the engine */
void inst_midi(inst *I, uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t kind = st & 0xF0u;
    if (!ui_midi_in(&I->u, st))
        return;                                 /* G11: another channel's */
    if (st >= 0xF8u) {                          /* clock, start, continue, stop (#38), stamped as they come */
        seq_clock_in(play_seq(&I->p), st, inst_host_ticks());
        inst_clock_out(I);                      /* (G14: a tick passed on at once, #286) */
        return;
    }
    ui_midi_controls(&I->u, st, d1, d2);        /* the live bend and mod wheel, for a SEQ step written (#42) */
    if (kind == 0xB0u && (d1 == 120u || d1 == 123u))
        ui_seq_ktr_all_off(&I->u);              /* (all off: the notes KEY TRANSPOSE held, too) */
    if ((kind == 0x90u || kind == 0x80u) && ui_seq_ktr_note(&I->u, d1, d2, kind == 0x90u))
        return;                                 /* KEY TRANSPOSE took it: no sound (#39) */
    if (kind == 0x90u || kind == 0x80u)         /* MIDI notes held count as chord keys (SEQ view) */
        ui_chord_note(&I->u, d1, d2, kind == 0x90u && d2);
    if (kind == 0xB0u && ui_cc(&I->u, d1, d2, inst_host_ms()))
        return;
    if (kind == 0xC0u) {                        /* G41: a program change loads the patch */
        (void)ui_program_change(&I->u, d1, inst_host_ms());
        return;
    }
    play_midi(&I->p, st, d1, d2);
}

void inst_pass(inst *I, uint32_t full)
{
    inst_clock_out(I);                          /* (#286: first, before a paint's time) */
    if (!I->set_loaded) {                       /* the first: GLO's settings (the boot screen's THEME too) */
        settings_load(&I->u.set, I->set);
        I->u.shown_theme = I->u.set.theme;      /* (shown at once: the boot draws in it, no switch after) */
        seq_set_clock_source(play_seq(&I->p), I->u.set.clock_src);   /* (G13, #38) */
        seq_set_clock_out(play_seq(&I->p), I->u.set.clock_out);      /* (G14, #286) */
        I->set_loaded = 1;
    }
    if (play_store_pending(&I->p)) {            /* the first passes: the boot screen, and between */
        I->full_held |= full;                   /* its parts a flash bank each (#50) */
        if (I->full_held || !inst_host_paint_idle()) {   /* a part to draw (a full one first) */
            inst_host_paint(I->full_held);
            I->full_held = 0;
        } else {
            inst_host_paint(0);                 /* (its time and anything it marked) */
            if (inst_host_paint_idle()) {       /* still nothing to draw: a bank */
                (void)play_store_tick(&I->p);
                I->u.dirty |= UI_D_FOOT;        /* (its load bar) */
            }
        }
        inst_key_leds(I, 0);                    /* (the boot's sweep) */
        return;
    }
    ui_boot_loaded(&I->u);                      /* (all read: the boot screen may end) */
    (void)pattern_takeover(play_patterns(&I->p));   /* a queued pattern that took over (#40, #324) */
    seq_clock_poll(play_seq(&I->p), inst_host_ticks());   /* a MIDI clock gone stops what it ran (#38) */
    (void)settings_tick(&I->u.set, &I->u.set_dirty, I->u.set_changed_ms, inst_host_ms(), play_silent(&I->p),
                        I->set);
    import_tick(I);
    sense_curve(I);                             /* (G31, loaded or turned) */
    if (full) {
        inst_octave_shown(I);                   /* (back from the host's picker, which had the LEDs) */
        inst_page_leds(I, 1);
    }
    inst_host_paint(full);
    inst_cc_send(I);
    if (!full)
        inst_page_leds(I, 0);                   /* a change ui_take made: compare, the EDIT blink, PLAY's beat */
    inst_key_leds(I, full);                     /* (the playhead, the blinks) */
}

int inst_data(inst *I, const uint8_t *p, uint32_t n)
{
    int rc = syx_data(&I->imp, &I->p, p, n, ui_import_busy(&I->u));
    if (rc) {
        if (!I->imp.quiet) {                    /* (the rest of a refused file: the first reason stays) */
            ui_note(&I->u, syx_refusal(rc), inst_host_ms());
            inst_host_log("fm1-8p: import refused, code", (uint32_t)rc);
        }
    } else if (n && p[0] == INST_FILE_END) {
        inst_host_log("fm1-8p: import into slot (0..95)", I->imp.first);
        inst_host_log("fm1-8p: import tones", I->imp.count);
        if (I->imp.dropped)
            inst_host_log("fm1-8p: import tones past B48, left out", I->imp.dropped);
    }
    return rc;
}

/* switched away: the sequencer stops, and clock out ends with its stop, sent now: nothing drains after */
void inst_release(inst *I)
{
    seq_clock_out_stop(play_seq(&I->p));        /* (#286: before seq_stop, so one stop, not two) */
    seq_stop(play_seq(&I->p));
    inst_clock_out(I);
    if (patch_now_ready(play_program(&I->p)))
        syx_flush(&I->imp, &I->p);              /* (an import that waits: written now, the notes cut) */
}

play *inst_play(inst *I)
{
    return &I->p;
}
