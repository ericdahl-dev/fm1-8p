/*
 * The spare voice (docs/voices.md#the-spare-voice): a release that a new note
 * would cut goes on in a voice of its own. The judge is an engine with one
 * voice more at the same mix gain: while one tail is saved, both play the
 * same samples.
 */
#include "../engine/fm1_8p.h"
#include <string.h>

#define SPV_RATE 44100u
#define SPV_MS (SPV_RATE / 1000u)

static fm_engine spv_a, spv_b;
static uint8_t spv_five;     /* spv_b has five voices: at four's mix gain, which a setting may set again */
static int16_t spv_out_a[SPV_MS * 2], spv_out_b[SPV_MS * 2];

/* four voices, the spare one on or off */
static void spv_init(fm_engine *e, uint8_t voices, uint8_t spare)
{
    spv_five = 0;
    TT_CHECK_EQ(fm_engine_init(e, SPV_RATE, voices), FM_OK);
    TT_CHECK_EQ(fm_engine_set_spare_voice(e, spare), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(e, FM_PARAM_AMP_RELEASE_MS, 2000), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(e, FM_PARAM_AMP_SUSTAIN, 1000), FM_OK);
}

static void spv_set(uint16_t id, int32_t v)
{
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, id, v), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&spv_b, id, v), FM_OK);
}

static void spv_on(uint8_t note)
{
    fm_engine_note_on(&spv_a, note, 100);
    fm_engine_note_on(&spv_b, note, 100);
}

static void spv_off(uint8_t note)
{
    fm_engine_note_off(&spv_a, note);
    fm_engine_note_off(&spv_b, note);
}

/* both play `ms`; how many samples differ */
static uint32_t spv_run(uint32_t ms)
{
    uint32_t i, bad = 0;
    while (ms--) {
        if (spv_five) spv_b.mix_gain = spv_a.mix_gain;
        fm_engine_render(&spv_a, spv_out_a, SPV_MS);
        fm_engine_render(&spv_b, spv_out_b, SPV_MS);
        for (i = 0; i < SPV_MS * 2; i++) bad += spv_out_a[i] != spv_out_b[i];
    }
    return bad;
}

/* four voices and the spare against five voices at four's mix gain */
static void spv_against_five(void)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 5, 0);
    spv_five = 1;
}

/* four keys down, the first one up: the next key cuts its release */
static void spv_chord(void)
{
    uint8_t n;
    for (n = 60; n < 64; n++) spv_on(n);
    TT_CHECK_EQ(spv_run(50), 0);
    spv_off(60);
    TT_CHECK_EQ(spv_run(20), 0);
}

TT_TEST(the_spare_voice_finishes_a_release_a_new_note_would_cut)
{
    spv_against_five();
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(300), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

/* everything a sounding note follows, the tail follows too: a bend, the wheel, the LFO, a glide and each setting */
TT_TEST(a_saved_tail_follows_the_controls_like_any_voice)
{
    spv_against_five();
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 7000);
    spv_set(FM_PARAM_FILTER_ENV_AMOUNT_CENTS, 3000);
    spv_set(FM_PARAM_FILTER_ENV_RELEASE_MS, 3000);
    spv_set(FM_PARAM_PORTAMENTO_MS, 400);
    spv_set(FM_PARAM_LFO_PITCH_CENTS, 30);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(30), 0);
    fm_engine_pitch_bend(&spv_a, 12000), fm_engine_pitch_bend(&spv_b, 12000);
    TT_CHECK_EQ(spv_run(30), 0);
    fm_engine_controller(&spv_a, 1, 90), fm_engine_controller(&spv_b, 1, 90);
    spv_set(FM_PARAM_WHEEL_CUTOFF_CENTS, 2000);
    TT_CHECK_EQ(spv_run(30), 0);
    spv_set(FM_PARAM_FILTER_ENV_RELEASE_MS, 500);
    spv_set(FM_PARAM_AMP_RELEASE_MS, 900);
    TT_CHECK_EQ(spv_run(30), 0);
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
    spv_set(FM_PARAM_FILTER_RESONANCE, 600);
    spv_set(FM_PARAM_LFO_CUTOFF_CENTS, 1200);
    TT_CHECK_EQ(spv_run(30), 0);
    spv_set(FM_PARAM_PORTAMENTO_MS, 0);
    fm_engine_patch_loaded(&spv_a), fm_engine_patch_loaded(&spv_b);
    TT_CHECK_EQ(spv_run(30), 0);
    spv_set(FM_PARAM_SETTING_GLIDE, 1);
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 6000);
    TT_CHECK_EQ(spv_run(30), 0);
    fm_engine_controller(&spv_a, 64, 127), fm_engine_controller(&spv_b, 64, 127);
    spv_off(72); /* held by the pedal, then let go with it */
    TT_CHECK_EQ(spv_run(10), 0);
    fm_engine_controller(&spv_a, 64, 0), fm_engine_controller(&spv_b, 64, 0);
    TT_CHECK_EQ(spv_run(10), 0);
    spv_set(FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON); /* no note: every voice ends at its pitch */
    TT_CHECK_EQ(spv_run(30), 0);
    fm_engine_controller(&spv_a, 123, 0), fm_engine_controller(&spv_b, 123, 0);
    TT_CHECK_EQ(spv_run(30), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    spv_set(FM_PARAM_AMP_GATE, 1);
    TT_CHECK_EQ(spv_run(2), 0);
    spv_set(FM_PARAM_AMP_GATE, 0);
    TT_CHECK_EQ(spv_run(30), 0);
    fm_engine_controller(&spv_a, 120, 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 0);
}

