/* The instrument (firmware/instrument.c): ui, play, seq, the settings and the importer in the order
 * fm1-dock's hooks drive them. These tests are a host: the recorder below defines the inst_host_*
 * outputs, as fm1_8p.c does on the device, so a test drives exactly what the device's host drives. */
#include "../firmware/instrument.h"

/* ---------------------------------------------------------------- the recorder */
enum { REC_MIDI = 1, REC_LED, REC_KEY_LED, REC_KEY_BASE, REC_SENSE, REC_PAINT, REC_LOG };
typedef struct {
    uint32_t kind, a, b, c;
} rec_out;
#define REC_MAX 512u
static rec_out rec[REC_MAX];
static uint32_t rec_n, rec_lost;
static uint32_t rec_ms = 1000, rec_ticks, rec_idle = 1;

static void rec_reset(void)
{
    rec_n = 0;
    rec_lost = 0;
}

static void rec_put(uint32_t kind, uint32_t a, uint32_t b, uint32_t c)
{
    if (rec_n >= REC_MAX) {
        rec_lost++;
        return;
    }
    rec[rec_n].kind = kind;
    rec[rec_n].a = a;
    rec[rec_n].b = b;
    rec[rec_n].c = c;
    rec_n++;
}

uint32_t inst_host_ms(void) { return rec_ms; }
uint32_t inst_host_ticks(void) { return rec_ticks; }
void inst_host_midi(uint32_t st, uint32_t d1, uint32_t d2) { rec_put(REC_MIDI, st, d1, d2); }
void inst_host_led(uint32_t button, uint32_t v) { rec_put(REC_LED, button, v, 0); }
void inst_host_key_led(uint32_t k, uint32_t v) { rec_put(REC_KEY_LED, k, v, 0); }
void inst_host_key_base(int32_t note) { rec_put(REC_KEY_BASE, (uint32_t)note, 0, 0); }
void inst_host_sense(uint32_t curve) { rec_put(REC_SENSE, curve, 0, 0); }
static inst inst_i;
/* a paint: the full flag and the theme the screen is in as it paints */
void inst_host_paint(uint32_t full) { rec_put(REC_PAINT, full, ui_theme_shown(&inst_i.u), 0); }
uint32_t inst_host_paint_idle(void) { return rec_idle; }
void inst_host_log(const char *s, uint32_t v)
{
    (void)s;
    rec_put(REC_LOG, v, 0, 0);
}

/* how many outputs of this kind the recorder holds */
static uint32_t rec_count(uint32_t kind)
{
    uint32_t i, n = 0;
    for (i = 0; i < rec_n; i++)
        n += rec[i].kind == kind;
    return n;
}

/* the i-th (0: first) output of this kind, or 0 */
static const rec_out *rec_nth(uint32_t kind, uint32_t i)
{
    uint32_t j;
    for (j = 0; j < rec_n; j++)
        if (rec[j].kind == kind && i-- == 0)
            return &rec[j];
    return 0;
}

static uint32_t rec_midi_is(uint32_t i, uint32_t st, uint32_t d1, uint32_t d2)
{
    const rec_out *r = rec_nth(REC_MIDI, i);
    return r && r->a == st && r->b == d1 && r->c == d2;
}

/* (inst_i, above: the instrument under test, static as the host keeps it: the engine's 8.8 KiB) */

/* a fresh instrument without banks or settings, past the boot */
static void inst_setup(void)
{
    rec_reset();
    rec_ms = 1000;
    rec_ticks = 0;
    rec_idle = 1;
    TT_CHECK_EQ(inst_init(&inst_i, 0, 0), 0);
    rec_reset();
}

/* the same, past the boot screen (a knob skips it, nothing else) */
static void inst_setup_played(void)
{
    inst_setup();
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 0);
    TT_CHECK_EQ(inst_i.u.boot, 0u);
    rec_reset();
}

/* a panel button tapped at ms */
static void inst_tap(uint32_t button, uint32_t ms)
{
    rec_ms = ms;
    inst_panel(&inst_i, UI_EV_BTN_DOWN | button, 0);
    rec_ms = ms + 50u;
    inst_panel(&inst_i, UI_EV_BTN_UP | button, 0);
}

/* key k down (vel) or up at ms */
static void inst_key_at(uint32_t k, int down, int32_t vel, uint32_t ms)
{
    rec_ms = ms;
    inst_key(&inst_i, k, down, vel);
}

/* audio blocks, as the host's render() runs them, until the playhead is at step want */
static void inst_render_to(int32_t want)
{
    uint32_t i, k;
    for (k = 0; k < 400u && seq_step_now(play_seq(inst_play(&inst_i))) != want; k++) {
        for (i = 0; i < 2 * PLAY_BLOCK; i++)
            ui_out[i] = 0;
        play_render(inst_play(&inst_i), ui_out, PLAY_BLOCK);
    }
}

