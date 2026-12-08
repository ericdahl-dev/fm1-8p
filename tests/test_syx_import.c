/* The SysEx import (firmware/syx_import.c): a file of JX-8P tones from the computer into the user
 * slots, frame by frame as fm1-dock hands them over. Synthetic tones only: the factory dump's. */
#include "../firmware/syx_import.h"
#include "../firmware/jx8p_tables.h"

static syx_import syx_im;
static uint8_t syx_file[SYX_FILE_MAX + 64u];

/* A fresh unit with the user slots on the RAM flash, read */
static void syx_setup(void)
{
    store_flash_blank();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &store_lib_a, &store_fake_io);
    while (play_store_tick(&ui_p)) {}
    syx_init(&syx_im);
}

/* factory tone t (0..31) as an APR message at f, on MIDI channel ch: its length */
static uint32_t syx_apr(uint8_t *f, uint32_t t, uint32_t ch)
{
    static uint8_t d[40][JX8P_APR_DATA];
    static const uint8_t head[7] = {0xF0, 0x41, 0x35, 0x00, 0x21, 0x20, 0x01};
    (void)factory_aprs(d, 40);
    memcpy(f, head, 7);
    f[3] = (uint8_t)ch;
    memcpy(f + 7, d[t], JX8P_APR_DATA);
    f[JX8P_APR_LEN - 1u] = 0xF7;
    return JX8P_APR_LEN;
}

/* a program write (F0 41 34 .. F7, 11 bytes), as a bank dump has after each tone */
static uint32_t syx_pw(uint8_t *f, uint32_t prog)
{
    static const uint8_t pw[11] = {0xF0, 0x41, 0x34, 0x0F, 0x21, 0x20, 0x01, 0x00, 0x00, 0x02, 0xF7};
    memcpy(f, pw, 11);
    f[8] = (uint8_t)prog;
    return 11;
}

static void syx_put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
}

/* the frames of a file, as tools/dock.py send makes them: 'B' [size][arg], 'D' [at][256 bytes at most]
 * in order, 'E'. The first answer that is not 0, or 0. */
static int syx_send(const uint8_t *f, uint32_t size, uint32_t arg, uint32_t chunk)
{
    uint8_t fr[5u + 256u];
    uint32_t at;
    int rc;
    fr[0] = 'B';
    syx_put32(fr + 1, size);
    syx_put32(fr + 5, arg);
    if ((rc = syx_data(&syx_im, &ui_p, fr, 9, 0)) != 0)
        return rc;
    for (at = 0; at < size; at += chunk) {
        uint32_t k = size - at < chunk ? size - at : chunk;
        fr[0] = 'D';
        syx_put32(fr + 1, at);
        memcpy(fr + 5, f + at, k);
        if ((rc = syx_data(&syx_im, &ui_p, fr, 5u + k, 0)) != 0)
            return rc;
    }
    fr[0] = 'E';
    return syx_data(&syx_im, &ui_p, fr, 1, 0);
}

/* user slot s's name in a library loaded fresh from flash ("": empty) */
static const char *syx_flash_name(uint32_t s)
{
    static store_patch out;
    store_lib_load(&store_lib_b, &store_fake_io);
    if (store_slot_read(&store_lib_b, s, &out) != 0)
        return "";
    return out.name;
}

/* A bank dump's tones (program writes between them) sent with --arg 11 go into slots 11, 12, ...
 * in RAM at once; flash gets their bank once, on the first tick while nothing sounds. */
TT_TEST(syx_a_dump_fills_the_slots_from_arg_and_writes_the_bank_once)
{
    static store_patch out;
    uint32_t n = 0;
    syx_setup();
    n += syx_apr(syx_file + n, 0, 0x0F);
    n += syx_pw(syx_file + n, 0);
    n += syx_apr(syx_file + n, 1, 0x0F);
    n += syx_pw(syx_file + n, 1);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 0, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[0].name) == 0);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 1, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[1].name) == 0);
    TT_CHECK(!patch_now_slot_used(play_program(&ui_p), 2));
    TT_CHECK_EQ(store_flash.saves, 0u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK(strcmp(syx_flash_name(1), PATCHES[1].name) == 0);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 1u);
}

/* ENV ATTACK 127 on both envelopes (PG-8X's 38.84 s, past int16's 32767 ms: carried as an unsigned 16-bit ms,
 * #437) comes in as the converter's attack time, in RAM and through flash: a slot read back from a library loaded
 * fresh holds it, not a wrapped negative clamped to 0. */
