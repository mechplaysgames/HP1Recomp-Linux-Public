#!/usr/bin/env bash
# Builds the game for Linux from the original project's sources, this
# repository's patches and your own disc.
#
# Usage: tools/build-linux.sh "/path/to/game.cue" [play-folder] [work-folder]
#
# The play folder (default: ./HP1Recomp-Linux) is what you run. Building into an
# existing one updates it and keeps its saves, settings and texture packs. Each
# version of the game needs a play folder of its own.
# The packages it needs are listed in README.md.
set -euo pipefail
HERE=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
ROOT=$(dirname "$HERE")
CUE=$(readlink -f "${1:?Pass the path to your .cue file}")
OUT=$(readlink -m "${2:-HP1Recomp-Linux}")
WORK=$(readlink -m "${3:-hp1-src}")
COMMIT=4c37693bf81e2a2a9a5228f8b1e21c0528d71d38
[ -f "$CUE" ] || { echo "Not found: $CUE" >&2; exit 1; }

[ -d "$WORK/.git" ] || git clone https://github.com/l0rd92/HP1Recomp.git "$WORK"
cd "$WORK"
# Start from clean upstream sources each time (this discards edits in the work
# folder), then apply the changes.
git checkout -qf "$COMMIT"
git clean -fdq src mods
git submodule update --init --recursive --force
git -C psxrecomp clean -fdq runtime recompiler/src
git -C psxrecomp apply "$HERE/patches/psxrecomp-linux.patch"
git apply "$HERE/patches/hp1-linux.patch"
rm -rf launcher disc.cmake
cp -r "$ROOT/launcher" launcher
# Which disc is it? For a European one this also moves the addresses.
MAIN=$(python3 "$HERE/select_disc.py" "$CUE" "$WORK")
if [ -f "$OUT/game.toml" ] && [ "$(grep -m1 '^id = ' "$OUT/game.toml")" != "$(grep -m1 '^id = ' game.toml)" ]; then
  echo "$OUT has another version of the game in it. Name another play folder for this disc." >&2
  exit 1
fi
# The 60 Hz switch would only be in the way in the USA version.
[ -f disc.cmake ] || rm -rf mods/preloaded/packages/hp1.enhancement.sixty-hz

# Translate the game's code from the disc to C, then compile it.
cmake -S psxrecomp/recompiler -B psxrecomp/recompiler/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build psxrecomp/recompiler/build
python3 psxrecomp/psxrecomp_cli.py generate --config game.toml --project-root . \
  --disc "$CUE" --no-aot-static --no-toolchain-download
psxrecomp/recompiler/build/psxrecomp-game "disc/$MAIN" --ws-config game.toml --out-dir generated/secondary \
  --runtime-code-segment kuseg --strict
(cd psxrecomp && bash tools/regen_bios.sh --config bios/OpenBIOS.toml)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSX_DEBUG_TOOLS=OFF
cmake --build build --target psx-runtime

# Put together the play folder.
mkdir -p "$OUT"/{assets,bios,docs,licenses,mods,saves,hd-textures}
cp "build/$(cat build/psxrecomp_exe_name-psx-runtime.txt)" "$OUT/HP1Recomp.new"
strip -s "$OUT/HP1Recomp.new"
mv -f "$OUT/HP1Recomp.new" "$OUT/HP1Recomp"
cp -r build/assets/. "$OUT/assets/"
cp build/bios/openbios.bin build/bios/OpenBIOS.LICENSE "$OUT/bios/"
rm -rf "$OUT/mods/bundled"
cp -r build/mods/bundled "$OUT/mods/"
# An older game.toml stays next to the new one, for lines changed by hand.
if [ -f "$OUT/game.toml" ] && ! cmp -s game.toml "$OUT/game.toml"; then mv -f "$OUT/game.toml" "$OUT/game.toml.old"; fi
cp game.toml LICENSE THIRD_PARTY_NOTICES.md "$OUT/"
cp docs/assets/hp1recomp-icon.png "$ROOT/docs/launcher.jpg" "$OUT/docs/"
cp "$ROOT/README.md" "$OUT/"
cp "$HERE/play.sh" "$OUT/play.sh"
chmod +x "$OUT/play.sh"
# The launcher looks for new versions with this program. recomp.cfg names the installed one
# and the page it looks at; what else is in there stays.
"${CXX:-g++}" -std=c++17 -O2 -s -o "$OUT/recomp-update.new" "$ROOT/launcher/recomp-update.cpp"
mv -f "$OUT/recomp-update.new" "$OUT/recomp-update"
VERSION=$(sed -n 's/^## v//p' "$ROOT/CHANGELOG.md" | head -n 1)
if [ -f "$OUT/recomp.cfg" ]; then
  sed -i "s/^version .*/version $VERSION/" "$OUT/recomp.cfg"
else
  ID=$(sed -n 's/^id = "\(.*\)"/\1/p' game.toml | head -n 1)
  printf 'game hp1-%s\nversion %s\ngithub %s\n' "$ID" "$VERSION" mechplaysgames/HP1Recomp-Linux-Public > "$OUT/recomp.cfg"
fi
# This build replaced files, so the version kept from an earlier update no longer fits.
rm -rf "$OUT/updates/previous"
cp "$ROOT"/licenses/* psxrecomp/runtime/licenses/* "$OUT/licenses/"
cp recomp-ui/LICENSE "$OUT/licenses/recomp-ui-LICENSE.txt"
cp recomp-ui/src/third_party/imgui/LICENSE.txt "$OUT/licenses/Dear-ImGui-LICENSE.txt"
cp recomp-ui/assets/common/fonts/NOTICE.md "$OUT/licenses/recomp-ui-fonts-NOTICE.md"
cp recomp-ui/assets/common/img/NOTICE.md "$OUT/licenses/recomp-ui-images-NOTICE.md"
SDL=$(find build/_deps -maxdepth 2 -path '*sdl3*' -name 'LICENSE.txt' | head -n 1)
[ -z "$SDL" ] || cp "$SDL" "$OUT/licenses/SDL3-LICENSE.txt"
[ -f "$OUT/input.ini" ] || cp packaging/release/input.ini "$OUT/"
# The launcher reads the disc's place from here.
[ -f "$OUT/disc.cfg" ] || printf '%s\n' "$CUE" > "$OUT/disc.cfg"
echo
echo "Ready to play: $OUT/play.sh"
echo "For the sharper textures, see 'Sharper textures' in README.md."
