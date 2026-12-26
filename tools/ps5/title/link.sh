#!/usr/bin/env bash
# Link the game as a PlayStation 5 title and make its folder (docs/BUILDING.md section 6): the objects of the homebrew
# build, Mesa's RADV inside the program since a title loads no library of its own, and the files of title_files.c.
#
# The link is that of PS5_Vulkan (GPL-3.0-or-later): its recipe (tools/radv-link.sh), its start-up code, its tool that
# turns the ELF into the console's fake SELF, and its generated libc.prx.
#
# Usage: tools/ps5/title/link.sh <PS5_Vulkan dir> <homebrew folder of tools/ps5/build.sh> <out dir>
# Environment: SH_PS5_BUILD_DIR (default build-ps5).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
VULKAN="$(cd "${1:?PS5_Vulkan dir}" && pwd)"
FOLDER="$(cd "${2:?homebrew folder}" && pwd)"
OUT="${3:?out dir}"
BUILD="$(cd "${SH_PS5_BUILD_DIR:-$ROOT/build-ps5}" && pwd)"
SDK="$VULKAN/.deps/native/ps5-payload-sdk"
RADV="$VULKAN/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a"
TOOL="$VULKAN/build/host/ps5-native-tool"
NATIVE="$VULKAN/tooling/native"
WORK="$BUILD/title"
for file in "$RADV" "$TOOL" "$VULKAN/runtime/libc.prx" "$FOLDER/eboot.elf"; do
    [[ -f "$file" ]] || { echo "ps5 title: no $file" >&2; exit 2; }
done
mkdir -p "$WORK" "$OUT"
OUT="$(cd "$OUT" && pwd)"

# The files of title_files.c: every call of these goes there. The platform layer has its own version of those the
# console refuses to a title, which title_files.c then calls in place of the C library's.
wrapped=(open openat fopen stat lstat fstatat access statvfs mkdir rmdir unlink unlinkat remove rename truncate utimensat
    chdir getcwd realpath opendir fdopendir readdir rewinddir closedir dirfd)
platform_owned=(openat fstatat access statvfs unlinkat utimensat opendir fdopendir readdir rewinddir closedir dirfd)

cc() { PS5_PAYLOAD_SDK="$SDK" sh "$VULKAN/tooling/prospero-clang18" -O2 "$@"; }
real=()
for name in "${platform_owned[@]}"; do real+=("-D__real_$name=ps5_$name"); done
cc -Wall -Wextra "${real[@]}" -c "$HERE/title_files.c" -o "$WORK/title_files.o"
cc -Wall -Wextra -I"$ROOT/third_party/vulkan-headers/include" -c "$HERE/title_start.c" -o "$WORK/title_start.o"
cc -std=c++20 -fno-exceptions -fno-rtti -c "$NATIVE/app_crt.cpp" -o "$WORK/app_crt.o"
# RADV calls the console's graphics modules, which the SDK has no stubs for.
for pair in libSceAgc:agc_canary_link_stub libSceAgcDriver:agc_driver_canary_link_stub; do
    library="${pair%%:*}"
    cc -std=c11 -fPIC -c "$VULKAN/vendor/ps5/sdk/stubs/${pair#*:}.c" -o "$WORK/$library.o"
    "$SDK/bin/prospero-lld" --shared -soname "$library.prx" -o "$WORK/$library.so" "$WORK/$library.o"
done

