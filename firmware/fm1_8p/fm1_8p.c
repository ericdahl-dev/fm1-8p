/* SPDX-License-Identifier: GPL-3.0-or-later */
/* FM1-8P: fm1-8p's engine as a playable synth under fm1-dock, on its default patch (firmware/play.c).
 *   keys   play notes with their velocity; the module owns the panel (HB_F_PANEL), so it keeps the
 *          octave (OCT- / OCT+, their LEDs lit off center as fm1-dock's own modules do), lights each
 *          key while it is held and sends the keys' notes out on G12's MIDI channel
 *   MIDI   whatever the host takes in (USB, Bluetooth or the jack) comes through midi(), all alike:
 *          note on and off, sustain (CC 64), all sound / notes off (CC 120 / 123), pitch bend, and
 *          every parameter on its CC (the CC map, docs/ui/interaction.md), and program change (G41);
 *          on G11's channel. With fm1-dock's LOCAL OFF the keys only go out as MIDI: the module hears
 *          them only as MIDI in, if they come back (fm1-dock 9e6e08e, dock.c:386).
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
#include "instrument.h"

static const hb_host_t *H;
static inst I;                                  /* static: the engine's 8.8 KiB must not sit on a stack */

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
    seq_block_time(play_seq(&I.p), H->ticks());   /* (#38: where the block starts, for the MIDI clock) */
    play_render(&I.p, out, n);
}

/* fm1-dock 9e6e08e never calls this for FM1-8P (it has a midi hook and the panel), but a host that
 * did would be playing notes in as MIDI: so KEY TRANSPOSE takes them as it takes MIDI notes */
static void note(uint32_t ch, uint32_t key, uint32_t vel)
{
    (void)ch;
    if (ui_seq_ktr_note(&I.u, key, vel, vel != 0))
        return;
    play_note(&I.p, key, vel);
}

/* G22 CC SEND: a knob turn out as its CC on G12's channel, at most one every UI_CC_OUT_MS (ui_cc_out);
 * asked after each event and each draw, so the last value of a fast turn still goes */
static void cc_send(void)
{
    uint32_t cc, v, pc;
    if (ui_cc_out(&I.u, H->ms(), &cc, &v))
        H->midi_send(ui_midi_out(&I.u, 0xB0u), cc, v);
    if (ui_pc_out(&I.u, &pc))                     /* G41 SEND or BOTH: a panel load as its PC */
        H->midi_send(ui_midi_out(&I.u, 0xC0u), pc, 0);
}

/* G14 CLOCK OUT (#286): the clock, start and stop due, sent. Only the main loop may send, so this runs at
 * the start of every pass (draw, called each one) and after a clock byte comes in (midi): a tick waits
 * at most a pass */
static void clock_out(void)
{
    uint8_t b;
    while (seq_clock_out_take(play_seq(&I.p), &b))
        H->midi_send(b, 0, 0);
}

/* a CC on the map sets its parameter as a knob would (firmware/ui.c, #49); the rest reaches the engine */
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (!ui_midi_in(&I.u, st))
        return;                                 /* G11: another channel's */
    if (st >= 0xF8u) {                          /* clock, start, continue, stop (#38), stamped as they come */
        seq_clock_in(play_seq(&I.p), st, H->ticks());
        clock_out();                            /* (G14: a tick passed on at once, #286) */
        return;
    }
    ui_midi_controls(&I.u, st, d1, d2);           /* the live bend and mod wheel, for a SEQ step written (#42) */
    if ((st & 0xF0u) == 0xB0u && (d1 == 120u || d1 == 123u))
        ui_seq_ktr_all_off(&I.u);                 /* (all off: the notes KEY TRANSPOSE held, too) */
    if (((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u) &&
        ui_seq_ktr_note(&I.u, d1, d2, (st & 0xF0u) == 0x90u))
        return;                                 /* KEY TRANSPOSE took it: no sound (#39) */
    if ((st & 0xF0u) == 0x90u || (st & 0xF0u) == 0x80u)  /* MIDI notes held count as chord keys (SEQ view) */
        ui_chord_note(&I.u, d1, d2, (st & 0xF0u) == 0x90u && d2);
    if ((st & 0xF0u) == 0xB0u && ui_cc(&I.u, d1, d2, H->ms()))
        return;
    if ((st & 0xF0u) == 0xC0u) {                /* G41: a program change loads the patch */
        (void)ui_program_change(&I.u, d1, H->ms());
        return;
    }
    play_midi(&I.p, st, d1, d2);
}

