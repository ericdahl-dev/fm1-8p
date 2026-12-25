#include <stdlib.h>
/* Engine behavior tests, through the public interface only. */
#include "../engine/fm1_8p.h"

#define RATE 44100u

static fm_engine eng;
static int16_t buf[RATE * 2 * 4]; /* up to 4 s of stereo */

TT_TEST(note_on_plays_saw_at_note_pitch)
{
    double period;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_note_on(&eng, 69, 100);
    fm_engine_render(&eng, buf, RATE);
    period = period_from_crossings(buf + 2 * 4800, RATE - 4800, 0);
    /* within 1 cent */
    TT_CHECK_NEAR(period, RATE / note_hz(69), RATE / note_hz(69) * 0.0006);
}

/*
 * Aliasing threshold for a high saw, as documented in docs/fixed-point.md:
 * energy away from the harmonics of C7 (2093 Hz) at 44.1 kHz must be at
 * least ALIAS_LIMIT_DB below the total. On this measurement a naive
 * (non-band-limited) saw gives -12.6 dB and the 2-point polyBLEP saw
 * -27.9 dB, matching a double-precision polyBLEP model.
 */
#define ALIAS_LIMIT_DB (-25.0)

TT_TEST(high_saw_note_has_low_aliasing)
{
    double db;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_note_on(&eng, 96, 100);
    fm_engine_render(&eng, buf, 4800 + 32768);
    db = aliasing_db(buf + 2 * 4800, 32768, 0, note_hz(96), RATE, 6);
    printf("    aliasing for note 96 at 44.1 kHz: %.1f dB\n", db);
    TT_CHECK(db < ALIAS_LIMIT_DB);
}

/* Envelope level at time `ms`: peak over the preceding 3 ms (> 1 period). */
static double amp_at(const int16_t *stereo, uint32_t rate, double ms)
{
    size_t end = (size_t)(ms * rate / 1000.0);
    return peak_abs(stereo, end - rate * 3 / 1000, end);
}

TT_TEST(amp_envelope_follows_adsr_settings)
{
    double full;
    size_t i, silent_from;
    int loud_after = 0;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 100), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 200), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 500), FM_OK);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 30), FM_OK);
    fm_engine_note_on(&eng, 69, 100);
    fm_engine_render(&eng, buf, RATE);           /* 0..1 s held */
    fm_engine_note_off(&eng, 69);
    fm_engine_render(&eng, buf + 2 * RATE, RATE); /* 1..2 s released */

    full = amp_at(buf, RATE, 101);
    TT_CHECK(full > 5000); /* -12 dB mix gain */
    /* attack: an RC charge toward 1.28 x full (PG-8X's), on full at 100 ms (68 % half way) */
    TT_CHECK_NEAR(amp_at(buf, RATE, 50) / full, 0.681, 0.04);
    TT_CHECK(amp_at(buf, RATE, 85) / full < 0.95);
    /* decay: exponential toward 50 %, tau 200 ms: 50 % + 50 % x e^(-t / tau) */
    TT_CHECK_NEAR(amp_at(buf, RATE, 203) / full, 0.803, 0.03);
    TT_CHECK_NEAR(amp_at(buf, RATE, 303) / full, 0.684, 0.03);
    /* sustain holds */
    TT_CHECK_NEAR(amp_at(buf, RATE, 990) / full, 0.5, 0.03);
    /* release: exponential toward 0, tau 30 ms (50 % x e^(-0.5) at 15 ms),
     * then idle below -80 dB of full: ln(0.5 / 1e-4) x tau = 256 ms */
    TT_CHECK_NEAR(amp_at(buf, RATE, 1015) / full, 0.303, 0.03);
    TT_CHECK(amp_at(buf, RATE, 1200) > 0);
    silent_from = (size_t)RATE * 1270 / 1000;
    for (i = silent_from * 2; i < (size_t)RATE * 4; i++)
        if (buf[i] != 0) loud_after = 1;
    TT_CHECK(!loud_after);
}

TT_TEST(set_param_clamps_to_range_and_rejects_unknown_ids)
{
    const fm_param_info *info = fm_param_info_get(FM_PARAM_AMP_SUSTAIN);
    uint16_t id;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    for (id = 0; id < FM_PARAM_COUNT; id++) {
        const fm_param_info *p = fm_param_info_get(id);
        TT_CHECK(p != NULL && p->name != NULL);
        TT_CHECK(p->min <= p->def && p->def <= p->max);
        TT_CHECK_EQ(fm_engine_get_param(&eng, id), p->def);
    }
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 5000), FM_OK);
    TT_CHECK_EQ(fm_engine_get_param(&eng, FM_PARAM_AMP_SUSTAIN), info->max);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, -7), FM_OK);
    TT_CHECK_EQ(fm_engine_get_param(&eng, FM_PARAM_AMP_SUSTAIN), info->min);
    TT_CHECK(fm_param_info_get(FM_PARAM_COUNT) == NULL);
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_COUNT, 1), FM_ERR_ARG);
}

TT_TEST(init_rejects_bad_arguments)
{
    TT_CHECK_EQ(fm_engine_init(NULL, RATE, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, 0, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, 7999, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, 192001, 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, 8000, 1), FM_OK);
    TT_CHECK_EQ(fm_engine_init(&eng, 192000, 1), FM_OK);
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 0), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, FM_MAX_VOICES + 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, FM_MAX_VOICES), FM_OK);
}

TT_TEST(mix_gain_is_one_constant_at_init_and_at_full_vca_level)
{
    uint8_t n;
    /* the value itself (0.25 times 3.17 dB in Q1.30, #102), so a change to it is red */
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    TT_CHECK_EQ(eng.mix_gain, 386669466);
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 8), FM_OK);
    TT_CHECK_EQ(eng.mix_gain, 48333683);
    for (n = 1; n <= FM_MAX_VOICES; n++) {
        TT_CHECK_EQ(fm_engine_init(&eng, RATE, n), FM_OK);
        TT_CHECK_EQ(eng.mix_gain, (int32_t)(FM_MIX_GAIN_Q30 / n));
        TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_LEVEL, 500), FM_OK);
        TT_CHECK(eng.mix_gain < (int32_t)(FM_MIX_GAIN_Q30 / n));
        TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_LEVEL, 1000), FM_OK);
        TT_CHECK_EQ(eng.mix_gain, (int32_t)(FM_MIX_GAIN_Q30 / n));
    }
}

/* The output stage's gain (#342): the engine's output 2^shift louder, clamped at +-32767 (never
 * wrapping); shift 0 (the default) is the engine's own level. Two engines, the same notes. */
