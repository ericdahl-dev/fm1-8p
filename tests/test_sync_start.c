/*
 * The first synced note on a voice (#505). A synced pair repeats with osc1, and its cycle's mean, the DC, is taken
 * off it (#139), as learned from the cycle before. A voice's first note after the engine starts or a patch loads had
 * the last sound's offset, or none, and its osc2 out of step with osc1. Now it starts with its own offset, in step.
 *
 * The reference is a note of the same tone and key on an engine that has learned the offset. How a note starts depends
 * on where osc1 is, so the reference starts from the same place. What is compared is the level and the low band: two
 * notes that sound the same can differ sample by sample.
 */
#include "../engine/fm1_8p.h"
#include "../firmware/patches.h"

#define SY_RATE 48000u
#define SY_LEN 720 /* 15 ms */
#define SY_OFF_DB 2.5 /* the old engine: up to 35 dB */

static fm_engine sy_eng, sy_ref;
static int16_t sy_buf[SY_RATE / 5 * 2];

static void sy_run(fm_engine *e, uint32_t ms)
{
    for (; ms >= 10; ms -= 10) fm_engine_render(e, sy_buf, SY_RATE / 100);
}

static int sy_load(fm_engine *e, uint32_t t)
{
    static int32_t v[FM_PARAM_COUNT];
    uint16_t id;
    patch_values(&PATCHES[t], v);
    fm_engine_controller(e, 123, 0);
    fm_engine_patch_loaded(e);
    for (id = 0; id < FM_PARAM_COUNT; id++) fm_engine_set_param(e, id, v[id]);
    return v[FM_PARAM_OSC_SYNC] != 0;
}

/* a note held 300 ms and let go until its voice is free */
static void sy_play(fm_engine *e, uint8_t key)
{
    int k;
    fm_engine_note_on(e, key, 110);
    sy_run(e, 300);
    fm_engine_note_off(e, key);
    for (k = 0; k < 400 && fm_engine_active_voices(e); k++) sy_run(e, 50);
}

/* a note's first 15 ms: its level, and its level under about 100 Hz (two one-poles), where a wrong offset is heard */
static void sy_levels(const int16_t *b, double *all, double *low)
{
    const double a = 1 - exp(-2 * 3.14159265358979 * 100 / SY_RATE);
    double x = 0, y = 0, p = 0, q = 0;
    int i;
    for (i = 0; i < SY_LEN; i++) {
        double v = b[2 * i] / 32768.0;
        p += v * v;
        x += a * (v - x);
        y += a * (x - y);
        q += y * y;
    }
    *all = 10 * log10(p / SY_LEN + 1e-10);
    *low = 10 * log10(q / SY_LEN + 1e-10);
}

/* sy_ref on tone t, its voice's offset learned on `key` and the note cut with osc1 where sy_eng's stands: at the last
 * sample before it, or `past` samples on. It gets there by playing: osc1's phase, osc2's and the cycle's sum belong together, and a phase set by hand
 * makes the fault this looks for. The LFO, the chorus and the ticks are sy_eng's. */
static void sy_reference(uint32_t t, uint8_t key, uint32_t past)
{
    uint32_t i, want = sy_eng.voices[0].osc.osc[0].phase;
    const fm_osc *o = &sy_ref.voices[0].osc.osc[0];
    fm_engine_init(&sy_ref, SY_RATE, 1);
    sy_load(&sy_ref, t);
    fm_engine_note_on(&sy_ref, key, 110);
    sy_run(&sy_ref, 600);
    for (i = 0; i < SY_RATE && want - o->phase > o->inc; i++) fm_engine_render(&sy_ref, sy_buf, 1);
    TT_CHECK(i < SY_RATE);
    if (past) fm_engine_render(&sy_ref, sy_buf, past);
    fm_engine_controller(&sy_ref, 120, 0); /* all sound off */
    sy_load(&sy_ref, t);
    sy_ref.voices[0].osc.noise = sy_eng.voices[0].osc.noise;
    sy_ref.lfo = sy_eng.lfo;
    sy_ref.chorus = sy_eng.chorus;
    sy_ref.ticks = sy_eng.ticks;
    sy_ref.tick_left = sy_eng.tick_left;
}

/* The reference's note: on the offset, the sum and DCO-2's phase its voice learned by playing this key, whatever the
 * note's start made of them, so what is under test isn't also what it is measured by. */
