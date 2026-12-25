/* Unison mode tests: every voice on one note, detune, mono note priority
 * (public API only). Shares init_poly, note_amp and the buffers with
 * test_poly.c. */

/* Engine with `voices` voices in unison mode, detune `cents`, and the
 * organ-like envelope of init_poly. */
static void init_unison(uint8_t voices, int32_t cents)
{
    init_poly(voices);
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    fm_engine_set_param(&poly, FM_PARAM_UNISON_DETUNE_CENTS, cents);
}

/* Peak of an 8-voice unison note (no detune: in phase, so the voices' peaks add) at velocity
 * 127 with both oscillators at full, at `res` resonance, over every chorus mode and cutoffs from
 * about 1 kHz to fully open. */
/* Both levels full and, with `mix_env`, MIX ENV at full depth on a filter
 * envelope held at full, asking osc 2 for 2x its full level. */
static void worst_unison_setup(int mode, int32_t res, int32_t cents, int mix_env)
{
    init_unison(8, 0);
    fm_engine_set_param(&poly, FM_PARAM_CHORUS_MODE, mode);
    fm_engine_set_param(&poly, FM_PARAM_OSC2_LEVEL, 1000);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_RESONANCE, res);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_CUTOFF_CENTS, cents);
    if (mix_env) {
        fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_ATTACK_MS, 0);
        fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_SUSTAIN, 1000);
        fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, 1000);
    }
}

static int worst_unison_peak(int32_t res, int *wrapped)
{
    static int16_t out[2 * 4410];
    int peak = 0, mode, i;
    int32_t cents;
    for (mode = 0; mode < FM_CHORUS_MODE_COUNT; mode++)
    for (cents = 8400; cents <= FM_FILTER_OPEN_CENTS; cents += 100) {
        worst_unison_setup(mode, res, cents, 1);
        fm_engine_note_on(&poly, 60, 127);
        fm_engine_render(&poly, out, 4410);
        for (i = 0; i < 2 * 4410; i++) {
            if (abs(out[i]) > peak) peak = abs(out[i]);
            /* a wrap shows as a jump from near one rail to near the other:
             * past 2 x 0.966 of full scale, where the soft clip holds */
            if (i >= 2 && abs(out[i] - out[i - 2]) > 64000) *wrapped = 1;
        }
    }
    return peak;
}

/*
 * Headroom (#24): the worst case for the sum short of self-oscillation
 * (resonance up to 700), 8 voices in phase at velocity 127 with both
 * oscillators full (and MIX ENV asking for more), in every chorus mode (the chorus adds up to +5.9 dB to
 * an in-phase chord), peaks below full scale: the int16 saturation never
 * has to act. Self-oscillation (PG-8X never self-oscillates; the filter
 * work takes it out) can still reach the rails.
 */
TT_TEST(the_worst_case_chord_stays_below_full_scale)
{
    int wrapped = 0, peak = 0, p;
    int32_t res;
    for (res = 0; res <= 700; res += 350) {
        p = worst_unison_peak(res, &wrapped);
        if (p > peak) peak = p;
    }
    printf("    worst-case peak: %d (%.1f dBFS)\n", peak, 20 * log10(peak / 32768.0));
    TT_CHECK(peak < 32767);
    TT_CHECK(!wrapped);
}

/*
 * MIX ENV can't lift osc 2 past full: with both levels full, full depth on
 * a held envelope renders the same samples as no MIX ENV, so a voice's
 * oscillators stay within the pair's +-2.0 and the worst case above holds
 * with MIX ENV too (the level clamp governs, not the trim).
 */
TT_TEST(mix_env_past_full_adds_nothing_to_the_worst_case)
{
    static int16_t a[2 * 4410], b[2 * 4410];
    worst_unison_setup(0, 0, FM_FILTER_OPEN_CENTS, 0);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_ATTACK_MS, 0);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_SUSTAIN, 1000);
    fm_engine_note_on(&poly, 60, 127);
    fm_engine_render(&poly, a, 4410);
    worst_unison_setup(0, 0, FM_FILTER_OPEN_CENTS, 1);
    fm_engine_note_on(&poly, 60, 127);
    fm_engine_render(&poly, b, 4410);
    TT_CHECK(memcmp(a, b, sizeof a) == 0);
}