/* ---------------------------------------------------------------- panel */
/* OCT- / OCT+: lit off center; an SMK-37's outer keys go on from key 0's note */
static void octave_shown(void)
{
    H->led(HB_BTN_OCT_DOWN, play_oct_led(&I.p, PLAY_OCT_DOWN));
    H->led(HB_BTN_OCT_UP, play_oct_led(&I.p, PLAY_OCT_UP));
    if (HB_HOST_HAS(H, key_base))
        H->key_base((uint32_t)((int32_t)PLAY_KEY0 + 12 * I.p.oct));
}

/* the section buttons and EDIT, as ui_led says (sent when one changes, and all on draw(full)) */
static uint8_t led_sent[16];
static void page_leds(uint32_t all)
{
    static const uint8_t BTN[] = {HB_BTN_SEL, HB_BTN_ENV, HB_BTN_LFO, HB_BTN_FX, HB_BTN_EDIT, HB_BTN_GLO,
                                  HB_BTN_SEQ, HB_BTN_PLAY, HB_BTN_REC};
    uint32_t i;
    for (i = 0; i < sizeof BTN; i++) {
        uint32_t v = ui_led(&I.u, BTN[i]);
        if (all || led_sent[BTN[i]] != v) {
            led_sent[BTN[i]] = (uint8_t)v;
            H->led(BTN[i], v);
        }
    }
}

static void key_leds(uint32_t all)
{
    inst_key_leds(&I, all);
}