TT_TEST(syx_attack_127_imports_and_round_trips_past_int16)
{
    static store_patch out;
    const int32_t want = JX8P_AT_U(JX8P_ATTACK_MS, 127);
    uint32_t n;
    syx_setup();
    n = syx_apr(syx_file, 0, 0x0F);
    syx_file[7 + 47] = 127;                                   /* ENV-1 ATTACK */
    syx_file[7 + 52] = 127;                                   /* ENV-2 ATTACK */
    TT_CHECK(want > 32767);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 0, &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_ATTACK_MS], want);
    TT_CHECK_EQ(out.v[FM_PARAM_AMP_ATTACK_MS], want);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK_EQ(store_slot_read(&store_lib_b, 0, &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_ENV_ATTACK_MS], want);
    TT_CHECK_EQ(out.v[FM_PARAM_AMP_ATTACK_MS], want);
}

/* n factory tones (t, t+1, ... wrapping at 32) as single APR messages from f: the length */
static uint32_t syx_tones(uint8_t *f, uint32_t t, uint32_t n)
{
    uint32_t len = 0, i;
    for (i = 0; i < n; i++)
        len += syx_apr(f + len, (t + i) % 32u, 0);
    return len;
}

/* user slots s0..s1 (0..63, both in) all empty in RAM */
static int syx_empty(uint32_t s0, uint32_t s1)
{
    for (; s0 <= s1; s0++)
        if (patch_now_slot_used(play_program(&ui_p), s0))
            return 0;
    return 1;
}

/* --arg is a slot as the panel numbers it: bank A 11..88 as before, bank B 11..48 as 111..148 (two
 * digits 1..8 each). None given (0), or a number that is no slot, and nothing is taken; B48 is the
 * last slot. */
TT_TEST(syx_arg_is_a_panel_slot_and_none_is_refused)
{
    static store_patch out;
    static const uint32_t bad[] = {0, 1, 10, 19, 20, 80, 89, 90, 91, 99, 100, 110, 119, 149, 150, 151, 158, 188,
                                   211, 251};
    uint32_t n, i;
    syx_setup();
    n = syx_tones(syx_file, 0, 1);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
        TT_CHECK_EQ(syx_send(syx_file, n, bad[i], 256), SYX_E_SLOT);
    TT_CHECK(syx_empty(0, 63));
    TT_CHECK_EQ(syx_send(syx_file, n, 88, 256), SYX_OK);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 63, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[0].name) == 0);
    TT_CHECK(syx_empty(0, 62));
    TT_CHECK_EQ(syx_send(syx_file, n, 0, 256), SYX_E_BUSY);   /* (63's bank still waits) */
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    syx_init(&syx_im);
    TT_CHECK_EQ(syx_send(syx_file, n, 0, 256), SYX_E_SLOT);
    TT_CHECK_EQ(syx_send(syx_file, n, 21, 256), SYX_OK);       /* 21 is slot 9 */
    TT_CHECK(patch_now_slot_used(play_program(&ui_p), 8));
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(syx_send(syx_file, n, 148, 256), SYX_OK);      /* B48 is slot 95 */
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 95, &out), 0);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(syx_send(syx_file, n, 111, 256), SYX_OK);      /* B11 is slot 64 */
    TT_CHECK(patch_now_slot_used(play_program(&ui_p), 64));
}

/* Tones past A88 go on into bank B (B11, B12, ...); past B48 they are left out (counted). Only the
 * banks they went into are written. */
