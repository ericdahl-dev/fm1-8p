/* Patch storage (firmware/patch_store.c): the flash record a saved patch becomes (#3, #48). */
#include "../firmware/patch_store.h"
#include "../firmware/patches.h"

#include <stdlib.h>

static uint8_t store_rec[STORE_SLOT_BYTES];

/* the params the store carries as unsigned 16-bit (the attack times, #437) */
#define STORE_ATTACK(id) ((id) == FM_PARAM_AMP_ATTACK_MS || (id) == FM_PARAM_FILTER_ENV_ATTACK_MS)

/* A factory patch as a store_patch: its name and every engine value. */
static void store_from_factory(uint32_t n, store_patch *p)
{
    memset(p, 0, sizeof *p);
    memcpy(p->name, PATCHES[n].name, strlen(PATCHES[n].name) < STORE_NAME_LEN ? strlen(PATCHES[n].name) : STORE_NAME_LEN);
    patch_values(&PATCHES[n], p->v);
}

/* Every factory patch comes back from its record bit for bit: each value and the name. */
TT_TEST(store_record_round_trips_every_factory_patch)
{
    static store_patch in, out;
    uint32_t n, id;
    int same = 1;
    for (n = 0; n < PATCH_COUNT; n++) {
        store_from_factory(n, &in);
        memset(&out, 0x55, sizeof out);
        same &= store_decode(store_rec, store_encode(&in, store_rec), &out) == 0;
        same &= strcmp(in.name, out.name) == 0;
        for (id = 0; id < FM_PARAM_COUNT; id++)
            same &= in.v[id] == out.v[id];
    }
    TT_CHECK(same);
}

/* A user patch saved before the spike (#150) keeps its wave: a slot with DCO-1 on the rectangle pulse
 * (wave 1) and DCO-2 on the square loads them unchanged, not as the spike the converter now picks. */
TT_TEST(store_slot_from_before_the_spike_keeps_its_waves)
{
    static store_patch in, out;
    store_from_factory(0, &in);
    in.v[FM_PARAM_OSC1_WAVE] = FM_WAVE_PULSE;
    in.v[FM_PARAM_OSC2_WAVE] = FM_WAVE_SQUARE;
    TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_OSC1_WAVE], FM_WAVE_PULSE);
    TT_CHECK_EQ(out.v[FM_PARAM_OSC2_WAVE], FM_WAVE_SQUARE);
    in.v[FM_PARAM_OSC1_WAVE] = FM_WAVE_SPIKE;
    TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_OSC1_WAVE], FM_WAVE_SPIKE);
}

/* A user patch saved before ENV KEY took PG-8X's per mille a position (#436) holds 260, 520 or 780: it
 * loads as the position's new value (276, 549, 808), on both envelopes. Any other key follow, and any
 * other param at those numbers, loads as saved. */
TT_TEST(store_old_key_follow_loads_as_its_position)
{
    static const int32_t OLD[3] = {260, 520, 780}, NEW[3] = {276, 549, 808};
    static store_patch in, out;
    uint32_t i;
    store_from_factory(0, &in);
    for (i = 0; i < 3u; i++) {
        in.v[FM_PARAM_AMP_KEY_FOLLOW] = OLD[i];
        in.v[FM_PARAM_FILTER_ENV_KEY_FOLLOW] = OLD[2u - i];
        in.v[FM_PARAM_AMP_DECAY_MS] = OLD[i];
        TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
        TT_CHECK_EQ(out.v[FM_PARAM_AMP_KEY_FOLLOW], NEW[i]);
        TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_KEY_FOLLOW], NEW[2u - i]);
        TT_CHECK_EQ(out.v[FM_PARAM_AMP_DECAY_MS], OLD[i]);
    }
    in.v[FM_PARAM_AMP_KEY_FOLLOW] = 300;
    in.v[FM_PARAM_FILTER_ENV_KEY_FOLLOW] = 0;
    TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_AMP_KEY_FOLLOW], 300);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_KEY_FOLLOW], 0);
    in.v[FM_PARAM_AMP_KEY_FOLLOW] = 549;
    TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_AMP_KEY_FOLLOW], 549);
}

/* The attack times are unsigned 16-bit ms (#437): PG-8X's ATTACK 127 is 38.84 s, past int16's 32767. One saved
 * at 38840 ms comes back at 38840 on both envelopes, and one saved before (32000, the old range's end, and an
 * everyday 2107) loads as it was. */
