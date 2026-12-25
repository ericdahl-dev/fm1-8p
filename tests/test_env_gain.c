/*
 * fm_env_gain_add (engine/env.h): the amp envelope over a run of samples, a straight segment at a time.
 * It must be the per-sample loop it replaces in engine/voice.c, sample for sample and state for state:
 *     mix[i] += (int32_t)(((int64_t)x[i] * fm_env_step(e)) >> 30);
 * Checked against that loop over random settings, velocities, notes, run lengths and key-up times.
 */
#include "../engine/env.h"

#define EG_MAX 700u

static uint32_t eg_seed;

static uint32_t eg_rand(void)
{
    eg_seed = eg_seed * 1664525u + 1013904223u;
    return eg_seed >> 8;
}

/* the loop fm_env_gain_add replaces */
static void eg_reference(fm_env *e, int32_t *mix, const int32_t *x, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        mix[i] += (int32_t)(((int64_t)x[i] * fm_env_step(e)) >> 30);
}

/* times from a few samples to a few seconds, short ones as likely as long ones */
static uint32_t eg_time(void)
{
    return (eg_rand() % 4u == 0u) ? eg_rand() % 4u : 1u + eg_rand() % (1u << (1u + eg_rand() % 17u));
}

/* One note through both: runs of random length, a key-up (and now and then a new key-down) between runs.
 * Adds the samples compared to `total`; `segs_crossed` counts runs that started inside a segment and ran past it. */
static void eg_note(uint32_t seed, uint32_t *total, uint32_t *segs_crossed, uint32_t *idle_seen)
{
    static int32_t x[EG_MAX], want[EG_MAX + 2], got[EG_MAX + 2];
    fm_env_settings set;
    fm_env a, b;
    uint32_t runs, r, i;
    eg_seed = seed;
    set.attack_samples = eg_time();
    set.decay_samples = eg_time();
    set.release_samples = eg_time();
    set.sustain = (int32_t)(eg_rand() % ((1u << 30) + 1u));
    set.key_follow = (int32_t)(eg_rand() % 1001u);
    set.attack_min = eg_rand() % 3u ? 0u : eg_rand() % 200u;
    fm_env_init(&a, &set);
    if (eg_rand() % 2u) fm_env_set_floor(&a, FM_ENV_FLOOR + (int32_t)(eg_rand() % 100000u));
    a.peak = (int32_t)(1u + eg_rand() % (1u << 30));
    fm_env_key(&a, (uint8_t)(eg_rand() % 128u));
    fm_env_gate_on(&a);
    b = a;
    runs = 2u + eg_rand() % 30u;
    for (r = 0; r < runs; r++) {
        uint32_t n = eg_rand() % 5u == 0u ? eg_rand() % 4u : eg_rand() % (EG_MAX + 1u);
        uint32_t seg_before = a.seg;
        for (i = 0; i < EG_MAX; i++) /* Q8.24 within the filter's hold, +-8.0 */
            x[i] = (int32_t)(eg_rand() << 8) >> (eg_rand() % 5u ? 4 : 0);
        for (i = 0; i < EG_MAX + 2; i++)
            want[i] = got[i] = (int32_t)(eg_rand() << 6) >> 6;
        eg_reference(&a, want + 1, x, n);
        fm_env_gain_add(&b, got + 1, x, n);
        TT_CHECK_EQ(memcmp(want, got, sizeof want), 0); /* the samples, and none beyond the run */
        TT_CHECK_EQ(memcmp(&a, &b, sizeof a), 0);       /* the whole envelope: level, step, seg, stage... */
        if (seg_before && n > seg_before) (*segs_crossed)++;
        if (a.stage == FM_ENV_IDLE) (*idle_seen)++;
        *total += n;
        if (eg_rand() % 6u == 0u) { fm_env_gate_off(&a); fm_env_gate_off(&b); }
        if (eg_rand() % 12u == 0u) { fm_env_gate_on(&a); fm_env_gate_on(&b); }
        if (eg_rand() % 16u == 0u) { /* a setting moves under the note */
            set.release_samples = eg_time();
            set.sustain = (int32_t)(eg_rand() % ((1u << 30) + 1u));
            fm_env_retime(&a);
            fm_env_retime(&b);
        }
    }
}

