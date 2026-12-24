#!/usr/bin/env python3
"""Saved patches as files (#494, docs/patch-file.md): the user slots of a fm1-dock .hbk into a patch file
(.fm18p), and a patch file into chosen slots of a .hbk.

usage:
  tools/patchfile.py show FILE.fm18p [--hex]
      what is in a patch file; --hex: each record's text form too
  tools/patchfile.py get FILE.hbk -o OUT.fm18p [--slots A11-A18,B11]
      the user patches of a .hbk (fm1-dock: tools/dock.py bank-get) into a patch file: all, or those slots'
  tools/patchfile.py put IN.fm18p FILE.hbk -o NEW.hbk [--to A21-A28] [--replace] [--add-missing-bank]
  tools/patchfile.py put IN.fm18p --new-unit -o NEW.hbk [--to A21-A28]
      an update for bank-put: a patch file's patches, each in its own slot or in the --to slots in order,
      among FILE.hbk's own. It holds only the user banks that change, so the patterns and every other bank
      stay as they are on the FM-1. It is not a backup: keep FILE.hbk. --new-unit is for an FM-1 with nothing
      saved, where bank-get says "no presets of FM1-8P on this unit".

A bank that is written is replaced whole: a patch saved in it on the FM-1 since FILE.hbk's bank-get is lost.
bank-put also restarts the synth, so unsaved edits are lost. Run bank-get straight before.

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
    """a patch file: ([Patch], [Skipped]); any fault docs/patch-file.md lists raises Refused"""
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
    """The user banks of a .hbk; update() makes a .hbk of those that changed."""

    def __init__(self, blob):
        if len(blob) < HBK_HEAD.size or blob[:4] != b"HBKF":
            raise Refused("not a preset file of fm1-dock (.hbk)")
        _, fmt, count = HBK_HEAD.unpack_from(blob)
        if fmt != 1:
            raise Refused("a .hbk of format %d: this tool reads format 1" % fmt)
        self.rest, self.version, at = blob[8:HBK_HEAD.size], 0, HBK_HEAD.size
        self.was, self.now = {}, {}     # a bank's bytes by its idx: the file's, and with the patches put
        for _ in range(count):
            if at + HBK_BANK.size > len(blob):
                raise Refused("the .hbk is cut short")
            name, idx, _, version, size, crc = HBK_BANK.unpack_from(blob, at)
            data = blob[at + HBK_BANK.size:at + HBK_BANK.size + size]
            if not 0 < size <= HBK_BANK_MAX or len(data) != size or zlib.crc32(data) != crc:
                raise Refused("the .hbk is damaged (a bank's length or CRC)")
            if name.split(b"\0")[0] == MODULE.encode():
                self.version = version
                if idx in BANK_IDX:
                    if idx in self.was:
                        raise Refused("the .hbk has %s's bank %d twice" % (MODULE, idx))
                    if size != BANK_BYTES:
                        raise Refused("%s's bank %d is %d bytes, not %d" % (MODULE, idx, size, BANK_BYTES))
                    self.was[idx], self.now[idx] = data, bytearray(data)
            at += HBK_BANK.size + size

    def slot(self, s):
        """slot s's bytes; None when it is empty or the .hbk lacks its bank"""
        at = SLOT_BYTES * (s % BANK_SLOTS)
        data = bytes(self.now.get(BANK_IDX[s // BANK_SLOTS], b"")[at:at + SLOT_BYTES])
        return None if not data or data[0] in (0, 0xFF) else data

    def has_bank(self, b):
        return BANK_IDX[b] in self.now

    def add_bank(self, b):
        """user bank b, every slot empty"""
        self.now[BANK_IDX[b]] = bytearray(BANK_BYTES)

    def set_slot(self, s, rec):
        at = SLOT_BYTES * (s % BANK_SLOTS)
        self.now[BANK_IDX[s // BANK_SLOTS]][at:at + SLOT_BYTES] = rec.ljust(SLOT_BYTES, b"\0")

    def changed(self):
        """the user banks (0..2) that differ from the file's"""
        return [b for b, idx in enumerate(BANK_IDX) if idx in self.now and self.now[idx] != self.was.get(idx)]

    def update(self):
        """a .hbk of the changed banks: bank-put leaves every bank that isn't in it as it is on the unit"""
        out = HBK_HEAD.pack(b"HBKF", 1, len(self.changed()))[:8] + self.rest
        for b in self.changed():
            data = bytes(self.now[BANK_IDX[b]])
            out += HBK_BANK.pack(MODULE.encode(), BANK_IDX[b], 0, self.version, BANK_BYTES, zlib.crc32(data)) + data
        return out


def bank_name(b):
    """user bank b's slots"""
    return "%s..%s" % (slot_name(b * BANK_SLOTS), slot_name(b * BANK_SLOTS + BANK_SLOTS - 1))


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
    """the patches in their slots, or in to's in order, among hbk_blob's own:
    (a .hbk of the banks that change, the slots, the changed banks)"""
    if not patches:
        raise Refused("no patch to put")
    if to is None:
        if any(p.slot == NO_SLOT for p in patches):
            raise Refused("a patch in the file has no slot: choose slots with --to")
        to = [p.slot for p in patches]
    if len(patches) > len(to):
        raise Refused("%d patches don't fit the %d slots chosen" % (len(patches), len(to)))
    hbk, to = Hbk(hbk_blob), to[:len(patches)]
    lacking = sorted({s // BANK_SLOTS for s in to if not hbk.has_bank(s // BANK_SLOTS)})
    if lacking and not add_missing_bank:
        b = lacking[0]
        raise Refused("the .hbk lacks the bank of %s. If the FM-1 has patches there, bank-put of an added "
                      "bank erases them: run bank-get straight before. If that .hbk lacks it too, and "
                      "fm1-dock's tools/dock.py banks lists no %s #%d, pass --add-missing-bank"
                      % (bank_name(b), MODULE, BANK_IDX[b]))
    used = [slot_name(s) for s in to if hbk.slot(s) is not None]
    if used and not replace:
        raise Refused("used already: %s. Pass --replace to put patches over them" % ", ".join(used))
    for b in lacking:
        hbk.add_bank(b)
    for p, s in zip(patches, to):
        hbk.set_slot(s, p.record)
    if not hbk.changed():
        raise Refused("nothing to change: the .hbk has those patches in those slots already")
    return hbk.update(), to, hbk.changed()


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
    p.add_argument("hbk", nargs="?")
    p.add_argument("-o", required=True)
    p.add_argument("--to", help="the slots to put them in, in order (A21-A28,B11), in place of their own")
    p.add_argument("--replace", action="store_true", help="put patches over slots that are used")
    p.add_argument("--add-missing-bank", action="store_true",
                   help="add a bank the .hbk lacks: if the FM-1 has patches in it, bank-put erases them")
    p.add_argument("--new-unit", action="store_true",
                   help="in place of the .hbk, for an FM-1 with no saved patch: any it has in these banks are erased")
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
        if a.new_unit == (a.hbk is not None):
            raise Refused("put needs either FILE.hbk or --new-unit")
        base = HBK_HEAD.pack(b"HBKF", 1, 0) if a.new_unit else read(a.hbk)
        blob, to, banks = put(patches, base, parse_slots(a.to) if a.to is not None else None, a.replace,
                              a.add_missing_bank or a.new_unit)
        write_new(a.o, blob)
        for q, s in zip(patches, to):
            print("%s  %s" % (slot_name(s), record_name(q.record)))
        print("%s: %d patches put" % (a.o, len(patches)))
        names = ", ".join(bank_name(b) for b in banks)
        print("It is an update, not a backup: it holds only %s.%s"
              % (names, "" if a.new_unit else " For a backup, keep %s." % a.hbk))
        print("bank-put replaces %s on the FM-1: %s is lost, and so are unsaved edits. Patterns and other banks "
              "stay as they are." % (names, "any patch there" if a.new_unit else "a patch saved there since that bank-get"))
        if any(not Hbk(base).has_bank(b) for b in banks):
            print("A bank is added. If fm1-dock has none free, it takes the presets of a synth that was removed: "
                  "look at tools/dock.py banks first.")
        return 0
    except (Refused, OSError) as e:
        print("patchfile: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
