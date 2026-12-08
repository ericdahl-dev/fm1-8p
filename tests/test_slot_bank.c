/* The user slots' flash banks (firmware/slot_bank.c), through the two stores on them: patches in banks
 * 1 and 2, patterns in 3 and 4 (patch_store.h, pattern_store.h). */

/* the four banks as c2d4941 (before the shared slot bank) wrote them, with #410's two new params in every
 * patch record (tags 57 and 58: 6 bytes more a record, and 59 in its tag count; c2d4941's own: 1035683248),
 * and the factory patches' decay and release times refit to PG-8X's tau (before it: 1467602659), and their
 * ENV KEY at PG-8X's per mille a position (before it: 2979469342), and their attack times at PG-8X's
 * (before it: 4031809358), and the attack range raised to PG-8X's 38.84 s (#437; before it: 2213264204) */
#define SB_FLASH_FNV 1630247588u

/* FNV-1a over n bytes, from h */
static uint32_t sb_fnv(uint32_t h, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* A fixed run of saves, clears and failed saves through both stores lands in flash as it always has:
 * the patches' banks are 1 and 2, the patterns' 3 and 4, nothing else is written, and every byte of
 * the four banks is what the firmware before the shared slot bank wrote (a saved slot from then
 * reads the same now). */
TT_TEST(slot_bank_flash_bytes_are_as_before)
{
    static store_patch in;
    static pat_lib pl;
    static seq_pattern pat;
    uint32_t b, h = 2166136261u;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    pat_lib_load(&pl, &store_fake_io);
    store_from_factory(0, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 0, &in), 0);
    store_from_factory(5, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 33, &in), 0);
    store_from_factory(16, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 63, &in), 0);
    TT_CHECK_EQ(store_slot_clear(&store_lib_a, &store_fake_io, 33), 0);
    store_from_factory(9, &in);
    store_slot_put(&store_lib_a, 20, &in);
    TT_CHECK_EQ(store_bank_save(&store_lib_a, &store_fake_io, 0), 0);
    seq_pattern_empty(&pat);
    pat.length = 12;
    pat.tempo = 1325;
    pat.step[3].kind = SEQ_NOTES_ON;
    pat.step[3].n = 2;
    pat.step[3].note[0] = 60;
    pat.step[3].note[1] = 67;
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 0, &pat, "RIFF"), 0);
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 40, &pat, "RIFF 2"), 0);
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 41, &pat, "GONE"), 0);
    TT_CHECK_EQ(pat_slot_clear(&pl, &store_fake_io, 41), 0);
    store_flash.fail = 1;
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 5, &in), -1);
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 7, &pat, "NO"), -1);
    store_flash.fail = 0;
    TT_CHECK_EQ(store_flash.len[0], -1);
    TT_CHECK_EQ(store_flash.len[5], -1);
    for (b = 1; b <= 4; b++) {
        TT_CHECK_EQ(store_flash.len[b], (int32_t)STORE_BANK_BYTES);
        h = sb_fnv(h, store_flash.data[b], STORE_BANK_BYTES);
    }
    TT_CHECK_EQ(store_flash.saves, 9u);
    TT_CHECK_EQ(h, SB_FLASH_FNV);
}

/* A library with a guard after it: a slot past the last one, read or written, would land in the
 * guard, which holds a valid record so that a read there would find one. */
static struct {
    store_lib lib;
    uint8_t guard[2u * STORE_BANK_BYTES];
} sb_guarded;
static uint8_t sb_guard_was[2u * STORE_BANK_BYTES];

static void sb_guard_setup(void)
{
    static store_patch in;
    uint32_t i;
    store_flash_blank();
    store_lib_load(&sb_guarded.lib, &store_fake_io);
    store_from_factory(3, &in);
    for (i = 0; i < 2u * STORE_BANK_SLOTS; i++)
        (void)store_encode(&in, sb_guarded.guard + STORE_SLOT_BYTES * i);
    memcpy(sb_guard_was, sb_guarded.guard, sizeof sb_guard_was);
}

/* A patch slot past B48 (96 and on) holds nothing and takes nothing: it reads empty, a save or a
 * delete there fails with no flash written, and an import's put there is dropped. */
TT_TEST(slot_bank_patch_slot_past_the_last_is_refused)
{
    static store_patch in, out;
    sb_guard_setup();
    store_from_factory(7, &in);
    TT_CHECK(!store_slot_used(&sb_guarded.lib, 96));
    TT_CHECK(!store_slot_used(&sb_guarded.lib, 159));
    TT_CHECK_EQ(store_slot_read(&sb_guarded.lib, 96, &out), -1);
    TT_CHECK_EQ(store_slot_write(&sb_guarded.lib, &store_fake_io, 96, &in), -1);
    TT_CHECK_EQ(store_slot_clear(&sb_guarded.lib, &store_fake_io, 130), -1);
    store_slot_put(&sb_guarded.lib, 100, &in);
    TT_CHECK_EQ(store_bank_save(&sb_guarded.lib, &store_fake_io, 3), -1);
    TT_CHECK_EQ(store_flash.saves, 0u);
    TT_CHECK_EQ(store_flash.len[3], -1);
    TT_CHECK(memcmp(sb_guarded.guard, sb_guard_was, sizeof sb_guard_was) == 0);
}

