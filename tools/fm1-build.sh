#!/bin/sh
# fm1-build.sh - build fm1-8p's FM-1 firmware (the synth and the CPU test) from pinned, verified inputs.
#
# Copyright (C) 2026 fm1-8p contributors. GPL-3.0-or-later.
#
# usage: tools/fm1-build.sh COMMAND
#   fetch      download fm1-dock, the JieLi toolchain and the AC79 SDK files into $FM1_DEPS
#              (default build/fm1-deps) and check each against firmware/pins.env; each download
#              is tried up to 5 times, the waits doubling from 2 s (FM1_FETCH_TRIES, FM1_FETCH_BACKOFF)
#   fetch-emu  the same for fm1-emu (emu, emu-play, emu-save and emu-pattern fetch it themselves when missing)
#   build      the synth (FM1-8P) and the CPU test, each as a .dock (USB deploy) and a solo .fwsc,
#              (FM1_DEBUG=1: the debug variant, with timing in the log; FM1_THEME=night: Night Panel)
#              into build/fm1/
#   release V  build with the synth's version V (X.Y, X.Y.Z or X.Y-suffix, one digit each), then its .fwsc
#              and .dock alone in build/release/ (fm1-8p-V.fwsc, fm1_8p-V.dock): the packages the Firmware
#              Hub's workflow attests and publishes on a tag vV (.github/workflows/release.yml, #356)
#   canaries   each module in firmware/canary/ breaks an fm1-dock safety rule; its build must fail
#   emu        run the CPU test in fm1-emu's strict timing mode; worst load per voice count
#              into build/fm1/emu-report.md (report only)
#   emu-ui     the same, with FM1-8P's VCF page redrawing every frame (firmware/fm1_8p_cpu_ui): the
#              UI-active rows (build/fm1/emu-ui-report.md)
#   emu-seq    the same, with step F played by a running sequencer (firmware/fm1_8p_cpu_seq, #36): a
#              6-note chord every step on the device's voices, 300 BPM (build/fm1/emu-seq-report.md)
#   emu-play   play a scripted note sequence (keys and MIDI) into build/fm1/fm1-8p.fwsc (built if
#              missing) in fm1-emu's strict timing
#              mode; fails on an overrun (build/fm1/emu-play-report.md)
#   emu-save   #48: a chord held, SAVE tapped twice, released; fails unless the one flash write lands
#              after the release in silence, with no gap while held (build/fm1/emu-save-report.md)
#   emu-pattern #468: an 8-step pattern written with the panel keys (REC), played for 3 loops and
#              stopped; fails unless each step sounds on time at its pitch, the rest is silent and the
#              tie holds (build/fm1/emu-pattern-report.md)
#   all        fetch, build, canaries
#
# Already have the inputs? Point at them; they are checked all the same:
#   JIELI_TOOLCHAIN (its directory must be the pinned version), AC79_SDK (a checkout),
#   FM1_DOCK (a clone at the pinned commit), PYTHON (needs Pillow), FM1_LIVE (the pinned fm1-live
#   build; FM1_EMU_UNPINNED=1 takes another, marked in the report). fetch never changes these.
#   FM1_NM: an nm for the module symbol check where the toolchain's (a Linux binary) can't run: on
#   macOS, FM1_NM=nm (its llvm-nm reads the module's ELF).
# Downloads need curl, git, tar and xz.

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# verify_sha256 FILE SHA: fail unless FILE exists and hashes to SHA.
verify_sha256() {
    [ -f "$1" ] || { echo "fm1-build: $1: missing" >&2; return 1; }
    got=$(sha256 "$1")
    [ "$got" = "$2" ] || { echo "fm1-build: $1: sha256 $got, pinned $2" >&2; return 1; }
}

# verify_toolchain_dir PATH DIRNAME: fail unless PATH (after links) is the pinned toolchain directory.
verify_toolchain_dir() {
    real=$(cd "$1" 2>/dev/null && pwd -P) || { echo "fm1-build: no toolchain at $1" >&2; return 1; }
    [ "$(basename "$real")" = "$2" ] ||
        { echo "fm1-build: toolchain $(basename "$real"), pinned $2" >&2; return 1; }
}

# abspath PATH: PATH with its directory resolved (links, ..), for a file or a directory.
abspath() {
    if [ -d "$1" ]; then
        (cd "$1" && pwd -P)
    else
        echo "$(cd "$(dirname "$1")" && pwd -P)/$(basename "$1")"
    fi
}

