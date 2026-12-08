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

static void run_instrument_tests(void)
{
    TT_RUN(inst_key_sends_its_note_on_and_off_on_g12s_channel);
    TT_RUN(inst_key_off_goes_on_the_note_ons_channel);
    TT_RUN(inst_key_past_the_keys_is_dropped);
}
