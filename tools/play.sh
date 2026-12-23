#!/bin/sh
# Starts the game from its own folder so saves and settings stay here.
cd "$(dirname "$(readlink -f "$0")")" && exec ./HP1Recomp "$@"
