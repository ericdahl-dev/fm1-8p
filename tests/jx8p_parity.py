"""tests/test_jx8p_parity.sh's side of tools/jx8p.py: synthetic tones (no one's patches), written
for the device converter, and the lines jx8p.py's to_engine gives for them.

    jx8p_parity.py TONES EXPECTED

The tones: the factory tone 1 with each parameter byte swept over 0..127 in turn, every VCF FREQ x
VCF KEY pair (the cutoff takes their sum), and seeded random tones."""
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import jx8p  # noqa: E402

NAME = jx8p.NAME_LEN
DATA = 59
CHARS = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -."


def tones():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    with open(os.path.join(root, "data", "jx8p-factory-1-32.syx"), "rb") as f:
        base = jx8p.parse_syx(f.read())[0].params
    for i in range(NAME, DATA):
        for v in range(128):
            t = bytearray(base)
            t[i] = v
            yield bytes(t)
    for freq in range(128):
        for key in range(128):
            t = bytearray(base)
            t[jx8p.VCF_FREQ], t[jx8p.VCF_KEY] = freq, key
            yield bytes(t)
    rng = random.Random(8)
    for _ in range(4000):
        name = bytes(rng.choice(CHARS) for _ in range(NAME))
        yield name + bytes(rng.randrange(128) for _ in range(DATA - NAME))


def line(params):
    e = jx8p.to_engine(jx8p.Tone(params[:NAME].decode("ascii").strip(), params))
    return params[:NAME].decode("ascii").strip() + "|" + "".join(" %d" % e[f.name] for f in jx8p.FIELDS)


def main(tones_path, expected_path):
    with open(tones_path, "wb") as t, open(expected_path, "w") as x:
        for params in tones():
            t.write(params)
            x.write(line(params) + "\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