TT_TEST(store_attack_past_int16_round_trips)
{
    static const int32_t T[3] = {38840, 32000, 2107};
    static store_patch in, out;
    uint32_t i;
    store_from_factory(0, &in);
    for (i = 0; i < 3u; i++) {
        in.v[FM_PARAM_AMP_ATTACK_MS] = T[i];
        in.v[FM_PARAM_FILTER_ENV_ATTACK_MS] = T[2u - i];
        TT_CHECK_EQ(store_decode(store_rec, store_encode(&in, store_rec), &out), 0);
        TT_CHECK_EQ(out.v[FM_PARAM_AMP_ATTACK_MS], T[i]);
        TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_ATTACK_MS], T[2u - i]);
    }
}

/* The patch table carries them the same way: SOUNDTRACK's filter envelope attack (ENV-1 ATTACK 127) is
 * PG-8X's 38.84 s, read back through patch_value and patch_values. */
TT_TEST(patch_table_attack_past_int16_reads_back)
{
    static int32_t v[FM_PARAM_COUNT];
    const patch *st = &PATCHES[16];
    TT_CHECK(strcmp(st->name, "SOUNDTRACK") == 0);
    TT_CHECK(patch_value(st, PATCH_FILTER_ENV_ATTACK_MS) > 38000 && patch_value(st, PATCH_FILTER_ENV_ATTACK_MS) < 39500);
    patch_values(st, v);
    TT_CHECK_EQ(v[FM_PARAM_FILTER_ENV_ATTACK_MS], patch_value(st, PATCH_FILTER_ENV_ATTACK_MS));
}

/* A record from older firmware has fewer tags: the params added since load at their engine default,
 * and the rest as saved. (The record's last 4 entries cut off, as if those params were newer.) */
TT_TEST(store_record_from_older_firmware_loads_new_params_at_their_default)
{
    static store_patch in, out;
    uint32_t id, used, cut = 4, newer[4], k;
    int same = 1;
    store_from_factory(0, &in);
    for (id = 0; id < FM_PARAM_COUNT; id++)     /* nothing at its default, so a miss shows */
        in.v[id] = fm_param_info_get((uint16_t)id)->def == fm_param_info_get((uint16_t)id)->min
                       ? fm_param_info_get((uint16_t)id)->max : fm_param_info_get((uint16_t)id)->min;
    used = store_encode(&in, store_rec);
    for (k = 0; k < cut; k++)                   /* the params the cut entries carry */
        newer[k] = store_tag_param(store_rec[used - 3u * (k + 1u)]);
    store_rec[0] = (uint8_t)(used - 3u * cut);
    store_rec[14] = (uint8_t)(store_rec[14] - cut);
    memset(&out, 0x55, sizeof out);
    same &= store_decode(store_rec, used, &out) == 0;
    for (id = 0; id < FM_PARAM_COUNT; id++) {
        int is_new = 0;
        for (k = 0; k < cut; k++) is_new |= newer[k] == id;
        same &= out.v[id] == (is_new ? fm_param_info_get((uint16_t)id)->def : in.v[id]);
    }
    TT_CHECK(same);
}

/* A record from newer firmware has tags this one doesn't know: those entries are skipped and the
 * rest load as saved. (An entry with tag 254 added at the end.) */
TT_TEST(store_record_from_newer_firmware_skips_unknown_params)
{
    static store_patch in, out;
    uint32_t id, used;
    int same = 1;
    store_from_factory(5, &in);
    used = store_encode(&in, store_rec);
    TT_CHECK(store_tag_param(254) == FM_PARAM_COUNT);
    store_rec[used] = 254;
    store_rec[used + 1u] = 0x34;
    store_rec[used + 2u] = 0x12;
    store_rec[0] = (uint8_t)(used + 3u);
    store_rec[14] = (uint8_t)(store_rec[14] + 1u);
    memset(&out, 0x55, sizeof out);
    same &= store_decode(store_rec, used + 3u, &out) == 0;
    for (id = 0; id < FM_PARAM_COUNT; id++)
        same &= out.v[id] == in.v[id];
    TT_CHECK(same);
}

/* An empty or damaged slot is not a patch: erased flash (0xFF), zeros, another version, a length that
 * disagrees with the entry count, or a record longer than the bytes read. */