/* KEY TRANSPOSE on and playing C3 on step 1, the panel past the boot */
static seq *inst_setup_key_transpose(void)
{
    static const uint8_t C3[1] = {48};
    seq *s;
    inst_setup_played();
    s = play_seq(inst_play(&inst_i));
    seq_set_step(s, 0, C3, 1, 100);
    seq_set_key_transpose(s, 1);
    inst_tap(UI_BTN_PLAY, 1000);
    inst_render_to(0);
    rec_reset();
    return s;
}

/* ---------------------------------------------------------------- keys */
/* A key plays and goes out as MIDI on G12's channel: its note-on with the velocity, its note-off */
TT_TEST(inst_key_sends_its_note_on_and_off_on_g12s_channel)
{
    inst_setup();
    inst_i.u.set.midi_out = 3;                                /* G12: channel 3 */
    inst_key(&inst_i, 0, 1, 100);
    TT_CHECK_EQ(rec_count(REC_MIDI), 1u);
    TT_CHECK(rec_midi_is(0, 0x92u, PLAY_KEY0, 100));         /* F3 */
    inst_key(&inst_i, 0, 0, 0);
    TT_CHECK_EQ(rec_count(REC_MIDI), 2u);
    TT_CHECK(rec_midi_is(1, 0x82u, PLAY_KEY0, 0));
}

/* G12 changed while a key is down: its note-off still goes on its note-on's channel */
TT_TEST(inst_key_off_goes_on_the_note_ons_channel)
{
    inst_setup();
    inst_i.u.set.midi_out = 3;
    inst_key(&inst_i, 4, 1, 90);
    inst_i.u.set.midi_out = 7;
    inst_key(&inst_i, 4, 0, 0);
    TT_CHECK(rec_midi_is(0, 0x92u, PLAY_KEY0 + 4u, 90));
    TT_CHECK(rec_midi_is(1, 0x82u, PLAY_KEY0 + 4u, 0));
}

/* A key past the FM-1's 27 (an SMK-37's, say) does nothing */
TT_TEST(inst_key_past_the_keys_is_dropped)
{
    inst_setup();
    inst_key(&inst_i, PLAY_KEYS, 1, 100);
    TT_CHECK_EQ(rec_n, 0u);
    TT_CHECK(play_silent(inst_play(&inst_i)));
}

/* SEL held: the keys are the keypad, they make no sound and send nothing; the keypad's LEDs go out */
TT_TEST(inst_key_taken_by_the_keypad_makes_no_sound)
{
    inst_setup_played();
    inst_panel(&inst_i, UI_EV_BTN_DOWN | UI_BTN_SEL, 0);
    TT_CHECK(rec_count(REC_KEY_LED) > 0u);
    rec_reset();
    inst_key(&inst_i, 0, 1, 100);
    TT_CHECK_EQ(rec_count(REC_MIDI), 0u);
    TT_CHECK(play_silent(inst_play(&inst_i)));
}

/* ---------------------------------------------------------------- panel */
/* G22 CC SEND on: a knob turn goes out as its CC on G12's channel */
TT_TEST(inst_panel_knob_turn_sends_its_cc)
{
    const rec_out *r;
    inst_setup_played();
    inst_i.u.set.cc_send = 1;
    inst_i.u.set.midi_out = 2;
    inst_tap(UI_BTN_ENV, 1000);                               /* 5A VCF */
    rec_reset();
    rec_ms = 2000;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_KNOB3, 3);        /* CUTOFF */
    TT_CHECK_EQ(rec_count(REC_MIDI), 1u);
    r = rec_nth(REC_MIDI, 0);
    TT_CHECK(r && r->a == 0xB1u);
}

/* The section LEDs go out when one changes, and only then */
TT_TEST(inst_leds_go_out_only_when_they_change)
{
    const rec_out *r;
    inst_setup_played();
    inst_tap(UI_BTN_ENV, 1000);                               /* ENV lights */
    r = rec_nth(REC_LED, 0);
    TT_CHECK(r && r->a == UI_BTN_ENV && r->b != 0u);
    rec_reset();
    rec_ms = 1200;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 0);       /* nothing changes */
    TT_CHECK_EQ(rec_count(REC_LED), 0u);
    TT_CHECK_EQ(rec_count(REC_KEY_LED), 0u);
}

/* OCT+: the keys play an octave up, both OCT LEDs say so and the host's key 0 moves (F4) */
TT_TEST(inst_oct_up_moves_the_keys_and_lights_both_leds)
{
    const rec_out *r;
    inst_setup_played();
    inst_panel(&inst_i, UI_EV_BTN_DOWN | INST_BTN_OCT_UP, 0);
    TT_CHECK_EQ(rec_count(REC_KEY_BASE), 1u);
    TT_CHECK_EQ(rec_nth(REC_KEY_BASE, 0)->a, PLAY_KEY0 + 12u);
    r = rec_nth(REC_LED, 0);
    TT_CHECK(r && r->a == INST_BTN_OCT_DOWN);
    r = rec_nth(REC_LED, 1);
    TT_CHECK(r && r->a == INST_BTN_OCT_UP && r->b != 0u);
    rec_reset();
    inst_key(&inst_i, 0, 1, 100);
    TT_CHECK(rec_midi_is(0, 0x90u, PLAY_KEY0 + 12u, 100));
}

