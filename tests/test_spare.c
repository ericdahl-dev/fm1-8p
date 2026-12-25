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

/* Whether a new note's cut release is saved now, for the patch as set. */
static int spv_saves(void)
{
    spv_chord();
    fm_engine_note_on(&spv_a, 72, 100);
    return fm_voice_active(&spv_a.voices[4]);
}

/* inside the filter's handover (resonance 91..111) every voice works out both tops of the cutoff range */
TT_TEST(a_resonance_inside_the_filters_handover_gets_no_spare_voice)
{
    static const struct { int32_t res; int spare; } c[] = {{0, 1}, {90, 1}, {91, 0}, {100, 0}, {111, 0}, {112, 1}, {700, 1}};
    uint8_t k;
    for (k = 0; k < sizeof c / sizeof c[0]; k++) {
        spv_against_none();
        spv_set(FM_PARAM_FILTER_RESONANCE, c[k].res);
        TT_CHECK_EQ(spv_saves(), c[k].spare);
    }
}

/* a pulse on either oscillator, with the ring and a moving mix, leaves time for a tail only from resonance 150 up */
TT_TEST(the_dearest_waves_get_a_spare_voice_only_with_resonance)
{
    static const struct { uint8_t w1, w2, ring; int16_t mix_env, res; uint8_t spare; } c[] = {
        {FM_WAVE_PULSE, FM_WAVE_PULSE, 1, 1000, 0, 0},   {FM_WAVE_PULSE, FM_WAVE_PULSE, 1, -500, 0, 0},
        {FM_WAVE_PULSE, FM_WAVE_PULSE, 1, 1000, 149, 0}, {FM_WAVE_PULSE, FM_WAVE_PULSE, 1, 1000, 150, 1},
        {FM_WAVE_PULSE, FM_WAVE_SQUARE, 1, 1000, 149, 0}, {FM_WAVE_PULSE, FM_WAVE_SQUARE, 1, 1000, 150, 1},
        {FM_WAVE_SAW, FM_WAVE_PULSE, 1, 1000, 149, 0}, {FM_WAVE_SAW, FM_WAVE_PULSE, 1, 1000, 150, 1},
        {FM_WAVE_PULSE, FM_WAVE_PULSE, 1, 0, 0, 1},      {FM_WAVE_PULSE, FM_WAVE_PULSE, 0, 1000, 0, 1},
        {FM_WAVE_SQUARE, FM_WAVE_SQUARE, 1, 1000, 0, 1}};
    uint8_t k;
    for (k = 0; k < sizeof c / sizeof c[0]; k++) {
        spv_against_none();
        spv_set(FM_PARAM_OSC1_WAVE, c[k].w1);
        spv_set(FM_PARAM_OSC2_WAVE, c[k].w2);
        spv_set(FM_PARAM_OSC_RING, c[k].ring);
        spv_set(FM_PARAM_OSC_MIX_ENV, c[k].mix_env);
        spv_set(FM_PARAM_FILTER_RESONANCE, c[k].res);
        TT_CHECK_EQ(spv_saves(), c[k].spare);
    }
}

/* A resonance on its way: `from`, settled, to `to`, with a tail saved before the turn. Whether the tail is still there
 * after the next sample is `want`. */
static void spv_tail_through(int32_t glide, int32_t from, int32_t to, int want)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 1);
    spv_set(FM_PARAM_SETTING_GLIDE, glide);
    spv_set(FM_PARAM_FILTER_RESONANCE, from);
    TT_CHECK_EQ(spv_run(400), 0);
    TT_CHECK(spv_saves());
    fm_engine_render(&spv_a, spv_out_a, SPV_MS);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_FILTER_RESONANCE, to), FM_OK);
    fm_engine_render(&spv_a, spv_out_a, 1);
    TT_CHECK_EQ(fm_voice_active(&spv_a.voices[4]), want);
}

/* a glide over the handover or into it ends the tail before it gets there: it could be there within the next block */
TT_TEST(a_resonance_gliding_over_the_handover_ends_a_saved_tail)
{
    spv_tail_through(1, 0, 700, 0);
    spv_tail_through(1, 700, 0, 0);
    spv_tail_through(1, 0, 100, 0);
    spv_tail_through(1, 0, 90, 1);
    spv_tail_through(1, 700, 112, 1);
    spv_tail_through(0, 0, 700, 1); /* set at once, never inside */
}

