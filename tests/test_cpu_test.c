/* CPU test (firmware/cpu_test.c) behavior: what the FM-1 module drives, run on the desktop. */
#include "../firmware/cpu_test.h"
#include "../firmware/play.h"

/* F plays the device's polyphony (#269): a build-time tie, cpu_test.h can't see play.h (its patches.h) */
typedef char ct_full_voices_is_play_voices[CT_FULL_VOICES == PLAY_VOICES ? 1 : -1];

static cpu_test ct_a, ct_b, ct_c;
static int32_t ct_out[2 * CT_BLOCK];

TT_TEST(cpu_test_render_adds_engine_audio_into_host_buffer)
{
    static int32_t base[2 * CT_BLOCK], fresh[2 * CT_BLOCK];
    uint32_t i, sound = 0;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    TT_CHECK_EQ(cpu_test_init(&ct_b), 0);
    for (i = 0; i < 2 * CT_BLOCK; i++) { base[i] = 1000; fresh[i] = 0; }
    cpu_test_render(&ct_a, base, CT_BLOCK);
    cpu_test_render(&ct_b, fresh, CT_BLOCK);
    for (i = 0; i < 2 * CT_BLOCK; i++) {
        TT_CHECK_EQ(base[i], fresh[i] + 1000);
        sound |= fresh[i] != 0;
    }
    TT_CHECK(sound);
}

/* The CPU rows time what the device runs (#342): every count's engine plays at the module's output
 * gain, FM_OUT_SHIFT_DEVICE, as play_init sets it. A twin set to that gain plays the same samples; a
 * twin a doubling louder doesn't. */
TT_TEST(cpu_test_counts_run_at_the_device_output_gain)
{
    static int32_t dev[2 * CT_BLOCK], loud[2 * CT_BLOCK];
    uint32_t b, i, same = 1, differ = 0;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    TT_CHECK_EQ(cpu_test_init(&ct_b), 0);
    TT_CHECK_EQ(cpu_test_init(&ct_c), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);  /* the full patch's chord, its loudest count */
    cpu_test_request_voices(&ct_b, (int32_t)CT_FULL);
    cpu_test_request_voices(&ct_c, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);          /* the count starts here, its engine set afresh */
    cpu_test_render(&ct_b, dev, CT_BLOCK);
    cpu_test_render(&ct_c, loud, CT_BLOCK);
    TT_CHECK_EQ(fm_engine_set_output_shift(&ct_b.engine, FM_OUT_SHIFT_DEVICE), FM_OK);
    TT_CHECK_EQ(fm_engine_set_output_shift(&ct_c.engine, FM_OUT_SHIFT_DEVICE + 1), FM_OK);
    for (b = 0; b < 400; b++) {
        for (i = 0; i < 2 * CT_BLOCK; i++) ct_out[i] = dev[i] = loud[i] = 0;
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_render(&ct_b, dev, CT_BLOCK);
        cpu_test_render(&ct_c, loud, CT_BLOCK);
        for (i = 0; i < 2 * CT_BLOCK; i++) {
            same &= ct_out[i] == dev[i];
            differ |= ct_out[i] != loud[i];
        }
    }
    TT_CHECK(same);
    TT_CHECK(differ);
}

TT_TEST(cpu_test_voice_request_clamps_and_applies_at_next_block)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);
    cpu_test_request_voices(&ct_a, 12);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);            /* the main loop asks; the ISR applies */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);       /* the steps run 1..8, then U, then F */
    cpu_test_request_voices(&ct_a, (int32_t)CT_BURST);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_BURST);
    cpu_test_request_voices(&ct_a, (int32_t)CT_BURST - 1);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), FM_MAX_VOICES);
    cpu_test_request_voices(&ct_a, 0);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);
}

TT_TEST(cpu_test_keeps_worst_block_time_per_voice_count)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 0);          /* nothing measured yet */
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 4);                 /* 1 voice: 25 % */
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 10);                /* a lighter block keeps the worst */
    cpu_test_request_voices(&ct_a, 3);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);                   /* starts 3 voices: not timed */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 2);                 /* 3 voices: 50 % */
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 250);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 3), 500);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 2), 0);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_LAST + 1), 0);  /* out of range: nothing */
}