/* a saved tail ends in its own time, and the spare voice is then there for the next one */
TT_TEST(the_spare_voice_is_free_again_when_its_tail_ends)
{
    spv_against_five();
    spv_set(FM_PARAM_AMP_RELEASE_MS, 50);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(800), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
    spv_off(61);
    TT_CHECK_EQ(spv_run(5), 0);
    spv_on(74);
    TT_CHECK_EQ(spv_run(5), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

/* the key of the saved tail again: it plays on from its tail, as on a free voice, not beside it */
TT_TEST(a_key_played_again_takes_its_tail_back)
{
    spv_against_five();
    spv_chord();
    spv_on(72);
    spv_off(61);
    TT_CHECK_EQ(spv_run(50), 0);
    spv_on(60);
    TT_CHECK_EQ(spv_run(100), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

/* what the spare voice leaves alone: against four voices without it */
static void spv_against_none(void)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 0);
}

TT_TEST(a_second_tail_is_cut_as_without_the_spare_voice)
{
    int32_t was;
    spv_against_none();
    spv_chord();
    spv_on(72);
    spv_off(61);
    (void)spv_run(20);
    was = fm_env_level(&spv_a.voices[1].amp_env);
    TT_CHECK_EQ(was, fm_env_level(&spv_b.voices[1].amp_env));
    TT_CHECK(was > FM_ENV_FULL / 4);
    spv_on(74);
    TT_CHECK(fm_voice_plays(&spv_a.voices[4], 60)); /* the first tail plays on */
    TT_CHECK(fm_voice_plays(&spv_a.voices[1], 74));
    TT_CHECK_EQ(fm_env_level(&spv_a.voices[1].amp_env), was); /* on from the cut note's level: no click */
    (void)spv_run(20);
    TT_CHECK_EQ(fm_env_level(&spv_a.voices[1].amp_env), fm_env_level(&spv_b.voices[1].amp_env));
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

TT_TEST(a_held_note_is_stolen_as_without_the_spare_voice)
{
    uint8_t n;
    spv_against_none();
    for (n = 60; n < 66; n++) {
        spv_on(n);
        TT_CHECK_EQ(spv_run(10), 0);
    }
    fm_engine_controller(&spv_a, 64, 127), fm_engine_controller(&spv_b, 64, 127);
    spv_off(65);
    spv_on(70);
    TT_CHECK_EQ(spv_run(50), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* sync, cross-mod or a spike wave: too costly for a fifth voice; the ring and the other waves are not */
TT_TEST(a_costly_patch_gets_no_spare_voice)
{
    static const struct { uint16_t id; int32_t value; int spare; } c[] = {
        {FM_PARAM_OSC_SYNC, 1, 0}, {FM_PARAM_OSC_XMOD, 1, 0},
        {FM_PARAM_OSC1_WAVE, FM_WAVE_SPIKE, 0}, {FM_PARAM_OSC2_WAVE, FM_WAVE_SPIKE, 0},
        {FM_PARAM_OSC_RING, 1, 1}, {FM_PARAM_OSC1_WAVE, FM_WAVE_PULSE, 1}, {FM_PARAM_OSC2_WAVE, FM_WAVE_SQUARE, 1}};
    uint8_t k;
    for (k = 0; k < sizeof c / sizeof c[0]; k++) {
        spv_against_none();
        spv_set(c[k].id, c[k].value);
        spv_chord();
        spv_on(72);
        TT_CHECK_EQ(spv_run(100) != 0, c[k].spare);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), c[k].spare ? 5 : 4);
    }
}

/* a tail too short to miss is not saved: many voices ending in one block cost more than held ones */
TT_TEST(a_short_release_gets_no_spare_voice)
{
    uint8_t k;
    for (k = 0; k < 3; k++) { /* 49 ms, 50 ms, and the gate's release whatever the setting */
        spv_against_none();
        spv_set(FM_PARAM_AMP_RELEASE_MS, k ? 50 : 49);
        spv_set(FM_PARAM_AMP_GATE, k == 2);
        spv_chord();
        spv_on(72);
        TT_CHECK_EQ(spv_run(1) != 0, k == 1);
        TT_CHECK_EQ(fm_voice_active(&spv_a.voices[4]), k == 1);
    }
}

/* a patch turned costly under a saved tail: it fades within 10 ms, with no step a release would not make */
TT_TEST(a_saved_tail_fades_when_the_patch_turns_costly)
{
    int32_t was, now, worst = 0;
    uint32_t i;
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 0);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_OSC_RING, 1), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&spv_b, FM_PARAM_OSC_RING, 1), FM_OK);
    spv_chord();
    spv_on(72);
    (void)spv_run(20);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_OSC_SYNC, 1), FM_OK);
    was = fm_env_level(&spv_a.voices[4].amp_env);
    for (i = 0; i < SPV_RATE / 100; i++) {
        fm_engine_render(&spv_a, spv_out_a, 1);
        now = fm_env_level(&spv_a.voices[4].amp_env);
        if (was - now > worst) worst = was - now;
        was = now;
    }
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
    TT_CHECK(worst > 0 && worst < FM_ENV_FULL / 20);
}