/* a pulse with the ring and a still mix: a glide of either level moves it as the envelope would, one of the cutoff doesn't */
TT_TEST(a_level_gliding_under_the_dearest_waves_ends_a_saved_tail)
{
    static const struct { uint16_t id; int spare; } c[] = {
        {FM_PARAM_OSC1_LEVEL, 0}, {FM_PARAM_OSC2_LEVEL, 0}, {FM_PARAM_FILTER_CUTOFF_CENTS, 1}};
    uint8_t k;
    for (k = 0; k < sizeof c / sizeof c[0]; k++) {
        spv_against_none();
        spv_set(FM_PARAM_SETTING_GLIDE, 1);
        spv_set(FM_PARAM_OSC1_WAVE, FM_WAVE_PULSE);
        spv_set(FM_PARAM_OSC2_WAVE, FM_WAVE_PULSE);
        spv_set(FM_PARAM_OSC_RING, 1);
        TT_CHECK_EQ(spv_run(400), 0);
        TT_CHECK(spv_saves());
        TT_CHECK_EQ(fm_engine_set_param(&spv_a, c[k].id, 300), FM_OK);
        fm_engine_render(&spv_a, spv_out_a, 1);
        TT_CHECK_EQ(fm_voice_active(&spv_a.voices[4]), c[k].spare);
    }
}

