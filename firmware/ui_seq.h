/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p SEQ view (interaction.md 5, #39): the sequencer on the panel. Plain C; ui.c hands it the
 * events while SEQ view is open, and the transport (PLAY) from every state. */
#ifndef UI_SEQ_H
#define UI_SEQ_H
#include "ui.h"

/* A SEQ tap in PLAY or EDIT: opens SEQ view (a SEQ tap in it goes back). */
void ui_seq_open(ui *u);
/* PLAY, in any state: starts or stops the sequencer, on what was last asked (not on whether the
 * interrupt has let a stop's notes go yet, so taps alternate). */
void ui_seq_transport(ui *u);
/* SEQ view's pages (interaction.md 5): each knob's label, its full name, and 1 when it's live (0: it
 * waits on its slice and shows --; a NULL label: nothing on that knob) */
#define UI_SEQ_PAGES 3u
#define UI_SEQ_CLEAR_MS 1500u           /* SEL held this long in SEQ view clears the pattern */
#define UI_SEQ_ARM_MS 3000u             /* a tapped step with no note played this long: steps again */
/* SEQ view's step of key k (0..26 from F3): the white keys F3..G5 are steps 0..15, a black key -1 */
int32_t ui_seq_step_of_key(uint32_t k);
typedef struct {
    const char *label, *full;
    uint8_t live;
} ui_seq_slot;
extern const char *const UI_SEQ_PAGE_NAME[UI_SEQ_PAGES];
extern const ui_seq_slot UI_SEQ_SLOTS[UI_SEQ_PAGES][4];
/* knob k's value on the SEQ page shown: TEMPO in tenths of a BPM, LENGTH, SWING %, GATE %, VEL (the
 * cursor step's, 0 for a rest or a tie), TRANSPOSE in semitones */
int32_t ui_seq_value(const ui *u, uint32_t k);
/* knob k's value as its column reads it: the number into num, a short unit into unit (UI_VALUE_LEN
 * each): TEMPO 120 / 123.5 BPM, LENGTH 16, SWING and GATE 50 %, VEL 100, TRANSPOSE +3 st; -- waits */
void ui_seq_column(const ui *u, uint32_t k, char *num, char *unit);
/* knob k's value in full, for the readout's last line while it has the focus: S2's BEND as the percent
 * and the semitones it gives at BEND RANGE now ("+52 % = +1.0 st"); "" for the others. s: UI_SEQ_TEXT_LEN */
void ui_seq_detail(const ui *u, uint32_t k, char *s);
/* 0 when knob k shows a value it can't change now: S2's knobs on a rest or a tie, which keep their bend,
 * mod and move (#42) but have no notes to play them with; the screen dims it */
int ui_seq_active(const ui *u, uint32_t k);
/* step i as notes by name ("C4 E4 G4"), REST or TIE; while a step is armed, the notes played for it so
 * far by name ("" none); s:
 * UI_SEQ_TEXT_LEN */
#define UI_SEQ_TEXT_LEN 40u
void ui_seq_step_text(const ui *u, uint32_t i, char *s);
void ui_seq_chord_text(const ui *u, char *s);
/* SEQ view's footer: left the pattern playing ("PTN 11 NIGHT DRIVE*", `*` edited), right "NEXT 12"
 * while one is queued, else "" (each UI_SEQ_TEXT_LEN) */
void ui_seq_footer_text(const ui *u, char *left, char *right);
/* The piano roll (visual.md, S5a): its pitch range fitted to the pattern's notes (and an armed step's
 * notes so far), at least an octave, UI_ROLL_H px tall: 3 px a semitone up to 24 rows, 2 px up to 36,
 * wider centered on the cursor step. It refits only when a note falls outside; 1 when it did (then
 * every column redraws). And the columns to redraw (bit i: step i), taken. */
#define UI_ROLL_H 72u
int ui_seq_roll_fit(ui *u);
uint32_t ui_seq_roll_take(ui *u);
/* From ui_take, in SEQ view: the playhead's columns, the armed step's blink, the header and key strip */
void ui_seq_tick(ui *u, uint32_t ms);
/* notes' chord name when they're a common triad or seventh (Eric, R3: MAJ, MIN, DIM, AUG, SUS2, SUS4, 7,
 * MAJ7, MIN7), "C MIN7"; else "". s: UI_SEQ_TEXT_LEN */
void ui_seq_chord_name(const uint8_t *note, uint32_t n, char *s);
/* A REC tap in SEQ view (or just opened by one): step record armed, or disarmed when it was */
void ui_seq_rec(ui *u);
/* The transport's clock (interaction.md 7): "INT", "MIDI", or "WAITING FOR CLOCK" while PLAY waits for
 * the clock's start. s: UI_SEQ_TEXT_LEN */
void ui_seq_clock_text(const ui *u, char *s);
/* 1 when G13 is MIDI and no clock is coming in (none yet, or lost): the screen shows MIDI NO CLOCK, and
 * no tempo (--) where the clock's would be */
int ui_seq_no_clock(const ui *u);
/* The tempo SEQ view shows, tenths of a BPM: the clock's in whole BPM when it runs the steps or they're
 * stopped (#38), else the pattern's */
uint32_t ui_seq_tempo_shown(const ui *u);
/* KEY TRANSPOSE (#39, interaction.md 5): on, with the sequencer playing, outside SEQ view, a panel key k
 * makes no sound and sets the transpose to the lowest key so held (its pitch before the octave shift)
 * minus C4, from the next step; its up is taken too, and keeps the transpose. 1 when it took the key.
 * A key's up goes where its down went, whatever has changed since. may: 0 while the keypad has the keys */
int ui_seq_ktr_key(ui *u, uint32_t k, int down, int may);
/* The same for a MIDI note in (on: a note on with a velocity), against MIDI note 60, in any view; in SEQ
 * view not while a step is armed or REC is (then it plays that step). 1 when it took the note (it
 * sounds nowhere, and its note off is taken too). */
int ui_seq_ktr_note(ui *u, uint32_t note, uint32_t vel, int on);
/* All notes off (CC 120 / 123) or G11 changed: no MIDI note is held for the transpose any more (the next
 * sets it anew); offs that still come for them are taken all the same */
void ui_seq_ktr_all_off(ui *u);
/* SEQ view: a step key (0..15) down or up */
void ui_seq_step_key(ui *u, uint32_t k, int down, uint32_t ms);
/* An event while SEQ view is open. */
void ui_seq_event(ui *u, uint32_t ev, int32_t arg, uint32_t ms);

/* ---- What SEQ view shows, a band at a time, top to bottom. Each answer is that band's text and its
 * choices, decided here and tested on the desktop; the screen (firmware/fm1_8p/draw.c) paints it and
 * decides none of it. The screen keeps the pixels, the colors, the fonts and what fits a width (which of
 * two labels, whether a unit joins its number, which text size). A `const char *` is constant text; a
 * `char []` is filled in the caller's struct, so it lasts as long as the struct does. Main loop only.
 * The functions above that these are made of (ui_seq_step_text, ui_seq_column, ui_seq_clock_text ...) stay
 * for their tests; the screen calls only these five, ui_seq_roll_fit / _take and the key LEDs. */

/* The header. chip: SEQ, or REC while step record is armed. page: the SEQ page's name. transport, at the
 * right: "07 112 INT", the step playing (-- when none), the tempo in whole BPM (-- under MIDI with no
 * clock) and the clock (INT, MIDI, or WAIT while PLAY waits for it). playing: 1 while PLAY is on (a play
 * mark), 0 a stop mark. */
typedef struct {
    const char *chip, *page;
    char transport[20];
    uint8_t playing;
} ui_seq_header;
void ui_seq_view_header(const ui *u, ui_seq_header *h);

/* Step column i of the piano roll. lo and pps: the roll's range, its lowest pitch and px a semitone
 * (ui_seq_roll_fit's; 3 px until it has fitted). in: 0 past the pattern's length (then no notes). note,
 * n: the notes it shows (the pattern's own: read them before the next event); held 1 when they are a
 * tie's, held on from the step that played them (drawn fainter), and joined 1 when the next step ties on
 * (they run through the gap between the columns). playing 1 under the playhead. entry, entry_n: on a
 * step taking notes (tapped, or REC's), the notes played for it so far, every one (ui's own: the same
 * rule). A pointer is not to be read past its count: note is NULL on a column that shows none (n 0), and
 * entry is NULL everywhere but on a step taking notes (there it is set before the first note too, with
 * entry_n 0). cursor: the cursor's frame here, in px: 0 none, 1 the cursor, 2 on a step taking notes,
 * which blinks (0 in its dark half). */
typedef struct {
    uint32_t lo, pps;
    const uint8_t *note, *entry;
    uint8_t n, entry_n, in, playing, held, joined, cursor;
} ui_seq_roll_col;
void ui_seq_view_column(const ui *u, uint32_t i, ui_seq_roll_col *c);

/* The readout: the cursor step in words. num: its number for the LED window ("07"). notes: its notes by
 * name, REST or TIE (ui_seq_step_text), and sounds 1 when it is a note step (0: a rest or a tie, dim).
 * name: its chord's name when it has one (ui_seq_chord_name; "" none), which then goes over the notes.
 * tie: on a tie "TIE > 7", the step it holds into; else "". And the last line, one of three (last): */
enum {
    UI_SEQ_LAST_HINT,                   /* text: what to do next, dim (word "") */
    UI_SEQ_LAST_ENTRY,                  /* a tapped step or REC taking notes: word PLAY or REC, in the play
                                         * color; text the notes played so far (live 1), or ITS NOTES (0) */
    UI_SEQ_LAST_DETAIL                  /* the knob last turned in full (ui_seq_detail): word BEND, text
                                         * "+52 % = +1.0 st"; live 0 dims both (ui_seq_active) */
};
typedef struct {
    char num[3], tie[12];
    char name[UI_SEQ_TEXT_LEN], notes[UI_SEQ_TEXT_LEN], text[UI_SEQ_TEXT_LEN];
    const char *word;
    uint8_t sounds, last, live;
} ui_seq_readout;
void ui_seq_view_readout(const ui *u, ui_seq_readout *r);

/* Knob k's cell on the SEQ page shown. label: the knob's name (0: nothing on this knob). num and unit: its
 * value (ui_seq_column; the screen joins them where both fit). focus: 1 on the knob last turned. live: 0
 * for a value that can't change now (dimmed: a knob that waits, or ui_seq_active's 0). clocked: 1 when
 * the MIDI clock has this knob (S1's TEMPO, #38); then label is the clock's, in the play color, and
 * narrow is what to show in its place where label doesn't fit the cell (0 otherwise: label always shows). */
typedef struct {
    const char *label, *narrow;
    char num[UI_VALUE_LEN], unit[UI_VALUE_LEN];
    uint8_t clocked, focus, live;
} ui_seq_cell;
void ui_seq_view_cell(const ui *u, uint32_t k, ui_seq_cell *c);

/* The footer, around the key strip (the keys themselves: ui_key_led). legend, over the strip: what the
 * section buttons mean here. Under it one line. banner: the banner when one is up (ui_banner; "" none):
 * it has the line, and left, right and tempo are "". Else left: the pattern ("PTN 11 NIGHT DRIVE*", its
 * number alone while PLAY waits for the clock), and right, one of: WAITING FOR CLOCK; NEXT 12 while a
 * pattern is queued; or the clock (INT, MIDI, MIDI NO CLOCK) with tempo beside it ("120 BPM", "123.5
 * BPM"; "" with no clock). alert: 1 for the first two, which show in the play color; 0 dim. */
typedef struct {
    const char *legend, *banner;
    char left[UI_SEQ_TEXT_LEN], right[UI_SEQ_TEXT_LEN], tempo[16];
    uint8_t alert;
} ui_seq_footer;
void ui_seq_view_footer(const ui *u, ui_seq_footer *f);

#endif