static void sy_reference_note(uint8_t key)
{
    fm_osc_pair *p = &sy_ref.voices[0].osc, was = *p;
    fm_engine_note_on(&sy_ref, key, 110);
    p->dc = was.dc;
    p->dc_sum = was.dc_sum;
    p->osc[1].phase = was.osc[1].phase;
    p->sync_pend = was.sync_pend;
    p->sync_after = was.sync_after;
}

/* The start of sy_eng's next note against the reference's: how far its level and its low band are off, dB, the worse of
 * the two. Its phase lies between two samples of the reference's, and an edge in the attack a sample earlier is a
 * louder one, so off is outside what those two give. A low band 25 dB under the note counts as that. */
static double sy_first_off(uint32_t t, uint8_t key)
{
    double l, b, lo[2] = {0, 0}, hi[2] = {0, 0}, x[2], worst = 0;
    uint32_t k, m;
    for (k = 0; k < 2; k++) {
        sy_reference(t, key, k);
        sy_reference_note(key);
        fm_engine_render(&sy_ref, sy_buf, SY_LEN);
        sy_levels(sy_buf, &x[0], &x[1]);
        for (m = 0; m < 2; m++) {
            if (!k || x[m] < lo[m]) lo[m] = x[m];
            if (!k || x[m] > hi[m]) hi[m] = x[m];
        }
    }
    fm_engine_note_on(&sy_eng, key, 110);
    fm_engine_render(&sy_eng, sy_buf, SY_LEN);
    sy_levels(sy_buf, &l, &b);
    x[0] = l;
    x[1] = b;
    for (m = 0; m < 2; m++) {
        double least = m ? hi[0] - 25 : -200, off;
        double a = x[m] > least ? x[m] : least, from = lo[m] > least ? lo[m] : least, to = hi[m] > least ? hi[m] : least;
        off = a > to ? a - to : a < from ? from - a : 0;
        if (off > worst) worst = off;
    }
    return worst;
}

static const uint8_t SY_KEY[] = {36, 48, 60, 72};

/* A spike whose offset moves with DCO-2's pitch sweep at the start of the note: the one a held note ends on is not the
 * start's own, so a later note is no reference. Test 4 is theirs. */
static int sy_sweeps(uint32_t t)
{
    return t == 22 || t == 24; /* F23, F25 */
}

/* 1. a fresh engine: every synced factory tone's first note */
TT_TEST(the_first_synced_note_starts_as_a_later_one)
{
    uint32_t t, i, synced = 0;
    for (t = 0; t < PATCH_COUNT; t++) {
        double worst = 0;
        for (i = 0; i < sizeof SY_KEY; i++) {
            double off;
            fm_engine_init(&sy_eng, SY_RATE, 1);
            if (!sy_load(&sy_eng, t)) break;
            off = sy_first_off(t, SY_KEY[i]);
            if (off > worst) worst = off;
        }
        if (i == 0) continue;
        synced++;
        printf("    F%u's first note in a fresh engine: %.1f dB off a later one\n", (unsigned)t + 1, worst);
        if (!sy_sweeps(t)) TT_CHECK(worst < SY_OFF_DB);
    }
    TT_CHECK_EQ(synced, 8);
}

/* 2. every synced factory tone after every other tone's note */
TT_TEST(a_synced_tones_first_note_after_any_other_tone_starts_as_a_later_one)
{
    uint32_t from, to, i;
    for (to = 0; to < PATCH_COUNT; to++) {
        double worst = 0;
        uint32_t at = 0;
        for (from = 0; from < PATCH_COUNT; from++) {
            for (i = 0; i < sizeof SY_KEY; i++) {
                double off;
                fm_engine_init(&sy_eng, SY_RATE, 1);
                sy_load(&sy_eng, from);
                sy_play(&sy_eng, 60);
                if (!sy_load(&sy_eng, to)) break;
                off = sy_first_off(to, SY_KEY[i]);
                if (off > worst) {
                    worst = off;
                    at = from;
                }
            }
            if (i == 0) break;
        }
        if (from == 0) continue;
        printf("    F%u's first note after another tone: %.1f dB off a later one (after F%u)\n", (unsigned)to + 1, worst,
               (unsigned)at + 1);
        if (!sy_sweeps(to)) TT_CHECK(worst < SY_OFF_DB);
    }
}

