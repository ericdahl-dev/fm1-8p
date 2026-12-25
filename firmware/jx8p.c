/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's JX-8P tone converter on the device (firmware/jx8p.h): tools/jx8p.py's to_engine, in
 * integers. Its per-byte curves are jx8p.py's own, as tables (firmware/jx8p_tables.h, generated);
 * what is left is switches and sums, written here again: tests/test_jx8p.c and
 * tests/test_jx8p_parity.sh check it against jx8p.py. */
#include "jx8p.h"
#include "jx8p_tables.h"
#include "dfont.h"

/* PG-800 / SysEx parameter numbers: byte offsets in an APR's data (tools/jx8p.py's) */
enum {
    DCO1_RANGE = 11, DCO1_WAVE = 12, DCO1_TUNE = 13, DCO1_LFO = 14, DCO1_ENV = 15,
    DCO2_RANGE = 16, DCO2_WAVE = 17, DCO_XMOD = 18, DCO2_TUNE = 19, DCO2_FINE = 20, DCO2_LFO = 21,
    DCO2_ENV = 22, DCO_DYNA = 26, DCO_ENV_MODE = 27, MIX_DCO1 = 28, MIX_DCO2 = 29, MIX_ENV = 30,
    MIX_DYNA = 31, MIX_ENV_MODE = 32, HPF = 33, VCF_FREQ = 34, VCF_RES = 35, VCF_LFO = 36, VCF_ENV = 37,
    VCF_KEY = 38, VCF_DYNA = 39, VCF_ENV_MODE = 40, VCA_LEVEL = 41, VCA_DYNA = 42, CHORUS = 43,
    LFO_WF = 44, LFO_DELAY = 45, LFO_RATE = 46, ENV1 = 47, ENV2 = 52, VCA_MODE = 58
};
#define NAME_LEN 10u                    /* an APR's name bytes */

/* a data byte: 7 bits, so a table index is never past 127 */
static uint32_t b7(const uint8_t *d, uint32_t i) { return d[i] & 0x7Fu; }
/* a 4-position switch (0, 32, 64, 96): its position */
static uint32_t sw(const uint8_t *d, uint32_t i) { return b7(d, i) >> 5; }

static void set(patch *t, patch_field f, int32_t x) { t->v[f] = (uint16_t)(x + PATCH_BIAS); }

/* DCO TUNE as semitones -12..+12: value >> 2, a dead band of four steps at 0 (tune_semis) */
static int32_t tune_semis(uint32_t v)
{
    int32_t step = (int32_t)(v >> 2);
    if (step < 14)
        return step - 14 < -12 ? -12 : step - 14;
    if (step > 17)
        return step - 17 > 12 ? 12 : step - 17;
    return 0;
}

/* range and tune as the engine's octave and semitones (pitch_semis, octave_and_semis: whole octaves
 * go to the octave, rounded down as Python's // rounds) */
static void pitch(patch *t, patch_field oct, patch_field semis, const uint8_t *d, uint32_t range, uint32_t tune)
{
    int32_t total = 12 * ((int32_t)sw(d, range) - 1) + tune_semis(b7(d, tune));
    int32_t o = (total + 6 + 48) / 12 - 4;      /* floor((total + 6) / 12): total + 6 is -18 or more */
    o = o < -2 ? -2 : o > 2 ? 2 : o;
    set(t, oct, o);
    set(t, semis, total - 12 * o);
}

/* an ENV MODE switch (0 ENV-2 inverted, 32 ENV-2, 64 ENV-1 inverted, 96 ENV-1): 1 when it names
 * ENV-2, and the sign it applies with */
static int32_t env2(const uint8_t *d, uint32_t i) { return sw(d, i) < 2u; }
static int32_t env_sign(const uint8_t *d, uint32_t i) { return sw(d, i) & 1u ? 1 : -1; }

/* VCF FREQ plus two octaves of VCF KEY's knob steps (0.0955 a KEY unit), through the cutoff curve
 * (tools/cutoff_curve.py: 0.0988 K^2 + 115.03 K - 1474), rounded half up, not below 0. In
 * thousandths of a knob step, x = 1000 FREQ + 191 KEY, the curve is N / 2.5e9 with
 * N = 247 x^2 + 287575000 x - 3685000000000 (under 4.6e13): exact, and the quotient comes from shifts
 * and subtractions (no 64-bit division on the device). tests/test_jx8p_parity.sh checks every
 * FREQ x KEY against jx8p.py's cutoff_cents. */
