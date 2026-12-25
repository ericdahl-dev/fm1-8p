"""Tests for tools/patchfile.py, patch files and fm1-dock's .hbk (#494, run by `make check-patches`)."""
import contextlib
import io
import os
import re
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
VECTORS = os.path.join(ROOT, "tests", "vectors")

import patchfile as pf  # noqa: E402


def read(*path):
    with open(os.path.join(*path), "rb") as f:
        return f.read()


def lines(name):
    with open(os.path.join(VECTORS, name), encoding="utf-8") as f:
        return [s for s in f.read().splitlines() if s and not s.startswith("#")]


def records():
    """records.txt's records, by id"""
    out = {}
    for s in lines("records.txt"):
        key, _, rest = s.partition(" ")
        if key == "record":
            rid = rest
        elif key == "hex":
            out[rid] = bytes.fromhex(rest)
    return out


REC = records()


def hbk(banks, head=b"\0" * 8, tail=b""):
    """a .hbk as fm1-dock v1.1.3's hbk_pack writes it, from (name, idx, version, data)"""
    out = b"HBKF" + struct.pack("<HH", 1, len(banks)) + head
    for name, idx, version, data in banks:
        out += name.encode().ljust(24, b"\0") + struct.pack("<HHIII", idx, 0, version, len(data), zlib.crc32(data)) + data
    return out + tail


def bank(slots=()):
    """a user bank's bytes: {slot in the bank: record}"""
    out = bytearray(32 * 248)
    for s, rec in dict(slots).items():
        out[248 * s:248 * s + len(rec)] = rec
    return bytes(out)


def noise(n, seed):
    return bytes((seed * (i + 7) * 2654435761 >> 13) & 255 for i in range(n))


# a unit's full backup: our user banks and patterns among other synths' banks, one with an idx of ours
BACKUP = [("OTHER", 1, 3, noise(500, 3)),
          ("FM1-8P", 1, 1, bank({0: REC["factory-01"], 9: REC["factory-02"]})),
          ("FM1-8P", 3, 1, noise(7936, 5)),
          ("FM1-8P", 2, 1, bank({31: REC["all-max"]})),
          ("FM1-8P", 4, 1, noise(7936, 9)),
          ("FM1-8P CPU", 1, 1, noise(64, 11))]


def apply(backup, update):
    """the unit's banks after bank-put of the update: it writes the banks that are in the file, no other"""
    out, at = {b[:2]: b[3] for b in backup}, 16
    for _ in range(struct.unpack_from("<H", update, 6)[0]):
        name, idx, _, _, size, _ = struct.unpack_from("<24sHHIII", update, at)
        out[name.rstrip(b"\0").decode(), idx] = update[at + 40:at + 40 + size]
        at += 40 + size
    return out


def patch(slot, rid="factory-03"):
    return pf.Patch(slot, 1, REC[rid])


