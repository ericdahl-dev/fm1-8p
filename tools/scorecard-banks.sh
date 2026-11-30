#!/bin/sh
# scorecard-banks.sh - score COMMIT on every bank of a list, back to back, all with this tree's
# tools/scorecard.sh, so every bank is read with one ruler.
#
# usage: tools/scorecard-banks.sh LIST COMMIT [BASE]
#   LIST   a bank list, kept outside this repo: one bank a line, tab-separated: a name for the history rows,
#          the folder of its PG-8X reference renders (SCORECARD_REF) and, for a user bank, its .syx
#          (SCORECARD_BANK). The line without a .syx is the factory bank. Paths may hold spaces;
#          lines starting with # and blank lines are skipped. Banks run in the list's order.
#   COMMIT, BASE   as tools/scorecard.sh takes them.
# SCORECARD_SUBSET   a file, kept outside this repo, of a fixed subset of user-bank tones: lines of a bank's
#                    name and its tone numbers ("name 2 3 11"). A bank it names is scored on those tones only
#                    (SCORECARD_TONES); a line naming no bank of the list is passed over.
# The rest of the scorecard's settings (SCORECARD_HISTORY, SCORECARD_PYTHON, SCORECARD_CACHE ..) come from
# the environment, the same for every bank. SCORECARD_SH: the scorecard to run instead (the tests' stub).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
die_with() { r_=$1; shift; echo "scorecard-banks: $*" >&2; exit "$r_"; }
die() { die_with 2 "$@"; }
[ $# -ge 2 ] || die "usage: tools/scorecard-banks.sh LIST COMMIT [BASE]"
list=$1; shift
[ -r "$list" ] || die "$list: no such bank list, or it can't be read"
[ -z "${SCORECARD_SUBSET:-}" ] || [ -r "$SCORECARD_SUBSET" ] || die "$SCORECARD_SUBSET: no such subset file, or it can't be read"
sc=${SCORECARD_SH:-$ROOT/tools/scorecard.sh}
tab=$(printf '\t')
# the bank's fixed subset, when SCORECARD_SUBSET names it; "" otherwise: every tone
subset() {
    [ -z "${SCORECARD_SUBSET:-}" ] ||
        awk -v n="$1" '$1 == n { $1 = ""; sub(/^ +/, ""); print; exit }' "$SCORECARD_SUBSET"
}
# before anything is scored: the list has a bank, and the subset names none without tones (that would score
# the whole bank)
banks=0
while IFS="$tab" read -r name ref syx; do
    case $name in ""|"#"*) continue ;; esac
    banks=$((banks + 1))
    [ -z "${SCORECARD_SUBSET:-}" ] || awk -v n="$name" '$1 == n && NF == 1 { bad = 1 } END { exit bad }' \
        "$SCORECARD_SUBSET" || die "$SCORECARD_SUBSET: bank $name has no tones"
done <"$list"
[ "$banks" -gt 0 ] || die "$list: no banks"
while IFS="$tab" read -r name ref syx; do
    case $name in ""|"#"*) continue ;; esac
    tones=$(subset "$name")
    if [ -n "$syx" ]; then   # a user bank
        SCORECARD_REF=$ref SCORECARD_BANK=$syx SCORECARD_BANK_NAME=$name SCORECARD_TONES=$tones sh "$sc" "$@" </dev/null
    else                     # the factory bank, whatever bank the caller's environment names
        (unset SCORECARD_BANK SCORECARD_BANK_NAME; SCORECARD_REF=$ref SCORECARD_TONES=$tones sh "$sc" "$@" </dev/null)
    fi
    r=$?
    [ "$r" -eq 0 ] || die_with "$r" "bank $name failed (exit $r); the banks after it were not scored"
done <"$list"
