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
too. Inside a record, unknown tags are skipped and missing ones load at their default, as in the firmware.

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
tools/patchfile.py put new.fm18p now.hbk -o next.hbk --to A21-A28
tools/dock.py bank-put next.hbk FM1-8P            # in fm1-dock: onto the FM-1
```

- `put` places each patch in its own slot, or in the `--to` slots in order. More patches than slots is refused.
- It writes a new `.hbk`. Slots not chosen, the patterns' banks and other synths' banks keep their bytes.
- A used slot is refused without `--replace`.
- `get` stores sound revision 0: a `.hbk` doesn't say which engine a patch was made on.
- Neither writes over a file that exists.

**Run `bank-get` straight before.** `bank-put` replaces whole banks of 32 slots, so patches saved on the FM-1 since
the `.hbk` was made are lost. A `.hbk` has no bank the FM-1 never saved to. `put` refuses to add one unless
`--add-missing-bank` is given: right after a full `bank-get` the FM-1 has no patches there, but with an older or
partial `.hbk` it may, and the added bank would erase them.
