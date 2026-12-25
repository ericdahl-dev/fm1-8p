/* SAVE (firmware/ui_save.c): naming a patch and writing it to a user slot (interaction.md, SAVE). */
#include "../firmware/ui_save.h"

/* A fresh unit with the user slots on the RAM flash, the VCF page open. */
static void save_setup(void)
{
    store_flash_blank();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &store_lib_a, &store_fake_io);
    while (play_store_tick(&ui_p)) {}            /* as the module's first draws */
    ui_init(&ui_u, &ui_p);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_ENV, 0, 0);
}

static void save_tap(uint32_t button, uint32_t ms)
{
    ui_event(&ui_u, UI_EV_BTN_DOWN | button, 0, ms);
    ui_event(&ui_u, UI_EV_BTN_UP | button, 0, ms + 50u);
}

/* SAVE's destination row as the screen shows it (ui_save_view_dest): whether it says "+ EDITS" */
static int save_shows_edits(void)
{
    ui_save_dest d;
    ui_save_view_dest(&ui_u, &d);
    return strcmp(d.edits, "+ EDITS") == 0;
}

/* and whether it reads `to` for the slot and `there` for what the slot holds */
static int save_dest_reads(const char *to, const char *there)
{
    ui_save_dest d;
    ui_save_view_dest(&ui_u, &d);
    if (strcmp(d.to, to) != 0 || strcmp(d.there, there) != 0) {
        printf("    SAVE reads TO \"%s\" and \"%s\", not \"%s\" and \"%s\"\n", d.to, d.there, to, there);
        return 0;
    }
    return 1;
}

/* A SAVE tap in EDIT opens SAVE: the destination starts at the current slot, and for a P patch (never a
 * destination) at the first empty user slot; the name is the patch's. */
TT_TEST(save_tap_opens_save_at_the_first_empty_slot)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_dest, 0u);            /* 11 */
    TT_CHECK(strcmp(ui_u.save_name, "SOUNDTRACK  ") == 0);   /* 12 places to edit */
}

/* With nothing sounding, a second SAVE tap onto an empty slot writes the edit buffer and its name there:
 * SAVED 11 shows, that slot is now the patch playing, unedited, and the state goes back to EDIT. */
TT_TEST(save_writes_the_edit_buffer_when_silent)
{
    static store_patch out;
    uint32_t enc;
    int32_t edited;
    save_setup();
    enc = ui_goto(FM_PARAM_FILTER_RESONANCE);
    ui_event(&ui_u, UI_EV_ENC | enc, 5, 500);
    edited = play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), 0);
    TT_CHECK(strcmp(out.name, "SOUNDTRACK") == 0);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_RESONANCE], edited);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
    TT_CHECK_EQ(play_prog(&ui_p), 0u);
    TT_CHECK(!play_edited(&ui_p));
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
}

/* In SAVE, PRESETS picks the destination: every user slot, empty ones too, wrapping within 11..88 (never
 * a P slot), 8 (a row: 11 to 21) on a fast turn; nothing loads. */
TT_TEST(save_presets_picks_the_destination)
{
    const patch *t;
    save_setup();
    t = play_patch(&ui_p);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 1u);            /* 12 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -2, 1200);
    TT_CHECK_EQ(ui_u.save_dest, 95u);           /* B48: wrapped */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 3, 1300);
    TT_CHECK_EQ(ui_u.save_dest, 7u);            /* +8: B48 to A18 */
    TT_CHECK(play_patch(&ui_p) == t);
    TT_CHECK_EQ(play_prog(&ui_p), PLAY_PROG_P + PATCH_SOUNDTRACK);
}

/* In SAVE, ALGORITHM steps the destination to the next (or previous) empty slot, one empty slot a
 * click, wrapping; with every slot used it stays. */
TT_TEST(save_algorithm_finds_empty_slots)
{
    static store_patch other;
    static const uint32_t used[] = {0, 1, 2, 5};
    uint32_t i;
    save_setup();
    store_from_factory(9, &other);
    for (i = 0; i < 4u; i++)
        TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, used[i], &other), 0);
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.save_dest, 3u);            /* 14: the first empty */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 4u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 1200);
    TT_CHECK_EQ(ui_u.save_dest, 6u);            /* 5 (16) is used */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, -2, 1300);
    TT_CHECK_EQ(ui_u.save_dest, 3u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, -1, 1400);
    TT_CHECK_EQ(ui_u.save_dest, 95u);           /* wraps past the used 11..13 */
    for (i = 0; i < STORE_USER_SLOTS; i++)
        if (!store_slot_used(&store_lib_a, i))
            TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, i, &other), 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 1500);
    TT_CHECK_EQ(ui_u.save_dest, 95u);           /* all used: stays */
}

/* Onto a patch with no name, the question has no gap before its "?": REPLACE 12? (#418) */
TT_TEST(save_asks_replace_of_an_unnamed_patch_without_a_gap)
{
    static store_patch other;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 1, &other), 0);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_CONFIRM);
    TT_CHECK(strcmp(ui_u.save_msg, "REPLACE A12?") == 0);
}

/* Onto a slot holding another patch, the first SAVE tap asks (REPLACE 12 OTHER?, then SAVE AGAIN on
 * the screen) and writes nothing; the second writes. Onto the slot the patch came from, one tap writes. */
TT_TEST(save_asks_before_replacing_another_patch)
{
    static store_patch other, out;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "OTHER", 5);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 1, &other), 0);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_CONFIRM);
    TT_CHECK(strcmp(ui_u.save_msg, "REPLACE A12 OTHER?") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    TT_CHECK(strcmp(out.name, "OTHER") == 0);
    save_tap(UI_BTN_SAVE, 1400);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    TT_CHECK(strcmp(out.name, "SOUNDTRACK") == 0);
    TT_CHECK_EQ(play_prog(&ui_p), 1u);
    save_tap(UI_BTN_SAVE, 2000);                /* again, onto 12 itself: one tap */
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    save_tap(UI_BTN_SAVE, 2200);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A12") == 0);
}

/* The name: KNOB2 or SELECT moves the cursor over its 12 places (clamped), KNOB1 steps the character
 * there through space, A-Z, 0-9 and '-', KNOB3 inserts a space (clockwise) or deletes
 * (counterclockwise). The patch is saved with the name as edited, trailing spaces trimmed. */
TT_TEST(save_edits_the_name)
{
    static store_patch out;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.save_cursor, 0u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 1, 1100);         /* S -> T */
    TT_CHECK(strncmp(ui_u.save_name, "TOUNDTRACK", 10) == 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, 10, 1200);
    TT_CHECK_EQ(ui_u.save_cursor, 10u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 2, 1300);         /* space -> A -> B */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, 5, 1400);
    TT_CHECK_EQ(ui_u.save_cursor, 11u);                          /* clamped */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, -1, 1450);        /* space -> '-' (wraps) */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, -20, 1500);
    TT_CHECK_EQ(ui_u.save_cursor, 0u);                           /* clamped */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_SELECT, 3, 1520);         /* SELECT moves it too */
    TT_CHECK_EQ(ui_u.save_cursor, 3u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_SELECT, -3, 1540);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, -1, 1600);        /* delete the T */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, 1, 1700);         /* a space at 0 */
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), 0);
    TT_CHECK(strcmp(out.name, " OUNDTRACKB-") == 0);
}

/* KNOB3 counts every click, fast turns too: 3 counterclockwise deletes 3, 2 clockwise inserts 2. */
TT_TEST(save_insert_delete_counts_every_click)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, -3, 1100);        /* SOU gone */
    TT_CHECK(strcmp(ui_u.save_name, "NDTRACK     ") == 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, 1, 1200);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, 2, 1300);         /* two spaces at 1 */
    TT_CHECK(strcmp(ui_u.save_name, "N  DTRACK   ") == 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, -40, 1400);       /* more than there is: all from 1 */
    TT_CHECK(strcmp(ui_u.save_name, "N           ") == 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, 40, 1500);
    TT_CHECK(strcmp(ui_u.save_name, "N           ") == 0);
    TT_CHECK_EQ(ui_u.save_cursor, 1u);
}

/* A HOME tap cancels: SAVE CANCELED, nothing is written and the state goes back. Every other button
 * (EDIT too), and KNOB4, do nothing in SAVE. */
TT_TEST(save_cancels_on_home_only_and_ignores_the_rest)
{
    static store_patch out;
    int32_t res;
    save_setup();
    res = play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_ENV, 1100);
    save_tap(UI_BTN_SEL, 1200);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB4, 4, 1300);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE), res);
    save_tap(UI_BTN_EDIT, 1350);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    save_tap(UI_BTN_HOME, 1400);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE CANCELED") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), -1);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), -1);
    TT_CHECK_EQ(store_flash.saves, 0u);
}

/* A canceled SAVE keeps its name as a draft (one: the last canceled): the next SAVE of the same patch
 * offers it again, and another patch gets its own name. Once written, the draft is gone. */
TT_TEST(save_keeps_a_canceled_name_as_a_draft)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 1, 1100);         /* S -> T */
    save_tap(UI_BTN_HOME, 1200);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK(strcmp(ui_u.save_name, "TOUNDTRACK  ") == 0);      /* the draft */
    TT_CHECK_EQ(ui_u.save_cursor, 0u);
    save_tap(UI_BTN_HOME, 2200);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 2300);       /* the next patch, and back */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 2400);
    save_tap(UI_BTN_SAVE, 3000);
    TT_CHECK(strcmp(ui_u.save_name, "TOUNDTRACK  ") == 0);
    save_tap(UI_BTN_HOME, 3100);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 3200);       /* another patch: its own name */
    save_tap(UI_BTN_SAVE, 3300);
    TT_CHECK(strncmp(ui_u.save_name, "TOUNDTRACK", 10) != 0);
    save_tap(UI_BTN_SAVE, 3500);                                /* written */
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
    TT_CHECK_EQ(ui_u.save_draft_prog, UI_SAVE_NO_DRAFT);
}