/* On the boot screen OCT only skips it: the keys stay where they were */
TT_TEST(inst_oct_is_ignored_on_the_boot_screen)
{
    inst_setup();
    inst_panel(&inst_i, UI_EV_BTN_DOWN | INST_BTN_OCT_UP, 0);
    TT_CHECK_EQ(rec_count(REC_KEY_BASE), 0u);
    TT_CHECK_EQ(inst_i.u.boot, 0u);
    inst_panel(&inst_i, UI_EV_BTN_UP | INST_BTN_OCT_UP, 0);
    rec_reset();
    inst_key(&inst_i, 0, 1, 100);
    TT_CHECK(rec_midi_is(0, 0x90u, PLAY_KEY0, 100));
}

/* ---------------------------------------------------------------- SEQ view through the keys */
/* Tap a step, then play (Eric): the white key moves the cursor there and arms it; then all 27 keys
 * (and MIDI in) play, and the notes played go to that step, the first PLAY_VOICES pressed at the
 * highest velocity, when the last is let go; the cursor moves on to the next step and the white keys
 * are steps again. */
TT_TEST(seq_tap_a_step_then_play_writes_it)
{
    seq *s;
    const seq_step *st;
    inst_setup_played();
    s = play_seq(inst_play(&inst_i));
    inst_tap(UI_BTN_SEQ, 1000);
    inst_key_at(SEQ_WK[4], 1, 100, 1100);                     /* C4: step 5 */
    inst_key_at(SEQ_WK[4], 0, 0, 1150);
    TT_CHECK_EQ(rec_count(REC_MIDI), 0u);                     /* (a step: no sound) */
    TT_CHECK_EQ(inst_i.u.seq_cursor, 4u);
    TT_CHECK(inst_i.u.seq_armed);
    inst_key_at(SEQ_WK[4], 1, 100, 1200);                     /* the same key now plays: C4 */
    inst_key_at(SEQ_BK[3], 1, 90, 1210);                      /* a black key plays too: C#4 */
    inst_key_at(SEQ_WK[6], 1, 110, 1220);                     /* E4 */
    TT_CHECK(rec_midi_is(0, 0x90u, 60, 100));
    inst_key_at(SEQ_WK[6], 0, 0, 1300);                       /* let go one by one: */
    TT_CHECK_EQ(seq_get_step(s, 4)->kind, (uint8_t)SEQ_REST); /* (not yet) */
    inst_key_at(SEQ_BK[3], 0, 0, 1310);
    inst_key_at(SEQ_WK[4], 0, 0, 1320);                       /* the last: written */
    st = seq_get_step(s, 4);
    TT_CHECK_EQ(st->kind, (uint8_t)SEQ_NOTES_ON);
    TT_CHECK_EQ(st->n, 3u);
    TT_CHECK(st->note[0] == 60 && st->note[1] == 61 && st->note[2] == 64);
    TT_CHECK_EQ(st->vel, 110u);
    TT_CHECK_EQ(inst_i.u.seq_cursor, 5u);                     /* on to the next */
    TT_CHECK(!inst_i.u.seq_armed);
    rec_reset();
    inst_key_at(SEQ_WK[0], 1, 100, 1400);                     /* white keys are steps again */
    inst_key_at(SEQ_WK[0], 0, 0, 1450);
    TT_CHECK_EQ(rec_count(REC_MIDI), 0u);
    rec_ms = 1500;
    inst_midi(&inst_i, 0x90u, 67, 100);                       /* MIDI in plays and writes the same: G4 */
    inst_midi(&inst_i, 0x80u, 67, 0);
    TT_CHECK_EQ(seq_get_step(s, 0)->kind, (uint8_t)SEQ_NOTES_ON);
    TT_CHECK_EQ(seq_get_step(s, 0)->note[0], 67u);
    TT_CHECK_EQ(inst_i.u.seq_cursor, 1u);
}

/* A tapped step with nothing played only moves the cursor: after UI_SEQ_ARM_MS with no note, or at
 * any other control, the white keys are steps again; a note down keeps it armed till it's let go */
