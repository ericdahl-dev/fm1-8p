# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **2**: #482. Every voice rolls off below about 10 Hz, as PG-8X does, where it was flat to DC. Every patch changes
  slightly; patches with a DC offset (pulse widths away from 50 %, the ring) or sound under 20 Hz change the most.
- **1**: 1dbdcee (2026-12-24). The start of this list.
