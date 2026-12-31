#!/usr/bin/env bash
# Build the PlayStation 5 homebrew folder (docs/BUILDING.md section 6): the game with ps5-payload-dev's free SDK, beside
# what ps5-payload-websrv's launcher needs to start it, and a zip of it.
#
#   1. tools/ps5-deps/fetch.sh: the SDK, SDL3 with the console's drivers, the platform layer
#   2. the game in build-ps5/ (CMake, Ninja)
#   3. <out>/SilentHillPC-ue/: eboot.elf, libvulkan.so.1 (Mesa's RADV), homebrew.js, sce_sys/icon0.png, the
#      repository's base data, config.default.cfg with the console's picture, the licenses
#
# Nothing imported from a disc image goes in: the player copies an imported gamedata/ over the folder's.
#
# Environment: JOBS, SH_PS5_BUILD_DIR (default build-ps5), SH_PS5_STEP: all (default) or package (only step 3).
#
# Usage: tools/ps5/build.sh <version> [<out dir>]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VERSION="${1:?version}"
OUT="${2:-$ROOT/.tmp/ps5-dist}"
BUILD="${SH_PS5_BUILD_DIR:-$ROOT/build-ps5}"
SDK="$ROOT/third_party/deps/ps5-sdk"
JOBS="${JOBS:-$(nproc)}"
STEP="${SH_PS5_STEP:-all}"

if [[ "$STEP" == all ]]; then
    bash "$ROOT/tools/ps5-deps/fetch.sh"
    "$SDK/bin/prospero-cmake" -G Ninja -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_VERBOSE_MAKEFILE=OFF -DSH_RHI_SDL3=ON
    cmake --build "$BUILD" --target SilentHillPC --parallel "$JOBS"
fi

mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
NAME="SilentHillPC-$VERSION-ps5"
STAGE="$OUT/$NAME/SilentHillPC-ue"
rm -rf "${OUT:?}/$NAME"
mkdir -p "$STAGE/sce_sys" "$STAGE/licenses" "$STAGE/fonts" "$STAGE/assets/icon"

# The driver keeps its symbols' names (dlsym), not its debug information.
"$SDK/bin/prospero-strip" --strip-all -o "$STAGE/eboot.elf" "$BUILD/SilentHillPC-ue.elf"
"$SDK/bin/prospero-strip" --strip-unneeded -o "$STAGE/libvulkan.so.1" \
    "$(readlink -f "$SDK/target/user/homebrew/lib/libvulkan.so.1")"
python3 -I "$ROOT/tools/ps5/check_imports.py" "$SDK" "$STAGE/eboot.elf" "$STAGE/libvulkan.so.1"
cp "$ROOT/tools/ps5/homebrew.js" "$STAGE/"
cp "$ROOT/assets/icon/app_256.png" "$STAGE/sce_sys/icon0.png"

# The repository's files only, a new one not yet committed included, as tools/android/build.sh takes them.
git -C "$ROOT" ls-files -z --cached --others --exclude-standard -- gamedata |
    (cd "$ROOT" && xargs -0 cp --parents -t "$STAGE")
cp -a "$ROOT/assets/runtime/." "$STAGE/assets/"
cp "$ROOT"/assets/icon/app_*.png "$STAGE/assets/icon/"
cp "$ROOT/assets/gamecontrollerdb.txt" "$STAGE/"
cp "$ROOT/third_party/fonts/jetbrains-mono/JetBrainsMonoNL-Regular.ttf" \
    "$ROOT/third_party/fonts/jetbrains-mono/OFL.txt" "$STAGE/fonts/"

# The console's defaults: its screen in step, Vulkan, 1440 lines scaled up to the 2160 of the output, and a log to
# send back, since there is no terminal.
sed -e 's/^width = .*/width = 2560/' -e 's/^height = .*/height = 1440/' -e 's/^fullscreen = .*/fullscreen = 2/' \
    -e 's/^vsync = .*/vsync = 1/' -e 's/^log_file = .*/log_file = 1/' -e 's/^# renderer = gl$/renderer = vulkan/' \
    "$ROOT/assets/config.cfg" >"$STAGE/config.default.cfg"