TT_TEST(seq_armed_step_lets_go_without_a_note)
{
    seq *s;
    inst_setup_played();
    s = play_seq(inst_play(&inst_i));
    inst_tap(UI_BTN_SEQ, 1000);
    inst_key_at(SEQ_WK[2], 1, 100, 1100);
    inst_key_at(SEQ_WK[2], 0, 0, 1150);
    (void)ui_take(&inst_i.u, 1100 + UI_SEQ_ARM_MS - 10u);
    TT_CHECK(inst_i.u.seq_armed);
    (void)ui_take(&inst_i.u, 1100 + UI_SEQ_ARM_MS);           /* the time's up */
    TT_CHECK(!inst_i.u.seq_armed);
    TT_CHECK_EQ(inst_i.u.seq_cursor, 2u);
    TT_CHECK_EQ(seq_get_step(s, 2)->kind, (uint8_t)SEQ_REST);
    inst_key_at(SEQ_WK[7], 1, 100, 5000);                     /* again; a knob lets go of it */
    inst_key_at(SEQ_WK[7], 0, 0, 5050);
    rec_ms = 5100;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_KNOB1, 1);
    TT_CHECK(!inst_i.u.seq_armed);
    inst_key_at(SEQ_WK[8], 1, 100, 6000);                     /* a note down: no time limit */
    inst_key_at(SEQ_WK[8], 0, 0, 6050);
    inst_key_at(SEQ_WK[1], 1, 100, 6100);                     /* G3 */
    (void)ui_take(&inst_i.u, 6000 + 10u * UI_SEQ_ARM_MS);
    TT_CHECK(inst_i.u.seq_armed);
    inst_key_at(SEQ_WK[1], 0, 0, 60000);
    TT_CHECK_EQ(seq_get_step(s, 8)->note[0], 55u);
}

/* ---------------------------------------------------------------- MIDI in */
/* G11 on channel 1: an all-notes-off on another channel is dropped before KEY TRANSPOSE sees it, so the
 * note it holds stays held (E4 then doesn't set it alone); nothing goes out */
TT_TEST(inst_midi_cc_on_another_channel_is_dropped_before_key_transpose)
{
    seq *s = inst_setup_key_transpose();
    inst_i.u.set.midi_in = 1;
    inst_midi(&inst_i, 0x90u, 62, 100);                      /* D4: +2, held */
    TT_CHECK_EQ(seq_transpose(s), 2);
    inst_midi(&inst_i, 0xB5u, 120, 0);                       /* channel 6's all sound off */
    inst_midi(&inst_i, 0x90u, 64, 100);                      /* E4: D4 is still the lowest held */
    TT_CHECK_EQ(seq_transpose(s), 2);
    TT_CHECK_EQ(rec_n, 0u);
}

/* CC 123 on G11's channel lets go of the notes KEY TRANSPOSE held: the next sets it alone */
TT_TEST(inst_midi_all_notes_off_lets_go_key_transposes_notes)
{
    seq *s = inst_setup_key_transpose();
    inst_i.u.set.midi_in = 1;
    inst_midi(&inst_i, 0x90u, 62, 100);
    inst_midi(&inst_i, 0xB0u, 123, 0);
    inst_midi(&inst_i, 0x90u, 64, 100);                      /* E4 alone: +4 */
    TT_CHECK_EQ(seq_transpose(s), 4);
}

/* one audio block, as the host's render() runs it */
static void inst_render_block(void)
{
    uint32_t i;
    for (i = 0; i < 2 * PLAY_BLOCK; i++)
        ui_out[i] = 0;
    play_render(inst_play(&inst_i), ui_out, PLAY_BLOCK);
}

/* A MIDI note KEY TRANSPOSE takes makes no sound: no voice starts; with KEY TRANSPOSE off the same note
 * starts one */
TT_TEST(inst_midi_note_taken_by_key_transpose_does_not_sound)
{
    fm_engine *e;
    uint8_t n0;
    seq *s = inst_setup_key_transpose();
    e = &inst_play(&inst_i)->engine;
    inst_render_block();
    n0 = fm_engine_active_voices(e);
    inst_midi(&inst_i, 0x90u, 62, 100);
    inst_render_block();
    TT_CHECK_EQ(fm_engine_active_voices(e), n0);
    seq_set_key_transpose(s, 0);
    inst_midi(&inst_i, 0x90u, 74, 100);
    inst_render_block();
    TT_CHECK_EQ(fm_engine_active_voices(e), n0 + 1u);
}

/* A CC on the map sets its parameter as its knob would: CC 52 (JX map) is VCF CUTOFF */
TT_TEST(inst_midi_cc_on_the_map_sets_its_param)
{
    const fm_param_info *in = fm_param_info_get(FM_PARAM_FILTER_CUTOFF_CENTS);
    inst_setup_played();
    inst_i.u.set.cc_map = UI_CC_MAP_JX;
    inst_midi(&inst_i, 0xB0u, 52, 127);
    TT_CHECK_EQ(play_get_param(inst_play(&inst_i), FM_PARAM_FILTER_CUTOFF_CENTS), in->max);
    inst_midi(&inst_i, 0xB0u, 52, 0);
    TT_CHECK_EQ(play_get_param(inst_play(&inst_i), FM_PARAM_FILTER_CUTOFF_CENTS), in->min);
}

