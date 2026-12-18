/* SPDX-License-Identifier: GPL-3.0-or-later */
/* FM1-8P: fm1-8p's engine as a playable synth under fm1-dock, on its default patch (firmware/play.c).
 *   keys   play notes with their velocity; the module owns the panel (HB_F_PANEL), so it keeps the
 *          octave (OCT- / OCT+, their LEDs lit off center as fm1-dock's own modules do), lights each
 *          key while it is held and sends the keys' notes out on G12's MIDI channel
 *   MIDI   whatever the host takes in (USB, Bluetooth or the jack) comes through midi(), all alike:
 *          note on and off, sustain (CC 64), all sound / notes off (CC 120 / 123), pitch bend, and
 *          every parameter on its CC (the CC map, docs/ui/interaction.md), and program change (G41);
 *          on G11's channel. With fm1-dock's LOCAL OFF the keys only go out as MIDI: the module hears
 *          them only as MIDI in, if they come back (fm1-dock 7b2351d, input.c:237, in_synth).
 *   pages  ENV opens page 5A VCF (docs/ui/interaction.md), HPF, CUTOFF, RES and LFO on KNOB1-4, and
 *          again 5B, ENV, KEY, DYNAMICS and MODE; a tap of EDIT or HOME goes back to PLAY. The keys
 *          play on every page.
 *   PRESETS steps through the 32 factory patches, P1 .. P32, on any page; with edits the first turn
 *          warns and the next one the same way within 2 s discards them (firmware/ui.c).
 * The screen is the module's (HB_F_SCREEN), drawn in a docs/ui/visual.md theme (its style table,
 * firmware/ui_map.c: Membrane until Night Panel's table is added), and
 * only what changed is redrawn (firmware/ui.c says what), never once per audio block.
 *   SysEx  a file of JX-8P tones from the computer (fm1-dock's tools/dock.py send FILE --arg 11..88 / 111..148)
 *          goes into the user slots from that one on (firmware/syx_import.c), written when silent. */
#include "hb_module.h"
#include "play.h"
#include "ui.h"
#include "ui_seq.h"
#include "draw.h"
#include "settings_store.h"
#include "syx_import.h"

static const hb_host_t *H;
static play P;                                  /* static: the engine's 8.8 KiB must not sit on a stack */
static ui U;
static uint8_t out_st[PLAY_KEYS];               /* each held key's note-off status: its note-on's channel */

#ifdef FM1_DEBUG
/* #13: the audio rate as the device runs it: the frames rendered over about 10 s against the 24 MHz
 * counter, from the first block (counted here in the audio interrupt, logged by draw()) */
static volatile uint32_t rate_frames, rate_t0, rate_dt, rate_done;
#endif

static void render(int32_t *out, uint32_t n)
{
#ifdef FM1_DEBUG
    if (!rate_done) {
        uint32_t t = H->ticks();
        if (!rate_frames)
            rate_t0 = t;
        else if (rate_frames >= 441000u)        /* (frames before this block, over t - t0) */
            rate_dt = t - rate_t0, rate_done = 1;
        if (!rate_done)
            rate_frames += n;
    }
#endif
    seq_block_time(play_seq(&P), H->ticks());   /* (#38: where the block starts, for the MIDI clock) */
    play_render(&P, out, n);
}

/* fm1-dock 9e6e08e never calls this for FM1-8P (it has a midi hook and the panel), but a host that
 * did would be playing notes in as MIDI: so KEY TRANSPOSE takes them as it takes MIDI notes */
static void note(uint32_t ch, uint32_t key, uint32_t vel)
{
    (void)ch;
    if (ui_seq_ktr_note(&U, key, vel, vel != 0))
        return;
    play_note(&P, key, vel);
}

/* G22 CC SEND: a knob turn out as its CC on G12's channel, at most one every UI_CC_OUT_MS (ui_cc_out);
 * asked after each event and each draw, so the last value of a fast turn still goes */
