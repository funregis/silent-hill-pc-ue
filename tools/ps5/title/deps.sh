#!/usr/bin/env bash
# Build what tools/ps5/title/link.sh takes from PS5_Vulkan, pinned, in third_party/deps/ps5-title/ (ignored by git): its
# payload SDK, Mesa's RADV as one archive, the ELF to fake SELF tool and the generated libc.prx. Nothing is installed
# into the system, and nothing here comes from Sony's own development kit.
#
# The host needs what docs/BUILDING.md section 6.1 and 6.4 name. MESON can name a meson 1.4 or newer.
#
# Usage: tools/ps5/title/deps.sh     (then: link.sh third_party/deps/ps5-title/PS5_Vulkan ...)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
DEPS="$ROOT/third_party/deps/ps5-title"
VULKAN="$DEPS/PS5_Vulkan"

VULKAN_COMMIT=7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc
# The two revisions that PS5_Vulkan's own scripts ask for.
MESA_COMMIT=1ba9874f478657ccf6da72ce55f0260164cc0bd0
SDK_COMMIT=b83202be73e930050e00de0f1b4d9ec46c0391bf

stamp="$VULKAN_COMMIT $MESA_COMMIT $SDK_COMMIT"
if [[ "$(cat "$DEPS/.sh-ready" 2>/dev/null)" == "$stamp" ]]; then
    echo "ps5 title deps: ready in $VULKAN"
    exit 0
fi

fetch() { # <name> <commit>
    local dir="$DEPS/$1"
    git -C "$dir" cat-file -e "$2^{commit}" 2>/dev/null && return
    echo "ps5 title deps: $1 ${2:0:12}"
    rm -rf "$dir"
    git init --quiet "$dir"
    git -C "$dir" fetch --quiet --depth 1 "https://github.com/mihawk-99/$1.git" "$2"
}
mkdir -p "$DEPS"
fetch PS5_Vulkan "$VULKAN_COMMIT"
fetch PS5_Mesa "$MESA_COMMIT"
fetch PS5_PayloadSDK "$SDK_COMMIT"
git -C "$VULKAN" -c advice.detachedHead=false checkout --quiet --force "$VULKAN_COMMIT"

cd "$VULKAN"
bash tools/setup-native-dependencies.sh
bash tools/build-radv.sh release
bash tools/rebuild-libc.sh
mkdir -p build/host
cp build/runtime-shim/ps5-native-tool build/host/

# Sources and objects: more than 1 GB that the link does not read.
rm -rf "$VULKAN/.deps/work" "$DEPS/PS5_Mesa" "$DEPS/PS5_PayloadSDK"
echo "$stamp" >"$DEPS/.sh-ready"
echo "ps5 title deps: ready in $VULKAN"
