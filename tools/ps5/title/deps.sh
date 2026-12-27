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
# The zlib archive that PS5_Vulkan's setup-native-dependencies.sh asks for, with the hash it checks.
ZLIB=zlib-1.3.2.tar.gz
ZLIB_SHA256=bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16

stamp="$VULKAN_COMMIT $MESA_COMMIT $SDK_COMMIT"
if [[ "$(cat "$DEPS/.sh-ready" 2>/dev/null)" == "$stamp" ]]; then
    echo "ps5 title deps: ready in $VULKAN"
    exit 0
fi

retry() { # <command...>
    local attempt
    for attempt in 1 2 3 4; do
        "$@" && return
        [[ $attempt -lt 4 ]] && sleep $((attempt * 10))
    done
    echo "ps5 title deps: failed 4 times: $*" >&2
    return 1
}
fetch() { # <name> <commit>
    local dir="$DEPS/$1"
    git -C "$dir" cat-file -e "$2^{commit}" 2>/dev/null && return
    echo "ps5 title deps: $1 ${2:0:12}"
    rm -rf "$dir"
    git init --quiet "$dir"
    retry git -C "$dir" fetch --quiet --depth 1 "https://github.com/mihawk-99/$1.git" "$2"
}
# PS5_Vulkan downloads zlib from zlib.net once and stops when the site answers with something else, which it now and
# then does to GitHub's machines. It takes an archive that is already there.
fetch_zlib() {
    local dir="$VULKAN/.deps/native/zlib" url
    mkdir -p "$dir"
    for url in "https://github.com/madler/zlib/releases/download/v1.3.2/$ZLIB" "https://zlib.net/fossils/$ZLIB"; do
        if curl -fsSL --connect-timeout 20 --max-time 120 -o "$dir/$ZLIB" "$url" \
            && echo "$ZLIB_SHA256  $dir/$ZLIB" | sha256sum --check --status; then
            return
        fi
        echo "ps5 title deps: no good $ZLIB from $url" >&2
    done
    rm -f "$dir/$ZLIB"
    return 1
}
mkdir -p "$DEPS"
fetch PS5_Vulkan "$VULKAN_COMMIT"
fetch PS5_Mesa "$MESA_COMMIT"
fetch PS5_PayloadSDK "$SDK_COMMIT"
git -C "$VULKAN" -c advice.detachedHead=false checkout --quiet --force "$VULKAN_COMMIT"

cd "$VULKAN"
retry fetch_zlib
bash tools/setup-native-dependencies.sh
bash tools/build-radv.sh release
bash tools/rebuild-libc.sh
mkdir -p build/host
cp build/runtime-shim/ps5-native-tool build/host/

# Sources and objects: more than 1 GB that the link does not read.
rm -rf "$VULKAN/.deps/work" "$DEPS/PS5_Mesa" "$DEPS/PS5_PayloadSDK"
echo "$stamp" >"$DEPS/.sh-ready"
echo "ps5 title deps: ready in $VULKAN"