# stage_module SRC DEST ENGINE_DIR: a copy of module SRC's module.cfg in DEST with every path absolute
# (sources, includes and the file of each `cflags FILE =`),
# its own .c files added, @ENGINE_SOURCES@ replaced by every ENGINE_DIR/*.c and @ENGINE@ by ENGINE_DIR.
# So a new engine file is built with no firmware edit.
stage_module() {
    src=$(abspath "$1") eng=$(abspath "$3")
    dbg=; [ "${FM1_DEBUG:-}" = 1 ] && dbg=" -DFM1_DEBUG"   # only 1 is the debug build (0 is not)
    [ "${FM1_THEME:-}" = night ] && dbg="$dbg -DFM1_THEME_NIGHT"   # a Night Panel preview (the default: Membrane)
    mkdir -p "$2" || return 1
    rm -f "$2"/module.cfg
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            sources\ =*|includes\ =*)
                key=${line%% =*} out=
                [ "$key" = sources ] && for f in "$src"/*.c; do [ -f "$f" ] && out="$out $f"; done
                for tok in ${line#*=}; do
                    case "$tok" in
                        @ENGINE_SOURCES@) for f in "$eng"/*.c; do out="$out $f"; done ;;
                        @ENGINE@) out="$out $eng" ;;
                        /*) out="$out $tok" ;;
                        *) out="$out $(abspath "$src/$tok")" ;;
                    esac
                done
                echo "$key =$out" ;;
            cflags*=*)                          # as hbmod reads it: split at the first '=', words of the key
                set -f; val=$(echo ${line#*=}); set -- ${line%%=*}; set +f    # (no globbing: flags may hold *)
                if [ "$#" -ge 2 ] && [ "$1" = cflags ]; then   # `cflags FILE =`: FILE relative to the module
                    file=$2
                    case "$file" in /*) ;; *) file=$(abspath "$src/$file") ;; esac
                    echo "cflags $file = $val$dbg"
                else
                    echo "$line$dbg"      # (FM1_DEBUG=1: the timing logs)
                fi ;;
            *) echo "$line" ;;
        esac
    done <"$1/module.cfg" >"$2/module.cfg"
}

# emu_report LOG: the CPU test's log lines (count << 16 | worst permille) as a Markdown table, plus
# fm1-dock's own render meter. Fails if no voice count was logged.
# burst_count: the unison burst's count, CT_BURST (FM_MAX_VOICES + 1), read from the sources (run from
# the repo root when sourced).
burst_count() {
    echo $(( $(sed -n 's/^#define FM_MAX_VOICES \([0-9]*\).*/\1/p' "${ROOT:-.}/engine/fm1_8p.h") + 1 ))
}

# full_count: the full patch's count, CT_FULL (CT_BURST + 1): the sweep's last step, so also the number
# of steps.
full_count() {
    echo $(( $(burst_count) + 1 ))
}

# emu_window_ms HOLD: how long fm1-emu runs the CPU test: every step (1..8, U and F) held HOLD blocks
# of 256 frames at 44.1 kHz, plus 2 s for boot and the last log line.
emu_window_ms() {
    echo $(( $(full_count) * $1 * 256 * 1000 / 44100 + 2000 ))
}

emu_report() {
    burst=$(burst_count) full=$(full_count)
    all=$(sed -n 's/.*fm1-8p voices\/worst permille \([0-9a-fA-F]\{8\}\).*/\1/p' "$1")
    [ -n "$all" ] || { echo "fm1-build: no voice counts in $1" >&2; return 1; }
    rows=                                        # the last sweep only: from its last count-1 line on
    for h in $all; do
        [ $((0x$h >> 16)) = 1 ] && rows=
        rows="$rows $h"
    done
    echo "| voices | worst permille | of a 256-frame block |"
    echo "| --- | --- | --- |"
    counts=
    for v in $(seq 1 "$full"); do
        last=
        for h in $rows; do [ $((0x$h >> 16)) = "$v" ] && last=$h; done
        [ -n "$last" ] || continue
        counts="$counts $v "
        pm=$((0x$last & 0xFFFF)) label=$v
        [ "$v" = "$burst" ] && label="U (unison burst)"
        [ "$v" = "$full" ] && label="F (full patch)"
        echo "| $label | $pm | $((pm / 10)).$((pm % 10)) % |"
    done
    echo
    grep 'render: last' "$1" || true
    grep 'fm1-8p ERROR' "$1" || true             # a step that failed to start: not timed
    missing=
    for v in $(seq 1 "$full"); do
        case "$counts" in
            *" $v "*) ;;
            *) if [ "$v" = "$burst" ]; then missing="$missing U"
               elif [ "$v" = "$full" ]; then missing="$missing F"
               else missing="$missing $v"; fi ;;
        esac
    done
    if [ -n "$missing" ]; then
        echo
        echo "**Missing voice counts:$missing** (the run ended early, or the sweep didn't reach them)"
        return 1
    fi
}

# emu_play_report LOG: the playable module's run in fm1-emu: fm1-dock's render meter. Fails on any
# overrun (a block that took longer than real time).
emu_play_report() {
    grep 'render: last' "$1" ||
        { echo "**No render meter in the log (no \"render: last\"): the run ended before the host's stats.**"; return 1; }
    grep -q 'fm1-8p: ready' "$1" || { echo "**The module never started (no \"fm1-8p: ready\").**"; return 1; }
    ! grep 'too slow: stopped' "$1" || { echo "**The host stopped the module: too slow.**"; return 1; }
    grep -q 'render: last.*, 0 overruns' "$1" || { echo "**Overruns: the module fell behind real time.**"; return 1; }
}

