// site/importer.js: a .syx of JX-8P tones from the browser to FM1-8P's importer on the FM-1 (firmware/syx_import.c),
// in fm1-dock's MODULE frames, as tools/dock.py send FILE --arg N does (fm1-dock tools/hbdeploy.py send_file).
import { test } from "node:test";
import assert from "node:assert/strict";
import { parseSlot, checkSyx, moduleFrames, SYX_FILE_MAX } from "../../site/importer.js";

const le32 = (d, o) => (d[o] | d[o + 1] << 8 | d[o + 2] << 16 | d[o + 3] << 24) >>> 0;
const syx = (n) => { const b = new Uint8Array(n).fill(0x10); b[0] = 0xf0; b[n - 1] = 0xf7; return b; };

test("a slot is the panel's: bank A 11..88 or B 11..48 (two digits, each 1..8); bare digits are bank A", () => {
  assert.equal(parseSlot("11"), 11);
  assert.equal(parseSlot(" 51 "), 51);
  assert.equal(parseSlot("88"), 88);
  assert.equal(parseSlot("A11"), 11);
  assert.equal(parseSlot("a88"), 88);
  assert.equal(parseSlot("B11"), 111);            // the importer's --arg for bank B: 111..148
  assert.equal(parseSlot("b48"), 148);
  for (const bad of ["", "10", "19", "90", "08", "1", "111", "5a", "-11", "51.0", "B51", "B49", "B10", "C11", "AB11",
    "148"])
    assert.throws(() => parseSlot(bad), (e) => e.code === "slot", bad);
});

test("a file must be SysEx, not empty and no bigger than the importer takes", () => {
  assert.doesNotThrow(() => checkSyx(syx(67)));
  assert.doesNotThrow(() => checkSyx(syx(SYX_FILE_MAX)));
  assert.throws(() => checkSyx(new Uint8Array(0)), (e) => e.code === "empty");
  assert.throws(() => checkSyx(syx(SYX_FILE_MAX + 1)), (e) => e.code === "big");
  assert.throws(() => checkSyx(Uint8Array.from([0x4d, 0x54, 0x68, 0x64])), (e) => e.code === "notsyx");
});

test("the frames are B [size][slot], D [at][up to 256 bytes] in order, then E", () => {
  const file = syx(600);
  const f = moduleFrames(file, 51);
  assert.equal(f.length, 1 + 3 + 1);
  assert.equal(String.fromCharCode(f[0][0]), "B");
  assert.equal(f[0].length, 9);
  assert.equal(le32(f[0], 1), 600);
  assert.equal(le32(f[0], 5), 51);
  const ats = [0, 256, 512];
  for (let i = 0; i < 3; i++) {
    const d = f[1 + i];
    assert.equal(String.fromCharCode(d[0]), "D");
    assert.equal(le32(d, 1), ats[i]);
    assert.deepEqual([...d.subarray(5)], [...file.subarray(ats[i], ats[i] + 256)]);
  }
  assert.equal(f[3].length, 5 + 88);
  assert.deepEqual([...f[4]], ["E".charCodeAt(0)]);
});

test("a file of exactly 256 bytes is one D frame", () => {
  const f = moduleFrames(syx(256), 11);
  assert.equal(f.length, 3);
  assert.equal(f[1].length, 5 + 256);
});

import { sendFile, REFUSAL } from "../../site/importer.js";
import { readFileSync } from "node:fs";

// a fake fm1-dock: ask(cmd, payload, opts) answers with replies[i] ([status, rc, module]), or throws for "silent"
function fakeDock(replies) {
  const sent = [];
  return {
    sent,
    async ask(cmd, payload, opts = {}) {
      sent.push({ cmd, payload: [...payload], tries: opts.tries });
      const r = replies[sent.length - 1] ?? [0, 0, 6];
      if (r === "silent") throw new Error("no answer from the FM-1 (command 0x23): is fm1-dock running?");
      return Uint8Array.from(r);
    },
  };
}