TT_TEST(syx_tones_past_88_are_left_out)
{
    static store_patch out;
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 10);
    TT_CHECK_EQ(syx_send(syx_file, n, 81, 256), SYX_OK);
    TT_CHECK_EQ(syx_im.count, 10u);
    TT_CHECK_EQ(syx_im.dropped, 0u);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 64, &out), 0);          /* B11 */
    TT_CHECK(strcmp(out.name, PATCHES[8].name) == 0);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 65, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[9].name) == 0);
    TT_CHECK(!patch_now_slot_used(play_program(&ui_p), 66));
    while (syx_tick(&syx_im, &ui_p) == SYX_TICK_NONE) {}
    TT_CHECK_EQ(store_flash.len[1], -1);                          /* A11..A48 not touched */
    TT_CHECK(store_flash.len[2] > 0 && store_flash.len[5] > 0);
    TT_CHECK_EQ(store_flash.len[3], -1);                          /* nor the patterns' banks */
    TT_CHECK_EQ(store_flash.len[4], -1);
    syx_setup();
    n = syx_tones(syx_file, 0, 10);
    TT_CHECK_EQ(syx_send(syx_file, n, 141, 256), SYX_OK);         /* B41..B48: 8 in, 2 left out */
    TT_CHECK_EQ(syx_im.count, 8u);
    TT_CHECK_EQ(syx_im.dropped, 2u);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 95, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[7].name) == 0);
    syx_setup();
    n = syx_tones(syx_file, 0, 8);
    TT_CHECK_EQ(syx_send(syx_file, n, 81, 256), SYX_OK);       /* A81..A88: bank 2 alone */
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 56, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[0].name) == 0);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 63, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[7].name) == 0);
    TT_CHECK(syx_empty(0, 55));
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK_EQ(store_flash.len[1], -1);       /* bank 1 (slots 11..48) never written */
}

/* Tones across both banks: each is written once, on its own tick (one stall at a time), and
 * WRITTEN comes with the last. */
TT_TEST(syx_tones_across_both_banks_write_each_once)
{
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 16);
    TT_CHECK_EQ(syx_send(syx_file, n, 41, 256), SYX_OK);  /* 41..48, 51..58 */
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(store_flash.saves, 2u);
    TT_CHECK(strcmp(syx_flash_name(31), PATCHES[7].name) == 0);
    TT_CHECK(strcmp(syx_flash_name(32), PATCHES[8].name) == 0);
    TT_CHECK(strcmp(syx_flash_name(39), PATCHES[15].name) == 0);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 2u);
}

/* A garbled file is taken not at all: a tone one byte short, one with a byte past 7 bits, a message
 * the file ends in without its F7. Nothing changes in RAM or flash. */
TT_TEST(syx_a_garbled_file_is_taken_not_at_all)
{
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 3);
    memmove(syx_file + 2u * JX8P_APR_LEN - 2u, syx_file + 2u * JX8P_APR_LEN - 1u, JX8P_APR_LEN + 1u);
    TT_CHECK_EQ(syx_send(syx_file, n - 1u, 11, 256), SYX_E_GARBLED);   /* tone 2: 66 bytes */
    n = syx_tones(syx_file, 0, 3);
    syx_file[JX8P_APR_LEN + 30u] = 0x80;
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_E_GARBLED);
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(syx_send(syx_file, n - 1u, 11, 256), SYX_E_GARBLED);   /* no last F7 */
    TT_CHECK(syx_empty(0, 63));
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 0u);
    n = syx_tones(syx_file, 0, 3);                                       /* and a good one after */
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(syx_im.count, 3u);
}

/* A file with no tone in it (program writes only, or other makers' messages) is refused. */
TT_TEST(syx_a_file_without_tones_is_refused)
{
    uint32_t n = 0;
    static const uint8_t other[6] = {0xF0, 0x43, 0x10, 0x01, 0x02, 0xF7};
    syx_setup();
    n += syx_pw(syx_file + n, 0);
    memcpy(syx_file + n, other, sizeof other);
    n += (uint32_t)sizeof other;
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_E_NONE);
    TT_CHECK_EQ(syx_send(syx_file, 0, 11, 256), SYX_E_NONE);
    TT_CHECK(syx_empty(0, 63));
}

/* However the file is cut into chunks (a tone split at every byte), it comes out the same. */
TT_TEST(syx_any_chunking_gives_the_same_slots)
{
    static store_patch out;
    uint32_t n, chunk;
    for (chunk = 1; chunk <= 140u; chunk++) {
        syx_setup();
        n = syx_tones(syx_file, 5, 3);
        n += syx_pw(syx_file + n, 3);
        TT_CHECK_EQ(syx_send(syx_file, n, 11, chunk), SYX_OK);
        TT_CHECK_EQ(syx_im.count, 3u);
        TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 2, &out), 0);
        TT_CHECK(strcmp(out.name, PATCHES[7].name) == 0);
    }
}

/* fm1-dock's sender sends a chunk again when no answer came: taken again, the same. A chunk past
 * what came (one lost), a 'D' or 'E' with no 'B', an 'E' before the end, and a file over the limit
 * are refused, and the file with them. */
