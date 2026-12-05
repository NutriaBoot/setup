#!/usr/bin/env bash
# Common environment for building with upstream EDK II + external packages.
# Source this file from bash on Linux (or WSL).
#
#   SETUP_ROOT : this repository (edk2-setup)
#   UI_ROOT    : parent directory holding edk2-tui / edk2-gui / edk2-virtual-keyboard
#   WORKSPACE  : build output + Conf (scripts/workspace.sh; EDK2_UI_WORKSPACE overrides)
#   EDK2_SRC   : upstream EDK II used for the build. The pinned commit is the
#                `edk2` submodule of this repo. When this repo lives on a slow
#                filesystem (e.g. /mnt/<drive> under WSL), a mirror at the same
#                commit is kept under WORKSPACE and used instead.

SETUP_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
UI_ROOT="$(cd "$SETUP_ROOT/.." && pwd)"
export SETUP_ROOT UI_ROOT

. "$SETUP_ROOT/scripts/workspace.sh"
mkdir -p "$WORKSPACE"

EDK2_PIN="$( (git -C "$SETUP_ROOT" ls-tree HEAD edk2 2>/dev/null || true) | awk '{print $3}')"
[ -n "$EDK2_PIN" ] || EDK2_PIN="$(git -C "$SETUP_ROOT/edk2" rev-parse HEAD 2>/dev/null || true)"
if [ -z "$EDK2_PIN" ]; then
  echo "env.sh: cannot determine the pinned edk2 commit (submodule edk2 missing?)" >&2
  return 1 2>/dev/null || exit 1
fi
export EDK2_PIN

case "$SETUP_ROOT" in
  /mnt/*) USE_MIRROR="${EDK2_UI_MIRROR:-1}" ;;
  *)      USE_MIRROR="${EDK2_UI_MIRROR:-0}" ;;
esac

if [ "$USE_MIRROR" = "1" ]; then
  EDK2_SRC="$WORKSPACE/edk2"
  if [ ! -d "$EDK2_SRC/.git" ]; then
    git clone -q https://github.com/tianocore/edk2 "$EDK2_SRC"
  fi
  if [ "$(git -C "$EDK2_SRC" rev-parse HEAD)" != "$EDK2_PIN" ]; then
    git -C "$EDK2_SRC" fetch -q origin "$EDK2_PIN" 2>/dev/null || git -C "$EDK2_SRC" fetch -q origin
    git -C "$EDK2_SRC" -c advice.detachedHead=false checkout -q "$EDK2_PIN"
    git -C "$EDK2_SRC" submodule update -q --init --recursive --depth 1 --jobs 8
    rm -f "$EDK2_SRC/BaseTools/Source/C/bin/GenFw"
  fi
else
  EDK2_SRC="$SETUP_ROOT/edk2"
fi
export EDK2_SRC

export EDK_TOOLS_PATH="$EDK2_SRC/BaseTools"
export PACKAGES_PATH="$EDK2_SRC:$SETUP_ROOT:$UI_ROOT/edk2-tui:$UI_ROOT/edk2-gui:$UI_ROOT/edk2-virtual-keyboard:$WORKSPACE/Generated"
# Optional: legacy BIOS boot (edk2-csm), when checked out beside the others.
if [ -d "$UI_ROOT/edk2-csm" ]; then
  PACKAGES_PATH="$PACKAGES_PATH:$UI_ROOT/edk2-csm"
fi
export GCC5_AARCH64_PREFIX="${GCC5_AARCH64_PREFIX:-aarch64-linux-gnu-}"
export GCC_AARCH64_PREFIX="${GCC_AARCH64_PREFIX:-aarch64-linux-gnu-}"
export PYTHON_COMMAND="${PYTHON_COMMAND:-python3}"
mkdir -p "$WORKSPACE/Generated"

# shellcheck disable=SC1091
. "$EDK2_SRC/edksetup.sh" >/dev/null

if [ ! -x "$EDK_TOOLS_PATH/Source/C/bin/GenFw" ]; then
  make -C "$EDK_TOOLS_PATH" -j"$(nproc)" >/dev/null
fi