static void save_render(uint32_t n)
{
    while (n--) { memset(ui_out, 0, sizeof ui_out); play_render(&ui_p, ui_out, PLAY_BLOCK); }
}

/* While a note sounds the write waits: the confirming tap takes a snapshot and goes back, every screen
 * shows SAVING WHEN SILENT, and edits meanwhile don't change what is written. On the first silent
 * moment it is written; the edit buffer, changed since, stays edited. */
TT_TEST(save_waits_for_silence)
{
    static store_patch out;
    uint32_t enc, k;
    int32_t snapped;
    save_setup();
    enc = ui_goto(FM_PARAM_FILTER_RESONANCE);
    ui_event(&ui_u, UI_EV_ENC | enc, 5, 500);
    snapped = play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE);
    play_note(&ui_p, 60, 100);
    save_render(4);
    TT_CHECK(!play_silent(&ui_p));
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING A11 WHEN SILENT") == 0);
    ui_event(&ui_u, UI_EV_ENC | enc, 3, 1300);  /* an edit while waiting */
    (void)ui_take(&ui_u, 2000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING A11 WHEN SILENT") == 0);
    (void)ui_take(&ui_u, 2800);                 /* every 1.5 s: how to force it */
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOLD SAVE: NOW") == 0);
    (void)ui_take(&ui_u, 4300);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING A11 WHEN SILENT") == 0);   /* still, past 1.5 s */
    TT_CHECK_EQ(store_flash.saves, 0u);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 2000 && !play_silent(&ui_p); k++) save_render(1);
    TT_CHECK(play_silent(&ui_p));
    (void)ui_take(&ui_u, 5000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), 0);
    TT_CHECK_EQ(out.v[FM_PARAM_FILTER_RESONANCE], snapped);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
    TT_CHECK(play_edited(&ui_p));
}

/* While a write waits, a SAVE tap does nothing (no second SAVE), and SAVE held 1 s writes the snapshot
 * at once, sound or not (decision Q5: the dropout is accepted). */
TT_TEST(save_held_forces_a_waiting_write)
{
    static store_patch out;
    save_setup();
    play_note(&ui_p, 60, 100);
    save_render(4);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    save_tap(UI_BTN_SAVE, 1400);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(ui_u.save_waiting);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SAVE, 0, 3000);
    (void)ui_take(&ui_u, 3999);
    TT_CHECK_EQ(store_flash.saves, 0u);
    (void)ui_take(&ui_u, 4000);
    TT_CHECK(!play_silent(&ui_p));
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), 0);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SAVE, 0, 4500);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);           /* the release opens nothing */
}

/* While a write waits, the first HOME tap asks (HOME AGAIN TO CANCEL SAVE), and a second within the
 * banner's 1.5 s cancels it: SAVE CANCELED, nothing written, and nothing else (EDIT stays: those taps
 * don't go home). A second tap later only asks again. */
TT_TEST(save_home_cancels_a_waiting_write)
{
    uint32_t k;
    save_setup();
    play_note(&ui_p, 60, 100);
    save_render(4);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    save_tap(UI_BTN_HOME, 1400);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOME AGAIN TO CANCEL SAVE") == 0);
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 3400);                /* too late: asks again */
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOME AGAIN TO CANCEL SAVE") == 0);
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 3900);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE CANCELED") == 0);
    TT_CHECK(!ui_u.save_waiting);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 2000 && !play_silent(&ui_p); k++) save_render(1);
    (void)ui_take(&ui_u, 5000);
    TT_CHECK_EQ(store_flash.saves, 0u);
}

/* A write that fails shows SAVE FAILED; the slot stays empty and the edit buffer stays edited. */
TT_TEST(save_failed_write_says_so)
{
    static store_patch out;
    uint32_t enc;
    save_setup();
    enc = ui_goto(FM_PARAM_FILTER_RESONANCE);
    ui_event(&ui_u, UI_EV_ENC | enc, 5, 500);
    store_flash.fail = 1;
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE FAILED") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), -1);
    TT_CHECK(play_edited(&ui_p));
    TT_CHECK_EQ(play_prog(&ui_p), PLAY_PROG_P + PATCH_SOUNDTRACK);
}

/* In SAVE every button that does nothing there has its LED off (interaction.md): SEL, ENV, FX and LFO
 * go dark while SAVE is open and glow again after it. */
TT_TEST(save_leds_of_idle_buttons_are_off)
{
    static const uint32_t idle[] = { UI_BTN_SEL, UI_BTN_ENV, UI_BTN_FX, UI_BTN_LFO };
    uint32_t i;
    int off = 1, back = 1;
    save_setup();
    save_tap(UI_BTN_HOME, 500);                 /* PLAY: they glow */
    save_tap(UI_BTN_SAVE, 1000);
    for (i = 0; i < 4; i++) off &= ui_led(&ui_u, idle[i]) == UI_LED_OFF;
    save_tap(UI_BTN_HOME, 1200);
    for (i = 0; i < 4; i++) back &= ui_led(&ui_u, idle[i]) == UI_LED_GLOW;
    TT_CHECK(off);
    TT_CHECK(back);
}

/* The number jump is PLAY's and EDIT's: SEL down in SAVE leaves the keys to the notes (ui_key 0: the
 * key sounds) and the keypad LEDs off. */
TT_TEST(save_sel_does_not_take_the_keys)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 1100);
    TT_CHECK_EQ(ui_keypad_led(&ui_u, UI_KEY_G3), UI_LED_OFF);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_G3, 1, 1200), 0);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_G3, 0, 1300), 0);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 1400);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
}

/* SEL held as SAVE opens ends the keypad: in SAVE, and after it, the keys are notes again. */
TT_TEST(save_opened_with_sel_held_ends_the_keypad)
{
    save_setup();
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 900);
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_keypad_led(&ui_u, UI_KEY_G3), UI_LED_OFF);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_G3, 1, 1200), 0);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_G3, 0, 1250), 0);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 1300);
    save_tap(UI_BTN_HOME, 1400);                /* cancel: back to EDIT */
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_A3, 1, 1600), 0);
    TT_CHECK_EQ(ui_key(&ui_u, UI_KEY_A3, 0, 1650), 0);
}

/* SAVE has its own screen (draw.c draws every band through ui_screen), and opening it takes the number
 * jump's screen down: after SAVE, the page shows, not the jump. */
TT_TEST(save_has_the_screen_and_takes_the_jump_down)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_SAVE);
    save_tap(UI_BTN_HOME, 1200);
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_PAGE);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 2000);
    (void)ui_take(&ui_u, 2500);                 /* SEL held 400 ms: the jump's screen */
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_JUMP);
    save_tap(UI_BTN_SAVE, 2600);
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_SAVE);
    TT_CHECK_EQ(ui_take(&ui_u, 2700) & UI_D_FULL, UI_D_FULL);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 2800);
    save_tap(UI_BTN_HOME, 2900);
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_PAGE);
    (void)ui_take(&ui_u, 3500);
    TT_CHECK_EQ(ui_screen(&ui_u), UI_SCREEN_PAGE);
}

/* With no patch store (a host without one, or a SAVE before the first draw loads it), SAVE still opens,
 * and a second tap onto a slot other than the patch's own says SAVE FAILED: it never reads the store. */
TT_TEST(save_without_a_store_says_save_failed)
{
    (void)play_init(&ui_p);                     /* no play_attach_store: lib is NULL */
    ui_init(&ui_u, &ui_p);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_ENV, 0, 0);
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(ui_u.save_dest != play_prog(&ui_p));
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK(ui_u.state != UI_SAVE);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE FAILED") == 0);
}

/* The stress test (test_ui.c's ui_hammer) with the user slots on the RAM flash, so SAVE names, writes,
 * asks before replacing and waits for silence among everything else */
TT_TEST(save_hammered_with_a_store_keeps_its_states)
{
    uint32_t i, used = 0;
    save_setup();
    TT_CHECK_EQ(ui_hammer(), 0u);
    for (i = 0; i < STORE_USER_SLOTS; i++)
        used += store_slot_used(&store_lib_a, i) != 0;
    printf("    %u user slots written\n", (unsigned)used);
    TT_CHECK(used > 0u);                        /* (the writes happened: SAVE was really hammered) */
}

/* #201: with the sequencer running on rests, no voice sounds, yet a SAVE waits: the transport counts as
 * sound. A stop lets it write. */
