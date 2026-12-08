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
void inst_host_paint(uint32_t full) { rec_put(REC_PAINT, full, 0, 0); }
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

/* the instrument under test: static, as the host keeps it (the engine's 8.8 KiB) */
static inst inst_i;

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
}
