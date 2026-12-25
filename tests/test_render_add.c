/*
 * fm_engine_render_add (#500): the engine's stereo mix, added to the caller's int32 buffer, for a program that
 * mixes it with other sound before its own output stage. It is what fm_engine_render plays before the makeup and
 * the soft clip, from the same loop.
 */
#include "../engine/fm1_8p.h"
#include "../engine/output.h"
#include "../firmware/patches.h"

#define RA_RATE 48000u
#define RA_LEN 9600u
#define RA_BLOCK 1000u

static fm_engine ra_a, ra_b;    /* the same patch and notes, one for each render */
static int32_t ra_mix[RA_BLOCK * 2];
static int16_t ra_out[RA_BLOCK * 2], ra_want[RA_BLOCK * 2];

static void ra_start(fm_engine *e, uint32_t tone, int chorus, int unison, uint8_t voices)
{
    static int32_t v[FM_PARAM_COUNT];
    uint16_t id;
    fm_engine_init(e, RA_RATE, voices);
    patch_values(&PATCHES[tone], v);
    v[FM_PARAM_CHORUS_MODE] = chorus;
    if (unison) v[FM_PARAM_VOICE_MODE] = FM_VOICE_MODE_UNISON;
    for (id = 0; id < FM_PARAM_COUNT; id++) fm_engine_set_param(e, id, v[id]);
}

/* 1. the mix through the engine's own output stage is fm_engine_render's output, byte for byte, whatever the block
 * sizes: each chorus mode, poly and unison, notes and a release. Every fourth block both engines play
 * fm_engine_render: a program may change over between blocks. A call for no frames does nothing */
TT_TEST(the_added_mix_through_the_output_stage_is_the_render)
{
    static const uint32_t block[] = {1, 7, 64, 65, 256, RA_BLOCK};
    int chorus, unison, loud = 0;
    for (chorus = 0; chorus < FM_CHORUS_MODE_COUNT; chorus++)
        for (unison = 0; unison < 2; unison++) {
            uint32_t done = 0, k = 0, i, tone = (uint32_t)(chorus * 2 + unison) * 3 + 1;
            ra_start(&ra_a, tone, chorus, unison, 4);
            ra_start(&ra_b, tone, chorus, unison, 4);
            fm_engine_note_on(&ra_a, 48, 127);
            fm_engine_note_on(&ra_b, 48, 127);
            for (; done < RA_LEN; k++) {
                uint32_t n = block[k % 6];
                static int32_t l[RA_BLOCK], r[RA_BLOCK];
                if (k == 6 || k == 12) {
                    fm_engine_note_on(&ra_a, (uint8_t)(48 + k), 100);
                    fm_engine_note_on(&ra_b, (uint8_t)(48 + k), 100);
                }
                if (k == 18) {
                    fm_engine_controller(&ra_a, 123, 0);
                    fm_engine_controller(&ra_b, 123, 0);
                }
                memset(ra_mix, 0, sizeof ra_mix);
                fm_engine_render(&ra_a, ra_want, n);
                fm_engine_render_add(&ra_b, ra_mix, 0);
                if (k % 4 == 3) {
                    fm_engine_render(&ra_b, ra_out, n);
                    TT_CHECK(memcmp(ra_out, ra_want, n * 4) == 0);
                    done += n;
                    continue;
                }
                fm_engine_render_add(&ra_b, ra_mix, n);
                for (i = 0; i < n; i++) {
                    l[i] = ra_mix[2 * i];
                    r[i] = ra_mix[2 * i + 1];
                }
                fm_out_block(ra_out, l, r, n, 0);
                TT_CHECK(memcmp(ra_out, ra_want, n * 4) == 0);
                loud += peak_abs(ra_want, 0, n) > 1000;
                done += n;
            }
        }
    TT_CHECK(loud > 50);
}

/* 2. it adds to what the buffer holds, and writes nothing past the frames asked for */
TT_TEST(the_mix_is_added_to_what_the_buffer_holds)
{
    static int32_t held[RA_BLOCK * 2];
    uint32_t i, n = 300;
    int differ = 0;
    ra_start(&ra_a, 0, 1, 0, 4);
    ra_start(&ra_b, 0, 1, 0, 4);
    fm_engine_note_on(&ra_a, 60, 127);
    fm_engine_note_on(&ra_b, 60, 127);
    memset(ra_mix, 0, sizeof ra_mix);
    for (i = 0; i < 2 * RA_BLOCK; i++) held[i] = (int32_t)(i * 99991u) - 50000000;
    fm_engine_render_add(&ra_a, ra_mix, n);
    fm_engine_render_add(&ra_b, held, n);
    for (i = 0; i < 2 * RA_BLOCK; i++) {
        TT_CHECK_EQ(held[i] - ((int32_t)(i * 99991u) - 50000000), ra_mix[i]);
        differ += ra_mix[i] != 0;
        if (i >= 2 * n) TT_CHECK_EQ(ra_mix[i], 0);
    }
    TT_CHECK(differ > 100);
}

