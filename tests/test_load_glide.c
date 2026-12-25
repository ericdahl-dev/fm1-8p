/*
 * A patch load and the settings' glide (#146, #509). After fm_engine_patch_loaded with no voice sounding there is
 * nothing to click, so the gliding settings are at the new patch's own values from its first note's first sample,
 * not on the way from the last patch's, or from the power-on values in a fresh engine. With a voice sounding they
 * glide. A param set without the call glides as before (tests/test_glide.c).
 *
 * The reference is the same tone with setting_glide off, whose settings act at once: the notes are the same bytes.
 */
#include "../engine/fm1_8p.h"
#include "../firmware/patches.h"

#define LG_RATE 48000u
#define LG_MS(ms) (LG_RATE / 1000u * (ms))
#define LG_LEN LG_MS(50)

enum { LG_NO_CALL, LG_CALL_FIRST, LG_CALL_LAST };

static fm_engine lg_eng;
static int16_t lg_buf[2][LG_LEN * 2];

/* a factory tone's params, the glide on or off, and where the load's call comes */
static void lg_load(uint32_t t, int glide, int call)
{
    static int32_t v[FM_PARAM_COUNT];
    uint16_t id;
    patch_values(&PATCHES[t], v);
    v[FM_PARAM_SETTING_GLIDE] = glide;
    if (call == LG_CALL_FIRST) fm_engine_patch_loaded(&lg_eng);
    for (id = 0; id < FM_PARAM_COUNT; id++)
        fm_engine_set_param(&lg_eng, id, v[id]);
    if (call == LG_CALL_LAST) fm_engine_patch_loaded(&lg_eng);
}