TT_TEST(env_gain_add_is_the_per_sample_loop_over_random_notes)
{
    uint32_t crossed = 0, idle = 0, total = 0, s;
    for (s = 1; s <= 3000u; s++)
        eg_note(s * 2654435761u, &total, &crossed, &idle);
    /* the test reaches what it is for: runs over segment ends, and envelopes that ran out to idle */
    TT_CHECK(total > 1000000u);
    TT_CHECK(crossed > 1000u);
    TT_CHECK(idle > 100u);
}

TT_TEST(env_gain_add_of_no_samples_changes_nothing)
{
    fm_env_settings set = { 100u, 100u, 100u, 1 << 29, 0, 0u };
    fm_env a, b;
    int32_t x = 1 << 24, mix = 12345;
    fm_env_init(&a, &set);
    fm_env_gate_on(&a);
    b = a;
    fm_env_gain_add(&b, &mix, &x, 0u);
    TT_CHECK_EQ(mix, 12345);
    TT_CHECK_EQ(memcmp(&a, &b, sizeof a), 0);
}

/*
 * fm_env_release_plays against the count taken a sample at a time: fm_env_next on a copy until the stage goes
 * idle. Random releases, most of them short (segments of a few samples, where the chunk crosses many), with key
 * follow and a raised floor, asked at every stretch from 1 to 70 samples and at random points of the release.
 * The envelope asked is not changed. The run must reach the edges the count turns on: a segment that ends one
 * and two samples before the stretch does, a landing on the stretch's last sample and on its last but one, in
 * the envelope's first segment and in a later one.
 */
TT_TEST(env_release_plays_counts_to_the_landing_sample)
{
    uint32_t t, n, asked = 0, ended = 0, on_last = 0, on_last_but_one = 0, seg_n1 = 0, seg_n2 = 0;
    uint32_t later_last = 0, later_last_but_one = 0;
    int same = 1;
    eg_seed = 777u;
    for (t = 0; t < 40000u; t++) {
        fm_env_settings set;
        fm_env e;
        uint32_t k, steps;
        set.attack_samples = eg_rand() % 40u;
        set.decay_samples = eg_rand() % 400u;
        set.release_samples = eg_rand() % 3u ? 1u + eg_rand() % 300u : eg_time();
        set.sustain = (int32_t)(eg_rand() % ((1u << 30) + 1u));
        set.key_follow = eg_rand() % 2u ? 0 : (int32_t)(eg_rand() % 1001u);
        set.attack_min = 0u;
        fm_env_init(&e, &set);
        if (eg_rand() % 2u) fm_env_set_floor(&e, FM_ENV_FLOOR + (int32_t)(eg_rand() % 2000000u));
        e.peak = (int32_t)(1u + eg_rand() % (1u << 30));
        fm_env_key(&e, (uint8_t)(eg_rand() % 128u));
        fm_env_gate_on(&e);
        for (k = eg_rand() % 300u; k; k--) fm_env_next(&e);
        fm_env_gate_off(&e);
        steps = eg_rand() % 4u ? eg_rand() % 40u : eg_rand() % 3000u; /* into the release */
        for (k = 0; k < steps && e.stage == FM_ENV_RELEASE; k++) fm_env_next(&e);
        if (e.stage != FM_ENV_RELEASE) continue;
        for (n = 1; n <= 70u; n++) {
            fm_env c = e, before = e;
            uint32_t want = 0, got, first_seg = e.seg;
            while (want < n && c.stage != FM_ENV_IDLE) { fm_env_next(&c); want++; }
            got = fm_env_release_plays(&e, n);
            same &= got == want && memcmp(&e, &before, sizeof e) == 0;
            asked++;
            seg_n1 += first_seg + 1u == n;
            seg_n2 += first_seg + 2u == n;
            if (c.stage == FM_ENV_IDLE) {
                ended++;
                on_last += want == n;
                on_last_but_one += want + 1u == n;
                later_last += want == n && first_seg + 1u < n;          /* past the first segment's own end */
                later_last_but_one += want + 1u == n && first_seg + 2u < n;
            }
        }
    }
    TT_CHECK(same);
    TT_CHECK(asked > 1000000u);
    TT_CHECK(ended > 100000u);
    TT_CHECK(seg_n1 > 10000u && seg_n2 > 10000u);
    TT_CHECK(on_last > 1000u && on_last_but_one > 1000u);
    TT_CHECK(later_last > 1000u && later_last_but_one > 1000u);
}

static void run_env_gain_tests(void)
{
    TT_RUN(env_gain_add_is_the_per_sample_loop_over_random_notes);
    TT_RUN(env_gain_add_of_no_samples_changes_nothing);
    TT_RUN(env_release_plays_counts_to_the_landing_sample);
}
