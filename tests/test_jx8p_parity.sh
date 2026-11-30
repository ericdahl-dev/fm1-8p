#!/bin/sh
# The device's JX-8P converter (firmware/jx8p.c) gives what tools/jx8p.py gives, field for field, on
# every byte of every parameter, every VCF FREQ x VCF KEY pair and seeded random tones
# (tests/jx8p_parity.py makes them: synthetic, no one's patches). Usage: test_jx8p_parity.sh BUILD_DIR
set -eu
PYTHON=${PYTHON:-python3}
CC=${CC:-cc}
here=$(cd "$(dirname "$0")/.." && pwd)
out=$1
mkdir -p "$out"
$CC -std=c99 -O1 -I"$here/firmware" "$here/tests/jx8p_dump.c" "$here/firmware/jx8p.c" "$here/firmware/dfont.c" \
    -o "$out/jx8p-dump"
$PYTHON "$here/tests/jx8p_parity.py" "$out/jx8p-tones.bin" "$out/jx8p-expected.txt"
"$out/jx8p-dump" < "$out/jx8p-tones.bin" > "$out/jx8p-device.txt"
n=$(wc -l < "$out/jx8p-expected.txt")
if ! cmp -s "$out/jx8p-expected.txt" "$out/jx8p-device.txt"; then
    echo "jx8p parity: the device converter differs from tools/jx8p.py (of $n tones):" >&2
    diff "$out/jx8p-expected.txt" "$out/jx8p-device.txt" | head -10 >&2
    exit 1
fi
echo "jx8p parity: $n tones, every field as tools/jx8p.py gives it"