TT_TEST(store_empty_or_damaged_slot_reads_empty)
{
    static store_patch in, out;
    uint32_t used;
    store_from_factory(3, &in);
    memset(store_rec, 0xFF, sizeof store_rec);
    TT_CHECK_EQ(store_decode(store_rec, sizeof store_rec, &out), -1);
    memset(store_rec, 0, sizeof store_rec);
    TT_CHECK_EQ(store_decode(store_rec, sizeof store_rec, &out), -1);
    used = store_encode(&in, store_rec);
    store_rec[1] = 2;
    TT_CHECK_EQ(store_decode(store_rec, used, &out), -1);
    store_encode(&in, store_rec);
    store_rec[14] = (uint8_t)(store_rec[14] - 1u);
    TT_CHECK_EQ(store_decode(store_rec, used, &out), -1);
    store_encode(&in, store_rec);
    TT_CHECK_EQ(store_decode(store_rec, used - 1u, &out), -1);
    TT_CHECK_EQ(store_decode(store_rec, 10, &out), -1);
    TT_CHECK_EQ(store_decode(store_rec, used, &out), 0);
}

/* The record's bytes, as docs/patches.md has them: written out here, not taken from the codec, as saved
 * patches and other programs' files hold them for good (#494). */
TT_TEST(store_record_bytes_are_as_documented)
{
    static const uint8_t HEAD[15] = {192, 1, 'E', '.', ' ', 'B', 'A', 'S', 'S', '-', '1', 0, 0, 0, 59};
    static store_patch in;
    uint32_t id, i;
    memset(&in, 0, sizeof in);
    memcpy(in.name, "E. BASS-1", 9);
    for (id = 0; id < FM_PARAM_COUNT; id++) in.v[id] = 0;
    in.v[FM_PARAM_AMP_ATTACK_MS] = 38840;       /* tag 0: 0x97B8, unsigned */
    in.v[FM_PARAM_OSC1_FINE_CENTS] = -50;       /* tag 10: 0xFFCE */
    in.v[FM_PARAM_WHEEL_CUTOFF_CENTS] = 4660;   /* tag 58, the last: 0x1234 */
    memset(store_rec, 0xA5, sizeof store_rec);
    TT_CHECK_EQ(store_encode(&in, store_rec), 192);
    TT_CHECK(memcmp(store_rec, HEAD, sizeof HEAD) == 0);
    for (i = 0; i < 59u; i++) {
        const uint8_t *e = store_rec + 15u + 3u * i;
        TT_CHECK_EQ(e[0], i);
        TT_CHECK_EQ(e[1], i == 0u ? 0xB8 : i == 10u ? 0xCE : i == 58u ? 0x34 : 0);
        TT_CHECK_EQ(e[2], i == 0u ? 0x97 : i == 10u ? 0xFF : i == 58u ? 0x12 : 0);
    }
    TT_CHECK_EQ(store_rec[192], 0xA5);          /* nothing past the length it returns */
}

/* rec's first n bytes in a heap block of just n: under CI's address sanitizer a read past n stops the run */
static int store_decode_exact(const uint8_t *rec, uint32_t n, store_patch *p)
{
    uint8_t *b = malloc(n ? n : 1u);
    int r;
    if (!b) return -2;
    memcpy(b, rec, n);
    r = store_decode(n ? b : b + 1, n, p);
    free(b);
    return r;
}

/* A record cut anywhere is refused, reading none of what is past the cut; whole, it loads. */
TT_TEST(store_record_cut_short_is_refused)
{
    static store_patch in, out;
    uint32_t n, used;
    store_from_factory(3, &in);
    used = store_encode(&in, store_rec);
    for (n = 0; n < used; n++) TT_CHECK_EQ(store_decode_exact(store_rec, n, &out), -1);
    TT_CHECK_EQ(store_decode_exact(store_rec, used, &out), 0);
}

/* Fewer bytes than a header are refused whatever length they give, their entry count (past the end) unread. */
TT_TEST(store_record_shorter_than_its_header_is_refused)
{
    static store_patch out;
    uint32_t n, len;
    memset(store_rec, 0, sizeof store_rec);
    store_rec[1] = 1;
    for (n = 0; n < 15u; n++)
        for (len = 0; len < 256u; len++) {
            store_rec[0] = (uint8_t)len;
            TT_CHECK_EQ(store_decode_exact(store_rec, n, &out), -1);
        }
}

/* Every length with every entry count, in a whole slot's bytes: only a length that is its count's loads
 * (15 + 3 a count, within the slot). Every version but 1 is refused. */
