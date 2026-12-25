/*
 * filter_sample.c - the filter a sample at a time, test-only: fm_filter_process and its inline wide-open
 * case fm_filter_run, as the engine had them until its render ran every voice through fm_filter_block
 * (#525), and the voice filter's two per-sample calls. Nothing in the engine calls these any more, so they
 * are not built into it. The tests keep them as the reference the block code is held to
 * (test_filter_oracle.c: the same output and state, any run length), and so the reference shares no loop
 * with it; the tests of the filter's response run on it.
 *
 * So that those tests stand for the code that ships, every sample that goes through here also goes through
 * the engine's fm_filter_block as a run of one, on a copy of the filter: its output and its whole state
 * must be the reference's, or the test that asked fails (fs_block_check).
 *
 * The constants are the engine's (engine/filter.c), copied: a change there that is not made here turns
 * those tests red.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../engine/filter.h"
#include "../engine/vfilter.h"

#define FS_ONE_Q30 (1 << 30)
#define FS_IN_MAX ((1 << 30) - 1)
#define FS_SEC2_MAX (32 << 23)                     /* section 2's states, Q9.23 */
#define FS_WITHIN_32(v) ((uint32_t)(v) + (1u << 29) < (1u << 30)) /* -32.0 <= v < 32.0 */
#define FS_WITHIN_16(v) ((uint32_t)(v) + (1u << 28) < (1u << 29)) /* -16.0 <= v < 16.0 */
#define FS_BOOST_HI 279172874  /* 0.26, Q1.30 */
#define FS_BOOST_LO 1095216660 /* 1.02, Q1.30 */
#define FS_U_MAX FM_FILTER_HOLD

static int32_t fs_mul_q30(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b) >> 30);
}

static int32_t fs_hold(int32_t u)
{
    return u > FS_U_MAX ? FS_U_MAX : u < -FS_U_MAX ? -FS_U_MAX : u;
}

static int32_t fs_clamp_in(int32_t x)
{
    return x > FS_IN_MAX ? FS_IN_MAX : x < -FS_IN_MAX ? -FS_IN_MAX : x;
}

/* section 2's states held to +-FS_SEC2_MAX */
static int32_t fs_sec_hold(int32_t v)
{
    return v > FS_SEC2_MAX ? FS_SEC2_MAX : v < -FS_SEC2_MAX ? -FS_SEC2_MAX : v;
}

/* The samples that also ran through fm_filter_block, and how many of them it answered differently. */
static unsigned long fs_block_checks, fs_block_differs;

/* `in` took the filter from `before` to `after` and gave `out` here: fm_filter_block must do the same with
 * a run of that one sample. If not, the current test fails (tinytest's flag; one line per test). */
static void fs_block_check(const fm_filter *before, int32_t in, const fm_filter *after, int32_t out)
{
    fm_filter c = *before;
    int32_t x = in;
    fm_filter_block(&c, &x, 1);
    fs_block_checks++;
    if (x == out && memcmp(&c, after, sizeof c) == 0) return;
    fs_block_differs++;
    if (!tt_current_failed)
        printf("  FAIL %s: fm_filter_block over one sample differs from the filter a sample at a time\n", __FILE__);
    tt_current_failed = 1;
}

/* Filters one Q8.24 sample: highpass, then lowpass. Any int32 input (the whole +-128.0) is valid: no
 * overflow, a bounded output, and exactly the output of the same filter computed in 64 bits. */