/* 3. the same tone, another key: osc1's cycle has another length */
TT_TEST(a_synced_note_after_another_key_starts_as_after_its_own)
{
    uint32_t t, i, k;
    for (t = 0; t < PATCH_COUNT; t++) {
        double worst = 0;
        for (i = 0; i < sizeof SY_KEY; i++) {
            for (k = 0; k < sizeof SY_KEY; k++) {
                double off;
                fm_engine_init(&sy_eng, SY_RATE, 1);
                if (!sy_load(&sy_eng, t)) break;
                sy_play(&sy_eng, SY_KEY[k]);
                sy_load(&sy_eng, t); /* the envelopes from 0, as the reference's */
                off = sy_first_off(t, SY_KEY[i]);
                if (off > worst) worst = off;
            }
            if (k == 0) break;
        }
        if (i == 0) continue;
        printf("    F%u's note after another key: %.1f dB off one after its own\n", (unsigned)t + 1, worst);
        if (!sy_sweeps(t)) TT_CHECK(worst < SY_OFF_DB);
    }
}

/* 4. the swept tones after any other tone: the offset the note starts on is near the mean of its own first whole
 * cycle, which is the offset the pair has after it. Not closer than this: at key 36 that cycle takes 15 ms, and the
 * sweep moves on within it. The old engine: up to 0.66. */
TT_TEST(a_swept_synced_tones_first_note_starts_near_its_first_cycles_own_offset)
{
    uint32_t from, to, i, k, was, wraps, swept = 0;
    fm_osc_pair *p = &sy_eng.voices[0].osc;
    for (to = 0; to < PATCH_COUNT; to++) {
        double worst = 0;
        if (!sy_sweeps(to)) continue;
        swept++;
        for (from = 0; from < PATCH_COUNT; from++) {
            for (i = 0; i < sizeof SY_KEY; i++) {
                double at, off;
                fm_engine_init(&sy_eng, SY_RATE, 1);
                sy_load(&sy_eng, from);
                sy_play(&sy_eng, 60);
                sy_load(&sy_eng, to);
                fm_engine_note_on(&sy_eng, SY_KEY[i], 110);
                at = p->dc / 16777216.0;
                for (k = wraps = 0; k < SY_RATE && wraps < 2; k++) {
                    was = p->osc[0].phase;
                    fm_engine_render(&sy_eng, sy_buf, 1);
                    wraps += p->osc[0].phase < was;
                }
                off = fabs(p->dc / 16777216.0 - at);
                if (off > worst) worst = off;
            }
        }
        printf("    F%u's offset at its first note: %.3f of a wave's peak off its first cycle's\n", (unsigned)to + 1, worst);
        TT_CHECK(worst < 0.25);
    }
    TT_CHECK_EQ(swept, 2);
}

/* 5. a synced note's start is the same samples in chunks and a frame at a time: with a mix envelope the chunks go
 * through fm_osc_pair_render_glide, single frames through fm_osc_pair_next */
TT_TEST(a_first_synced_note_is_the_same_in_chunks_and_by_the_frame)
{
    uint32_t t, i, k;
    for (t = 0; t < PATCH_COUNT; t++) {
        for (k = 0; k < 2; k++) {
            fm_engine *e = k ? &sy_ref : &sy_eng;
            fm_engine_init(e, SY_RATE, 1);
            sy_load(e, 9); /* ORGAN 2: a mix envelope, no sync */
            sy_play(e, 60);
        }
        if (!sy_load(&sy_eng, t)) continue;
        sy_load(&sy_ref, t);
        fm_engine_note_on(&sy_eng, 41, 110);
        fm_engine_note_on(&sy_ref, 41, 110);
        fm_engine_render(&sy_eng, sy_buf, 4800);
        for (i = 0; i < 4800; i++) {
            int16_t one[2];
            fm_engine_render(&sy_ref, one, 1);
            if (one[0] != sy_buf[2 * i] || one[1] != sy_buf[2 * i + 1]) break;
        }
        TT_CHECK_EQ(i, 4800);
    }
}

/* 6. a pair that has settled, stopped anywhere in its cycle and started again: its offset after osc1's next wrap is
 * as good as if nothing had been done, to about a sample's share of the cycle (key 84: 46 samples). Every pair of
 * waves, with the ring and with cross-mod, over the keys */