TT_TEST(store_record_takes_only_its_own_length_count_and_version)
{
    static store_patch in, out;
    uint32_t len, count, ver, took = 0;
    store_from_factory(3, &in);
    (void)store_encode(&in, store_rec);
    for (len = 0; len < 256u; len++)
        for (count = 0; count < 256u; count++) {
            int want = len == 15u + 3u * count && len <= STORE_SLOT_BYTES ? 0 : -1;
            store_rec[0] = (uint8_t)len;
            store_rec[14] = (uint8_t)count;
            TT_CHECK_EQ(store_decode_exact(store_rec, STORE_SLOT_BYTES, &out), want);
            took += want == 0;
        }
    TT_CHECK_EQ(took, 78);                      /* 0..77 entries: the room docs/patches.md gives */
    for (ver = 0; ver < 256u; ver++) {
        (void)store_encode(&in, store_rec);
        store_rec[1] = (uint8_t)ver;
        TT_CHECK_EQ(store_decode_exact(store_rec, STORE_SLOT_BYTES, &out), ver == 1u ? 0 : -1);
    }
}

/* A refused record leaves p as it was. */
TT_TEST(store_refused_record_leaves_the_patch_alone)
{
    static store_patch in, out, before;
    store_from_factory(3, &in);
    (void)store_encode(&in, store_rec);
    store_rec[14]--;
    memset(&out, 0x55, sizeof out);
    memcpy(&before, &out, sizeof out);
    TT_CHECK_EQ(store_decode(store_rec, sizeof store_rec, &out), -1);
    TT_CHECK(memcmp(&out, &before, sizeof out) == 0);
}

/* Entries of any bytes load: every value in its param's range, whatever the tags (repeated, unknown). */
TT_TEST(store_any_entries_load_in_range)
{
    static store_patch in, out;
    uint32_t round, i, id, x = 1;
    store_from_factory(3, &in);
    for (round = 0; round < 2000u; round++) {
        (void)store_encode(&in, store_rec);
        store_rec[0] = 246;
        store_rec[14] = 77;
        for (i = 15; i < 246u; i++) {
            x = x * 1664525u + 1013904223u;
            store_rec[i] = (uint8_t)(x >> 24);
        }
        TT_CHECK_EQ(store_decode_exact(store_rec, 246, &out), 0);
        for (id = 0; id < FM_PARAM_COUNT; id++) {
            const fm_param_info *f = fm_param_info_get((uint16_t)id);
            TT_CHECK(out.v[id] >= f->min && out.v[id] <= f->max);
        }
    }
}

/* Name bytes are kept as saved, any of them: the codec refuses no patch for its name, and a name of all 12
 * bytes still ends. (The screen draws a box for a character it has no glyph for.) */
TT_TEST(store_name_bytes_come_back_as_saved)
{
    static store_patch in, out;
    static const char ODD[13] = "\x01\x7F\x80\xFF az~\n\"%/";
    store_from_factory(3, &in);
    memcpy(in.name, ODD, sizeof in.name);
    TT_CHECK_EQ(store_decode_exact(store_rec, store_encode(&in, store_rec), &out), 0);
    TT_CHECK(memcmp(out.name, ODD, 13) == 0);
    TT_CHECK_EQ(out.name[12], 0);
}

/* A value outside its param's range (a later firmware narrowed it) loads clamped into the range,
 * as the engine would take it: each entry set to 32767, then to -32768. The attack times are unsigned
 * 16-bit (#437): those two words read 32767 and 32768 ms there, inside their 0..40000, and 65535
 * loads clamped to 40000. */
TT_TEST(store_value_out_of_range_loads_clamped)
{
    static store_patch in, out;
    uint32_t id, used, e;
    int hi = 1, lo = 1;
    store_from_factory(7, &in);
    used = store_encode(&in, store_rec);
    for (e = 15; e < used; e += 3) { store_rec[e + 1u] = 0xFF; store_rec[e + 2u] = 0x7F; }
    TT_CHECK_EQ(store_decode(store_rec, used, &out), 0);
    for (id = 0; id < FM_PARAM_COUNT; id++)
        hi &= out.v[id] == (STORE_ATTACK(id) ? 32767 : fm_param_info_get((uint16_t)id)->max);
    for (e = 15; e < used; e += 3) { store_rec[e + 1u] = 0x00; store_rec[e + 2u] = 0x80; }
    TT_CHECK_EQ(store_decode(store_rec, used, &out), 0);
    for (id = 0; id < FM_PARAM_COUNT; id++)
        lo &= out.v[id] == (STORE_ATTACK(id) ? 32768 : fm_param_info_get((uint16_t)id)->min);
    TT_CHECK(hi);
    TT_CHECK(lo);
    for (e = 15; e < used; e += 3) { store_rec[e + 1u] = 0xFF; store_rec[e + 2u] = 0xFF; }
    TT_CHECK_EQ(store_decode(store_rec, used, &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_AMP_ATTACK_MS], 40000);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_ATTACK_MS], 40000);
}

