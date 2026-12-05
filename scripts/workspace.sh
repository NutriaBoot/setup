#!/usr/bin/env bash
# Sets WORKSPACE (build output, Conf, generated platform files) when it is
# not given by EDK2_UI_WORKSPACE. Default: "workspace" next to the four
# repositories. Under WSL with the sources on a Windows drive (/mnt/...),
# a Linux directory is used instead: builds there are much faster.
_SETUP_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ -n "$EDK2_UI_WORKSPACE" ]; then
  WORKSPACE="$EDK2_UI_WORKSPACE"
else
  case "$_SETUP_ROOT" in
    /mnt/*) WORKSPACE="$HOME/.cache/edk2-ui-ws" ;;
    *)      WORKSPACE="$(cd "$_SETUP_ROOT/.." && pwd)/workspace" ;;
  esac
fi
export WORKSPACE
unset _SETUP_ROOT
