# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **3**: #502. The mod wheel's vibrato is always a triangle and ignores the LFO delay, whatever the patch's own LFO
  does. Every patch, only while the wheel is up.
- **2**: #501. The LFO's delay is one for all voices, not one a voice. A note played with no key down starts it again
  for everything sounding, at once; a note added while a key is down joins at the depth the others are at. Patches
  with an LFO delay and depth, when notes overlap.
- **1**: 1dbdcee (2026-12-24). The start of this list.