/* G14 CLOCK OUT on: what fell due goes out as soon as a clock byte comes in, before the next pass */
TT_TEST(inst_midi_clock_byte_in_sends_clock_out_at_once)
{
    play *p;
    inst_setup_played();
    p = inst_play(&inst_i);
    seq_set_clock_source(play_seq(p), SEQ_CLK_INT);
    seq_set_clock_out(play_seq(p), 1);
    inst_tap(UI_BTN_PLAY, 1000);
    inst_render_block();                                      /* the start falls due */
    rec_reset();
    inst_midi(&inst_i, 0xF8u, 0, 0);                          /* (INT: the clock in is ignored) */
    TT_CHECK(rec_count(REC_MIDI) >= 1u);
    TT_CHECK(rec_midi_is(0, 0xFAu, 0, 0));
}

/* A MIDI program change is taken while SAVE is open (inst_midi hands it to ui_program_change in any
 * state), and a patch's SAVE asks what plays each time, not what played when it opened: a canceled SAVE's
 * draft is the new program's, and onto the slot the new program came from one SAVE tap writes, with no
 * REPLACE question */
TT_TEST(save_of_a_patch_follows_a_program_change_while_open)
{
    static store_patch other, out;
    play *p;
    uint32_t k;
    store_flash_blank();
    rec_reset();
    TT_CHECK_EQ(inst_init(&inst_i, &store_fake_io, 0), 0);
    p = inst_play(&inst_i);
    for (k = 0; k < 20u && play_store_pending(p); k++)       /* the boot's reads, a bank a pass */
        inst_pass(&inst_i, 0);
    TT_CHECK(!play_store_pending(p));
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 0);       /* past the boot */
    inst_tap(UI_BTN_ENV, 500);
    store_from_factory(9, &other);
    memset(other.name, 0, sizeof other.name);
    memcpy(other.name, "OTHER", 5);
    TT_CHECK_EQ(store_slot_write(&inst_i.lib, &store_fake_io, 1, &other), 0);   /* A12 */
    memcpy(other.name, "THIRD", 5);
    TT_CHECK_EQ(store_slot_write(&inst_i.lib, &store_fake_io, 2, &other), 0);   /* A13 */
    inst_tap(UI_BTN_SAVE, 1000);                              /* SAVE opens on the P patch */
    TT_CHECK_EQ(inst_i.u.state, UI_SAVE);
    rec_ms = 1100;
    inst_midi(&inst_i, 0xC0u, 1, 0);                          /* PC 1: A12 plays, SAVE still open */
    TT_CHECK_EQ(inst_i.u.state, UI_SAVE);
    TT_CHECK_EQ(play_prog(p), 1u);
    inst_tap(UI_BTN_HOME, 1200);                              /* canceled: the draft is A12's */
    TT_CHECK_EQ(inst_i.u.save_draft_prog, 1u);
    inst_tap(UI_BTN_SAVE, 2000);                              /* SAVE opens on A12 */
    TT_CHECK_EQ(inst_i.u.save_dest, 1u);
    rec_ms = 2100;
    inst_midi(&inst_i, 0xC0u, 2, 0);                          /* PC 2: A13 plays */
    TT_CHECK_EQ(play_prog(p), 2u);
    rec_ms = 2200;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_PRESETS, 1);      /* the destination: A13, where it came from */
    TT_CHECK_EQ(inst_i.u.save_dest, 2u);
    inst_tap(UI_BTN_SAVE, 2300);                              /* its own slot: no question */
    TT_CHECK(inst_i.u.save_step != UI_SAVE_CONFIRM);
    TT_CHECK_EQ(inst_i.u.state, UI_EDIT);
    TT_CHECK(strcmp(ui_banner(&inst_i.u), "SAVED A13") == 0);
    TT_CHECK_EQ(store_slot_read(&inst_i.lib, 2, &out), 0);
    TT_CHECK(strcmp(out.name, "SOUNDTRACK") == 0);            /* under the name SAVE had */
}

/* ---------------------------------------------------------------- the main loop's pass */
/* The first pass loads GLO's settings from the host's record, before it paints (the screen comes up in
 * its theme), and sets seq's clock source and clock out from them; later passes don't load it again */
TT_TEST(inst_first_pass_loads_settings_once)
{
    static const uint8_t pairs[] = {3, 1, 4, 1, 12, UI_THEME_NIGHT};   /* G13 INT, G14 ON, NIGHT */
    static const uint8_t day[] = {12, UI_THEME_MEMBRANE};
    seq *s;
    const rec_out *r;
    set_host_record(pairs, 3);
    rec_reset();
    TT_CHECK_EQ(inst_init(&inst_i, 0, &set_fake_io), 0);
    s = play_seq(inst_play(&inst_i));
    TT_CHECK_EQ(ui_theme_shown(&inst_i.u), (uint32_t)UI_THEME_MEMBRANE);
    inst_pass(&inst_i, 0);
    r = rec_nth(REC_PAINT, 0);
    TT_CHECK(r && r->b == UI_THEME_NIGHT);
    TT_CHECK_EQ(s->clk_src, (uint8_t)SEQ_CLK_INT);
    TT_CHECK_EQ(s->out_want, 1u);
    set_host_record(day, 1);
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(inst_i.u.set.theme, (uint32_t)UI_THEME_NIGHT);
}

