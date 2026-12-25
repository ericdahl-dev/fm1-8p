/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p SAVE (interaction.md, SAVE): naming the patch and writing it to a user slot. Plain C; ui.c
 * hands it the events while SAVE is open. */
#ifndef UI_SAVE_H
#define UI_SAVE_H
#include "ui.h"

/* A SAVE tap in PLAY or EDIT: opens SAVE for the patch; in SEQ view, for the pattern. */
void ui_save_open(ui *u, uint32_t ms);
/* From ui_take: a write that waits for silence happens on the first silent moment; until then every
 * screen says SAVING 23 WHEN SILENT, and every other 1.5 s HOLD SAVE: NOW. */
void ui_save_tick(ui *u, uint32_t ms);
/* HOME tap while a write waits: the first asks (HOME AGAIN TO CANCEL SAVE), a second within 1.5 s
 * cancels it (SAVE CANCELED). */
void ui_save_home(ui *u, uint32_t ms);
/* An event while SAVE is open. */
void ui_save_event(ui *u, uint32_t ev, int32_t arg, uint32_t ms);

/* ---- What SAVE shows, a band at a time, top to bottom. Each answer is that band's text and its choices,
 * decided here and tested on the desktop; the screen (firmware/fm1_8p/draw.c) paints it and decides none
 * of it. The screen keeps the pixels, the colors, the fonts and where a text goes. A `const char *` is
 * constant text, or ui's own (the question: read it before the next event); a `char []` is filled in the
 * caller's struct, so it lasts as long as the struct does. Main loop only. ---- */

/* The header. chip: SAVE. what: what it saves, PATCH (from PLAY or EDIT) or PATTERN (from SEQ view). */
typedef struct {
    const char *chip, *what;
} ui_save_header;
void ui_save_view_header(const ui *u, ui_save_header *h);

/* The destination row. label: TO. to: the slot it writes, as SAVE names it (a patch's A23 or B12, a
 * pattern's 23; room for any number ui could hold). edits: "+ EDITS" when what it saves is edited (a rename
 * saves the edits too), else "". there: what the slot holds now, by name ("" for one with no name), or
 * EMPTY. */
typedef struct {
    const char *label, *edits;
    char to[UI_VALUE_LEN], there[STORE_NAME_LEN + 1u];
} ui_save_dest;
void ui_save_view_dest(const ui *u, ui_save_dest *d);

/* The name being given, as its STORE_NAME_LEN cells. cell: a character each, a space for a place still
 * empty (the screen marks it, so all the places show). cursor: the cell KNOB1 changes, 0 the first. */
typedef struct {
    char cell[STORE_NAME_LEN + 1u];
    uint8_t cursor;
} ui_save_name;
void ui_save_view_name(const ui *u, ui_save_name *n);

/* The last band, four lines. asking 0: the controls, as help (all dim). asking 1: SAVE asks before it
 * replaces another patch, or deletes one (#303): line[0] is the question ("REPLACE A12 OTHER?"), line[1]
 * what does it (SAVE AGAIN TO REPLACE, SEL AGAIN TO DELETE; the screen lights it), line[2] and line[3]
 * the ways out. */
typedef struct {
    const char *line[4];
    uint8_t asking;
} ui_save_lines;
void ui_save_view_lines(const ui *u, ui_save_lines *l);

#endif