TT_TEST(syx_frames_out_of_order_are_refused)
{
    uint8_t fr[5u + 64u];
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 1);
    fr[0] = 'D'; syx_put32(fr + 1, 0); memcpy(fr + 5, syx_file, 10);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 15, 0), SYX_E_ORDER);       /* no 'B' */
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_ORDER);
    fr[0] = 'B'; syx_put32(fr + 1, n); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 0); memcpy(fr + 5, syx_file, 40);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 45, 0), SYX_OK);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 45, 0), SYX_OK);            /* sent again */
    syx_put32(fr + 1, 40); memcpy(fr + 5, syx_file + 40, n - 40u);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 5u + n - 40u, 0), SYX_OK);
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_OK);
    TT_CHECK_EQ(syx_im.count, 1u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    syx_setup();
    fr[0] = 'B'; syx_put32(fr + 1, n); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 1); memcpy(fr + 5, syx_file + 1, 10);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 15, 0), SYX_E_ORDER);       /* a gap */
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_ORDER);        /* (the file went with it) */
    fr[0] = 'B'; syx_put32(fr + 1, n); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 0); memcpy(fr + 5, syx_file, 40);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 45, 0), SYX_OK);
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_SHORT);
    fr[0] = 'B'; syx_put32(fr + 1, 40); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 0); memcpy(fr + 5, syx_file, 41);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 46, 0), SYX_E_BIG);         /* past its size */
    fr[0] = 'B'; syx_put32(fr + 1, SYX_FILE_MAX + 1u); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_E_BIG);
    fr[0] = 'B'; syx_put32(fr + 1, SYX_FILE_MAX); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'X';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_FRAME);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 0, 0), SYX_E_FRAME);
    TT_CHECK(syx_empty(0, 63));
    TT_CHECK_EQ(store_flash.saves, 0u);
}

/* The bank waits while anything sounds (a save stalls the sound ~100 ms), then goes on the first
 * silent tick. */
TT_TEST(syx_the_write_waits_for_silence)
{
    uint32_t n, k;
    syx_setup();
    n = syx_tones(syx_file, 0, 2);
    play_note(&ui_p, 60, 100);
    save_render(1);
    TT_CHECK(!play_silent(&ui_p));
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    for (k = 0; k < 50; k++)
        TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 0u);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 2000 && !play_silent(&ui_p); k++) save_render(1);
    TT_CHECK(play_silent(&ui_p));
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(store_flash.saves, 1u);
}

/* Busy: before the slots are read (the boot), while the UI says so (SAVE open or waiting), and while
 * an import still waits to be written. At 'E' too, if it became busy meanwhile. */
TT_TEST(syx_busy_refuses_the_file)
{
    uint8_t fr[16];
    uint32_t n;
    store_flash_blank();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &store_lib_a, &store_fake_io);   /* not read yet */
    syx_init(&syx_im);
    n = syx_tones(syx_file, 0, 1);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_E_BUSY);
    syx_setup();
    fr[0] = 'B'; syx_put32(fr + 1, n); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 1), SYX_E_BUSY);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 0);
    {
        uint8_t big[5u + JX8P_APR_LEN];
        memcpy(big, fr, 5);
        memcpy(big + 5, syx_file, n);
        TT_CHECK_EQ(syx_data(&syx_im, &ui_p, big, 5u + n, 0), SYX_OK);
    }
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 1), SYX_E_BUSY);
    TT_CHECK(syx_empty(0, 63));
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(syx_send(syx_file, n, 21, 256), SYX_E_BUSY);   /* the first still waits */
    TT_CHECK(!patch_now_slot_used(play_program(&ui_p), 8));
}

/* A bank that fails to write: FAILED, and its slots hold what flash has (the patch saved there
 * before), not the import. */
TT_TEST(syx_a_failed_write_leaves_the_slots_as_flash_has_them)
{
    static store_patch keep, out;
    uint32_t n, i;
    syx_setup();
    patch_values(&PATCHES[20], keep.v);
    memcpy(keep.name, "KEEP ME", 8);
    for (i = 8; i <= STORE_NAME_LEN; i++) keep.name[i] = 0;
    TT_CHECK_EQ(patch_now_slot_write(play_program(&ui_p), 1, &keep), 0);
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 1, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[1].name) == 0);
    store_flash.fail = 1;
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 1, &out), 0);
    TT_CHECK(strcmp(out.name, "KEEP ME") == 0);
    TT_CHECK(!patch_now_slot_used(play_program(&ui_p), 0));
    store_flash.fail = 0;
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);        /* not busy after */
}