TT_TEST(output_shift_makes_the_output_louder_and_clamps_it)
{
    static fm_engine lo, hi;
    static int16_t a[2 * 256], b[2 * 256];
    uint32_t i, k, louder = 0, clamped = 0;
    TT_CHECK_EQ(fm_engine_init(&lo, RATE, 4), FM_OK);
    TT_CHECK_EQ(fm_engine_init(&hi, RATE, 4), FM_OK);
    TT_CHECK_EQ(fm_engine_set_output_shift(&hi, FM_OUT_SHIFT_MAX + 1), FM_ERR_ARG);
    TT_CHECK_EQ(fm_engine_set_output_shift(&hi, 2), FM_OK);
    for (k = 0; k < 2; k++) {
        fm_engine *e = k ? &hi : &lo;
        (void)fm_engine_set_param(e, FM_PARAM_FILTER_CUTOFF_CENTS, FM_FILTER_OPEN_CENTS);
        (void)fm_engine_set_param(e, FM_PARAM_OSC2_LEVEL, 500);
        (void)fm_engine_set_param(e, FM_PARAM_AMP_ATTACK_MS, 1);
        (void)fm_engine_set_param(e, FM_PARAM_AMP_SUSTAIN, 1000);
        for (i = 0; i < 4; i++)
            fm_engine_note_on(e, (uint8_t)(40 + 7 * i), 127);
    }
    for (k = 0; k < 40; k++) {
        fm_engine_render(&lo, a, 256);
        fm_engine_render(&hi, b, 256);
        for (i = 0; i < 2 * 256; i++) {
            int32_t want = (int32_t)a[i] * 4;
            want = want > 32767 ? 32767 : want < -32767 ? -32767 : want;
            TT_CHECK_EQ(b[i], want);
            louder |= b[i] != a[i];
            clamped |= b[i] == 32767 || b[i] == -32767;
        }
    }
    TT_CHECK(louder);
    TT_CHECK(clamped);                          /* the clamp was reached, not skipped */
}

TT_TEST(all_notes_off_controller_releases_the_note)
{
    size_t i;
    int loud_after = 0;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    /* tau 1 ms: the release is below -80 dB and idle within 9.2 ms */
    TT_CHECK_EQ(fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 1), FM_OK);
    fm_engine_note_on(&eng, 60, 100);
    fm_engine_render(&eng, buf, 4800);
    TT_CHECK(peak_abs(buf, 2400, 4800) > 1000);
    fm_engine_controller(&eng, 123, 0); /* all notes off */
    fm_engine_render(&eng, buf, 4800);
    for (i = 2 * 480; i < 2 * 4800; i++)
        if (buf[i] != 0) loud_after = 1;
    TT_CHECK(!loud_after);
}

/* Plays a short phrase, rendering in blocks of `block` frames. */
static void render_phrase_in_blocks(int16_t *out, uint32_t frames,
                                    uint32_t block, int loud)
{
    uint32_t done = 0;
    fm_engine_init(&eng, RATE, 1);
    if (loud) { /* both oscillators full and the chorus: past the output's knee */
        fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, 1000);
        fm_engine_set_param(&eng, FM_PARAM_CHORUS_MODE, 1);
    }
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 3);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 40);
    while (done < frames) {
        uint32_t n = frames - done < block ? frames - done : block;
        /* events land on fixed frames, whatever the block size */
        if (done == 1000) fm_engine_note_on(&eng, 57, 100);
        if (done == 6000) fm_engine_note_off(&eng, 57);
        if (done < 1000 && done + n > 1000) n = 1000 - done;
        if (done < 6000 && done + n > 6000) n = 6000 - done;
        fm_engine_render(&eng, out + 2 * done, n);
        done += n;
    }
}

TT_TEST(block_size_does_not_change_output)
{
    static int16_t whole[2 * 9000], blocked[2 * 9000];
    static const uint32_t sizes[] = { 256, 1, 255, 4096 };
    size_t k;
    int loud;
    for (loud = 0; loud <= 1; loud++) {
        render_phrase_in_blocks(whole, 9000, 9000, loud);
        /* the loud phrase goes past the soft clip's knee (#24) */
        TT_CHECK(peak_abs(whole, 2000, 5000) > (loud ? 16384 : 1000));
        for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
            render_phrase_in_blocks(blocked, 9000, sizes[k], loud);
            TT_CHECK(memcmp(whole, blocked, sizeof whole) == 0);
        }
    }
}

/*
 * The chunk a release ends in (#521's follow-up): the voice plays up to the sample its amp envelope lands on
 * and stops there, whatever the chunk. One note whose key-up moves a frame at a time over a whole mix chunk
 * and more, so its release ends on every sample of a chunk, the first and the last included, then a second
 * note on the same voice (it starts from the oscillators and filter the first left). The output must be the
 * same in blocks of 1 (every chunk one sample), 7, 64 and 256, and so must the control cadence and the lazy
 * envelopes every 256 frames through the end and after it, on the plain path (the default patch) and the
 * full one (the filter running), with the mix envelope moving osc2, sync, ring and cross-mod, and for a
 * release of one sample and of many chunks.
 */
#define RELEASE_END_SNAPS 24u

/* The voice's other state at a frame: the control cadence's phase and the two lazy envelopes, caught up. */
static uint32_t release_end_snap(void)
{
    const fm_voice *v = &eng.voices[0];
    fm_env f = v->filter_env, e2 = v->env2;
    uint32_t h = v->vf.phase;
    h = h * 31u + (uint32_t)fm_env_level(&f);
    h = h * 31u + f.stage;
    h = h * 31u + (uint32_t)fm_env_level(&e2);
    return h * 31u + e2.stage;
}