class VectorsTest(unittest.TestCase):
    def test_every_file_loads_or_is_refused_as_listed(self):
        listed = set()
        for s in lines("files.txt"):
            what, name, rest = s.split(" ", 2)
            listed.add(name)
            with self.subTest(name):
                if what == "refuse":
                    self.assertRaises(pf.Refused, pf.unpack, read(VECTORS, name))
                else:
                    patches, skipped = pf.unpack(read(VECTORS, name))
                    self.assertEqual("%d %d" % (len(patches), len(skipped)), rest)
        there = {os.path.relpath(os.path.join(d, n), VECTORS).replace(os.sep, "/")
                 for d, _, names in os.walk(VECTORS) for n in names if n.endswith(".fm18p")}
        self.assertEqual(there, listed)

    def test_each_refusal_is_for_the_fault_listed(self):
        want = {"magic": "not a patch file", "format": "format 2", "count-0": "count of 0", "count-4097": "count of 4097",
                "cut-header": "cut short", "cut-entry": "cut short, at patch 2", "cut-record": "cut short, in patch 1",
                "extra-bytes": "1 bytes too many", "after-crc": "1 bytes too many", "crc": "CRC-32", "slot-96": "no slot 96",
                "slot-254": "no slot 254", "slot-twice": "A11 is there twice", "reserved-1": "reserved",
                "reserved-6": "reserved", "length-0": "length of 0", "length-4097": "length of 4097",
                "record-length": "says 21", "record-count": "entry count", "record-short": "entry count",
                "record-249": "at most 248"}
        names = {s.split(" ")[1][len("refused/"):-len(".fm18p")] for s in lines("files.txt") if s.startswith("refuse ")}
        self.assertEqual(names, set(want))
        for name, text in want.items():
            with self.subTest(name), self.assertRaisesRegex(pf.Refused, re.escape(text)):
                pf.unpack(read(VECTORS, "refused", name + ".fm18p"))

    def test_the_files_hold_the_listed_records(self):
        patches, _ = pf.unpack(read(VECTORS, "factory.fm18p"))
        self.assertEqual([(p.slot, p.revision, p.record) for p in patches],
                         [(i, 1, REC["factory-%02d" % (i + 1)]) for i in range(32)])
        patches, _ = pf.unpack(read(VECTORS, "edges.fm18p"))
        self.assertEqual([(p.slot, p.record) for p in patches],
                         [(63, REC["all-min"]), (64, REC["all-max"]), (95, REC["older"]), (255, REC["unknown-tag"]),
                          (255, REC["out-of-range"]), (255, REC["no-entries"])])

    def test_a_loaded_file_packs_to_the_same_bytes(self):
        for name in ("factory.fm18p", "edges.fm18p", "no-slot-100.fm18p", "sound-revision.fm18p"):
            blob = read(VECTORS, name)
            self.assertEqual(pf.pack(pf.unpack(blob)[0]), blob)

    def test_an_unknown_record_version_is_left_out_by_name_and_the_rest_load(self):
        for name in ("unknown-version.fm18p", "unknown-version-long.fm18p"):
            patches, skipped = pf.unpack(read(VECTORS, name))
            self.assertEqual([p.record for p in patches], [REC["factory-01"], REC["factory-02"]])
            self.assertEqual(pf.notes(patches, skipped, 1),
                             ["patch 2 (A12) left out: its record is of version 2, which this tool doesn't know"])

    def test_a_record_of_one_byte_has_no_version_and_is_left_out(self):
        patches, skipped = pf.unpack(read(VECTORS, "one-byte-record.fm18p"))
        self.assertEqual((len(patches), skipped), (1, [pf.Skipped(1, 0, None)]))

    def test_every_cut_of_a_file_is_refused(self):
        blob = read(VECTORS, "edges.fm18p")
        for n in range(len(blob)):
            self.assertRaises(pf.Refused, pf.unpack, blob[:n])


class SoundRevisionTest(unittest.TestCase):
    def test_only_a_newer_revision_is_told(self):
        patches, skipped = pf.unpack(read(VECTORS, "sound-revision.fm18p"))
        self.assertEqual(pf.notes(patches, skipped, 1),
                         ["A13 %s: made on a newer fm1-8p, may sound different" % pf.record_name(REC["factory-03"])])

    def test_the_changelog_has_every_revision_newest_first(self):
        with open(os.path.join(ROOT, "CHANGELOG.md"), encoding="utf-8") as f:
            got = [int(n) for n in re.findall(r"^- \*\*(\d+)\*\*", f.read(), re.M)]
        self.assertEqual(got, list(range(pf.sound_revision(), 0, -1)))