/* The tags never move: a record saved today must load into the same params on every later firmware.
 * Tag n's param, by its engine name, as first released (append new tags at the end only). */
static const char *const STORE_TAG_NAMES[] = {
    "amp_attack_ms", "amp_decay_ms", "amp_sustain_permille", "amp_release_ms",
    "bend_range_semitones", "voice_mode", "unison_detune_cents", "osc1_wave",
    "osc1_pulse_width_pct", "osc1_octave", "osc1_fine_cents", "osc2_wave", "osc2_pulse_width_pct",
    "osc2_octave", "osc2_fine_cents", "osc2_level_permille", "chorus_mode", "lfo_wave",
    "lfo_rate_centihz", "lfo_delay_ms", "lfo_pitch_cents", "amp_velocity_pct", "lfo_pw_pct",
    "osc_sync", "osc_xmod_permille", "filter_cutoff_cents", "filter_resonance_permille",
    "filter_key_track_permille", "filter_env_attack_ms", "filter_env_decay_ms",
    "filter_env_sustain_permille", "filter_env_release_ms", "filter_env_amount_cents",
    "highpass_step", "osc2_coarse_semis", "osc_mix_env_permille", "osc_mix_env_source",
    "filter_env_source", "lfo_pitch_osc2_cents", "pitch_env_osc1_cents", "pitch_env_osc2_cents",
    "pitch_env_source", "pitch_env_dyna", "osc1_level_permille", "osc_ring", "filter_env_dyna",
    "amp_key_follow_permille", "filter_env_key_follow_permille", "amp_dyna", "osc_mix_env_dyna",
    "amp_level_permille", "setting_glide", "amp_gate", "wheel_pitch_cents", "wheel_pw_pct",
    "osc1_coarse_semis", "portamento_ms",
};

TT_TEST(store_tags_keep_their_params)
{
    uint32_t t, n = sizeof STORE_TAG_NAMES / sizeof STORE_TAG_NAMES[0];
    int same = 1;
    for (t = 0; t < n; t++)
        same &= store_tag_param(t) < FM_PARAM_COUNT &&
                strcmp(fm_param_info_get(store_tag_param(t))->name, STORE_TAG_NAMES[t]) == 0;
    TT_CHECK(same);
}

/* Every param has exactly one tag (a new param needs one, or it is never saved), and every range fits
 * the record's 16 bits, so a value saves exactly: int16, or for the attack times unsigned (#437). */
TT_TEST(store_every_param_has_one_tag_and_fits_16_bits)
{
    uint32_t id, t, hits;
    int ok = 1;
    for (id = 0; id < FM_PARAM_COUNT; id++) {
        const fm_param_info *in = fm_param_info_get((uint16_t)id);
        for (hits = 0, t = 0; t < 256u; t++) hits += store_tag_param(t) == id;
        ok &= hits == 1 && (STORE_ATTACK(id) ? in->min >= 0 && in->max <= 65535 : in->min >= -32768 && in->max <= 32767);
    }
    TT_CHECK(ok);
}

/* A RAM stand-in for fm1-dock's banks: up to 6 (the patches' 1, 2 and the patterns' 3, 4), each as saved
 * (len -1: not there); `fail` makes a save fail. */
typedef struct {
    uint8_t data[6][8176];
    int32_t len[6];
    int fail;
    int fail_erases;                    /* with fail: the bank is gone too, as an erase that went and a write that did not */
    int full;                           /* fm1-dock's 9 banks all taken: a bank not in flash yet can't be saved */
    uint32_t saves;
    uint32_t loads;
} store_fake;

static int store_fake_load(void *ctx, uint32_t idx, void *p, uint32_t n)
{
    store_fake *f = ctx;
    f->loads++;
    if (idx >= 6 || f->len[idx] < 0) return -1;
    memcpy(p, f->data[idx], n < (uint32_t)f->len[idx] ? n : (uint32_t)f->len[idx]);
    return f->len[idx];
}

static int store_fake_save(void *ctx, uint32_t idx, const void *p, uint32_t n)
{
    store_fake *f = ctx;
    if (idx < 6 && f->fail && f->fail_erases) f->len[idx] = -1;
    if (idx >= 6 || f->fail || n > 8176 || (f->full && f->len[idx] < 0)) return -1;
    memcpy(f->data[idx], p, n);
    f->len[idx] = (int32_t)n;
    f->saves++;
    return 0;
}