static uint32_t release_end_render(int16_t *out, uint32_t frames, uint32_t block, int patch,
                                   int32_t release_ms, uint32_t up_at, uint32_t *snaps)
{
    uint32_t done = 0, idle_at = 0, taken = 0;
    uint32_t snap_at = snaps ? up_at + 256u : UINT32_MAX; /* no snapshots: no stops for them */
    fm_engine_init(&eng, RATE, 1);
    /* the filter envelope still on its way down when the amp's release ends, so a sample it is not told of shows */
    fm_engine_set_param(&eng, FM_PARAM_FILTER_ENV_RELEASE_MS, 800);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, release_ms);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 1);
    if (patch >= 1) {
        fm_engine_set_param(&eng, FM_PARAM_FILTER_CUTOFF_CENTS, 9000);
        fm_engine_set_param(&eng, FM_PARAM_FILTER_RESONANCE, 500);
    }
    if (patch >= 2) fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, 600);
    if (patch == 2) fm_engine_set_param(&eng, FM_PARAM_OSC_MIX_ENV, fm_param_info_get(FM_PARAM_OSC_MIX_ENV)->max);
    if (patch == 3 || patch == 6) fm_engine_set_param(&eng, FM_PARAM_OSC_SYNC, 1);
    if (patch == 4 || patch == 6) fm_engine_set_param(&eng, FM_PARAM_OSC_RING, 1);
    if (patch == 5) fm_engine_set_param(&eng, FM_PARAM_OSC_XMOD, fm_param_info_get(FM_PARAM_OSC_XMOD)->max / 2);
    if (patch == 7) fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, 600); /* plain, two oscillators */
    while (done < frames) {
        uint32_t n = frames - done < block ? frames - done : block;
        if (done == 100) fm_engine_note_on(&eng, 50, 110);
        if (done == up_at) fm_engine_note_off(&eng, 50);
        if (done == frames - 600) fm_engine_note_on(&eng, 62, 90);
        if (done < 100 && done + n > 100) n = 100 - done;
        if (done < up_at && done + n > up_at) n = up_at - done;
        if (done < frames - 600 && done + n > frames - 600) n = frames - 600 - done;
        if (done < snap_at && done + n > snap_at) n = snap_at - done;
        fm_engine_render(&eng, out + 2 * done, n);
        done += n;
        if (done == snap_at) { /* every 256 frames from the key-up, whatever the block size */
            if (taken < RELEASE_END_SNAPS) snaps[taken++] = release_end_snap();
            snap_at += 256u;
        }
        if (!idle_at && done > up_at && done < frames - 600 && !fm_engine_active_voices(&eng)) idle_at = done;
    }
    return idle_at;
}

TT_TEST(a_release_ends_on_any_sample_of_a_chunk_the_same_in_every_block_size)
{
    static int16_t one[2 * 6000], blocked[2 * 6000];
    static const uint32_t sizes[] = { 7, 64, 256 };
    static const int32_t releases[] = { 0, 1, 3, 10 }; /* idle 1 to about 4100 frames after the key-up */
    uint32_t ends = 0, late = 0, seen[FM_MIX_FRAMES], up, k, r, i;
    uint32_t snaps_one[RELEASE_END_SNAPS], snaps_blk[RELEASE_END_SNAPS], moving = 0;
    int patch, same = 1;
    memset(seen, 0, sizeof seen);
    for (patch = 0; patch <= 7; patch++)
        for (r = 0; r < sizeof releases / sizeof releases[0]; r++)
            for (up = 900; up < 900 + FM_MIX_FRAMES + 8; up++) {
                uint32_t frames = releases[r] == 10 ? 6000 : releases[r] == 3 ? 3200 : 2400;
                uint32_t end;
                memset(snaps_one, 0, sizeof snaps_one);
                end = release_end_render(one, frames, 1, patch, releases[r], up, snaps_one);
                moving += snaps_one[0] != snaps_one[1] && snaps_one[1] != snaps_one[2];
                TT_CHECK(end > up); /* the release ended before the second note */
                seen[end % FM_MIX_FRAMES]++;
                ends++;
                for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
                    /* blocks that count from the key-up alone: the voice goes idle in the block its end is in,
                     * not a block later */
                    uint32_t idle = release_end_render(blocked, frames, sizes[k], patch, releases[r], up, NULL);
                    uint32_t want = up + (end - up + sizes[k] - 1) / sizes[k] * sizes[k];
                    same &= memcmp(one, blocked, 2 * frames * sizeof one[0]) == 0;
                    late += idle != want && want < frames - 600;
                    /* and blocks that meet every 256 frames: the cadence and the lazy envelopes there, through
                     * the end and after it */
                    memset(snaps_blk, 0, sizeof snaps_blk);
                    release_end_render(blocked, frames, sizes[k], patch, releases[r], up, snaps_blk);
                    same &= memcmp(one, blocked, 2 * frames * sizeof one[0]) == 0;
                    same &= memcmp(snaps_one, snaps_blk, sizeof snaps_one) == 0;
                }
                TT_CHECK(peak_abs(one, frames - 500, frames - 100) > 500); /* the second note sounds */
            }
    TT_CHECK(same);
    TT_CHECK_EQ(late, 0u);
    TT_CHECK_EQ(moving, ends); /* the snapshots see a lazy envelope moving */
    TT_CHECK_EQ(ends, 8u * 4u * (FM_MIX_FRAMES + 8u));
    for (i = 0; i < FM_MIX_FRAMES; i++) TT_CHECK(seen[i] > 0u); /* an end on every sample of a chunk */
}

/*
 * Division by zero does not trap on the FM-1's CPU (it returns garbage),
 * so every divisor must be non-zero by construction. Here the desktop
 * would trap (SIGFPE) on any division by zero, and the output must stay
 * bounded and fall silent after release at every extreme.
 */
TT_TEST(extreme_settings_stay_bounded_and_release)
{
    static const uint32_t rates[] = { 8000, 11025, 44100, 192000 };
    static const uint8_t notes[] = { 0, 1, 60, 126, 127 };
    size_t r, n, i;
    for (r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        for (n = 0; n < sizeof notes / sizeof notes[0]; n++) {
            int loud_after = 0;
            TT_CHECK_EQ(fm_engine_init(&eng, rates[r], 1), FM_OK);
            fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
            fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 0);
            fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
            fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 0);
            fm_engine_note_on(&eng, notes[n], 127);
            fm_engine_render(&eng, buf, 2000);
            TT_CHECK(peak_abs(buf, 0, 2000) <= KNEE_LSB + 64);
            fm_engine_note_off(&eng, notes[n]);
            fm_engine_render(&eng, buf, 2000);
            for (i = 2; i < 2 * 2000; i++)
                if (buf[i] != 0) loud_after = 1;
            TT_CHECK(!loud_after);
        }
    }
    /* longest times at the highest rate: steps must not round to zero */
    TT_CHECK_EQ(fm_engine_init(&eng, 192000, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 30000);
    fm_engine_note_on(&eng, 60, 100);
    fm_engine_render(&eng, buf, RATE);
    TT_CHECK(peak_abs(buf, RATE - 1000, RATE) > 0);
}

/* JX-8P attacks run to about 25 s (PG-8X 2.0.13's ATTACK 127, docs/patches.md):
 * a 20 s attack is at 68 % at 10 s (the RC charge: 1.28 x (1 - e^(-0.76))),
 * not clamped short. Reads the amp
 * envelope's level, so the wave's phase does not matter. */
