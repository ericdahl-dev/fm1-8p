/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A host that does nothing, for make check-float-free: tools/check-engine.sh links the sources it is
 * given and refuses any symbol from outside them, and firmware/instrument.c calls its host's outputs
 * (instrument.h's inst_host_*), which fm1_8p.c defines on the device and tests/test_instrument.c's
 * recorder on the desktop. Not linked into anything. */
#include "../../firmware/instrument.h"

uint32_t inst_host_ms(void) { return 0; }
uint32_t inst_host_ticks(void) { return 0; }
void inst_host_midi(uint32_t st, uint32_t d1, uint32_t d2) { (void)st, (void)d1, (void)d2; }
void inst_host_led(uint32_t button, uint32_t v) { (void)button, (void)v; }
void inst_host_key_led(uint32_t k, uint32_t v) { (void)k, (void)v; }
void inst_host_key_base(int32_t note) { (void)note; }
void inst_host_sense(uint32_t curve) { (void)curve; }
void inst_host_paint(uint32_t full) { (void)full; }
uint32_t inst_host_paint_idle(void) { return 1; }
void inst_host_log(const char *s, uint32_t v) { (void)s, (void)v; }
