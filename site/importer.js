// SPDX-License-Identifier: GPL-3.0-or-later
// The patch import page's logic (site/import.html): a .syx of JX-8P tones, picked in the browser, to FM1-8P's importer
// on the FM-1 (firmware/syx_import.c) in fm1-dock's MODULE frames, as `tools/dock.py send FILE --arg N` does. Pure
// functions, with Web MIDI and fm1-dock's vendored code passed in, so tests/js runs them in node. The file stays in
// the browser: it goes to the FM-1 and nowhere else.

export const SYX_FILE_MAX = 16384;              // firmware/syx_import.h: a file's bytes at most
const CHUNK = 256;                              // a D frame's bytes at most (fm1-dock hbdeploy.py CHUNK)

function fail(code, msg) { const e = new Error(msg); e.code = code; return e; }
const u32 = (v) => [v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff];

// the first user slot as the panel numbers it: bank A "A11".."A88" (or bare "11".."88") -> 11..88, bank B
// "B11".."B48" -> 111..148 (the importer's --arg); two digits, each 1..8. Throws (code "slot")
export function parseSlot(text) {
  const m = /^([AB]?)([1-8])([1-8])$/i.exec(String(text).trim());
  if (!m || (m[1].toUpperCase() === "B" && Number(m[2]) > 4))
    throw fail("slot", "Pick the first slot as the FM-1 numbers it: A11 to A88, or B11 to B48 (each digit 1 to 8).");
  return (m[1].toUpperCase() === "B" ? 100 : 0) + Number(m[2] + m[3]);
}

// a --arg as the FM-1 names the slot: 51 -> "A51", 111 -> "B11"
export const slotName = (arg) => (arg > 100 ? "B" + (arg - 100) : "A" + arg);

// the status line when the browser could not read the picked file (moved, or its permission gone): nothing was sent
export const readError = (name) => `The browser could not read ${name}: nothing was sent. Pick the file again.`;

// a file the importer could take: SysEx, not empty, no bigger than it holds; throws (code empty, notsyx, big)
export function checkSyx(bytes) {
  if (!bytes || !bytes.length) throw fail("empty", "That file is empty.");
  if (bytes[0] !== 0xf0) throw fail("notsyx", "That is not a SysEx (.syx) file: it does not start with F0.");
  if (bytes.length > SYX_FILE_MAX)
    throw fail("big", `That file is ${bytes.length} bytes; the FM-1 takes ${SYX_FILE_MAX} at most.`);
}

// the MODULE payloads for bytes into slots from slot on: B [size][slot], D [at][bytes] for every 256, E
export function moduleFrames(bytes, slot) {
  const out = [Uint8Array.from([0x42, ...u32(bytes.length), ...u32(slot)])];
  for (let at = 0; at < bytes.length; at += CHUNK)
    out.push(Uint8Array.from([0x44, ...u32(at), ...bytes.subarray(at, at + CHUNK)]));
  out.push(Uint8Array.from([0x45]));
  return out;
}

const MODULE = 0x23;                            // fm1-dock's CMD.MODULE: a payload for the module playing
const D_NOT_FOUND = 9, D_REFUSED = 11;          // its replies' first byte (dock.c), after D_OK 0

// the importer's refusals (firmware/syx_import.h SYX_E_*), in words for the page; nothing was imported after any
export const REFUSAL = {
  1: "The FM-1 did not understand a frame of the file: nothing was imported. Try again.",
  2: "The file arrived out of order (a part was lost): nothing was imported. Try again.",
  3: "The file is too big for the FM-1: nothing was imported.",
  4: "That is not a user slot (A11 to A88, B11 to B48): nothing was imported.",
  5: "The file is damaged, or a tone in it is not a JX-8P tone of 67 bytes: nothing was imported.",
  6: "There is no JX-8P tone in that file: nothing was imported.",
  7: "The FM-1 is busy: SAVE is open, a save or the last import waits to be written, or it is still reading its " +
    "slots after power-on. Close SAVE and stop playing (the sequencer too) so the waiting write goes through, " +
    "then send again.",
  8: "The file stopped before its end: nothing was imported. Try again.",
};