static int32_t cutoff_cents(uint32_t freq, uint32_t key)
{
    const int64_t d2 = 5000000000LL;            /* 2 x 2.5e9: round(N / D) = floor((2N + D) / 2D) */
    int64_t x = 1000 * (int64_t)freq + 191 * (int64_t)key;
    int64_t n = 247 * x * x + 287575000LL * x - 3685000000000LL;
    int64_t r, dd = d2 * 32768;                 /* d2 << 15, halved each step: no 64-bit shift by a variable */
    int32_t q = 0, b;
    if (n <= 0)
        return 0;
    r = 2 * n + d2 / 2;
    for (b = 15; b >= 0; b--, dd >>= 1)          /* the quotient is under 2^16: the curve tops out near 18600 */
        if (r >= dd) {
            r -= dd;
            q |= (int32_t)1 << b;
        }
    return q;
}

/* the name: its 10 bytes, a-z as A-Z, a byte the display font has no glyph for (firmware/dfont.h) as a
 * space, the spaces at either end dropped (as jx8p.py strips the factory names) */
static void name(const uint8_t *d, char *out)
{
    uint32_t i, n = 0, first = NAME_LEN, last = 0;
    char c[NAME_LEN];
    for (i = 0; i < NAME_LEN; i++) {
        uint8_t b = d[i];
        if (b >= 'a' && b <= 'z')
            b = (uint8_t)(b - 'a' + 'A');
        if (b < 0x20u || b > 0x7Eu || dfont_glyph((char)b) < 0)
            b = ' ';
        c[i] = (char)b;
        if (b != ' ') {
            if (first == NAME_LEN)
                first = i;
            last = i;
        }
    }
    for (i = first; i < NAME_LEN && i <= last; i++)
        out[n++] = c[i];
    out[n] = '\0';
}