test("every frame goes to the module playing (MODULE, 0x23) in order, and the E only once", async () => {
  const dock = fakeDock([]);
  const seen = [];
  await sendFile(dock, syx(600), 51, (x) => seen.push(x));
  assert.equal(dock.sent.length, 5);
  assert.ok(dock.sent.every((s) => s.cmd === 0x23));
  assert.deepEqual(dock.sent.map((s) => String.fromCharCode(s.payload[0])), ["B", "D", "D", "D", "E"]);
  assert.equal(dock.sent[4].tries, 1);           // a second E after one taken would be refused (out of order)
  assert.equal(seen.at(-1), 1);
  assert.ok(seen.every((x, i) => i === 0 || x >= seen[i - 1]));
});

test("a refusal stops the send, with the importer's reason", async () => {
  const dock = fakeDock([[11, 4, 6]]);
  await assert.rejects(sendFile(dock, syx(600), 51, () => {}), (e) => e.code === "refused" && e.refusal === 4 &&
    e.message === REFUSAL[4]);
  assert.equal(dock.sent.length, 1);
  const late = fakeDock([[0, 0, 6], [0, 0, 6], [11, 5, 6]]);
  await assert.rejects(sendFile(late, syx(600), 51, () => {}), (e) => e.refusal === 5);
  assert.equal(late.sent.length, 3);
});

test("no module taking files (fm1-dock's not found) says to play FM1-8P", async () => {
  await assert.rejects(sendFile(fakeDock([[9]]), syx(100), 11, () => {}), (e) => e.code === "nodata");
});

test("a frame with no answer stops the send", async () => {
  const dock = fakeDock([[0, 0, 6], "silent"]);
  await assert.rejects(sendFile(dock, syx(600), 51, () => {}), (e) => e.code === "noanswer");
  assert.equal(dock.sent.length, 2);
});