TT_TEST(amp_attack_runs_to_25_seconds)
{
    const uint32_t r = 8000;
    int32_t peak;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 20000);
    fm_engine_note_on(&eng, 60, 127);
    peak = eng.voices[0].amp_env.peak;
    fm_engine_render(&eng, buf, r * 10);
    TT_CHECK_EQ(eng.voices[0].amp_env.stage, FM_ENV_ATTACK);
    TT_CHECK(eng.voices[0].amp_env.level > peak / 100 * 67 &&
             eng.voices[0].amp_env.level < peak / 100 * 69);
}

/*
 * PG-8X 2.0.13's attack shape (measured 2026-12-02, ENV1 to DCO pitch, attack bytes 16..127, cold and from a retake
 * of a releasing voice): an RC charge toward 1.28 x the peak (t90 / t50 2.448..2.459 from byte 64 up), stopped on the
 * peak at the attack time. So from 0 the envelope is at half its peak at 0.326 of the attack time and at 0.9 at 0.799
 * (PG-8X at byte 80: 0.6865 and 1.683 s of a 2.106 s peak), and from a level L0 a retake runs the same curve on from
 * there (PG-8X at byte 80 from 0.697: to half the way left in 0.4223 s, to 0.9 of it in 0.8786; the curve gives
 * 0.4172 and 0.8744). Reads the amp envelope's level, a sample at a time, at 8 kHz.
 */
#define PG_ATTACK_K 1.28
static double attack_tau_s(double t_s) { return t_s / log(PG_ATTACK_K / (PG_ATTACK_K - 1.0)); }

/* seconds from now until the voice's amp envelope reaches `share` of the way from `from` to its peak */
static double attack_time_to(uint32_t rate, double from, double share)
{
    int32_t peak = eng.voices[0].amp_env.peak;
    double target = (from + share * (1.0 - from)) * peak;
    uint32_t n = 0;
    while ((double)eng.voices[0].amp_env.level < target && n < rate * 40u) {
        fm_engine_render(&eng, buf, 1);
        n++;
    }
    return (double)n / rate;
}

TT_TEST(attack_from_zero_runs_pg8x_curve)
{
    const uint32_t r = 8000;
    const double t = 2.0, tau = attack_tau_s(t);
    double t50, t90;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 2000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_note_on(&eng, 60, 127);
    t50 = attack_time_to(r, 0.0, 0.5);
    t90 = t50 + attack_time_to(r, 0.0, 0.9);
    printf("    attack 2 s from 0: half at %.4f s (curve %.4f), 0.9 at %.4f s (curve %.4f)\n", t50,
           tau * log(PG_ATTACK_K / (PG_ATTACK_K - 0.5)), t90, tau * log(PG_ATTACK_K / (PG_ATTACK_K - 0.9)));
    TT_CHECK_NEAR(t50 / t, 0.3260, 0.3260 * 0.015);   /* PG-8X: 0.6865 / 2.106 */
    TT_CHECK_NEAR(t90 / t, 0.7991, 0.7991 * 0.015);   /* PG-8X: 1.683 / 2.106 */
}

TT_TEST(attack_retake_runs_pg8x_curve_from_its_level)
{
    const uint32_t r = 8000;
    const double t = 2.0, tau = attack_tau_s(t);
    double l0, t50, t90, want50, want90;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 2000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 30000);
    fm_engine_note_on(&eng, 60, 127);
    (void)attack_time_to(r, 0.0, 0.70);            /* about where PG-8X's retake started (0.697) */
    fm_engine_note_off(&eng, 60);
    fm_engine_render(&eng, buf, r / 4);           /* released 0.25 s, then the same key again */
    fm_engine_note_on(&eng, 60, 127);
    l0 = (double)eng.voices[0].amp_env.level / eng.voices[0].amp_env.peak;
    t50 = attack_time_to(r, l0, 0.5);
    t90 = t50 + attack_time_to(r, l0, 0.9);
    want50 = tau * log((PG_ATTACK_K - l0) / (PG_ATTACK_K - l0 - 0.5 * (1.0 - l0)));
    want90 = tau * log((PG_ATTACK_K - l0) / (PG_ATTACK_K - l0 - 0.9 * (1.0 - l0)));
    printf("    retake from %.3f: half the way at %.4f s (curve %.4f), 0.9 at %.4f s (curve %.4f)\n", l0, t50,
           want50, t90, want90);
    TT_CHECK(l0 > 0.66 && l0 < 0.71);
    TT_CHECK_NEAR(t50, want50, want50 * 0.02);
    TT_CHECK_NEAR(t90, want90, want90 * 0.02);
}

/* Samples from note on until the voice's amp envelope first reaches its peak (0 if the engine won't start). */
static uint32_t samples_to_peak_at(uint32_t rate, int32_t attack_ms, int gate, uint8_t note, int32_t follow)
{
    uint32_t n = 0;
    if (fm_engine_init(&eng, rate, 1) != FM_OK) return 0;
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, attack_ms);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_KEY_FOLLOW, follow);
    if (gate) fm_engine_set_param(&eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_note_on(&eng, note, 127);
    while (eng.voices[0].amp_env.level < eng.voices[0].amp_env.peak && n < rate) {
        fm_engine_render(&eng, buf, 1);
        n++;
    }
    return n;
}

static uint32_t samples_to_peak(uint32_t rate, int32_t attack_ms, int gate)
{
    return samples_to_peak_at(rate, attack_ms, gate, 60, 0);
}

/* PG-8X 2.0.13's fastest amp attack (ENV-2 ATTACK 0) reaches full in about 1.5 ms, from a slow start; a shorter
 * one starts a note on a step heard as a click (#274). So an amp attack under 1.4 ms plays as 1.4 ms, from any
 * source (a patch, a live edit, MIDI CC): 0 and 1 ms take at least 1.4 ms to the peak, the same as each other,
 * and 2 ms is left as it was, later. */
TT_TEST(amp_attack_is_at_least_pg8x_fastest)
{
    static const uint32_t rates[] = { 44100, 48000 };
    size_t r;
    for (r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        uint32_t at0 = samples_to_peak(rates[r], 0, 0), at1 = samples_to_peak(rates[r], 1, 0),
                 at2 = samples_to_peak(rates[r], 2, 0);
        printf("    amp attack to peak at %u Hz: 0 ms %u, 1 ms %u, 2 ms %u samples\n", (unsigned)rates[r],
               (unsigned)at0, (unsigned)at1, (unsigned)at2);
        TT_CHECK(at0 * 10000u >= rates[r] * 14u);          /* at least 1.4 ms */
        TT_CHECK_EQ(at0, at1);
        TT_CHECK(at2 > at1);
    }
}

/* PG-8X keeps that fastest attack on every key: at ENV-2 ATTACK 0 its onset is the same at C2, C4, C6 and C7 with
 * ENV-2 KEY at any position (measured, #274 review). Key follow shortens the attack above C2, so the floor holds
 * after it: C6 at 520 and C7 at 780 take as long to the peak as C4 with no key follow. */