// bytes into the slots from slot on, through dock (fm1-dock's Dock, or anything with its ask): each frame waits for
// its reply. B and D may be sent again on a lost reply (the importer takes a B again from the start, a D again as the
// same bytes); the E goes once, since a second E after one taken is refused. progress(0..1) after each frame. cur: the
// module checked to be FM1-8P (fm1-dock's index); a reply from another (the synth changed meanwhile) stops the send.
// Throws: code refused (with .refusal, the importer's code), nodata (no module playing that takes files), notours,
// noanswer.
export async function sendFile(dock, bytes, slot, progress, cur) {
  const frames = moduleFrames(bytes, slot);
  for (let i = 0; i < frames.length; i++) {
    const last = i === frames.length - 1;
    let d;
    try { d = await dock.ask(MODULE, frames[i], last ? { tries: 1 } : {}); }
    catch (e) {
      if (last) throw fail("noanswer", "The FM-1 did not answer the end of the file: the tones may be in. Look at the " +
        "FM-1: IMPORTED shows when they are saved; if it does not, send again.");
      throw fail("noanswer", "The FM-1 stopped answering while the file was sent: nothing was imported. Check the cable, " +
        "then send again.");
    }
    if (cur !== undefined && d.length >= 3 && d[2] !== cur)
      throw fail("notours", "The FM-1 changed to another synth while the file was sent: FM1-8P imported nothing. " +
        "Hold HOME, pick FM1-8P, then send again.");
    if (d[0] === D_REFUSED) {
      const e = fail("refused", REFUSAL[d[1]] || `The FM-1 refused the file (code ${d[1]}): nothing was imported.`);
      e.refusal = d[1];
      throw e;
    }
    if (d[0] === D_NOT_FOUND) throw fail("nodata", "The FM-1 is not playing FM1-8P: hold HOME, pick FM1-8P, then send again.");
    if (d[0] !== 0) throw fail("dock", `fm1-dock answered status ${d[0]}: nothing was imported.`);
    progress((i + 1) / frames.length);
  }
}

export const FM1_8P = "FM1-8P";                 // the module's name in fm1-dock (firmware/fm1_8p/fm1_8p.c)

// the usage stats (site/analytics.js's track): import_started, _succeeded, _failed with the error's code only,
// never the file's name or its bytes. A track that throws or rejects changes nothing.
function note(track, event, props) {
  if (typeof track !== "function") return;
  try {
    const r = props === undefined ? track(event) : track(event, props);
    if (r && typeof r.then === "function") r.then(undefined, () => {});
  } catch (_) { /* the stats are never the importer's problem */ }
}

// what the Send button does (never throws): the slot and the file checked (nothing asked of MIDI before), MIDI with
// SysEx, fm1-dock on the FM-1 (lib.findDock, vendor/fm1-dock/install/fm1install.js), FM1-8P playing, ask(text) to
// confirm, then sendFile. -> the status line. The FM-1 saves the tones when nothing plays, and shows IMPORTED then.
export async function importFlow({ requestMIDIAccess, lib, bytes, name, slotText, ask, say, progress, track }) {
  note(track, "import_started");
  let dock = null;
  try {
    const slot = parseSlot(slotText);
    checkSyx(bytes);
    let midi;
    try { midi = await requestMIDIAccess({ sysex: true }); }
    catch (_) { throw fail("denied", "The browser did not allow MIDI, so the page cannot reach the FM-1. Allow MIDI for this page, then send again."); }
    say("Looking for fm1-dock on the FM-1 …");
    const found = await lib.findDock(midi);
    if (!found) throw fail("nodock", "No FM-1 running fm1-dock answered. Connect it over USB, switch it on, then send again.");
    dock = found.dock;
    const playing = (await dock.modules()).find((m) => m.index === found.hello.cur);
    if (!playing || playing.name !== FM1_8P)
      throw fail("notours", `The FM-1 is playing ${playing ? playing.name : "no synth"}, not FM1-8P: hold HOME, pick FM1-8P, then send again.`);
    if (!await ask(`Import the JX-8P tones in ${name} into the FM-1's user slots from ${slotName(slot)} on? Each ` +
      "tone replaces the patch in its slot; A88 goes on to B11, and the tones past B48 are left out.")) {
      note(track, "import_failed", { error: "canceled" });
      return "Canceled: nothing was sent.";
    }
    say("Sending …");
    await sendFile(dock, bytes, slot, (x) => progress(Math.round(x * 100)), found.hello.cur);
    note(track, "import_succeeded");
    return "Sent. The FM-1 saves the tones when nothing plays, and then shows IMPORTED with the count and the slots.";
  } catch (e) {
    note(track, "import_failed", { error: typeof e.code === "string" ? e.code : "other" });
    return e.message;
  } finally {
    if (dock) dock.close();
  }
}