/* G31: the host's velocity curve is sent when it changes, once */
TT_TEST(inst_pass_sends_the_velocity_curve_once_per_change)
{
    inst_setup_played();
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(rec_count(REC_SENSE), 0u);                    /* 100 %: the host's own, as it starts */
    inst_i.u.set.vel_curve_pct = 150;
    inst_pass(&inst_i, 0);
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(rec_count(REC_SENSE), 1u);
    TT_CHECK_EQ(rec_nth(REC_SENSE, 0)->a, (UI_SENSE_CURVE_HOST * 150u + 50u) / 100u);
}

/* A full pass (the host's: back from its picker) sends every LED, OCT's and the sections' before the
 * paint, the keys' after it */
TT_TEST(inst_full_pass_sends_every_led_then_paints)
{
    uint32_t i, paint_at = REC_MAX;
    inst_setup_played();
    inst_pass(&inst_i, 0);
    rec_reset();
    inst_pass(&inst_i, 1);
    TT_CHECK_EQ(rec_count(REC_PAINT), 1u);
    TT_CHECK_EQ(rec_nth(REC_PAINT, 0)->a, 1u);
    TT_CHECK_EQ(rec_count(REC_LED), 2u + 9u);
    TT_CHECK_EQ(rec_count(REC_KEY_LED), PLAY_KEYS);
    TT_CHECK_EQ(rec_count(REC_KEY_BASE), 1u);
    for (i = 0; i < rec_n; i++)
        if (rec[i].kind == REC_PAINT)
            paint_at = i;
    for (i = 0; i < rec_n; i++) {
        if (rec[i].kind == REC_LED)
            TT_CHECK(i < paint_at);
        if (rec[i].kind == REC_KEY_LED)
            TT_CHECK(i > paint_at);
    }
}

/* GLO and the store together, as the passes run them: THEME turned to NIGHT on its page is saved once
 * settled and silent, and a fresh unit loads it back. */
TT_TEST(settings_glo_change_saves_and_loads_back)
{
    uint32_t ms = 1000;
    set_host_blank();
    rec_reset();
    TT_CHECK_EQ(inst_init(&inst_i, 0, &set_fake_io), 0);
    rec_ms = ms;
    inst_pass(&inst_i, 0);                                    /* the first: no record, the defaults */
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 0);       /* past the boot */
    inst_tap(UI_BTN_GLO, ms);
    rec_ms = ms + 100u;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 2);       /* G31..G34 */
    rec_ms = ms + 200u;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_KNOB4, 1);        /* G34 THEME: NIGHT PANEL */
    TT_CHECK_EQ(inst_i.u.set.theme, (uint32_t)UI_THEME_NIGHT);
    rec_ms = ms + 1000u;
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(set_host_saves, 0u);                          /* not settled yet */
    rec_ms = ms + 2200u;
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(set_host_saves, 1u);
    TT_CHECK_EQ(inst_init(&inst_i, 0, &set_fake_io), 0);     /* power off and on */
    TT_CHECK_EQ(inst_i.u.set.theme, (uint32_t)UI_THEME_MEMBRANE);
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(inst_i.u.set.theme, (uint32_t)UI_THEME_NIGHT);
}

/* A queued pattern taking over at the pass's end redraws the whole roll and the readout: the main
 * loop's pass takes it in */
TT_TEST(seq_roll_redraws_whole_when_the_next_pattern_takes_over)
{
    uint32_t d;
    play *p;
    inst_setup_played();
    p = inst_play(&inst_i);
    inst_tap(UI_BTN_SEQ, 1000);
    inst_tap(UI_BTN_PLAY, 1100);
    inst_render_to(0);
    rec_ms = 1200;
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_PRESETS, 1);      /* NEXT PATTERN 12 */
    inst_render_to(15);
    (void)ui_take(&inst_i.u, 1300);
    (void)ui_seq_roll_take(&inst_i.u);
    inst_render_to(0);                                        /* the pass ends: 12 plays */
    rec_ms = 1350;
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(pattern_running(play_patterns(p), 0), 1u);
    d = ui_take(&inst_i.u, 1400);
    TT_CHECK(d & UI_D_FOCUS);
    TT_CHECK_EQ(ui_seq_roll_take(&inst_i.u), 0xFFFFu);
}