TT_TEST(amp_attack_floor_holds_on_high_keys)
{
    uint32_t c4 = samples_to_peak_at(RATE, 0, 0, 60, 0), c6 = samples_to_peak_at(RATE, 0, 0, 84, 520),
             c7 = samples_to_peak_at(RATE, 0, 0, 96, 780);
    printf("    attack 0 to peak: C4 %u, C6 at 520 %u, C7 at 780 %u samples\n", (unsigned)c4, (unsigned)c6,
           (unsigned)c7);
    TT_CHECK_EQ(c6, c4);
    TT_CHECK_EQ(c7, c4);
}

/* PG-8X's amp onset starts with no slope: at ENV-2 ATTACK 0 it is at 0.02 of full 0.1 ms after note on and 0.17 at
 * 0.2 ms, where an RC charge from 0 is already at its steepest (ours was at 0.10 at 0.1 ms: the corner heard as the
 * click left after the floor, #274). So every attack eases in: at 0.1 ms the envelope is at most 0.04 of its peak,
 * and it still reaches the peak by 1.6 ms. */
TT_TEST(amp_attack_eases_in_from_zero)
{
    static const uint32_t rates[] = { 44100, 48000 };
    size_t r;
    for (r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        uint32_t at01 = rates[r] / 10000u, n;
        int32_t peak, lvl;
        TT_CHECK_EQ(fm_engine_init(&eng, rates[r], 1), FM_OK);
        fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
        fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
        fm_engine_note_on(&eng, 60, 127);
        peak = eng.voices[0].amp_env.peak;
        fm_engine_render(&eng, buf, at01);
        lvl = eng.voices[0].amp_env.level;
        n = samples_to_peak(rates[r], 0, 0);
        printf("    attack 0 at %u Hz: %.3f of the peak at 0.1 ms, the peak at %.2f ms\n", (unsigned)rates[r],
               (double)lvl / peak, 1000.0 * n / rates[r]);
        TT_CHECK(lvl <= peak / 25);
        TT_CHECK(n * 10000u <= rates[r] * 16u);
    }
}

/* PG-8X's VCA on GATE opens as fast as its ENV-2 ATTACK 0 (the same onset, measured, #274): the gate's attack
 * takes the floor too, the same samples to the peak as an amp attack of 0. */
TT_TEST(gate_mode_opens_at_pg8x_fastest_attack)
{
    uint32_t gate = samples_to_peak(RATE, 0, 1), att0 = samples_to_peak(RATE, 0, 0);
    printf("    gate opens in %u samples, attack 0 in %u\n", (unsigned)gate, (unsigned)att0);
    TT_CHECK_EQ(gate, att0);
}

/* The attack follows the key as well: at 260, C6 (four octaves above C2)
 * reaches its peak at 1 s x 2^-1.04, 486 ms; still short of it at 95 % of
 * that, on it by 105 %. */
TT_TEST(amp_attack_follows_the_key)
{
    const uint32_t r = 8000;
    const double t = 1000.0 * pow(2.0, -1.04); /* ms */
    int32_t peak, before;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000); /* holds the peak */
    fm_engine_set_param(&eng, FM_PARAM_AMP_KEY_FOLLOW, 260);
    fm_engine_note_on(&eng, 84, 127);
    peak = eng.voices[0].amp_env.peak;
    fm_engine_render(&eng, buf, (uint32_t)(r * t * 0.95 / 1000.0));
    before = eng.voices[0].amp_env.level;
    fm_engine_render(&eng, buf, (uint32_t)(r * t * 0.10 / 1000.0));
    printf("    C6, follow 260: %.3f of the peak at 95 %% of %.0f ms, %.3f at 105 %%\n",
           (double)before / peak, t, (double)eng.voices[0].amp_env.level / peak);
    TT_CHECK(before < peak);
    TT_CHECK(eng.voices[0].amp_env.level >= peak);
}

/*
 * VCA DYNAMICS, as PG-8X 2.0.13 plays it: the note's level is the DYNAMICS
 * share at its velocity (engine/dyna.c, the curve measured for #8), so at
 * position 3 velocity 40 is 15.6 dB under velocity 127 (PG-8X: 15.5).
 */
TT_TEST(amp_dyna_sets_the_level_by_the_dynamics_curve)
{
    int32_t p40, p127;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DYNA, 3);
    fm_engine_note_on(&eng, 60, 40);
    p40 = eng.voices[0].amp_env.peak;
    fm_engine_note_off(&eng, 60);
    fm_engine_render(&eng, buf, RATE);
    fm_engine_note_on(&eng, 60, 127);
    p127 = eng.voices[0].amp_env.peak;
    printf("    amp_dyna 3: v40 %.4f, v127 %.4f of full (%.2f dB apart)\n",
           (double)p40 / FM_ENV_FULL, (double)p127 / FM_ENV_FULL,
           20.0 * log10((double)p40 / p127));
    TT_CHECK_EQ(p40, (int32_t)(((int64_t)FM_ENV_FULL * 5322) >> 15));
    TT_CHECK_EQ(p127, (int32_t)(((int64_t)FM_ENV_FULL * 31891) >> 15));
}

/*
 * MIX DYNAMICS, as PG-8X 2.0.13 plays it: the MIX ENV depth times the
 * DYNAMICS share at the note's velocity (engine/dyna.c). osc2 at 0 with
 * MIX ENV at full depth on the filter envelope, held at full: at position
 * 3 velocity 40 it settles at the share, 0.162 of full.
 */
TT_TEST(mix_env_dyna_scales_the_mix_envelope_by_the_dynamics_curve)
{
    int32_t got, want = (int32_t)(((int64_t)FM_OSC_LEVEL_FULL * 5322) >> 15);
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, 0);
    fm_engine_set_param(&eng, FM_PARAM_FILTER_ENV_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_FILTER_ENV_SUSTAIN, 1000);
    fm_engine_set_param(&eng, FM_PARAM_OSC_MIX_ENV, 1000);
    fm_engine_set_param(&eng, FM_PARAM_OSC_MIX_ENV_DYNA, 3);
    fm_engine_note_on(&eng, 60, 40);
    fm_engine_render(&eng, buf, RATE / 10);
    got = eng.voices[0].osc.level[1];
    printf("    mix env dyna 3, v40: osc2 at %.4f of full (want %.4f)\n",
           (double)got / FM_OSC_LEVEL_FULL, (double)want / FM_OSC_LEVEL_FULL);
    TT_CHECK(got > want - FM_OSC_LEVEL_FULL / 1000 && got < want + FM_OSC_LEVEL_FULL / 1000);
}