TT_TEST(save_waits_while_the_sequencer_runs)
{
    uint32_t k;
    save_setup();
    seq_play(play_seq(&ui_p));                  /* every step a rest: nothing sounds */
    save_render(4);
    TT_CHECK_EQ(ui_p.sounding, 0u);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    (void)ui_take(&ui_u, 2000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING A11 WHEN SILENT") == 0);
    TT_CHECK_EQ(store_flash.saves, 0u);
    seq_stop(play_seq(&ui_p));
    for (k = 0; k < 4 && !play_silent(&ui_p); k++)
        save_render(1);
    (void)ui_take(&ui_u, 2500);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
}

/* #201: PLAY armed and waiting for MIDI clock (G13 MIDI) counts as running: a start could come mid-write,
 * so a SAVE waits; PLAY again (disarmed) lets it write */
TT_TEST(save_waits_while_play_waits_for_the_clock)
{
    save_setup();
    seq_set_clock_source(play_seq(&ui_p), SEQ_CLK_MIDI);
    save_tap(UI_BTN_PLAY, 900);
    TT_CHECK(seq_waiting(play_seq(&ui_p)));
    save_render(4);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    (void)ui_take(&ui_u, 2000);
    TT_CHECK_EQ(store_flash.saves, 0u);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING A11 WHEN SILENT") == 0);
    save_tap(UI_BTN_PLAY, 2100);                /* disarmed */
    TT_CHECK(!seq_waiting(play_seq(&ui_p)));
    save_render(4);
    (void)ui_take(&ui_u, 2500);
    TT_CHECK_EQ(store_flash.saves, 1u);
}

/* #201: with the sequencer playing, holding SAVE 1 s still forces the waiting write (Q5), and HOME still
 * cancels one */
TT_TEST(save_force_and_cancel_work_while_the_sequencer_runs)
{
    save_setup();
    seq_play(play_seq(&ui_p));
    save_render(4);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    (void)ui_take(&ui_u, 1300);
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 1400);                /* HOME asks, */
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 1600);                /* and again cancels */
    TT_CHECK(!ui_u.save_waiting);
    TT_CHECK_EQ(store_flash.saves, 0u);
    save_tap(UI_BTN_SAVE, 2000);
    save_tap(UI_BTN_SAVE, 2200);
    (void)ui_take(&ui_u, 2300);
    TT_CHECK(ui_u.save_waiting);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SAVE, 0, 2400);
    (void)ui_take(&ui_u, 3500);                 /* held 1.1 s: forced */
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK(seq_playing(play_seq(&ui_p)));
}

/* ---- SAVE in SEQ view: the pattern (interaction.md, SAVE; S6) ---- */

static pat_lib save_plib;

/* save_setup with the pattern slots too, in SEQ view, step 1 holding a C4 (the pattern edited) */
static void save_seq_setup(void)
{
    static const uint8_t c4 = 60;
    store_flash_blank();
    (void)play_init(&ui_p);
    play_attach_store(&ui_p, &store_lib_a, &store_fake_io);
    play_attach_patterns(&ui_p, &save_plib);
    while (play_store_tick(&ui_p)) {}
    ui_init(&ui_u, &ui_p);
    save_tap(UI_BTN_SEQ, 100);
    seq_set_step(play_seq(&ui_p), 0, &c4, 1, 100);
}

/* A SAVE tap in SEQ view opens SAVE for the pattern: the destination is the pattern slot playing, the
 * name the pattern's (an empty slot's: blank). A second tap writes the pattern there, not a patch:
 * SAVED PATTERN 11, the pattern no longer edited, and back to SEQ view. */
TT_TEST(save_in_seq_view_writes_the_pattern)
{
    static seq_pattern out;
    char name[STORE_NAME_LEN + 1u];
    save_seq_setup();
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    TT_CHECK(seq_edited(play_seq(&ui_p)));
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_dest, pattern_running(play_patterns(&ui_p), 0));
    TT_CHECK(strcmp(ui_u.save_name, "            ") == 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 2, 1100);   /* "B" */
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK(strcmp(name, "B") == 0);
    TT_CHECK_EQ(out.step[0].n, 1u);
    TT_CHECK_EQ(out.step[0].note[0], 60u);
    TT_CHECK(!store_slot_used(&store_lib_a, 0));          /* no patch written */
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 11") == 0);
    TT_CHECK(!seq_edited(play_seq(&ui_p)));
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
}

/* A step's bend, mod and move set on S2 are saved with the pattern and come back with it: written to
 * the slot, then read back by browsing away and back with PRESETS (#42) */
TT_TEST(save_keeps_a_steps_bend_mod_and_move)
{
    static seq_pattern out;
    char name[STORE_NAME_LEN + 1u];
    ui_seq_cell c;
    save_seq_setup();
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 200);   /* S2, the cursor on step 1 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, -5, 300);      /* bend -50 % */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB3, 4, 400);       /* mod 40 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB4, 1, 500);       /* GLIDE */
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK_EQ(out.step[0].bend, -50 * 8192 / 100);
    TT_CHECK_EQ(out.step[0].mod, 40u);
    TT_CHECK_EQ(out.step[0].glide, 1u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 3000);    /* 12, empty: the step is a rest, centered */
    TT_CHECK_EQ(seq_get_step(play_seq(&ui_p), 0)->bend, 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 3100);   /* back to 11 */
    ui_seq_view_cell(&ui_u, 1, &c);                          /* S2's cells, as SEQ view shows them */
    TT_CHECK(strcmp(c.num, "-50") == 0);
    ui_seq_view_cell(&ui_u, 2, &c);
    TT_CHECK(strcmp(c.num, "40") == 0);
    ui_seq_view_cell(&ui_u, 3, &c);
    TT_CHECK(strcmp(c.num, "GLIDE") == 0);
}

/* PRESETS and ALGORITHM pick among the pattern slots: ALGORITHM finds the next empty pattern slot,
 * whatever the patch slots hold; onto another pattern the first tap asks REPLACE 12 <ITS NAME>? */
TT_TEST(save_in_seq_view_picks_pattern_slots)
{
    static store_patch other;
    static seq_pattern there;
    store_from_factory(9, &other);
    save_seq_setup();
    seq_pattern_empty(&there);
    there.length = 4;
    TT_CHECK_EQ(pat_slot_write(&save_plib, &store_fake_io, 1, &there, "GROOVE"), 0);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 2, &other), 0);   /* a patch in 13 */
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 2u);            /* 13: its pattern slot is empty; 12 isn't */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1200);
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    save_tap(UI_BTN_SAVE, 1300);
    TT_CHECK_EQ(ui_u.save_step, (uint32_t)UI_SAVE_CONFIRM);
    TT_CHECK(strcmp(ui_u.save_msg, "REPLACE 12 GROOVE?") == 0);
    save_tap(UI_BTN_SAVE, 1400);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 12") == 0);
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), 0), 1u);
}

/* While the sequencer plays, the pattern's write waits like a patch's: SAVING 11 WHEN SILENT, and an
 * edit meanwhile doesn't change what is written; the stop writes the snapshot. */
TT_TEST(save_in_seq_view_waits_for_the_stop)
{
    static const uint8_t e4 = 64;
    static seq_pattern out;
    char name[STORE_NAME_LEN + 1u];
    uint32_t k;
    save_seq_setup();
    seq_play(play_seq(&ui_p));
    save_render(4);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);
    (void)ui_take(&ui_u, 2000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVING 11 WHEN SILENT") == 0);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    seq_set_step(play_seq(&ui_p), 0, &e4, 1, 100);       /* after the snapshot */
    TT_CHECK(!pat_slot_used(&save_plib, 0));
    seq_stop(play_seq(&ui_p));
    for (k = 0; k < 20000u && !play_silent(&ui_p); k++)   /* SOUNDTRACK's release: seconds */
        save_render(1);
    TT_CHECK(play_silent(&ui_p));
    (void)ui_take(&ui_u, 2500);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK_EQ(out.step[0].note[0], 60u);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 11") == 0);
    TT_CHECK(seq_edited(play_seq(&ui_p)));                /* E4 since: still edited */
}

/* A canceled pattern SAVE keeps its name as the pattern's draft; the patch's next SAVE doesn't take it,
 * though both play slot 11. */
TT_TEST(save_in_seq_view_keeps_its_own_draft)
{
    static store_patch other;
    save_seq_setup();
    store_from_factory(9, &other);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 0, &other), 0);
    TT_CHECK_EQ(play_load_prog(&ui_p, 0), 0);  /* the patch from 11, the pattern from 11 */
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 2, 1100);   /* "B" */
    save_tap(UI_BTN_HOME, 1200);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    save_tap(UI_BTN_SAVE, 1400);
    TT_CHECK(ui_u.save_name[0] == 'B');         /* the pattern's draft */
    save_tap(UI_BTN_HOME, 1500);
    save_tap(UI_BTN_SEQ, 1600);                 /* back to EDIT */
    TT_CHECK(ui_u.state != UI_SEQ);
    save_tap(UI_BTN_SAVE, 1700);
    TT_CHECK(ui_u.save_name[0] == other.name[0]);   /* the patch's own name, not B */
    TT_CHECK(ui_u.save_name[0] != 'B');
}

/* slot 12 holds OTHER; SAVE open on it */
static void save_on_other(void)
{
    static store_patch other;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "OTHER", 5);
    (void)store_slot_write(&store_lib_a, &store_fake_io, 1, &other);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
}

/* #303: in SAVE, SEL held 1.5 s (on its release, as SEQ view's clear) on a slot that holds a patch asks
 * DELETE 12 OTHER? and deletes nothing yet; on an EMPTY slot it does nothing, and a short SEL tap does
 * nothing either */
TT_TEST(save_sel_held_asks_to_delete)
{
    static store_patch out;
    save_on_other();
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 1200);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 1300);   /* a tap */
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 1400);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 2900);   /* held 1.5 s */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_DELETE);
    TT_CHECK(strcmp(ui_u.save_msg, "DELETE A12 OTHER?") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 3000);  /* 13: empty */
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
}

/* SEL held on slot 12 (OTHER): the question */
static void save_ask_delete(uint32_t ms)
{
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, ms);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, ms + 1600u);
}

/* #303: a second SEL tap deletes the slot. Silent, at once: DELETED 12 shows, the slot is empty (in flash
 * too) and SAVE stays open on it, now EMPTY */
TT_TEST(save_sel_again_deletes_the_slot)
{
    static store_patch out;
    save_on_other();
    save_ask_delete(1200);
    TT_CHECK(play_silent(&ui_p));
    save_tap(UI_BTN_SEL, 3000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), -1);
    store_lib_load(&store_lib_b, &store_fake_io);
    TT_CHECK_EQ(store_slot_read(&store_lib_b, 1, &out), -1);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED A12") == 0);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
    TT_CHECK(!store_slot_used(&store_lib_a, 1));
}