static store_fake store_flash;
static store_lib store_lib_a, store_lib_b;
static const store_io store_fake_io = { store_fake_load, store_fake_save, &store_flash };

static void store_flash_blank(void)
{
    uint32_t i;
    memset(&store_flash, 0xFF, sizeof store_flash);
    for (i = 0; i < 6; i++) store_flash.len[i] = -1;
    store_flash.fail = 0;
    store_flash.fail_erases = 0;
    store_flash.full = 0;
    store_flash.saves = 0;
    store_flash.loads = 0;
}

/* A patch saved to a user slot is there after a power cycle: a fresh library loads it from flash. */
TT_TEST(store_slot_survives_a_power_cycle)
{
    static store_patch in, out;
    uint32_t s, id;
    int same = 1;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    for (s = 0; s < STORE_USER_SLOTS; s += 21) {   /* 0, 21, 42, 63: both banks */
        store_from_factory(s % PATCH_COUNT, &in);
        same &= store_slot_write(&store_lib_a, &store_fake_io, s, &in) == 0;
    }
    store_lib_load(&store_lib_b, &store_fake_io);
    for (s = 0; s < STORE_USER_SLOTS; s += 21) {
        store_from_factory(s % PATCH_COUNT, &in);
        same &= store_slot_read(&store_lib_b, s, &out) == 0 && strcmp(out.name, in.name) == 0;
        for (id = 0; id < FM_PARAM_COUNT; id++) same &= out.v[id] == in.v[id];
    }
    TT_CHECK(same);
}

/* A unit that never saved has no banks: every slot reads empty, whatever was in RAM before. */
TT_TEST(store_slots_start_empty)
{
    static store_patch in, out;
    uint32_t s;
    int empty = 1;
    store_flash_blank();
    store_from_factory(1, &in);
    memset(&store_lib_b, 0, sizeof store_lib_b);
    for (s = 0; s < STORE_USER_SLOTS; s++)     /* stale records in RAM */
        (void)store_encode(&in, store_lib_b.img[s / STORE_BANK_SLOTS] + STORE_SLOT_BYTES * (s % STORE_BANK_SLOTS));
    store_lib_load(&store_lib_b, &store_fake_io);
    for (s = 0; s < STORE_USER_SLOTS; s++) empty &= store_slot_read(&store_lib_b, s, &out) == -1;
    TT_CHECK(empty);
}

/* A save that fails (no free bank, a flash error) says so, and the slot stays as it was: what RAM
 * shows is what flash holds. */
TT_TEST(store_failed_write_leaves_the_slot_as_it_was)
{
    static store_patch a, b, out;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    store_from_factory(2, &a);
    store_from_factory(9, &b);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 40, &a), 0);
    store_flash.fail = 1;
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 40, &b), -1);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 41, &b), -1);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 40, &out), 0);
    TT_CHECK(strcmp(out.name, a.name) == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 41, &out), -1);
}

/* A delete (#303) empties the slot, in flash too: after a power cycle it still reads empty, and the
 * other slots of its bank keep every byte (32 to a bank). */
TT_TEST(store_slot_clear_empties_it_for_good)
{
    static store_patch in, out;
    static uint8_t before[STORE_BANK_BYTES];
    uint32_t i;
    int same = 1;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    for (i = 32; i < 40; i++) {                 /* bank 2: slots 32..39 hold patches */
        store_from_factory(i % PATCH_COUNT, &in);
        TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, i, &in), 0);
    }
    memcpy(before, store_lib_a.img[1], STORE_BANK_BYTES);
    TT_CHECK_EQ(store_slot_clear(&store_lib_a, &store_fake_io, 35), 0);
    TT_CHECK(!store_slot_used(&store_lib_a, 35));
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK_EQ(store_slot_read(&store_lib_b, 35, &out), -1);
    for (i = 0; i < STORE_BANK_BYTES; i++)
        if (i / STORE_SLOT_BYTES != 35u % STORE_BANK_SLOTS)
            same &= store_lib_b.img[1][i] == before[i];
    TT_CHECK(same);
}

/* A delete whose save fails leaves the slot as it was. */
TT_TEST(store_failed_clear_leaves_the_slot_as_it_was)
{
    static store_patch a, out;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    store_from_factory(2, &a);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 12, &a), 0);
    store_flash.fail = 1;
    TT_CHECK_EQ(store_slot_clear(&store_lib_a, &store_fake_io, 12), -1);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 12, &out), 0);
    TT_CHECK(strcmp(out.name, a.name) == 0);
}

