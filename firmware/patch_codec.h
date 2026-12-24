/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fm1-8p patch records: a patch as the bytes a saved one is kept in (docs/patches.md, Saved patches). It
 * needs engine/ and nothing else of firmware/, and keeps no state, so another program that runs the engine
 * can read and write them too (#494). The slots and their flash: patch_store.h. */
#ifndef PATCH_CODEC_H
#define PATCH_CODEC_H
#include <stdint.h>
#include "../engine/fm1_8p.h"

#define STORE_NAME_LEN 12u              /* a patch name: A-Z, 0-9, space and '-' (interaction.md SAVE) */
#define PATCH_REC_BYTES 248u            /* the most a record takes */

typedef struct {
    char name[STORE_NAME_LEN + 1u];     /* ends in '\0' */
    int32_t v[FM_PARAM_COUNT];          /* every engine param's value */
} store_patch;

/* Writes p as a record into rec (PATCH_REC_BYTES); returns the bytes used. */
uint32_t store_encode(const store_patch *p, uint8_t *rec);
/* Reads a record of up to n bytes into p: 0, or -1 (p as it was) when the slot is empty or not a record.
 * It reads none past n. The values come clamped into their ranges, the name's bytes as saved, up to the
 * first 0, whatever they are: SAVE writes only STORE_NAME_LEN's set, an import any the display font has. */
int store_decode(const uint8_t *rec, uint32_t n, store_patch *p);
/* 1 when rec (n bytes) is a record this firmware reads; 0, 0xFF and damaged ones are not */
int store_is_record(const uint8_t *rec, uint32_t n);
/* The param a tag names, or FM_PARAM_COUNT for a tag this firmware doesn't know. */
uint16_t store_tag_param(uint32_t tag);

#endif
