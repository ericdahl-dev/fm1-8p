# fm1-8p desktop build. Needs GNU make (macOS ships it as `make`) and a C99
# compiler (gcc or clang). No other dependencies.
#
#   make                    build the render tool, build/fm1-8p-render
#   make test               build and run the tests
#   make check-float-free   prove the engine (and the synth module's play.c) has no floating point or heap
#                           use, and that the check catches both
#   make check-fm1-build    test the FM-1 build script's pin and report checks
#   make check-patches      test the JX-8P patch converter and the param list (python3), the device's
#                           converter (firmware/jx8p.c) against it, and that
#                           firmware/patches.c, engine/params.c and engine/fm1_8p_params.h are what
#                           they generate (from data/jx8p-factory-1-32.syx and tools/params.py)
#   make generate           write those files again (after editing tools/params.py)
#   make check-runner       test tools/run-tests.sh (make test fails on an empty or silent test binary)
#                           and that a build killed partway leaves no empty output make would reuse
#   make check-site-js      test the project page's browser installer (site/installer.js, the vendored
#                           fm1-dock code it uses) with node --test; skipped when node is not installed,
#                           except under CI (CI set), where that fails
#   make check              test + check-runner + check-float-free + check-fm1-build + check-patches + check-site-js
#   make gate BASE=<commit> [HEAD=<commit>]
#                           the no-sound gate (tools/gate.sh): renders every gate clip on BASE and HEAD
#                           (default: the commit checked out) and fails if any differs; prints how many
#                           clips reach each engine function (GATE_COVERAGE=0 skips that). Either may be
#                           a source directory instead of a commit.
#   make check-gate         test the gate itself (renders: minutes, so not part of make check)
#   make check-gate-tree    only check-gate's first test, that its tree copies build (seconds; CI runs it)
#   make scorecard COMMIT=<commit> [BASE=<commit>]
#                           how close COMMIT's bank of tones (the factory bank by default) is to PG-8X
#                           (tools/scorecard.sh; tools/scorecard-banks.sh for a list of banks: needs
#                           SCORECARD_REF, the reference renders (default $FM1_REF/pg8x/scorecard/v5),
#                           and a Python with numpy and scipy);
#                           appends to a JSONL history and prints the worst 5 and the tones moved
#   make check-scorecard    test the scorecard (SCORECARD_PYTHON: a Python with numpy and scipy)
#
# The FM-1 firmware itself is built by tools/fm1-build.sh (see README).
#   make render-demo        render examples/demo.mid to build/demo.wav
#   make bench              time the engine per voice count, build/fm1-8p-bench
#   make bench-full         the same on the full patch (every modulation on)

CC      ?= cc
CFLAGS  ?= -O2 -g
# FM1_HANDOFF_TEST: host builds get the handoffs' test gaps (firmware/handoff_test.h); the device's never
STD     = -std=c99 -DFM1_HANDOFF_TEST
WARN    = -Wall -Wextra -Werror -pedantic -Wshadow -Wconversion -Wno-sign-conversion
BUILD   = build
# The Python tools neither read nor write __pycache__: -B writes no .pyc, and the prefix (never
# created, as nothing is written) keeps a stale .pyc beside the source from being read
# (tests/test_python_cache.sh).
PYTHON  = python3 -B -X pycache_prefix=$(CURDIR)/$(BUILD)/no-pycache