/* a tail saved under the ring alone, then the patch turned costly */
static void spv_fading(int32_t release_ms)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 1);
    spv_set(FM_PARAM_AMP_RELEASE_MS, release_ms);
    spv_set(FM_PARAM_OSC_RING, 1);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(1), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_OSC_SYNC, 1), FM_OK);
}

/* the int32 render plays and fades the tail as the int16 one does */
TT_TEST(the_int32_render_plays_and_fades_a_saved_tail_too)
{
    static int32_t a[2 * 64], b[2 * 64];
    uint32_t i, k, diff = 0;
    spv_against_five();
    spv_set(FM_PARAM_OSC_RING, 1);
    spv_chord();
    spv_on(72);
    for (k = 0; k < 40; k++) {
        for (i = 0; i < 2 * 64; i++) a[i] = b[i] = 0;
        fm_engine_render_add(&spv_a, a, 64), fm_engine_render_add(&spv_b, b, 64);
        for (i = 0; i < 2 * 64; i++) diff += a[i] != b[i];
    }
    TT_CHECK_EQ(diff, 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_OSC_SYNC, 1), FM_OK);
    for (k = 0; k < SPV_RATE / 100 / 64 + 1; k++) fm_engine_render_add(&spv_a, a, 64);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

TT_TEST(a_longer_release_does_not_stretch_the_fade)
{
    spv_fading(50);
    (void)spv_run(1);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_AMP_RELEASE_MS, 32000), FM_OK);
    (void)spv_run(10);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* a load sets one param at a time: sync on, then off, is never a costly patch to the ear */
TT_TEST(settings_passing_through_a_costly_patch_keep_the_tail)
{
    spv_against_five();
    spv_set(FM_PARAM_OSC_RING, 1);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(20), 0);
    spv_set(FM_PARAM_OSC_SYNC, 1);
    spv_set(FM_PARAM_OSC_SYNC, 0);
    TT_CHECK_EQ(spv_run(200), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

/* turned on after the patch is set, it has the patch's settings all the same */
TT_TEST(the_spare_voice_turned_on_late_plays_the_patch)
{
    spv_against_five();
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 0), FM_OK);
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 6000);
    spv_set(FM_PARAM_FILTER_RESONANCE, 700);
    spv_set(FM_PARAM_FILTER_KEY_TRACK, 500);
    spv_set(FM_PARAM_FILTER_ENV_AMOUNT_CENTS, 3000);
    spv_set(FM_PARAM_HIGHPASS_STEP, 2);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 1), FM_OK);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(200), 0);
}

TT_TEST(the_spare_voice_needs_a_voice_left_over)
{
    TT_CHECK_EQ(fm_engine_init(&spv_a, SPV_RATE, FM_MAX_VOICES), FM_OK);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 0), FM_OK);
    TT_CHECK_EQ(fm_engine_set_spare_voice(0, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&spv_a, SPV_RATE, 4), FM_OK);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 2), FM_ERR_ARG);
}

/* turned off under a tail: silent at once, and none is left for when it is on again */
TT_TEST(turning_the_spare_voice_off_silences_its_tail)
{
    spv_against_five();
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 0), FM_OK);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
    TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 1), FM_OK);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

static void run_spare_tests(void)
{
    TT_RUN(the_spare_voice_finishes_a_release_a_new_note_would_cut);
    TT_RUN(a_saved_tail_follows_the_controls_like_any_voice);
    TT_RUN(the_spare_voice_is_free_again_when_its_tail_ends);
    TT_RUN(a_key_played_again_takes_its_tail_back);
    TT_RUN(a_second_tail_is_cut_as_without_the_spare_voice);
    TT_RUN(a_held_note_is_stolen_as_without_the_spare_voice);
    TT_RUN(a_costly_patch_gets_no_spare_voice);
    TT_RUN(a_short_release_gets_no_spare_voice);
    TT_RUN(a_saved_tail_fades_when_the_patch_turns_costly);
    TT_RUN(the_int32_render_plays_and_fades_a_saved_tail_too);
    TT_RUN(a_longer_release_does_not_stretch_the_fade);
    TT_RUN(settings_passing_through_a_costly_patch_keep_the_tail);
    TT_RUN(the_spare_voice_turned_on_late_plays_the_patch);
    TT_RUN(the_spare_voice_needs_a_voice_left_over);
    TT_RUN(turning_the_spare_voice_off_silences_its_tail);
}