/* 3. the scale the header gives: under the soft clip's knee the mix times 32768 / FM_RENDER_ADD_FULL_SCALE, rounded
 * down, is fm_engine_render's sample. An output shift does not reach the mix */
TT_TEST(the_mix_is_the_renders_level_under_the_knee)
{
    uint32_t i;
    int32_t peak = 0;
    ra_start(&ra_a, 0, 2, 0, 4);
    ra_start(&ra_b, 0, 2, 0, 4);
    TT_CHECK_EQ(fm_engine_set_output_shift(&ra_b, 2), FM_OK);
    fm_engine_note_on(&ra_a, 60, 100);
    fm_engine_note_on(&ra_b, 60, 100);
    memset(ra_mix, 0, sizeof ra_mix);
    fm_engine_render(&ra_a, ra_want, RA_BLOCK);
    fm_engine_render_add(&ra_b, ra_mix, RA_BLOCK);
    for (i = 0; i < 2 * RA_BLOCK; i++) {
        int32_t want = (int32_t)floor((double)ra_mix[i] * 32768.0 / FM_RENDER_ADD_FULL_SCALE);
        if (abs(ra_want[i]) > peak) peak = abs(ra_want[i]);
        TT_CHECK_EQ(ra_want[i], want);
    }
    TT_CHECK(peak > 1000 && peak < 23600); /* heard, and under the knee */
}

/* 4. the mix stays within FM_RENDER_ADD_MAX: every voice count, both oscillators full, full resonance swept from
 * closed to open, unison without detune and a chord, the chorus off and on. A measured peak, not the proof: that is
 * in docs/fixed-point.md */
TT_TEST(the_mix_stays_within_the_largest_value_the_header_gives)
{
    int32_t top = 0;
    int voices, unison, chorus;
    for (voices = 1; voices <= FM_MAX_VOICES; voices++)
        for (unison = 0; unison < 2; unison++)
            for (chorus = 0; chorus < FM_CHORUS_MODE_COUNT; chorus++) {
                int32_t cut, i;
                int k;
                fm_engine_init(&ra_a, RA_RATE, (uint8_t)voices);
                fm_engine_set_param(&ra_a, FM_PARAM_OSC1_LEVEL, 1000);
                fm_engine_set_param(&ra_a, FM_PARAM_OSC2_LEVEL, 1000);
                fm_engine_set_param(&ra_a, FM_PARAM_FILTER_RESONANCE, 1000);
                fm_engine_set_param(&ra_a, FM_PARAM_AMP_SUSTAIN, 1000);
                fm_engine_set_param(&ra_a, FM_PARAM_CHORUS_MODE, chorus);
                if (unison) fm_engine_set_param(&ra_a, FM_PARAM_VOICE_MODE, FM_VOICE_MODE_UNISON);
                fm_engine_set_param(&ra_a, FM_PARAM_UNISON_DETUNE_CENTS, 0);
                for (k = 0; k < (unison ? 1 : voices); k++) fm_engine_note_on(&ra_a, (uint8_t)(36 + 12 * (k % 4) + k / 4), 127);
                for (cut = 0; cut <= 14400; cut += 300) {
                    fm_engine_set_param(&ra_a, FM_PARAM_FILTER_CUTOFF_CENTS, cut);
                    memset(ra_mix, 0, sizeof ra_mix);
                    fm_engine_render_add(&ra_a, ra_mix, RA_BLOCK);
                    for (i = 0; i < (int32_t)(2 * RA_BLOCK); i++)
                        if (abs(ra_mix[i]) > top) top = abs(ra_mix[i]);
                }
            }
    printf("    the loudest mix: %.2f of int16 full scale (at most %.2f)\n", (double)top / FM_RENDER_ADD_FULL_SCALE,
           (double)FM_RENDER_ADD_MAX / FM_RENDER_ADD_FULL_SCALE);
    TT_CHECK(top > FM_RENDER_ADD_FULL_SCALE);
    TT_CHECK(top <= FM_RENDER_ADD_MAX);
}

static void run_render_add_tests(void)
{
    TT_RUN(the_added_mix_through_the_output_stage_is_the_render);
    TT_RUN(the_mix_is_added_to_what_the_buffer_holds);
    TT_RUN(the_mix_is_the_renders_level_under_the_knee);
    TT_RUN(the_mix_stays_within_the_largest_value_the_header_gives);
}
