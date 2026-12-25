# Running the CPU test on an FM-1 (#13)

This guide runs fm1-8p's CPU test on a real FM-1 and gets the numbers that decide the voice count. It takes
about 20 minutes. The test itself runs for 50 s (10 steps of 5 s).

Every fm1-dock command and behavior below is quoted from fm1-dock at the commit we pin, `7b2351d` (release v1.1.3)
(`firmware/pins.env`), with the file and line it comes from.

Set two paths once, in the terminal you use for the whole guide (change them to where yours are):

```sh
FM18P=~/Projects/fm1-8p                  # this repo
DOCK=$FM18P/build/fm1-deps/fm1-dock      # fm1-dock at 7b2351d, made by tools/fm1-build.sh fetch
RUN=$FM18P/build/device-run              # where this run's files go
mkdir -p "$RUN"
```

Every command below runs from `$DOCK` (`cd "$DOCK"` first) and writes into `$RUN`.

## What the test does

The module `FM1-8P CPU` holds a chord and steps through 10 steps, 5 s each:

| step | what plays |
| --- | --- |
| 1 to 8 | 1 to 8 voices, one note each (C3 up in thirds), poly mode |
| U | the unison burst: 8 voices in unison; in every block the 8 keys go up, go down again (each note-on retriggers every voice) and the unison detune changes |
| F | the full patch on 4 voices, the device's polyphony (PLAY_VOICES; 6 until #269): the first 4 notes of the chord (poly mode) with every modulation on: osc1 pulse and osc2 saw mixed half and half, 30 cents of vibrato, 25 % pulse-width modulation, amp velocity at 100 % with a different velocity per note, a resonant lowpass (cutoff 10500 cents, resonance 700; its envelope sweeping it up 3600 cents into the top of its range, which since #168 is PG-8X's resonant top: the gate's "fade" row times the same patch at resonance 100, inside the handover between the two tops, where the top still fades to the input and the resonant top's tables are read too, the costliest path) with the first highpass step, and the deep chorus. After its 5 s the chord rings on; the F row no longer changes |

For each step it shows the **worst** render time of any block, as a percentage of one 256-frame block (5.8 ms at
44.1 kHz). The block that starts a step (engine setup, first note-on) is not timed. Step U is the case from the #13
comment: unison does its divides when notes and the detune change, so a burst of note-ons inside one block is its
worst case. Step F answers "do the device's 4 voices of a real patch fit". Its main cost is the filter: with the filter open and every
depth at 0 (steps 1 to 8) the filter is a wire and the LFO costs nothing, so only F measures the filter, vibrato,
pulse-width modulation, velocity and the chorus together. It plays 4 voices, the device's polyphony (6 until #269: results
below that say 6 voices were taken then), not 8, because fm1-dock stops a module
that renders slower than real time (section 2). `make bench-full` times the same patch on the desktop at every voice
count up to 8.