TT_TEST(cpu_test_sweep_steps_up_one_voice_per_hold_then_the_burst_then_the_full_patch)
{
    uint32_t i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_sweep(&ct_a, 2);                                   /* 2 blocks per voice count */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 2);
    for (i = 0; i < 2u * FM_MAX_VOICES - 3u; i++)              /* to the last block of 8 voices */
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), FM_MAX_VOICES);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_BURST);              /* after 8 voices: the unison burst */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);               /* then the full patch */
    for (i = 0; i < 40; i++)
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);               /* the last step: it stays */
}

static uint32_t take_all(uint32_t *counts, uint32_t *pms)
{
    uint32_t k = 0, v, pm;
    while (k < 2u * FM_MAX_VOICES && cpu_test_take_completed(&ct_a, &v, &pm)) {
        counts[k] = v;
        pms[k] = pm;
        k++;
    }
    return k;
}

static void sweep_to_burst(void)
{
    uint32_t i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_sweep(&ct_a, 2);
    for (i = 0; i < 2u * FM_MAX_VOICES + 1u; i++)                /* 1..8 held 2 blocks each, then U */
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_BURST);
}

TT_TEST(cpu_test_burst_plays_all_voices_in_unison)
{
    sweep_to_burst();
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_VOICE_MODE), FM_VOICE_MODE_UNISON);
    TT_CHECK_EQ(fm_engine_active_voices(&ct_a.engine), FM_MAX_VOICES);
}

/* U picked by hand (no sweep, no hold) keeps bursting, a new detune every block. */
TT_TEST(cpu_test_burst_changes_detune_every_block)
{
    int32_t a, b;
    uint32_t i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_BURST);
    for (i = 0; i < 10; i++)
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_BURST);
    a = fm_engine_get_param(&ct_a.engine, FM_PARAM_UNISON_DETUNE_CENTS);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    b = fm_engine_get_param(&ct_a.engine, FM_PARAM_UNISON_DETUNE_CENTS);
    TT_CHECK(a != b);
}

TT_TEST(cpu_test_burst_completes_as_its_own_count)
{
    uint32_t counts[2 * FM_MAX_VOICES], pms[2 * FM_MAX_VOICES], k, v, pm;
    sweep_to_burst();
    while (cpu_test_take_completed(&ct_a, &v, &pm))
        ;
    cpu_test_record(&ct_a, CT_BLOCK_TICKS);             /* the block that started U: setup, not timed */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 4);         /* 250 per mille */
    k = take_all(counts, pms);
    TT_CHECK_EQ(k, 1);
    TT_CHECK_EQ(counts[0], CT_BURST);
    TT_CHECK_EQ(pms[0], 250);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_BURST), 250);
}

TT_TEST(cpu_test_chord_gives_each_voice_its_own_note)
{
    uint8_t notes[FM_MAX_VOICES];
    uint32_t k, i, j;
    for (k = 1; k <= FM_MAX_VOICES; k++) {
        TT_CHECK_EQ(cpu_test_chord(k, notes), k);
        for (i = 0; i < k; i++) {
            TT_CHECK(notes[i] >= 24 && notes[i] <= 108);        /* C1..C8: a playable range */
            for (j = 0; j < i; j++)
                TT_CHECK(notes[i] != notes[j]);
        }
    }
}

TT_TEST(cpu_test_request_after_sweep_still_applies)
{
    uint32_t i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, 1);
    cpu_test_sweep(&ct_a, 1);
    for (i = 0; i < 20; i++)
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);
    cpu_test_sweep(&ct_a, 0);
    cpu_test_request_voices(&ct_a, 1);                          /* the same count as the last request */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), 1);
}

TT_TEST(cpu_test_block_that_starts_a_count_is_not_timed)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, 1);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);           /* starts 1 voice: engine init + note on */
    cpu_test_record(&ct_a, CT_BLOCK_TICKS);             /* setup cost: not the render's */
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 0);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 4);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 250);
    cpu_test_request_voices(&ct_a, 2);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);           /* a new count: its first block again */
    cpu_test_record(&ct_a, CT_BLOCK_TICKS);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 2), 0);
}

TT_TEST(cpu_test_starting_a_count_again_forgets_its_old_worst)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 2);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 500);
    cpu_test_request_voices(&ct_a, 2);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_request_voices(&ct_a, 1);                  /* back to 1 (a new sweep starts here) */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, 1), 0);
}

