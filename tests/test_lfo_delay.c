/*
 * One LFO delay for all voices (#501), as PG-8X 2.0.13 plays it (measured
 * 2026-12-24, 6 voices, DCO-1 alone, a 38-cent vibrato): a note played with
 * no key down starts the delay again for everything that sounds, at once;
 * played while a key is down it changes nothing, and joins at the depth the
 * others are at. "Key down" goes by voice: a sounding voice whose key is
 * down. The pedal's notes don't count, nor a key whose voice was stolen.
 *
 * The LFO is a square at 0.1 Hz, high for its first 5 s, so a voice's
 * modulation sum is the fade itself: 0 to LD_FULL.
 */
#include "../engine/fm1_8p.h"

#define LD_RATE 48000u
#define LD_FULL 65536 /* 1200 cents, Q16.16 octaves */

static fm_engine ld_eng;
static int16_t ld_buf[LD_RATE / 100 * 2];

static void ld_run(uint32_t ms)
{
    while (ms) {
        uint32_t k = ms < 10 ? ms : 10;
        fm_engine_render(&ld_eng, ld_buf, LD_RATE / 1000u * k);
        ms -= k;
    }
}

/* 4 voices, a 100 ms delay (so a 200 ms fade: full at 300 ms), a 3 s release */
static void ld_init(int unison)
{
    fm_engine_init(&ld_eng, LD_RATE, 4);
    if (unison) fm_engine_set_param(&ld_eng, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    fm_engine_set_param(&ld_eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&ld_eng, FM_PARAM_AMP_RELEASE_MS, 3000);
    fm_engine_set_param(&ld_eng, FM_PARAM_LFO_WAVE, FM_LFO_SQUARE);
    fm_engine_set_param(&ld_eng, FM_PARAM_LFO_RATE_CENTIHZ, 10);
    fm_engine_set_param(&ld_eng, FM_PARAM_LFO_PITCH_CENTS, 1200);
    fm_engine_set_param(&ld_eng, FM_PARAM_LFO_DELAY_MS, 100);
}

/* the depth the voice sounding `note` is at, -1 if none does */
static int32_t ld_at(uint8_t note)
{
    uint8_t i;
    for (i = 0; i < ld_eng.voice_count; i++)
        if (fm_voice_plays(&ld_eng.voices[i], note)) return fm_mod_get(&ld_eng.voices[i].mod, FM_MOD_PITCH1);
    return -1;
}

static void ld_on(uint8_t note) { fm_engine_note_on(&ld_eng, note, 100); }
static void ld_off(uint8_t note) { fm_engine_note_off(&ld_eng, note); }

/* both notes 1 ms after the new one at full depth, or both starting again and halfway up 200 ms on */
#define LD_JOINS(was, now) do { \
        ld_run(1); \
        TT_CHECK_EQ(ld_at(was), LD_FULL); \
        TT_CHECK_EQ(ld_at(now), LD_FULL); \
    } while (0)
#define LD_RESTARTS(was, now) do { \
        ld_run(1); \
        TT_CHECK_EQ(ld_at(was), 0); \
        TT_CHECK_EQ(ld_at(now), 0); \
        ld_run(98); \
        TT_CHECK_EQ(ld_at(was), 0); \
        ld_run(101); \
        TT_CHECK_NEAR(ld_at(was), LD_FULL / 2, LD_FULL / 50); \
        TT_CHECK_EQ(ld_at(now), ld_at(was)); \
        ld_run(110); \
        TT_CHECK_EQ(ld_at(was), LD_FULL); \
        TT_CHECK_EQ(ld_at(now), LD_FULL); \
    } while (0)

TT_TEST(lfo_delay_a_note_added_to_a_held_key_joins_at_full_depth)
{
    ld_init(0);
    ld_on(60);
    ld_run(500);
    ld_on(77);
    LD_JOINS(60, 77);
}