static void ui_ev(uint32_t ev, int32_t arg)
{
    uint32_t id = HB_EV_ID(ev), kind = HB_EV_KIND(ev);
    switch (kind) {
    case HB_EV_KEY_DOWN:                        /* arg: the velocity, 0 an unsensed key (G32's, then) */
    case HB_EV_KEY_UP:
        inst_key(&I, id, kind == HB_EV_KEY_DOWN, arg);
        return;
    case HB_EV_BTN_DOWN:
        if ((id == HB_BTN_OCT_DOWN || id == HB_BTN_OCT_UP) && !I.u.boot) {   /* (the boot: a skip only) */
            play_octave(&I.p, id == HB_BTN_OCT_UP ? 1 : -1);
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
    ui_event(&I.u, ev, arg, H->ms());             /* pages and knobs */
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
    uint32_t c = ui_sense_curve(&I.u);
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
    uint32_t t = syx_tick(&I.imp, &I.p);
    if (t == SYX_TICK_NONE)
        return;
    syx_note(&I.imp, s);
    ui_note(&I.u, s, H->ms());
    H->log_u32(t == SYX_TICK_WRITTEN ? "fm1-8p: import written, tones" : "fm1-8p: import NOT written, tones",
               I.imp.count);
}
static int data(const uint8_t *p, uint32_t n)
{
    int rc = syx_data(&I.imp, &I.p, p, n, ui_import_busy(&I.u));
    if (rc) {
        if (!I.imp.quiet) {                       /* (the rest of a refused file: the first reason stays) */
            ui_note(&I.u, syx_refusal(rc), H->ms());
            H->log_u32("fm1-8p: import refused, code", (uint32_t)rc);
        }
    } else if (n && p[0] == HB_FILE_END) {
        H->log_u32("fm1-8p: import into slot (0..95)", I.imp.first);
        H->log_u32("fm1-8p: import tones", I.imp.count);
        if (I.imp.dropped)
            H->log_u32("fm1-8p: import tones past B48, left out", I.imp.dropped);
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
        settings_load(&I.u.set, &SETTINGS);
        I.u.shown_theme = I.u.set.theme;            /* (shown at once: the boot draws in it, no switch after) */
        seq_set_clock_source(play_seq(&I.p), I.u.set.clock_src);   /* (G13, #38) */
        seq_set_clock_out(play_seq(&I.p), I.u.set.clock_out);      /* (G14, #286) */
        set_loaded = 1;
    }
    if (play_store_pending(&I.p)) {               /* the first draws: the boot screen, and between */
        static uint32_t full_held;              /* its parts a flash bank each (#50) */
        full_held |= full;
        if (full_held || !ui_draw_idle()) {     /* a part to draw (a full one first) */
            ui_draw_frame(full_held);
            full_held = 0;
        } else {
            ui_draw_frame(0);                   /* (its time and anything it marked) */
            if (ui_draw_idle()) {               /* still nothing to draw: a bank */
                (void)play_store_tick(&I.p);
                I.u.dirty |= UI_D_FOOT;           /* (its load bar) */
            }
        }
        key_leds(0);                            /* (the boot's sweep) */
        return;
    }
    ui_boot_loaded(&I.u);                         /* (all read: the boot screen may end) */
    (void)pattern_takeover(play_patterns(&I.p));  /* a queued pattern that took over (#40, #324) */
    seq_clock_poll(play_seq(&I.p), H->ticks());   /* a MIDI clock gone stops what it ran (#38) */
    (void)settings_tick(&I.u.set, &I.u.set_dirty, I.u.set_changed_ms, H->ms(), play_silent(&I.p), &SETTINGS);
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

/* The user slots (patch_store.c): fm1-dock's banks 1 and 2, found by this module's name; the pattern
 * slots banks 3 and 4 (#40) */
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
    set_loaded = 0;                             /* read on the first draw, as the slots */
    curve_sent = UI_SENSE_CURVE_HOST;           /* (the host starts each module at its own curve) */
    ui_draw_init(h, inst_play(&I), &I.u);
    if (inst_init(&I, HB_HOST_HAS(H, bank_free) ? &FLASH : 0, &SETTINGS) != 0) {
        H->log("fm1-8p: engine init failed");
        return 1;                               /* the host falls back to the sine */
    }
    octave_shown();
    page_leds(1);
    key_leds(1);
    H->log_u32("fm1-8p: ready, voices", PLAY_VOICES);
    return 0;
}

/* ---------------------------------------------------------------- the instrument's outputs */
uint32_t inst_host_ms(void)
{
    return H->ms();
}
uint32_t inst_host_ticks(void)
{
    return H->ticks();
}
void inst_host_midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    H->midi_send(st, d1, d2);
}
void inst_host_led(uint32_t button, uint32_t v)
{
    H->led(button, v);
}
void inst_host_key_led(uint32_t k, uint32_t v)
{
    H->led(HB_LED_KEY(k), v);
}
void inst_host_key_base(int32_t note)
{
    if (HB_HOST_HAS(H, key_base))
        H->key_base((uint32_t)note);
}
void inst_host_sense(uint32_t curve)
{
    if (HB_HOST_HAS(H, sense_set) && H->sense_set)
        H->sense_set(1, UI_SENSE_DRIVE_HOST, curve, UI_SENSE_CEIL_HOST);
}
void inst_host_paint(uint32_t full)
{
    ui_draw_frame(full);
}
uint32_t inst_host_paint_idle(void)
{
    return ui_draw_idle();
}
void inst_host_log(const char *s, uint32_t v)
{
    H->log_u32(s, v);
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
    seq_clock_out_stop(play_seq(&I.p));           /* (#286: before seq_stop, so one stop, not two) */
    seq_stop(play_seq(&I.p));
    clock_out();
    if (patch_now_ready(play_program(&I.p)))
        syx_flush(&I.imp, &I.p);                    /* (an import that waits: written now, the notes cut) */
}

/* no cc(): midi() takes every channel message; data(): a SysEx import's file */
HB_DESC = {HB_ABI, "FM1-8P", init, release, note, 0, render, ui_ev, draw, 0, 0,
           HB_F_SCREEN | HB_F_PANEL | HB_F_DATA, midi, data};