/* turned from inside the handover, a sounding filter still takes 12 ms to leave it (and the glide its own time first) */
TT_TEST(no_tail_is_saved_until_the_filters_have_left_the_handover)
{
    int32_t glide;
    for (glide = 0; glide < 2; glide++) {
        spv_init(&spv_a, 4, 1);
        spv_init(&spv_b, 4, 1);
        spv_set(FM_PARAM_SETTING_GLIDE, glide);
        spv_set(FM_PARAM_FILTER_RESONANCE, 100);
        TT_CHECK_EQ(spv_run(400), 0);
        spv_chord();
        spv_set(FM_PARAM_FILTER_RESONANCE, 700);
        TT_CHECK_EQ(spv_run(5), 0);
        spv_on(72);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
        TT_CHECK_EQ(spv_run(400), 0);
        spv_off(61);
        spv_on(74);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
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

/* every setting that bars the spare voice, and a value that does */
static const struct { uint16_t id; int32_t v; } SPV_BARS[] = {
    {FM_PARAM_OSC_SYNC, 1}, {FM_PARAM_OSC_XMOD, 1}, {FM_PARAM_OSC1_WAVE, FM_WAVE_SPIKE},
    {FM_PARAM_OSC2_WAVE, FM_WAVE_SPIKE}, {FM_PARAM_AMP_RELEASE_MS, 49}, {FM_PARAM_AMP_GATE, 1},
    {FM_PARAM_FILTER_RESONANCE, 100}};
#define SPV_BAR_COUNT (sizeof SPV_BARS / sizeof SPV_BARS[0])

/* a patch turned into one that gets no spare voice under a saved tail: not one block plays five voices of it */
TT_TEST(a_saved_tail_is_gone_before_a_barred_patch_plays)
{
    uint32_t i;
    for (i = 0; i < SPV_BAR_COUNT; i++) {
        spv_init(&spv_a, 4, 1);
        spv_init(&spv_b, 4, 1);
        spv_chord();
        spv_on(72);
        TT_CHECK_EQ(spv_run(1), 0);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
        TT_CHECK_EQ(fm_engine_set_param(&spv_a, SPV_BARS[i].id, SPV_BARS[i].v), FM_OK);
        fm_engine_render(&spv_a, spv_out_a, 1);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
    }
}

/* A patch load as the FM-1 does it, the glide on and every setting at once, under a saved tail and three held keys. No
 * AMP_LEVEL: its glide moves the mix gain within a block, where spv_run's five voices take four's only at the start. */
static void spv_load(int32_t sync, int32_t wave, int32_t resonance)
{
    spv_set(FM_PARAM_SETTING_GLIDE, 1);
    spv_set(FM_PARAM_OSC1_WAVE, wave);
    spv_set(FM_PARAM_OSC_SYNC, sync);
    spv_set(FM_PARAM_FILTER_RESONANCE, resonance);
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
    fm_engine_patch_loaded(&spv_a), fm_engine_patch_loaded(&spv_b);
}

/* a load of a patch that keeps the spare voice: the tail plays into it as a fifth voice's would, a synced or a spike
 * patch passed on the way or not */
TT_TEST(a_saved_tail_plays_on_through_a_patch_load)
{
    int pass;
    for (pass = 0; pass < 2; pass++) {
        spv_against_five();
        spv_chord();
        spv_on(72);
        TT_CHECK_EQ(spv_run(10), 0);
        if (pass) spv_load(1, FM_WAVE_SPIKE, 100);
        spv_load(0, FM_WAVE_SQUARE, 80);
        TT_CHECK_EQ(spv_run(200), 0);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    }
}

/* a load of a synced patch: the tail is gone before its first sample, and the notes struck on it, one of them on the
 * voice of a release it cuts, play on four voices */
TT_TEST(a_synced_patch_loaded_under_a_tail_plays_four_voices)
{
    uint8_t n;
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 1);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(10), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    spv_load(1, FM_WAVE_SQUARE, 700);
    spv_off(61);
    for (n = 74; n < 77; n++) {
        spv_on(n);
        fm_engine_render(&spv_a, spv_out_a, 1);
        fm_engine_render(&spv_b, spv_out_b, 1);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
        TT_CHECK_EQ(spv_run(30), 0);
        TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
        spv_off(n);
    }
}

/* a synced voice's release is cut as without the spare voice, sample for sample, note after note */
TT_TEST(a_synced_voice_is_stolen_as_without_a_spare_voice)
{
    uint8_t n;
    spv_against_none();
    spv_set(FM_PARAM_OSC_SYNC, 1);
    spv_set(FM_PARAM_OSC2_COARSE_SEMIS, 7);
    spv_chord();
    for (n = 72; n < 80; n++) {
        spv_on(n);
        TT_CHECK_EQ(spv_run(20), 0);
        spv_off(n);
        TT_CHECK_EQ(spv_run(3), 0);
    }
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* The largest step, sample to sample, that cutting the tail adds to the output, in 5 ms: against five voices, whose fifth
 * plays the tail on. The release falls to 49 ms, which bars the spare voice and leaves the tail's sound as it is. `ms`
 * are played between the note that saves the tail and the cut. `off`: the host turns the spare voice off instead.
 * `tail`: the tail's largest sample meanwhile. */
static void spv_cut_step(uint32_t ms, int off, int32_t *step, int32_t *tail)
{
    int32_t d, was = 0;
    uint32_t i;
    spv_against_five();
    spv_set(FM_PARAM_FILTER_CUTOFF_CENTS, 6000); /* a dull tail: its own steps are small */
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(ms), 0);
    if (off) TT_CHECK_EQ(fm_engine_set_spare_voice(&spv_a, 0), FM_OK);
    else spv_set(FM_PARAM_AMP_RELEASE_MS, 49);
    *step = *tail = 0;
    for (i = 0; i < SPV_RATE / 200; i++) {
        spv_b.mix_gain = spv_a.mix_gain;
        fm_engine_render(&spv_a, spv_out_a, 1);
        fm_engine_render(&spv_b, spv_out_b, 1);
        d = spv_out_a[0] - spv_out_b[0];
        if (d - was > *step) *step = d - was;
        if (was - d > *step) *step = was - d;
        if (d > *tail) *tail = d;
        if (-d > *tail) *tail = -d;
        was = d;
    }
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* the cut is a short ramp from the tail's last sample, not a step to 0 */
TT_TEST(a_cut_tail_ends_without_a_step)
{
    uint32_t ms;
    for (ms = 1; ms < 12; ms++) {
        int32_t step, tail;
        spv_cut_step(ms, 0, &step, &tail);
        TT_CHECK(tail > 500);
        TT_CHECK(step < tail / 8);
    }
}

/* the same with the cut in the block that saves the tail: the voice it was brings its last sample along */
TT_TEST(a_tail_cut_as_it_is_saved_ends_without_a_step)
{
    int32_t step, tail;
    spv_cut_step(0, 0, &step, &tail);
    TT_CHECK(tail > 500);
    TT_CHECK(step < tail / 8);
}

/* turned off by the host under a tail: the same ramp */
TT_TEST(the_spare_voice_turned_off_ends_its_tail_without_a_step)
{
    uint32_t ms;
    for (ms = 1; ms < 12; ms++) {
        int32_t step, tail;
        spv_cut_step(ms, 1, &step, &tail);
        TT_CHECK(tail > 500);
        TT_CHECK(step < tail / 8);
    }
}

/* no tail is saved while the last one's ramp runs, so the mix never holds more than one voice's worth past the four */
TT_TEST(no_tail_is_saved_under_a_ramp)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 1);
    spv_chord();
    spv_on(72);
    TT_CHECK_EQ(spv_run(1), 0);
    spv_set(FM_PARAM_AMP_RELEASE_MS, 49);
    fm_engine_render(&spv_a, spv_out_a, 1);
    fm_engine_render(&spv_b, spv_out_b, 1);
    spv_set(FM_PARAM_AMP_RELEASE_MS, 2000);
    spv_off(61);
    spv_on(74);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
    TT_CHECK_EQ(spv_run(20), 0); /* the ramp is over */
    spv_off(62);
    spv_on(75);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
}

/* Amp key follow shortens a release up the keyboard: at 1000 per mille a 1000 ms one is under 50 ms from note 88 on. The
 * bar is on what a key really gets: a note that short saves no tail, but takes the voice as without the spare one. */
