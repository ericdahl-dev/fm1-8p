/* Patch identity (#445): the program playing, its name and whether its slot still holds it, and the
 * user slots it reads and writes. Uses test_patch_store.c's RAM flash (store_fake_io). */

static store_lib pnw_lib;
static patch_now pnw;

/* slot s holds a patch named `name`, in flash; the module's slots not read yet */
static void pnw_write(uint32_t s, const char *name)
{
    static store_patch sp;
    uint32_t i;
    for (i = 0; i < FM_PARAM_COUNT; i++)
        sp.v[i] = 0;
    for (i = 0; i <= STORE_NAME_LEN; i++)
        sp.name[i] = 0;
    for (i = 0; i < STORE_NAME_LEN && name[i]; i++)
        sp.name[i] = name[i];
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, s, &sp), 0);
}

/* slots 0 ("ONE"), 5 ("SIX") and 40 ("FORTYONE") in flash, read into pnw: program P1 playing */
static void pnw_setup(void)
{
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    pnw_write(0, "ONE");
    pnw_write(5, "SIX");
    pnw_write(40, "FORTYONE");
    patch_now_init(&pnw, PLAY_PROG_P, "P ONE");
    patch_now_attach(&pnw, &pnw_lib, &store_fake_io);
    while (patch_now_read_tick(&pnw))
        ;
}

TT_TEST(patch_now_reads_its_banks_one_a_call_then_its_slots_are_ready)
{
    uint32_t n = 0;
    store_flash_blank();
    store_lib_load(&store_lib_a, &store_fake_io);
    pnw_write(40, "FORTYONE");
    patch_now_init(&pnw, PLAY_PROG_P, "P ONE");
    TT_CHECK(!patch_now_ready(&pnw));
    TT_CHECK_EQ(patch_now_read_tick(&pnw), 0u);        /* nothing attached: nothing to read */
    TT_CHECK(!patch_now_pending(&pnw));
    patch_now_attach(&pnw, &pnw_lib, &store_fake_io);
    TT_CHECK(!patch_now_ready(&pnw));                  /* attached, not read: init stays fixed work */
    TT_CHECK(patch_now_pending(&pnw));
    TT_CHECK(!patch_now_slot_used(&pnw, 40));
    while (patch_now_read_tick(&pnw)) {
        n++;
        TT_CHECK_EQ(patch_now_ready(&pnw), n == STORE_BANKS);
        TT_CHECK_EQ(patch_now_pending(&pnw), n < STORE_BANKS);
    }
    TT_CHECK_EQ(n, STORE_BANKS);
    TT_CHECK(patch_now_ready(&pnw));
    TT_CHECK(patch_now_slot_used(&pnw, 40));
    TT_CHECK(!patch_now_slot_used(&pnw, 41));
}

TT_TEST(patch_now_without_its_slots_reads_and_writes_nothing)
{
    store_patch s;
    patch_now_init(&pnw, PLAY_PROG_P, "P ONE");
    TT_CHECK(!patch_now_slot_used(&pnw, 0));
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 0, &s), -1);
    TT_CHECK_EQ(patch_now_slot_clear(&pnw, 0), -1);
    TT_CHECK_EQ(patch_now_bank_save(&pnw, 0), -1);
}

TT_TEST(patch_now_names_the_program_set_cut_to_a_slot_name)
{
    char name[STORE_NAME_LEN + 1u];
    patch_now_init(&pnw, PLAY_PROG_P + 3u, "A NAME LONGER THAN TWELVE");
    TT_CHECK_EQ(patch_now_prog(&pnw), PLAY_PROG_P + 3u);
    patch_now_name(&pnw, name);
    TT_CHECK(strcmp(name, "A NAME LONGE") == 0);
    TT_CHECK(strcmp(patch_now_name_text(&pnw), "A NAME LONGE") == 0);
    patch_now_set(&pnw, 5, "SIX");
    TT_CHECK_EQ(patch_now_prog(&pnw), 5u);
    TT_CHECK(strcmp(patch_now_name_text(&pnw), "SIX") == 0);
}