/* An import over the slot playing: the sound stays, no longer that slot's patch (as a delete, #303) */
TT_TEST(syx_an_import_over_the_slot_playing_leaves_it_edited)
{
    static store_patch keep;
    uint32_t n, i;
    syx_setup();
    patch_values(&PATCHES[20], keep.v);
    memcpy(keep.name, "KEEP ME", 8);
    for (i = 8; i <= STORE_NAME_LEN; i++) keep.name[i] = 0;
    TT_CHECK_EQ(patch_now_slot_write(play_program(&ui_p), 2, &keep), 0);
    TT_CHECK_EQ(play_load_prog(&ui_p, 2), 0);
    TT_CHECK_EQ(patch_now_gone(play_program(&ui_p)), 0u);
    n = syx_tones(syx_file, 0, 2);
    TT_CHECK_EQ(syx_send(syx_file, n, 12, 256), SYX_OK);       /* 12, 13: slot 2 is 13 */
    TT_CHECK_EQ(patch_now_gone(play_program(&ui_p)), 1u);
}

/* The screen's note: what went where once flash has it, or that it did not; each refusal's reason.
 * Each fits the footer (28 characters, ui_hammer's). */
TT_TEST(syx_notes_say_what_went_where_and_why_not)
{
    char s[32];
    int code;
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 2);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORTED 2 A11-A12") == 0);
    syx_setup();
    n = syx_tones(syx_file, 0, 32);
    TT_CHECK_EQ(syx_send(syx_file, n, 51, 256), SYX_OK);
    (void)syx_tick(&syx_im, &ui_p);
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORTED 32 A51-A88") == 0);
    syx_setup();
    n = syx_tones(syx_file, 0, 12);
    TT_CHECK_EQ(syx_send(syx_file, n, 77, 256), SYX_OK);   /* A77, A78, A81..A88, B11, B12 */
    while (syx_tick(&syx_im, &ui_p) == SYX_TICK_NONE) {}
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORTED 12 A77-B12") == 0);
    syx_setup();
    n = syx_tones(syx_file, 0, 2);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    store_flash.fail = 1;
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORT NOT SAVED") == 0);
    TT_CHECK(strcmp(syx_refusal(SYX_E_SLOT), "IMPORT: NO SLOT (A11..B48)") == 0);
    TT_CHECK(strcmp(syx_refusal(SYX_E_GARBLED), "IMPORT: BAD FILE") == 0);
    TT_CHECK(strcmp(syx_refusal(SYX_E_NONE), "IMPORT: NO JX-8P TONES") == 0);
    TT_CHECK(strcmp(syx_refusal(SYX_E_BUSY), "IMPORT: BUSY, TRY AGAIN") == 0);
    TT_CHECK(strcmp(syx_refusal(SYX_E_BIG), "IMPORT: FILE TOO BIG") == 0);
    for (code = 1; code <= SYX_E_SHORT; code++) {
        TT_CHECK(strncmp(syx_refusal(code), "IMPORT", 6) == 0);
        TT_CHECK(strlen(syx_refusal(code)) <= 28u);
    }
    TT_CHECK(strcmp(syx_refusal(SYX_E_FRAME), syx_refusal(SYX_E_SHORT)) == 0);   /* a broken send */
    TT_CHECK(strcmp(syx_refusal(SYX_E_ORDER), syx_refusal(SYX_E_SHORT)) == 0);
}

/* The UI's side: the note as the banner (copied: the module's buffer is used again), and busy while
 * SAVE is open or waits to write. */
TT_TEST(syx_the_ui_shows_the_note_and_is_busy_in_save)
{
    char s[32] = "IMPORTED 2 11-12";
    save_setup();
    ui_note(&ui_u, s, 5000);
    s[0] = 'X';
    TT_CHECK(strcmp(ui_banner(&ui_u), "IMPORTED 2 11-12") == 0);
    TT_CHECK(ui_u.dirty & UI_D_FOOT);
    TT_CHECK(!ui_import_busy(&ui_u));
    save_tap(UI_BTN_SAVE, 6000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(ui_import_busy(&ui_u));
    ui_u.state = UI_EDIT;
    ui_u.save_waiting = 1;
    TT_CHECK(ui_import_busy(&ui_u));
}

/* Switched away (release: the notes are cut) with a bank still waiting: it is written then, sounding
 * or not, as the RAM slots go with the module; the file half sent goes too. */
TT_TEST(syx_release_writes_what_waits)
{
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 16);
    play_note(&ui_p, 60, 100);
    save_render(1);
    TT_CHECK_EQ(syx_send(syx_file, n, 41, 256), SYX_OK);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    syx_flush(&syx_im, &ui_p);
    TT_CHECK_EQ(store_flash.saves, 2u);
    TT_CHECK(strcmp(syx_flash_name(39), PATCHES[15].name) == 0);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 2u);
    TT_CHECK_EQ(syx_im.open, 0u);
}

