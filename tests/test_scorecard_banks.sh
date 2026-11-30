#!/bin/sh
# Tests for tools/scorecard-banks.sh, which scores one commit on every bank of a list, back to back, with
# this tree's tools/scorecard.sh (one ruler). A stub scorecard stands in: nothing is rendered or scored.
# usage: sh tests/test_scorecard_banks.sh       (run from the repo root)
set -u
mkdir -p build && T=$(mktemp -d "$PWD/build/test-scorecard-banks.XXXXXX")
trap 'rm -rf "$T"' EXIT
run=0 failed=0
ok()   { run=$((run + 1)); echo "ok     $1"; }
fail() { run=$((run + 1)); failed=$((failed + 1)); echo "not ok $1"; }
keep()        { [ -f "$T/out" ] && mv "$T/out" "$T/out.last"; return 0; }
expect_ok()   { t_name=$1; shift; keep; if "$@" >"$T/out" 2>&1; then ok "$t_name"; else fail "$t_name"; cat "$T/out"; fi; }
expect_fail() { t_name=$1; shift; keep; if "$@" >"$T/out" 2>&1; then fail "$t_name"; cat "$T/out"; else ok "$t_name"; fi; }

# The stub logs each call (its arguments and the bank settings it was given) and exits with the status
# named for its bank in $T/fail-<name>, else 0.
cat >"$T/stub.sh" <<'EOF'
#!/bin/sh
name=${SCORECARD_BANK_NAME:-factory}
printf 'args=%s ref=%s bank=%s name=%s%s\n' "$*" "${SCORECARD_REF:-}" "${SCORECARD_BANK:-}" \
    "${SCORECARD_BANK_NAME:-}" "${SCORECARD_TONES:+ tones=$SCORECARD_TONES}" >>"$STUB_LOG"
[ -f "$STUB_DIR/fail-$name" ] && exit "$(cat "$STUB_DIR/fail-$name")"
exit 0
EOF
export STUB_LOG="$T/log" STUB_DIR="$T" SCORECARD_SH="$T/stub.sh"

# A bank list: one bank a line, tab-separated: a name, its reference folder and, for a user bank, its .syx
# (a path may hold spaces). The line without a .syx is the factory bank.
tab=$(printf '\t')
cat >"$T/banks" <<EOF
factory${tab}$T/ref factory
user1${tab}$T/ref one${tab}$T/bank one.syx
user2${tab}$T/ref two${tab}$T/bank two.syx
EOF

: >"$T/log"
expect_ok "every bank is scored in the list's order" sh tools/scorecard-banks.sh "$T/banks" abc1234 def5678
cat >"$T/want" <<EOF
args=abc1234 def5678 ref=$T/ref factory bank= name=
args=abc1234 def5678 ref=$T/ref one bank=$T/bank one.syx name=user1
args=abc1234 def5678 ref=$T/ref two bank=$T/bank two.syx name=user2
EOF
expect_ok "each with its own reference, and a user bank with its .syx and name" cmp "$T/want" "$T/log"

: >"$T/log"; echo 3 >"$T/fail-user1"
sh tools/scorecard-banks.sh "$T/banks" abc1234 >"$T/run" 2>&1; got=$?
if [ "$got" -eq 3 ]; then ok "a failing bank stops the run with its status"; else fail "a failing bank stops the run with its status (got $got)"; fi
expect_ok "and the banks after it are not scored" test "$(($(wc -l <"$T/log")))" -eq 2
expect_ok "and the run says which bank failed" grep -q "bank user1 failed" "$T/run"
rm -f "$T/fail-user1"

# A fixed subset of a user bank's tones (SCORECARD_SUBSET, a file kept outside this repo): lines of a bank's
# name and its tone numbers. A bank it names is scored on those tones only; a line naming no bank of the list
# (such as a note of how the subset was picked) is passed over.
printf '# how the subset was picked\nseed 12345\nuser2 2 5\n' >"$T/subset"
: >"$T/log"
expect_ok "a run with a subset file" env SCORECARD_SUBSET="$T/subset" sh tools/scorecard-banks.sh "$T/banks" abc1234
cat >"$T/want" <<EOF
args=abc1234 ref=$T/ref factory bank= name=
args=abc1234 ref=$T/ref one bank=$T/bank one.syx name=user1
args=abc1234 ref=$T/ref two bank=$T/bank two.syx name=user2 tones=2 5
EOF
expect_ok "scores the bank it names on its tones, and the rest in full" cmp "$T/want" "$T/log"

: >"$T/log"
sh -c 'SCORECARD_SUBSET="$1/no-subset" sh tools/scorecard-banks.sh "$1/banks" abc1234' _ "$T" >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a subset file that can't be read stops before scoring (exit 2)"; else fail "a subset file that can't be read stops before scoring (exit 2, got $got)"; fi
expect_ok "and scores nothing, not every bank in full" test ! -s "$T/log"

# A user bank left in the caller's environment must not turn the factory line into that bank.
: >"$T/log"
expect_ok "a run with SCORECARD_BANK set in the environment" \
    env SCORECARD_BANK="$T/stray.syx" SCORECARD_BANK_NAME=stray sh tools/scorecard-banks.sh "$T/banks" abc1234