TT_TEST(lfo_delay_a_note_with_no_key_down_starts_it_again_for_the_ringing_ones)
{
    ld_init(0);
    ld_on(60);
    ld_run(500);
    ld_off(60);
    ld_run(50);
    TT_CHECK_EQ(ld_at(60), LD_FULL); /* letting go changes nothing */
    ld_on(77);
    LD_RESTARTS(60, 77);
}

TT_TEST(lfo_delay_a_note_added_during_the_fade_follows_it)
{
    ld_init(0);
    ld_on(60);
    ld_run(50);
    ld_on(77); /* in the delay */
    ld_run(100);
    TT_CHECK_NEAR(ld_at(60), LD_FULL / 4, LD_FULL / 50); /* 150 ms after the first note, not the second */
    TT_CHECK_EQ(ld_at(77), ld_at(60));
    ld_on(72); /* in the fade */
    ld_run(50);
    TT_CHECK_NEAR(ld_at(60), LD_FULL / 2, LD_FULL / 50);
    TT_CHECK_EQ(ld_at(72), ld_at(60));
}

TT_TEST(lfo_delay_one_key_still_down_of_two_is_enough)
{
    ld_init(0);
    ld_on(60);
    ld_on(64);
    ld_run(500);
    ld_off(64);
    ld_run(50);
    ld_on(77);
    LD_JOINS(60, 77);
}

TT_TEST(lfo_delay_the_same_key_on_its_ringing_tail_starts_it_again)
{
    ld_init(0);
    ld_on(60);
    ld_run(500);
    ld_off(60);
    ld_run(50);
    ld_on(60);
    LD_RESTARTS(60, 60);
}

/* a fifth key takes the first one's voice; the four are let go, the first key stays down, but it has no
 * voice: the next note starts the delay again */
TT_TEST(lfo_delay_a_held_key_whose_voice_was_stolen_does_not_count)
{
    uint8_t k;
    ld_init(0);
    for (k = 60; k < 65; k++) ld_on(k);
    TT_CHECK_EQ(ld_at(60), -1);
    ld_run(500);
    for (k = 61; k < 65; k++) ld_off(k);
    ld_run(50);
    TT_CHECK_EQ(ld_at(64), LD_FULL);
    ld_on(77);
    LD_RESTARTS(64, 77);
}

/* a steal under held keys starts nothing: all four held and a fifth key, then one let go and its ringing voice
 * taken (PG-8X, 2026-12-24: 38 cents from the start in both, and the held note with it) */
TT_TEST(lfo_delay_a_steal_under_a_held_key_joins_at_full_depth)
{
    uint8_t k;
    ld_init(0);
    for (k = 60; k < 64; k++) ld_on(k);
    ld_run(500);
    ld_on(77); /* takes C4's, the oldest */
    TT_CHECK_EQ(ld_at(60), -1);
    LD_JOINS(61, 77);
    ld_off(62);
    ld_run(50);
    ld_on(79); /* takes D4's, the one ringing */
    TT_CHECK_EQ(ld_at(62), -1);
    LD_JOINS(61, 79);
}

TT_TEST(lfo_delay_the_pedals_notes_do_not_count_as_held)
{
    ld_init(0);
    fm_engine_controller(&ld_eng, 64, 127);
    ld_on(60);
    ld_run(500);
    ld_off(60);
    ld_run(50);
    ld_on(77);
    LD_RESTARTS(60, 77);
}

TT_TEST(lfo_delay_in_unison_goes_by_the_held_key_too)
{
    ld_init(1);
    ld_on(60);
    ld_run(500);
    ld_on(77); /* over a held key */
    LD_JOINS(77, 77);
    ld_off(77); /* back to C4, legato */
    LD_JOINS(60, 60);
    ld_off(60);
    ld_run(50);
    ld_on(72); /* on the ringing tail */
    LD_RESTARTS(72, 72);
}