/*
 * One note in unison sounds on every voice, and on no more than the
 * engine has: with no detune the voices start in phase, so the note is
 * exactly voice_count times as loud as the same note in poly mode.
 */
TT_TEST(unison_note_uses_every_voice_and_no_more)
{
    static const uint8_t counts[] = { 1, 2, 4, 6, 8 };
    size_t c;
    for (c = 0; c < sizeof counts; c++) {
        double ref = solo_amp(counts[c], 60);
        init_unison(counts[c], 0);
        fm_engine_note_on(&poly, 60, 100);
        TT_CHECK_EQ(fm_engine_active_voices(&poly), counts[c]);
        fm_engine_render(&poly, pbuf, 2205 + DFT_N);
        TT_CHECK_NEAR(note_amp(pbuf, 2205, 60) / ref, counts[c], 0.05);
    }
}

/*
 * Detune spreads the voices evenly over the set number of cents, lowest
 * to highest, centered on the note: voice i of N sits at
 * cents * (i / (N - 1) - 1/2). Note 93 (1760 Hz) keeps even 8 voices over
 * 100 cents (14 cents, 15 Hz apart) outside each other's DFT main lobe.
 * The detune is changed while the note is held, so it applies at once.
 */
TT_TEST(detune_spreads_voice_pitches_by_the_set_amount)
{
    static const uint8_t counts[] = { 2, 4, 8 };
    static const int32_t spreads[] = { 100, 60, 100 };
    size_t c;
    for (c = 0; c < sizeof counts; c++) {
        uint8_t n = counts[c], i;
        double ref = solo_amp(n, 93);
        init_unison(n, 0);
        fm_engine_note_on(&poly, 93, 100);
        fm_engine_render(&poly, pbuf, 2205);
        fm_engine_set_param(&poly, FM_PARAM_UNISON_DETUNE_CENTS, spreads[c]);
        fm_engine_render(&poly, pbuf, 2205 + DFT_N);
        for (i = 0; i < n; i++) {
            double cents = spreads[c] * ((double)i / (n - 1) - 0.5);
            double hz = note_hz(93) * pow(2.0, cents / 1200.0);
            double a = tone_amp(pbuf + 2 * 2205, DFT_N, 0, hz, PRATE) / ref;
            if (a < 0.85 || a > 1.15)
                printf("    %u voices, voice %u at %+.1f cents: %.3f of solo\n",
                       n, i, cents, a);
            TT_CHECK_NEAR(a, 1.0, 0.15);
        }
        /* nothing left at the undetuned pitch between the voices */
        if (n % 2 == 0)
            TT_CHECK(note_amp(pbuf, 2205, 93) / ref < 0.3);
    }
}

/*
 * Mono note rule in unison: last note wins. A new note moves every voice
 * to its pitch and retriggers the envelope from its current level (no
 * new voice, no drop). Releasing it goes back to the newest note still
 * held, legato: the pitch changes, the envelope carries on. Releasing the
 * last held note releases the voices.
 */
TT_TEST(new_note_retriggers_and_release_returns_legato_to_held_note)
{
    int sustain, dip, rise, after;
    init_unison(4, 0);
    fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 100);
    fm_engine_set_param(&poly, FM_PARAM_AMP_DECAY_MS, 100);
    fm_engine_set_param(&poly, FM_PARAM_AMP_SUSTAIN, 300);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, PRATE / 2);
    sustain = peak_abs(pbuf, PRATE / 2 - 441, PRATE / 2);
    TT_CHECK(sustain > 1500); /* -12 dB mix gain */

    fm_engine_note_on(&poly, 64, 100); /* 60 still held */
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);
    fm_engine_render(&poly, pbuf, PRATE / 2);
    dip = peak_abs(pbuf, 0, 353);    /* first 8 ms: no fade out */
    rise = peak_abs(pbuf, 2646, 3087); /* 60..70 ms: back near full */
    printf("    sustain %d, first 8 ms %d, at 60 ms %d\n", sustain, dip, rise);
    TT_CHECK(dip >= sustain * 95 / 100);
    TT_CHECK(rise > sustain * 2);
    TT_CHECK_NEAR(cents_from(64), 0, 2);

    fm_engine_note_off(&poly, 64); /* back to 60, which is still held */
    fm_engine_render(&poly, pbuf, PRATE / 5);
    after = peak_abs(pbuf, 0, PRATE / 5);
    TT_CHECK(after <= sustain * 105 / 100); /* no retrigger */
    TT_CHECK(after >= sustain * 95 / 100);  /* and no release */
    TT_CHECK_NEAR(cents_from(60), 0, 2);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);

    fm_engine_note_off(&poly, 60); /* the last held note */
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
}