# check_module_symbols DIR: the module hbmod linked in DIR (module_02200000.elf) takes nothing from the
# toolchain's libraries ($JIELI_TOOLCHAIN/pi32v2/lib/lib*.a) but allowed helpers: no soft-float, libm
# or heap. It reads the linked image, not DIR's objects: hbmod never cleans DIR, so an object from an
# older build may sit there. It runs the toolchain's own nm, or FM1_NM: a host its Linux nm can't run on
# (macOS: its own llvm-nm reads these ELF files) names another.
check_module_symbols() {
    (
        tmp=$(mktemp -d) || exit 1
        trap 'rm -rf "$tmp"' EXIT
        nm=${FM1_NM:-$JIELI_TOOLCHAIN/pi32v2/bin/nm}
        "$nm" "$1/module_02200000.elf" >"$tmp/linked" && "$nm" "$JIELI_TOOLCHAIN"/pi32v2/lib/lib*.a >"$tmp/libs" ||
            exit 1
        awk 'NF == 3 { print $3 }' "$tmp/linked" | sort -u >"$tmp/linked.n"
        # (a library's global definitions: only those can be pulled into a link)
        awk 'NF == 3 && $2 ~ /^[A-TV-Z]$/ { print $3 }' "$tmp/libs" | sort -u >"$tmp/libs.n"
        # integer helpers (64-bit, division and bit counts) and memory helpers
        bad=$(comm -12 "$tmp/linked.n" "$tmp/libs.n" | grep -Ev \
            '^(__(u?(div|mod|divmod)|mul|ashl|ashr|lshr|cmp|ucmp|neg)(si|di)[234]|__(clz|ctz|popcount|bswap|ffs|parity)(si|di)2|memset|memcpy|memmove)$')
        [ -z "$bad" ] && exit 0
        echo "fm1-build: the module links in symbols outside the allowlist (soft-float, libm or heap?):" $bad >&2
        exit 1
    )
}

# FM_HOT_ENTRIES: the render's entry points engine/placement.h's FM_HOT puts in the module RAM text (#304);
# flash code reaches them through FM_FAR. A new FM_HOT entry point goes here.
FM_HOT_ENTRIES="fm_osc_pair_render fm_osc_pair_render_glide fm_osc_pair_next fm_filter_process fm_filter_block fm_chorus_process_block fm_out_block fm_out_mix_block"

