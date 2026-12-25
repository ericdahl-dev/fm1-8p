/*
 * A patch load and the voices' filters (#504). A voice that is not sounding
 * keeps its filter's state: the filter runs only while the voice does. After
 * a load that state is the last patch's, and it must not drain into the new
 * patch's first note, a thump that could be louder than the note.
 *
 * Tests 1 and 2 read it with a new patch that has both oscillators at 0: on
 * a fresh engine its note is exact silence, so whatever sounds is the last
 * patch's.
 */
#include "../engine/fm1_8p.h"
#include "../firmware/patches.h"

#define LF_RATE 48000u
#define LF_MS(ms) (LF_RATE / 1000u * (ms))

static fm_engine lf_eng;
static int16_t lf_buf[LF_MS(200) * 2];
static int16_t lf_take[2][LF_MS(200) * 2]; /* tests 3 and 4: the two runs compared */

static void lf_run(uint32_t ms)
{
    while (ms) {
        uint32_t k = ms < 200 ? ms : 200;
        fm_engine_render(&lf_eng, lf_buf, LF_MS(k));
        ms -= k;
    }
}

static void lf_set(uint16_t id, int32_t v)
{
    TT_CHECK_EQ(fm_engine_set_param(&lf_eng, id, v), FM_OK);
}

/* The last patch: a saw through a low, resonant filter, its amp gone `release_ms` after key-up, so the
 * filter is still full when the voice stops. Its note held 300 ms */