for line in 'width = 2560' 'height = 1440' 'fullscreen = 2' 'vsync = 1' 'log_file = 1' 'renderer = vulkan'; do
    grep -qx "$line" "$STAGE/config.default.cfg" || { echo "ps5: no \"$line\" in config.default.cfg" >&2; exit 1; }
done

cp "$ROOT/LICENSE" "$STAGE/LICENSE.txt"
cp "$ROOT/COPYRIGHT.md" "$ROOT/README.md" "$STAGE/"
cp -a "$ROOT/licenses/." "$ROOT/assets/licenses/." "$STAGE/licenses/"
cp "$ROOT/tools/ci/notices/ps5-runtime.txt" "$STAGE/licenses/NOTICE-ps5-runtime.txt"
cp "$ROOT/tools/ci/notices/mesa-mit.txt" "$STAGE/licenses/LICENSE-Mesa-MIT.txt"
cp "$ROOT/third_party/deps/src/SDL3-ps5/LICENSE.txt" "$STAGE/licenses/LICENSE-SDL3.txt"
cp "$SDK/target/user/homebrew/share/doc/libjpeg-turbo/LICENSE.md" "$STAGE/licenses/LICENSE-libjpeg-turbo.md"
cp "$ROOT/third_party/fonts/jetbrains-mono/OFL.txt" "$STAGE/licenses/LICENSE-JetBrainsMono-OFL.txt"
cp "$ROOT/third_party/volk/LICENSE.md" "$STAGE/licenses/LICENSE-volk.txt"
cp "$ROOT/third_party/vma/LICENSE.txt" "$STAGE/licenses/LICENSE-VulkanMemoryAllocator.txt"
cp "$ROOT/third_party/vulkan-headers/LICENSES/Apache-2.0.txt" "$STAGE/licenses/LICENSE-Vulkan-Headers-Apache-2.0.txt"
# The single-header libraries carry their notice in the source: the comment block that holds it, as package.sh does.
notice() {
    local out="$1" file="$2" pattern="$3" nth="${4:-1}"
    awk -v pat="$pattern" -v nth="$nth" '
        !on && $0 ~ pat && ++seen == nth { on = 1 }
        on { print; if ($0 ~ /\*\//) exit }' "$ROOT/$file" >"$STAGE/licenses/$out"
    [[ -s "$STAGE/licenses/$out" ]] || { echo "ps5: no notice found in $file" >&2; exit 1; }
}
notice LICENSE-lua.txt      third_party/lua/src/lua.h           'Copyright [(]C[)] 1994-' 2
notice LICENSE-miniz.txt    third_party/miniz/src/miniz.c       'Copyright 2013-2014 RAD'
notice LICENSE-stb.txt      third_party/stb/include/stb_image.h '^This software is available under 2 licenses'
notice LICENSE-cgltf.txt    third_party/cgltf/include/cgltf.h   'Copyright [(]c[)] 2018-2021 Johannes'
notice LICENSE-bcdec.txt    third_party/bcdec/include/bcdec.h   'Copyright [(]c[)] 2022 Sergii'
# Opus: its copyright line and its terms are two comments at the top of the header.
awk '{ print } /\*\// && ++ends == 2 { exit }' "$SDK/target/user/homebrew/include/opus/opus.h" \
    >"$STAGE/licenses/LICENSE-opus.txt"

python3 -I "$ROOT/tools/ci/check_package.py" check "$STAGE" ps5
(cd "$OUT/$NAME" && rm -f "../$NAME.zip" && zip -qr9 "../$NAME.zip" SilentHillPC-ue)
echo "ps5: $OUT/$NAME.zip"
