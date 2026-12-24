# Patch files

A user's patches as a file (#494): to keep, to move to another FM-1, or to open in another program that runs
this engine. `tools/patchfile.py` makes them from fm1-dock's `.hbk` backups and puts them back. Test files and
the values they load as are in [tests/vectors](../tests/vectors/README.md).

## The file, format 1 (`.fm18p`)

Every number is unsigned, low byte first.

| Bytes | What |
| --- | --- |
| 4 | `F18P` |
| 2 | the format, 1 |
| 2 | the patch count, 1 to 4096 |
| ... | the patches, one after another |
| 4 | the CRC-32 (zlib's) of every byte before it; the file ends here |

Each patch:

| Bytes | What |
| --- | --- |
| 1 | its slot: 0 to 63 are A11 to A88, 64 to 95 are B11 to B48, and 255 is no slot |
| 1 | 0 |
| 2 | the record's length, 1 to 4096 |
| 2 | the sound revision it was made on, 0 when not known |
| 2 | 0 |
| length | the record, as a user slot holds it: its used bytes only ([docs/patches.md](patches.md), Saved patches) |

**Format 1 never changes.** A change makes format 2, and a reader of format 2 still reads format 1.

A reader **refuses the whole file** for:

- another magic or a format it doesn't know;
- a count or a record length out of range;
- a slot from 96 to 254, or one of 0 to 95 used twice (255 may repeat);
- a reserved byte that isn't 0;
- a version 1 record that is inconsistent: its first byte is not its length, its length is not
  15 + 3 x its entry count, or it is over 248 bytes;
- missing bytes, bytes too many, or a wrong CRC-32.

A reader **leaves out one patch**, says which, and loads the rest when the record's version (its byte 1) is one
it doesn't know. Its length may be anything from 1 to 4096; a record of 1 byte has no version, so it is left out
too. Inside a record, unknown tags are skipped, missing ones load at their default, and of a tag that is there
twice the last one counts, as in the firmware.

Name bytes are as the slot holds them, up to the first 0. A reader shows what it can.

## Sound revision

`FM_SOUND_REVISION` in `engine/fm1_8p.h` goes up by one when a change alters how an existing patch sounds, and
[CHANGELOG.md](../CHANGELOG.md) says what changed. A writer stores its engine's revision with a patch made on that
engine. A reader never refuses a patch for it. When it is higher than the reader's own, the reader says "made on a
newer fm1-8p, may sound different". 0 is not known, and gets no message.

It does not cover the voice count, which is the player's choice: the FM-1 plays 4 voices.

## One patch as text

A record's used bytes in hex: two digits a byte, nothing between them, lowercase. For a version 1 record that is
as many bytes as its first byte says. A reader takes either case and ignores white space. It carries no slot and
no sound revision.

It has **no checksum**. The record's own length and entry count catch a missing or added digit, but a digit
changed in a name or a value isn't caught: it loads as another name or value. A program that needs more keeps its
own checksum beside it.

## The tool

```sh
tools/dock.py bank-get FM1-8P -o now.hbk          # in fm1-dock v1.1.3 or later: the FM-1's patches
tools/patchfile.py get now.hbk -o mine.fm18p      # into a patch file (--slots A11-A18,B11 for some)
tools/patchfile.py show mine.fm18p                # what is in it (--hex: each one's text form)
tools/patchfile.py put new.fm18p now.hbk -o update.hbk --to A21-A28
tools/dock.py bank-put update.hbk FM1-8P          # in fm1-dock: onto the FM-1
```

- `put` places each patch in its own slot, or in the `--to` slots in order. More patches than slots is refused.
- It writes **an update, not a backup**: a `.hbk` with only the user banks that change. `bank-put` leaves a bank that
  isn't in the file as it is on the FM-1: the patterns, the other user banks and other synths' presets. Keep the
  `.hbk` from `bank-get` as the backup.
- In a bank that changes, slots not chosen keep the bytes they have in the `.hbk` it was given.
- A used slot is refused without `--replace`.
- `get` stores sound revision 0: a `.hbk` doesn't say which engine a patch was made on.
- Neither writes over a file that exists.

**Run `bank-get` straight before.** `bank-put` replaces each bank in the update whole, 32 slots, and restarts the
synth. **A patch saved in one of those banks since the `bank-get` is lost, and so are unsaved edits.** `put` prints
which banks they are. (`bank-put` of the backup itself writes all of its banks, the patterns' too.)

**If `bank-put` fails or is cut off,** run it again with the same update, before anything else: the bank it was writing
may be gone from the FM-1. Keep the `.hbk` from `bank-get` until it has succeeded.

**An FM-1 with nothing saved.** There `bank-get` says "no presets of FM1-8P on this unit" and writes no file. Give `put`
`--new-unit` in place of the `.hbk`:

```sh
tools/patchfile.py put new.fm18p --new-unit -o update.hbk
```

Once the FM-1 has patches, use a `.hbk` from `bank-get` instead: `--new-unit` erases any in the banks it writes.

**A missing bank.** A `.hbk` has no bank the FM-1 never saved to, and `put` refuses to add one unless
`--add-missing-bank` is given. With an older or partial `.hbk` the FM-1 may have patches there, and the added bank
would erase them. So run `bank-get` straight before, and look at `tools/dock.py banks` in fm1-dock:

- it must not list the bank (`FM1-8P #1` for A11 to A48, `FM1-8P #2` for A51 to A88, `FM1-8P #5` for B11 to B48);
- a bank the FM-1 lacks takes a free one of fm1-dock's 9. With none free it takes one "of no synth on this unit", the
  presets of a synth that was removed, and they are lost.

**Not tried on an FM-1 yet.** The tool's `.hbk` files read back in fm1-dock v1.1.3's own code, but none has been
sent to a unit so far.