/* A write that fails after its erase leaves no bank in flash: then RAM keeps the slots (the old ones
 * and the import's: their only copy), not empty ones read from nothing (FW review, finding 1); and
 * the slot playing, if in that bank, is no longer what it holds. */
TT_TEST(syx_a_write_that_erased_the_bank_keeps_ram)
{
    static store_patch keep, out;
    uint32_t n, i;
    syx_setup();
    patch_values(&PATCHES[20], keep.v);
    memcpy(keep.name, "KEEP ME", 8);
    for (i = 8; i <= STORE_NAME_LEN; i++) keep.name[i] = 0;
    TT_CHECK_EQ(patch_now_slot_write(play_program(&ui_p), 9, &keep), 0);   /* 22: not imported over */
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    store_flash.fail = store_flash.fail_erases = 1;
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 9, &out), 0);
    TT_CHECK(strcmp(out.name, "KEEP ME") == 0);
    TT_CHECK_EQ(patch_now_slot_read(play_program(&ui_p), 0, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[0].name) == 0);
}

/* A failed write reloads what flash has; the slot playing, in that bank, then isn't what it holds. */
TT_TEST(syx_a_failed_write_under_the_slot_playing_leaves_it_edited)
{
    static store_patch keep;
    uint32_t n, i;
    syx_setup();
    patch_values(&PATCHES[20], keep.v);
    memcpy(keep.name, "KEEP ME", 8);
    for (i = 8; i <= STORE_NAME_LEN; i++) keep.name[i] = 0;
    TT_CHECK_EQ(patch_now_slot_write(play_program(&ui_p), 20, &keep), 0);  /* (bank 1 in flash) */
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(play_load_prog(&ui_p, 1), 0);                  /* the imported 12, loaded */
    TT_CHECK_EQ(patch_now_gone(play_program(&ui_p)), 0u);
    store_flash.fail = 1;
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    TT_CHECK(!patch_now_slot_used(play_program(&ui_p), 1));
    TT_CHECK_EQ(patch_now_gone(play_program(&ui_p)), 1u);
}

/* Two banks, one written and one not: the note says part was saved. */
TT_TEST(syx_one_bank_of_two_failed_says_part_saved)
{
    char s[32];
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 16);
    TT_CHECK_EQ(syx_send(syx_file, n, 41, 256), SYX_OK);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    store_flash.fail = 1;
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORT PART SAVED") == 0);
}

/* Other F0 41 35 messages (another level or format than a JX-8P tone's 21 20 01) are skipped as
 * jx8p.py skips them; a 21 20 01 tone of the wrong length is still garbled. A file of exactly the
 * limit is taken; a 'D' at the end with no bytes is fine. */
TT_TEST(syx_other_roland_messages_are_skipped)
{
    static const uint8_t other[12] = {0xF0, 0x41, 0x35, 0x00, 0x24, 0x20, 0x01, 1, 2, 3, 4, 0xF7};
    uint8_t fr[16];
    uint32_t n = 0;
    syx_setup();
    memcpy(syx_file, other, sizeof other);
    n += (uint32_t)sizeof other;
    n += syx_tones(syx_file + n, 0, 2);
    TT_CHECK_EQ(syx_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(syx_im.count, 2u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    syx_setup();
    memset(syx_file, 0, SYX_FILE_MAX);
    (void)syx_tones(syx_file + SYX_FILE_MAX - JX8P_APR_LEN, 0, 1);
    TT_CHECK_EQ(syx_send(syx_file, SYX_FILE_MAX, 11, 256), SYX_OK);
    TT_CHECK_EQ(syx_im.count, 1u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    syx_setup();
    n = syx_tones(syx_file, 0, 1);
    fr[0] = 'B'; syx_put32(fr + 1, n); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    {
        uint8_t d[5u + JX8P_APR_LEN];
        d[0] = 'D'; syx_put32(d + 1, 0); memcpy(d + 5, syx_file, n);
        TT_CHECK_EQ(syx_data(&syx_im, &ui_p, d, 5u + n, 0), SYX_OK);
    }
    fr[0] = 'D'; syx_put32(fr + 1, n);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 5, 0), SYX_OK);
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_OK);
}