static void lf_old_patch_note(uint8_t voices, int unison, int32_t highpass, int32_t release_ms)
{
    TT_CHECK_EQ(fm_engine_init(&lf_eng, LF_RATE, voices), FM_OK);
    if (unison) lf_set(FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    lf_set(FM_PARAM_OSC2_LEVEL, 0);
    lf_set(FM_PARAM_AMP_ATTACK_MS, 1);
    lf_set(FM_PARAM_AMP_SUSTAIN, 1000);
    lf_set(FM_PARAM_AMP_RELEASE_MS, release_ms);
    lf_set(FM_PARAM_FILTER_CUTOFF_CENTS, 6000);
    lf_set(FM_PARAM_FILTER_RESONANCE, 700);
    lf_set(FM_PARAM_HIGHPASS_STEP, highpass);
    fm_engine_note_on(&lf_eng, 48, 127);
    lf_run(300);
    TT_CHECK(peak_abs(lf_buf, 0, LF_MS(100)) > 1000);
}

/* a load as firmware/play.c makes it, all but the new params */
static void lf_load(void)
{
    fm_engine_controller(&lf_eng, 123, 0);
    fm_engine_patch_loaded(&lf_eng);
}

/* the new patch's params, its oscillators at 0; then its first note: that note's peak, or
 * under 0 if it did not start from silence */
static int32_t lf_silent_patch_note(uint8_t note)
{
    lf_set(FM_PARAM_OSC1_LEVEL, 0);
    lf_run(500);
    if (fm_engine_active_voices(&lf_eng) != 0) return -1;
    if (peak_abs(lf_buf, 0, LF_MS(100)) != 0) return -2;
    fm_engine_note_on(&lf_eng, note, 127);
    fm_engine_render(&lf_eng, lf_buf, LF_MS(200));
    return peak_abs(lf_buf, 0, LF_MS(200));
}

/* 1. a voice idle at the load: the next note has nothing of the last patch, poly and unison, at every
 * highpass step (the highpass has a state of its own) */
TT_TEST(a_patch_load_leaves_nothing_in_an_idle_voices_filter)
{
    int unison;
    int32_t hp;
    for (unison = 0; unison < 2; unison++)
        for (hp = 0; hp < FM_FILTER_HIGHPASS_STEPS; hp++) {
            int32_t peak;
            lf_old_patch_note(unison ? 4 : 1, unison, hp, 1);
            fm_engine_note_off(&lf_eng, 48);
            lf_run(200);
            TT_CHECK_EQ(fm_engine_active_voices(&lf_eng), 0);
            lf_load();
            peak = lf_silent_patch_note(unison ? 50 : 48);
            if (peak) printf("    %s, highpass %d: %d of the last patch in the first note\n", unison ? "unison" : "poly", (int)hp, (int)peak);
            TT_CHECK_EQ(peak, 0);
        }
}

/* 2. a voice still sounding at the load, idle by its next note: that note has nothing of it either */
TT_TEST(a_patch_load_leaves_nothing_in_a_voice_that_goes_idle_after_it)
{
    int unison;
    int32_t hp;
    for (unison = 0; unison < 2; unison++)
        for (hp = 0; hp < FM_FILTER_HIGHPASS_STEPS; hp++) {
            int32_t peak;
            lf_old_patch_note(unison ? 4 : 1, unison, hp, 20);
            lf_load();
            TT_CHECK_EQ(fm_engine_active_voices(&lf_eng), unison ? 4 : 1);
            lf_run(200);
            TT_CHECK_EQ(fm_engine_active_voices(&lf_eng), 0);
            peak = lf_silent_patch_note(unison ? 50 : 48);
            if (peak) printf("    %s, highpass %d: %d of the last patch in the first note\n", unison ? "unison" : "poly", (int)hp, (int)peak);
            TT_CHECK_EQ(peak, 0);
        }
}

/* The last patch's note let go and, 50 ms into a 2 s release, the load (`marked` 0: its all notes off
 * alone). `note` struck 50 ms later, if not 0. The 200 ms from the load go to lf_take[marked] */
static void lf_ringing(int marked, int unison, uint8_t note)
{
    lf_old_patch_note(unison ? 4 : 1, unison, 1, 2000);
    fm_engine_note_off(&lf_eng, 48);
    lf_run(50);
    TT_CHECK_EQ(fm_engine_active_voices(&lf_eng), unison ? 4 : 1);
    if (marked) lf_load();
    else fm_engine_controller(&lf_eng, 123, 0);
    fm_engine_render(&lf_eng, lf_take[marked], LF_MS(50));
    if (note) fm_engine_note_on(&lf_eng, note, 127);
    fm_engine_render(&lf_eng, lf_take[marked] + LF_MS(50) * 2, LF_MS(150));
}

/* 3. a voice still sounding keeps its filter's state (dropping it would click): its tail is the same to
 * the bit with the load and without, and so is a note that takes the voice while it sounds, the same
 * key or another. Poly and unison */
TT_TEST(a_patch_load_does_not_touch_a_sounding_voices_filter)
{
    static const uint8_t notes[3] = {0, 48, 55}; /* none, the same key, another */
    int unison, k;
    for (unison = 0; unison < 2; unison++)
        for (k = 0; k < 3; k++) {
            uint32_t i, differ = 0;
            lf_ringing(0, unison, notes[k]);
            lf_ringing(1, unison, notes[k]);
            for (i = 0; i < LF_MS(200) * 2; i++) differ += lf_take[0][i] != lf_take[1][i];
            if (differ) printf("    %s, note %d: %u samples differ\n", unison ? "unison" : "poly", notes[k], (unsigned)differ);
            TT_CHECK(peak_abs(lf_take[1], 0, LF_MS(50)) > 1000);
            TT_CHECK_EQ(differ, 0u);
        }
}

/* every param of factory tone t that changes, in unison if `unison`: as play.c's apply_params */
static void lf_tone(fm_engine *e, uint32_t t, int unison)
{
    static int32_t v[FM_PARAM_COUNT];
    uint16_t id;
    patch_values(&PATCHES[t], v);
    if (unison) v[FM_PARAM_VOICE_MODE] = FM_VOICE_MODE_UNISON;
    for (id = 0; id < FM_PARAM_COUNT; id++)
        if (fm_engine_get_param(e, id) != v[id]) fm_engine_set_param(e, id, v[id]);
}

/* Tone `from`'s note, let go (`idle`: and its voice stopped); all notes off, then tone `to`'s params and
 * fm_engine_patch_loaded, the call first or the params first; 100 ms, a note, let go, and another */
static void lf_order(int params_first, uint32_t from, uint32_t to, int idle, int was_unison, int unison)
{
    int16_t *out = lf_take[params_first];
    fm_engine_init(&lf_eng, LF_RATE, 4);
    lf_tone(&lf_eng, from, was_unison);
    fm_engine_note_on(&lf_eng, 48, 100);
    lf_run(300);
    fm_engine_note_off(&lf_eng, 48);
    if (idle) {
        lf_set(FM_PARAM_AMP_GATE, 0);
        lf_set(FM_PARAM_AMP_RELEASE_MS, 1);
        lf_run(100);
    }
    fm_engine_controller(&lf_eng, 123, 0);
    if (params_first) lf_tone(&lf_eng, to, unison);
    fm_engine_patch_loaded(&lf_eng);
    if (!params_first) lf_tone(&lf_eng, to, unison);
    fm_engine_render(&lf_eng, out, LF_MS(50));
    fm_engine_note_on(&lf_eng, 48, 100);
    fm_engine_render(&lf_eng, out + LF_MS(50) * 2, LF_MS(80));
    fm_engine_note_off(&lf_eng, 48);
    fm_engine_note_on(&lf_eng, 55, 100);
    fm_engine_render(&lf_eng, out + LF_MS(130) * 2, LF_MS(70));
}

/* 4. fm_engine_patch_loaded before the new params or after them, no render between: the same bytes, each
 * factory tone after the one before it, idle and sounding voices, in and out of unison */
TT_TEST(a_patch_loads_call_and_its_params_come_in_either_order)
{
    uint32_t t, i, total = 0;
    int idle, mode;
    for (t = 0; t < PATCH_COUNT; t++)
        for (idle = 0; idle < 2; idle++)
            for (mode = 0; mode < 4; mode++) {
                uint32_t differ = 0, first = 0;
                lf_order(0, t, (t + 1) % PATCH_COUNT, idle, mode & 1, mode >> 1);
                lf_order(1, t, (t + 1) % PATCH_COUNT, idle, mode & 1, mode >> 1);
                for (i = 0; i < LF_MS(200) * 2; i++)
                    if (lf_take[0][i] != lf_take[1][i] && !differ++) first = i / 2;
                if (differ)
                    printf("    tone %u, %s, unison %d to %d: %u samples differ, from %u\n", (unsigned)t + 1,
                           idle ? "idle" : "sounding", mode & 1, mode >> 1, (unsigned)differ, (unsigned)first);
                total += differ;
            }
    TT_CHECK_EQ(total, 0u);
}

/* 5. every factory tone after every other, 32 x 32: the new tone's first note against the same note on a fresh
 * engine. The old tone's note is over, ringing or held at the load; the new one, the same key, comes 100 ms after
 * it, when the settings' glide (#146) is all but done (a note struck during it: #509). One key and velocity, poly.
 *
 * How a note starts depends on where its oscillators are, and they run on through a load. So the fresh engine gets
 * the loaded one's: the oscillators' phases, the noise, the LFO and the chorus. What is left to tell them apart is
 * what the load let through. A start is loud if its first 15 ms peak over 3 dB above the fresh engine's and within
 * 25 dB of the note. The sync offset a pair keeps from its last note is #505's: at 0 here.
 *
 * After a voice that fell silent before the note, none may be loud (#504). On a voice that still sounds, which a
 * load leaves alone, some are (#509): each is gone with all sound off at the load, and there may be no more of them
 * than today. */
#define LF_START LF_MS(15)
#define LF_LOUD_SOUNDING 590 /* 581 today, of the 2 x 1024 with the old note ringing or held */
#ifndef LF_SHOW
#define LF_SHOW 0 /* 1 prints the counts on a pass too */
#endif
static fm_engine lf_old;   /* lf_eng with the old tone's note, before the load; copied back to lf_eng, never played:
                            * the voices point into the engine they were set up in */
static fm_engine lf_fresh; /* the reference */

static double lf_db(uint32_t frames) { return 20.0 * log10(peak_abs(lf_buf, 0, frames) / 32768.0 + 1e-6); }

static void lf_until_idle(void)
{
    int k;
    for (k = 0; k < 600 && fm_engine_active_voices(&lf_eng); k++) lf_run(50);
}

/* The start of tone `to`'s first note after lf_old, in dB over the fresh engine's (*start: in dBFS). `cut`: all
 * sound off at the load. *silent: no voice sounded when the note came */
static double lf_first_start(uint32_t to, int cut, double *start, int *silent)
{
    int i;
    lf_eng = lf_old;
    fm_engine_controller(&lf_eng, 123, 0);
    if (cut) fm_engine_controller(&lf_eng, 120, 0);
    fm_engine_patch_loaded(&lf_eng);
    lf_tone(&lf_eng, to, 0);
    lf_run(100);
    *silent = fm_engine_active_voices(&lf_eng) == 0;

    fm_engine_init(&lf_fresh, LF_RATE, 4);
    lf_tone(&lf_fresh, to, 0);
    fm_engine_render(&lf_fresh, lf_buf, LF_MS(100));
    lf_fresh.lfo = lf_eng.lfo;
    lf_fresh.chorus = lf_eng.chorus;
    for (i = 0; i < 4; i++) {
        fm_osc_pair *was = &lf_eng.voices[i].osc, *now = &lf_fresh.voices[i].osc;
        was->dc = 0; /* #505 */
        was->dc_sum = 0;
        now->osc[0].phase = was->osc[0].phase;
        now->osc[1].phase = was->osc[1].phase;
        now->noise = was->noise;
    }
    fm_engine_note_on(&lf_eng, 48, 110);
    fm_engine_note_on(&lf_fresh, 48, 110);
    fm_engine_render(&lf_eng, lf_buf, LF_START);
    *start = lf_db(LF_START);
    fm_engine_render(&lf_fresh, lf_buf, LF_START);
    return *start - lf_db(LF_START);
}

TT_TEST(a_factory_tones_first_note_starts_as_on_a_fresh_engine_after_any_other)
{
    static const char *const was[3] = {"over", "ringing", "held"};
    static double note[PATCH_COUNT];
    int bad = 0, sounding = 0, after_silence = 0, state;
    uint32_t from, to, k;
    for (to = 0; to < PATCH_COUNT; to++) { /* each tone's note, its loudest in 1 s */
        note[to] = -120;
        fm_engine_init(&lf_eng, LF_RATE, 4);
        lf_tone(&lf_eng, to, 0);
        lf_run(100);
        fm_engine_note_on(&lf_eng, 48, 110);
        for (k = 0; k < 5; k++) {
            lf_run(200);
            if (lf_db(LF_MS(200)) > note[to]) note[to] = lf_db(LF_MS(200));
        }
    }
    for (state = 0; state < 3; state++)
        for (from = 0; from < PATCH_COUNT; from++) {
            fm_engine_init(&lf_eng, LF_RATE, 4);
            lf_tone(&lf_eng, from, 0);
            fm_engine_note_on(&lf_eng, 48, 110);
            lf_run(1000);
            if (state < 2) fm_engine_note_off(&lf_eng, 48);
            if (state < 2) lf_run(50);
            if (state == 0) {
                lf_until_idle();
                TT_CHECK_EQ(fm_engine_active_voices(&lf_eng), 0);
            }
            lf_old = lf_eng;
            for (to = 0; to < PATCH_COUNT; to++) {
                double start, cut_start, over;
                int silent, cut_silent;
                over = lf_first_start(to, 0, &start, &silent);
                after_silence += silent;
                if (over <= 3 || start <= note[to] - 25) continue;
                if (!silent && lf_first_start(to, 1, &cut_start, &cut_silent) <= 3) sounding++;
                else if (bad++ < 8)
                    printf("    F%u's note %s, then F%u: starts at %.1f dBFS, %.1f dB over a fresh engine's, the note %.1f\n",
                           (unsigned)from + 1, was[state], (unsigned)to + 1, start, over, note[to]);
            }
        }
    if (bad || sounding > LF_LOUD_SOUNDING || LF_SHOW)
        printf("    loud starts: %d, and %d on a sounding voice; %d notes after a silent voice\n", bad, sounding, after_silence);
    TT_CHECK_EQ(bad, 0);
    TT_CHECK(sounding <= LF_LOUD_SOUNDING);
    TT_CHECK(after_silence >= 1024); /* the old note over, at least */
}

static void run_load_filter_tests(void)
{
    TT_RUN(a_patch_load_leaves_nothing_in_an_idle_voices_filter);
    TT_RUN(a_patch_load_leaves_nothing_in_a_voice_that_goes_idle_after_it);
    TT_RUN(a_patch_load_does_not_touch_a_sounding_voices_filter);
    TT_RUN(a_patch_loads_call_and_its_params_come_in_either_order);
    TT_RUN(a_factory_tones_first_note_starts_as_on_a_fresh_engine_after_any_other);
}