/* #303: with a note sounding, the delete waits as a save does (DELETING 12 WHEN SILENT, back on the screen
 * SAVE came from) and is done when silent (DELETED 12); a waiting delete canceled (HOME twice) deletes
 * nothing, and the next SAVE writes, not deletes */
TT_TEST(save_delete_waits_for_silence_and_cancels)
{
    static store_patch out;
    uint32_t k;
    save_on_other();
    play_note(&ui_p, 60, 100);
    save_render(4);
    save_ask_delete(1200);
    save_tap(UI_BTN_SEL, 3000);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETING A12 WHEN SILENT") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    save_tap(UI_BTN_HOME, 3200);
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOME AGAIN TO CANCEL DELETE") == 0);   /* (its own words, Codex P3) */
    save_tap(UI_BTN_HOME, 3400);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETE CANCELED") == 0);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 2000 && !play_silent(&ui_p); k++) save_render(1);
    (void)ui_take(&ui_u, 6000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    save_tap(UI_BTN_SAVE, 7000);                /* SAVE onto 11 (empty): a write */
    save_tap(UI_BTN_SAVE, 7200);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 0, &out), 0);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A11") == 0);
    play_note(&ui_p, 60, 100);                  /* and a waiting delete is done when silent */
    save_render(4);
    save_tap(UI_BTN_SAVE, 8000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 8100);
    save_ask_delete(8200);
    save_tap(UI_BTN_SEL, 10000);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 2000 && !play_silent(&ui_p); k++) save_render(1);
    (void)ui_take(&ui_u, 11000);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), -1);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED A12") == 0);
}

/* #303: the question canceled: HOME cancels it and SAVE stays open (a second HOME leaves, as before); a SAVE
 * tap while it shows asks REPLACE, as on any slot that holds one; nothing is deleted */
TT_TEST(save_delete_question_cancels)
{
    static store_patch out;
    save_on_other();
    save_ask_delete(1200);
    save_tap(UI_BTN_HOME, 3000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
    save_ask_delete(3200);
    save_tap(UI_BTN_SAVE, 5000);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_CONFIRM);
    TT_CHECK(strcmp(ui_u.save_msg, "REPLACE A12 OTHER?") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    TT_CHECK(strcmp(out.name, "OTHER") == 0);
    save_tap(UI_BTN_HOME, 5200);                /* (at REPLACE, one HOME leaves SAVE, as before) */
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
}

/* #303: deleting the slot that is loaded leaves the edit buffer as it is (what plays doesn't change), shown
 * edited: it no longer matches a saved patch */
TT_TEST(save_delete_of_the_loaded_slot_keeps_the_sound_edited)
{
    int32_t res;
    uint32_t enc;
    save_setup();
    enc = ui_goto(FM_PARAM_FILTER_RESONANCE);
    ui_event(&ui_u, UI_EV_ENC | enc, 5, 500);
    res = play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);                /* saved to 11: loaded, unedited */
    TT_CHECK_EQ(play_prog(&ui_p), 0u);
    TT_CHECK(!play_edited(&ui_p));
    save_tap(UI_BTN_SAVE, 2000);                /* SAVE opens on 11 */
    TT_CHECK_EQ(ui_u.save_dest, 0u);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 2100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 3700);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_DELETE);
    save_tap(UI_BTN_SEL, 4000);
    TT_CHECK(!store_slot_used(&store_lib_a, 0));
    TT_CHECK_EQ(play_get_param(&ui_p, FM_PARAM_FILTER_RESONANCE), res);
    TT_CHECK(play_edited(&ui_p));
}

/* #303: a deleted slot is an empty slot everywhere: PRESETS skips it, SAVE's ALGORITHM (next empty) finds it,
 * and a program change to it is ignored */
TT_TEST(save_deleted_slot_is_empty_everywhere)
{
    save_on_other();                            /* 12 holds OTHER */
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), 1u);   /* P32 -> 12 */
    save_ask_delete(1200);
    save_tap(UI_BTN_SEL, 3000);
    TT_CHECK_EQ(play_prog_step(&ui_p, PLAY_PROG_P + PATCH_COUNT - 1u, 1), PLAY_PROG_P);   /* P32 -> P1 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 3200);   /* on 11 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 3300);  /* the next empty: 12 again */
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    TT_CHECK_EQ(play_load_prog(&ui_p, 1), -1);
    TT_CHECK_EQ(play_prog(&ui_p), PLAY_PROG_P + PATCH_SOUNDTRACK);
}

/* An unnamed pattern's question has no name and no space before its "?": DELETE 11? (the FM-1 emulator
 * showed "DELETE 11 ?", #303) */
TT_TEST(save_asks_delete_of_an_unnamed_pattern_without_a_gap)
{
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);                /* saved as it is: no name */
    TT_CHECK(pat_slot_used(&save_plib, 0));
    save_tap(UI_BTN_SAVE, 3000);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);
    TT_CHECK(strcmp(ui_u.save_msg, "DELETE 11?") == 0);
}

/* Onto an unnamed pattern the REPLACE question has no gap before its "?" either: REPLACE 12? (#418) */
TT_TEST(save_asks_replace_of_an_unnamed_pattern_without_a_gap)
{
    static seq_pattern there;
    save_seq_setup();
    seq_pattern_empty(&there);
    there.length = 4;
    TT_CHECK_EQ(pat_slot_write(&save_plib, &store_fake_io, 1, &there, ""), 0);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    save_tap(UI_BTN_SAVE, 1300);
    TT_CHECK_EQ(ui_u.save_step, (uint32_t)UI_SAVE_CONFIRM);
    TT_CHECK(strcmp(ui_u.save_msg, "REPLACE 12?") == 0);
}

/* #303 in SEQ view's SAVE: SEL held asks DELETE PATTERN 11 B?; with the pattern playing the delete waits as a
 * save does (DELETING 11 WHEN SILENT) and the playing copy plays on; stopped and silent, the slot is empty
 * (DELETED PATTERN 11), the pattern in the sequencer is as it was, now edited (the slot would load empty) */
TT_TEST(save_in_seq_view_deletes_the_playing_pattern)
{
    static seq_pattern out;
    char name[STORE_NAME_LEN + 1u];
    uint32_t k;
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 2, 1100);   /* "B" */
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK(pat_slot_used(&save_plib, 0));
    TT_CHECK(!seq_edited(play_seq(&ui_p)));
    seq_play(play_seq(&ui_p));
    save_render(4);
    save_tap(UI_BTN_SAVE, 3000);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);
    TT_CHECK(strcmp(ui_u.save_msg, "DELETE 11 B?") == 0);   /* (SEQ's SAVE says PATTERN) */
    save_tap(UI_BTN_SEL, 5000);
    (void)ui_take(&ui_u, 5100);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETING 11 WHEN SILENT") == 0);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    TT_CHECK(pat_slot_used(&save_plib, 0));
    TT_CHECK(seq_playing(play_seq(&ui_p)));
    seq_stop(play_seq(&ui_p));
    for (k = 0; k < 20000u && !play_silent(&ui_p); k++)
        save_render(1);
    (void)ui_take(&ui_u, 6000);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), -1);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED PATTERN 11") == 0);
    TT_CHECK_EQ(play_seq(&ui_p)->edit.step[0].note[0], 60u);
    TT_CHECK(seq_edited(play_seq(&ui_p)));
}

/* #303 (FW review): the longest question, a pattern's with a 12-character name, fits the screen's 30
 * characters (8 px each in 240) */
TT_TEST(save_delete_question_fits_the_screen)
{
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 2, 1100);
    memcpy(ui_u.save_name, "ABCDEFGHIJKL", 12);
    save_tap(UI_BTN_SAVE, 2000);                /* saved as pattern 11, a 12-character name */
    TT_CHECK(pat_slot_used(&save_plib, 0));
    save_tap(UI_BTN_SAVE, 3000);
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_DELETE);
    if (strlen(ui_u.save_msg) > 30u) printf("    %u characters: %s\n", (unsigned)strlen(ui_u.save_msg), ui_u.save_msg);
    TT_CHECK(strlen(ui_u.save_msg) <= 30u);
}

/* #303 (FW review): a SEL hold that began before SAVE opened (the number jump's) doesn't ask to delete when
 * it is let go, even 1.5 s on, on a slot that holds a patch */
TT_TEST(save_sel_held_from_before_save_does_not_ask)
{
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 1200);                /* 11 holds the patch, loaded */
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 2000);
    save_tap(UI_BTN_SAVE, 2100);                /* SAVE opens on 11 with SEL held */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 3700);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
}

/* #324 T7 (Eric, 2026-11-21; it replaces #303's "takes over, edited against empty"): a pattern slot deleted
 * while it is queued to take over (a forced delete while SEQ plays) cancels the queue: the running
 * pattern plays on, unedited, and nothing is queued (NEXT PATTERN clears) */
TT_TEST(save_delete_of_the_queued_pattern_cancels_the_queue)
{
    static seq_pattern pat;
    uint32_t k, t;
    save_seq_setup();
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 0, &pat, "A", t), 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 1, &pat, "B", t), 0);
    pattern_queue(play_patterns(&ui_p), 0);
    seq_play(play_seq(&ui_p));
    save_render(4);
    pattern_queue(play_patterns(&ui_p), 1);                /* queued: 12 takes over after the pass */
    TT_CHECK(seq_next_queued(play_seq(&ui_p)));
    TT_CHECK_EQ(pattern_delete(play_patterns(&ui_p), 1), 0);
    TT_CHECK_EQ(pattern_queued(play_patterns(&ui_p), 0), -1);
    TT_CHECK(!seq_next_queued(play_seq(&ui_p)));
    for (k = 0; k < 200u; k++) {                           /* passes on */
        save_render(1);
        (void)pattern_takeover(play_patterns(&ui_p));
    }
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), 0), 0u);
    TT_CHECK(!pattern_edited(play_patterns(&ui_p)));
}

