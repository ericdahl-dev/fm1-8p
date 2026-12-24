# Patch test vectors

For any program that reads fm1-8p patches (#494). The format is in [docs/patch-file.md](../../docs/patch-file.md).

**These files are frozen.** Add new ones at the end of the lists; change none, since saved patches must load
the same for good. A change that makes one load differently changes how users' saved patches sound: it needs a
new `FM_SOUND_REVISION` and a line in [CHANGELOG.md](../../CHANGELOG.md), and only the expected values change.

- **`records.txt`**: one record each, in the text form, and what it loads as. `record ID`, `hex TEXT`, `name NAME`
  (the rest of the line, which may be empty), then a line for each param (`engine/params.c`'s name and its value),
  then `end`. A param that isn't listed, one added since, loads at its default. A line that starts with `#`
  is a comment.
- **`files.txt`**: every patch file here. `load FILE N M`: it loads, N patches, with M left out for a record version
  the reader doesn't know. `refuse FILE WHY`: the reader refuses all of it. Each refused file has one fault,
  and its CRC-32 is right unless that is the fault or the file is cut.
- `factory.fm18p` has `factory-01` to `factory-32` in A11 to A48. `edges.fm18p` has `all-min` in A88, `all-max` in
  B11, `older` in B48, and `unknown-tag`, `out-of-range` and `no-entries` without a slot.

The factory tones are the 32 of the JX-8P as fm1-8p converted them at sound revision 1. They stay as they are when
a later converter makes them anew.

`tests/test_patch_vectors.c` loads the records with the codec; `tests/test_patchfile.py` reads the files with
`tools/patchfile.py`.
