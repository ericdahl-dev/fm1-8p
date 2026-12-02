// site/import.js only wires the patch import page to site/importer.js and fm1-dock's vendored code; it needs a DOM,
// so this reads it: the right functions passed through, and no logic or status text of its own.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const SRC = readFileSync(new URL("../../site/import.js", import.meta.url), "utf8");

test("import.js takes findDock from the vendored fm1-dock code and the logic from importer.js", () => {
  assert.match(SRC, /import \{ findDock \} from "\.\/vendor\/fm1-dock\/install\/fm1install\.js";/);
  assert.match(SRC, /import \{ importFlow, readError \} from "\.\/importer\.js";/);
});

test("import.js passes the file's bytes, name, slot and track to importFlow", () => {
  assert.match(SRC, /importFlow\(\{[^}]*lib: \{ findDock \}[^}]*bytes, name: f\.name, slotText: slot\.value[^]*?track \}\)/);
});

test("import.js has no status text of its own, and sends the file nowhere but importFlow", () => {
  assert.doesNotMatch(SRC, /Sent\.|Canceled|IMPORTED/);
  assert.doesNotMatch(SRC, /fetch\(|XMLHttpRequest|sendBeacon/);
});

test("import.js loads the stats with a dynamic import that catches its failure", () => {
  for (const m of SRC.matchAll(/^import\b[^;]*from\s+"([^"]+)"/gm)) assert.doesNotMatch(m[1], /analytics|posthog/i, m[1]);
  assert.match(SRC, /import\("\.\/analytics\.js"\)[\s\S]*?\.catch\(\(\) => late\.attach\(null\)\)/);
});

test("import.js guards the button: one send at a time", () => {
  assert.match(SRC, /const guard = oneAtATime\(\);/);
  assert.match(SRC, /guard\.run\(/);
});

test("import.js shows a file it could not read on the status line (importer.js's words), sending nothing", () => {
  assert.match(SRC, /try \{ bytes = new Uint8Array\(await f\.arrayBuffer\(\)\); \}\s*catch \(_\) \{ line\.textContent = readError\(f\.name\); return; \}/);
});