/* #324 T4: B takes over in the audio interrupt and SAVE comes before the next draw: SAVE offers B's slot
 * and B's name, and the write lands there, not over A's slot */
TT_TEST(save_right_after_a_takeover_targets_the_running_slot)
{
    static seq_pattern pat, out;
    static const uint8_t e4 = 64;
    char name[STORE_NAME_LEN + 1u];
    uint32_t k, t;
    save_seq_setup();                                       /* step 1 C4 */
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 0, &pat, "A", t), 0);
    seq_set_step(play_seq(&ui_p), 0, &e4, 1, 100);
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 1, &pat, "B", t), 0);
    pattern_queue(play_patterns(&ui_p), 0);                /* stopped: A at once */
    seq_play(play_seq(&ui_p));
    save_render(4);
    pattern_queue(play_patterns(&ui_p), 1);
    for (k = 0; k < 40000u && seq_next_queued(play_seq(&ui_p)); k++)
        save_render(1);                                     /* B takes over: no draw since */
    TT_CHECK(!seq_next_queued(play_seq(&ui_p)));
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.save_dest, 1u);                        /* 12, B's */
    TT_CHECK(strcmp(ui_u.save_name, "B           ") == 0);
    save_tap(UI_BTN_SAVE, 1200);                            /* waits: playing */
    seq_stop(play_seq(&ui_p));
    for (k = 0; k < 4000u && !play_silent(&ui_p); k++)
        save_render(1);
    (void)ui_take(&ui_u, 3000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 12") == 0);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 1, &out, name), 0);
    TT_CHECK_EQ(out.step[0].note[0], 64u);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK_EQ(out.step[0].note[0], 60u);                  /* A's slot as it was */
}

/* #324 (FW review): stopped but not silent, a SAVE of the pattern waits; PRESETS then loads another slot
 * at once. When the save lands it writes its snapshot to its slot, and the pattern loaded since stays the
 * running one: its slot, its name, its notes */
TT_TEST(save_waiting_through_a_pattern_load_keeps_the_loaded_one)
{
    static seq_pattern b, out;
    char name[STORE_NAME_LEN + 1u];
    uint32_t k;
    save_seq_setup();                                       /* 11, edited: C4 on step 1 */
    seq_pattern_empty(&b);
    TT_CHECK_EQ(pat_slot_write(&save_plib, &store_fake_io, 1, &b, "B"), 0);   /* 12: rests */
    play_note(&ui_p, 60, 100);
    save_render(4);
    TT_CHECK(!play_silent(&ui_p));
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.save_dest, 0u);
    save_tap(UI_BTN_SAVE, 1200);                            /* waits for silence */
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1300);  /* edited: the warning */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1400);  /* 12 at once */
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), 0), 1u);
    play_note(&ui_p, 60, 0);
    for (k = 0; k < 4000u && !play_silent(&ui_p); k++)
        save_render(1);
    (void)ui_take(&ui_u, 3000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 11") == 0);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK_EQ(out.step[0].note[0], 60u);                  /* the snapshot, in 11 */
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), name), 1u);
    TT_CHECK(strcmp(name, "B") == 0);
    TT_CHECK_EQ(seq_get_step(play_seq(&ui_p), 0)->kind, SEQ_REST);   /* 12's, as loaded */
}

/* #324, Codex P2 (Eric, 2026-11-21: "save A as it was when SAVE opened"): SAVE opens on A, edited, with
 * B queued, and B takes over while SAVE is open. The confirm writes A's notes, as they were at the open,
 * into A's slot under A's name, and B stays the running pattern, unedited */
TT_TEST(save_open_through_a_takeover_writes_the_pattern_it_opened_on)
{
    static seq_pattern pat, out;
    static const uint8_t d4 = 62, e4 = 64;
    char name[STORE_NAME_LEN + 1u];
    uint32_t k, t;
    save_seq_setup();                                       /* step 1 C4 */
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 0, &pat, "A", t), 0);
    seq_set_step(play_seq(&ui_p), 0, &e4, 1, 100);
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 1, &pat, "B", t), 0);
    pattern_queue(play_patterns(&ui_p), 0);                /* stopped: A at once */
    seq_set_step(play_seq(&ui_p), 0, &d4, 1, 100);         /* A, edited: D4 */
    seq_play(play_seq(&ui_p));
    save_render(4);
    pattern_queue(play_patterns(&ui_p), 1);
    save_tap(UI_BTN_SAVE, 1000);                            /* SAVE opens on A */
    TT_CHECK_EQ(ui_u.save_dest, 0u);
    TT_CHECK(strcmp(ui_u.save_name, "A           ") == 0);
    for (k = 0; k < 40000u && seq_next_queued(play_seq(&ui_p)); k++)
        save_render(1);                                     /* B takes over, SAVE open */
    TT_CHECK(!seq_next_queued(play_seq(&ui_p)));
    TT_CHECK(save_shows_edits());                        /* "+ EDITS": A's, as SAVE opened on it */
    save_tap(UI_BTN_SAVE, 1200);                            /* the confirm: waits, playing */
    seq_stop(play_seq(&ui_p));
    for (k = 0; k < 4000u && !play_silent(&ui_p); k++)
        save_render(1);
    (void)ui_take(&ui_u, 3000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 11") == 0);
    TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
    TT_CHECK(strcmp(name, "A") == 0);
    TT_CHECK_EQ(out.step[0].note[0], 62u);                  /* A as it was at the open */
    TT_CHECK_EQ(pat_slot_read(&save_plib, 1, &out, name), 0);
    TT_CHECK_EQ(out.step[0].note[0], 64u);                  /* B's slot untouched */
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), name), 1u);
    TT_CHECK(strcmp(name, "B") == 0);
    TT_CHECK(!pattern_edited(play_patterns(&ui_p)));
}

/* #324: SAVE's "+ EDITS" is the pattern SAVE opened on against its slot. Silent, a delete of that slot
 * happens at once and SAVE stays, on the slot now EMPTY: the pattern is edited against it now */
TT_TEST(save_delete_now_of_the_open_patterns_slot_shows_its_edits)
{
    save_seq_setup();                                       /* step 1 C4 */
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);                            /* 11 holds it: not edited */
    TT_CHECK(!pattern_edited(play_patterns(&ui_p)));
    TT_CHECK(play_silent(&ui_p));
    save_tap(UI_BTN_SAVE, 3000);
    TT_CHECK(!save_shows_edits());
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);   /* DELETE 11? */
    save_tap(UI_BTN_SEL, 5000);                             /* silent: now */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(!pat_slot_used(&save_plib, 0));
    TT_CHECK(save_shows_edits());                        /* "+ EDITS": its notes, against EMPTY */
}

/* #324, Codex P3 (round 2): SAVE opens on A, unedited, with B queued; a stop makes B take over while SAVE is
 * open, and SAVE deletes A's slot at once (stopped, silent). "+ EDITS" is A's snapshot against that slot,
 * now EMPTY: on */
TT_TEST(save_delete_now_after_a_takeover_shows_the_snapshots_edits)
{
    static seq_pattern pat;
    uint32_t k, t;
    save_seq_setup();                                       /* step 1 C4 */
    t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
    TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 0, &pat, "A", t), 0);   /* 11: A, not edited */
    seq_play(play_seq(&ui_p));
    save_render(4);
    pattern_queue(play_patterns(&ui_p), 1);                /* 12, empty: rests */
    save_tap(UI_BTN_SAVE, 1000);                            /* SAVE opens on A */
    TT_CHECK(!save_shows_edits());
    seq_stop(play_seq(&ui_p));                              /* the stop loads B: it takes over, SAVE open */
    for (k = 0; k < 4000u && !play_silent(&ui_p); k++)
        save_render(1);
    TT_CHECK(play_silent(&ui_p));
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, 3100);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, 4700);   /* DELETE 11? */
    save_tap(UI_BTN_SEL, 5000);                             /* silent: now */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(!pat_slot_used(&save_plib, 0));
    TT_CHECK_EQ(pattern_running(play_patterns(&ui_p), 0), 1u);
    TT_CHECK(save_shows_edits());                        /* A's C4 against EMPTY */
}

/* #303: a delete whose flash write fails says DELETE FAILED and leaves the slot as it was */
TT_TEST(save_failed_delete_says_so)
{
    static store_patch out;
    save_on_other();
    save_ask_delete(1200);
    store_flash.fail = 1;
    save_tap(UI_BTN_SEL, 3000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETE FAILED") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    TT_CHECK(strcmp(out.name, "OTHER") == 0);
    store_flash.fail = 0;
}

/* A pattern's SAVE keeps to the 64 pattern slots (11..88) though the patches have 96: PRESETS wraps
 * from 11 back to 88, ALGORITHM's empty slot wraps there too, and the prompt names it 88, not A88 */
TT_TEST(save_pattern_destination_wraps_at_88)
{
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK(ui_u.save_pattern);
    TT_CHECK_EQ(ui_u.save_dest, 0u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 63u);           /* 88 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1200);
    TT_CHECK_EQ(ui_u.save_dest, 0u);            /* 11 */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, -1, 1300);
    TT_CHECK_EQ(ui_u.save_dest, 63u);
    TT_CHECK(save_dest_reads("88", "EMPTY"));   /* what SAVE's TO shows */
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);                /* a patch's SAVE: the bank's letter */
    TT_CHECK(!ui_u.save_pattern);
    TT_CHECK(save_dest_reads("A11", "EMPTY"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);
    TT_CHECK(save_dest_reads("B48", "EMPTY"));
}

/* ---- what SAVE does the same for a patch and a pattern, and what only one of them does ---- */