/*
 * A held saw plays at PG-8X 2.0.13's level: -23.3 dBFS for one C4 voice
 * with 6 voices set up (2026-11-13, the init tone through an open VCA,
 * steady 0.3-1.3 s; the same 3.2 dB gap on every path, #102).
 */
TT_TEST(a_saw_voice_plays_at_pg8x_level)
{
    double sum = 0, db;
    uint32_t i, from = RATE * 3 / 10, to = RATE * 13 / 10;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 6), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000); /* the VCA open, as the probe's */
    fm_engine_note_on(&eng, 60, 100);
    fm_engine_render(&eng, buf, to);
    for (i = from; i < to; i++) sum += (double)buf[2 * i] * buf[2 * i];
    db = 10.0 * log10(sum / (to - from) / (32768.0 * 32768.0));
    printf("    one saw voice of 6, C4: %.2f dBFS (PG-8X -23.34)\n", db);
    TT_CHECK_NEAR(db, -23.34, 0.15);
}

/* Release is exponential, as PG-8X's: the release time is its time constant
 * tau, so the level falls 20 dB every tau x ln 10 (here 2.303 s for 1 s) and
 * 40 dB in twice that. A ramp of the same time would be silent by then. */
TT_TEST(amp_release_falls_exponentially_with_its_time_constant)
{
    const uint32_t r = 8000;
    int32_t peak;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 1000);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, r / 10);
    peak = eng.voices[0].amp_env.level;
    fm_engine_note_off(&eng, 60);
    fm_engine_render(&eng, buf, r * 2303 / 1000);
    TT_CHECK(eng.voices[0].amp_env.level > peak / 1000 * 98 &&
             eng.voices[0].amp_env.level < peak / 1000 * 102);
    fm_engine_render(&eng, buf, r * 2303 / 1000);
    TT_CHECK(eng.voices[0].amp_env.level > peak / 10000 * 98 &&
             eng.voices[0].amp_env.level < peak / 10000 * 102);
}

/*
 * Key follow shortens the envelope as the note rises, as PG-8X's ENV KEY:
 * the time times 2^(-follow x octaves above C2), follow in per mille (the
 * JX-8P's three positions measure 0.27, 0.52 and 0.77 an octave). At 520,
 * C4 (two octaves up) releases with tau 1 s x 2^-1.04: 20 dB down after
 * that tau x ln 10.
 */
TT_TEST(amp_release_follows_the_key)
{
    const uint32_t r = 8000;
    const double tau = 1000.0 * pow(2.0, -1.04); /* ms: 486 */
    int32_t peak;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_KEY_FOLLOW, 520);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, r / 10);
    peak = eng.voices[0].amp_env.level;
    fm_engine_note_off(&eng, 60);
    fm_engine_render(&eng, buf, (uint32_t)(r * tau * 2.302585 / 1000.0));
    printf("    C4, follow 520: %.4f of the peak after 2.303 tau (%.0f ms)\n",
           (double)eng.voices[0].amp_env.level / peak, tau);
    TT_CHECK(eng.voices[0].amp_env.level > peak / 1000 * 98 &&
             eng.voices[0].amp_env.level < peak / 1000 * 102);
}

/* Decay is exponential toward the sustain level, not toward 0: the distance
 * above sustain falls by 1/e every tau, it gets within 1 % of sustain, and
 * the level never goes below it. Sustain 50 %, tau 100 ms. */
TT_TEST(amp_decay_heads_exponentially_to_sustain_without_undershoot)
{
    const uint32_t r = 8000;
    int32_t peak, sus, d, low;
    uint32_t i;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 100);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 500);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, 1); /* the attack lands on the peak */
    peak = eng.voices[0].amp_env.peak;
    sus = eng.voices[0].amp_env.sus_level;
    fm_engine_render(&eng, buf, r / 10); /* one tau */
    d = eng.voices[0].amp_env.level - sus;
    TT_CHECK(d > (int32_t)((int64_t)(peak - sus) * 360 / 1000) &&
             d < (int32_t)((int64_t)(peak - sus) * 376 / 1000)); /* 1/e = 0.368 */
    low = eng.voices[0].amp_env.level;
    for (i = 0; i < r * 2; i++) { /* 20 tau */
        fm_engine_render(&eng, buf, 1);
        if (eng.voices[0].amp_env.level < low) low = eng.voices[0].amp_env.level;
    }
    TT_CHECK(low >= sus);
    TT_CHECK(eng.voices[0].amp_env.level - sus <= sus / 100);
}

/* Below C2 key follow lengthens the times, as on PG-8X: at 780, C1 (an
 * octave down) decays with tau 100 ms x 2^0.78, 172 ms, to 1/e of the way
 * there after it. */
TT_TEST(amp_decay_follows_the_key_below_c2)
{
    const uint32_t r = 8000;
    const double tau = 100.0 * pow(2.0, 0.78); /* ms */
    int32_t peak, sus, d;
    TT_CHECK_EQ(fm_engine_init(&eng, r, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 100);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 500);
    fm_engine_set_param(&eng, FM_PARAM_AMP_KEY_FOLLOW, 780);
    fm_engine_note_on(&eng, 24, 127);
    fm_engine_render(&eng, buf, 1); /* the attack lands on the peak */
    peak = eng.voices[0].amp_env.peak;
    sus = eng.voices[0].amp_env.sus_level;
    fm_engine_render(&eng, buf, (uint32_t)(r * tau / 1000.0));
    d = eng.voices[0].amp_env.level - sus;
    printf("    C1, follow 780: %.4f of the way left after tau (%.0f ms)\n",
           (double)d / (peak - sus), tau);
    TT_CHECK(d > (int32_t)((int64_t)(peak - sus) * 360 / 1000) &&
             d < (int32_t)((int64_t)(peak - sus) * 376 / 1000));
}

/* Every envelope time, both envelopes, runs from 0: decay and release to 32 s
 * (PG-8X's 127 is 25.6 s), attack to 40 s (PG-8X's ATTACK 127 takes 38.84 s
 * to its peak; carried as an unsigned 16-bit ms, #437). */
TT_TEST(envelope_times_ranges)
{
    static const uint16_t ids[] = {
        FM_PARAM_AMP_ATTACK_MS, FM_PARAM_AMP_DECAY_MS, FM_PARAM_AMP_RELEASE_MS,
        FM_PARAM_FILTER_ENV_ATTACK_MS, FM_PARAM_FILTER_ENV_DECAY_MS,
        FM_PARAM_FILTER_ENV_RELEASE_MS};
    size_t i;
    for (i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        TT_CHECK_EQ(fm_param_info_get(ids[i])->min, 0);
        TT_CHECK_EQ(fm_param_info_get(ids[i])->max,
                    ids[i] == FM_PARAM_AMP_ATTACK_MS || ids[i] == FM_PARAM_FILTER_ENV_ATTACK_MS ? 40000 : 32000);
        /* the longest at 192 kHz with the most key follow (x 8, note 0 at 1000 per mille) stays under
         * start_segment's 2^26 samples of tau (env.c): the attack's tau is 0.658 of its time */
        TT_CHECK((uint64_t)fm_param_info_get(ids[i])->max * 192u * 8u < (1u << 26));
    }
}