TT_TEST(starting_a_settled_synced_pair_leaves_its_offset)
{
    static const uint8_t key[] = {36, 48, 60, 84};
    static const char *const mode[] = {"plain", "ring", "cross-mod"};
    uint32_t w0, w1, m, k, i, n;
    for (m = 0; m < 3; m++) {
        double worst = 0;
        uint32_t at0 = 0, at1 = 0, atk = 0;
        for (w0 = 0; w0 < FM_WAVE_COUNT; w0++) {
            for (w1 = 0; w1 < FM_WAVE_COUNT; w1++) {
                for (k = 0; k < sizeof key; k++) {
                    fm_osc_pair p;
                    double off[2] = {0, 0};
                    uint32_t runs = 40;
                    memset(&p, 0, sizeof p);
                    fm_osc_pair_reset(&p, 1234);
                    fm_osc_pair_set_wave(&p, 0, (uint8_t)w0);
                    fm_osc_pair_set_wave(&p, 1, (uint8_t)w1);
                    fm_osc_pair_set_level(&p, 0, FM_OSC_LEVEL_FULL);
                    fm_osc_pair_set_level(&p, 1, FM_OSC_LEVEL_FULL);
                    fm_osc_pair_set_tune(&p, 1, 1900, (int32_t)key[k] << 16, SY_RATE);
                    fm_osc_pair_set_ring(&p, m == 1);
                    fm_osc_pair_set_xmod(&p, m == 2 ? 1 << 30 : 0);
                    fm_osc_pair_set_sync(&p, 1);
                    fm_osc_pair_set_pitch(&p, (int32_t)key[k] << 16, SY_RATE);
                    for (i = 0; i < SY_RATE; i++) fm_osc_pair_next(&p);
                    for (n = 0; n < runs; n++) {
                        fm_osc_pair q[2];
                        uint32_t j, was;
                        for (i = 0; i < 977; i++) fm_osc_pair_next(&p);
                        q[0] = q[1] = p;
                        fm_osc_pair_sync_start(&q[1]);
                        for (j = 0; j < 2; j++) {
                            for (i = 0; i < SY_RATE; i++) {
                                was = q[j].osc[0].phase;
                                fm_osc_pair_next(&q[j]);
                                if (q[j].osc[0].phase < was) break;
                            }
                            off[j] += fabs(q[j].dc / 16777216.0 - (w0 == FM_WAVE_NOISE || w1 == FM_WAVE_NOISE ?
                                                                       0 : p.dc / 16777216.0));
                        }
                    }
                    off[0] = (off[1] - off[0]) / runs; /* the harm done, on average */
                    if (off[0] > worst) {
                        worst = off[0];
                        at0 = w0;
                        at1 = w1;
                        atk = key[k];
                    }
                }
            }
        }
        printf("    %s: the offset moves by %.4f of a wave's peak at worst (waves %u and %u, key %u)\n", mode[m], worst,
               (unsigned)at0, (unsigned)at1, (unsigned)atk);
        TT_CHECK(worst < 0.015);
    }
}

/* 7. cross-mod and sync, no offset learned or one far off: the pair starts on the offset it would settle on, and stays
 * there over the wraps after it, which takes DCO-2 where the bend has put it */
TT_TEST(a_far_off_offset_with_cross_mod_is_replaced)
{
    uint32_t k, i;
    for (k = 0; k < 40; k++) {
        fm_osc_pair p, q;
        double settled, off = 0;
        memset(&p, 0, sizeof p);
        fm_osc_pair_reset(&p, 1);
        fm_osc_pair_set_level(&p, 0, FM_OSC_LEVEL_FULL);
        fm_osc_pair_set_level(&p, 1, FM_OSC_LEVEL_FULL);
        fm_osc_pair_set_tune(&p, 1, 1900, 48 << 16, SY_RATE);
        fm_osc_pair_set_xmod(&p, 1 << 29);
        fm_osc_pair_set_sync(&p, 1);
        fm_osc_pair_set_pitch(&p, 48 << 16, SY_RATE);
        for (i = 0; i < SY_RATE + k * 977; i++) fm_osc_pair_next(&p);
        settled = p.dc / 16777216.0;
        q = p;
        q.dc += 3 << 23; /* 1.5 */
        q.dc_sum = 0;
        q.osc[1].phase += 0x60000000u;
        fm_osc_pair_sync_start(&q);
        for (i = 0; i < 1000; i++) {
            double d = fabs(q.dc / 16777216.0 - settled);
            if (d > off) off = d;
            fm_osc_pair_next(&q);
        }
        TT_CHECK(off < 0.02);
    }
}

static void run_sync_start_tests(void)
{
    TT_RUN(the_first_synced_note_starts_as_a_later_one);
    TT_RUN(a_synced_tones_first_note_after_any_other_tone_starts_as_a_later_one);
    TT_RUN(a_synced_note_after_another_key_starts_as_after_its_own);
    TT_RUN(a_swept_synced_tones_first_note_starts_near_its_first_cycles_own_offset);
    TT_RUN(starting_a_settled_synced_pair_leaves_its_offset);
    TT_RUN(a_far_off_offset_with_cross_mod_is_replaced);
    TT_RUN(a_first_synced_note_is_the_same_in_chunks_and_by_the_frame);
}