/* ---------------------------------------------------------------- the boot passes */
/* a fresh instrument on the blank RAM flash, its banks not read yet */
static void inst_setup_flash(void)
{
    store_flash_blank();
    rec_reset();
    rec_ms = 1000;
    rec_idle = 1;
    TT_CHECK_EQ(inst_init(&inst_i, &store_fake_io, 0), 0);
    rec_reset();
}

/* Between the boot screen's parts a pass reads one flash bank, only while the paint has nothing to draw
 * (a bank's read stalls the main loop); the load bar redraws after it */
TT_TEST(inst_boot_reads_a_bank_only_while_the_paint_is_idle)
{
    play *p = inst_play(&inst_i);
    inst_setup_flash();
    rec_idle = 0;                                             /* a part being drawn */
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(play_store_progress(p), 0u);
    TT_CHECK_EQ(rec_count(REC_PAINT), 1u);
    rec_idle = 1;
    inst_i.u.dirty = 0;
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(play_store_progress(p), 1u);
    TT_CHECK_EQ(rec_count(REC_PAINT), 2u);
    TT_CHECK(inst_i.u.dirty & UI_D_FOOT);
}

/* A full request (the host's) is painted first: no bank is read in that pass */
TT_TEST(inst_boot_paints_a_full_request_before_a_bank)
{
    play *p = inst_play(&inst_i);
    inst_setup_flash();
    inst_pass(&inst_i, 1);
    TT_CHECK_EQ(play_store_progress(p), 0u);
    TT_CHECK_EQ(rec_nth(REC_PAINT, 0)->a, 1u);
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(play_store_progress(p), 1u);
    TT_CHECK_EQ(rec_nth(REC_PAINT, 1)->a, 0u);
}

/* Once every bank is read the passes go on to the rest (the boot screen may end: shown its time, it
 * gives way to PLAY), and the slots are there */
TT_TEST(inst_boot_ends_once_the_banks_are_read)
{
    play *p = inst_play(&inst_i);
    uint32_t k;
    inst_setup_flash();
    (void)ui_take(&inst_i.u, 1000);                           /* the boot screen's first draw */
    for (k = 0; k < 20u && play_store_pending(p); k++)
        inst_pass(&inst_i, 0);
    TT_CHECK_EQ(play_store_progress(p), (uint32_t)PLAY_STORE_BANKS);
    TT_CHECK_EQ(inst_i.u.boot_loaded, 0u);
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(inst_i.u.boot_loaded, 1u);
    (void)ui_take(&inst_i.u, 1000 + UI_BOOT_MS);
    TT_CHECK_EQ(inst_i.u.boot, 0u);
    TT_CHECK(patch_now_ready(play_program(p)));
}

/* ---------------------------------------------------------------- SysEx and release */
/* the instrument on the RAM flash with its banks read, past the boot */
static void inst_setup_read(void)
{
    uint32_t k;
    inst_setup_flash();
    for (k = 0; k < 20u && play_store_pending(inst_play(&inst_i)); k++)
        inst_pass(&inst_i, 0);
    inst_panel(&inst_i, UI_EV_ENC | UI_ENC_SELECT, 0);
    rec_reset();
}

/* a file f of size bytes sent as fm1-dock's MODULE frames ('B', 'D' of chunk bytes, 'E') into slot arg:
 * the last answer */
static int inst_send(const uint8_t *f, uint32_t size, uint32_t arg, uint32_t chunk)
{
    uint8_t fr[5u + 256u];
    uint32_t at;
    int rc;
    fr[0] = 'B';
    syx_put32(fr + 1, size);
    syx_put32(fr + 5, arg);
    if ((rc = inst_data(&inst_i, fr, 9)) != 0)
        return rc;
    for (at = 0; at < size; at += chunk) {
        uint32_t k = size - at < chunk ? size - at : chunk;
        fr[0] = 'D';
        syx_put32(fr + 1, at);
        memcpy(fr + 5, f + at, k);
        if ((rc = inst_data(&inst_i, fr, 5u + k)) != 0)
            return rc;
    }
    fr[0] = 'E';
    return inst_data(&inst_i, fr, 1);
}

/* G14 on and playing, the module let go: exactly one stop goes out, the last thing sent */
TT_TEST(inst_release_sends_one_stop)
{
    play *p;
    uint32_t i, stops = 0;
    const rec_out *last;
    inst_setup_played();
    p = inst_play(&inst_i);
    seq_set_clock_source(play_seq(p), SEQ_CLK_INT);
    seq_set_clock_out(play_seq(p), 1);
    inst_tap(UI_BTN_PLAY, 1000);
    for (i = 0; i < 8u; i++) {
        inst_render_block();
        inst_pass(&inst_i, 0);
    }
    rec_reset();
    inst_release(&inst_i);
    for (i = 0; i < rec_n; i++)
        stops += rec[i].kind == REC_MIDI && rec[i].a == 0xFCu;
    TT_CHECK_EQ(stops, 1u);
    last = rec_nth(REC_MIDI, rec_count(REC_MIDI) - 1u);
    TT_CHECK(last && last->a == 0xFCu);
}

