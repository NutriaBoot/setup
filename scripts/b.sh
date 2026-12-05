#!/usr/bin/env bash
# Quiet build wrapper: full log to $WORKSPACE/logs, prints only diagnostics + status.
# Usage: scripts/b.sh <dsc> <ARCH> <TARGET> [build args...]
DIR="$(cd "$(dirname "$0")" && pwd)"
. "$(cd "$(dirname "$0")" && pwd)/workspace.sh"
WS="$WORKSPACE"
mkdir -p "$WS/logs"
LOG="$WS/logs/$(basename "$1" .dsc)-$2-$3.log"
S=$(date +%s)
bash "$DIR/build.sh" "$@" > "$LOG" 2>&1
RC=$?
E=$(date +%s)
grep -E "(error|warning):|Error [0-9]+ \(|: error [A-Z0-9]+|build.py\.\.\.|^(.*)\(\d+\): error" "$LOG" | grep -v "Error 1 (ignored)" | grep -v '^"' | head -40
[ $RC -ne 0 ] && tail -15 "$LOG"
echo "BUILD $(basename "$1") $2 $3 rc=$RC time=$((E-S))s log=$LOG"
exit $RC
