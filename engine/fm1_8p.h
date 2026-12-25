/*
 * fm1_8p.h - public interface of the fm1-8p synth engine.
 *
 * Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
 *
 * Plain C99, fixed-point only, no hardware or OS code, no dynamic
 * allocation: the caller owns the fm_engine storage and fm_engine_init
 * sets up everything inside it. fm_engine is about 8.8 KiB (at most
 * FM_ENGINE_BUDGET_32 bytes on 32-bit targets such as the FM-1 and Cortex-M,
 * FM_ENGINE_BUDGET_64 on 64-bit desktops, where the envelopes' settings
 * pointers take 8 bytes: see below the param list), 4 KiB of it
 * the chorus delay line and about 1 KiB the voices' filters, so static
 * storage is recommended; a task stack must have room for it on top of
 * its other use. See docs/fixed-point.md for the number formats.
 *
 * The struct layout is exposed only so callers can allocate it; treat
 * every field as private. Do not copy an fm_engine (assignment, memcpy):
 * its voices point at settings inside it (#19), so a copy's voices would
 * still read the original's. Initialize each one with fm_engine_init.
 *
 * The engine takes no locks. Call every function from one context, or
 * make sure no other call runs while fm_engine_render does (for example,
 * queue MIDI events and apply them between blocks in the audio
 * callback).
 */
#ifndef FM1_8P_H
#define FM1_8P_H

#include <stdint.h>

#include "chorus_state.h"
#include "voice.h"

/* The sound of a patch, as a number (#494): add 1 when a change alters how an existing patch sounds, with a
 * line in CHANGELOG.md. Patch files keep it (docs/patch-file.md). It does not cover the voice count. */
#define FM_SOUND_REVISION 1

#define FM_MAX_VOICES 8
/* The mix gain over the voice count, Q1.30: 0.25 (the -12 dB of headroom of
 * #24) times PG-8X 2.0.13's 3.17 dB (#102), about 0.360, to the nearest. The
 * sum of the voices is scaled by FM_MIX_GAIN_Q30 / voice_count, rounded
 * down, times the VCA LEVEL (#169). */
#define FM_MIX_GAIN_Q30 386669466u
/* The output stage's gain (#342, engine/output.c): the soft clip's int16
 * times 2^shift, clamped at +-32767. 0 is the engine's own level (the
 * default, what the gate and the scorecard render); the FM-1 module plays at
 * FM_OUT_SHIFT_DEVICE: 0, the engine's level, #320. */
#define FM_OUT_SHIFT_DEVICE 0
#define FM_OUT_SHIFT_MAX 4

/* Frames mixed at a time inside fm_engine_render (any block size works). */
#define FM_MIX_FRAMES 64
/* settings that glide with setting_glide (#146) */
#define FM_GLIDE_SETTINGS 9
/* Keys unison mode remembers for last-note priority (oldest dropped). */
#define FM_HELD_MAX 16

typedef enum {
    FM_OK = 0,
    FM_ERR_ARG = -1 /* bad argument (null pointer, rate, voice count, id) */
} fm_status;

/* Parameter IDs (fm_param_id), generated from tools/params.py. */
#include "fm1_8p_params.h"

/*
 * fm_engine's size budget: a base plus 4 bytes a param (fm_engine.params),
 * so a new param needs no edit here. Anything else that grows (voice state,
 * the chorus) must raise the base. The FM-1 build checks the 32-bit budget
 * (engine/engine.c), the host tests the 64-bit one (tests/test_chorus.c).
 */
#define FM_ENGINE_BUDGET_BASE_32 8840u     /* +2048: the chorus delay line's samples are int32, not int16 (#433); +8 of
                                            * the 36 bytes a cut tail's ramp takes (last, cut) */
