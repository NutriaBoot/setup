#!/usr/bin/env bash
# Copy a platform build (scripts/build-platform.sh) into out/fw/<platform>-<ui>-<target>,
# the firmware directory the QEMU tests take (flash images + UEFI Shell).
# Usage: scripts/collect-fw.sh <ovmf-x64|armvirt-aarch64> <TUI|GUI> [DEBUG|RELEASE] [--csm]
#        scripts/collect-fw.sh --upstream <OvmfX64|ArmVirtQemu-AARCH64> <X64|AARCH64> [DEBUG|RELEASE] <name>
set -eo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
. "$SCRIPT_DIR/workspace.sh"
if [ "$1" = "--upstream" ]; then
  BUILD="$2"; ARCH="$3"; TARGET="${4:-DEBUG}"; NAME="$5"
else
  PLAT="$1"; UI="$2"; TARGET="${3:-DEBUG}"; SUFFIX=""
  [ "$4" = "--csm" ] && SUFFIX="Csm"
  case "$PLAT" in
    ovmf-x64)        ARCH=X64 ;;
    ovmf-ia32x64)    ARCH=X64 ;;
    armvirt-aarch64) ARCH=AARCH64 ;;
    *) echo "unknown platform $PLAT" >&2; exit 2 ;;
  esac
  # Same name as scripts/gen_platform.py: Setup<Platform title case><UI>[Csm]
  BUILD="Setup$(echo "$PLAT" | sed -E 's/(^|-)([a-z])/\U\2/g')$UI$SUFFIX"
  NAME="$PLAT-$(echo "$UI$SUFFIX" | tr 'A-Z' 'a-z')-$(echo "$TARGET" | tr 'A-Z' 'a-z')"
fi
SRC="$WORKSPACE/Build/$BUILD/${TARGET}_${TOOLCHAIN:-GCC}"
DST="$SCRIPT_DIR/../out/fw/$NAME"
[ -d "$SRC/FV" ] || { echo "collect-fw: no build at $SRC" >&2; exit 1; }
mkdir -p "$DST"
cp "$SRC"/FV/*.fd "$DST"/
[ -f "$SRC/$ARCH/Shell.efi" ] && cp "$SRC/$ARCH/Shell.efi" "$DST"/
echo "$DST"
ls -1 "$DST"