/* SEL held in SAVE, on the slot its PRESETS is on: the question */
static void save_hold_sel(uint32_t ms)
{
    ui_event(&ui_u, UI_EV_BTN_DOWN | UI_BTN_SEL, 0, ms);
    ui_event(&ui_u, UI_EV_BTN_UP | UI_BTN_SEL, 0, ms + 1600u);
}

/* #324: SAVE's "+ EDITS" changes with a delete of the pattern's own slot only. Another pattern's slot
 * deleted at once leaves it off: the pattern SAVE opened on still matches its slot */
TT_TEST(save_delete_now_of_another_patterns_slot_leaves_its_edits_off)
{
    static seq_pattern there;
    save_seq_setup();                                       /* step 1 C4 */
    seq_pattern_empty(&there);
    there.length = 4;
    TT_CHECK_EQ(pat_slot_write(&save_plib, &store_fake_io, 1, &there, "GROOVE"), 0);
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);                            /* 11 holds it: not edited */
    save_tap(UI_BTN_SAVE, 3000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 3050);  /* 12 */
    save_hold_sel(3100);                                    /* DELETE 12 GROOVE? */
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_DELETE);
    save_tap(UI_BTN_SEL, 5000);                             /* silent: now */
    TT_CHECK(!pat_slot_used(&save_plib, 1));
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED PATTERN 12") == 0);
    TT_CHECK(pat_slot_used(&save_plib, 0));
    TT_CHECK(!save_shows_edits());
}

/* #324: ... and a pattern of rests only, its own slot deleted, shows no "+ EDITS" either: it plays as the
 * slot now EMPTY does */
TT_TEST(save_delete_now_of_a_resting_patterns_slot_shows_no_edits)
{
    save_seq_setup();
    seq_clear_step(play_seq(&ui_p), 0);                    /* rests only, as an empty slot's */
    TT_CHECK(!seq_edited(play_seq(&ui_p)));
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);                            /* saved all the same: 11 holds it */
    TT_CHECK(pat_slot_used(&save_plib, 0));
    save_tap(UI_BTN_SAVE, 3000);
    save_hold_sel(3100);                                    /* DELETE 11? */
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_DELETE);
    save_tap(UI_BTN_SEL, 5000);                             /* silent: now */
    TT_CHECK(!pat_slot_used(&save_plib, 0));
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED PATTERN 11") == 0);
    TT_CHECK(!save_shows_edits());
}

/* A pattern's write that fails says SAVE FAILED and its delete DELETE FAILED, the words a patch's has: no
 * PATTERN and no slot. The slot stays as it was, and a failed delete of the pattern's own slot leaves
 * "+ EDITS" off */
TT_TEST(save_in_seq_view_failed_write_and_delete_say_so)
{
    save_seq_setup();                                       /* step 1 C4 */
    store_flash.fail = 1;
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE FAILED") == 0);
    TT_CHECK(!pat_slot_used(&save_plib, 0));
    TT_CHECK(seq_edited(play_seq(&ui_p)));
    store_flash.fail = 0;
    save_tap(UI_BTN_SAVE, 3000);
    save_tap(UI_BTN_SAVE, 4000);                            /* 11 holds it */
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 11") == 0);
    save_tap(UI_BTN_SAVE, 5000);
    save_hold_sel(5100);
    store_flash.fail = 1;
    save_tap(UI_BTN_SEL, 7000);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETE FAILED") == 0);
    TT_CHECK(pat_slot_used(&save_plib, 0));
    TT_CHECK(!save_shows_edits());
    store_flash.fail = 0;
}

/* In SEQ view's SAVE the cancels say what a patch's do, with no PATTERN and no slot: SAVE CANCELED from
 * SAVE's HOME and from a waiting write's second HOME, DELETE CANCELED from a waiting delete's */
TT_TEST(save_in_seq_view_cancels_in_a_patchs_words)
{
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    save_tap(UI_BTN_HOME, 1200);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE CANCELED") == 0);
    save_tap(UI_BTN_SAVE, 2000);
    save_tap(UI_BTN_SAVE, 2200);                            /* 11 holds it */
    TT_CHECK(pat_slot_used(&save_plib, 0));
    seq_play(play_seq(&ui_p));
    save_render(4);
    save_tap(UI_BTN_SAVE, 3000);
    save_tap(UI_BTN_SAVE, 3200);                            /* waits: playing */
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 3400);
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOME AGAIN TO CANCEL SAVE") == 0);
    save_tap(UI_BTN_HOME, 3600);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE CANCELED") == 0);
    TT_CHECK(!ui_u.save_waiting);
    save_tap(UI_BTN_SAVE, 6000);
    save_hold_sel(6100);
    save_tap(UI_BTN_SEL, 8000);                             /* the delete waits too */
    TT_CHECK(ui_u.save_waiting);
    save_tap(UI_BTN_HOME, 8200);
    TT_CHECK(strcmp(ui_banner(&ui_u), "HOME AGAIN TO CANCEL DELETE") == 0);
    save_tap(UI_BTN_HOME, 8400);
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETE CANCELED") == 0);
    TT_CHECK(!ui_u.save_waiting);
    TT_CHECK(pat_slot_used(&save_plib, 0));
}

/* The banner names the last slot of each kind as any other: SAVED PATTERN 88 and DELETED PATTERN 88,
 * SAVED B48 and DELETED B48 */
TT_TEST(save_banner_names_the_last_slot)
{
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);  /* 88 */
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK(pat_slot_used(&save_plib, PAT_SLOTS - 1u));
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED PATTERN 88") == 0);
    save_tap(UI_BTN_SAVE, 2000);                            /* on 88: the pattern's slot now */
    TT_CHECK_EQ(ui_u.save_dest, PAT_SLOTS - 1u);
    save_hold_sel(2100);
    save_tap(UI_BTN_SEL, 4000);
    TT_CHECK(!pat_slot_used(&save_plib, PAT_SLOTS - 1u));
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED PATTERN 88") == 0);
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);  /* B48 */
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK(store_slot_used(&store_lib_a, STORE_USER_SLOTS - 1u));
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED B48") == 0);
    save_tap(UI_BTN_SAVE, 2000);                            /* on B48: the patch's slot now */
    TT_CHECK_EQ(ui_u.save_dest, STORE_USER_SLOTS - 1u);
    save_hold_sel(2100);
    save_tap(UI_BTN_SEL, 4000);
    TT_CHECK(!store_slot_used(&store_lib_a, STORE_USER_SLOTS - 1u));
    TT_CHECK(strcmp(ui_banner(&ui_u), "DELETED B48") == 0);
}

/* #303: after a delete done at once SAVE is still open, and its SAVE tap writes, not deletes again: the
 * slot, EMPTY a moment ago, holds the patch */
TT_TEST(save_tap_after_a_delete_writes)
{
    static store_patch out;
    save_on_other();
    save_ask_delete(1200);
    save_tap(UI_BTN_SEL, 3000);                             /* DELETED A12; SAVE stays, on 12 */
    TT_CHECK(!store_slot_used(&store_lib_a, 1));
    save_tap(UI_BTN_SAVE, 3200);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 1, &out), 0);
    TT_CHECK(strcmp(out.name, "SOUNDTRACK") == 0);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A12") == 0);
}

/* With no pattern slots (a host without them, or a SAVE before the first draws read them), SEQ view's SAVE
 * still opens and never reads them: every slot shows empty with no name, ALGORITHM's next empty slot is
 * the next one, a SEL hold asks nothing, and the write says SAVE FAILED */
TT_TEST(save_in_seq_view_without_pattern_slots_says_save_failed)
{
    (void)play_init(&ui_p);                                 /* no play_attach_patterns: plib is NULL */
    ui_init(&ui_u, &ui_p);
    save_tap(UI_BTN_SEQ, 100);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(ui_u.save_pattern);
    TT_CHECK(save_dest_reads("11", "EMPTY"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_ALGORITHM, 1, 1100);
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    save_hold_sel(1200);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_EDITING);
    save_tap(UI_BTN_SAVE, 3000);
    TT_CHECK_EQ(ui_u.state, UI_SEQ);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVE FAILED") == 0);
}

/* A P patch with every user slot used has no empty slot to start on: SAVE opens on A11, and its SAVE tap
 * asks before replacing what is there */
TT_TEST(save_with_every_slot_used_starts_at_11)
{
    static store_patch other;
    uint32_t i, written = 0;
    save_setup();
    store_from_factory(9, &other);
    for (i = 0; i < STORE_USER_SLOTS; i++)
        written += store_slot_write(&store_lib_a, &store_fake_io, i, &other) == 0;
    TT_CHECK_EQ(written, STORE_USER_SLOTS);
    TT_CHECK_EQ(play_prog(&ui_p), PLAY_PROG_P + PATCH_SOUNDTRACK);
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.save_dest, 0u);                        /* A11 */
    save_tap(UI_BTN_SAVE, 1200);
    TT_CHECK_EQ(ui_u.save_step, UI_SAVE_CONFIRM);
}