# check_ram_text DIR: #304. The engine's per-sample render loops run from fm1-dock's module RAM text, where
# no flash-cache layout can slow them. It reads the linked image (DIR/module_02200000.elf), not the cflags:
# a module that links any of FM_HOT_ENTRIES must have every one inside its RAM text, so a module.cfg that
# drops or misspells FM_RAM_TEXT fails the build; and the RAM text stays within FM1_RAM_TEXT_BUDGET bytes
# (default 12288 of fm1-dock's 16384, the rest for growth). The toolchain's own nm reads it.
check_ram_text() {
    (
        nm=${FM1_NM:-$JIELI_TOOLCHAIN/pi32v2/bin/nm}
        syms=$("$nm" "$1/module_02200000.elf") || exit 1
        lo=$(echo "$syms" | awk '$3 == "_hb_rt_start" { print $1 }')
        hi=$(echo "$syms" | awk '$3 == "_hb_rt_end" { print $1 }')
        [ -n "$lo" ] && [ -n "$hi" ] || { echo "fm1-build: $1: no RAM text bounds in the module" >&2; exit 1; }
        size=$(( 0x$hi - 0x$lo ))
        budget=${FM1_RAM_TEXT_BUDGET:-12288}
        out=$(echo "$syms" | awk -v lo=$((0x$lo)) -v hi=$((0x$hi)) -v names="$FM_HOT_ENTRIES" '
            BEGIN { n = split(names, w, " "); for (i = 1; i <= n; i++) want[w[i]] = 1 }
            ($3 in want) {
                seen[$3] = 1; a = 0; h = "0123456789abcdef"; x = tolower($1)
                for (i = 1; i <= length(x); i++) a = a * 16 + index(h, substr(x, i, 1)) - 1
                if (a < lo || a >= hi) print $3 }
            END { k = 0; for (f in seen) k++
                  if (k) for (i = 1; i <= n; i++) if (!(w[i] in seen)) print w[i] " (missing)" }')
        [ -z "$out" ] || {
            echo "fm1-build: $1: render code outside its RAM text, so in the flash cache (#304; is FM_RAM_TEXT in its cflags?):" $out >&2
            exit 1; }
        [ "$size" -le "$budget" ] && exit 0
        echo "fm1-build: $1: RAM text $size B is over its budget, $budget B (FM1_RAM_TEXT_BUDGET; fm1-dock has 16384): move the least-hot FM_HOT code back to flash (#304)" >&2
        exit 1
    )
}

# canary_caught LOG EXPECT: the canary's build log shows the check named in EXPECT (a fixed string),
# so a canary that fails for another reason (a typo) doesn't count as caught.
canary_caught() {
    grep -qF "$(cat "$2")" "$1"
}

# retry CMD...: run CMD until it succeeds, FM1_FETCH_TRIES times at most (default 5), waiting
# FM1_FETCH_BACKOFF seconds (default 2) after the first failure and twice as long after each next.
# For downloads: CI's runners see "curl: (35) Connection reset", which curl's own --retry doesn't
# count as transient.
retry() {
    try=1
    while :; do
        "$@" && return 0
        [ "$try" -ge "${FM1_FETCH_TRIES:-5}" ] && { echo "fm1-build: gave up after $try tries: $*" >&2; return 1; }
        wait=$(( ${FM1_FETCH_BACKOFF:-2} << (try - 1) ))
        echo "fm1-build: try $try failed, again in ${wait} s: $*" >&2
        sleep "$wait"
        try=$((try + 1))
    done
}

fetch_fm1_dock() {
    if [ -n "${FM1_DOCK_USER:-}" ]; then        # the user's clone: check it, never change it
        [ "$(git -C "$FM1_DOCK" rev-parse HEAD 2>/dev/null)" = "$FM1_DOCK_SHA" ] && return 0
        echo "fm1-build: FM1_DOCK=$FM1_DOCK is not at fm1-dock $FM1_DOCK_SHA (left as it is)" >&2
        return 1
    fi
    # already at the pin (a cached clone): nothing to fetch
    [ "$(git -C "$FM1_DOCK" rev-parse HEAD 2>/dev/null)" = "$FM1_DOCK_SHA" ] && return 0
    if [ ! -d "$FM1_DOCK/.git" ]; then
        mkdir -p "$FM1_DOCK"
        git -C "$FM1_DOCK" init -q
        git -C "$FM1_DOCK" remote add origin "$FM1_DOCK_REPO"
    fi
    retry git -C "$FM1_DOCK" fetch -q --depth 1 origin "$FM1_DOCK_SHA" || return 1
    git -C "$FM1_DOCK" checkout -q --detach FETCH_HEAD
}

fetch_toolchain() {
    if [ -n "${JIELI_TOOLCHAIN_USER:-}" ]; then  # the user's toolchain: check it, never replace it
        verify_toolchain_dir "$JIELI_TOOLCHAIN" "$JIELI_TOOLCHAIN_DIR" && return 0
        echo "fm1-build: JIELI_TOOLCHAIN=$JIELI_TOOLCHAIN is not $JIELI_TOOLCHAIN_DIR; unset it to download the pinned one" >&2
        return 1
    fi
    verify_toolchain_dir "$JIELI_TOOLCHAIN" "$JIELI_TOOLCHAIN_DIR" 2>/dev/null && return 0
    d=$FM1_DEPS/jieli
    mkdir -p "$d" || return 1
    retry curl -fL -o "$d/toolchain.tar.xz" "$JIELI_TOOLCHAIN_URL" || return 1
    got=$(sha256 "$d/toolchain.tar.xz")
    if [ "$got" != "$JIELI_TOOLCHAIN_SHA256" ]; then     # the URL serves JieLi's latest, unversioned
        echo "fm1-build: JieLi published a new toolchain (got sha256 $got, pinned $JIELI_TOOLCHAIN_SHA256)." >&2
        echo "fm1-build: review it, then update JIELI_TOOLCHAIN_SHA256 and JIELI_TOOLCHAIN_DIR in firmware/pins.env" >&2
        rm -f "$d/toolchain.tar.xz"
        return 1
    fi
    tar -xJf "$d/toolchain.tar.xz" -C "$d"
    rm "$d/toolchain.tar.xz"
    ln -sfn "$JIELI_TOOLCHAIN_DIR" "$d/toolchain"
}

fetch_sdk() {
    rc=0
    for pin in $AC79_SDK_FILES; do
        rel=${pin%%:*} f=$AC79_SDK/cpu/wl82/tools/${pin%%:*}
        verify_sha256 "$f" "${pin#*:}" 2>/dev/null && continue
        if [ -n "${AC79_SDK_USER:-}" ]; then     # the user's SDK: check it, never write into it
            echo "fm1-build: AC79_SDK=$AC79_SDK: $rel is not the pinned file (left as it is)" >&2
            rc=1
            continue
        fi
        mkdir -p "$(dirname "$f")" || return 1
        retry curl -fsSL -o "$f.part" "$AC79_SDK_RAW/$AC79_SDK_COMMIT/cpu/wl82/tools/$rel" || return 1
        verify_sha256 "$f.part" "${pin#*:}" || { rm -f "$f.part"; return 1; }
        mv "$f.part" "$f"
    done
    return $rc
}

# fetch_emu: FM1_LIVE = a checked fm1-live: the pinned release (downloaded once, checked every time),
# or the user's FM1_LIVE, which must be that same build unless FM1_EMU_UNPINNED=1.
fetch_emu() {
    if [ -n "${FM1_LIVE:-}" ]; then
        verify_sha256 "$FM1_LIVE" "$FM1_LIVE_SHA256" 2>/dev/null && return 0
        if [ -n "${FM1_EMU_UNPINNED:-}" ]; then
            echo "fm1-build: FM1_LIVE=$FM1_LIVE is not the pinned fm1-live; used anyway (FM1_EMU_UNPINNED)" >&2
            return 0
        fi
        echo "fm1-build: FM1_LIVE=$FM1_LIVE is not the pinned fm1-live (set FM1_EMU_UNPINNED=1 to use it anyway)" >&2
        return 1
    fi
    d=$FM1_DEPS/fm1-emu
    if [ ! -f "$d/$FM1_EMU_DIR/fm1-live" ]; then
        mkdir -p "$d" || return 1
        retry curl -fL -o "$d/fm1-emu.tar.gz" "$FM1_EMU_URL" || return 1
        verify_sha256 "$d/fm1-emu.tar.gz" "$FM1_EMU_SHA256" || return 1
        tar -xzf "$d/fm1-emu.tar.gz" -C "$d" || return 1
        rm "$d/fm1-emu.tar.gz"
    fi
    verify_sha256 "$d/$FM1_EMU_DIR/fm1-live" "$FM1_LIVE_SHA256" || return 1
    FM1_LIVE=$d/$FM1_EMU_DIR/fm1-live
}

# Every pin, checked before anything is built.
check_inputs() {
    rc=0
    [ "$(git -C "$FM1_DOCK" rev-parse HEAD 2>/dev/null)" = "$FM1_DOCK_SHA" ] ||
        { echo "fm1-build: $FM1_DOCK is not fm1-dock $FM1_DOCK_SHA" >&2; rc=1; }
    verify_toolchain_dir "$JIELI_TOOLCHAIN" "$JIELI_TOOLCHAIN_DIR" || rc=1
    [ -x "$JIELI_TOOLCHAIN/pi32v2/bin/clang" ] || { echo "fm1-build: no clang in $JIELI_TOOLCHAIN" >&2; rc=1; }
    if [ -n "${FM1_NM:-}" ]; then
        [ -x "$FM1_NM" ] || command -v "$FM1_NM" >/dev/null 2>&1 || { echo "fm1-build: FM1_NM=$FM1_NM is not a program" >&2; rc=1; }
    else
        [ -x "$JIELI_TOOLCHAIN/pi32v2/bin/nm" ] || { echo "fm1-build: no nm in $JIELI_TOOLCHAIN" >&2; rc=1; }
    fi
    for pin in $AC79_SDK_FILES; do
        verify_sha256 "$AC79_SDK/cpu/wl82/tools/${pin%%:*}" "${pin#*:}" || rc=1
    done
    "$PYTHON" -c 'import PIL' 2>/dev/null || { echo "fm1-build: $PYTHON has no Pillow" >&2; rc=1; }
    return $rc
}

dock() {        # run one of fm1-dock's tools from its checkout
    tool=$1
    shift
    (cd "$FM1_DOCK" && JIELI_TOOLCHAIN=$JIELI_TOOLCHAIN AC79_SDK=$AC79_SDK "$PYTHON" "tools/$tool" "$@")
}

# build_module DIR NAME APP [VERSION]: firmware/DIR as a .dock (USB deploy) and a solo .fwsc NAME.fwsc, into $OUT.
# VERSION (a release's, release_version_ok) is fm1-dock's build.py --release: the module's APP_VER (boot log,
# OPTIONS > ABOUT); build.py then names the .fwsc NAME-VERSION.fwsc, copied to $OUT as NAME.fwsc all the same.
# Every step checks its own status: a caller's `||` turns `set -e` off in here, and a failed compile
# would otherwise leave the last build's ELF to pass the symbol check and its .dock to be copied.
build_module() {
    stage_module "$ROOT/firmware/$1" "$OUT/modules/$1" "$ROOT/engine" || return 1
    dock hbmod.py "$OUT/modules/$1" || return 1
    check_module_symbols "$FM1_DOCK/build/modules/$1" || return 1
    check_ram_text "$FM1_DOCK/build/modules/$1" || return 1
    dock build.py --modules "$OUT/modules/$1" --name "$2" --app-name "$3" --identity "$FM1_IDENTITY" \
        ${4:+--release "$4"} || return 1
    cp "$FM1_DOCK/build/modules/$1.dock" "$OUT/" || return 1
    cp "$FM1_DOCK/build/$2${4:+-$4}.fwsc" "$OUT/$2.fwsc" || return 1
    echo "fm1-build: $OUT/$1.dock $OUT/$2.fwsc ($FM1_IDENTITY)"
}

# build_firmware [VERSION]: every module; VERSION (a release's) goes to the synth only.
build_firmware() {
    check_inputs || return 1
    ulimit -n 8192 2>/dev/null || true         # the parallel compiles open many files
    mkdir -p "$OUT" || return 1
    build_module fm1_8p fm1-8p "FM1-8P" "${1:-}" || return 1    # the playable synth
    build_module fm1_8p_cpu fm1-8p-cpu "FM1-8P CPU" || return 1
    # the CPU rows' modules too (emu, emu-ui, emu-seq), so a source one of them lacks fails here and in CI,
    # not only when the gate runs (#236's ui row didn't link and the gate said only "ui: no report")
    build_module fm1_8p_cpu_quick fm1-8p-cpu-quick "FM1-8P CPU" || return 1
    build_module fm1_8p_cpu_ui fm1-8p-cpu-ui "FM1-8P CPU" || return 1
    build_module fm1_8p_cpu_seq fm1-8p-cpu-seq "FM1-8P CPU" || return 1
}

# release_version_ok V: V is a version fm1-dock's build.py --release takes: X.Y, X.Y.Z or X.Y-suffix,
# one digit each, the suffix letters and digits (a tag v0.1 gives 0.1).
release_version_ok() {
    case $1 in
        *'
'*) ;;                                      # two lines: grep would take each alone
        *) printf '%s\n' "$1" | grep -Eqx '[0-9]\.[0-9](\.[0-9])?(-[A-Za-z0-9]+)?' && return 0 ;;
    esac
    echo "fm1-build: release version '$1': use X.Y, X.Y.Z or X.Y-suffix, one digit each (tag vX.Y)" >&2
    return 1
}

