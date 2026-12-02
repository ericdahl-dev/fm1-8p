// SPDX-License-Identifier: GPL-3.0-or-later
// The patch import page (site/import.html), wired to site/importer.js (the logic, tested in tests/js) and fm1-dock's
// vendored code (vendor/fm1-dock, unmodified). Web MIDI with SysEx: Chrome or Edge. The picked file is read here and
// goes to the FM-1 only.
import { findDock } from "./vendor/fm1-dock/install/fm1install.js";
import { webMidiSupport, oneAtATime, lateTrack } from "./installer.js";
import { importFlow, readError } from "./importer.js";

const $ = (id) => document.getElementById(id);
const form = $("imp-form"), file = $("imp-file"), slot = $("imp-slot"), send = $("imp-send");
const bar = $("imp-bar"), line = $("imp-status");
const support = webMidiSupport(navigator);
const guard = oneAtATime();
const ask = async (q) => window.confirm(q);
const requestMIDIAccess = (opts) => navigator.requestMIDIAccess(opts);

// the usage stats (site/analytics.js), loaded so that nothing here depends on them (as site/install.js does)
const late = lateTrack();
const track = late.track;
import("./analytics.js").then((m) => late.attach(m.createAnalytics())).catch(() => late.attach(null));

const ready = () => support.ok && !guard.busy && file.files.length > 0;
const setBusy = () => {
  send.disabled = !ready();
  $("imp-send-help").hidden = file.files.length > 0;
};

addEventListener("beforeunload", (e) => { if (guard.busy) { e.preventDefault(); e.returnValue = ""; } });
if (!support.ok) {
  $("imp-browser").textContent = support.message;
  $("imp-browser").hidden = false;
}
file.addEventListener("change", setBusy);
setBusy();

form.addEventListener("submit", (e) => {
  e.preventDefault();
  guard.run(async () => {
    setBusy();
    bar.hidden = true; bar.value = 0;
    const f = file.files[0];
    let bytes;
    try { bytes = new Uint8Array(await f.arrayBuffer()); }
    catch (_) { line.textContent = readError(f.name); return; }
    const progress = (v) => { bar.hidden = false; bar.value = v; };
    line.textContent = await importFlow({ requestMIDIAccess, lib: { findDock }, bytes, name: f.name, slotText: slot.value,
      ask, say: (t) => { line.textContent = t; }, progress, track });
  }).finally(setBusy);
});
