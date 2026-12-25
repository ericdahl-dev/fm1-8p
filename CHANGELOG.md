# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **6**: #506. Sync does nothing while DCO-2 plays noise, as on PG-8X: `osc_sync` on plays as off, and with
  `osc_ring` on too (the JX-8P's SYNC 2), as the ring alone. Patches with DCO-2 on noise and `osc_sync` on; in the
  factory bank, 21 T O M S.
- **5**: #505. With SYNC on, a voice's first note after the engine starts or a patch loads begins with its own DC offset and
  DCO-2 in step with DCO-1, where it had the last sound's or none: 22 CLAV started with a loud burst. Patches with
  `osc_sync` and no cross-mod, for the first cycle or two of DCO-1; later notes on another key start a little
  differently too.
- **4**: #509. After a patch load (`fm_engine_patch_loaded`) with no voice sounding, the levels, filter and LFO pitch depths
  are at the patch's own values from its first note, where they glided there over about 50 ms from the last patch's, or
  from the power-on values in a fresh engine. Every patch with `setting_glide`, for a note in that time.
- **3**: #502. The mod wheel's vibrato is always a triangle and ignores the LFO delay, whatever the patch's own LFO
  does. Every patch, only while the wheel is up.
- **2**: #501. The LFO's delay is one for all voices, not one a voice. A note played with no key down starts it again
  for everything sounding, at once; a note added while a key is down joins at the depth the others are at. Patches
  with an LFO delay and depth, when notes overlap.
- **1**: 1dbdcee (2026-12-24). The start of this list.