# stage_release OUT REL VERSION: the packages a release publishes, the synth's .fwsc and .dock as `build`
# made them in OUT, alone in REL (emptied first) as fm1-8p-VERSION.fwsc and fm1_8p-VERSION.dock, so the
# Firmware Hub's workflow takes one glob, REL/* (#356). Never the CPU test's packages. Fails when either
# is missing, or with no VERSION.
stage_release() {
    [ -n "${3:-}" ] || { echo "fm1-build: stage_release: no version" >&2; return 1; }
    for f in fm1-8p.fwsc fm1_8p.dock; do
        [ -f "$1/$f" ] || { echo "fm1-build: no $1/$f: run build first" >&2; return 1; }
    done
    rm -rf "$2" && mkdir -p "$2" || return 1
    cp "$1/fm1-8p.fwsc" "$2/fm1-8p-$3.fwsc" && cp "$1/fm1_8p.dock" "$2/fm1_8p-$3.dock" || return 1
    echo "fm1-build: $2: fm1-8p-$3.fwsc fm1_8p-$3.dock (${FM1_IDENTITY:-})"
}

run_canaries() {
    check_inputs
    rc=0
    for c in "$ROOT"/firmware/canary/*/; do
        canary=$(basename "$c")
        log=$OUT/canary-$canary.log
        if dock hbmod.py "$c" >"$log" 2>&1 &&
            check_module_symbols "$FM1_DOCK/build/modules/$canary" >>"$log" 2>&1; then
            echo "fm1-build: canary $canary built: the check was NOT applied" >&2
            rc=1
        elif canary_caught "$log" "$c/expect"; then
            echo "fm1-build: canary $canary caught: $(cat "$c/expect")"
        else
            echo "fm1-build: canary $canary failed, but not with \"$(cat "$c/expect")\" ($log):" >&2
            tail -5 "$log" >&2
            rc=1
        fi
    done
    return $rc
}

# run_emu MODULE NAME: the CPU-test module firmware/MODULE (fm1_8p_cpu_quick, or fm1_8p_cpu_ui with a
# page drawing) in fm1-emu's strict timing, into $OUT/NAME.log and $OUT/NAME-report.md
run_emu() {
    mod=${1:-fm1_8p_cpu_quick} name=${2:-emu}
    fw=$(echo "$mod" | tr _ -)                # fm1-8p-cpu-quick, fm1-8p-cpu-ui
    check_inputs
    fetch_emu
    ulimit -n 8192 2>/dev/null || true
    stage_module "$ROOT/firmware/$mod" "$OUT/modules/$mod" "$ROOT/engine"
    dock build.py --modules "$OUT/modules/$mod" --name "$fw" \
        --app-name "FM1-8P CPU" --identity "$FM1_IDENTITY"
    check_module_symbols "$FM1_DOCK/build/modules/$mod" || return 1
    check_ram_text "$FM1_DOCK/build/modules/$mod" || return 1
    emu_rc=0      # (no pipefail in sh: the log goes to a file first, so a crash isn't hidden by tee)
    (cd "$FM1_DOCK" && FM1_STRICT=1 FM1_LIVE=$FM1_LIVE "$PYTHON" tools/dock.py emu \
        --fwsc "build/$fw.fwsc" --ms "${FM1_EMU_MS:-$(emu_window_ms "$(sed -n 's/.*-DCPU_HOLD_BLOCKS=\([0-9]*\)u.*/\1/p' "$ROOT/firmware/$mod/module.cfg")")}" --out "$OUT/$name") \
        >"$OUT/$name.log" 2>&1 || emu_rc=$?
    cat "$OUT/$name.log"
    report_rc=0
    emu_report "$OUT/$name.log" >"$OUT/$name-report.md" 2>&1 || report_rc=1
    if ! verify_sha256 "$FM1_LIVE" "$FM1_LIVE_SHA256" 2>/dev/null; then
        printf '\nNote: run with an unpinned fm1-live (%s).\n' "$FM1_LIVE" >>"$OUT/$name-report.md"
    fi
    if [ "$emu_rc" -ne 0 ]; then
        printf '\n**The emulator run failed (exit %s): the table is partial or empty.**\n' "$emu_rc" >>"$OUT/$name-report.md"
    fi
    cat "$OUT/$name-report.md"
    [ "$emu_rc" -eq 0 ] && [ "$report_rc" -eq 0 ]
}