static void spv_follow(uint8_t spare_b)
{
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, spare_b ? 5 : 4, 0);
    spv_five = spare_b;
    spv_set(FM_PARAM_AMP_RELEASE_MS, 1000);
    spv_set(FM_PARAM_AMP_KEY_FOLLOW, 1000);
    spv_chord();
}

TT_TEST(a_key_whose_release_is_short_saves_no_tail)
{
    spv_follow(1);
    spv_on(87);
    TT_CHECK_EQ(spv_run(30), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    spv_follow(0);
    spv_on(88);
    TT_CHECK_EQ(spv_run(30), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* and it ends one already saved: voices that end together leave no time for a tail beside them */
TT_TEST(a_key_whose_release_is_short_ends_a_saved_tail)
{
    spv_follow(1);
    spv_on(72);
    TT_CHECK_EQ(spv_run(5), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    spv_off(61);
    fm_engine_note_on(&spv_a, 100, 100); /* takes 61's voice */
    fm_engine_render(&spv_a, spv_out_a, 1);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* a sounding note keeps the time it started with: a setting changed since is not what its release takes */
TT_TEST(a_short_key_counts_as_short_after_the_key_follow_changes)
{
    spv_follow(1);
    spv_set(FM_PARAM_AMP_KEY_FOLLOW, 0);
    spv_on(72);
    TT_CHECK_EQ(spv_run(5), 0);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 5);
    spv_set(FM_PARAM_AMP_KEY_FOLLOW, 1000);
    spv_off(61);
    fm_engine_note_on(&spv_a, 100, 100);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_AMP_KEY_FOLLOW, 0), FM_OK);
    fm_engine_render(&spv_a, spv_out_a, 1);
    TT_CHECK_EQ(fm_engine_active_voices(&spv_a), 4);
}

/* all sound off silences the ramp too */
TT_TEST(all_sound_off_ends_a_cut_tails_ramp)
{
    uint32_t i, loud = 0;
    spv_init(&spv_a, 4, 1);
    spv_init(&spv_b, 4, 1);
    spv_chord();
    spv_on(72);
    (void)spv_run(1);
    TT_CHECK_EQ(fm_engine_set_param(&spv_a, FM_PARAM_AMP_GATE, 1), FM_OK);
    fm_engine_render(&spv_a, spv_out_a, 1);
    fm_engine_controller(&spv_a, 120, 0);
    fm_engine_render(&spv_a, spv_out_a, SPV_MS);
    for (i = 4; i < SPV_MS * 2; i++) loud += spv_out_a[i] != 0;
    TT_CHECK_EQ(loud, 0);
}

/* the int32 render plays and cuts the tail as the int16 one does */
TT_TEST(the_int32_render_plays_and_cuts_a_saved_tail_too)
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
    fm_engine_render_add(&spv_a, a, 64);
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
    TT_RUN(a_resonance_inside_the_filters_handover_gets_no_spare_voice);
    TT_RUN(the_dearest_waves_get_a_spare_voice_only_with_resonance);
    TT_RUN(a_resonance_gliding_over_the_handover_ends_a_saved_tail);
    TT_RUN(a_level_gliding_under_the_dearest_waves_ends_a_saved_tail);
    TT_RUN(no_tail_is_saved_until_the_filters_have_left_the_handover);
    TT_RUN(a_short_release_gets_no_spare_voice);
    TT_RUN(a_saved_tail_is_gone_before_a_barred_patch_plays);
    TT_RUN(a_saved_tail_plays_on_through_a_patch_load);
    TT_RUN(a_synced_patch_loaded_under_a_tail_plays_four_voices);
    TT_RUN(a_synced_voice_is_stolen_as_without_a_spare_voice);
    TT_RUN(a_cut_tail_ends_without_a_step);
    TT_RUN(a_tail_cut_as_it_is_saved_ends_without_a_step);
    TT_RUN(the_spare_voice_turned_off_ends_its_tail_without_a_step);
    TT_RUN(no_tail_is_saved_under_a_ramp);
    TT_RUN(all_sound_off_ends_a_cut_tails_ramp);
    TT_RUN(a_key_whose_release_is_short_saves_no_tail);
    TT_RUN(a_key_whose_release_is_short_ends_a_saved_tail);
    TT_RUN(a_short_key_counts_as_short_after_the_key_follow_changes);
    TT_RUN(the_int32_render_plays_and_cuts_a_saved_tail_too);
    TT_RUN(settings_passing_through_a_costly_patch_keep_the_tail);
    TT_RUN(the_spare_voice_turned_on_late_plays_the_patch);
    TT_RUN(the_spare_voice_needs_a_voice_left_over);
    TT_RUN(turning_the_spare_voice_off_silences_its_tail);
}