static void cc_send(void)
{
    uint32_t cc, v, pc;
    if (ui_cc_out(&U, H->ms(), &cc, &v))
        H->midi_send(ui_midi_out(&U, 0xB0u), cc, v);
    if (ui_pc_out(&U, &pc))                     /* G41 SEND or BOTH: a panel load as its PC */
        H->midi_send(ui_midi_out(&U, 0xC0u), pc, 0);
}

/* G14 CLOCK OUT (#286): the clock, start and stop due, sent. Only the main loop may send, so this runs at
 * the start of every pass (draw, called each one) and after a clock byte comes in (midi): a tick waits
 * at most a pass */
static void clock_out(void)
{
    uint8_t b;
    while (seq_clock_out_take(play_seq(&P), &b, H->ticks()))
        H->midi_send(b, 0, 0);
}

/* a CC on the map sets its parameter as a knob would (firmware/ui.c, #49); the rest reaches the engine */
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (!ui_midi_in(&U, st))
        return;                                 /* G11: another channel's */
    if (st >= 0xF8u) {                          /* clock, start, continue, stop (#38), stamped as they come */
        seq_clock_in(play_seq(&P), st, H->ticks());
        clock_out();                            /* (G14: a tick passed on at once, #286) */
        return;
    }
    ui_midi_controls(&U, st, d1, d2);           /* the live bend and mod wheel, for a SEQ step written (#42) */
    if ((st & 0xF0u) == 0xB0u && (d1 == 120u || d1 == 123u))
        ui_seq_ktr_all_off(&U);                 /* (all off: the notes KEY TRANSPOSE held, too) */
    if (((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u) &&
        ui_seq_ktr_note(&U, d1, d2, (st & 0xF0u) == 0x90u))
        return;                                 /* KEY TRANSPOSE took it: no sound (#39) */
    if ((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u)  /* MIDI notes held count as chord keys (SEQ view) */
        ui_chord_note(&U, d1, d2, (st & 0xF0u) == 0x90u && d2);
    if ((st & 0xF0u) == 0xB0u && ui_cc(&U, d1, d2, H->ms()))
        return;
    if ((st & 0xF0u) == 0xC0u) {                /* G41: a program change loads the patch */
        (void)ui_program_change(&U, d1, H->ms());
        return;
    }
    play_midi(&P, st, d1, d2);
}

/* ---------------------------------------------------------------- panel */
/* OCT- / OCT+: lit off center; an SMK-37's outer keys go on from key 0's note */
static void octave_shown(void)
{
    H->led(HB_BTN_OCT_DOWN, play_oct_led(&P, PLAY_OCT_DOWN));
    H->led(HB_BTN_OCT_UP, play_oct_led(&P, PLAY_OCT_UP));
    if (HB_HOST_HAS(H, key_base))
        H->key_base((uint32_t)((int32_t)PLAY_KEY0 + 12 * P.oct));
}

/* the section buttons and EDIT, as ui_led says (sent when one changes, and all on draw(full)) */
static uint8_t led_sent[16];
static void page_leds(uint32_t all)
{
    static const uint8_t BTN[] = {HB_BTN_SEL, HB_BTN_ENV, HB_BTN_LFO, HB_BTN_FX, HB_BTN_EDIT, HB_BTN_GLO,
                                  HB_BTN_SEQ, HB_BTN_PLAY, HB_BTN_REC};
    uint32_t i;
    for (i = 0; i < sizeof BTN; i++) {
        uint32_t v = ui_led(&U, BTN[i]);
        if (all || led_sent[BTN[i]] != v) {
            led_sent[BTN[i]] = (uint8_t)v;
            H->led(BTN[i], v);
        }
    }
}

/* the keys' LEDs, as ui_key_led says (SEQ view's steps, the playhead, the keypad, held keys): sent when
 * one changes, and all on draw(full) */
static uint32_t keys_down;                      /* bit k: key k is down (and playing) */
static uint8_t key_sent[PLAY_KEYS];
static void key_leds(uint32_t all)
{
    uint32_t k;
    for (k = 0; k < PLAY_KEYS; k++) {
        uint32_t v = ui_key_led(&U, k, (int)(keys_down >> k & 1u));
        if (all || key_sent[k] != v) {
            key_sent[k] = (uint8_t)v;
            H->led(HB_LED_KEY(k), v);
        }
    }
}

static void ui_ev(uint32_t ev, int32_t arg)
{
    uint32_t id = HB_EV_ID(ev), kind = HB_EV_KIND(ev);
    if ((kind == HB_EV_KEY_DOWN || kind == HB_EV_KEY_UP) && id >= PLAY_KEYS)
        return;
    if ((kind == HB_EV_KEY_DOWN || kind == HB_EV_KEY_UP) && ui_key(&U, id, kind == HB_EV_KEY_DOWN, H->ms())) {
        key_leds(0);                            /* the keypad (SEL held), or a step key (SEQ view): no sound */
        return;
    }
    switch (kind) {
    case HB_EV_KEY_DOWN:                        /* arg: the velocity, 0 an unsensed key (G32's, then) */
        play_key_down(&P, id, ui_key_velocity(&U, arg));
        keys_down |= 1u << id;
        ui_chord_note(&U, P.held[id], ui_key_velocity(&U, arg), 1);   /* (a chord for SEQ view) */
        key_leds(0);
        out_st[id] = (uint8_t)ui_midi_out(&U, 0x80u);   /* (its note-off on the same channel, G12 changed or not) */
        H->midi_send(ui_midi_out(&U, 0x90u), P.held[id], ui_key_velocity(&U, arg));
        return;
    case HB_EV_KEY_UP:
        play_key_up(&P, id);
        keys_down &= ~(1u << id);
        ui_chord_note(&U, P.held[id], 0, 0);
        key_leds(0);
        H->midi_send(out_st[id] ? out_st[id] : ui_midi_out(&U, 0x80u), P.held[id], 0);
        return;
    case HB_EV_BTN_DOWN:
        if ((id == HB_BTN_OCT_DOWN || id == HB_BTN_OCT_UP) && !U.boot) {   /* (the boot: a skip only) */
            play_octave(&P, id == HB_BTN_OCT_UP ? 1 : -1);
            octave_shown();                     /* then to the pages too: it cancels the PRESETS warning */
        }
        break;
    case HB_EV_BTN_UP:
    case HB_EV_ENC:
        break;
    default:                                    /* a key's pressure, ...: nothing for the pages */
        return;
    }
#ifdef FM1_DEBUG
    H->log_u32("fm1-8p TRAIL ev kind/arg/id", (ev & 0xFF0000FFu) | ((uint32_t)arg & 0xFFFFu) << 8);
#endif
    ui_event(&U, ev, arg, H->ms());             /* pages and knobs */
    cc_send();
    page_leds(0);
    key_leds(0);                                /* (the keypad while SEL is held, SEQ view's steps) */
}

/* GLO's settings (settings_store.c): the host's settings record for this module, which the host
 * writes to flash itself (2 s after the last change, no key held, no note in) */
static uint32_t set_loaded;
/* G31 VELOCITY CURVE: the host's sensing at its own defaults (fm1-dock dock.c sense_defaults: on,
 * DRIVE 2, ceiling 1000) but the curve, sent when it changes; a host before sense_set: nothing */
static uint32_t curve_sent;
static void sense_curve(void)
{
    uint32_t c = ui_sense_curve(&U);
    if (c == curve_sent || !HB_HOST_HAS(H, sense_set) || !H->sense_set)
        return;
    curve_sent = c;
    H->sense_set(1, UI_SENSE_DRIVE_HOST, c, UI_SENSE_CEIL_HOST);
}
static int set_load(void *ctx, void *p, uint32_t n)
{
    (void)ctx;
    return H->load(p, n);
}
static void set_save(void *ctx, const void *p, uint32_t n)
{
    (void)ctx;
    H->save(p, n);
}
static const settings_io SETTINGS = { set_load, set_save, 0 };

/* A SysEx import (firmware/syx_import.c): fm1-dock's MODULE frames of a file from the computer */
static syx_import IMP;
static void import_tick(void)
{
    char s[24];
    uint32_t t = syx_tick(&IMP, &P);
    if (t == SYX_TICK_NONE)
        return;
    syx_note(&IMP, s);
    ui_note(&U, s, H->ms());
    H->log_u32(t == SYX_TICK_WRITTEN ? "fm1-8p: import written, tones" : "fm1-8p: import NOT written, tones",
               IMP.count);
}
static int data(const uint8_t *p, uint32_t n)
{
    int rc = syx_data(&IMP, &P, p, n, ui_import_busy(&U));
    if (rc) {
        if (!IMP.quiet) {                       /* (the rest of a refused file: the first reason stays) */
            ui_note(&U, syx_refusal(rc), H->ms());
            H->log_u32("fm1-8p: import refused, code", (uint32_t)rc);
        }
    } else if (n && p[0] == HB_FILE_END) {
        H->log_u32("fm1-8p: import into slot (0..95)", IMP.first);
        H->log_u32("fm1-8p: import tones", IMP.count);
        if (IMP.dropped)
            H->log_u32("fm1-8p: import tones past B48, left out", IMP.dropped);
    }
    return rc;
}

/* The host calls draw() from its main loop: the LEDs on a full redraw, then the screen (draw.c) */
static void draw(uint32_t full)
{
    clock_out();                                /* (#286: first, before a draw call's time) */
#ifdef FM1_DEBUG
    if (rate_done == 1u) {                      /* #13: Hz = frames x 24000000 / ticks */
        rate_done = 2u;
        H->log_u32("fm1-8p RATE frames", rate_frames);
        H->log_u32("fm1-8p RATE ticks (24 MHz)", rate_dt);
    }
#endif
    if (!set_loaded) {                          /* the first: GLO's settings (the boot screen's THEME too) */
        settings_load(&U.set, &SETTINGS);
        U.shown_theme = U.set.theme;            /* (shown at once: the boot draws in it, no switch after) */
        seq_set_clock_source(play_seq(&P), U.set.clock_src);   /* (G13, #38) */
        seq_set_clock_out(play_seq(&P), U.set.clock_out);      /* (G14, #286) */
        set_loaded = 1;
    }
    if (play_store_pending(&P)) {               /* the first draws: the boot screen, and between */
        static uint32_t full_held;              /* its parts a flash bank each (#50) */
        full_held |= full;
        if (full_held || !ui_draw_idle()) {     /* a part to draw (a full one first) */
            ui_draw_frame(full_held);
            full_held = 0;
        } else {
            ui_draw_frame(0);                   /* (its time and anything it marked) */
            if (ui_draw_idle()) {               /* still nothing to draw: a bank */
                (void)play_store_tick(&P);
                U.dirty |= UI_D_FOOT;           /* (its load bar) */
            }
        }
        key_leds(0);                            /* (the boot's sweep) */
        return;
    }
    ui_boot_loaded(&U);                         /* (all read: the boot screen may end) */
    (void)pattern_takeover(play_patterns(&P));  /* a queued pattern that took over (#40, #324) */
    seq_clock_poll(play_seq(&P), H->ticks());   /* a MIDI clock gone stops what it ran (#38) */
    (void)settings_tick(&U.set, &U.set_dirty, U.set_changed_ms, H->ms(), play_silent(&P), &SETTINGS);
    import_tick();
    sense_curve();                              /* (G31, loaded or turned) */
    if (full) {
        octave_shown();                         /* (back from the picker, which had the LEDs) */
        page_leds(1);
    }
    ui_draw_frame(full);
    cc_send();
    if (!full)
        page_leds(0);                           /* a change ui_take made: compare, the EDIT blink, PLAY's beat */
    key_leds(full);                             /* (the playhead, the blinks) */
}

/* The user slots (patch_store.c): fm1-dock's banks 1 and 2, found by this module's name. */
static store_lib LIB;
static pat_lib PLIB;                            /* the pattern slots: banks 3 and 4 (#40) */
static int bank_load(void *ctx, uint32_t idx, void *p, uint32_t n)
{
    (void)ctx;
    return H->bank_load_n(idx, p, n);
}
static int bank_save(void *ctx, uint32_t idx, const void *p, uint32_t n)
{
    (void)ctx;
    return H->bank_save_n(idx, p, n);
}
static const store_io FLASH = { bank_load, bank_save, 0 };

static int init(const hb_host_t *h)
{
    H = h;
    keys_down = 0;
    syx_init(&IMP);
    set_loaded = 0;                             /* read on the first draw, as the slots */
    curve_sent = UI_SENSE_CURVE_HOST;           /* (the host starts each module at its own curve) */
    ui_draw_init(h, &P, &U);
    if (play_init(&P) != 0) {
        H->log("fm1-8p: engine init failed");
        return 1;                               /* the host falls back to the sine */
    }
    if (HB_HOST_HAS(H, bank_free)) {            /* (a host before the banks: no user or pattern slots) */
        play_attach_store(&P, &LIB, &FLASH);    /* read on the first draw: init stays fixed work */
        play_attach_patterns(&P, &PLIB);
    }
    ui_init(&U, &P);
    ui_boot_begin(&U);                          /* the boot screen first (#50) */
    octave_shown();
    page_leds(1);
    key_leds(1);
    H->log_u32("fm1-8p: ready, voices", PLAY_VOICES);
    return 0;
}

/* ui.h's values are hb_module.h's (ui.c is plain C, built and tested without fm1-dock) */
_Static_assert(UI_EV_BTN_DOWN == HB_EV_BTN_DOWN && UI_EV_BTN_UP == HB_EV_BTN_UP && UI_EV_ENC == HB_EV_ENC,
               "ui.h's events are hb_module.h's");
_Static_assert(UI_BTN_FX == HB_BTN_FX && UI_BTN_SEL == HB_BTN_SEL && UI_BTN_ENV == HB_BTN_ENV &&
               UI_BTN_LFO == HB_BTN_LFO && UI_BTN_EDIT == HB_BTN_EDIT && UI_BTN_GLO == HB_BTN_GLO && UI_BTN_HOME == HB_BTN_HOME && UI_BTN_SAVE == HB_BTN_SAVE &&
               UI_BTN_SEQ == HB_BTN_SEQ && UI_BTN_PLAY == HB_BTN_PLAY && UI_BTN_REC == HB_BTN_REC,
               "ui.h's buttons are hb_module.h's");
_Static_assert(UI_ENC_SELECT == HB_ENC_SELECT && UI_ENC_ALGORITHM == HB_ENC_ALGORITHM &&
               UI_ENC_KNOB1 == HB_ENC_KNOB1 && UI_ENC_KNOB2 == HB_ENC_KNOB2 &&
               UI_ENC_KNOB3 == HB_ENC_KNOB3 && UI_ENC_KNOB4 == HB_ENC_KNOB4 &&
               UI_ENC_PRESETS == HB_ENC_PRESETS,
               "ui.h's encoders are hb_module.h's");

/* the host switches to another module: the sequencer stops (init() starts afresh when it comes back) */
/* switched away: the sequencer stops, and clock out ends with its stop, sent now: nothing drains after */
static void release(void)
{
    seq_clock_out_stop(play_seq(&P));           /* (#286: before seq_stop, so one stop, not two) */
    seq_stop(play_seq(&P));
    clock_out();
    if (patch_now_ready(play_program(&P)))
        syx_flush(&IMP, &P);                    /* (an import that waits: written now, the notes cut) */
}

/* no cc(): midi() takes every channel message; data(): a SysEx import's file */
HB_DESC = {HB_ABI, "FM1-8P", init, release, note, 0, render, ui_ev, draw, 0, 0,
           HB_F_SCREEN | HB_F_PANEL | HB_F_DATA, midi, data};