/* Switched away with bank B still to write (the module's release): the flush writes it, as bank A's. */
TT_TEST(syx_flush_writes_bank_b_too)
{
    uint32_t n;
    inst_setup_read();
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(inst_send(syx_file, n, 111, 256), SYX_OK);
    TT_CHECK_EQ(store_flash.len[5], -1);
    inst_release(&inst_i);
    TT_CHECK_EQ(store_flash.len[5], (int32_t)STORE_BANK_BYTES);
    TT_CHECK_EQ(inst_i.imp.dirty, 0u);
}

/* A refused file shows its first reason and logs it once: the frames after it are refused quietly */
TT_TEST(inst_data_refusal_shows_its_reason_once)
{
    uint8_t fr[16];
    inst_setup_read();
    fr[0] = 'B'; syx_put32(fr + 1, 67); syx_put32(fr + 5, 0);   /* no slot given */
    TT_CHECK_EQ(inst_data(&inst_i, fr, 9), SYX_E_SLOT);
    TT_CHECK(strcmp(ui_banner(&inst_i.u), syx_refusal(SYX_E_SLOT)) == 0);
    TT_CHECK_EQ(rec_count(REC_LOG), 1u);
    TT_CHECK_EQ(rec_nth(REC_LOG, 0)->a, (uint32_t)SYX_E_SLOT);
    fr[0] = 'D'; syx_put32(fr + 1, 0);
    TT_CHECK_EQ(inst_data(&inst_i, fr, 9), SYX_E_ORDER);
    TT_CHECK(strcmp(ui_banner(&inst_i.u), syx_refusal(SYX_E_SLOT)) == 0);
    TT_CHECK_EQ(rec_count(REC_LOG), 1u);
}

/* A file taken waits for silence; the next pass writes it and says so */
TT_TEST(inst_pass_writes_a_waiting_import_when_silent)
{
    uint32_t n;
    inst_setup_read();
    n = syx_tones(syx_file, 0, 3);
    TT_CHECK_EQ(inst_send(syx_file, n, 11, 256), SYX_OK);
    TT_CHECK_EQ(store_flash.saves, 0u);
    rec_reset();
    inst_pass(&inst_i, 0);
    TT_CHECK_EQ(store_flash.saves, 1u);
    TT_CHECK_EQ(rec_count(REC_LOG), 1u);
    TT_CHECK_EQ(rec_nth(REC_LOG, 0)->a, 3u);                 /* tones */
}

static void run_instrument_tests(void)
{
    TT_RUN(inst_key_sends_its_note_on_and_off_on_g12s_channel);
    TT_RUN(inst_key_off_goes_on_the_note_ons_channel);
    TT_RUN(inst_key_past_the_keys_is_dropped);
    TT_RUN(inst_key_taken_by_the_keypad_makes_no_sound);
    TT_RUN(inst_panel_knob_turn_sends_its_cc);
    TT_RUN(inst_leds_go_out_only_when_they_change);
    TT_RUN(inst_oct_up_moves_the_keys_and_lights_both_leds);
    TT_RUN(inst_oct_is_ignored_on_the_boot_screen);
    TT_RUN(seq_tap_a_step_then_play_writes_it);
    TT_RUN(seq_armed_step_lets_go_without_a_note);
    TT_RUN(inst_midi_cc_on_another_channel_is_dropped_before_key_transpose);
    TT_RUN(inst_midi_all_notes_off_lets_go_key_transposes_notes);
    TT_RUN(inst_midi_note_taken_by_key_transpose_does_not_sound);
    TT_RUN(inst_midi_cc_on_the_map_sets_its_param);
    TT_RUN(inst_midi_clock_byte_in_sends_clock_out_at_once);
    TT_RUN(save_of_a_patch_follows_a_program_change_while_open);
    TT_RUN(inst_first_pass_loads_settings_once);
    TT_RUN(inst_pass_sends_the_velocity_curve_once_per_change);
    TT_RUN(inst_full_pass_sends_every_led_then_paints);
    TT_RUN(settings_glo_change_saves_and_loads_back);
    TT_RUN(seq_roll_redraws_whole_when_the_next_pattern_takes_over);
    TT_RUN(inst_boot_reads_a_bank_only_while_the_paint_is_idle);
    TT_RUN(inst_boot_paints_a_full_request_before_a_bank);
    TT_RUN(inst_boot_ends_once_the_banks_are_read);
    TT_RUN(inst_release_sends_one_stop);
    TT_RUN(syx_flush_writes_bank_b_too);
    TT_RUN(inst_data_refusal_shows_its_reason_once);
    TT_RUN(inst_pass_writes_a_waiting_import_when_silent);
}