/* PRESETS goes through the user slots that hold a patch, in slot order, then P1..P32, then wraps;
 * empty slots are skipped (Eric, 2026-11-13), so a fresh unit browses P1..P32 alone. */
TT_TEST(store_presets_ring_skips_empty_slots)
{
    static store_patch in;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    (void)play_init(&ui_p);
    ui_p.now.lib = &store_lib_a;
    ui_init(&ui_u, &ui_p);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), PLAY_PROG_P);    /* P32 -> P1 */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P, -1), PLAY_PROG_P + PATCH_COUNT - 1u);    /* P1 -> P32 */
    store_from_factory(4, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 9, &in), 0);               /* slot 22 */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), 9u);             /* P32 -> 22 */
    TT_CHECK_EQ(play_prog_step(&ui_p, 9, 1), PLAY_PROG_P);                                 /* 22 -> P1 */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P, -1), 9u);                               /* P1 -> 22 */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + 2u, 4), PLAY_PROG_P + 6u);             /* +4: P3 -> P7 */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + 30u, 4), PLAY_PROG_P + 1u);            /* P31 -> P32, 22, P1, P2 */
}

/* A PRESETS click onto a saved slot loads it: the engine gets the slot's values, the program and
 * name follow, and it is not edited. Back to P1 the factory patch loads as before. */
TT_TEST(store_presets_loads_a_user_slot)
{
    static store_patch in;
    char name[STORE_NAME_LEN + 1u];
    uint32_t id, k;
    int same = 1;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    (void)play_init(&ui_p);
    ui_p.now.lib = &store_lib_a;
    ui_init(&ui_u, &ui_p);
    store_from_factory(4, &in);
    memcpy(in.name, "MY PAD", 7);
    in.v[FM_PARAM_FILTER_RESONANCE] = 612;
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 9, &in), 0);
    TT_CHECK_EQ(play_load_prog(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u), 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 100);
    TT_CHECK_EQ(play_prog(&ui_p), 9u);
    play_prog_name(&ui_p, name);
    TT_CHECK(strcmp(name, "MY PAD") == 0);
    TT_CHECK(!play_edited(&ui_p));
    for (k = 0; k < 64; k++) { memset(ui_out, 0, sizeof ui_out); play_render(&ui_p, ui_out, PLAY_BLOCK); }
    for (id = 0; id < FM_PARAM_COUNT; id++) same &= fm_engine_get_param(&ui_p.engine, (uint16_t)id) == in.v[id];
    TT_CHECK(same);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 200);
    TT_CHECK_EQ(play_prog(&ui_p), PLAY_PROG_P);
    TT_CHECK(play_patch(&ui_p) == &PATCHES[0]);
    play_prog_name(&ui_p, name);
    TT_CHECK(strcmp(name, PATCHES[0].name) == 0);
}

/* A program's number as the screen shows it: user bank A 11..88 and B 11..48 (two digits 1..8, after
 * the bank's letter), the P group after them. */
TT_TEST(store_program_numbers_read_like_the_panel)
{
    char s[8];
    TT_CHECK_EQ(PLAY_PROG_P, 96u);
    ui_prog_number(0, s);   TT_CHECK(strcmp(s, "A11") == 0);
    ui_prog_number(7, s);   TT_CHECK(strcmp(s, "A18") == 0);
    ui_prog_number(9, s);   TT_CHECK(strcmp(s, "A22") == 0);
    ui_prog_number(10, s);  TT_CHECK(strcmp(s, "A23") == 0);
    ui_prog_number(63, s);  TT_CHECK(strcmp(s, "A88") == 0);
    ui_prog_number(64, s);  TT_CHECK(strcmp(s, "B11") == 0);
    ui_prog_number(73, s);  TT_CHECK(strcmp(s, "B22") == 0);
    ui_prog_number(95, s);  TT_CHECK(strcmp(s, "B48") == 0);
    ui_prog_number(PLAY_PROG_P, s);       TT_CHECK(strcmp(s, "P1") == 0);
    ui_prog_number(PLAY_PROG_P + 31u, s); TT_CHECK(strcmp(s, "P32") == 0);
}

/* MIDI program change n and the program it names: PC 0..63 bank A 11..88 and PC 64..95 P1..P32, as
 * before bank B; PC 96..127 bank B 11..48. Both ways, every PC once. */
