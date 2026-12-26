#!/usr/bin/env bash
# Fetch what the PlayStation 5 homebrew build needs, pinned, into third_party/deps/ (ignored by git). Nothing is
# installed into the system, and nothing here comes from Sony's own development kit.
#
#   ps5-sdk/           ps5-payload-dev's SDK with its library collection (libc++, libjpeg-turbo, Opus, and Mesa's RADV
#                      as libvulkan.so.1), the prebuilt release of pacbrew-repo
#   src/SDL3-ps5/      the project's SDL3 (tools/win-deps/fetch.sh) with sdl3.patch: the drivers in sdl/
#   src/ps5-platform/  the platform layer of PS5_PayloadSDK (heap and thread stacks in direct memory)
#
# The host needs CMake, Ninja, glslang or glslc, and clang and lld 15 or newer (the SDK's compiler wrappers run them).
#
# Usage: tools/ps5-deps/fetch.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/tools/ps5-deps"
DEPS_DIR="$ROOT/third_party/deps"
SRC_DIR="$DEPS_DIR/src"

SDK_TAG=v0.41.1
SDK_URL="https://github.com/ps5-payload-dev/pacbrew-repo/releases/download/$SDK_TAG/ps5-payload-dev.tar.gz"
SDK_SHA256=e811bc2e4676c5bb7f80a8fe928d2985dce599996a5ca6b54da3e72699287887

PLATFORM_URL=https://github.com/mihawk-99/PS5_PayloadSDK.git
PLATFORM_COMMIT=88d6e41ec7ee7e76d871ff14cd78b5cc4c8e5989

mkdir -p "$SRC_DIR"

sdk="$DEPS_DIR/ps5-sdk"
if [[ "$(cat "$sdk/.sh-fetched" 2>/dev/null)" != "$SDK_SHA256" ]]; then
    echo "ps5-deps: ps5-payload-dev $SDK_TAG (GPL-3.0-or-later and the licenses of its libraries)"
    archive="$DEPS_DIR/ps5-payload-dev-$SDK_TAG.tar.gz"
    [[ -f "$archive" ]] || { curl -fL --retry 3 -o "$archive.tmp" "$SDK_URL" && mv "$archive.tmp" "$archive"; }
    echo "$SDK_SHA256  $archive" | sha256sum --check --quiet || { rm -f "$archive"; exit 1; }
    rm -rf "$sdk" "$sdk.tmp"
    mkdir -p "$sdk.tmp"
    tar -xzf "$archive" -C "$sdk.tmp" --strip-components=2 opt/ps5-payload-sdk
    echo "$SDK_SHA256" >"$sdk.tmp/.sh-fetched"
    mv "$sdk.tmp" "$sdk"
fi

platform="$SRC_DIR/ps5-platform"
if [[ "$(cat "$platform/.sh-fetched" 2>/dev/null)" != "$PLATFORM_COMMIT" ]]; then
    echo "ps5-deps: the platform layer of PS5_PayloadSDK (GPL-3.0-or-later)"
    rm -rf "$platform" "$platform.tmp"
    git init --quiet "$platform.tmp"
    git -C "$platform.tmp" fetch --quiet --depth 1 "$PLATFORM_URL" "$PLATFORM_COMMIT"
    git -C "$platform.tmp" -c advice.detachedHead=false checkout --quiet FETCH_HEAD -- platform LICENSE
    rm -rf "$platform.tmp/.git"
    echo "$PLATFORM_COMMIT" >"$platform.tmp/.sh-fetched"
    mv "$platform.tmp" "$platform"
fi

# A copy: the other platforms build the unpatched tree.
"$ROOT/tools/win-deps/fetch.sh" SDL3
sdl="$SRC_DIR/SDL3-ps5"
stamp="$(cat "$SRC_DIR/SDL3/.sh-fetched") $(sha256sum <"$HERE/sdl3.patch" | cut -d' ' -f1)"
if [[ "$(cat "$sdl/.sh-patched" 2>/dev/null)" != "$stamp" ]]; then
    echo "ps5-deps: SDL3 with the PS5 drivers"
    rm -rf "$sdl" "$sdl.tmp"
    cp -a "$SRC_DIR/SDL3" "$sdl.tmp"
    rm -rf "$sdl.tmp/.git"
    patch -d "$sdl.tmp" -p1 --quiet --batch --forward --fuzz=0 <"$HERE/sdl3.patch"
    echo "$stamp" >"$sdl.tmp/.sh-patched"
    mv "$sdl.tmp" "$sdl"
fi
echo "ps5-deps: ready in $DEPS_DIR"