/* after all notes off (a patch load sends it too), and after all sound off */
TT_TEST(lfo_delay_starts_again_after_all_notes_off_a_load_and_all_sound_off)
{
    int k;
    for (k = 0; k < 3; k++) {
        ld_init(0);
        ld_on(60);
        ld_run(500);
        fm_engine_controller(&ld_eng, k == 2 ? 120 : 123, 0); /* the key is still down */
        if (k == 1) fm_engine_patch_loaded(&ld_eng);
        ld_run(50);
        TT_CHECK_EQ(ld_at(60), k == 2 ? -1 : LD_FULL);
        ld_on(77);
        if (k == 2) LD_RESTARTS(77, 77);
        else LD_RESTARTS(60, 77);
    }
}

/* a voice mode switch lets go of every voice, so the next note starts the delay again, the key down or not */
TT_TEST(lfo_delay_starts_again_after_a_voice_mode_switch)
{
    ld_init(0);
    ld_on(60);
    ld_run(500);
    fm_engine_set_param(&ld_eng, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    ld_run(50);
    ld_on(77);
    LD_RESTARTS(77, 77);
}

/* with no delay a restart changes nothing: the ringing note stays at full depth on every sample */
TT_TEST(lfo_delay_of_0_has_nothing_to_start_again)
{
    int k, low = 0;
    ld_init(0);
    fm_engine_set_param(&ld_eng, FM_PARAM_LFO_DELAY_MS, 0);
    ld_on(60);
    ld_run(20);
    ld_off(60);
    ld_run(20);
    ld_on(77);
    for (k = 0; k < 100; k++) {
        low += ld_at(60) != LD_FULL;
        fm_engine_render(&ld_eng, ld_buf, 1);
    }
    TT_CHECK_EQ(low, 0);
    TT_CHECK_EQ(ld_at(77), LD_FULL);
}

/* the drop is at once (PG-8X: flat within 15 ms), at the first control tick, wherever the LFO goes */
TT_TEST(lfo_delay_a_restart_reaches_the_cutoff_and_the_pulse_width_at_once)
{
    static const uint8_t dest[3] = {FM_MOD_PITCH1, FM_MOD_PW, FM_MOD_CUTOFF};
    int k;
    for (k = 0; k < 3; k++) {
        ld_init(0);
        fm_engine_set_param(&ld_eng, FM_PARAM_LFO_PW_PCT, 30);
        fm_engine_set_param(&ld_eng, FM_PARAM_LFO_CUTOFF_CENTS, 1200);
        ld_on(60);
        ld_run(500);
        ld_off(60);
        ld_run(50);
        TT_CHECK(fm_mod_get(&ld_eng.voices[0].mod, dest[k]) > 0);
        ld_on(77);
        fm_engine_render(&ld_eng, ld_buf, 33);
        TT_CHECK_EQ(fm_mod_get(&ld_eng.voices[0].mod, dest[k]), 0);
    }
}

static void run_lfo_delay_tests(void)
{
    TT_RUN(lfo_delay_a_note_added_to_a_held_key_joins_at_full_depth);
    TT_RUN(lfo_delay_a_note_with_no_key_down_starts_it_again_for_the_ringing_ones);
    TT_RUN(lfo_delay_a_note_added_during_the_fade_follows_it);
    TT_RUN(lfo_delay_one_key_still_down_of_two_is_enough);
    TT_RUN(lfo_delay_the_same_key_on_its_ringing_tail_starts_it_again);
    TT_RUN(lfo_delay_a_held_key_whose_voice_was_stolen_does_not_count);
    TT_RUN(lfo_delay_a_steal_under_a_held_key_joins_at_full_depth);
    TT_RUN(lfo_delay_the_pedals_notes_do_not_count_as_held);
    TT_RUN(lfo_delay_in_unison_goes_by_the_held_key_too);
    TT_RUN(lfo_delay_starts_again_after_all_notes_off_a_load_and_all_sound_off);
    TT_RUN(lfo_delay_starts_again_after_a_voice_mode_switch);
    TT_RUN(lfo_delay_of_0_has_nothing_to_start_again);
    TT_RUN(lfo_delay_a_restart_reaches_the_cutoff_and_the_pulse_width_at_once);
}
