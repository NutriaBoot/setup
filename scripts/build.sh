#!/usr/bin/env bash
# Usage: scripts/build.sh <platform.dsc> <ARCH> <DEBUG|RELEASE> [extra build args...]
# Example: scripts/build.sh OvmfPkg/OvmfPkgX64.dsc X64 DEBUG
set -eo pipefail   # no -u: edksetup.sh reads unset variables
DSC="$1"; ARCH="$2"; TARGET="$3"; shift 3
EXTRA=("$@")
set --             # edksetup.sh (sourced by env.sh) parses positional arguments

. "$(dirname "$0")/env.sh"

TOOLCHAIN="${TOOLCHAIN:-GCC}"
cd "$WORKSPACE"
build -p "$DSC" -a "$ARCH" -b "$TARGET" -t "$TOOLCHAIN" -n "$(nproc)" "${EXTRA[@]}"