class SlotsTest(unittest.TestCase):
    def test_slots_read_as_the_panel_shows_them(self):
        self.assertEqual([pf.slot_name(s) for s in (0, 7, 9, 63, 64, 95)], ["A11", "A18", "A22", "A88", "B11", "B48"])
        self.assertEqual(pf.parse_slots("A11-a21, B48"), [0, 1, 2, 3, 4, 5, 6, 7, 8, 95])
        self.assertEqual([pf.parse_slots(pf.slot_name(s)) for s in range(96)], [[s] for s in range(96)])

    def test_what_is_not_a_slot_or_a_range_is_refused(self):
        for text in ("", "A19", "A01", "B51", "C11", "A11,", "A18-A11", "A11-A12-A13", "A11,A11", "A11-A18,A15", "P1"):
            with self.subTest(text):
                self.assertRaises(pf.Refused, pf.parse_slots, text)


class HbkTest(unittest.TestCase):
    def test_get_takes_the_user_slots_of_this_module_only(self):
        patches, unread = pf.get(hbk(BACKUP))
        self.assertEqual(patches, [pf.Patch(0, 0, REC["factory-01"]), pf.Patch(9, 0, REC["factory-02"]),
                                   pf.Patch(63, 0, REC["all-max"])])
        self.assertEqual(unread, [])
        self.assertEqual([p.slot for p in pf.get(hbk(BACKUP), [63, 0])[0]], [63, 0])
        with self.assertRaisesRegex(pf.Refused, "A12 is empty"):
            pf.get(hbk(BACKUP), [1])

    def test_get_says_which_slots_it_cannot_read(self):
        slots = {0: b"\x20\x02" + bytes(30), 1: b"\x13\x01" + bytes(17), 2: b"\xff" * 248, 3: REC["older"]}
        patches, unread = pf.get(hbk([("FM1-8P", 5, 1, bank(slots))]))
        self.assertEqual([p.slot for p in patches], [67])
        self.assertEqual([s[:8] for s in unread], ["slot B11", "slot B12"])

    def test_put_writes_the_banks_it_changed_and_no_other(self):
        first = bank({0: REC["factory-01"], 1: REC["factory-03"], 9: REC["factory-02"]})
        second = bank({8: REC["older"], 31: REC["all-max"]})
        before = hbk(BACKUP, head=b"12345678", tail=b"tail")
        after, slots, _ = pf.put([patch(1)], before)       # (no patterns, no A51..A88, no other synth's)
        self.assertEqual(after, hbk([("FM1-8P", 1, 1, first)], head=b"12345678"))
        self.assertEqual(slots, [1])
        after, slots, banks = pf.put([patch(40, "older"), patch(1)], before)
        self.assertEqual(after, hbk([("FM1-8P", 1, 1, first), ("FM1-8P", 2, 1, second)], head=b"12345678"))
        self.assertEqual((slots, banks), ([40, 1], [0, 1]))

    def test_what_was_saved_since_in_other_banks_stays_on_the_unit(self):
        now = list(BACKUP)      # (since its bank-get: a pattern saved, and a patch in A51..A88)
        now[2] = ("FM1-8P", 3, 1, noise(7936, 6))
        now[3] = ("FM1-8P", 2, 1, bank({0: REC["older"], 31: REC["all-max"]}))
        unit = apply(now, pf.put([patch(1), patch(66)], hbk(BACKUP), add_missing_bank=True)[0])
        want = {b[:2]: b[3] for b in now}
        want["FM1-8P", 1] = bank({0: REC["factory-01"], 1: REC["factory-03"], 9: REC["factory-02"]})
        want["FM1-8P", 5] = bank({2: REC["factory-03"]})
        self.assertEqual(unit, want)

    def test_a_bank_that_already_has_its_patches_is_left_out(self):
        after, _, _ = pf.put([patch(0, "factory-01"), patch(40)], hbk(BACKUP), replace=True)
        self.assertEqual(after, hbk([("FM1-8P", 2, 1, bank({8: REC["factory-03"], 31: REC["all-max"]}))]))
        with self.assertRaisesRegex(pf.Refused, "nothing to change"):
            pf.put([patch(0, "factory-01")], hbk(BACKUP), replace=True)

    def test_put_into_the_slots_chosen_in_order(self):
        after, slots, _ = pf.put([patch(255), patch(255, "older")], hbk(BACKUP), to=[20, 2, 3])
        self.assertEqual(slots, [20, 2])
        self.assertEqual([p.record for p in pf.get(after, [20, 2])[0]], [REC["factory-03"], REC["older"]])
        self.assertRaises(pf.Refused, pf.get, after, [3])

    def test_put_refuses_more_patches_than_slots(self):
        with self.assertRaisesRegex(pf.Refused, "2 patches don't fit the 1 slots"):
            pf.put([patch(1), patch(2)], hbk(BACKUP), to=[5])

    def test_put_refuses_a_patch_with_no_slot_and_none_chosen(self):
        with self.assertRaisesRegex(pf.Refused, "--to"):
            pf.put([patch(1), patch(255)], hbk(BACKUP))

    def test_put_over_a_used_slot_needs_replace(self):
        with self.assertRaisesRegex(pf.Refused, "used already: A11, A22. Pass --replace"):
            pf.put([patch(0), patch(1), patch(9)], hbk(BACKUP))
        after, _, _ = pf.put([patch(0, "no-entries")], hbk(BACKUP), replace=True)
        # (a shorter record: nothing of the one before it stays)
        self.assertEqual(after, hbk([("FM1-8P", 1, 1, bank({0: REC["no-entries"], 9: REC["factory-02"]}))]))

    def test_a_slot_the_tool_cannot_read_counts_as_used(self):
        blob = hbk([("FM1-8P", 1, 1, bank({4: b"\x20\x02" + bytes(30)}))])
        with self.assertRaisesRegex(pf.Refused, "used already: A15"):
            pf.put([patch(4)], blob)

    def test_a_missing_bank_is_refused(self):
        with self.assertRaisesRegex(pf.Refused, "lacks the bank of B11..B48.*run bank-get straight before.*"
                                                "FM1-8P #5.*--add-missing-bank"):
            pf.put([patch(64)], hbk(BACKUP), replace=True)

    def test_a_missing_bank_is_added_when_asked(self):
        after, _, _ = pf.put([patch(66)], hbk(BACKUP), add_missing_bank=True)
        self.assertEqual(after, hbk([("FM1-8P", 5, 1, bank({2: REC["factory-03"]}))]))
        after, _, _ = pf.put([patch(1)], hbk(BACKUP), add_missing_bank=True)   # none missing for it: none added
        self.assertEqual(struct.unpack_from("<H", after, 6)[0], 1)

    def test_an_update_does_not_pass_for_a_backup(self):
        update, _, _ = pf.put([patch(1)], hbk(BACKUP))
        with self.assertRaisesRegex(pf.Refused, "lacks the bank of A51..A88"):
            pf.put([patch(40)], update)

    def test_a_damaged_hbk_is_refused(self):
        good = hbk(BACKUP)
        flipped = bytearray(good)
        flipped[700] ^= 1
        for name, blob in (("cut", good[:-1]), ("cut in a header", good[:30]), ("flipped", bytes(flipped)),
                           ("magic", b"X" + good[1:]), ("format", good[:4] + b"\2" + good[5:]),
                           ("a bank twice", hbk([BACKUP[1], BACKUP[1]])),
                           ("a short bank", hbk([("FM1-8P", 1, 1, bytes(248))]))):
            with self.subTest(name):
                self.assertRaises(pf.Refused, pf.Hbk, blob)

    def test_out_and_back_gives_the_same_banks(self):
        patches, _ = pf.get(hbk(BACKUP))
        empty = [b if b[:1] != ("FM1-8P",) or b[1] not in (1, 2) else b[:3] + (bank(),) for b in BACKUP]
        update = pf.put(pf.unpack(pf.pack(patches))[0], hbk(empty))[0]
        self.assertEqual(update, hbk([BACKUP[1], BACKUP[3]]))


