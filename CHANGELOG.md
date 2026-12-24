# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **2**: #498. SYNC does nothing while DCO-2 plays noise, as on PG-8X: SYNC 1 plays as off, SYNC 2 as the ring alone.
  Patches with noise on DCO-2 and SYNC 1 or SYNC 2; in the factory bank, 21 T O M S.
- **1**: 1dbdcee (2026-12-24). The start of this list.