/* a fresh engine, tone t loaded, `wait` frames rendered, then its first note into lg_buf[n] */
static void lg_first_note(uint32_t t, int unison, uint32_t wait, int glide, int call, int n)
{
    fm_engine_init(&lg_eng, LG_RATE, 4);
    lg_load(t, glide, call);
    if (unison) fm_engine_set_param(&lg_eng, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
    fm_engine_render(&lg_eng, lg_buf[n], wait);
    fm_engine_note_on(&lg_eng, 60, 100);
    fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
}

/* 1. a fresh engine, a tone loaded, its first note at once or 5 ms on (the FM-1 renders all the time): as with the
 * glide off, the call before the params or after them, poly and unison. Without the call the note starts on the way
 * from the power-on values, as PG-8X's renders do */
TT_TEST(the_first_note_after_a_load_starts_at_the_patchs_own_settings)
{
    uint32_t t, w, gliding = 0;
    int unison, call;
    for (unison = 0; unison < 2; unison++)
        for (w = 0; w < 2; w++)
            for (t = 0; t < PATCH_COUNT; t++) {
                lg_first_note(t, unison, w * LG_MS(5), 0, LG_CALL_FIRST, 0);
                for (call = LG_NO_CALL; call <= LG_CALL_LAST; call++) {
                    int same;
                    lg_first_note(t, unison, w * LG_MS(5), 1, call, 1);
                    same = memcmp(lg_buf[0], lg_buf[1], sizeof lg_buf[0]) == 0;
                    if (call == LG_NO_CALL) gliding += !same;
                    else {
                        if (!same)
                            printf("    F%u%s, the call %s the params, %u ms on: its first note still glides\n",
                                   (unsigned)t + 1, unison ? " unison" : "",
                                   call == LG_CALL_FIRST ? "before" : "after", (unsigned)w * 5);
                        TT_CHECK(same);
                    }
                }
            }
    TT_CHECK_EQ(gliding, 4 * PATCH_COUNT);
}

/* 2. the last patch's note over, then a load and a note at once: as with the glide off. Every factory tone
 * after every other, 32 x 32 */
TT_TEST(a_load_after_a_note_that_is_over_leaves_no_glide_to_the_next)
{
    static fm_engine over; /* copied back to lg_eng, where it was set up, never played */
    uint32_t t, k, n;
    int call;
    for (n = 0; n < PATCH_COUNT; n++) {
        fm_engine_init(&lg_eng, LG_RATE, 4);
        lg_load(n, 1, LG_CALL_FIRST);
        fm_engine_note_on(&lg_eng, 60, 100);
        fm_engine_render(&lg_eng, lg_buf[0], LG_LEN);
        fm_engine_note_off(&lg_eng, 60);
        for (k = 0; k < 600 && fm_engine_active_voices(&lg_eng); k++)
            fm_engine_render(&lg_eng, lg_buf[0], LG_LEN);
        TT_CHECK_EQ(fm_engine_active_voices(&lg_eng), 0);
        over = lg_eng;
        for (t = 0; t < PATCH_COUNT; t++) {
            fm_engine_controller(&lg_eng, 123, 0);
            lg_load(t, 0, LG_CALL_FIRST);
            fm_engine_note_on(&lg_eng, 60, 100);
            fm_engine_render(&lg_eng, lg_buf[0], LG_LEN);
            for (call = LG_CALL_FIRST; call <= LG_CALL_LAST; call++) {
                lg_eng = over;
                fm_engine_controller(&lg_eng, 123, 0);
                lg_load(t, 1, call);
                fm_engine_note_on(&lg_eng, 60, 100);
                fm_engine_render(&lg_eng, lg_buf[1], LG_LEN);
                TT_CHECK(memcmp(lg_buf[0], lg_buf[1], sizeof lg_buf[0]) == 0);
            }
            lg_eng = over;
        }
    }
}

/* 3. a resonance inside the resonant top's handover (90 to 112 per mille, #168), which a voice that sounds crosses a step at a
 * time: the settings are there before the note starts, not after. No factory tone is in it */
TT_TEST(a_low_resonance_is_there_when_the_first_note_starts)
{
    int32_t res;
    for (res = 10; res < 200; res += 10) {
        int n;
        for (n = 0; n < 2; n++) {
            fm_engine_init(&lg_eng, LG_RATE, 4);
            lg_load(0, n, LG_CALL_FIRST);
            fm_engine_set_param(&lg_eng, FM_PARAM_FILTER_RESONANCE, res);
            fm_engine_set_param(&lg_eng, FM_PARAM_FILTER_CUTOFF_CENTS, 14000);
            fm_engine_note_on(&lg_eng, 60, 100);
            fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
        }
        TT_CHECK(memcmp(lg_buf[0], lg_buf[1], sizeof lg_buf[0]) == 0);
    }
}

/* 4. a voice still sounding at the load, held by its key or let go: what it plays is the same bytes with the call
 * and without it, so its settings glide to the new patch's and do not jump */
TT_TEST(a_load_under_a_sounding_note_still_glides)
{
    int held, call;
    for (held = 0; held < 2; held++)
        for (call = LG_CALL_FIRST; call <= LG_CALL_LAST; call++) {
            int n;
            for (n = 0; n < 2; n++) {
                fm_engine_init(&lg_eng, LG_RATE, 4);
                lg_load(16, 1, LG_CALL_FIRST); /* SOUNDTRACK, a long release */
                fm_engine_note_on(&lg_eng, 60, 100);
                fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
                if (!held) fm_engine_note_off(&lg_eng, 60);
                fm_engine_render(&lg_eng, lg_buf[n], LG_MS(10));
                TT_CHECK_EQ(fm_engine_active_voices(&lg_eng), 1);
                lg_load(19, 1, n ? call : LG_NO_CALL);
                fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
            }
            TT_CHECK(memcmp(lg_buf[0], lg_buf[1], sizeof lg_buf[0]) == 0);
        }
}

/* 5. the load's jump is the load's alone: once it is rendered, a setting turned under a note glides again */
TT_TEST(a_setting_turned_after_a_load_glides)
{
    int n;
    for (n = 0; n < 2; n++) {
        fm_engine_init(&lg_eng, LG_RATE, 4);
        lg_load(0, 1, LG_CALL_FIRST);
        if (n) fm_engine_set_param(&lg_eng, FM_PARAM_SETTING_GLIDE, 0);
        fm_engine_render(&lg_eng, lg_buf[n], LG_MS(1));
        fm_engine_note_on(&lg_eng, 60, 100);
        fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
        fm_engine_set_param(&lg_eng, FM_PARAM_AMP_LEVEL, 100);
        fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
    }
    TT_CHECK(peak_abs(lg_buf[0], 0, LG_MS(4)) > 2 * peak_abs(lg_buf[1], 0, LG_MS(4)));
}

/* 6. fm_engine_render_add, for a program that plays the engine through its own output (#500), lands them too: rendered
 * for 5 ms between the load and the first note, that note is as with the glide off */
TT_TEST(a_load_rendered_by_render_add_lands_the_settings)
{
    static int32_t mix[LG_MS(5) * 2];
    uint32_t t;
    for (t = 0; t < PATCH_COUNT; t++) {
        int n;
        for (n = 0; n < 2; n++) {
            fm_engine_init(&lg_eng, LG_RATE, 4);
            lg_load(t, n, LG_CALL_FIRST);
            fm_engine_render_add(&lg_eng, mix, LG_MS(5));
            fm_engine_note_on(&lg_eng, 60, 100);
            fm_engine_render(&lg_eng, lg_buf[n], LG_LEN);
        }
        TT_CHECK(memcmp(lg_buf[0], lg_buf[1], sizeof lg_buf[0]) == 0);
    }
}

static void run_load_glide_tests(void)
{
    TT_RUN(the_first_note_after_a_load_starts_at_the_patchs_own_settings);
    TT_RUN(a_load_after_a_note_that_is_over_leaves_no_glide_to_the_next);
    TT_RUN(a_low_resonance_is_there_when_the_first_note_starts);
    TT_RUN(a_load_under_a_sounding_note_still_glides);
    TT_RUN(a_setting_turned_after_a_load_glides);
    TT_RUN(a_load_rendered_by_render_add_lands_the_settings);
}
