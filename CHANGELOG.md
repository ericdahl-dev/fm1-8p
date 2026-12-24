# Changelog

What changes in how an existing patch sounds, for projects that pin this engine. Nothing else is listed here;
`git log` has the rest.

Each entry is one step of `FM_SOUND_REVISION` (`engine/fm1_8p.h`). A change that alters how a patch saved before it
sounds adds one to it, and a line here, newest first: the revision, the commit or pull request, what changed, and
which patches. A patch file keeps the revision each patch was made on
([docs/patch-file.md](docs/patch-file.md)).

- **2**: #PRNUM. Sync does nothing while DCO-2 plays noise, as on PG-8X: `osc_sync` on plays as off, and with
  `osc_ring` on too (the JX-8P's SYNC 2), as the ring alone. Patches with DCO-2 on noise and `osc_sync` on; in the
  factory bank, 21 T O M S.
- **1**: 1dbdcee (2026-12-24). The start of this list.