void jx8p_tone(const uint8_t d[JX8P_APR_DATA], patch *t)
{
    static const int8_t WAVE[4] = {3, 2, 4, 0};     /* noise, square, pulse (the spike), saw */
    static const int8_t HPF_STEP[4] = {4, 0, 2, 3};
    static const int8_t LFO_WAVE[4] = {3, 2, 0, 0}; /* random, square, triangle */
    uint32_t xmod = sw(d, DCO_XMOD), chorus = sw(d, CHORUS);
    int32_t w1 = WAVE[sw(d, DCO1_WAVE)], w2 = WAVE[sw(d, DCO2_WAVE)], s;
    name(d, t->name);
    set(t, PATCH_OSC1_WAVE, w1);
    set(t, PATCH_OSC2_WAVE, w2);
    set(t, PATCH_OSC1_PULSE_WIDTH_PCT, w1 == 1 ? 25 : 50);
    set(t, PATCH_OSC2_PULSE_WIDTH_PCT, w2 == 1 ? 25 : 50);
    pitch(t, PATCH_OSC1_OCTAVE, PATCH_OSC1_COARSE_SEMIS, d, DCO1_RANGE, DCO1_TUNE);
    pitch(t, PATCH_OSC2_OCTAVE, PATCH_OSC2_COARSE_SEMIS, d, DCO2_RANGE, DCO2_TUNE);
    set(t, PATCH_OSC2_FINE_CENTS, JX8P_AT(JX8P_FINE, b7(d, DCO2_FINE)));
    set(t, PATCH_OSC1_LEVEL_PERMILLE, JX8P_AT(JX8P_PERMILLE, b7(d, MIX_DCO1)));
    set(t, PATCH_OSC2_LEVEL_PERMILLE, JX8P_AT(JX8P_PERMILLE, b7(d, MIX_DCO2)));
    set(t, PATCH_OSC_MIX_ENV_PERMILLE, env_sign(d, MIX_ENV_MODE) * JX8P_AT(JX8P_PERMILLE, b7(d, MIX_ENV)));
    set(t, PATCH_OSC_MIX_ENV_SOURCE, env2(d, MIX_ENV_MODE));
    set(t, PATCH_OSC_SYNC, xmod == 1u || xmod == 2u);
    set(t, PATCH_XMOD_AM, xmod == 2u || xmod == 3u);
    set(t, PATCH_HIGHPASS_STEP, HPF_STEP[sw(d, HPF)]);
    set(t, PATCH_SETTING_GLIDE, 1);
    set(t, PATCH_FILTER_CUTOFF_CENTS, cutoff_cents(b7(d, VCF_FREQ), b7(d, VCF_KEY)));
    set(t, PATCH_FILTER_RESONANCE_PERMILLE, JX8P_AT(JX8P_RESONANCE, b7(d, VCF_RES)));
    set(t, PATCH_FILTER_KEY_TRACK_PERMILLE, JX8P_AT(JX8P_KEY_TRACK, b7(d, VCF_KEY)));
    set(t, PATCH_AMP_KEY_FOLLOW_PERMILLE, JX8P_AT(JX8P_KEY_FOLLOW, b7(d, ENV2 + 4)));
    set(t, PATCH_AMP_ATTACK_MS, JX8P_AT_U(JX8P_ATTACK_MS, b7(d, ENV2)));
    set(t, PATCH_AMP_DECAY_MS, JX8P_AT(JX8P_DECAY_MS, b7(d, ENV2 + 1)));
    set(t, PATCH_AMP_SUSTAIN_PERMILLE, JX8P_AT(JX8P_PERMILLE, b7(d, ENV2 + 2)));
    set(t, PATCH_AMP_RELEASE_MS, JX8P_AT(JX8P_RELEASE_MS, b7(d, ENV2 + 3)));
    set(t, PATCH_AMP_GATE, b7(d, VCA_MODE) < 64u);
    set(t, PATCH_FILTER_ENV_KEY_FOLLOW_PERMILLE, JX8P_AT(JX8P_KEY_FOLLOW, b7(d, ENV1 + 4)));
    set(t, PATCH_FILTER_ENV_ATTACK_MS, JX8P_AT_U(JX8P_ATTACK_MS, b7(d, ENV1)));
    set(t, PATCH_FILTER_ENV_DECAY_MS, JX8P_AT(JX8P_DECAY_MS, b7(d, ENV1 + 1)));
    set(t, PATCH_FILTER_ENV_SUSTAIN_PERMILLE, JX8P_AT(JX8P_PERMILLE, b7(d, ENV1 + 2)));
    set(t, PATCH_FILTER_ENV_RELEASE_MS, JX8P_AT(JX8P_RELEASE_MS, b7(d, ENV1 + 3)));
    set(t, PATCH_FILTER_ENV_SOURCE, env2(d, VCF_ENV_MODE));
    set(t, PATCH_FILTER_ENV_AMOUNT_CENTS, env_sign(d, VCF_ENV_MODE) * JX8P_AT(JX8P_FILTER_ENV, b7(d, VCF_ENV)));
    set(t, PATCH_LFO_WAVE, LFO_WAVE[sw(d, LFO_WF)]);
    set(t, PATCH_LFO_RATE_CENTIHZ, JX8P_AT(JX8P_LFO_RATE, b7(d, LFO_RATE)));
    set(t, PATCH_LFO_DELAY_MS, JX8P_AT(JX8P_PERMILLE, b7(d, LFO_DELAY)));
    set(t, PATCH_LFO_PITCH_CENTS, JX8P_AT(JX8P_LFO_PITCH, b7(d, DCO1_LFO)));
    set(t, PATCH_LFO_PITCH_OSC2_CENTS, JX8P_AT(JX8P_LFO_PITCH, b7(d, DCO2_LFO)));
    set(t, PATCH_CHORUS_MODE, chorus < 2u ? (int32_t)chorus : 2);
    set(t, PATCH_AMP_DYNA, (int32_t)sw(d, VCA_DYNA));
    s = env_sign(d, DCO_ENV_MODE);
    set(t, PATCH_PITCH_ENV_OSC1_CENTS, s * JX8P_AT(JX8P_DCO_ENV, b7(d, DCO1_ENV)));
    set(t, PATCH_PITCH_ENV_OSC2_CENTS, s * JX8P_AT(JX8P_DCO_ENV, b7(d, DCO2_ENV)));
    set(t, PATCH_PITCH_ENV_SOURCE, env2(d, DCO_ENV_MODE));
    set(t, PATCH_PITCH_ENV_DYNA, (int32_t)sw(d, DCO_DYNA));
    set(t, PATCH_OSC_MIX_ENV_DYNA, (int32_t)sw(d, MIX_DYNA));
    /* VCF LFO (#172): 43 cents each way a step, as tools/jx8p.py's LFO_CUTOFF_CENTS */
    set(t, PATCH_LFO_CUTOFF_CENTS, 43 * (int32_t)b7(d, VCF_LFO));
    set(t, PATCH_FILTER_ENV_DYNA, (int32_t)sw(d, VCF_DYNA));
    set(t, PATCH_AMP_LEVEL_PERMILLE, JX8P_AT(JX8P_AMP_LEVEL, b7(d, VCA_LEVEL)));
}

int32_t jx8p_lfo_pitch_cents(uint32_t byte)
{
    return JX8P_AT(JX8P_LFO_PITCH, byte < 127u ? byte : 127u);
}

uint32_t jx8p_lfo_pitch_byte(int32_t cents)
{
    uint32_t i;
    for (i = 0; i < 127u && JX8P_AT(JX8P_LFO_PITCH, i + 1u) <= cents; i++)
        ;
    return i;
}