class CommandTest(unittest.TestCase):
    def run_tool(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = pf.main(list(argv))
        return status, out.getvalue(), err.getvalue()

    def test_get_show_and_put(self):
        with tempfile.TemporaryDirectory() as d:
            src, mine, new = (os.path.join(d, n) for n in ("now.hbk", "mine.fm18p", "new.hbk"))
            with open(src, "wb") as f:
                f.write(hbk(BACKUP))
            self.assertEqual(self.run_tool("get", src, "-o", mine, "--slots", "A11,A88")[0], 0)
            status, out, err = self.run_tool("show", mine, "--hex")
            self.assertEqual((status, err), (0, ""))
            self.assertIn("A11", out)
            self.assertIn("sound revision unknown", out)
            self.assertIn(REC["all-max"].hex() + "\n", out)
            status, out, _ = self.run_tool("put", mine, src, "-o", new, "--to", "A21,A23")
            self.assertEqual(status, 0)
            self.assertIn("an update, not a backup: it holds only A11..A48", out)
            self.assertIn("keep %s" % src, out)
            self.assertIn("a patch saved there since", out)
            self.assertEqual([p.slot for p in pf.get(read(new))[0]], [0, 8, 9, 10])
            self.assertEqual(read(src), hbk(BACKUP))

    def test_put_for_a_unit_with_no_patches_needs_no_hbk(self):
        with tempfile.TemporaryDirectory() as d:
            new, factory = os.path.join(d, "new.hbk"), os.path.join(VECTORS, "factory.fm18p")
            status, out, _ = self.run_tool("put", factory, "--new-unit", "-o", new, "--to", "B11-B48")
            self.assertEqual(status, 0)
            tones = {i: REC["factory-%02d" % (i + 1)] for i in range(32)}
            self.assertEqual(read(new), hbk([("FM1-8P", 5, 0, bank(tones))]))
            self.assertNotIn("keep", out)
            other = os.path.join(d, "other.hbk")
            for argv in ((), (new, "--new-unit")):      # (one of the two, never both)
                status, _, err = self.run_tool("put", factory, *argv, "-o", other)
                self.assertEqual(status, 1)
                self.assertIn("either FILE.hbk or --new-unit", err)
            self.assertFalse(os.path.exists(other))

    def test_put_says_what_an_added_bank_can_take(self):
        with tempfile.TemporaryDirectory() as d:
            src, one = os.path.join(d, "now.hbk"), os.path.join(d, "one.fm18p")
            for path, blob in ((src, hbk(BACKUP)), (one, pf.pack([patch(66)]))):
                with open(path, "wb") as f:
                    f.write(blob)
            _, out, _ = self.run_tool("put", one, src, "-o", os.path.join(d, "a.hbk"), "--add-missing-bank")
            self.assertIn("a synth that was removed", out)
            _, out, _ = self.run_tool("put", one, src, "-o", os.path.join(d, "b.hbk"), "--to", "A12")
            self.assertNotIn("a synth that was removed", out)

    def test_a_refusal_writes_nothing_and_no_file_is_written_over(self):
        with tempfile.TemporaryDirectory() as d:
            src, new = os.path.join(d, "now.hbk"), os.path.join(d, "new.hbk")
            with open(src, "wb") as f:
                f.write(hbk(BACKUP))
            factory = os.path.join(VECTORS, "factory.fm18p")
            status, _, err = self.run_tool("put", factory, src, "-o", new, "--to", "B11-B18", "--add-missing-bank")
            self.assertEqual(status, 1)
            self.assertIn("32 patches don't fit the 8 slots chosen", err)
            self.assertFalse(os.path.exists(new))
            status, _, err = self.run_tool("put", factory, src, "-o", src, "--replace")
            self.assertEqual(status, 1)
            self.assertIn("exists already", err)
            self.assertEqual(read(src), hbk(BACKUP))


if __name__ == "__main__":
    unittest.main()
