#!/bin/bash
# Separate, local single-device hardware ray query build. Use the original
# shortcut for the regular renderer. The two profiles do not auto-sync.
set -eu
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
cd "$here/runtime"
export XDG_DATA_HOME="$here/profile"
export VK_LAYER_PATH="$PWD"
export VK_INSTANCE_LAYERS=VK_LAYER_REBORN_rq
unset REBORN_RQ_TIMING
exec "$PWD/AlienResurrectionReborn" --play --renderer hw --save-dir "$XDG_DATA_HOME/AlienResurrectionReborn" "$@"