TT_TEST(cpu_test_each_held_count_completes_once)
{
    uint32_t counts[2 * FM_MAX_VOICES], pms[2 * FM_MAX_VOICES], i, k;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, 1);
    cpu_test_sweep(&ct_a, 2);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(take_all(counts, pms), 0);              /* not held long enough yet */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 8);             /* 12.5 %: 125 per mille */
    TT_CHECK_EQ(take_all(counts, pms), 1);
    TT_CHECK_EQ(counts[0], 1);
    TT_CHECK_EQ(pms[0], 125);
    for (i = 0; i < 40; i++) {                          /* the rest of the sweep, then a long hold at max */
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, 0);
    }
    k = take_all(counts, pms);
    TT_CHECK_EQ(k, CT_FULL - 1);                        /* 2..8, the burst and the full patch, each once */
    for (i = 0; i < k; i++)
        TT_CHECK_EQ(counts[i], i + 2);
}

TT_TEST(cpu_test_counts_picked_by_hand_never_complete)
{
    uint32_t counts[2 * FM_MAX_VOICES], pms[2 * FM_MAX_VOICES], i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    for (i = 1; i <= 3; i++) {
        cpu_test_request_voices(&ct_a, (int32_t)i);
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    }
    TT_CHECK_EQ(take_all(counts, pms), 0);
}

/* After its hold the sweep moves on to F, and row U holds what the log line said. */
TT_TEST(cpu_test_burst_ends_after_its_hold)
{
    uint32_t v, pm, i;
    sweep_to_burst();                                   /* hold 2: U started (not timed) */
    cpu_test_record(&ct_a, CT_BLOCK_TICKS);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 4);         /* U's hold complete: 250 per mille */
    while (cpu_test_take_completed(&ct_a, &v, &pm))
        ;
    for (i = 0; i < 4; i++) {
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, CT_BLOCK_TICKS / 2);     /* heavier, but F's */
    }
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_BURST), 250);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_VOICE_MODE), FM_VOICE_MODE_POLY);
}

/* F is the sweep's last step: after its hold the chord just rings, and row F holds what the log said. */
TT_TEST(cpu_test_full_patch_ends_the_sweep_after_its_hold)
{
    uint32_t v, pm, i;
    sweep_to_burst();
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);           /* U's second block */
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);           /* F started (not timed) */
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS);
    while (cpu_test_take_completed(&ct_a, &v, &pm))
        ;
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    cpu_test_record(&ct_a, CT_BLOCK_TICKS / 8);         /* F's hold complete: 125 per mille */
    TT_CHECK_EQ(cpu_test_take_completed(&ct_a, &v, &pm), 1);
    TT_CHECK_EQ(v, CT_FULL);
    TT_CHECK_EQ(pm, 125);
    for (i = 0; i < 4; i++) {
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, CT_BLOCK_TICKS / 2);     /* heavier, but after the hold */
    }
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_FULL), 125);
    TT_CHECK_EQ(cpu_test_take_completed(&ct_a, &v, &pm), 0);
}

/* Step F, after U: the full patch, every modulation the engine has turned on, on the device's voices
 * (PLAY_VOICES, 4; 6 until #269): F asks "do the device's voices fit", so a device that can't keep up shows
 * an overrun rather than having the module stopped (the desktop bench plays it on 8). */
TT_TEST(cpu_test_full_patch_step_turns_on_every_modulation)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(cpu_test_voices(&ct_a), CT_FULL);
    TT_CHECK_EQ(fm_engine_active_voices(&ct_a.engine), PLAY_VOICES);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_VOICE_MODE), FM_VOICE_MODE_POLY);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_OSC1_WAVE), FM_WAVE_PULSE);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_OSC2_WAVE), FM_WAVE_SAW);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_OSC2_LEVEL), 500);
    TT_CHECK(fm_engine_get_param(&ct_a.engine, FM_PARAM_CHORUS_MODE) != 0);
    TT_CHECK(fm_engine_get_param(&ct_a.engine, FM_PARAM_LFO_PITCH_CENTS) > 0);
    TT_CHECK(fm_engine_get_param(&ct_a.engine, FM_PARAM_LFO_PW_PCT) > 0);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_LFO_DELAY_MS), 0);   /* modulating from the start */
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_AMP_VELOCITY), 100);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_SETTING_GLIDE), 1);   /* as every JX-8P tone (#146) */
}