# The note sequence fm1-emu plays into FM1-8P (dock.py's --keys: `ms:id` presses note key id - 14, 0 = F3;
# `ms:id^` lets it go; `ms:mHEX` is MIDI into the jack). Keys: a C major 7th chord (C4 E4 G4 B4) held 2 s.
# MIDI: the same chord with a full bend up and back, the sustain pedal over the note offs, then five
# notes on four voices (one stolen), on another channel. Then ENV opens the VCF page and a chord plays
# while KNOB2, KNOB1, KNOB3 and KNOB4 turn (the page redraws as the audio runs), and ENV again turns
# to page 5B. Last, with a chord held, PRESETS turns twice: the edits warn, then the next patch loads.
# KNOB2 edits it, and EDIT held 600 ms compares (KNOB3 turned meanwhile changes nothing) before the
# chord lets go.
EMU_PLAY_MS=9500
EMU_PLAY_KEYS="1000:21,1000:25,1000:28,1000:32,3000:21^,3000:25^,3000:28^,3000:32^,\
3500:m903c64,3500:m904050,3500:m904364,3500:m904740,3700:me07f7f,4000:me00040,4200:mb0407f,\
4300:m803c00,4300:m804000,4300:m804300,4300:m804700,4800:mb04000,\
5200:m93306e,5250:m933464,5300:m93375a,5350:m933b50,5400:m933e46,\
6500:m833000,6500:m833400,6500:m833700,6500:m833b00,6500:m833e00,\
6700:4,6750:4^,6800:21,6800:25,6800:28,7000:e3:3,7200:e2:-4,7300:e4:1,7400:e5:-2,7450:4,7500:4^,\
7600:21^,7600:25^,7600:28^,7650:21,7650:25,7700:e6:1,7900:e6:1,7950:e3:2,8000:6,8450:e4:1,8600:6^,\
8700:21^,8700:25^"