/*
 * Unison note changes are click-free: a start, a retrigger to a new note,
 * a legato return and the final release, on 4 detuned voices. Notes 0..4
 * as in no_click_when_a_voice_starts_is_stolen_or_ends: no saw wraps in
 * the 4000 frames, so any jump over CLICK_LSB is the engine's. The four
 * voices start in phase, so together they reach the knee (KNEE_LSB), four
 * times one poly voice: the attack is 15 ms rather than 5 to keep the
 * ramp itself (KNEE_LSB / 661 per sample) as gentle as in the poly test.
 */
TT_TEST(unison_note_changes_do_not_click)
{
    init_unison(4, 10);
    fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 15);
    fm_engine_set_param(&poly, FM_PARAM_AMP_DECAY_MS, 50);
    fm_engine_set_param(&poly, FM_PARAM_AMP_SUSTAIN, 500);
    /* tau 2 ms: idle (-80 dB) in 18.4 ms, inside the last 1000 samples */
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 2);
    fm_engine_note_on(&poly, 0, 127);
    fm_engine_render(&poly, pbuf, 1000);
    fm_engine_note_on(&poly, 4, 127); /* retrigger, new pitch */
    fm_engine_render(&poly, pbuf + 2 * 1000, 1000);
    TT_CHECK(peak_abs(pbuf, 1000, 2000) > 4000);
    fm_engine_note_off(&poly, 4); /* legato back to 0 */
    fm_engine_render(&poly, pbuf + 2 * 2000, 1000);
    fm_engine_note_off(&poly, 0); /* release */
    fm_engine_render(&poly, pbuf + 2 * 3000, 1000);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    printf("    largest jump: %d LSB\n", max_jump(pbuf, 0, 4000));
    TT_CHECK(max_jump(pbuf, 0, 4000) <= CLICK_LSB);
}

/*
 * A unison note at full velocity peaks no higher than a full chord: every
 * voice at 1 / voice_count, -6 dB. With no detune all saws line up (the
 * worst case, reaching the -6 dBFS ceiling); with detune they drift in
 * and out of phase but can only reach the same ceiling. A retrigger to
 * another note on the way must not push past it either.
 */
/* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A). Samples past the knee in
 * the unison chords: 48776 (main before the rolloff: 0), pinned within 3 %. */
#define KNEE_PIN_UNISON_LO 47312u
#define KNEE_PIN_UNISON_HI 50240u
TT_TEST(unison_at_full_velocity_never_clips)
{
    static const int32_t spreads[] = { 0, 7, 100 };
    uint8_t voices;
    size_t d, knee = 0;
    for (voices = 1; voices <= FM_MAX_VOICES; voices++) {
        for (d = 0; d < sizeof spreads / sizeof spreads[0]; d++) {
            size_t i;
            int clipped = 0;
            init_unison(voices, spreads[d]);
            fm_engine_set_param(&poly, FM_PARAM_AMP_ATTACK_MS, 0);
            fm_engine_note_on(&poly, 36, 127);
            fm_engine_render(&poly, pbuf, PRATE / 2);
            fm_engine_note_on(&poly, 48, 127);
            fm_engine_render(&poly, pbuf + PRATE, PRATE / 2);
            for (i = 0; i < 2 * PRATE; i++)
                if (pbuf[i] >= 32767 || pbuf[i] <= -32767) clipped = 1;
            TT_CHECK(!clipped);
            TT_CHECK(peak_abs(pbuf, 0, PRATE) < SOFT_CLIP_HOLD);
            knee += past_knee(pbuf, 0, PRATE);
            if (spreads[d] == 0)
                TT_CHECK(peak_abs(pbuf, 0, PRATE) > 8192 * 9 / 10); /* -12 dB mix gain */
        }
    }
    /* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A) */
    printf("    unison chords: %u samples past the knee\n", (unsigned)knee);
    TT_CHECK(knee >= KNEE_PIN_UNISON_LO && knee <= KNEE_PIN_UNISON_HI);
}