#define FM_ENGINE_BUDGET_BASE_64 9000u     /* +2048: the chorus delay line (#433), as on 32-bit */
#define FM_ENGINE_BUDGET_32 (FM_ENGINE_BUDGET_BASE_32 + 4u * (unsigned)FM_PARAM_COUNT)
#define FM_ENGINE_BUDGET_64 (FM_ENGINE_BUDGET_BASE_64 + 4u * (unsigned)FM_PARAM_COUNT)

/* Values of FM_PARAM_VOICE_MODE (see docs/voices.md#unison). */
#define FM_VOICE_MODE_POLY 0
#define FM_VOICE_MODE_UNISON 1

typedef struct {
    uint16_t id;
    const char *name;
    int32_t min, max, def;
} fm_param_info;

/* Range and default for a parameter, or NULL for an unknown id. */
const fm_param_info *fm_param_info_get(uint16_t id);

typedef struct {
    uint32_t sample_rate;
    uint8_t voice_count;
    uint8_t out_shift; /* fm_engine_set_output_shift (#342) */
    uint8_t spare;     /* 1: voices[voice_count] is the spare voice (fm_engine_set_spare_voice) */
    int32_t params[FM_PARAM_COUNT];
    int32_t mix_gain; /* Q1.30, applied to the sum of the voices */
    int32_t source_lp; /* the source lowpass's last input, Q8.24 (engine/output.h, #299) */
    int32_t source_lp_a; /* and its weight for this sample rate, Q15 */
    uint32_t stamp;   /* counts note ons and offs, to age the voices */
    fm_env_settings amp_set;    /* every voice's amp envelope reads these */
    fm_env_settings filter_set; /* and its filter envelope these (#19) */
    fm_env_settings gate_set;   /* the amp envelope's with amp_gate (#63) */
    uint8_t pedal_down;    /* sustain pedal (CC 64 >= 64) */
    int32_t bend_value;    /* last pitch bend, -8192..8191 from center */
    int32_t bend;          /* Q16.16 semitones added to every note */
    fm_voice voices[FM_MAX_VOICES];
    int32_t detune[FM_MAX_VOICES]; /* Q16.16 semitones each voice is off by */
    uint8_t held[FM_HELD_MAX]; /* unison: keys down, oldest first */
    uint8_t held_count;
    fm_lfo lfo;          /* one LFO for every voice (docs/modulation.md) */
    fm_voice_mod mod;    /* what the LFO does to each voice */
    uint32_t tick_left;  /* samples until the next control tick */
    uint32_t ticks;      /* control ticks since init */
    uint8_t mod_on;      /* the last tick applied a nonzero depth */
    uint8_t glide_moving; /* setting_glide (#146): a setting is on its way */
    uint8_t wheel_moving; /* the mod wheel (#41) is on its way to wheel_to */
    uint8_t porta_moving; /* portamento (#62): a voice is still gliding */
    uint8_t porta_has;    /* porta_from is a note (none yet after init) */
    int32_t wheel;        /* the mod wheel (CC1) as the depths use it, 0..127 << 8 */
    int32_t wheel_to;     /* where it goes: the last CC1 << 8 */
    /* portamento (#62): each voice's glide still to go, Q16.16 semitones (0 settled), falling by
     * porta_k (one control tick of 1 - exp(-tick / tau), Q30) each tick; the note the newest note
     * glides from (the one played before it), and the newest, Q16.16 */
    int32_t porta[FM_MAX_VOICES];
    int32_t porta_k;
    int32_t porta_from, porta_newest;
    /* a tail cut short in the spare voice ends in a ramp: the last sample each voice added to the mix, and what is left
     * of the ramp, Q8.24 */
    int32_t last[FM_MAX_VOICES];
    int32_t cut;
    int32_t mix[FM_MIX_FRAMES]; /* render scratch, Q8.24; kept off the stack */
    /* the chorus's right side, Q8.24; before the chorus writes it, the
     * voices' scratch (each voice's oscillators for the chunk): the chorus
     * only writes it (chorus_block_writes_right_without_reading_it) */
    int32_t mix_right[FM_MIX_FRAMES];
    /* setting_glide (#146): where each gliding setting is now, Q8 in
     * its own units (its parameter holds it rounded), where it goes, and
     * the one-pole's step (1 - a, Q16) */
    int32_t glide_cur[FM_GLIDE_SETTINGS];
    int16_t glide_to[FM_GLIDE_SETTINGS];
    int32_t glide_k;
    /* output stage, after the voices are mixed: about 4.1 KiB, almost
     * all of it the delay line (see chorus_state.h) */
    fm_chorus chorus;
} fm_engine;