What to expect, from fm1-emu's strict mode (it reads about 10-15 % below the device): about 1.5 % per voice, 12.9 % at
8 voices, 21.4 % for U, 37.7 % for F (4 voices; it was 6 before #269, with higher figures). On the device, expect
roughly 1.08 to 1.15 times those. A big difference from that is a finding in
itself: note it.

## 1. What you need

- The FM-1, a USB **data** cable, a computer (Linux or macOS).
- Python 3 and [uv](https://docs.astral.sh/uv/), or `pip3 install mido python-rtmidi` (fm1-dock README.md:70).
- Chrome or Edge, for the web installer and the Firmware Hub.
- The test build: the `fm1-8p-cpu` artifact of the latest green CI run on `main`
  (`gh run download -R ericdahl-dev/fm1-8p -n fm1-8p-cpu`), or build it yourself with `tools/fm1-build.sh fetch` and
  `tools/fm1-build.sh build` (README, "FM-1 CPU-test firmware"). Either way you get:
  - `fm1_8p_cpu.dock`: the module, for route A.
  - `fm1-8p-cpu.fwsc`: a whole firmware (identity `FM-1_948`), for route B.

## 2. Before you start: a way back to the stock firmware

fm1-dock at `7b2351d` has **no tool that reads the installed firmware back** off the FM-1, so the stock firmware
can't be copied from the device. Instead:

1. **Write down what is installed.** Plug in the FM-1, then:

   ```sh
   cd "$DOCK"
   uv run --with mido --with python-rtmidi tools/fm1_install.py --info | tee "$RUN/stock-info.txt"
   ```

   It prints the running firmware's identity and port (tools/fm1_install.py:13, `fm1_install.py --info [--port NAME]`).
   Note it, and the version the FM-1 shows (V15).
2. **Check the way back exists before you change anything.** fm1-dock's README.md:77-78: "Back to any other firmware,
   or the official one, with the [FM-1 Firmware Hub](https://fm1.designburgapps.com) in Chrome or Edge: fm1-dock
   answers the hub's updater like every firmware there." Open the hub and confirm it offers the official M-VAVE FM-1
   firmware. If it doesn't list the official one, stop here and tell us.
3. **Know the safety nets** (fm1-dock README.md:343-352). Hold the key from before you switch on until the screen
   shows something:

   | at power-on | what happens |
   | --- | --- |
   | **OCT-** | the USB rescue: no sound, only the updater, for any install |
   | **OCT+** | safe start: the sine only, and the radio not started |

   Also from there: "A module that crashes twice in a row is skipped at boot until you pick it again. One that renders
   slower than real time is stopped and the sine plays, so USB and the updater keep working." If a crash happens
   during boot twice, "the FM-1 starts in the USB rescue by itself" (docs/RULES.md:58). If even the rescue is gone,
   "the FM-1's own boot ROM still updates over USB: FM-1-transporter gets it back" (docs/RULES.md:61-62,
   [kurogedelic/FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter)).

Installing firmware is at your own risk (fm1-dock README.md:78).

## 3. Route A (do this first): the module in fm1-dock, nothing of ours flashed

Our module is a `.dock` for fm1-dock's module slots. It needs fm1-dock on the FM-1, but it is never flashed as
firmware: if it misbehaves, pick another synth or delete it.

1. **Install fm1-dock 1.1.3** (once). Either the web page (README.md:50-52: open
   [the install page](https://joakimeriksson.github.io/fm1-dock/#install), "Connect over USB", then "Install fm1-dock";
   "Nothing is written until you press a button"), or from a terminal with the release file (README.md:66-71):

   ```sh
   uv run --with mido --with python-rtmidi tools/fm1_install.py /path/to/fm1-dock-1.1.3.fwsc   # asks before it writes
   ```

   Our module is built against fm1-dock `7b2351d`, the v1.1.3 release, with module ABI 2
   (`firmware/dock/hb_module.h:17`). Older releases had the same ABI, but install 1.1.3: it is the host we test against.
2. **Deploy the module** (tools/dock.py:17, its usage line):

   ```sh
   uv run --with python-rtmidi tools/dock.py deploy /path/to/fm1_8p_cpu.dock
   ```

   "the module into its flash, then running". With more than one MIDI device, add `--port NAME`. A deploy over a
   module that already ran since power-on restarts the FM-1 by itself first (fm1-dock a0551f4); the sweep starts
   after that restart.
3. The FM-1's screen shows `FM1-8P CPU` and the sweep starts by itself. If it doesn't show, hold **HOME** and pick
   `FM1-8P CPU` (README.md:54-55: "hold HOME on the FM-1, pick a synth and play").

If the deploy is refused (an ABI or room error), go to route B.

## 4. Run the test and read the screen

Turn Bluetooth off (OPTIONS > BLUETOOTH) before a CPU run. With it on, the radio's work lands in the same blocks
as ours: on 2026-11-10 it lifted the run-3 build's F from 72 % to 82 % and made the sweeps uneven. Since fm1-dock
1.1, Bluetooth is an add-on: without it the line says NOT ADDED, which is the same as off (fm1-dock README.md:104-106).
Set OPTIONS > EFFECT to OFF as well: an effect runs after our render, in the same block (fm1-dock README.md:316).

1. **Don't touch the FM-1.** The sweep starts by itself when the module starts; let that one run. (The module's
   controls, for later: PLAY sweeps again from 1; KNOB1 picks a step by hand, 1 to 8, U, then F, and stops the sweep.)
   If you did press PLAY or turn KNOB1 during the sweep, press PLAY once and start the 55 s again: the screen
   restarts, and the report in section 5 uses only the last sweep.
2. Wait **55 s**: 10 steps of 5 s, plus a little.
3. The screen has one row per step: `1` to `8`, then `U`, then `F`. Each row is the step's worst block, like
   `4   11.5 %`. The current step's row is white, the others gray. **Write down all 10 rows** once `F` has run its
   5 s.
4. Listen while it runs: a chord that gets richer for 40 s, then a fast-retriggered 8-voice unison note for 5 s, then
   a 4-note chord with the filter sweeping open and closing to a resonant tone, vibrato and chorus, its notes at
   different loudness. Clicks, dropouts or the sine taking
   over mean an overrun: note at which step.

## 5. Pull the numbers off the FM-1

With the FM-1 still on USB:

```sh
cd "$DOCK"
uv run --with python-rtmidi tools/dock.py logs      > "$RUN/fm1-8p-logs.txt"
uv run --with python-rtmidi tools/dock.py modules   > "$RUN/fm1-8p-modules.txt"
uv run --with python-rtmidi tools/dock.py info      > "$RUN/fm1-8p-info.txt"
cd "$FM18P"
FM1_BUILD_LIB=1 sh -c '. tools/fm1-build.sh; emu_report "$0"' "$RUN/fm1-8p-logs.txt" | tee "$RUN/report.md"
```

- **logs**: the host's log ring. Our module writes one line per step it held in full:
  `fm1-8p voices/worst permille 00040073`, where the hex value is `count << 16 | permille`
  (`00040073`: 4 voices, 0x73 = 115 per mille = 11.5 %). Count 9 is U, count 10 is F. The last command above turns the lines
  into `$RUN/report.md`, a table with one row per step. It uses only the last sweep in the log (from its last count-1
  line on), so a sweep restarted with PLAY doesn't give duplicate rows; it fails and names any step that's
  missing. Use its rows for the "log" column in section 8.
- **modules**: fm1-dock's own measure of the whole render, from tools/dock.py's `modules` command: "render worst N %
  of a block, N overruns", and the second core's line if it runs.
- **info**: the build, the board, the chips, the free flash and RAM, "as OPTIONS > ABOUT shows them"
  (tools/dock.py:19-20).

## 6. Route B (only if route A fails): the solo firmware

`fm1-8p-cpu.fwsc` replaces the whole firmware with fm1-dock's host plus only our module, identity `FM-1_948`. It keeps
fm1-dock's safety nets (section 2).

```sh
cd "$DOCK"
uv run --with mido --with python-rtmidi tools/fm1_install.py /path/to/fm1-8p-cpu.fwsc   # asks before it writes
```

It restarts into the test. Then run sections 4 and 5 the same way. Afterwards, go back with the Firmware Hub
(section 2) or reinstall fm1-dock 1.1.3.

## 7. Back to stock

When the numbers are in: open the [Firmware Hub](https://fm1.designburgapps.com) in Chrome or Edge with the FM-1 on
USB and install the official firmware. If the FM-1 doesn't connect, switch it on holding **OCT-** (USB rescue) and
try again.

## 8. Results to paste into #13

```markdown
### FM-1 CPU test, device run

- Date:
- Stock firmware before (fm1_install.py --info, version shown):
- Route: A (.dock in fm1-dock 1.1.3) / B (.fwsc FM-1_948)
- fm1-8p commit (CI run or `git rev-parse --short HEAD`):
- Top line during the run: 2CPU / 1CPU
- Bluetooth: off or NOT ADDED (OPTIONS > BLUETOOTH)
- Effect: OFF (OPTIONS > EFFECT)

| step | screen (worst %) | log (per mille) | fm1-emu strict (%) | device / emu |
| --- | --- | --- | --- | --- |
| 1 | | | 4.1 | |
| 2 | | | 4.2 | |
| 3 | | | 5.6 | |
| 4 | | | 7.1 | |
| 5 | | | 8.5 | |
| 6 | | | 10.0 | |
| 7 | | | 11.4 | |
| 8 | | | 12.9 | |
| U (unison burst) | | | 21.4 | |
| F (full patch) | | | 37.7 | |

- `dock.py modules`: render worst __ % of a block, __ overruns
- Heard any clicks, dropouts or the sine taking over? At which step?
- Logs attached (from `$RUN`): fm1-8p-logs.txt, fm1-8p-modules.txt, report.md, stock-info.txt (fm1-8p-info.txt
  if it worked)
```

The emu column is from fm1-emu `5c6ed85` in strict mode with the engine at `54dd680`, with row F playing the full
patch on 4 voices (#269; before it, F played 6). If the engine has changed since, rerun `tools/fm1-build.sh emu` and use its `build/fm1/emu-report.md`.

## Results (#13)

The runs posted in #13, all on the same FM-1 with fm1-dock 0.8 (FM-1_921), route A. Each figure is the worst
render time in a 256-frame block, as % of the block. Step F is the full patch: 6 voices in runs 2-6 (with the
filter, #57), 8 voices with no filter in run 1.

| run | fm1-8p | Bluetooth | 1v | 8v | U | F | device / emu |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | c04f731 | off | 5.8 | 31.7 | 38.3 | 70.7 (8v, no filter) | 1.13-1.17 |
| 2 | 7af3bd1 (#57) | off | - | 31.6 | 38.3 | 86.5 | 1.12 |
| 3 | 9b4b979 (#66, -O2) | off | 5.2 | 27.3 | 33.2 | 72.2 | 1.13 |
| 5 | 3b5da6e | off | 5.6 | 27.5 | 33.5 | 66.6 | 1.127 |
| 6 | 6754821 (#82) | off | 5.3 | 24.8 | 30.8 | 64.4 | 1.14 |

- 0 overruns in every run.
- Run 4 measured with Bluetooth on, which adds about 10 points to the worst block and varies from sweep to
  sweep: the C66 control read 82.0 % F with it on, 71.9 % with it off. CPU runs are made with Bluetooth off
  (section 4).
- fm1-emu in strict mode reads low by a steady factor, about 1.13 (1.12-1.17), so the emulator's rows predict
  the device. The 1-voice row carries the fixed cost and reads up to 1.38.
- Run 1 per step (per mille, 1 to 8 voices): 58, 88, 126, 164, 202, 240, 279, 317.
- Run 3 per step: 52, 77, 109, 142, 175, 207, 240, 273.
- **The voice count:** 4 voices, final (Eric, 2026-11-15). Step F at 6 voices reached 64.4 % on the device
  (run 6), under the 70 % goal from #34; the device has played 4 since, and Eric decided 4 is fine. 6 voices
  are not being pursued.