/*
 * Switching modes releases every note, and poly mode then allocates as
 * usual: one in-tune voice per note (a bend retunes without bringing
 * back the unison detune). Back in unison, keys from before the switch
 * are forgotten, so releasing a new note cannot fall back to one of them
 * and leave it stuck.
 */
TT_TEST(switching_back_to_poly_restores_normal_allocation)
{
    static const int chord[8] = { 1, 1, 1, 1, 0, 0, 0, 0 };
    double ref = solo_amp(4, 60);
    int n;
    init_unison(4, 100);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_POLY);
    fm_engine_render(&poly, pbuf, PRATE / 10); /* 2 x the release */
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    fm_engine_note_off(&poly, 60); /* its key, after the switch */

    for (n = 0; n < 4; n++)
        fm_engine_note_on(&poly, (uint8_t)(60 + n), 100);
    fm_engine_pitch_bend(&poly, 8192); /* center: retunes every voice */
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);
    TT_CHECK(check_sounding(ref, chord));
    fm_engine_note_off(&poly, 61); /* releases 61 alone */
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 3);

    /* back to unison while 60, 62 and 63 are held */
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
    fm_engine_note_on(&poly, 64, 100);
    fm_engine_render(&poly, pbuf, 441);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);
    fm_engine_note_off(&poly, 64); /* nothing from before to go back to */
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
}

/*
 * The sustain pedal holds the unison note once the last key is up, and a
 * new note while it holds retriggers as usual. All notes off and all
 * sound off forget the held keys too, so no later release falls back to
 * a key from before.
 */
TT_TEST(unison_pedal_and_all_notes_off)
{
    static const uint8_t ccs[] = { 123, 120 };
    size_t c;
    init_unison(4, 0);
    fm_engine_controller(&poly, 64, 127);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_note_off(&poly, 60);
    fm_engine_render(&poly, pbuf, PRATE / 2);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);
    TT_CHECK(peak_abs(pbuf, PRATE / 2 - 441, PRATE / 2) > 5000); /* -12 dB mix gain */
    fm_engine_note_on(&poly, 64, 100);
    fm_engine_note_off(&poly, 64);
    fm_engine_render(&poly, pbuf, PRATE / 2);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 4);
    fm_engine_controller(&poly, 64, 0);
    fm_engine_render(&poly, pbuf, PRATE / 10);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);

    for (c = 0; c < sizeof ccs; c++) {
        fm_engine_note_on(&poly, 60, 100);
        fm_engine_render(&poly, pbuf, 441);
        fm_engine_controller(&poly, ccs[c], 0);
        fm_engine_render(&poly, pbuf, PRATE / 10);
        TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
        fm_engine_note_on(&poly, 64, 100);
        fm_engine_note_off(&poly, 64); /* 60's key is forgotten */
        fm_engine_render(&poly, pbuf, PRATE / 10);
        TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
        fm_engine_note_off(&poly, 60);
    }
}

/*
 * Pseudo-random playing that switches between poly and unison, with
 * pedal, bend and detune changes (fixed seed): after every event at most
 * voice_count voices sound, the output stays under the -6 dBFS ceiling,
 * all notes off ends in silence, and the block size does not matter.
 * Returns the frames rendered into `out`.
 */
static size_t play_random_modes(int16_t *out, uint8_t voices, uint32_t block,
                                int *too_many)
{
    uint32_t seed = 777, i;
    size_t done = 0;
    for (i = 0; i < 400; i++) {
        uint32_t r, left = 100;
        seed = seed * 1103515245u + 12345u;
        r = seed >> 8;
        switch (r % 10) {
        case 0: case 1: case 2:
            fm_engine_note_on(&poly, (uint8_t)(36 + (r >> 4) % 24), 127);
            break;
        case 3: case 4:
            fm_engine_note_off(&poly, (uint8_t)(36 + (r >> 4) % 24));
            break;
        case 5:
            fm_engine_controller(&poly, 64, (uint8_t)((r >> 4) % 128));
            break;
        case 6:
            fm_engine_pitch_bend(&poly, (uint16_t)((r >> 4) % 16384));
            break;
        case 7:
            fm_engine_set_param(&poly, FM_PARAM_UNISON_DETUNE_CENTS,
                                (int32_t)((r >> 4) % 101));
            break;
        case 8:
            if ((r >> 4) % 4 == 0)
                fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE,
                                    (int32_t)((r >> 6) % 2));
            break;
        default:
            break;
        }
        if (fm_engine_active_voices(&poly) > voices) *too_many = 1;
        while (left) {
            uint32_t m = left < block ? left : block;
            fm_engine_render(&poly, out + 2 * done, m);
            done += m;
            left -= m;
        }
    }
    return done;
}

/* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A). Samples past the knee in
 * random unison playing: 2488 (main before the rolloff: 0), pinned within 3 %. */
#define KNEE_PIN_RANDOM_UNISON_LO 2413u
#define KNEE_PIN_RANDOM_UNISON_HI 2563u
TT_TEST(random_unison_playing_stays_within_its_voices_and_bounds)
{
    static int16_t whole[2 * 400 * 100], blocked[2 * 400 * 100];
    static const uint8_t counts[] = { 1, 4, 6, 8 };
    size_t c, i, n, knee = 0;
    for (c = 0; c < sizeof counts; c++) {
        int too_many = 0, clipped = 0;
        init_unison(counts[c], 20);
        fm_engine_set_param(&poly, FM_PARAM_BEND_RANGE, 24);
        n = play_random_modes(whole, counts[c], 100, &too_many);
        TT_CHECK(!too_many);
        for (i = 0; i < 2 * n; i++)
            if (whole[i] >= 32767 || whole[i] <= -32767) clipped = 1;
        TT_CHECK(!clipped);
        TT_CHECK(peak_abs(whole, 0, n) < SOFT_CLIP_HOLD);
        knee += past_knee(whole, 0, n);
        fm_engine_controller(&poly, 64, 0);
        fm_engine_controller(&poly, 123, 0);
        fm_engine_render(&poly, pbuf, PRATE / 10);
        TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);

        init_unison(counts[c], 20);
        fm_engine_set_param(&poly, FM_PARAM_BEND_RANGE, 24);
        play_random_modes(blocked, counts[c], 7, &too_many);
        TT_CHECK(memcmp(whole, blocked, sizeof whole) == 0);
    }
    /* #464: rolloff raises crest to PG's; Eric 12-16 accepted soft-clip use (option A) */
    printf("    random unison: %u samples past the knee\n", (unsigned)knee);
    TT_CHECK(knee >= KNEE_PIN_RANDOM_UNISON_LO && knee <= KNEE_PIN_RANDOM_UNISON_HI);
}

/*
 * Random playing with the mix envelope on and everything that touches the mix changed as it plays, anywhere between
 * control points: its depth, source and dynamics, both levels, sync, ring, cross-mod, the waves, poly and unison.
 * `held`[k] counts the changes of kind k made while a held voice's mix was moving; `moving` the renders that began
 * with a mix moving under cross-mod (0) and in unison (1). Returns the frames rendered.
 */
enum { MIX_CHANGES = 9, MIX_FRAMES = 60000 };