/*
 * Sets up `e` for `voice_count` voices (1..FM_MAX_VOICES) at
 * `sample_rate` Hz (8000..192000) with every parameter at its default.
 * Each note takes a voice; with more notes than voices the engine steals
 * one (the rule is in docs/voices.md). In unison mode (FM_PARAM_VOICE_MODE)
 * every voice plays the newest note instead, detuned. Each voice is mixed at
 * 1 / voice_count, then -2.85 dB (PG-8X 2.0.13's level, #102); past the
 * knee at -2.85 dBFS a soft clip bends the output short of full scale.
 */
fm_status fm_engine_init(fm_engine *e, uint32_t sample_rate,
                         uint8_t voice_count);

/*
 * The spare voice (docs/voices.md#the-spare-voice), 1 on or 0 off; off after
 * fm_engine_init. On, a release that a new note would cut plays on in a voice
 * past the `voice_count` ones, one at a time, at the same level as they do; no
 * note is ever given to it. It costs one voice more to render while a tail
 * plays, so a patch with sync, cross-mod or a spike wave, too costly for that,
 * never gets it, nor one with the gate on, nor any key while a sounding note's
 * release, after key follow, is under 50 ms. FM_ERR_ARG
 * when every one of the FM_MAX_VOICES voices is in use already.
 */
fm_status fm_engine_set_spare_voice(fm_engine *e, uint8_t on);

/*
 * Note numbers and velocities are MIDI 0..127; others are ignored.
 * Velocity 0 is a note off. Otherwise it scales the note's amp
 * envelope by the amp_velocity curve (docs/modulation.md#velocity).
 */
void fm_engine_note_on(fm_engine *e, uint8_t note, uint8_t velocity);
void fm_engine_note_off(fm_engine *e, uint8_t note);

/*
 * MIDI control change (controller and value 0..127). Handled: 1 (the mod
 * wheel), 64 (sustain pedal, down at 64 or more), 120 (all sound off:
 * silence now), 121 (reset all controllers: the mod wheel down) and 123
 * (all notes off: release every note, even those the pedal holds).
 * Others are ignored.
 */
void fm_engine_controller(fm_engine *e, uint8_t controller, uint8_t value);

/*
 * A new patch has been loaded. A load is, in this order and with no render
 * between (firmware/play.c, play_render): controller 123 (all notes off),
 * this call once, then the patch's params. The params may also come before
 * the call: the sound is the same to the bit.
 *
 * The new patch's notes do not start from the last patch's envelopes: a
 * voice that is not sounding has its filter envelope and envelope 2 back at
 * 0 now, and a voice still sounding keeps its release, then starts them
 * from 0 at its next note if it has gone idle by then (struck again while
 * it still sounds it carries on, as any note). The filter's state goes the
 * same way: cleared on a voice not sounding, so the last patch does not
 * drain into the next note as a thump (#504). A param set alone, a knob
 * turned, does not call it: an idle voice's envelopes then carry on, as
 * PG-8X's do through a parameter change (#396).
 */
void fm_engine_patch_loaded(fm_engine *e);

/*
 * MIDI pitch bend, 0..16383 (the 14-bit value; 8192 is center). Full
 * down is -bend_range_semitones, full up 8191/8192 of +range. Sounding
 * notes follow at once. Out-of-range values are ignored.
 */