static struct {
    pat_lib lib;
    uint8_t guard[2u * STORE_BANK_BYTES];
} sb_pguarded;

/* The same for a pattern slot past 88: it reads as the empty pattern with no name, and a save or a
 * delete there fails with no flash written (not bank 5). */
TT_TEST(slot_bank_pattern_slot_past_the_last_is_refused)
{
    static seq_pattern pat, out, empty;
    char name[STORE_NAME_LEN + 1u];
    uint32_t i;
    store_flash_blank();
    pat_lib_load(&sb_pguarded.lib, &store_fake_io);
    seq_pattern_empty(&pat);
    seq_pattern_empty(&empty);
    pat.length = 4;
    for (i = 0; i < 2u * STORE_BANK_SLOTS; i++)
        (void)pat_encode(&pat, "GUARD", sb_pguarded.guard + STORE_SLOT_BYTES * i);
    memcpy(sb_guard_was, sb_pguarded.guard, sizeof sb_guard_was);
    TT_CHECK(!pat_slot_used(&sb_pguarded.lib, 64));
    TT_CHECK_EQ(pat_slot_read(&sb_pguarded.lib, 64, &out, name), -1);
    TT_CHECK(memcmp(&out, &empty, sizeof out) == 0 && name[0] == '\0');
    TT_CHECK_EQ(pat_slot_write(&sb_pguarded.lib, &store_fake_io, 64, &pat, "X"), -1);
    TT_CHECK_EQ(pat_slot_clear(&sb_pguarded.lib, &store_fake_io, 90), -1);
    TT_CHECK_EQ(store_flash.saves, 0u);
    TT_CHECK_EQ(store_flash.len[5], -1);
    TT_CHECK(memcmp(sb_pguarded.guard, sb_guard_was, sizeof sb_guard_was) == 0);
}

/* SAVE's look at a slot (as its screen asks, ui_save_view_dest) finds nothing past B48: not used, no
 * name, so EMPTY. (SAVE's PRESETS never leaves the bank; the slot is set here.) */
TT_TEST(slot_bank_save_screen_sees_no_patch_past_the_last_slot)
{
    ui_save_dest d;
    sb_guard_setup();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &sb_guarded.lib, &store_fake_io);
    while (play_store_tick(&ui_p)) {}
    ui_init(&ui_u, &ui_p);
    ui_save_open(&ui_u, 1000);
    ui_u.save_dest = 96;
    memset(d.there, 'x', sizeof d.there);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(strcmp(d.there, "EMPTY") == 0);
}

/* Whether a user bank is in flash (the importer's question after a failed write): not before its
 * first save, yes after, no when a failed write took it (the erase went, the write didn't). */
TT_TEST(slot_bank_says_whether_a_patch_bank_is_in_flash)
{
    static store_patch in;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 1));
    store_flash.len[3] = (int32_t)STORE_BANK_BYTES; /* the patterns' first bank is not user bank 1 */
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 1));
    store_from_factory(1, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 40, &in), 0);
    TT_CHECK(store_bank_in_flash(&store_fake_io, 1));
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 0));
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 2));      /* bank B (idx 5): not saved yet */
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 3));      /* there is no user bank 3 */
    store_flash.len[2] = 0;                     /* there, if empty */
    TT_CHECK(store_bank_in_flash(&store_fake_io, 1));
    store_flash.fail = store_flash.fail_erases = 1;
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 41, &in), -1);
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 1));
}

/* The upgrade to bank B, bit for bit: a flash from before it (banks 1 and 2 full of user patches, the
 * patterns' 3 and 4, no 5) loads with every one of the 64 records as flash holds it, now A11..A88, and
 * bank B empty. A save into B then writes bank 5 alone: banks 1..4 keep every byte. */