/* SAVE's "+ EDITS" for a patch is its edit buffer's: off on a patch as loaded, on once a param has moved */
TT_TEST(save_shows_the_patchs_edits)
{
    uint32_t enc;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(!save_shows_edits());
    save_tap(UI_BTN_HOME, 1100);
    enc = ui_goto(FM_PARAM_FILTER_RESONANCE);
    ui_event(&ui_u, UI_EV_ENC | enc, 5, 1200);
    save_tap(UI_BTN_SAVE, 2000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK(save_shows_edits());
}

/* A MIDI program change is taken while SAVE is open (fm1_8p.c hands it to ui_program_change in any
 * state), and a patch's SAVE asks what plays each time, not what played when it opened: a canceled SAVE's
 * draft is the new program's, and onto the slot the new program came from one SAVE tap writes, with no
 * REPLACE question */
TT_TEST(save_of_a_patch_follows_a_program_change_while_open)
{
    static store_patch other, out;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "OTHER", 5);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 1, &other), 0);   /* A12 */
    memcpy(other.name, "THIRD", 5);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 2, &other), 0);   /* A13 */
    save_tap(UI_BTN_SAVE, 1000);                            /* SAVE opens on the P patch */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(ui_program_change(&ui_u, 1, 1100), 1);      /* PC 1: A12 plays, SAVE still open */
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    TT_CHECK_EQ(play_prog(&ui_p), 1u);
    save_tap(UI_BTN_HOME, 1200);                            /* canceled: the draft is A12's */
    TT_CHECK_EQ(ui_u.save_draft_prog, 1u);
    save_tap(UI_BTN_SAVE, 2000);                            /* SAVE opens on A12 */
    TT_CHECK_EQ(ui_u.save_dest, 1u);
    TT_CHECK_EQ(ui_program_change(&ui_u, 2, 2100), 1);      /* PC 2: A13 plays */
    TT_CHECK_EQ(play_prog(&ui_p), 2u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 2200);  /* the destination: A13, where it came from */
    TT_CHECK_EQ(ui_u.save_dest, 2u);
    save_tap(UI_BTN_SAVE, 2300);                            /* its own slot: no question */
    TT_CHECK(ui_u.save_step != UI_SAVE_CONFIRM);
    TT_CHECK_EQ(ui_u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&ui_u), "SAVED A13") == 0);
    TT_CHECK_EQ(store_slot_read(&store_lib_a, 2, &out), 0);
    TT_CHECK(strcmp(out.name, "SOUNDTRACK") == 0);          /* under the name SAVE had */
}

/* the interrupt takes the queued pattern over in the gap of the save_gap_at-th look ("sync" 1,
 * handoff_test.h) of a call; save_gap_hits counts the looks */
static uint32_t save_gap_at, save_gap_hits, save_gap_took;
static void save_gap_takeover(const char *where, uint32_t n)
{
    uint32_t k;
    if (strcmp(where, "sync") != 0 || n != 1u || ++save_gap_hits != save_gap_at)
        return;
    for (k = 0; k < 40000u && seq_next_queued(play_seq(&ui_p)); k++)
        save_render(1);
    save_gap_took += !seq_next_queued(play_seq(&ui_p));
}

/* #324: SAVE's open takes the pattern, its slot, its name and its edited in one look. A, edited, plays
 * with B queued, and B takes over inside the open: in the gap of its first look, or of a second if it
 * had one. Either way what SAVE shows and what it writes are one pattern's: A's notes into A's slot
 * under A's name with "+ EDITS", or B's into B's under B's without, never one's notes under the other's
 * slot and name */
TT_TEST(save_open_is_one_look_through_a_takeover)
{
    static seq_pattern pat, out;
    static const uint8_t d4 = 62, e4 = 64;
    char name[STORE_NAME_LEN + 1u];
    uint32_t at, k, t, dest;
    for (at = 1; at <= 2u; at++) {
        save_seq_setup();                                   /* step 1 C4 */
        t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
        TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 0, &pat, "A", t), 0);
        seq_set_step(play_seq(&ui_p), 0, &e4, 1, 100);
        t = pattern_snapshot(play_patterns(&ui_p), &pat, 0);
        TT_CHECK_EQ(pattern_save(play_patterns(&ui_p), 1, &pat, "B", t), 0);
        pattern_queue(play_patterns(&ui_p), 0);            /* stopped: A at once */
        seq_set_step(play_seq(&ui_p), 0, &d4, 1, 100);     /* A, edited: D4 */
        seq_play(play_seq(&ui_p));
        save_render(4);
        pattern_queue(play_patterns(&ui_p), 1);            /* B queued */
        TT_CHECK(seq_next_queued(play_seq(&ui_p)));
        TT_CHECK_EQ(ui_u.state, UI_SEQ);
        save_gap_at = at;
        save_gap_hits = save_gap_took = 0;
        handoff_gap = save_gap_takeover;
        ui_save_open(&ui_u, 1000);                          /* (the SAVE tap's call, ui.c) */
        handoff_gap = 0;
        TT_CHECK(save_gap_hits >= 1u);                      /* the open went through the gap */
        if (at == 1u)
            TT_CHECK_EQ(save_gap_took, 1u);                 /* and B took over in it */
        TT_CHECK_EQ(ui_u.state, UI_SAVE);
        dest = ui_u.save_dest;
        TT_CHECK(dest == (save_gap_took ? 1u : 0u));        /* B's slot once it runs, else A's */
        TT_CHECK(strcmp(ui_u.save_name, dest ? "B           " : "A           ") == 0);
        TT_CHECK_EQ(save_shows_edits(), dest ? 0 : 1);
        save_tap(UI_BTN_SAVE, 1200);                        /* the confirm: waits, playing */
        TT_CHECK(ui_u.save_step != UI_SAVE_CONFIRM);
        seq_stop(play_seq(&ui_p));
        for (k = 0; k < 4000u && !play_silent(&ui_p); k++)
            save_render(1);
        (void)ui_take(&ui_u, 3000);
        TT_CHECK(strcmp(ui_banner(&ui_u), dest ? "SAVED PATTERN 12" : "SAVED PATTERN 11") == 0);
        TT_CHECK_EQ(pat_slot_read(&save_plib, 0, &out, name), 0);
        TT_CHECK(strcmp(name, "A") == 0);
        TT_CHECK_EQ(out.step[0].note[0], dest ? 60u : 62u);   /* A's slot: its D4 written, or as it was */
        TT_CHECK_EQ(pat_slot_read(&save_plib, 1, &out, name), 0);
        TT_CHECK(strcmp(name, "B") == 0);
        TT_CHECK_EQ(out.step[0].note[0], 64u);              /* B's slot: B's notes either way */
    }
}

/* ---- What SAVE shows, a band at a time (ui_save_view_*): the text and the choices the screen paints ---- */

static int save_str_is(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want) != 0) {
        printf("    %s reads \"%s\", not \"%s\"\n", what, got, want);
        return 0;
    }
    return 1;
}

/* The header: SAVE on the chip, then what it saves: PATCH from PLAY or EDIT, PATTERN from SEQ view */
TT_TEST(save_view_header_says_what_it_saves)
{
    ui_save_header h;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_header(&ui_u, &h);
    TT_CHECK(save_str_is("the chip", h.chip, "SAVE"));
    TT_CHECK(save_str_is("what", h.what, "PATCH"));
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_header(&ui_u, &h);
    TT_CHECK(save_str_is("the chip", h.chip, "SAVE"));
    TT_CHECK(save_str_is("what", h.what, "PATTERN"));
}

/* The destination row: TO, then the slot as SAVE names it: a patch's with its bank's letter (A11, and B48
 * a click back from it), a pattern's the number alone (88) */
TT_TEST(save_view_dest_names_the_slot)
{
    ui_save_dest d;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the label", d.label, "TO"));
    TT_CHECK(save_str_is("the slot", d.to, "A11"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the slot", d.to, "B48"));
    save_seq_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, -1, 1100);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the label", d.label, "TO"));
    TT_CHECK(save_str_is("the slot", d.to, "88"));
}

/* The slot's text has room for any number ui could hold (a patch's P and ten digits), as the screen's own
 * buffer had: a destination no key reaches still ends inside it, and what is there reads on its own */
TT_TEST(save_view_dest_has_room_for_any_slot_number)
{
    ui_save_dest d;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_u.save_dest = 0xFFFFFFFFu;               /* (program 4294967295: P4294967200, 96 slots before P1) */
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the slot", d.to, "P4294967200"));
    TT_CHECK(save_str_is("what is there", d.there, "EMPTY"));
}

/* "+ EDITS" beside the slot when what SAVE writes is edited (a rename saves the edits too): a patch's
 * edit buffer once a param has moved, a pattern once a step is written; nothing there otherwise */
TT_TEST(save_view_dest_says_plus_edits)
{
    ui_save_dest d;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the edits", d.edits, ""));
    save_tap(UI_BTN_HOME, 1100);
    ui_event(&ui_u, UI_EV_ENC | ui_goto(FM_PARAM_FILTER_RESONANCE), 5, 1200);
    save_tap(UI_BTN_SAVE, 2000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the edits", d.edits, "+ EDITS"));
    save_seq_setup();                           /* step 1 written: the pattern is edited */
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the edits", d.edits, "+ EDITS"));
    save_tap(UI_BTN_SAVE, 2000);                /* written: SEQ view again, the pattern as its slot's */
    save_tap(UI_BTN_SAVE, 3000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("the edits", d.edits, ""));
}

/* At the right of the destination row, what the slot holds now: EMPTY for an empty slot, the name of the
 * patch (in SEQ view's SAVE, the pattern) there, and nothing at all for one saved with no name */
TT_TEST(save_view_dest_says_what_is_there)
{
    static store_patch other;
    static seq_pattern there;
    ui_save_dest d;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "OTHER", 5);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 1, &other), 0);
    memset(other.name, 0, sizeof other.name);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 2, &other), 0);
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (11)", d.there, "EMPTY"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (12)", d.there, "OTHER"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1200);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (13)", d.there, ""));
    save_seq_setup();
    seq_pattern_empty(&there);
    there.length = 4;
    TT_CHECK_EQ(pat_slot_write(&save_plib, &store_fake_io, 1, &there, "GROOVE"), 0);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 0, &other), 0);   /* (a patch in 11) */
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (pattern 11)", d.there, "EMPTY"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (pattern 12)", d.there, "GROOVE"));
}

/* The name band: the name as its 12 cells, a space where a place is empty, and the cursor's cell, which
 * KNOB2 moves and KNOB1 changes */