/* F strikes its notes at different velocities, so the amp velocity curve gives each a different peak. */
TT_TEST(cpu_test_full_patch_strikes_varied_velocities)
{
    uint32_t i, j, differ = 0, n;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    n = ct_a.engine.voice_count;
    for (i = 0; i < n; i++) {
        TT_CHECK(cpu_test_full_velocity(i) >= 1 && cpu_test_full_velocity(i) < 127);
        TT_CHECK(ct_a.engine.voices[i].amp_env.peak < (1 << 30));       /* below full: the curve applied */
        for (j = 0; j < i; j++)
            differ += ct_a.engine.voices[i].amp_env.peak != ct_a.engine.voices[j].amp_env.peak;
    }
    TT_CHECK_EQ(differ, n * (n - 1) / 2);                       /* every pair differs */
}

/* Steps 1..8 and U play the default patch: F's settings never leak into them, even after F ran. */
TT_TEST(cpu_test_default_steps_leave_the_patch_at_its_defaults)
{
    static const uint16_t MOD[] = {FM_PARAM_OSC1_WAVE, FM_PARAM_OSC2_WAVE, FM_PARAM_OSC2_LEVEL,
                                   FM_PARAM_CHORUS_MODE, FM_PARAM_LFO_PITCH_CENTS, FM_PARAM_LFO_PW_PCT,
                                   FM_PARAM_AMP_VELOCITY, FM_PARAM_FILTER_CUTOFF_CENTS,
                                   FM_PARAM_FILTER_RESONANCE, FM_PARAM_FILTER_ENV_AMOUNT_CENTS,
                                   FM_PARAM_HIGHPASS_STEP};
    uint32_t v, i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    for (v = 1; v <= CT_BURST; v++) {
        cpu_test_request_voices(&ct_a, (int32_t)v);
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        for (i = 0; i < sizeof MOD / sizeof MOD[0]; i++)
            TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, MOD[i]), fm_param_info_get(MOD[i])->def);
    }
}

/* The bench's full-patch rows: counts 1..8 play F's patch and velocities on their own chord. */
TT_TEST(cpu_test_full_patch_can_play_at_any_voice_count)
{
    uint32_t v;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_use_full_patch(&ct_a, 1);
    for (v = 1; v <= FM_MAX_VOICES; v++) {
        cpu_test_request_voices(&ct_a, (int32_t)v);
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        TT_CHECK_EQ(fm_engine_active_voices(&ct_a.engine), v);
        TT_CHECK(fm_engine_get_param(&ct_a.engine, FM_PARAM_LFO_PW_PCT) > 0);
        TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_AMP_VELOCITY), 100);
        TT_CHECK(ct_a.engine.voices[0].amp_env.peak < (1 << 30));
    }
    cpu_test_use_full_patch(&ct_a, 0);
    cpu_test_request_voices(&ct_a, 3);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_AMP_VELOCITY), 0);
}

/* A full patch the engine refuses (here an unknown param) fails loudly: the step is marked failed and
 * its blocks never count as the full patch's cost. */
TT_TEST(cpu_test_full_patch_that_fails_is_not_timed)
{
    static const cpu_test_param BAD[] = {{FM_PARAM_OSC2_LEVEL, 500}, {FM_PARAM_COUNT, 1}};
    uint32_t v, pm, i;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_set_full_patch(&ct_a, BAD, 2);
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_sweep(&ct_a, 2);
    for (i = 0; i < 4; i++) {
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, CT_BLOCK_TICKS / 4);
    }
    TT_CHECK(cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_FULL), 0);
    TT_CHECK_EQ(cpu_test_take_completed(&ct_a, &v, &pm), 1);    /* the step still ends, so the log says so */
    TT_CHECK_EQ(v, CT_FULL);
    TT_CHECK_EQ(pm, 0);
    cpu_test_set_full_patch(&ct_a, NULL, 0);                    /* back to the built-in patch */
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_AMP_VELOCITY), 100);
}

/* F's highpass is the bass boost (step 4, the JX-8P's HPF 0, #93): 23 of the 32 factory tones and the boot
 * tone play it, and it is the costliest highpass path (three multiplies a sample to the others' one), so the
 * CPU rows time it. */
TT_TEST(cpu_test_full_patch_plays_the_bass_boost)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_HIGHPASS_STEP), FM_FILTER_HIGHPASS_BOOST);
}

/* F's filter does real work, off fm_filter_run's wide-open fast path (a wire): in every voice, from the third block, the lowpass
 * is below open (fade, and with it the resonance, engaged) and the highpass is on, each on its own. */
