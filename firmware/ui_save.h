/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p SAVE (interaction.md, SAVE): naming the patch and writing it to a user slot. Plain C; ui.c
 * hands it the events while SAVE is open. */
#ifndef UI_SAVE_H
#define UI_SAVE_H
#include "ui.h"

/* A SAVE tap in PLAY or EDIT: opens SAVE for the patch; in SEQ view, for the pattern. */
void ui_save_open(ui *u, uint32_t ms);
/* Main loop: whether SAVE's slot s (a user slot, or with u->save_pattern a pattern slot) holds
 * something, and with name (STORE_NAME_LEN + 1 chars, or NULL) its name; "" when empty. */
int ui_save_slot_used(const ui *u, uint32_t s, char *name);
/* SAVE's destination as it is named into s (4 chars at least): a patch's A23 or B12, a pattern's 23 */
void ui_save_dest_name(const ui *u, char *s);
/* What SAVE writes is edited: the patch's edit buffer, or the pattern. */
uint32_t ui_save_edited(const ui *u);
/* From ui_take: a write that waits for silence happens on the first silent moment; until then every
 * screen says SAVING 23 WHEN SILENT, and every other 1.5 s HOLD SAVE: NOW. */
void ui_save_tick(ui *u, uint32_t ms);
/* HOME tap while a write waits: the first asks (HOME AGAIN TO CANCEL SAVE), a second within 1.5 s
 * cancels it (SAVE CANCELED). */
void ui_save_home(ui *u, uint32_t ms);
/* An event while SAVE is open. */
void ui_save_event(ui *u, uint32_t ev, int32_t arg, uint32_t ms);

#endif
