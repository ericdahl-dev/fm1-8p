#!/usr/bin/env python3
"""Saved patches as files (#494, docs/patch-file.md): the user slots of a fm1-dock .hbk into a patch file
(.fm18p), and a patch file into chosen slots of a .hbk.

usage:
  tools/patchfile.py show FILE.fm18p [--hex]
      what is in a patch file; --hex: each record's text form too
  tools/patchfile.py get FILE.hbk -o OUT.fm18p [--slots A11-A18,B11]
      the user patches of a .hbk (fm1-dock: tools/dock.py bank-get) into a patch file: all, or those slots'
  tools/patchfile.py put IN.fm18p FILE.hbk -o NEW.hbk [--to A21-A28] [--replace] [--add-missing-bank]
      a patch file's patches into a copy of FILE.hbk (for bank-put): each into its own slot, or into the
      --to slots in order. Every other slot and every other bank keep their bytes.

Nothing is written over: OUT and NEW must not exist yet. A used slot is refused without --replace.
"""
import argparse
import os
import re
import struct
import sys
import zlib
from collections import namedtuple

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# the patch file (format 1 never changes: docs/patch-file.md)
MAGIC, FORMAT = b"F18P", 1
HEAD, ENTRY, CRC = struct.Struct("<4sHH"), struct.Struct("<BBHHH"), struct.Struct("<I")
COUNT_MAX = LENGTH_MAX = 4096
SLOTS, NO_SLOT = 96, 255

# a record (firmware/patch_codec.c, version 1)
REC_VERSION, REC_HEADER, REC_ENTRY, SLOT_BYTES = 1, 15, 3, 248

# our banks in a .hbk (firmware/patch_store.c, slot_bank.h): the user slots, 32 to a bank
MODULE, BANK_IDX, BANK_SLOTS = "FM1-8P", (1, 2, 5), 32
BANK_BYTES = BANK_SLOTS * SLOT_BYTES
HBK_HEAD, HBK_BANK, HBK_BANK_MAX = struct.Struct("<4sHH8x"), struct.Struct("<24sHHIII"), 8176

Patch = namedtuple("Patch", "slot revision record")         # slot: 0..95, or NO_SLOT
Skipped = namedtuple("Skipped", "number slot version")      # a patch of a record version not known here


class Refused(Exception):
    """A file or a request the tool won't take; its text says why."""