ENGINE_SRC = $(wildcard engine/*.c)
ENGINE_HDR = $(wildcard engine/*.h)
HOST_SRC   = host/wav.c host/smf.c host/render.c host/args.c host/pattern.c
BENCH_SRC  = host/bench.c
HOST_HDR   = $(wildcard host/*.h)
CANARIES   = $(wildcard tests/canary/*.c)
FW_SRC     = firmware/cpu_test.c firmware/dfont.c firmware/skyline.c firmware/play.c firmware/patch_now.c firmware/ui.c firmware/ui_map.c firmware/ui_settings.c firmware/seq.c firmware/seq_meter.c firmware/pattern_now.c firmware/pattern_store.c firmware/settings_store.c firmware/patches.c firmware/patch.c firmware/jx8p.c firmware/syx_import.c firmware/patch_store.c firmware/patch_codec.c firmware/slot_bank.c firmware/ui_save.c firmware/ui_seq.c firmware/text.c
FW_HDR     = firmware/cpu_test.h firmware/text.h firmware/play.h firmware/patch_now.h firmware/ui.h firmware/ui_params.h firmware/patches.h firmware/jx8p.h firmware/jx8p_tables.h firmware/syx_import.h firmware/patch_fields.h firmware/patch_store.h firmware/patch_codec.h firmware/slot_bank.h firmware/patch_store_tags.h firmware/seq.h firmware/seq_meter.h firmware/pattern_now.h firmware/handoff_test.h firmware/pattern_store.h firmware/settings_store.h firmware/ui_save.h firmware/ui_seq.h firmware/skyline.h docs/ui/mockups/skyline_art.h firmware/instrument.h

ENGINE_OBJ = $(ENGINE_SRC:%.c=$(BUILD)/%.o)
HOST_OBJ   = $(HOST_SRC:%.c=$(BUILD)/%.o)
BENCH_OBJ  = $(BENCH_SRC:%.c=$(BUILD)/%.o)
FW_OBJ     = $(FW_SRC:%.c=$(BUILD)/%.o)
# the instrument (firmware/instrument.c) calls its host's inst_host_* outputs: the tests define them
# (tests/test_instrument.c), the bench doesn't, so it is in the tests' link only
INST_SRC   = firmware/instrument.c
INST_OBJ   = $(INST_SRC:%.c=$(BUILD)/%.o)
RENDER     = $(BUILD)/fm1-8p-render
BENCH      = $(BUILD)/fm1-8p-bench

.PHONY: all bench bench-full test check check-float-free check-fm1-build check-runner check-patches check-font check-skyline check-draw-colors check-site-js generate ui-golden render-demo clean \
	gate check-gate check-gate-tree scorecard check-scorecard

all: $(RENDER) $(BENCH)

# Each compile and link writes $@.tmp, then renames it: a build killed partway (make too, as when
# the session running it dies) leaves no partial $@ that the next make would take as up to date.

$(BUILD)/%.o: %.c $(ENGINE_HDR) $(HOST_HDR) $(FW_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(STD) $(WARN) $(CFLAGS) -c $< -o $@.tmp && mv $@.tmp $@

$(RENDER): host/main.c $(ENGINE_OBJ) $(HOST_OBJ) $(BUILD)/firmware/seq.o $(BUILD)/firmware/seq_meter.o
	$(CC) $(STD) $(WARN) $(CFLAGS) host/main.c $(ENGINE_OBJ) $(HOST_OBJ) $(BUILD)/firmware/seq.o $(BUILD)/firmware/seq_meter.o -lm -o $@.tmp && mv $@.tmp $@

$(BENCH): host/bench_main.c $(ENGINE_OBJ) $(HOST_OBJ) $(BENCH_OBJ) $(FW_OBJ)
	$(CC) $(STD) $(WARN) $(CFLAGS) host/bench_main.c $(ENGINE_OBJ) $(HOST_OBJ) $(BENCH_OBJ) $(FW_OBJ) -lm -o $@.tmp && mv $@.tmp $@

bench: $(BENCH)
	./$(BENCH)

bench-full: $(BENCH)
	./$(BENCH) -w full

# Tests may use double and libm (never the engine itself).
$(BUILD)/run-tests: tests/test_main.c $(wildcard tests/*.h tests/test_*.c) tests/filter_oracle.c $(ENGINE_OBJ) $(HOST_OBJ) $(BENCH_OBJ) $(FW_OBJ) $(INST_OBJ)
	$(CC) $(STD) -Wall -Wextra -Werror -Wno-unused-function $(CFLAGS) \
		tests/test_main.c $(ENGINE_OBJ) $(HOST_OBJ) $(BENCH_OBJ) $(FW_OBJ) $(INST_OBJ) -lm -o $@.tmp && mv $@.tmp $@

# The screen's value text, pinned (#196): writes tests/ui_format_golden.h anew from the display code as
# it is now, and prints the golden's rows that moved. With BASE=<commit>, it also lists every value whose
# text differs from BASE's (tools/ui_golden_diff.sh), not only the golden's few readable rows. Not part
# of check: test_ui_format.c checks the committed golden.
include tests/ui_golden.mk

ui-golden: $(BUILD)/ui-golden
	./$(BUILD)/ui-golden > $(BUILD)/ui_format_golden.h.tmp
	@if cmp -s tests/ui_format_golden.h $(BUILD)/ui_format_golden.h.tmp; then \
		echo "ui-golden: no change"; \
	else \
		echo "ui-golden: the golden's rows that moved (- before, + now):"; \
		diff -U0 tests/ui_format_golden.h $(BUILD)/ui_format_golden.h.tmp | grep '^[-+] ' || true; \
	fi
	mv $(BUILD)/ui_format_golden.h.tmp tests/ui_format_golden.h
	@if [ -n "$(BASE)" ]; then sh tools/ui_golden_diff.sh "$(BASE)"; fi

# Through tools/run-tests.sh: an empty binary, or one that reports no tests, fails.
test: $(BUILD)/run-tests
	sh tools/run-tests.sh ./$(BUILD)/run-tests

# The engine must pass; each canary (a float or heap use added to the
# engine sources) must make the same check fail with a finding (exit 1:
# exit 2 is a tool that failed, which catches nothing, #335). check-play links firmware/instrument.c
# with tests/check/inst_host_stub.c, a host that defines the outputs it calls and does nothing.
check-float-free:
	sh tests/test_check_engine.sh
	CC="$(CC)" sh tools/check-engine.sh $(BUILD)/check-engine $(ENGINE_SRC)
	CC="$(CC)" sh tools/check-engine.sh $(BUILD)/check-play $(ENGINE_SRC) firmware/play.c firmware/patch_now.c firmware/ui.c firmware/text.c firmware/ui_map.c firmware/ui_settings.c firmware/seq.c firmware/seq_meter.c firmware/pattern_now.c firmware/pattern_store.c firmware/settings_store.c firmware/patches.c firmware/patch.c firmware/patch_store.c firmware/patch_codec.c firmware/slot_bank.c firmware/jx8p.c firmware/syx_import.c firmware/dfont.c firmware/ui_save.c firmware/ui_seq.c firmware/instrument.c tests/check/inst_host_stub.c
	@for c in $(CANARIES); do \
		CC="$(CC)" sh tools/check-engine.sh $(BUILD)/check-canary \
			$(ENGINE_SRC) $$c >/dev/null 2>&1; r=$$?; \
		if [ $$r -ne 1 ]; then \
			echo "check-float-free: canary $$c was NOT caught (exit $$r)" >&2; exit 1; \
		fi; \
		echo "check-float-free: canary $$c caught as expected"; \
	done

check-fm1-build:
	sh tests/test_fm1_build.sh

check-runner:
	CC="$(CC)" sh tests/test_patch_codec.sh
	sh tests/test_run_tests.sh
	sh tests/test_build_outputs.sh
	sh tests/test_ci_scope.sh
	sh tests/test_check_site_js.sh
	sh tests/test_scorecard_banks.sh

# the files tools/params.py makes (engine/fm1_8p_params.h, engine/params.c) and firmware/patches.c
generate:
	$(PYTHON) tools/jx8p.py gen

check-patches:
	PYTHON="$(PYTHON)" sh tests/test_python_cache.sh
	sh tests/test_python_without_numpy.sh
	$(PYTHON) -m unittest discover -s tests -p 'test_*.py'
	PYTHON="$(PYTHON)" CC="$(CC)" sh tests/test_jx8p_parity.sh $(BUILD)/jx8p-parity

# the display font: generated by render.py, unedited, within its flash budget (#55)
check-font:
	PYTHON="$(PYTHON)" sh tests/test_display_font.sh

# the skyline art: docs/ui/mockups/skyline_art.h is skyline.py --table's, unedited
check-skyline:
	PYTHON="$(PYTHON)" sh tests/test_skyline_art.sh

# the screen draws only in its theme's colors (#54)
check-draw-colors:
	sh tests/test_draw_colors.sh

# the project page's browser installer (#356): node is optional on a desktop, required under CI (CI set)
check-site-js:
	@if command -v node >/dev/null 2>&1; then \
		node --test tests/js/*.test.mjs; \
	elif [ -n "$$CI" ]; then \
		echo "check-site-js: node not found, and CI is set: the installer's tests must run" >&2; exit 1; \
	else \
		echo "check-site-js: node not found, skipped (CI runs it)"; \
	fi

check: test check-runner check-float-free check-fm1-build check-patches check-font check-skyline check-draw-colors check-site-js

gate:
	@test -n "$(BASE)" || { echo "usage: make gate BASE=<commit> [HEAD=<commit>]" >&2; exit 2; }
	GATE_COVERAGE="$(GATE_COVERAGE)" PYTHON="$(PYTHON)" sh tools/gate.sh "$(BASE)" $(if $(HEAD),"$(HEAD)")

check-gate:
	sh tests/test_gate.sh

check-gate-tree:
	GATE_TREE_ONLY=1 sh tests/test_gate.sh

scorecard:
	@test -n "$(COMMIT)" || { echo "usage: make scorecard COMMIT=<commit> [BASE=<commit>]" >&2; exit 2; }
	sh tools/scorecard.sh "$(COMMIT)" $(if $(BASE),"$(BASE)")

check-scorecard:
	$(if $(SCORECARD_PYTHON),$(SCORECARD_PYTHON),python3) -B -m unittest tests/test_scorecard.py

render-demo: $(RENDER)
	./$(RENDER) examples/demo.mid $(BUILD)/demo.wav

clean:
	rm -rf $(BUILD)