TT_TEST(cpu_test_full_patch_filter_is_off_the_fast_path)
{
    uint32_t i, b;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    for (b = 0; b < 200; b++) {                                 /* through attack and decay to sustain */
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        /* F glides in from PG-8X's power-on values (#146): its first blocks are open, two of them since the
         * envelope adds in linear cents (#253), which reach further near the top of the curve */
        if (b < 2) continue;
        for (i = 0; i < ct_a.engine.voice_count; i++) {
            const fm_filter *f = fm_vfilter_filter(fm_voice_filter(&ct_a.engine.voices[i]));
            TT_CHECK(f->fade != 0);                             /* the lowpass */
            TT_CHECK(f->res != 0);                              /* its resonance */
            TT_CHECK(f->hp_g != 0);                             /* the highpass */
        }
    }
}

/* F's resonance stays 700, as it has been since the F rows began, so the rows read across history (#168:
 * the fade's own path is timed by the fade patch's row, cpu_test_fade_patch). */
TT_TEST(cpu_test_full_patch_plays_resonance_700)
{
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    cpu_test_render(&ct_a, ct_out, CT_BLOCK);
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK_EQ(fm_engine_get_param(&ct_a.engine, FM_PARAM_FILTER_RESONANCE), 700);
}

/* The fade patch (cpu_test_use_fade_patch; its own CPU row, "fade" in tools/gate_cpu.sh) times the lowpass's
 * costlier general path: F's patch at resonance 100 (CT_FADE_RESONANCE), whose envelope sweeps the cutoff into the top of its range (the fade,
 * 0 < fade < 1.0, where every stage weighs its previous input), not only the cheaper path below it. Since
 * #168 F's own resonance (700) reaches the resonant top, which has no fade. */
TT_TEST(cpu_test_fade_patch_sweeps_the_filter_through_its_fade)
{
    uint32_t i, b, faded = 0;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_use_fade_patch(&ct_a, 1);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    for (b = 0; b < 200; b++) {                                 /* through attack and decay to sustain */
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        for (i = 0; i < ct_a.engine.voice_count; i++) {
            const fm_filter *f = fm_vfilter_filter(fm_voice_filter(&ct_a.engine.voices[i]));
            if (f->fade > 0 && f->fade < (1 << 30))
                faded++;
        }
    }
    TT_CHECK(faded > 0);
}

/* The fade patch also times the handover between the two tops (#168, the firmware review's M1): its resonance
 * sits inside 90..112, so with the cutoff near the top every voice works out both, the costliest new path. Once
 * the resonance has glided in (from block 20), each voice's handover weight is strictly between its ends, and
 * while the envelope holds the cutoff in the top the fade to the input is strictly between its ends too. */
TT_TEST(cpu_test_fade_patch_plays_inside_the_handover)
{
    uint32_t i, b, inside = 0, both = 0, n = 0;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_use_fade_patch(&ct_a, 1);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    for (b = 0; b < 200; b++) {
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        if (b < 20) continue;
        for (i = 0; i < ct_a.engine.voice_count; i++) {
            const fm_filter *f = fm_vfilter_filter(fm_voice_filter(&ct_a.engine.voices[i]));
            inside += f->ur > 0 && f->ur < FM_FILTER_UR_ONE;
            both += f->ur > 0 && f->ur < FM_FILTER_UR_ONE && f->fade > 0 && f->fade < (1 << 30);
            n++;
        }
    }
    TT_CHECK_EQ(inside, n);
    TT_CHECK(both > 0);     /* and in some, the fade to the input too: both tops' work in one apply() */
}

/* The release patch (cpu_test_use_release_patch; its own CPU row, "rel" in tools/gate_cpu.sh): F's four notes held
 * and a fifth in its release, all five sounding to the end of the gate's hold (86 blocks), and only blocks with the
 * fifth releasing are timed: not the ones before its key goes up, with five voices held. */
TT_TEST(cpu_test_release_patch_holds_four_voices_and_releases_a_fifth)
{
    uint32_t i, b, held, releasing;
    int right = 1;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_use_release_patch(&ct_a, 1);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    for (b = 0; b < 86; b++) {
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, b < CT_RELEASE_BLOCK ? CT_BLOCK_TICKS : CT_BLOCK_TICKS / 2u);
        for (i = held = releasing = 0; i < FM_MAX_VOICES; i++) {
            uint8_t stage = ct_a.engine.voices[i].amp_env.stage;
            releasing += stage == FM_ENV_RELEASE;
            held += stage != FM_ENV_RELEASE && stage != FM_ENV_IDLE;
        }
        right &= b < CT_RELEASE_BLOCK ? held == CT_FULL_VOICES + 1u && releasing == 0
                                      : held == CT_FULL_VOICES && releasing == 1;
    }
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK(right);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_FULL), 500);
}