expect_ok "still scores the factory line as the factory bank" \
    grep -qx "args=abc1234 ref=$T/ref factory bank= name=" "$T/log"

# A scorecard that reads its standard input must not eat the rest of the list.
: >"$T/log"
printf '#!/bin/sh\ncat >/dev/null\nexec sh "%s" "$@"\n' "$T/stub.sh" >"$T/reader.sh"
expect_ok "a run whose scorecard reads stdin" env SCORECARD_SH="$T/reader.sh" sh tools/scorecard-banks.sh "$T/banks" abc1234
expect_ok "still scores every bank" test "$(($(wc -l <"$T/log")))" -eq 3

# Comment lines (#) and blank lines are skipped.
: >"$T/log"
{ echo "# the banks, factory first"; echo; cat "$T/banks"; echo; } >"$T/banks-commented"
expect_ok "a list with comments and blank lines" sh tools/scorecard-banks.sh "$T/banks-commented" abc1234
expect_ok "scores just its banks" test "$(($(wc -l <"$T/log")))" -eq 3

# No list, or one that can't be read: a usage error, and nothing scored.
: >"$T/log"
sh tools/scorecard-banks.sh "$T/banks" >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a list without a commit is a usage error (exit 2)"; else fail "a list without a commit is a usage error (exit 2, got $got)"; fi
expect_ok "that says how to call it" grep -q "usage: tools/scorecard-banks.sh LIST COMMIT" "$T/run"
sh tools/scorecard-banks.sh "$T/none" abc1234 >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a list that can't be read stops before scoring (exit 2)"; else fail "a list that can't be read stops before scoring (exit 2, got $got)"; fi
expect_ok "and scores nothing" test ! -s "$T/log"
printf '# nothing yet\n\n' >"$T/empty"
sh tools/scorecard-banks.sh "$T/empty" abc1234 >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a list with no banks is an error (exit 2), not a run of none"; else fail "a list with no banks is an error (exit 2, got $got)"; fi
printf 'user2\n' >"$T/subset-empty"
: >"$T/log"
sh -c 'SCORECARD_SUBSET="$1/subset-empty" sh tools/scorecard-banks.sh "$1/banks" abc1234' _ "$T" >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a subset line naming a bank with no tones is an error (exit 2)"; else fail "a subset line naming a bank with no tones is an error (exit 2, got $got)"; fi
expect_ok "and that bank is not scored in full instead" test "$(grep -c "name=user2" "$T/log")" -eq 0

# tools/scorecard.sh itself takes a tone list (SCORECARD_TONES) to scorecard.py's --tones. Run from a scratch
# repo holding the script and a Makefile whose render "builds" at once, with a Python that logs its
# arguments, so nothing is rendered or scored.
R=$T/repo; mkdir -p "$R/tools" "$T/ref"
cp tools/scorecard.sh "$R/tools/"
printf 'build/fm1-8p-render:\n\tmkdir -p build && touch $@\n' >"$R/Makefile"
printf '#!/bin/sh\necho "$@" >>"%s"\n' "$T/pylog" >"$T/python"; chmod +x "$T/python"
echo '{}' >"$T/ref/manifest.json"
git -C "$R" init -q && git -C "$R" add . &&
    git -C "$R" -c user.name=t -c user.email=t@t -c commit.gpgsign=false commit -q -m t
: >"$T/pylog"
unset SCORECARD_MATCH SCORECARD_BANK SCORECARD_BANK_NAME SCORECARD_CACHE SCORECARD_TONES
expect_ok "a scorecard run with SCORECARD_TONES" env SCORECARD_REF="$T/ref" SCORECARD_PYTHON="$T/python" \
    SCORECARD_HISTORY="$T/h.jsonl" SCORECARD_TONES="2 3 11" sh "$R/tools/scorecard.sh" HEAD
expect_ok "passes the tones to scorecard.py" grep -q -- "--tones 2 3 11" "$T/pylog"
: >"$T/pylog"
expect_ok "a scorecard run without it" env SCORECARD_REF="$T/ref" SCORECARD_PYTHON="$T/python" \
    SCORECARD_HISTORY="$T/h.jsonl" sh "$R/tools/scorecard.sh" HEAD
expect_ok "runs scorecard.py" grep -q -- "--tree" "$T/pylog"
expect_fail "and passes no tone list" grep -q -- "--tones" "$T/pylog"
sh -c 'SCORECARD_REF="$1/ref" SCORECARD_PYTHON="$1/python" SCORECARD_HISTORY="$1/h.jsonl" SCORECARD_TONES="2 *" sh "$1/repo/tools/scorecard.sh" HEAD' _ "$T" >"$T/run" 2>&1; got=$?
if [ "$got" -eq 2 ]; then ok "a tone list that isn't tone numbers stops it (exit 2)"; else fail "a tone list that isn't tone numbers stops it (exit 2, got $got)"; fi

echo
echo "$run tests, $failed failed"
exit $failed