static size_t play_random_mix(int16_t *out, uint32_t seed, uint32_t block, uint32_t held[MIX_CHANGES], uint32_t moving[2])
{
    static const struct { uint16_t id; int32_t v[4]; } change[MIX_CHANGES] = {
        {FM_PARAM_OSC_MIX_ENV, {1000, -1000, 400, 0}},
        {FM_PARAM_OSC2_LEVEL, {0, 300, 600, 1000}},
        {FM_PARAM_OSC_SYNC, {0, 1, 0, 1}},
        {FM_PARAM_OSC_RING, {0, 1, 0, 1}},
        {FM_PARAM_OSC_XMOD, {0, 0, 300, 1000}},
        {FM_PARAM_VOICE_MODE, {FM_VOICE_MODE_POLY, FM_VOICE_MODE_POLY, FM_VOICE_MODE_UNISON, FM_VOICE_MODE_UNISON}},
        {FM_PARAM_OSC_MIX_ENV_SOURCE, {0, 1, 0, 1}},
        {FM_PARAM_OSC1_LEVEL, {0, 500, 1000, 1000}},
        {FM_PARAM_OSC2_WAVE, {FM_WAVE_SAW, FM_WAVE_PULSE, FM_WAVE_NOISE, FM_WAVE_SPIKE}},
    };
    size_t done = 0;
    int32_t xmod = 0;
    init_unison(4, 20);
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_POLY);
    fm_engine_set_param(&poly, FM_PARAM_OSC2_COARSE_SEMIS, 7);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV, 1000);
    fm_engine_set_param(&poly, FM_PARAM_OSC_MIX_ENV_DYNA, (int32_t)(seed % 4u));
    fm_engine_set_param(&poly, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_ATTACK_MS, 30);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_DECAY_MS, 200);
    fm_engine_set_param(&poly, FM_PARAM_FILTER_ENV_SUSTAIN, 300);
    fm_engine_set_param(&poly, FM_PARAM_AMP_DECAY_MS, 300);
    fm_engine_set_param(&poly, FM_PARAM_AMP_SUSTAIN, 600);
    while (done < MIX_FRAMES) {
        uint32_t r, i, k, left, gliding = 0, held_gliding = 0;
        seed = seed * 1103515245u + 12345u;
        r = seed >> 8;
        for (i = 0; i < FM_MAX_VOICES; i++) {
            const fm_voice *v = &poly.voices[i];
            if (v->amp_env.stage == FM_ENV_IDLE || !v->mix_step) continue;
            gliding = 1;
            if (v->amp_env.stage != FM_ENV_RELEASE) held_gliding = 1;
        }
        moving[0] += gliding && xmod;
        moving[1] += gliding && fm_engine_get_param(&poly, FM_PARAM_VOICE_MODE) == FM_VOICE_MODE_UNISON;
        switch (r % 8) {
        case 0: case 1:
            fm_engine_note_on(&poly, (uint8_t)(36 + (r >> 4) % 48), (uint8_t)(1 + (r >> 10) % 127));
            break;
        case 2:
            fm_engine_note_off(&poly, (uint8_t)(36 + (r >> 4) % 48));
            break;
        default:
            k = (r >> 3) % MIX_CHANGES;
            held[k] += held_gliding;
            fm_engine_set_param(&poly, change[k].id, change[k].v[(r >> 12) % 4]);
            if (change[k].id == FM_PARAM_OSC_XMOD) xmod = change[k].v[(r >> 12) % 4];
            break;
        }
        left = 1 + (r >> 14) % 150;
        if (left > MIX_FRAMES - done) left = (uint32_t)(MIX_FRAMES - done);
        while (left) {
            uint32_t m = left < block ? left : block;
            fm_engine_render(&poly, out + 2 * done, m);
            done += m;
            left -= m;
        }
    }
    return done;
}

TT_TEST(changes_to_a_moving_mix_as_it_plays_do_not_depend_on_block_size)
{
    static int16_t single[2 * MIX_FRAMES], blocked[2 * MIX_FRAMES];
    static const uint32_t sizes[] = { 64, 7, 256 };
    uint32_t held[MIX_CHANGES] = { 0 }, moving[2] = { 0 }, unused[MIX_CHANGES] = { 0 }, seed, k;
    for (seed = 1; seed <= 6; seed++) {
        play_random_mix(single, seed, 1, held, moving);
        TT_CHECK(peak_abs(single, 0, MIX_FRAMES) > 1000);
        for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
            play_random_mix(blocked, seed, sizes[k], unused, unused);
            TT_CHECK(memcmp(single, blocked, sizeof single) == 0);
        }
    }
    for (k = 0; k < MIX_CHANGES; k++) TT_CHECK(held[k] >= 20);
    TT_CHECK(moving[0] >= 100 && moving[1] >= 100);
    printf("    changes with a held mix moving: depth %u, DCO-2 level %u, sync %u, ring %u, cross-mod %u, mode %u; "
           "renders moving: cross-mod %u, unison %u\n", held[0], held[1], held[2], held[3], held[4], held[5],
           moving[0], moving[1]);
}

/* Renders a note released 10 ms ago for another 100 ms into `out`,
 * after setting `id` to `value` (or nothing, for id FM_PARAM_COUNT). */