/* The short release (cpu_test_use_short_release_patch; its own CPU row, "off" in tools/gate_cpu.sh): F's four notes
 * down for CT_OFF_BLOCKS blocks, then all let go in one block, over and over, each with a release of 1 ms at the key
 * follow of a factory tone. Only the blocks from the keys' release on are timed, and the voices end in them. */
TT_TEST(cpu_test_short_release_patch_lets_four_voices_go_together)
{
    uint32_t i, b, sounding, ended = 0;
    int right = 1;
    TT_CHECK_EQ(cpu_test_init(&ct_a), 0);
    cpu_test_use_short_release_patch(&ct_a, 1);
    cpu_test_request_voices(&ct_a, (int32_t)CT_FULL);
    for (b = 0; b < 86; b++) {
        int down = b % (2u * CT_OFF_BLOCKS) < CT_OFF_BLOCKS;
        cpu_test_render(&ct_a, ct_out, CT_BLOCK);
        cpu_test_record(&ct_a, down ? CT_BLOCK_TICKS : CT_BLOCK_TICKS / 2u);
        for (i = sounding = 0; i < FM_MAX_VOICES; i++) {
            uint8_t stage = ct_a.engine.voices[i].amp_env.stage;
            sounding += stage != FM_ENV_IDLE;
            right &= stage != (down ? FM_ENV_RELEASE : FM_ENV_SUSTAIN);
        }
        if (down) right &= sounding == CT_FULL_VOICES;
        else ended += sounding == 0;
    }
    TT_CHECK(!cpu_test_failed(&ct_a, CT_FULL));
    TT_CHECK(right);
    TT_CHECK(ended >= 20);
    TT_CHECK_EQ(cpu_test_worst_permille(&ct_a, CT_FULL), 500);
}

static void run_cpu_test_tests(void)
{
    TT_RUN(cpu_test_short_release_patch_lets_four_voices_go_together);
    TT_RUN(cpu_test_release_patch_holds_four_voices_and_releases_a_fifth);
    TT_RUN(cpu_test_fade_patch_plays_inside_the_handover);
    TT_RUN(cpu_test_full_patch_plays_resonance_700);
    TT_RUN(cpu_test_fade_patch_sweeps_the_filter_through_its_fade);
    TT_RUN(cpu_test_full_patch_filter_is_off_the_fast_path);
    TT_RUN(cpu_test_full_patch_plays_the_bass_boost);
    TT_RUN(cpu_test_full_patch_that_fails_is_not_timed);
    TT_RUN(cpu_test_full_patch_can_play_at_any_voice_count);
    TT_RUN(cpu_test_full_patch_strikes_varied_velocities);
    TT_RUN(cpu_test_default_steps_leave_the_patch_at_its_defaults);
    TT_RUN(cpu_test_full_patch_step_turns_on_every_modulation);
    TT_RUN(cpu_test_render_adds_engine_audio_into_host_buffer);
    TT_RUN(cpu_test_counts_run_at_the_device_output_gain);
    TT_RUN(cpu_test_voice_request_clamps_and_applies_at_next_block);
    TT_RUN(cpu_test_keeps_worst_block_time_per_voice_count);
    TT_RUN(cpu_test_sweep_steps_up_one_voice_per_hold_then_the_burst_then_the_full_patch);
    TT_RUN(cpu_test_chord_gives_each_voice_its_own_note);
    TT_RUN(cpu_test_request_after_sweep_still_applies);
    TT_RUN(cpu_test_block_that_starts_a_count_is_not_timed);
    TT_RUN(cpu_test_starting_a_count_again_forgets_its_old_worst);
    TT_RUN(cpu_test_each_held_count_completes_once);
    TT_RUN(cpu_test_counts_picked_by_hand_never_complete);
    TT_RUN(cpu_test_burst_plays_all_voices_in_unison);
    TT_RUN(cpu_test_burst_changes_detune_every_block);
    TT_RUN(cpu_test_burst_completes_as_its_own_count);
    TT_RUN(cpu_test_burst_ends_after_its_hold);
    TT_RUN(cpu_test_full_patch_ends_the_sweep_after_its_hold);
}