/* A zeroed engine (static storage before, or after a failed, init) must
 * not divide by its zero sample rate. */
TT_TEST(uninitialized_engine_is_silent_and_does_not_divide_by_zero)
{
    static fm_engine zero;
    size_t i;
    int loud = 0;
    memset(&zero, 0, sizeof zero);
    fm_engine_note_on(&zero, 60, 100);
    fm_engine_set_param(&zero, FM_PARAM_AMP_RELEASE_MS, 100);
    fm_engine_render(&zero, buf, 256);
    for (i = 0; i < 2 * 256; i++)
        if (buf[i] != 0) loud = 1;
    TT_CHECK(!loud);
}

/*
 * Raising sustain while a 0 ms decay is in progress once overflowed a
 * signed comparison (UBSan: sustain + step = 2^31). The level must end
 * up at the new sustain (full), never wrap negative or past full.
 */
TT_TEST(raising_sustain_mid_decay_does_not_overflow)
{
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 0);
    fm_engine_note_on(&eng, 45, 100);
    fm_engine_render(&eng, buf, 1);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_render(&eng, buf, 4410);
    TT_CHECK(peak_abs(buf, 2000, 4410) > 7500); /* -12 dB mix gain */
    TT_CHECK(peak_abs(buf, 0, 4410) <= KNEE_LSB + 64);
}

TT_TEST(shortening_release_mid_release_takes_effect)
{
    size_t i;
    int loud_after = 0;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 10000);
    fm_engine_note_on(&eng, 57, 100);
    fm_engine_render(&eng, buf, 4410);
    fm_engine_note_off(&eng, 57);
    fm_engine_render(&eng, buf, 441);
    TT_CHECK(peak_abs(buf, 0, 441) > 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 0);
    fm_engine_render(&eng, buf, 441);
    for (i = 2 * 2; i < 2 * 441; i++)
        if (buf[i] != 0) loud_after = 1;
    TT_CHECK(!loud_after);
}

/*
 * Raising sustain above the current level mid-decay moves the level
 * there with the decay's tau instead of jumping (a click). At 0.5 tau of a
 * decay to 0 the level is e^(-0.5) = 0.607 of full.
 */
TT_TEST(raising_sustain_mid_decay_glides_instead_of_jumping)
{
    int32_t peak, before, just_after;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 1000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 0);
    fm_engine_note_on(&eng, 69, 100);
    fm_engine_render(&eng, buf, RATE / 2); /* 0.5 tau */
    peak = eng.voices[0].amp_env.peak;
    before = eng.voices[0].amp_env.level;
    TT_CHECK_NEAR((double)before / peak, 0.607, 0.01);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 1000);
    fm_engine_render(&eng, buf, RATE / 100); /* 10 ms on: no jump */
    just_after = eng.voices[0].amp_env.level;
    TT_CHECK(just_after > before && (double)(just_after - before) / peak < 0.01);
    fm_engine_render(&eng, buf, 4 * RATE); /* 4 tau: nearly there */
    TT_CHECK_NEAR((double)eng.voices[0].amp_env.level / peak, 1.0, 0.02);
}

/* One voice at osc 1 level `osc1` and osc 2 level `osc2` (per mille),
 * velocity 127, filter open, chorus off: its peak over 0.2..0.5 s. */
static int saws_peak(int32_t osc1, int32_t osc2)
{
    fm_engine_init(&eng, RATE, 1);
    fm_engine_set_param(&eng, FM_PARAM_OSC1_LEVEL, osc1);
    fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, osc2);
    fm_engine_note_on(&eng, 57, 127);
    fm_engine_render(&eng, buf, RATE / 2);
    return peak_abs(buf, RATE / 5, RATE / 2);
}

/*
 * Output makeup (#24): +6 dB at the output. Below the soft clip's knee
 * (-2.85 dBFS) it is a pure gain: this saw peaked at 5558 with the trim
 * alone (1995429) and the old mix gain, so twice that, times the mix
 * gain's 3.17 dB (#102), within the 1 LSB of rounding: 16012. Retaken with
 * the source lowpass (#299), which takes the saw's top band off and with
 * it some of the overshoot at its fall: 15900 (-0.06 dB) at 44.1 kHz's
 * weight, 0.695.
 */
TT_TEST(output_makeup_is_6_db_below_the_knee)
{
    int p = saws_peak(800, 0);
    printf("    one saw at level 800: peak %d (%.3f of full scale)\n", p, p / 32768.0);
    TT_CHECK(abs(p - 15900) <= 1);
}

/*
 * Through the knee and above it, more in is more out, and never full
 * scale: osc 1 full, osc 2 from 0 to full in steps of 100 takes one voice
 * from below the knee (0.60 of full scale) to past it (1.22 in).
 */
TT_TEST(output_soft_clip_is_monotonic_and_short_of_full_scale)
{
    int32_t osc2;
    int prev = 0, p = 0;
    for (osc2 = 0; osc2 <= 1000; osc2 += 100) {
        p = saws_peak(1000, osc2);
        TT_CHECK(p > prev);
        prev = p;
    }
    printf("    both saws full: peak %d (%.1f dBFS)\n", p, 20 * log10(p / 32768.0));
    TT_CHECK(p > 16384 && p < 32767);
}

/*
 * VCA MODE GATE (#63): the VCA follows the key, whatever envelope 2's
 * settings are (they run envelope 2 for the cutoff, pitch and mix). A held
 * note stays at its peak, though envelope 2 decays to a sustain of 0.
 */
TT_TEST(gate_mode_holds_a_note_at_full_level)
{
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 50);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, RATE * 3 / 10);
    printf("    gate, 300 ms into the note: %.4f of the peak\n",
           (double)eng.voices[0].amp_env.level / eng.voices[0].amp_env.peak);
    TT_CHECK_EQ(eng.voices[0].amp_env.level, eng.voices[0].amp_env.peak);
}

/*
 * The gate closes on PG-8X 2.0.13's time constant, about 0.6 ms (#160:
 * -20 / -40 dB in 1.4 / 2.6 ms), whatever envelope 2's release: still above
 * -40 dB (0.01 of the peak) 2.5 ms after the key comes up, under it by 3.
 */