TT_TEST(patch_now_deleting_the_playing_slot_leaves_what_plays_no_longer_saved)
{
    pnw_setup();
    patch_now_set(&pnw, 5, "SIX");
    TT_CHECK(!patch_now_gone(&pnw));
    TT_CHECK_EQ(patch_now_slot_clear(&pnw, 0), 0);     /* another slot: what plays is still saved */
    TT_CHECK(!patch_now_gone(&pnw));
    TT_CHECK_EQ(patch_now_slot_clear(&pnw, 5), 0);
    TT_CHECK(patch_now_gone(&pnw));
    TT_CHECK(!patch_now_slot_used(&pnw, 5));
    TT_CHECK_EQ(patch_now_prog(&pnw), 5u);             /* the program and its name stay */
    TT_CHECK(strcmp(patch_now_name_text(&pnw), "SIX") == 0);
    patch_now_set(&pnw, 40, "FORTYONE");               /* another program loaded: saved again */
    TT_CHECK(!patch_now_gone(&pnw));
}

TT_TEST(patch_now_a_failed_delete_changes_nothing)
{
    pnw_setup();
    patch_now_set(&pnw, 5, "SIX");
    store_flash.fail = 1;
    TT_CHECK_EQ(patch_now_slot_clear(&pnw, 5), -1);
    store_flash.fail = 0;
    TT_CHECK(!patch_now_gone(&pnw));
    TT_CHECK(patch_now_slot_used(&pnw, 5));
    TT_CHECK_EQ(patch_now_slot_clear(&pnw, STORE_USER_SLOTS), -1);   /* past the last slot */
}

TT_TEST(patch_now_an_import_over_the_playing_slot_leaves_what_plays_no_longer_saved)
{
    store_patch s;
    pnw_setup();
    patch_now_set(&pnw, 5, "SIX");
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 40, &s), 0);
    patch_now_slot_put(&pnw, 6, &s);                   /* RAM only: another slot */
    TT_CHECK(!patch_now_gone(&pnw));
    patch_now_slot_put(&pnw, 5, &s);
    TT_CHECK(patch_now_gone(&pnw));
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 5, &s), 0);
    TT_CHECK(strcmp(s.name, "FORTYONE") == 0);
}

TT_TEST(patch_now_a_bank_read_back_from_flash_leaves_its_playing_slot_no_longer_saved)
{
    store_patch s;
    pnw_setup();
    patch_now_set(&pnw, 40, "FORTYONE");               /* bank 1 */
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 0, &s), 0);
    patch_now_slot_put(&pnw, 41, &s);                  /* an import's slot in RAM, then given up */
    TT_CHECK(patch_now_gone(&pnw) == 0);
    TT_CHECK_EQ(patch_now_bank_reload(&pnw, 0), 0);    /* another bank: what plays is still saved */
    TT_CHECK(!patch_now_gone(&pnw));
    TT_CHECK_EQ(patch_now_bank_reload(&pnw, 1), 0);
    TT_CHECK(patch_now_gone(&pnw));
    TT_CHECK(!patch_now_slot_used(&pnw, 41));          /* RAM is as flash has it again */
    TT_CHECK_EQ(patch_now_bank_reload(&pnw, 2), -1);   /* never saved: nothing to read back */
}

TT_TEST(patch_now_saves_a_bank_and_writes_a_slot_to_flash)
{
    store_patch s;
    pnw_setup();
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 5, &s), 0);
    TT_CHECK_EQ(patch_now_slot_write(&pnw, 70, &s), 0);   /* bank 2, written to flash */
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK(store_slot_used(&store_lib_b, 70));
    patch_now_slot_put(&pnw, 71, &s);
    TT_CHECK_EQ(patch_now_bank_save(&pnw, 2), 0);
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK(store_slot_used(&store_lib_b, 71));
    TT_CHECK(patch_now_bank_in_flash(&pnw, 2));
}

