#!/usr/bin/env bash
# Build an upstream platform with SetupPkg integrated (upstream unmodified).
# Usage: scripts/build-platform.sh <ovmf-x64|ovmf-ia32x64|armvirt-aarch64> <TUI|GUI> [DEBUG|RELEASE] [--lang EN|EN_JA] [--rotation 0|90|180|270] [--test] [--hwinfo] [--hwmon] [--csm] [--csm-sdcard] [-- extra build args]
set -eo pipefail
PLAT="$1"; UI="$2"; TARGET="${3:-DEBUG}"; shift 2; [ $# -gt 0 ] && shift
LANG_OPT=EN; ROT=0; TEST=""; HW=""; CSM=""; CSM16_OPTS=""; EXTRA=()
while [ $# -gt 0 ]; do
  case "$1" in
    --lang) LANG_OPT="$2"; shift 2 ;;
    --rotation) ROT="$2"; shift 2 ;;
    --test) TEST="--test"; shift ;;
    --hwinfo|--hwmon) HW="$HW $1"; shift ;;
    --csm) CSM="--csm"; shift ;;
    --csm-sdcard) CSM="--csm"; CSM16_OPTS="--sdcard"; shift ;;   # --csm plus legacy boot from SD / eMMC
    --) shift; EXTRA=("$@"); break ;;
    *) EXTRA+=("$1"); shift ;;
  esac
done

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
set --
. "$SCRIPT_DIR/env.sh"

case "$PLAT" in
  ovmf-x64) ARCH=X64 ;;
  ovmf-ia32x64) ARCH="IA32 -a X64" ;;
  armvirt-aarch64) ARCH=AARCH64 ;;
  *) echo "unknown platform $PLAT" >&2; exit 2 ;;
esac

DSC=$(python3 "$SCRIPT_DIR/gen_platform.py" --edk2 "$EDK2_SRC" --out "$WORKSPACE/Generated" \
      --platform "$PLAT" --ui "$UI" --lang "$LANG_OPT" --rotation "$ROT" $TEST $HW $CSM \
      --roots "$SETUP_ROOT:$UI_ROOT/edk2-tui:$UI_ROOT/edk2-gui:$UI_ROOT/edk2-virtual-keyboard:$UI_ROOT/edk2-csm")
if [ -n "$CSM" ]; then
  # CSM16 (SeaBIOS, LGPLv3): edk2-csm keeps the build without --sdcard;
  # build-csm16.sh rebuilds it from source only for other options.
  bash "$UI_ROOT/edk2-csm/scripts/build-csm16.sh" $CSM16_OPTS
fi
cd "$WORKSPACE"
build -p "$DSC" -a $ARCH -b "$TARGET" -t "${TOOLCHAIN:-GCC}" -n "$(nproc)" "${EXTRA[@]}"