TT_TEST(slot_bank_upgrade_keeps_banks_1_to_4_bit_for_bit)
{
    static store_patch in, out;
    static store_lib before;
    static pat_lib pl;
    static seq_pattern pat;
    static uint8_t was[4][STORE_BANK_BYTES];
    uint32_t s, b, same = 1;
    store_flash_blank();
    store_lib_load(&before, &store_fake_io);
    for (s = 0; s < 64u; s++) {                 /* the 64 slots, each its own factory tone */
        store_from_factory(s % PATCH_COUNT, &in);
        in.name[0] = (char)('A' + s % 26u);
        store_slot_put(&before, s, &in);
    }
    TT_CHECK_EQ(store_bank_save(&before, &store_fake_io, 0), 0);
    TT_CHECK_EQ(store_bank_save(&before, &store_fake_io, 1), 0);
    pat_lib_load(&pl, &store_fake_io);
    seq_pattern_empty(&pat);
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 0, &pat, "P1"), 0);
    TT_CHECK_EQ(pat_slot_write(&pl, &store_fake_io, 40, &pat, "P2"), 0);
    TT_CHECK_EQ(store_flash.len[5], -1);
    for (b = 0; b < 4u; b++)
        memcpy(was[b], store_flash.data[1u + b], STORE_BANK_BYTES);
    memset(&store_lib_b, 0x55, sizeof store_lib_b);
    store_lib_load(&store_lib_b, &store_fake_io);
    for (s = 0; s < 64u; s++)
        same &= memcmp(store_lib_b.img[s / 32u] + STORE_SLOT_BYTES * (s % 32u),
                       was[s / 32u] + STORE_SLOT_BYTES * (s % 32u), STORE_SLOT_BYTES) == 0 &&
                store_slot_read(&store_lib_b, s, &out) == 0 && out.name[0] == (char)('A' + s % 26u);
    TT_CHECK(same);
    for (s = 64u; s < STORE_USER_SLOTS; s++)
        same &= !store_slot_used(&store_lib_b, s);
    TT_CHECK(same);
    store_flash.saves = 0;
    store_from_factory(5, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_b, &store_fake_io, 70, &in), 0);   /* B17 */
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK_EQ(store_flash.len[5], (int32_t)STORE_BANK_BYTES);
    for (b = 0; b < 4u; b++)
        TT_CHECK(memcmp(was[b], store_flash.data[1u + b], STORE_BANK_BYTES) == 0);
    store_lib_load(&store_lib_a, &store_fake_io);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 70, &out), 0);
    TT_CHECK(strcmp(out.name, in.name) == 0);
}

/* fm1-dock's bank area full (its 9 banks all taken, by other synths too): a save into bank B, never
 * saved before, fails as SAVE FAILED, and B's slot reads as it was; bank A still saves into its own
 * banks. Banks 1..4 keep every byte through the failure. */
TT_TEST(slot_bank_full_pool_fails_a_save_into_b_cleanly)
{
    static store_patch in;
    static uint8_t was[4][STORE_BANK_BYTES];
    uint32_t b, i;
    save_setup();
    store_from_factory(2, &in);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 3, &in), 0);   /* bank 1 in flash */
    store_flash.full = 1;
    for (b = 0; b < 4u; b++)
        memcpy(was[b], store_flash.data[1u + b], STORE_BANK_BYTES);
    save_tap(UI_BTN_SAVE, 1000);
    for (i = 0; i < 64u; i++)                   /* to B11 */
        ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100u + i);
    TT_CHECK_EQ(ui_u.save_dest, 64u);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE FAILED") == 0);
    TT_CHECK(!store_slot_used(&store_lib_a, 64));
    TT_CHECK_EQ(store_flash.len[5], -1);
    for (b = 0; b < 4u; b++)
        TT_CHECK(memcmp(was[b], store_flash.data[1u + b], STORE_BANK_BYTES) == 0);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 4, &in), 0);   /* bank 1: its own */
}

/* ... and an import into bank B, then: IMPORT NOT SAVED, and the RAM keeps the tones (no bank there to
 * read them back from); bank A's banks untouched. */
TT_TEST(slot_bank_full_pool_import_into_b_is_not_saved)
{
    char s[32];
    uint32_t n;
    syx_setup();
    store_flash.full = 1;
    n = syx_tones(syx_file, 0, 4);
    TT_CHECK_EQ(syx_send(syx_file, n, 111, 256), SYX_OK);
    TT_CHECK_EQ(syx_tick(&syx_im, &ui_p), SYX_TICK_FAILED);
    syx_note(&syx_im, s);
    TT_CHECK(strcmp(s, "IMPORT NOT SAVED") == 0);
    TT_CHECK_EQ(store_flash.len[5], -1);
    TT_CHECK_EQ(store_flash.len[1], -1);
    TT_CHECK_EQ(store_flash.len[2], -1);
}

static void run_slot_bank_tests(void)
{
    TT_RUN(slot_bank_flash_bytes_are_as_before);
    TT_RUN(slot_bank_patch_slot_past_the_last_is_refused);
    TT_RUN(slot_bank_pattern_slot_past_the_last_is_refused);
    TT_RUN(slot_bank_save_screen_sees_no_patch_past_the_last_slot);
    TT_RUN(slot_bank_says_whether_a_patch_bank_is_in_flash);
    TT_RUN(slot_bank_upgrade_keeps_banks_1_to_4_bit_for_bit);
    TT_RUN(slot_bank_full_pool_fails_a_save_into_b_cleanly);
    TT_RUN(slot_bank_full_pool_import_into_b_is_not_saved);
}