TT_TEST(gate_mode_closes_on_pg8x_time_constant)
{
    int32_t peak, at25, at30;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_AMP_RELEASE_MS, 2000);
    fm_engine_set_param(&eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, RATE / 10);
    peak = eng.voices[0].amp_env.peak;
    fm_engine_note_off(&eng, 60);
    fm_engine_render(&eng, buf, RATE * 25 / 10000);
    at25 = eng.voices[0].amp_env.level;
    fm_engine_render(&eng, buf, RATE * 5 / 10000);
    at30 = eng.voices[0].amp_env.level;
    printf("    gate release: %.1f dB at 2.5 ms, %.1f dB at 3.0 ms\n",
           20.0 * log10((double)at25 / peak + 1e-9), 20.0 * log10((double)at30 / peak + 1e-9));
    TT_CHECK(at25 > peak / 100);
    TT_CHECK(at30 < peak / 100);
}

/*
 * With the gate, envelope 2 still runs, on its own: the cutoff that follows
 * it (filter_env_source 1) falls with envelope 2's decay while the VCA holds
 * the note at full, as the JX-8P's VCF on ENV-2 with the VCA on GATE.
 */
TT_TEST(gate_mode_runs_envelope_2_for_the_cutoff)
{
    int32_t early, late;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_FILTER_CUTOFF_CENTS, 3000);
    fm_engine_set_param(&eng, FM_PARAM_FILTER_ENV_AMOUNT_CENTS, 6000);
    fm_engine_set_param(&eng, FM_PARAM_FILTER_ENV_SOURCE, 1);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 100);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, RATE * 5 / 1000);
    early = fm_vfilter_cutoff(fm_voice_filter(&eng.voices[0]));
    fm_engine_render(&eng, buf, RATE * 6 / 10);
    late = fm_vfilter_cutoff(fm_voice_filter(&eng.voices[0]));
    printf("    gate, ENV-2 to the cutoff: %d cents at 5 ms, %d at 605 ms; VCA %.3f\n",
           (int)early, (int)late,
           (double)eng.voices[0].amp_env.level / eng.voices[0].amp_env.peak);
    TT_CHECK(early > 3000 + 4000);
    TT_CHECK(late < 3000 + 600);
    TT_CHECK_EQ(eng.voices[0].amp_env.level, eng.voices[0].amp_env.peak);
}

/* With the gate the mix envelope on envelope 2 reads it too: held at half,
 * osc2 sits at half of full depth, while the gate holds the VCA. */
TT_TEST(gate_mode_runs_envelope_2_for_the_mix)
{
    int32_t got;
    TT_CHECK_EQ(fm_engine_init(&eng, RATE, 1), FM_OK);
    fm_engine_set_param(&eng, FM_PARAM_OSC2_LEVEL, 0);
    fm_engine_set_param(&eng, FM_PARAM_OSC_MIX_ENV, 1000);
    fm_engine_set_param(&eng, FM_PARAM_OSC_MIX_ENV_SOURCE, 1);
    fm_engine_set_param(&eng, FM_PARAM_AMP_ATTACK_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_DECAY_MS, 0);
    fm_engine_set_param(&eng, FM_PARAM_AMP_SUSTAIN, 500);
    fm_engine_set_param(&eng, FM_PARAM_AMP_GATE, 1);
    fm_engine_note_on(&eng, 60, 127);
    fm_engine_render(&eng, buf, RATE / 10);
    got = eng.voices[0].osc.level[1];
    printf("    gate, mix env on envelope 2 at half: osc2 at %.4f of full\n",
           (double)got / FM_OSC_LEVEL_FULL);
    TT_CHECK(got > FM_OSC_LEVEL_FULL / 2 - FM_OSC_LEVEL_FULL / 1000 &&
             got < FM_OSC_LEVEL_FULL / 2 + FM_OSC_LEVEL_FULL / 1000);
}

static void run_engine_tests(void)
{
    TT_RUN(output_makeup_is_6_db_below_the_knee);
    TT_RUN(output_soft_clip_is_monotonic_and_short_of_full_scale);
    TT_RUN(note_on_plays_saw_at_note_pitch);
    TT_RUN(high_saw_note_has_low_aliasing);
    TT_RUN(amp_envelope_follows_adsr_settings);
    TT_RUN(amp_attack_runs_to_25_seconds);
    TT_RUN(attack_from_zero_runs_pg8x_curve);
    TT_RUN(attack_retake_runs_pg8x_curve_from_its_level);
    TT_RUN(amp_attack_is_at_least_pg8x_fastest);
    TT_RUN(amp_attack_floor_holds_on_high_keys);
    TT_RUN(gate_mode_opens_at_pg8x_fastest_attack);
    TT_RUN(amp_attack_eases_in_from_zero);
    TT_RUN(amp_dyna_sets_the_level_by_the_dynamics_curve);
    TT_RUN(mix_env_dyna_scales_the_mix_envelope_by_the_dynamics_curve);
    TT_RUN(a_saw_voice_plays_at_pg8x_level);
    TT_RUN(amp_release_falls_exponentially_with_its_time_constant);
    TT_RUN(amp_release_follows_the_key);
    TT_RUN(amp_decay_follows_the_key_below_c2);
    TT_RUN(amp_attack_follows_the_key);
    TT_RUN(gate_mode_holds_a_note_at_full_level);
    TT_RUN(gate_mode_closes_on_pg8x_time_constant);
    TT_RUN(gate_mode_runs_envelope_2_for_the_cutoff);
    TT_RUN(gate_mode_runs_envelope_2_for_the_mix);
    TT_RUN(amp_decay_heads_exponentially_to_sustain_without_undershoot);
    TT_RUN(envelope_times_ranges);
    TT_RUN(set_param_clamps_to_range_and_rejects_unknown_ids);
    TT_RUN(init_rejects_bad_arguments);
    TT_RUN(mix_gain_is_one_constant_at_init_and_at_full_vca_level);
    TT_RUN(output_shift_makes_the_output_louder_and_clamps_it);
    TT_RUN(all_notes_off_controller_releases_the_note);
    TT_RUN(block_size_does_not_change_output);
    TT_RUN(a_release_ends_on_any_sample_of_a_chunk_the_same_in_every_block_size);
    TT_RUN(extreme_settings_stay_bounded_and_release);
    TT_RUN(uninitialized_engine_is_silent_and_does_not_divide_by_zero);
    TT_RUN(raising_sustain_mid_decay_does_not_overflow);
    TT_RUN(shortening_release_mid_release_takes_effect);
    TT_RUN(raising_sustain_mid_decay_glides_instead_of_jumping);
}
