# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **3**: #505. With SYNC on, a voice's first note after the engine starts or a patch loads begins with its own DC offset and
  DCO-2 in step with DCO-1, where it had the last sound's or none: 22 CLAV started with a loud burst. Patches with
  `osc_sync` and no cross-mod, for the first cycle or two of DCO-1; later notes on another key start a little
  differently too.
- **2**: #509. After a patch load (`fm_engine_patch_loaded`) with no voice sounding, the levels, filter and LFO pitch depths
  are at the patch's own values from its first note, where they glided there over about 50 ms from the last patch's, or
  from the power-on values in a fresh engine. Every patch with `setting_glide`, for a note in that time.
- **1**: 1dbdcee (2026-12-24). The start of this list.
