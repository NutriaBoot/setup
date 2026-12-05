#!/usr/bin/env bash
# M10: RELEASE builds with build reports for size comparison.
#   standard upstream platform vs. SetupPkg TUI vs. SetupPkg GUI (+ keyboard)
# Reports go to $WORKSPACE/reports/. Then run scripts/size_report.py.
set -eo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
. "$(cd "$(dirname "$0")" && pwd)/workspace.sh"
WS="$WORKSPACE"
R="$WS/reports"
mkdir -p "$R"
REP=(-Y FLASH -Y LIBRARY -Y PCD)

run () { echo "== $1"; shift; "$@" > "$R/$NAME.log" 2>&1 && echo "   ok" || { echo "   FAILED (see $R/$NAME.log)"; tail -5 "$R/$NAME.log"; }; }

NAME=std-x64      run "upstream OVMF X64"      bash "$SCRIPT_DIR/build.sh" OvmfPkg/OvmfPkgX64.dsc X64 RELEASE -y "$R/std-x64.txt" "${REP[@]}"
NAME=tui-x64      run "SetupPkg TUI X64"       bash "$SCRIPT_DIR/build-platform.sh" ovmf-x64 TUI RELEASE -- -y "$R/tui-x64.txt" "${REP[@]}"
NAME=gui-x64      run "SetupPkg GUI X64"       bash "$SCRIPT_DIR/build-platform.sh" ovmf-x64 GUI RELEASE -- -y "$R/gui-x64.txt" "${REP[@]}"
NAME=std-aa64     run "upstream ArmVirtQemu"   bash "$SCRIPT_DIR/build.sh" ArmVirtPkg/ArmVirtQemu.dsc AARCH64 RELEASE -y "$R/std-aa64.txt" "${REP[@]}"
NAME=tui-aa64     run "SetupPkg TUI AArch64"   bash "$SCRIPT_DIR/build-platform.sh" armvirt-aarch64 TUI RELEASE -- -y "$R/tui-aa64.txt" "${REP[@]}"
NAME=gui-aa64     run "SetupPkg GUI AArch64"   bash "$SCRIPT_DIR/build-platform.sh" armvirt-aarch64 GUI RELEASE -- -y "$R/gui-aa64.txt" "${REP[@]}"