static void release_tail(int16_t *out, uint8_t mode, uint16_t id,
                         int32_t value)
{
    init_unison(4, 20);
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, mode);
    fm_engine_note_on(&poly, 60, 100);
    fm_engine_render(&poly, out, 441);
    fm_engine_note_off(&poly, 60);
    fm_engine_render(&poly, out, 441);
    if (id < FM_PARAM_COUNT) fm_engine_set_param(&poly, id, value);
    fm_engine_render(&poly, out, PRATE / 10);
}

/*
 * Setting the voice mode to the value it has, or changing the detune in
 * poly mode, leaves sounding notes alone: a release in progress ends
 * exactly as it would have.
 */
TT_TEST(setting_mode_or_detune_leaves_a_release_alone)
{
    static int16_t ref[2 * PRATE / 10], got[2 * PRATE / 10];
    uint8_t mode;
    for (mode = 0; mode <= 1; mode++) {
        release_tail(ref, mode, FM_PARAM_COUNT, 0);
        release_tail(got, mode, FM_PARAM_VOICE_MODE, mode);
        TT_CHECK(memcmp(ref, got, sizeof ref) == 0);
    }
    release_tail(ref, FM_VOICE_MODE_POLY, FM_PARAM_COUNT, 0);
    release_tail(got, FM_VOICE_MODE_POLY, FM_PARAM_UNISON_DETUNE_CENTS, 90);
    TT_CHECK(memcmp(ref, got, sizeof ref) == 0);
}

/*
 * After a switch from unison to poly the unison voices still releasing
 * belong to no note: a poly note on the same key takes one voice and
 * plays in tune, and the tails keep their detuned pitch, even through a
 * bend, rather than collapsing onto the key.
 */
TT_TEST(unison_tails_belong_to_no_note_after_switching_to_poly)
{
    double ref = solo_amp(8, 93), hi, mid;
    /* voice 7, the highest: the poly note steals voice 0, the oldest */
    double high_hz = note_hz(93) * pow(2.0, 50 / 1200.0);
    init_unison(8, 100);
    fm_engine_set_param(&poly, FM_PARAM_AMP_RELEASE_MS, 5000);
    fm_engine_note_on(&poly, 93, 100);
    fm_engine_render(&poly, pbuf, 441);
    fm_engine_set_param(&poly, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_POLY);
    fm_engine_note_on(&poly, 93, 100);
    fm_engine_pitch_bend(&poly, 8192); /* retunes whatever has a note */
    fm_engine_render(&poly, pbuf, 2205 + DFT_N);
    mid = note_amp(pbuf, 2205, 93) / ref;
    hi = tone_amp(pbuf + 2 * 2205, DFT_N, 0, high_hz, PRATE) / ref;
    printf("    in tune %.2f, highest tail %.2f of one voice\n", mid, hi);
    TT_CHECK_NEAR(mid, 1.0, 0.15); /* one voice, not eight collapsed */
    TT_CHECK(hi > 0.5);            /* the tail still at +50 cents */
    fm_engine_note_off(&poly, 93);
    fm_engine_controller(&poly, 120, 0);
    TT_CHECK_EQ(fm_engine_active_voices(&poly), 0);
}

static void run_unison_tests(void)
{
    TT_RUN(unison_note_uses_every_voice_and_no_more);
    TT_RUN(detune_spreads_voice_pitches_by_the_set_amount);
    TT_RUN(new_note_retriggers_and_release_returns_legato_to_held_note);
    TT_RUN(unison_note_changes_do_not_click);
    TT_RUN(unison_at_full_velocity_never_clips);
    TT_RUN(switching_back_to_poly_restores_normal_allocation);
    TT_RUN(unison_pedal_and_all_notes_off);
    TT_RUN(random_unison_playing_stays_within_its_voices_and_bounds);
    TT_RUN(changes_to_a_moving_mix_as_it_plays_do_not_depend_on_block_size);
    TT_RUN(setting_mode_or_detune_leaves_a_release_alone);
    TT_RUN(unison_tails_belong_to_no_note_after_switching_to_poly);
    TT_RUN(the_worst_case_chord_stays_below_full_scale);
    TT_RUN(mix_env_past_full_adds_nothing_to_the_worst_case);
}