# run_emu_play: plays $OUT/fm1-8p.fwsc, the one `build` made (run `build` again after a change); it
# builds the synth first only when that file isn't there.
run_emu_play() {
    check_inputs || return 1
    fetch_emu || return 1
    ulimit -n 8192 2>/dev/null || true
    mkdir -p "$OUT" || return 1
    if [ ! -f "$OUT/fm1-8p.fwsc" ]; then
        build_module fm1_8p fm1-8p "FM1-8P" || return 1
    fi
    emu_rc=0
    (cd "$FM1_DOCK" && FM1_STRICT=1 FM1_LIVE=$FM1_LIVE "$PYTHON" tools/dock.py emu \
        --fwsc "$OUT/fm1-8p.fwsc" --ms "$EMU_PLAY_MS" --keys "$EMU_PLAY_KEYS" --out "$OUT/emu-play") \
        >"$OUT/emu-play.log" 2>&1 || emu_rc=$?
    cat "$OUT/emu-play.log"
    report_rc=0
    emu_play_report "$OUT/emu-play.log" >"$OUT/emu-play-report.md" 2>&1 || report_rc=1
    if ! verify_sha256 "$FM1_LIVE" "$FM1_LIVE_SHA256" 2>/dev/null; then
        printf '\nNote: run with an unpinned fm1-live (%s).\n' "$FM1_LIVE" >>"$OUT/emu-play-report.md"
    fi
    if [ "$emu_rc" -ne 0 ]; then
        printf '\n**The emulator run failed (exit %s).**\n' "$emu_rc" >>"$OUT/emu-play-report.md"
    fi
    cat "$OUT/emu-play-report.md"
    [ "$emu_rc" -eq 0 ] && [ "$report_rc" -eq 0 ]
}

# emu-save (#48): a chord from PRESS, SAVE opened and tapped again while it sounds (SAVE waits), let go
# at RELEASE; the run goes on long enough for SOUNDTRACK's tail to end and the write to happen.
EMU_SAVE_MS=16000 EMU_SAVE_PRESS=1500 EMU_SAVE_RELEASE=4000
EMU_SAVE_KEYS="1500:14,1500:18,1500:21,2000:9,2100:9^,2500:9,2600:9^,4000:14^,4000:18^,4000:21^"

# run_emu_save: plays $OUT/fm1-8p.fwsc (built when missing) on a fresh flash image, so the write is
# the first to slot 11, and checks it with tools/emu_save.py.
run_emu_save() {
    check_inputs || return 1
    fetch_emu || return 1
    ulimit -n 8192 2>/dev/null || true
    mkdir -p "$OUT" || return 1
    if [ ! -f "$OUT/fm1-8p.fwsc" ]; then
        build_module fm1_8p fm1-8p "FM1-8P" || return 1
    fi
    rm -f "$OUT/emu-save.flash"
    emu_rc=0
    (cd "$FM1_DOCK" && FM1_STRICT=1 FM1_LIVE=$FM1_LIVE "$PYTHON" tools/dock.py emu \
        --fwsc "$OUT/fm1-8p.fwsc" --ms "$EMU_SAVE_MS" --keys "$EMU_SAVE_KEYS" --flash "$OUT/emu-save.flash" \
        --out "$OUT/emu-save") >"$OUT/emu-save.log" 2>&1 || emu_rc=$?
    cat "$OUT/emu-save.log"
    report_rc=0
    "$PYTHON" "$ROOT/tools/emu_save.py" "$OUT/emu-save/log.txt" "$OUT/emu-save/audio.wav" \
        "$EMU_SAVE_PRESS" "$EMU_SAVE_RELEASE" >"$OUT/emu-save-report.md" 2>&1 || report_rc=1
    if ! verify_sha256 "$FM1_LIVE" "$FM1_LIVE_SHA256" 2>/dev/null; then
        printf '\nNote: run with an unpinned fm1-live (%s).\n' "$FM1_LIVE" >>"$OUT/emu-save-report.md"
    fi
    if [ "$emu_rc" -ne 0 ]; then
        printf '\n**The emulator run failed (exit %s).**\n' "$emu_rc" >>"$OUT/emu-save-report.md"
    fi
    cat "$OUT/emu-save-report.md"
    [ "$emu_rc" -eq 0 ] && [ "$report_rc" -eq 0 ]
}

