#!/bin/bash
# Keep the separate Deck profile. Only the game device may opt into Ray Query.
set -eu
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
cd "$here/runtime"
export XDG_DATA_HOME="$here/profile"
unset REBORN_RQ_TIMING
exec "$PWD/AlienResurrectionReborn" --save-dir "$XDG_DATA_HOME/AlienResurrectionReborn" "$@"