# The game's objects and libraries, from its own link; the platform layer comes with the recipe, and the mathematics are
# the console's.
objects=()
while IFS= read -r file; do
    [[ "$file" == /* ]] || file="$BUILD/$file"
    objects+=("$file")
done < <(ninja -C "$BUILD" -t commands SilentHillPC-ue.elf | tail -1 | tr ' ' '\n' | grep -E '\.(o|a)$' |
    grep -vE '/lib(sh_ps5_platform|m)\.a$|^libsh_ps5_platform\.a$')
objects+=("$ROOT/third_party/deps/ps5-sdk/target/user/homebrew/lib/libiconv.a")
((${#objects[@]} > 100)) || { echo "ps5 title: the game's link was not read" >&2; exit 1; }

# shellcheck source=/dev/null
source "$VULKAN/tools/radv-link.sh"
radv_link_recipe "$VULKAN" "$SDK" "$RADV"
# Of the names it binds, those of title_files.c go, from its flags and from the list of names it keeps local.
local_names="$VULKAN/build/radv-platform-local.map"
pattern="$(IFS='|'; echo "${wrapped[*]}")"
grep -vE "^ *($pattern);\$" "$local_names" >"$WORK/recipe.map"
flags=()
for flag in "${radv_link_flags[@]}"; do
    [[ "$flag" != "$local_names" ]] || flag="$WORK/recipe.map"
    [[ "$flag" =~ ^--defsym=($pattern)= ]] || flags+=("$flag")
done
for name in "${wrapped[@]}" SDL_GetBasePath; do flags+=("--wrap=$name"); done

# Names that no module a title loads exports: title_start.c answers.
declare -A answers=([isatty]=isatty [getresuid]=getresid [getresgid]=getresid [dl_iterate_phdr]=dl_iterate_phdr
    [fchown]=fchown [pathconf]=pathconf [fork]=no_process [vfork]=no_process [setsid]=no_process
    [execvp]=no_process [waitpid]=no_process [system]=no_process [posix_spawnp]=no_spawn
    [posix_spawnattr_init]=no_spawn [posix_spawnattr_destroy]=no_spawn [posix_spawn_file_actions_init]=no_spawn
    [posix_spawn_file_actions_destroy]=no_spawn [posix_spawn_file_actions_addopen]=no_spawn
    [posix_spawn_file_actions_addclose]=no_spawn [posix_spawn_file_actions_adddup2]=no_spawn
    [dlopen]=dlopen [dlsym]=dlsym [dlclose]=dlclose [dlerror]=dlerror [getargv]=getargv
    [tmpfile]=tmpfile [tmpnam]=tmpnam [___mb_cur_max]=mb_cur_max
    [readlink]=readlink [mkstemp]=mkstemp [link]=no_process [symlink]=no_process)
# All stay inside the program: the converter refuses exports.
{
    printf '{\n    local:\n'
    printf '        %s;\n' "${!answers[@]}" "${wrapped[@]/#/__wrap_}"
    printf '};\n'
} >"$WORK/answers.map"
for name in "${!answers[@]}"; do flags+=("--defsym=$name=title_${answers[$name]}"); done

# --no-dynamic-linker: a weak name nobody defines, of which Mesa's tables are full, is null here, not an import.
"$SDK/bin/prospero-lld" "${radv_linker_script[@]}" --no-dynamic-linker --eh-frame-hdr "${flags[@]}" --version-script "$WORK/answers.map" \
    --version-script "$NATIVE/app-symbols.map" --exclude-libs=ALL -e _start -o "$WORK/title.elf" "$WORK/app_crt.o" \
    "$WORK/title_start.o" "$WORK/title_files.o" --start-group "${objects[@]}" --end-group "$WORK/libSceAgc.so" \
    "$WORK/libSceAgcDriver.so" "${radv_link_inputs[@]}" --as-needed "$SDK"/target/lib/*.so

# An import that only a module closed to titles has links here and is null on the console.
nulls="$(comm -23 \
    <("$SDK/bin/llvm-nm" -D --undefined-only "$WORK/title.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$SDK"/target/lib/*.so "$WORK"/libSceAgc*.so; do
        case "${library##*/}" in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$SDK/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))"
[[ -z "$nulls" ]] || { echo "ps5 title: imports a title does not get: ${nulls//$'\n'/ }" >&2; exit 1; }

"$TOOL" link --in "$WORK/title.elf" --out "$WORK/eboot.elf" --stub-dir "$SDK/target/lib" --stub "$WORK/libSceAgc.so" \
    --stub "$WORK/libSceAgcDriver.so" --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf

# The title's folder: the homebrew one with its program, driver and launcher script replaced.
ID="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["titleId"])' "$HERE/param.json")"
APP="$OUT/$ID"
rm -rf "${APP:?}"
mkdir -p "$APP"
cp -a "$FOLDER/." "$APP/"
rm -f "$APP/eboot.elf" "$APP/libvulkan.so.1" "$APP/homebrew.js"
mkdir -p "$APP/sce_sys" "$APP/sce_module"
"$TOOL" self --sign --in "$WORK/eboot.elf" --out "$APP/eboot.bin" --magic 0x1D3D154F
"$TOOL" self --inspect --file "$APP/eboot.bin" >/dev/null
(cd "$VULKAN/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$VULKAN/runtime/libc.prx" "$APP/sce_module/"
cp "$HERE/param.json" "$APP/sce_sys/"
cp "$ROOT/assets/icon/master.png" "$APP/sce_sys/icon0.png" # 512 by 512, the size the home screen asks for
cp "$VULKAN/LICENSE" "$APP/licenses/LICENSE-PS5_Vulkan.txt"
echo "ps5 title: $APP"
