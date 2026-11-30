/* The SysEx import (firmware/syx_import.c): a file of JX-8P tones from the computer into the user
 * slots, frame by frame as fm1-dock hands them over. Synthetic tones only: the factory dump's. */
#include "../firmware/syx_import.h"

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
    TT_CHECK_EQ(store_slot_read(ui_p.lib, 0, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[0].name) == 0);
    TT_CHECK_EQ(store_slot_read(ui_p.lib, 1, &out), 0);
    TT_CHECK(strcmp(out.name, PATCHES[1].name) == 0);
    TT_CHECK(!store_slot_used(ui_p.lib, 2));
    TT_CHECK_EQ(store_flash.saves, 0u);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_WRITTEN);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK(strcmp(syx_flash_name(1), PATCHES[1].name) == 0);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_NONE);
    TT_CHECK_EQ(store_flash.saves, 1u);
}

static void run_syx_import_tests(void)
{
    TT_RUN(syx_a_dump_fills_the_slots_from_arg_and_writes_the_bank_once);
}
