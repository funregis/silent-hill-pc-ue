#!/usr/bin/env bash
# Make the folder a player turns into an fpkg on their own Windows computer: the title of link.sh, the packing tool of
# ps5-ultrapack (GPL-3.0-or-later, built from its pinned source, unchanged) and the files of kit/. The package itself is
# never made here: it holds what the player imported from their disc.
#
# Needs the .NET SDK, 9 or newer.
#
# Usage: tools/ps5/title/kit.sh <folder of link.sh, with PPSA91999/> <version>
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
KIT="$(cd "${1:?folder of link.sh}" && pwd)"
VERSION="${2:?version}"
SOURCE="$ROOT/third_party/deps/src/ps5-ultrapack"
COMMIT=16e1ffb413456d11a98e38b251ca4908146b09bf

[[ -f "$KIT/PPSA91999/eboot.bin" ]] || { echo "ps5 kit: no PPSA91999/eboot.bin in $KIT" >&2; exit 2; }
if [[ "$(git -C "$SOURCE" rev-parse --verify --quiet HEAD 2>/dev/null)" != "$COMMIT" ]]; then
    rm -rf "$SOURCE"
    git init --quiet "$SOURCE"
    git -C "$SOURCE" fetch --quiet --depth 1 https://github.com/knutwurst/ps5-ultrapack.git "$COMMIT"
    git -C "$SOURCE" -c advice.detachedHead=false checkout --quiet FETCH_HEAD
fi
native="$SOURCE/backend/native"
out="$SOURCE/out-win-x64"
rm -rf "$out"
DOTNET_CLI_TELEMETRY_OPTOUT=1 dotnet publish "$native/src/ultrapkg-tool/PkgTool.csproj" -c Release -r win-x64 \
    --self-contained true -o "$out" --nologo -v quiet

rm -rf "$KIT/tool"
mkdir -p "$KIT/tool"
cp "$out/ultrapkg-tool.exe" "$out/Magick.Native-Q8-x64.dll" "$KIT/tool/"
cp "$native"/LICENSE.* "$native"/NOTICE.* "$SOURCE/NOTICES.md" "$KIT/tool/"
cp "$SOURCE/LICENSE" "$KIT/tool/LICENSE-ps5-ultrapack.txt"
cp "$SOURCE/NOTICE" "$KIT/tool/NOTICE-ps5-ultrapack.txt"

# cmd.exe and Notepad want CR LF.
for file in make-fpkg.bat README.txt LISEZMOI.txt; do
    sed -e "s/@VERSION@/$VERSION/" -e 's/$/\r/' "$HERE/kit/$file" >"$KIT/$file"
done
echo "ps5 kit: $KIT"