// the codes are firmware/syx_import.h's: one message for each, none left over
test("every refusal the importer gives has its message here", () => {
  const h = readFileSync(new URL("../../firmware/syx_import.h", import.meta.url), "utf8");
  const codes = [...h.matchAll(/SYX_E_\w+ = (\d+)/g)].map((m) => Number(m[1])).sort((a, b) => a - b);
  assert.ok(codes.length >= 8);
  assert.deepEqual(Object.keys(REFUSAL).map(Number).sort((a, b) => a - b), codes);
  assert.equal(Number(h.match(/#define SYX_FILE_MAX (\d+)u/)[1]), SYX_FILE_MAX);
});

import { importFlow } from "../../site/importer.js";

// an FM-1 for importFlow: fm1-dock's findDock gives { dock, hello }; the module playing is hello.cur
function fm1({ playing = "FM1-8P", replies = [], none = false } = {}) {
  const dock = fakeDock(replies);
  dock.closed = 0;
  dock.close = () => { dock.closed++; };
  dock.modules = async () => [{ index: 0, name: "SINE" }, { index: 4, name: "FM1-8P CPU" }, { index: 6, name: playing }];
  const midi = {};
  return {
    dock,
    midi,
    requestMIDIAccess: async (o) => { assert.deepEqual(o, { sysex: true }); return midi; },
    lib: { findDock: async (m) => { assert.equal(m, midi); return none ? null : { dock, hello: { cur: 6 } }; } },
  };
}

function flow(f, over = {}) {
  const said = [], events = [], asked = [];
  const p = importFlow({ requestMIDIAccess: f.requestMIDIAccess, lib: f.lib, bytes: syx(600), name: "tones.syx",
    slotText: "51", ask: async (q) => { asked.push(q); return true; }, say: (t) => said.push(t), progress: () => {},
    track: (e, props) => events.push([e, props]), ...over });
  return p.then((text) => ({ text, said, events, asked }));
}

test("an import sends the file after asking, and says to watch the FM-1 for IMPORTED (it saves when nothing plays)", async () => {
  const f = fm1();
  const r = await flow(f);
  assert.equal(f.dock.sent.length, 5);
  assert.equal(r.asked.length, 1);
  assert.match(r.asked[0], /tones\.syx/);
  assert.match(r.asked[0], /\bA51\b/);
  assert.match(r.text, /IMPORTED/);
  assert.doesNotMatch(r.text, /saved/i);
  assert.equal(f.dock.closed, 1);
  assert.deepEqual(r.events.map((e) => e[0]), ["import_started", "import_succeeded"]);
});

test("a bad slot or file sends nothing and asks for no MIDI", async () => {
  for (const over of [{ slotText: "90" }, { bytes: new Uint8Array(0) }, { bytes: Uint8Array.from([1, 2, 3]) }]) {
    let asked = false;
    const f = fm1();
    f.requestMIDIAccess = async () => { asked = true; return {}; };
    const r = await flow(f, over);
    assert.equal(asked, false);
    assert.equal(f.dock.sent.length, 0);
    assert.ok(r.text.length > 0);
  }
});

test("another synth playing, even FM1-8P's CPU test, gets nothing", async () => {
  const f = fm1({ playing: "FM1-8P C66" });
  const r = await flow(f);
  assert.equal(f.dock.sent.length, 0);
  assert.match(r.text, /FM1-8P C66/);
  assert.equal(f.dock.closed, 1);
});

test("no FM-1, MIDI not allowed, or canceled: nothing is sent, and each says so", async () => {
  let r = await flow(fm1({ none: true }));
  assert.match(r.text, /fm1-dock|FM-1/);
  const f = fm1();
  f.requestMIDIAccess = async () => { throw new Error("SecurityError"); };
  r = await flow(f);
  assert.match(r.text, /MIDI/);
  const g = fm1();
  r = await flow(g, { ask: async () => false });
  assert.equal(g.dock.sent.length, 0);
  assert.match(r.text, /Canceled/);
});

test("a refusal comes back as the page's words for it, and the stats get its code only", async () => {
  const f = fm1({ replies: [[11, 7, 6]] });
  const r = await flow(f);
  assert.equal(r.text, REFUSAL[7]);
  assert.deepEqual(r.events.at(-1), ["import_failed", { error: "refused" }]);
  assert.ok(!JSON.stringify(r.events).includes("tones.syx"));
});

test("the E with no answer: the file may be in; the page says to look at the FM-1", async () => {
  const f = fm1({ replies: [[0, 0, 6], [0, 0, 6], [0, 0, 6], [0, 0, 6], "silent"] });
  const r = await flow(f);
  assert.match(r.text, /IMPORTED/);
});

test("a reply from another module (the synth changed while the question was open) stops the send", async () => {
  const dock = fakeDock([[0, 0, 7]]);
  await assert.rejects(sendFile(dock, syx(600), 51, () => {}, 6), (e) => e.code === "notours");
  assert.equal(dock.sent.length, 1);
  const refused = fakeDock([[0, 0, 6], [11, 2, 3]]);       // another synth's own refusal is not ours to explain
  await assert.rejects(sendFile(refused, syx(600), 51, () => {}, 6), (e) => e.code === "notours");
  const f = fm1({ replies: [[0, 0, 2]] });
  const r = await flow(f);
  assert.match(r.text, /FM1-8P/);
  assert.equal(f.dock.sent.length, 1);
});

test("B and D keep fm1-dock's retries (sent again they are harmless); only the E goes once", async () => {
  const dock = fakeDock([]);
  await sendFile(dock, syx(600), 51, () => {}, 6);
  assert.deepEqual(dock.sent.map((s) => s.tries), [undefined, undefined, undefined, undefined, 1]);
});

import { readError } from "../../site/importer.js";
test("a file the browser could not read: the status line names it and says nothing was sent", () => {
  assert.match(readError("x.syx"), /x\.syx.*nothing was sent/);
});

import { slotName } from "../../site/importer.js";
test("the question names the slot as the FM-1 does, and B's goes out as 111..148", async () => {
  assert.equal(slotName(51), "A51");
  assert.equal(slotName(111), "B11");
  assert.equal(slotName(148), "B48");
  const f = fm1();
  const r = await flow(f, { slotText: "b12" });
  assert.match(r.asked[0], /\bB12\b/);
  assert.equal(le32(f.dock.sent[0].payload, 5), 112);
});