TT_TEST(patch_now_steps_over_the_programs_that_hold_a_patch_and_wraps)
{
    pnw_setup();
    TT_CHECK_EQ(patch_now_step(&pnw, 0, 1), 5u);
    TT_CHECK_EQ(patch_now_step(&pnw, 5, 1), 40u);
    TT_CHECK_EQ(patch_now_step(&pnw, 40, 1), PLAY_PROG_P);   /* past the user slots: P1 */
    TT_CHECK_EQ(patch_now_step(&pnw, 40, 2), PLAY_PROG_P + 1u);
    TT_CHECK_EQ(patch_now_step(&pnw, PLAY_PROGS - 1u, 1), 0u);   /* wraps to the first used slot */
    TT_CHECK_EQ(patch_now_step(&pnw, 0, -1), PLAY_PROGS - 1u);
    TT_CHECK_EQ(patch_now_step(&pnw, PLAY_PROG_P, -1), 40u);
    patch_now_init(&pnw, PLAY_PROG_P, "P ONE");        /* no slots read: only the P group */
    TT_CHECK_EQ(patch_now_step(&pnw, PLAY_PROGS - 1u, 1), PLAY_PROG_P);
}

TT_TEST(patch_now_writes_no_slot_before_its_banks_are_read)
{
    store_patch s;
    pnw_setup();
    TT_CHECK_EQ(patch_now_slot_read(&pnw, 5, &s), 0);
    patch_now_init(&pnw, 5, "SIX");                    /* slot 5 playing, slots attached, not read yet */
    patch_now_attach(&pnw, &pnw_lib, &store_fake_io);
    TT_CHECK_EQ(patch_now_slot_write(&pnw, 6, &s), -1);
    patch_now_slot_put(&pnw, 5, &s);                   /* nothing to put it in: nothing changes */
    TT_CHECK(!patch_now_gone(&pnw));
    TT_CHECK_EQ(patch_now_bank_reload(&pnw, 0), -1);
    while (patch_now_read_tick(&pnw))
        ;
    TT_CHECK(!patch_now_slot_used(&pnw, 6));           /* flash as it was */
    TT_CHECK_EQ(patch_now_slot_write(&pnw, STORE_USER_SLOTS, &s), -1);   /* past the last slot */
    TT_CHECK_EQ(patch_now_slot_write(&pnw, 6, &s), 0);
    TT_CHECK(patch_now_slot_used(&pnw, 6));
}

TT_TEST(patch_now_without_its_flash_has_no_bank_in_it)
{
    pnw_setup();                                       /* bank 0 is in flash */
    TT_CHECK(patch_now_bank_in_flash(&pnw, 0));
    patch_now_init(&pnw, PLAY_PROG_P, "P ONE");        /* nothing attached: no flash to ask */
    TT_CHECK(!patch_now_bank_in_flash(&pnw, 0));
}

static void run_patch_now_tests(void)
{
    TT_RUN(patch_now_reads_its_banks_one_a_call_then_its_slots_are_ready);
    TT_RUN(patch_now_without_its_slots_reads_and_writes_nothing);
    TT_RUN(patch_now_names_the_program_set_cut_to_a_slot_name);
    TT_RUN(patch_now_deleting_the_playing_slot_leaves_what_plays_no_longer_saved);
    TT_RUN(patch_now_a_failed_delete_changes_nothing);
    TT_RUN(patch_now_an_import_over_the_playing_slot_leaves_what_plays_no_longer_saved);
    TT_RUN(patch_now_a_bank_read_back_from_flash_leaves_its_playing_slot_no_longer_saved);
    TT_RUN(patch_now_saves_a_bank_and_writes_a_slot_to_flash);
    TT_RUN(patch_now_steps_over_the_programs_that_hold_a_patch_and_wraps);
    TT_RUN(patch_now_writes_no_slot_before_its_banks_are_read);
    TT_RUN(patch_now_without_its_flash_has_no_bank_in_it);
}