TT_TEST(store_program_change_numbers_keep_a_and_p_where_they_were)
{
    uint32_t pc, seen = 0;
    TT_CHECK_EQ(play_pc_prog(0), 0u);
    TT_CHECK_EQ(play_pc_prog(63), 63u);
    TT_CHECK_EQ(play_pc_prog(64), PLAY_PROG_P);
    TT_CHECK_EQ(play_pc_prog(95), PLAY_PROG_P + 31u);
    TT_CHECK_EQ(play_pc_prog(96), 64u);
    TT_CHECK_EQ(play_pc_prog(127), 95u);
    TT_CHECK_EQ(play_pc_prog(128), PLAY_PROGS);             /* none */
    for (pc = 0; pc < 128u; pc++)
        seen += play_prog_pc(play_pc_prog(pc)) == pc;
    TT_CHECK_EQ(seen, 128u);
}

/* The module's init stays fixed work: attaching the store reads no flash. The first main-loop tick
 * loads banks 1, 2 and 5, once; until then there are no user slots (PRESETS browses the P group). */
TT_TEST(store_loads_on_the_first_tick_not_at_init)
{
    static store_patch in;
    store_flash_blank();
    store_from_factory(4, &in);
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK_EQ(store_slot_write(&store_lib_b, &store_fake_io, 9, &in), 0);   /* a slot saved before */
    store_flash.loads = 0;
    (void)play_init(&ui_p);
    TT_CHECK(!play_store_pending(&ui_p));
    play_attach_store(&ui_p, &store_lib_a, &store_fake_io);
    TT_CHECK(play_store_pending(&ui_p));       /* the user slots wait for the first draws */
    TT_CHECK_EQ(store_flash.loads, 0u);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), PLAY_PROG_P);
    TT_CHECK_EQ(play_store_tick(&ui_p), 1u);   /* one bank a draw: each read is one draw call's work */
    TT_CHECK_EQ(store_flash.loads, 1u);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), PLAY_PROG_P);   /* not yet */
    TT_CHECK_EQ(play_store_tick(&ui_p), 1u);
    TT_CHECK_EQ(store_flash.loads, 2u);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), PLAY_PROG_P);   /* bank B: not yet */
    TT_CHECK_EQ(play_store_tick(&ui_p), 1u);
    TT_CHECK_EQ(store_flash.loads, 3u);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), 9u);
    TT_CHECK(!play_store_pending(&ui_p));
    TT_CHECK_EQ(play_store_tick(&ui_p), 0u);   /* (no pattern slots attached) */
    TT_CHECK_EQ(store_flash.loads, 3u);
}

static void run_patch_store_tests(void)
{
    TT_RUN(store_slot_clear_empties_it_for_good);
    TT_RUN(store_failed_clear_leaves_the_slot_as_it_was);
    TT_RUN(store_slot_from_before_the_spike_keeps_its_waves);
    TT_RUN(store_old_key_follow_loads_as_its_position);
    TT_RUN(store_attack_past_int16_round_trips);
    TT_RUN(patch_table_attack_past_int16_reads_back);
    TT_RUN(store_record_round_trips_every_factory_patch);
    TT_RUN(store_record_from_older_firmware_loads_new_params_at_their_default);
    TT_RUN(store_record_from_newer_firmware_skips_unknown_params);
    TT_RUN(store_empty_or_damaged_slot_reads_empty);
    TT_RUN(store_record_bytes_are_as_documented);
    TT_RUN(store_record_cut_short_is_refused);
    TT_RUN(store_record_shorter_than_its_header_is_refused);
    TT_RUN(store_record_takes_only_its_own_length_count_and_version);
    TT_RUN(store_refused_record_leaves_the_patch_alone);
    TT_RUN(store_any_entries_load_in_range);
    TT_RUN(store_name_bytes_come_back_as_saved);
    TT_RUN(store_value_out_of_range_loads_clamped);
    TT_RUN(store_tags_keep_their_params);
    TT_RUN(store_every_param_has_one_tag_and_fits_16_bits);
    TT_RUN(store_slot_survives_a_power_cycle);
    TT_RUN(store_slots_start_empty);
    TT_RUN(store_failed_write_leaves_the_slot_as_it_was);
    TT_RUN(store_presets_ring_skips_empty_slots);
    TT_RUN(store_presets_loads_a_user_slot);
    TT_RUN(store_program_numbers_read_like_the_panel);
    TT_RUN(store_program_change_numbers_keep_a_and_p_where_they_were);
    TT_RUN(store_loads_on_the_first_tick_not_at_init);
}
