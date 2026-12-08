/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's instrument (instrument.h): the order fm1-dock's hooks drive ui, play, seq, the settings and
 * the importer in, one function per hook; the host's outputs are its inst_host_* functions. */
#include "instrument.h"

/* the keys' LEDs, as ui_key_led says (SEQ view's steps, the playhead, the keypad, held keys): sent when
 * one changes, and all on a full pass */
void inst_key_leds(inst *I, uint32_t all)
{
    uint32_t k;
    for (k = 0; k < PLAY_KEYS; k++) {
        uint32_t v = ui_key_led(&I->u, k, (int)(I->keys_down >> k & 1u));
        if (all || I->key_sent[k] != v) {
            I->key_sent[k] = (uint8_t)v;
            inst_host_key_led(k, v);
        }
    }
}

int inst_init(inst *I, const store_io *flash, const settings_io *set)
{
    I->keys_down = 0;
    I->set = set;
    syx_init(&I->imp);
    if (play_init(&I->p) != 0)
        return 1;
    if (flash) {                                /* (a host before the banks: no user or pattern slots) */
        play_attach_store(&I->p, &I->lib, flash);   /* read on the first passes: init stays fixed work */
        play_attach_patterns(&I->p, &I->plib);
    }
    ui_init(&I->u, &I->p);
    ui_boot_begin(&I->u);                       /* the boot screen first (#50) */
    return 0;
}

void inst_key(inst *I, uint32_t k, int down, int32_t vel)
{
    if (k >= PLAY_KEYS)
        return;                                 /* (an SMK-37's keys past the FM-1's 27) */
    if (ui_key(&I->u, k, down, inst_host_ms())) {
        inst_key_leds(I, 0);                    /* the keypad (SEL held), or a step key (SEQ view): no sound */
        return;
    }
    if (down) {                                 /* vel: 0 an unsensed key (G32's, then) */
        play_key_down(&I->p, k, ui_key_velocity(&I->u, vel));
        I->keys_down |= 1u << k;
        ui_chord_note(&I->u, I->p.held[k], ui_key_velocity(&I->u, vel), 1);   /* (a chord for SEQ view) */
        inst_key_leds(I, 0);
        I->out_st[k] = (uint8_t)ui_midi_out(&I->u, 0x80u);   /* (its note-off on the same channel, G12 changed or not) */
        inst_host_midi(ui_midi_out(&I->u, 0x90u), I->p.held[k], ui_key_velocity(&I->u, vel));
        return;
    }
    play_key_up(&I->p, k);
    I->keys_down &= ~(1u << k);
    ui_chord_note(&I->u, I->p.held[k], 0, 0);
    inst_key_leds(I, 0);
    inst_host_midi(I->out_st[k] ? I->out_st[k] : ui_midi_out(&I->u, 0x80u), I->p.held[k], 0);
}

play *inst_play(inst *I)
{
    return &I->p;
}
