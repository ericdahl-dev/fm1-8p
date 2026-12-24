#!/bin/sh
# test_patch_codec.sh - the patch record codec stands on its own (#494): firmware/patch_codec.c, its header
# and its tag table build and run with engine/ and nothing else of firmware/, so another program that has the
# engine can read and write saved patches. It keeps no state: no writable data in its object.
#
# Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
#
# Environment: CC (default cc), NM (default nm).
set -eu
cd "$(dirname "$0")/.."
CC=${CC:-cc}
NM=${NM:-nm}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail() { echo "FAIL $*" >&2; exit 1; }

mkdir "$T/engine" "$T/firmware"
cp engine/*.c engine/*.h "$T/engine/"
for f in patch_codec.c patch_codec.h patch_store_tags.h; do
    [ -f "firmware/$f" ] || fail "no firmware/$f"
    cp "firmware/$f" "$T/firmware/"
done
cat >"$T/main.c" <<'C'
#include "firmware/patch_codec.h"
#include <stdio.h>
#include <string.h>
int main(void)
{
    static store_patch in, out;
    static uint8_t rec[PATCH_REC_BYTES];
    uint32_t id, n;
    memcpy(in.name, "ALONE", 6);
    for (id = 0; id < FM_PARAM_COUNT; id++) in.v[id] = fm_param_info_get((uint16_t)id)->max;
    n = store_encode(&in, rec);
    if (n > sizeof rec || store_decode(rec, n, &out) != 0 || strcmp(out.name, in.name) != 0) return 1;
    for (id = 0; id < FM_PARAM_COUNT; id++)
        if (out.v[id] != in.v[id]) return 1;
    printf("round trip: %u bytes\n", (unsigned)n);
    return 0;
}
C
(cd "$T" && $CC -std=c99 -Wall -Wextra -Werror -pedantic -c firmware/patch_codec.c -o patch_codec.o) ||
    fail "the codec needs more than engine/"
(cd "$T" && $CC -std=c99 -Wall -Wextra -Werror main.c patch_codec.o engine/*.c -lm -o alone) ||
    fail "a program with the codec and engine/ doesn't link"
"$T/alone" || fail "the codec alone doesn't round-trip a patch"
echo "ok   the codec builds and runs with engine/ alone"

$NM "$T/patch_codec.o" >"$T/nm" || fail "nm"
grep -q ' T _*store_decode$' "$T/nm" || fail "nm lists no store_decode"
# (not S or s: Mach-O's nm gives them to read-only tables too. A Mac may miss a global nm calls S; Linux has it as B.)
if grep ' [BbCDdGg] ' "$T/nm"; then fail "the codec keeps writable data"; fi
echo "ok   the codec keeps no writable data"