TT_TEST(save_view_name_says_the_cells_and_the_cursor)
{
    ui_save_name n;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_name(&ui_u, &n);
    TT_CHECK(save_str_is("the cells", n.cell, "SOUNDTRACK  "));
    TT_CHECK_EQ(n.cursor, 0u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, 4, 1100);      /* the cursor on the D */
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB1, 1, 1200);      /* D to E */
    ui_save_view_name(&ui_u, &n);
    TT_CHECK(save_str_is("the cells", n.cell, "SOUNETRACK  "));
    TT_CHECK_EQ(n.cursor, 4u);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_KNOB2, 20, 1300);     /* clamped at the last cell */
    ui_save_view_name(&ui_u, &n);
    TT_CHECK_EQ(n.cursor, 11u);
}

/* A full 12-character name comes through whole, with its end: the struct is filled with junk first, so a
 * copy one short leaves the junk where the NUL belongs */
TT_TEST(save_view_dest_says_a_full_twelve_character_name)
{
    static store_patch other;
    ui_save_dest d;
    save_setup();
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "ABCDEFGHIJKL", STORE_NAME_LEN);
    TT_CHECK_EQ(store_slot_write(&store_lib_a, &store_fake_io, 1, &other), 0);
    save_tap(UI_BTN_SAVE, 1000);
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1100);
    memset(&d, 'x', sizeof d);
    ui_save_view_dest(&ui_u, &d);
    TT_CHECK(save_str_is("there (12)", d.there, "ABCDEFGHIJKL"));
}

TT_TEST(save_view_name_says_a_full_twelve_character_name)
{
    ui_save_name n;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    memcpy(ui_u.save_name, "ABCDEFGHIJKL", STORE_NAME_LEN + 1u);
    memset(&n, 'x', sizeof n);
    ui_save_view_name(&ui_u, &n);
    TT_CHECK(save_str_is("the cells", n.cell, "ABCDEFGHIJKL"));
}

/* The last band while the name is edited: the controls, four lines of help */
TT_TEST(save_view_lines_say_the_controls)
{
    ui_save_lines l;
    save_setup();
    save_tap(UI_BTN_SAVE, 1000);
    ui_save_view_lines(&ui_u, &l);
    TT_CHECK_EQ(l.asking, 0u);
    TT_CHECK(save_str_is("line 1", l.line[0], "PRESETS SLOT  ALGO EMPTY"));
    TT_CHECK(save_str_is("line 2", l.line[1], "K1 LETTER  K2 CURSOR"));
    TT_CHECK(save_str_is("line 3", l.line[2], "K3 INSERT/DELETE"));
    TT_CHECK(save_str_is("line 4", l.line[3], "SAVE WRITES  HOME CANCELS"));
}

/* A SAVE tap onto another patch asks first: the question, then what does it and the two ways out. PRESETS
 * to another slot takes the question away again */
TT_TEST(save_view_lines_ask_before_a_replace)
{
    ui_save_lines l;
    save_on_other();                            /* on 12, which holds OTHER */
    save_tap(UI_BTN_SAVE, 1200);
    ui_save_view_lines(&ui_u, &l);
    TT_CHECK_EQ(l.asking, 1u);
    TT_CHECK(save_str_is("the question", l.line[0], "REPLACE A12 OTHER?"));
    TT_CHECK(save_str_is("what does it", l.line[1], "SAVE AGAIN TO REPLACE"));
    TT_CHECK(save_str_is("line 3", l.line[2], "HOME CANCELS"));
    TT_CHECK(save_str_is("line 4", l.line[3], "PRESETS: OTHER SLOT"));
    ui_event(&ui_u, UI_EV_ENC | UI_ENC_PRESETS, 1, 1300);
    ui_save_view_lines(&ui_u, &l);
    TT_CHECK_EQ(l.asking, 0u);
    TT_CHECK(save_str_is("line 1", l.line[0], "PRESETS SLOT  ALGO EMPTY"));
}

/* SEL held on a slot that holds a patch asks before the delete (#303): its own question and SEL AGAIN,
 * the same ways out; HOME takes the question away and SAVE stays */
TT_TEST(save_view_lines_ask_before_a_delete)
{
    ui_save_lines l;
    save_on_other();
    save_ask_delete(1200);
    ui_save_view_lines(&ui_u, &l);
    TT_CHECK_EQ(l.asking, 1u);
    TT_CHECK(save_str_is("the question", l.line[0], "DELETE A12 OTHER?"));
    TT_CHECK(save_str_is("what does it", l.line[1], "SEL AGAIN TO DELETE"));
    TT_CHECK(save_str_is("line 3", l.line[2], "HOME CANCELS"));
    TT_CHECK(save_str_is("line 4", l.line[3], "PRESETS: OTHER SLOT"));
    save_tap(UI_BTN_HOME, 3000);
    TT_CHECK_EQ(ui_u.state, UI_SAVE);
    ui_save_view_lines(&ui_u, &l);
    TT_CHECK_EQ(l.asking, 0u);
    TT_CHECK(save_str_is("line 4", l.line[3], "SAVE WRITES  HOME CANCELS"));
}

static void run_ui_save_tests(void)
{
    TT_RUN(save_view_lines_ask_before_a_replace);
    TT_RUN(save_view_lines_ask_before_a_delete);
    TT_RUN(save_view_lines_say_the_controls);
    TT_RUN(save_view_name_says_the_cells_and_the_cursor);
    TT_RUN(save_view_name_says_a_full_twelve_character_name);
    TT_RUN(save_view_dest_says_a_full_twelve_character_name);
    TT_RUN(save_view_dest_says_what_is_there);
    TT_RUN(save_view_dest_says_plus_edits);
    TT_RUN(save_view_dest_names_the_slot);
    TT_RUN(save_view_dest_has_room_for_any_slot_number);
    TT_RUN(save_view_header_says_what_it_saves);
    TT_RUN(save_of_a_patch_follows_a_program_change_while_open);
    TT_RUN(save_open_is_one_look_through_a_takeover);
    TT_RUN(save_delete_now_of_another_patterns_slot_leaves_its_edits_off);
    TT_RUN(save_delete_now_of_a_resting_patterns_slot_shows_no_edits);
    TT_RUN(save_in_seq_view_failed_write_and_delete_say_so);
    TT_RUN(save_in_seq_view_cancels_in_a_patchs_words);
    TT_RUN(save_banner_names_the_last_slot);
    TT_RUN(save_tap_after_a_delete_writes);
    TT_RUN(save_in_seq_view_without_pattern_slots_says_save_failed);
    TT_RUN(save_with_every_slot_used_starts_at_11);
    TT_RUN(save_shows_the_patchs_edits);
    TT_RUN(save_pattern_destination_wraps_at_88);
    TT_RUN(save_sel_held_asks_to_delete);
    TT_RUN(save_sel_again_deletes_the_slot);
    TT_RUN(save_delete_waits_for_silence_and_cancels);
    TT_RUN(save_delete_question_cancels);
    TT_RUN(save_delete_of_the_loaded_slot_keeps_the_sound_edited);
    TT_RUN(save_deleted_slot_is_empty_everywhere);
    TT_RUN(save_asks_delete_of_an_unnamed_pattern_without_a_gap);
    TT_RUN(save_asks_replace_of_an_unnamed_pattern_without_a_gap);
    TT_RUN(save_asks_replace_of_an_unnamed_patch_without_a_gap);
    TT_RUN(save_in_seq_view_deletes_the_playing_pattern);
    TT_RUN(save_delete_question_fits_the_screen);
    TT_RUN(save_sel_held_from_before_save_does_not_ask);
    TT_RUN(save_delete_of_the_queued_pattern_cancels_the_queue);
    TT_RUN(save_right_after_a_takeover_targets_the_running_slot);
    TT_RUN(save_waiting_through_a_pattern_load_keeps_the_loaded_one);
    TT_RUN(save_open_through_a_takeover_writes_the_pattern_it_opened_on);
    TT_RUN(save_delete_now_of_the_open_patterns_slot_shows_its_edits);
    TT_RUN(save_delete_now_after_a_takeover_shows_the_snapshots_edits);
    TT_RUN(save_failed_delete_says_so);
    TT_RUN(save_hammered_with_a_store_keeps_its_states);
    TT_RUN(save_tap_opens_save_at_the_first_empty_slot);
    TT_RUN(save_writes_the_edit_buffer_when_silent);
    TT_RUN(save_presets_picks_the_destination);
    TT_RUN(save_algorithm_finds_empty_slots);
    TT_RUN(save_asks_before_replacing_another_patch);
    TT_RUN(save_edits_the_name);
    TT_RUN(save_insert_delete_counts_every_click);
    TT_RUN(save_keeps_a_canceled_name_as_a_draft);
    TT_RUN(save_cancels_on_home_only_and_ignores_the_rest);
    TT_RUN(save_waits_for_silence);
    TT_RUN(save_held_forces_a_waiting_write);
    TT_RUN(save_home_cancels_a_waiting_write);
    TT_RUN(save_failed_write_says_so);
    TT_RUN(save_leds_of_idle_buttons_are_off);
    TT_RUN(save_sel_does_not_take_the_keys);
    TT_RUN(save_opened_with_sel_held_ends_the_keypad);
    TT_RUN(save_has_the_screen_and_takes_the_jump_down);
    TT_RUN(save_without_a_store_says_save_failed);
    TT_RUN(save_waits_while_the_sequencer_runs);
    TT_RUN(save_waits_while_play_waits_for_the_clock);
    TT_RUN(save_force_and_cancel_work_while_the_sequencer_runs);
    TT_RUN(save_in_seq_view_writes_the_pattern);
    TT_RUN(save_keeps_a_steps_bend_mod_and_move);
    TT_RUN(save_in_seq_view_picks_pattern_slots);
    TT_RUN(save_in_seq_view_waits_for_the_stop);
    TT_RUN(save_in_seq_view_keeps_its_own_draft);
}