# emu-pattern (#468): a SEL tap skips the boot screen (it takes the first knob or button and does
# nothing else with it, ui.c), then PRESETS turns 7 patches down, one click at a time (no fast turn),
# from SOUNDTRACK (the boot patch, play.c) to ORGAN 2: an attack and release of 1 ms, so each step's
# onset is sharp, and DCO-2 at level 0, so each note has one pitch (DCO-1 at 16', patches.c). SEQ
# opens SEQ view and KNOB2 (S1 LENGTH) turns the length from 16 to 8, then REC
# arms step record and the 8 steps are written, one press a step 400 ms apart from FIRST: C4, E4, the
# chord C4 E4 G4, a rest (SEL), G4, a tie (ENV), A4, C5 (keys 14 + k, k = 0 for F3). PLAY starts the
# pattern (and disarms REC) and stops it 3 loops later, at STOP. On a fresh flash image, so the pattern
# is the default: 120.0 BPM, a step a 16th, gate 50 %.
EMU_PATTERN_MS=10500 EMU_PATTERN_FIRST=2000 EMU_PATTERN_PLAY=6000 EMU_PATTERN_STOP=9100
EMU_PATTERN_KEYS="850:3,900:3^,1000:e6:-1,1030:e6:-1,1060:e6:-1,1090:e6:-1,1120:e6:-1,1150:e6:-1,1180:e6:-1,1250:11,1300:11^,\
1400:e3:-1,1430:e3:-1,1460:e3:-1,1490:e3:-1,1520:e3:-1,1550:e3:-1,1580:e3:-1,1610:e3:-1,1700:13,1750:13^,\
2000:21,2150:21^,2400:25,2550:25^,2800:21,2800:25,2800:28,2950:21^,2950:25^,2950:28^,\
3200:3,3250:3^,3600:28,3750:28^,4000:4,4050:4^,4400:30,4550:30^,4800:33,4950:33^,\
6000:12,6050:12^,9100:12,9150:12^"

# run_emu_pattern: plays $OUT/fm1-8p.fwsc (built when missing) on a fresh flash image and checks the
# loops with tools/emu_pattern.py.
run_emu_pattern() {
    check_inputs || return 1
    fetch_emu || return 1
    ulimit -n 8192 2>/dev/null || true
    mkdir -p "$OUT" || return 1
    if [ ! -f "$OUT/fm1-8p.fwsc" ]; then
        build_module fm1_8p fm1-8p "FM1-8P" || return 1
    fi
    rm -f "$OUT/emu-pattern.flash"
    emu_rc=0
    (cd "$FM1_DOCK" && FM1_STRICT=1 FM1_LIVE=$FM1_LIVE "$PYTHON" tools/dock.py emu \
        --fwsc "$OUT/fm1-8p.fwsc" --ms "$EMU_PATTERN_MS" --keys "$EMU_PATTERN_KEYS" \
        --flash "$OUT/emu-pattern.flash" --out "$OUT/emu-pattern") >"$OUT/emu-pattern.log" 2>&1 || emu_rc=$?
    cat "$OUT/emu-pattern.log"
    report_rc=0
    "$PYTHON" "$ROOT/tools/emu_pattern.py" "$OUT/emu-pattern/log.txt" "$OUT/emu-pattern/audio.wav" \
        "$EMU_PATTERN_FIRST" "$EMU_PATTERN_PLAY" "$EMU_PATTERN_STOP" >"$OUT/emu-pattern-report.md" 2>&1 || report_rc=1
    if ! verify_sha256 "$FM1_LIVE" "$FM1_LIVE_SHA256" 2>/dev/null; then
        printf '\nNote: run with an unpinned fm1-live (%s).\n' "$FM1_LIVE" >>"$OUT/emu-pattern-report.md"
    fi
    if [ "$emu_rc" -ne 0 ]; then
        printf '\n**The emulator run failed (exit %s).**\n' "$emu_rc" >>"$OUT/emu-pattern-report.md"
    fi
    cat "$OUT/emu-pattern-report.md"
    [ "$emu_rc" -eq 0 ] && [ "$report_rc" -eq 0 ]
}

[ -n "${FM1_BUILD_LIB:-}" ] && return 0       # sourced by tests/test_fm1_build.sh

set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/firmware/pins.env"
FM1_DOCK_USER=${FM1_DOCK:+1} AC79_SDK_USER=${AC79_SDK:+1} JIELI_TOOLCHAIN_USER=${JIELI_TOOLCHAIN:+1}
FM1_DEPS=${FM1_DEPS:-$ROOT/build/fm1-deps}
JIELI_TOOLCHAIN=${JIELI_TOOLCHAIN:-$FM1_DEPS/jieli/toolchain}
AC79_SDK=${AC79_SDK:-$FM1_DEPS/ac79-sdk}
FM1_DOCK=${FM1_DOCK:-$FM1_DEPS/fm1-dock}
PYTHON=${PYTHON:-python3}
OUT=$ROOT/build/fm1
mkdir -p "$OUT"

case "${1:-}" in
    fetch)    fetch_fm1_dock; fetch_toolchain; fetch_sdk; check_inputs ;;
    fetch-emu) fetch_emu ;;
    build)    build_firmware ;;
    release)  release_version_ok "${2:-}"; build_firmware "$2"; stage_release "$OUT" "$ROOT/build/release" "$2" ;;
    canaries) run_canaries ;;
    emu)      run_emu fm1_8p_cpu_quick emu ;;
    emu-ui)   run_emu fm1_8p_cpu_ui emu-ui ;;
    emu-seq)  run_emu fm1_8p_cpu_seq emu-seq ;;
    emu-play) run_emu_play ;;
    emu-save) run_emu_save ;;
    emu-pattern) run_emu_pattern ;;
    all)      fetch_fm1_dock; fetch_toolchain; fetch_sdk; build_firmware; run_canaries ;;
    *)        sed -n '2,/^$/s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
esac
