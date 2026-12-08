/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p's instrument: ui, play, seq, GLO's settings and the SysEx importer, called in the order
 * fm1-dock's hooks drive them (key, panel, MIDI in, data, the main loop's pass, release). Its host
 * defines the inst_host_* outputs below once per binary: fm1_8p.c over fm1-dock's host on the device,
 * a recorder in tests/test_instrument.c on the desktop. Plain C99, no host code: the audio interrupt
 * stays the host's (render() calls play_render on inst_play). Main loop only. */
#ifndef INSTRUMENT_H
#define INSTRUMENT_H
#include <stdint.h>
#include "play.h"
#include "ui.h"
#include "syx_import.h"
#include "settings_store.h"

/* fm1-dock's OCT- and OCT+ button ids (hb_module.h's HB_BTN_OCT_*; fm1_8p.c checks they are equal) */
#define INST_BTN_OCT_DOWN 0u
#define INST_BTN_OCT_UP   1u
/* a SysEx file's last frame (hb_module.h's HB_FILE_END; fm1_8p.c checks it) */
#define INST_FILE_END 'E'

typedef struct {
    play p;                             /* the engine and what plays (render: inst_play) */
    ui u;                               /* the pages */
    syx_import imp;                     /* a SysEx file coming in */
    store_lib lib;                      /* the user slots, on the host's flash */
    pat_lib plib;                       /* the pattern slots */
    const settings_io *set;             /* GLO's settings record (0: none) */
    uint32_t keys_down;                 /* bit k: key k is down (and playing) */
    uint8_t out_st[PLAY_KEYS];          /* each held key's note-off status: its note-on's channel */
    uint8_t key_sent[PLAY_KEYS];        /* the key LEDs as last sent */
    uint8_t led_sent[16];               /* the section LEDs as last sent, by button id */
    uint32_t set_loaded;                /* 1 once the first pass loaded GLO's settings */
    uint32_t curve_sent;                /* G31: the velocity curve the host has */
    uint32_t full_held;                 /* the boot: a full paint asked for, not painted yet */
} inst;

/* At the host's init: the engine and the pages, the boot screen begun. flash: the host's banks (0: a
 * host without them, no user or pattern slots), read by the first passes; set: GLO's record (0: none).
 * Nonzero if the engine did not start (the host falls back). */
int inst_init(inst *I, const store_io *flash, const settings_io *set);
/* a note key k (0 = F3 .. 26) down (vel: the host's velocity, 0 an unsensed key) or up */
void inst_key(inst *I, uint32_t k, int down, int32_t vel);
/* a panel event: UI_EV_BTN_DOWN, UI_EV_BTN_UP or UI_EV_ENC | its id (fm1-dock's), arg the encoder's clicks */
void inst_panel(inst *I, uint32_t ev, int32_t arg);
/* a MIDI message in (USB, Bluetooth or the jack, all alike): on G11's channel, notes, CCs on the map,
 * program change, and the real-time bytes (seq's MIDI clock) */
void inst_midi(inst *I, uint32_t st, uint32_t d1, uint32_t d2);
/* a frame of a SysEx file from the computer (fm1-dock's MODULE frames, hb_module.h's HB_FILE_*): 0
 * taken, else why not (syx_import.h's SYX_E_*: the code the host sends back) */
int inst_data(inst *I, const uint8_t *p, uint32_t n);
/* the host switches to another module: the sequencer and the clock out stop, an import that waits is
 * written now */
void inst_release(inst *I);
/* The main loop's pass (the host's draw): the clock out due, GLO's settings on the first, then the
 * pattern takeover, the clock's time out, the settings' save, an import waiting, the velocity curve, the
 * paint and the LEDs (full: every LED and the whole screen). While the banks are still to read: the boot
 * screen, and between its parts (the paint idle) a flash bank each (#50). */
void inst_pass(inst *I, uint32_t full);
/* the engine, for the host's render() (play_render) and draw.c */
play *inst_play(inst *I);

/* The host's outputs, defined once per binary. Main loop only. */
uint32_t inst_host_ms(void);                            /* the host's ms clock */
uint32_t inst_host_ticks(void);                         /* its 24 MHz counter (seq's MIDI clock) */
void inst_host_midi(uint32_t st, uint32_t d1, uint32_t d2);   /* one MIDI message out */
void inst_host_led(uint32_t button, uint32_t v);        /* a button's LED (fm1-dock's ids) */
void inst_host_key_led(uint32_t k, uint32_t v);         /* note key k's LED */
void inst_host_key_base(int32_t note);                  /* key 0's note (an SMK-37's outer keys) */
void inst_host_sense(uint32_t curve);                   /* G31: the host's velocity curve */
void inst_host_paint(uint32_t full);                    /* draw.c's ui_draw_frame */
uint32_t inst_host_paint_idle(void);                    /* draw.c's ui_draw_idle */
void inst_host_log(const char *s, uint32_t v);          /* a line in the host's log */
#endif