static int32_t fs_process(fm_filter *f, int32_t in)
{
    int32_t x;
    if (fm_filter_is_wire(f)) { /* the default patch: a wire (engine/filter.c's leave_open) */
        f->s[3] = fs_hold(fs_clamp_in(in));
        return f->s[3];
    }
    /* hp_g < 0: the bass boost; 0: off; > 0: a highpass (in the order the engine's per-sample code
     * tested them, kept as it was moved) */
    if (f->hp_g < 0) {
        if (FS_WITHIN_16(in) && FS_WITHIN_16(f->hp)) { /* 1.26 x + 1.02 lowpass(x) */
            f->hp += fs_mul_q30(in - f->hp, -f->hp_g);
            x = in + fs_mul_q30(in, FS_BOOST_HI) + fs_mul_q30(f->hp, FS_BOOST_LO);
        } else {
            int64_t d;
            f->hp += (int32_t)((((int64_t)in - f->hp) * -f->hp_g) >> 30);
            d = (int64_t)in + (((int64_t)in * FS_BOOST_HI) >> 30) + (((int64_t)f->hp * FS_BOOST_LO) >> 30);
            x = d > FS_IN_MAX ? FS_IN_MAX : d < -FS_IN_MAX ? -FS_IN_MAX : (int32_t)d;
        }
    } else if (!f->hp_g) {
        x = fs_clamp_in(in);
    } else {
        if (FS_WITHIN_32(in) && FS_WITHIN_32(f->hp)) { /* input minus a one-pole lowpass of it */
            f->hp += fs_mul_q30(in - f->hp, f->hp_g);
            x = in - f->hp;
        } else { /* louder than any oscillator: the same in 64 bits */
            int64_t d;
            f->hp += (int32_t)((((int64_t)in - f->hp) * f->hp_g) >> 30);
            d = (int64_t)in - f->hp;
            x = d > FS_IN_MAX ? FS_IN_MAX : d < -FS_IN_MAX ? -FS_IN_MAX : (int32_t)d;
        }
    }
    {
        int32_t a1 = f->a1, a2 = f->a2, a3 = f->a3, i1, i2, v1, dv, v3, y, u;
        int64_t p;
        x = fs_hold(x);                             /* the input held to 16.0 (an input past it acts as it) */
        v3 = (fs_mul_q30(x, f->a) >> 1) - f->s[1];  /* its level (at most 1.2: 19.2 at most), Q9.23 */
        i1 = f->s[0];
        i2 = f->s[1];
        p = (int64_t)a1 * i1 + (int64_t)a2 * v3 + f->c[0];
        v1 = (int32_t)(p >> 30);
        f->c[0] = (int32_t)(p & 0x3FFFFFFF);
        p = (int64_t)a2 * i1 + (int64_t)a3 * v3 + f->c[1];
        dv = (int32_t)(p >> 30);                 /* v2 - i2 */
        f->c[1] = (int32_t)(p & 0x3FFFFFFF);
        f->s[0] = 2 * v1 - i1;
        f->s[1] = i2 + 2 * dv;
        /* section 1's output with its zeros z1 of the way to the origin: v2 + z1 (3 (v2 - i2) - t i1),
         * by 3 z1 and t z1 from apply */
        u = i2 + dv + (int32_t)(((int64_t)dv * f->z3) >> 30) - (int32_t)(((int64_t)i1 * f->zt) >> 27);
        i1 = f->s[2];                            /* section 2, on section 1's */
        i2 = f->s[3];
        v3 = u - i2;
        p = (int64_t)a1 * i1 + (int64_t)a2 * v3 + f->c[2];
        v1 = (int32_t)(p >> 30);
        f->c[2] = (int32_t)(p & 0x3FFFFFFF);
        p = (int64_t)a2 * i1 + (int64_t)a3 * v3 + f->c[3];
        dv = (int32_t)(p >> 30);
        f->c[3] = (int32_t)(p & 0x3FFFFFFF);
        /* zeros at the origin, v2 + 3 (v2 - i2) - t i1 = i2 + 4 dv - t i1, in Q10.22: within 359 (above),
         * under 512; 4 dv is even, so halving i2 - t i1 alone is exact */
        u = ((i2 - (int32_t)(((int64_t)f->t * i1) >> 27)) >> 1) + 2 * dv;
        v1 = 2 * v1 - i1;
        dv = i2 + 2 * dv;
        /* held to +-FS_SEC2_MAX: one test for both (each within it is each + FS_SEC2_MAX within 2 FS_SEC2_MAX
         * unsigned, and so is their OR; an OR past it with both within only takes the exact hold) */
        if ((((uint32_t)v1 + FS_SEC2_MAX) | ((uint32_t)dv + FS_SEC2_MAX)) > 2u * FS_SEC2_MAX) {
            v1 = fs_sec_hold(v1);
            dv = fs_sec_hold(dv);
        }
        f->s[2] = v1;
        f->s[3] = dv;
        if ((uint32_t)u + (FS_U_MAX >> 2) <= (uint32_t)FS_U_MAX >> 1)   /* within +-FS_U_MAX / 4: one test */
            y = u * 4;                                            /* Q8.24 */
        else
            y = u < 0 ? -FS_U_MAX : FS_U_MAX;
        if (f->fade == FS_ONE_Q30)
            return y;
        return x + fs_mul_q30(y - x, f->fade);     /* (the top of the range: to the input, held as a wire's) */
    }
}

/* Filters one Q8.24 sample: highpass, then lowpass (fs_process), and holds fm_filter_block to it. */
static int32_t fm_filter_process(fm_filter *f, int32_t in)
{
    fm_filter before = *f;
    int32_t y = fs_process(f, in);
    fs_block_check(&before, in, f, y);
    return y;
}

/* fm_filter_process with its wide-open case first, as the render loop called it: open (fade 0) with the
 * highpass off, the filter is a wire for any input within its hold (+-16.0), and keeps only the last
 * sample as its state. Exactly the same output and state as the call. */
static int32_t fm_filter_run(fm_filter *f, int32_t in)
{
    if (fm_filter_is_wire(f) && in <= FM_FILTER_HOLD && in >= -FM_FILTER_HOLD) {
        fm_filter before = *f;
        f->s[3] = in;
        fs_block_check(&before, in, f, in);
        return in;
    }
    return fm_filter_process(f, in);
}

/* The voice filter's cadence a sample at a time: called once a sample, before the sample runs; 1 if it
 * is a control point. What fm_vfilter_pass and fm_vfilter_block move on by n at once. */
static int fm_vfilter_due(fm_vfilter *vf)
{
    if (vf->phase == 0) {
        vf->phase = FM_VFILTER_CTRL_SAMPLES - 1;
        return 1;
    }
    vf->phase--;
    return 0;
}

/* One sample through the voice's filter (Q8.24); the cadence stays where it is. */
static int32_t fm_vfilter_run(fm_vfilter *vf, int32_t in)
{
    return fm_filter_run(&vf->f, in);
}
