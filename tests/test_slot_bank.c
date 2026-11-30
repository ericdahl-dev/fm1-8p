/* The user slots' flash banks (firmware/slot_bank.c), through the two stores on them: patches in banks
 * 1 and 2, patterns in 3 and 4 (patch_store.h, pattern_store.h). */

#define SB_FLASH_FNV 1035683248u          /* the four banks as c2d4941 (before the shared slot bank) wrote them */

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

/* A patch slot past 88 (64 and on) holds nothing and takes nothing: it reads empty, a save or a delete
 * there fails with no flash written (not the patterns' bank after the patches'), and an import's put
 * there is dropped. */
TT_TEST(slot_bank_patch_slot_past_the_last_is_refused)
{
    static store_patch in, out;
    sb_guard_setup();
    store_from_factory(7, &in);
    TT_CHECK(!store_slot_used(&sb_guarded.lib, 64));
    TT_CHECK(!store_slot_used(&sb_guarded.lib, 127));
    TT_CHECK_EQ(store_slot_read(&sb_guarded.lib, 64, &out), -1);
    TT_CHECK_EQ(store_slot_write(&sb_guarded.lib, &store_fake_io, 64, &in), -1);
    TT_CHECK_EQ(store_slot_clear(&sb_guarded.lib, &store_fake_io, 100), -1);
    store_slot_put(&sb_guarded.lib, 70, &in);
    TT_CHECK_EQ(store_bank_save(&sb_guarded.lib, &store_fake_io, 2), -1);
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

/* SAVE's look at a slot (ui_save_slot_used, as its screen asks) finds nothing past 88: not used, no
 * name. */
TT_TEST(slot_bank_save_screen_sees_no_patch_past_the_last_slot)
{
    char name[STORE_NAME_LEN + 1u];
    sb_guard_setup();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &sb_guarded.lib, &store_fake_io);
    while (play_store_tick(&ui_p)) {}
    ui_init(&ui_u, &ui_p);
    memset(name, 'x', sizeof name);
    TT_CHECK_EQ(ui_save_slot_used(&ui_u, 64, name), 0);
    TT_CHECK_EQ(name[0], '\0');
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
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 2));      /* there is no user bank 2 */
    store_flash.len[2] = 0;                     /* there, if empty */
    TT_CHECK(store_bank_in_flash(&store_fake_io, 1));
    store_flash.fail = store_flash.fail_erases = 1;
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 41, &in), -1);
    TT_CHECK(!store_bank_in_flash(&store_fake_io, 1));
}

static void run_slot_bank_tests(void)
{
    TT_RUN(slot_bank_flash_bytes_are_as_before);
    TT_RUN(slot_bank_patch_slot_past_the_last_is_refused);
    TT_RUN(slot_bank_pattern_slot_past_the_last_is_refused);
    TT_RUN(slot_bank_save_screen_sees_no_patch_past_the_last_slot);
    TT_RUN(slot_bank_says_whether_a_patch_bank_is_in_flash);
}
