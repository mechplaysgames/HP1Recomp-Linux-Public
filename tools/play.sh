#!/bin/sh
# Starts the game from its own folder so saves and settings stay here.
cd "$(dirname "$(readlink -f "$0")")" || exit 1
chmod +x HP1Recomp recomp-update 2>/dev/null    # copying files in can drop this mark
# An update that was cut off is undone before anything starts.
[ ! -f updates/journal.txt ] || ./recomp-update check >/dev/null
# A version that is new since an update opens the launcher first, also when you skip it.
# Once that has opened, the version works and this mark is gone.
if grep -qsx 'trial 1' updates/state.txt; then set -- --launcher "$@"; fi
./HP1Recomp "$@"
code=$?
# It didn't come that far: back to the version before. After that a crash changes nothing.
if [ $code -ne 0 ] && [ -x recomp-update ] && ./recomp-update failed >/dev/null; then
  exec ./HP1Recomp "$@"
fi
exit $code