def slot_name(s):
    """0..95 as the panel shows it: A11..A88, B11..B48"""
    return "no slot" if s == NO_SLOT else "%s%d%d" % ("AB"[s // 64], s % 64 // 8 + 1, s % 8 + 1)


def parse_slots(text):
    """'A11-A18,B11' as slots, in the order given; none twice"""
    out = []
    for part in text.split(","):
        ends = []
        for name in part.strip().split("-"):
            m = re.fullmatch(r"([AB])([1-8])([1-8])", name.strip().upper())
            s = 64 * "AB".index(m[1]) + 8 * (int(m[2]) - 1) + int(m[3]) - 1 if m else SLOTS
            if s >= SLOTS:
                raise Refused("%r is not a user slot (A11..A88, B11..B48)" % name)
            ends.append(s)
        if len(ends) > 2 or ends[0] > ends[-1]:
            raise Refused("%r is not a range of slots" % part.strip())
        out += range(ends[0], ends[-1] + 1)
    for s in out:
        if out.count(s) > 1:
            raise Refused("slot %s is named twice" % slot_name(s))
    return out


def record_fault(rec):
    """why a version 1 record's lengths are inconsistent, or None"""
    if len(rec) > SLOT_BYTES:
        return "a version 1 record of %d bytes (at most %d)" % (len(rec), SLOT_BYTES)
    if rec[0] != len(rec):
        return "a version 1 record of %d bytes that says %d" % (len(rec), rec[0])
    if len(rec) < REC_HEADER or len(rec) != REC_HEADER + REC_ENTRY * rec[14]:
        return "a version 1 record of %d bytes whose entry count disagrees" % len(rec)
    return None


def record_name(rec):
    """a version 1 record's name, fit to print"""
    text = rec[2:14].split(b"\0")[0].decode("latin-1")
    return "".join(c if " " <= c <= "~" else "?" for c in text)


def pack(patches):
    """a patch file's bytes, from Patches"""
    if not 1 <= len(patches) <= COUNT_MAX:
        raise Refused("%d patches: a patch file has 1 to %d" % (len(patches), COUNT_MAX))
    out = HEAD.pack(MAGIC, FORMAT, len(patches))
    for p in patches:
        out += ENTRY.pack(p.slot, 0, len(p.record), p.revision, 0) + p.record
    return out + CRC.pack(zlib.crc32(out))


def unpack(blob):
    """a patch file: ([Patch], [Skipped]); Refused when any of it is not as docs/patch-file.md has it"""
    if blob[:4] != MAGIC:
        raise Refused("not a patch file (no F18P at its start)")
    if len(blob) < HEAD.size + CRC.size:
        raise Refused("the file is cut short")
    _, fmt, count = HEAD.unpack_from(blob)
    if fmt != FORMAT:
        raise Refused("a patch file of format %d: this tool reads format %d" % (fmt, FORMAT))
    if not 1 <= count <= COUNT_MAX:
        raise Refused("a count of %d patches: a patch file has 1 to %d" % (count, COUNT_MAX))
    patches, skipped, seen, at, end = [], [], set(), HEAD.size, len(blob) - CRC.size
    for n in range(1, count + 1):
        if at + ENTRY.size > end:
            raise Refused("the file is cut short, at patch %d" % n)
        slot, zero, length, revision, zero2 = ENTRY.unpack_from(blob, at)
        at += ENTRY.size
        if zero or zero2:
            raise Refused("patch %d: a reserved byte is not 0" % n)
        if slot >= SLOTS and slot != NO_SLOT:
            raise Refused("patch %d: there is no slot %d" % (n, slot))
        if slot in seen:
            raise Refused("patch %d: slot %s is there twice" % (n, slot_name(slot)))
        if slot != NO_SLOT:
            seen.add(slot)
        if not 1 <= length <= LENGTH_MAX:
            raise Refused("patch %d: a record length of %d (1 to %d)" % (n, length, LENGTH_MAX))
        if at + length > end:
            raise Refused("the file is cut short, in patch %d" % n)
        rec = blob[at:at + length]
        at += length
        version = rec[1] if length > 1 else None    # (a record of 1 byte has none)
        if version != REC_VERSION:
            skipped.append(Skipped(n, slot, version))
            continue
        fault = record_fault(rec)
        if fault:
            raise Refused("patch %d: %s" % (n, fault))
        patches.append(Patch(slot, revision, rec))
    if at != end:
        raise Refused("%d bytes too many after the last patch" % (end - at))
    if CRC.unpack_from(blob, end)[0] != zlib.crc32(blob[:end]):
        raise Refused("the file is damaged (its CRC-32 disagrees)")
    return patches, skipped


def record_hex(rec):
    """a record's text form"""
    return rec.hex()


def sound_revision(root=ROOT):
    """this tree's FM_SOUND_REVISION"""
    with open(os.path.join(root, "engine", "fm1_8p.h"), encoding="utf-8") as f:
        return int(re.search(r"^#define FM_SOUND_REVISION (\d+)", f.read(), re.M).group(1))


def notes(patches, skipped, own):
    """what to tell the user about a file that loads: a line each"""
    out = ["patch %d (%s) left out: its record is of version %s, which this tool doesn't know"
           % (s.number, slot_name(s.slot), "none" if s.version is None else s.version) for s in skipped]
    return out + ["%s %s: made on a newer fm1-8p, may sound different" % (slot_name(p.slot), record_name(p.record))
                  for p in patches if p.revision > own]


class Hbk:
    """A .hbk held as its bytes: only the slots set change (and their bank's CRC), all else stays."""

    def __init__(self, blob):
        if len(blob) < HBK_HEAD.size or blob[:4] != b"HBKF":
            raise Refused("not a preset file of fm1-dock (.hbk)")
        _, fmt, self.count = HBK_HEAD.unpack_from(blob)
        if fmt != 1:
            raise Refused("a .hbk of format %d: this tool reads format 1" % fmt)
        self.blob, self.at, self.version, at = bytearray(blob), {}, 0, HBK_HEAD.size    # at: a user bank's place
        for _ in range(self.count):
            if at + HBK_BANK.size > len(blob):
                raise Refused("the .hbk is cut short")
            name, idx, _, version, size, crc = HBK_BANK.unpack_from(blob, at)
            data = blob[at + HBK_BANK.size:at + HBK_BANK.size + size]
            if not 0 < size <= HBK_BANK_MAX or len(data) != size or zlib.crc32(data) != crc:
                raise Refused("the .hbk is damaged (a bank's length or CRC)")
            if name.split(b"\0")[0] == MODULE.encode():
                self.version = version
                if idx in BANK_IDX:
                    if idx in self.at:
                        raise Refused("the .hbk has %s's bank %d twice" % (MODULE, idx))
                    if size != BANK_BYTES:
                        raise Refused("%s's bank %d is %d bytes, not %d" % (MODULE, idx, size, BANK_BYTES))
                    self.at[idx] = at
            at += HBK_BANK.size + size
        self.end = at

    def _place(self, s):
        """slot s's first byte, or None when the .hbk lacks its bank"""
        at = self.at.get(BANK_IDX[s // BANK_SLOTS])
        return None if at is None else at + HBK_BANK.size + SLOT_BYTES * (s % BANK_SLOTS)

    def slot(self, s):
        """slot s's bytes; None when it is empty"""
        at = self._place(s)
        if at is None or self.blob[at] in (0, 0xFF):
            return None
        return bytes(self.blob[at:at + SLOT_BYTES])

    def has_bank(self, s):
        return self._place(s) is not None

    def add_bank(self, s):
        """slot s's bank, every slot empty, after the others"""
        idx, data = BANK_IDX[s // BANK_SLOTS], bytes(BANK_BYTES)
        self.at[idx] = self.end
        new = HBK_BANK.pack(MODULE.encode(), idx, 0, self.version, BANK_BYTES, zlib.crc32(data)) + data
        self.blob[self.end:self.end] = new
        self.end += len(new)
        self.count += 1
        struct.pack_into("<H", self.blob, 6, self.count)

    def set_slot(self, s, rec):
        at, bank = self._place(s), self.at[BANK_IDX[s // BANK_SLOTS]]
        self.blob[at:at + SLOT_BYTES] = rec.ljust(SLOT_BYTES, b"\0")
        data = bank + HBK_BANK.size
        struct.pack_into("<I", self.blob, data - 4, zlib.crc32(self.blob[data:data + BANK_BYTES]))


def get(hbk_blob, slots=None):
    """a .hbk's user patches: ([Patch], [a line for each slot that can't be read])"""
    hbk, out, unread = Hbk(hbk_blob), [], []
    for s in range(SLOTS) if slots is None else slots:
        data = hbk.slot(s)
        if data is None:
            if slots is not None:
                raise Refused("slot %s is empty" % slot_name(s))
            continue
        rec = data[:data[0]]
        if data[1] != REC_VERSION or record_fault(rec):
            unread.append("slot %s left out: not a record this tool reads" % slot_name(s))
            continue
        out.append(Patch(s, 0, rec))    # (which engine it was made on, a .hbk doesn't say)
    return out, unread


def put(patches, hbk_blob, to=None, replace=False, add_missing_bank=False):
    """hbk_blob with the patches in their slots, or in to's in order: (the new .hbk, the slots)"""
    if not patches:
        raise Refused("no patch to put")
    if to is None:
        if any(p.slot == NO_SLOT for p in patches):
            raise Refused("a patch in the file has no slot: choose slots with --to")
        to = [p.slot for p in patches]
    if len(patches) > len(to):
        raise Refused("%d patches don't fit the %d slots chosen" % (len(patches), len(to)))
    hbk, to = Hbk(hbk_blob), to[:len(patches)]
    lacking = sorted({s // BANK_SLOTS for s in to if not hbk.has_bank(s)})
    if lacking and not add_missing_bank:
        b = lacking[0]
        raise Refused("the .hbk lacks the bank of %s..%s. If the FM-1 has patches there, bank-put of an added "
                      "bank erases them: run bank-get straight before. If a fresh bank-get lacks it too, the "
                      "FM-1 has none there: pass --add-missing-bank"
                      % (slot_name(b * BANK_SLOTS), slot_name(b * BANK_SLOTS + BANK_SLOTS - 1)))
    used = [slot_name(s) for s in to if hbk.slot(s) is not None]
    if used and not replace:
        raise Refused("used already: %s. Pass --replace to put patches over them" % ", ".join(used))
    for b in lacking:
        hbk.add_bank(b * BANK_SLOTS)
    for p, s in zip(patches, to):
        hbk.set_slot(s, p.record)
    return bytes(hbk.blob), to


def read(path):
    with open(path, "rb") as f:
        return f.read()


def write_new(path, blob):
    try:
        with open(path, "xb") as f:
            f.write(blob)
    except FileExistsError:
        raise Refused("%s exists already: nothing is written over" % path) from None


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("show")
    p.add_argument("file")
    p.add_argument("--hex", action="store_true")
    p = sub.add_parser("get")
    p.add_argument("hbk")
    p.add_argument("-o", required=True)
    p.add_argument("--slots")
    p = sub.add_parser("put")
    p.add_argument("file")
    p.add_argument("hbk")
    p.add_argument("-o", required=True)
    p.add_argument("--to")
    p.add_argument("--replace", action="store_true")
    p.add_argument("--add-missing-bank", action="store_true")
    a = ap.parse_args(argv)
    try:
        if a.cmd == "get":
            patches, warn = get(read(a.hbk), parse_slots(a.slots) if a.slots is not None else None)
            for line in warn:
                print(line, file=sys.stderr)
            if not patches:
                raise Refused("%s has no user patch of %s" % (a.hbk, MODULE))
            write_new(a.o, pack(patches))
            print("%s: %d patches" % (a.o, len(patches)))
            return 0
        patches, skipped = unpack(read(a.file))
        for line in notes(patches, skipped, sound_revision()):
            print(line, file=sys.stderr)
        if a.cmd == "show":
            for q in patches:
                print("%-7s  %-12s  sound revision %s" % (slot_name(q.slot), record_name(q.record), q.revision or "unknown"))
                if a.hex:
                    print(record_hex(q.record))
            return 0
        blob, to = put(patches, read(a.hbk), parse_slots(a.to) if a.to is not None else None, a.replace,
                       a.add_missing_bank)
        write_new(a.o, blob)
        for q, s in zip(patches, to):
            print("%s  %s" % (slot_name(s), record_name(q.record)))
        print("%s: %d patches put" % (a.o, len(patches)))
        return 0
    except (Refused, OSError) as e:
        print("patchfile: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