void fm_engine_pitch_bend(fm_engine *e, uint16_t value);

/*
 * Sets a parameter; values outside its range are clamped. Returns
 * FM_ERR_ARG for an unknown id.
 */
fm_status fm_engine_set_param(fm_engine *e, uint16_t id, int32_t value);
/* Current value of a parameter, or 0 for an unknown id. */
int32_t fm_engine_get_param(const fm_engine *e, uint16_t id);

/*
 * Number of voices sounding (attack through release). A voice goes idle
 * once its release reaches silence.
 */
uint8_t fm_engine_active_voices(const fm_engine *e);

/*
 * The output gain in doublings, 0..FM_OUT_SHIFT_MAX (FM_ERR_ARG past it):
 * every sample from now on is the soft clip's output times 2^shift,
 * clamped at +-32767. fm_engine_init sets 0.
 */
fm_status fm_engine_set_output_shift(fm_engine *e, uint8_t shift);

/* Renders `frames` interleaved stereo frames (L, R) of signed 16-bit. */
void fm_engine_render(fm_engine *e, int16_t *out, uint32_t frames);

/*
 * The same sound for a program that mixes it with other sound before an output stage of its own (#500): adds
 * `frames` interleaved stereo frames (L, R) of the engine's mix to what `mix` holds, so clear it first or let it
 * hold the other sound. Each call moves the engine on as fm_engine_render does: call one or the other for a block.
 *
 * The mix is Q8.24, taken before the soft clip and fm_engine_set_output_shift's gain. int16 full scale, 32768, is
 * FM_RENDER_ADD_FULL_SCALE here: 0.5 and not 1.0, because fm_engine_render's +6 dB makeup is a doubling on the way
 * to int16. So up to the soft clip's knee (-2.85 dBFS), at output shift 0, mix >> 8 is fm_engine_render's sample.
 * Over the knee this one is not bent, so the program must limit its own output.
 *
 * With the spare voice off, as it is until fm_engine_set_spare_voice turns it on, one call adds at most
 * FM_RENDER_ADD_MAX to a sample, plus or minus, whatever the patch and the voice count: 17
 * times full scale (derived in docs/fixed-point.md; the loudest measured is 5.6 times, at full resonance). For
 * scale: every voice's two saws at full and in phase, the filter open and the highpass off, reach 1.44 times full
 * scale, 3.2 with the chorus; the spike wave, the ring and the bass boost go higher. int32 holds 15 times
 * FM_RENDER_ADD_MAX; past that the caller's sum overflows. With the spare voice on, a saved tail is one voice more at
 * the same level: the most is then FM_RENDER_ADD_MAX * (voice_count + 1) / voice_count, twice it with one voice.
 *
 * Its end: from FM_RENDER_ADD_TAIL frames after the last voice stops (fm_engine_active_voices is 0) every sample it
 * adds is exactly 0, until the next note or change. A program may stop calling it there, and start again before the
 * next note. Test the voices too, not only for zeros: a sounding voice can play 0 (a slow attack, a level at 0).
 * While it doesn't call, the engine stands still: the LFO and the chorus's sweep, the filter envelope's and envelope
 * 2's releases on idle voices (#396), a setting on its way to a new value (setting_glide) and the mod wheel go on from
 * where they stopped. A long filter release can so make the next note audibly brighter than if it had run down: call
 * on until it has, or fm_engine_patch_loaded before that note, which starts both envelopes from 0. A setting or wheel
 * moved meanwhile starts its glide with the next call.
 */
#define FM_RENDER_ADD_FULL_SCALE (1 << 23)
#define FM_RENDER_ADD_MAX (17 * FM_RENDER_ADD_FULL_SCALE)
#define FM_RENDER_ADD_TAIL 2048u
void fm_engine_render_add(fm_engine *e, int32_t *mix, uint32_t frames);

#endif /* FM1_8P_H */