/* A sender that gets no answers (the DIN jack, a page that goes on) sends the rest of a refused file:
 * those frames are refused too, but quietly (syx_import.quiet), so the screen keeps the first reason
 * (fm1-live run 3: NO SLOT gave way to SEND BROKE OFF). A new 'B' starts afresh. */
TT_TEST(syx_frames_after_a_refusal_are_refused_quietly)
{
    uint8_t fr[16];
    syx_setup();
    fr[0] = 'B'; syx_put32(fr + 1, 67); syx_put32(fr + 5, 0);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_E_SLOT);
    TT_CHECK_EQ(syx_im.quiet, 0u);
    fr[0] = 'D'; syx_put32(fr + 1, 0);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_E_ORDER);
    TT_CHECK_EQ(syx_im.quiet, 1u);
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_ORDER);
    TT_CHECK_EQ(syx_im.quiet, 1u);
    fr[0] = 'B'; syx_put32(fr + 1, 67); syx_put32(fr + 5, 11);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_OK);
    fr[0] = 'D'; syx_put32(fr + 1, 5);
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 9, 0), SYX_E_ORDER);   /* a gap: news */
    TT_CHECK_EQ(syx_im.quiet, 0u);
    fr[0] = 'E';
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_ORDER);
    TT_CHECK_EQ(syx_im.quiet, 1u);
    syx_setup();
    fr[0] = 'E';                                                     /* a stray 'E', nothing before */
    TT_CHECK_EQ(syx_data(&syx_im, &ui_p, fr, 1, 0), SYX_E_ORDER);
    TT_CHECK_EQ(syx_im.quiet, 0u);
}

/* Switched away with bank B still to write (the module's release): the flush writes it, as bank A's. */
TT_TEST(syx_flush_writes_bank_b_too)
{
    uint32_t n;
    syx_setup();
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(syx_send(syx_file, n, 111, 256), SYX_OK);
    TT_CHECK_EQ(store_flash.len[5], -1);
    syx_flush(&syx_im, &ui_p);
    TT_CHECK_EQ(store_flash.len[5], (int32_t)STORE_BANK_BYTES);
    TT_CHECK_EQ(syx_im.dirty, 0u);
}

static void run_syx_import_tests(void)
{
    TT_RUN(syx_flush_writes_bank_b_too);
    TT_RUN(syx_frames_after_a_refusal_are_refused_quietly);
    TT_RUN(syx_a_write_that_erased_the_bank_keeps_ram);
    TT_RUN(syx_a_failed_write_under_the_slot_playing_leaves_it_edited);
    TT_RUN(syx_one_bank_of_two_failed_says_part_saved);
    TT_RUN(syx_other_roland_messages_are_skipped);
    TT_RUN(syx_release_writes_what_waits);
    TT_RUN(syx_notes_say_what_went_where_and_why_not);
    TT_RUN(syx_the_ui_shows_the_note_and_is_busy_in_save);
    TT_RUN(syx_a_dump_fills_the_slots_from_arg_and_writes_the_bank_once);
    TT_RUN(syx_attack_127_imports_and_round_trips_past_int16);
    TT_RUN(syx_arg_is_a_panel_slot_and_none_is_refused);
    TT_RUN(syx_tones_past_88_are_left_out);
    TT_RUN(syx_tones_across_both_banks_write_each_once);
    TT_RUN(syx_a_garbled_file_is_taken_not_at_all);
    TT_RUN(syx_a_file_without_tones_is_refused);
    TT_RUN(syx_any_chunking_gives_the_same_slots);
    TT_RUN(syx_frames_out_of_order_are_refused);
    TT_RUN(syx_the_write_waits_for_silence);
    TT_RUN(syx_busy_refuses_the_file);
    TT_RUN(syx_a_failed_write_leaves_the_slots_as_flash_has_them);
    TT_RUN(syx_an_import_over_the_slot_playing_leaves_it_edited);
}
