#!/usr/bin/env bash
# Builds the x64 client with llvm-mingw and Ninja, from Git Bash; ./build.sh --help.
set -euo pipefail

usage() {
    cat <<'TEXT'
./build.sh [--config Release|Debug] [--build <dir>] [--clean] [--zip] [-D<option>=<value>...]

  --config   Release (default): bin/Win/Wow.exe, for players; optimized across files at the link, no terminal, no log while
             all goes well. -DWOWDECOMP_THIN_LTO=OFF links faster
             Debug: bin/Win/Wow-debug.exe; a terminal, every log, the developer commands, function names and lines in
             the crash log
  --build    build directory; default: build/x64, or build/x64-debug
  --clean    empties the build directory first
  --zip      also packs Wow.exe, its map, its list of hooks and XvidDecoder.dll into bin/WarcraftXL-<commit>.zip
  -D...      passed to CMake (see the options in README.md)

llvm-mingw: $LLVM_MINGW_ROOT, the PATH, or %LOCALAPPDATA%/Programs/llvm-mingw. Ninja: the PATH, or
%LOCALAPPDATA%/Programs/ninja.
TEXT
}

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build=""
config="Release"
clean=0
zip=0
options=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --config)  config="$2"; shift 2 ;;
        --build)   build="$2"; shift 2 ;;
        --clean)   clean=1; shift ;;
        --zip)     zip=1; shift ;;
        -D*)       options+=("$1"); shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ -z "$build" ]]; then
    build="$root/build/x64"
    [[ "$config" == Debug ]] && build+="-debug"
fi

if ! command -v ninja >/dev/null && [[ -n "${LOCALAPPDATA:-}" ]]; then
    PATH="$(cygpath -u "$LOCALAPPDATA")/Programs/ninja:$PATH"
fi
command -v ninja >/dev/null || { echo "Ninja not found: put it on the PATH." >&2; exit 1; }

if [[ $clean -eq 1 && -d "$build" ]]; then
    [[ -f "$build/CMakeCache.txt" ]] || { echo "$build is not a CMake build directory: not emptied." >&2; exit 1; }
    rm -rf "${build:?}"
fi

cmake -G Ninja -S "$root" -B "$build" -DCMAKE_BUILD_TYPE="$config" \
    --toolchain "$root/cmake/toolchain/llvm-mingw-x86_64.cmake" ${options[@]+"${options[@]}"}
cmake --build "$build" --target Wow

if [[ $zip -eq 1 ]]; then
    [[ "$config" == Release ]] || { echo "--zip packs the players' build: --config Release" >&2; exit 2; }
    git -C "$root" diff --quiet HEAD || echo "warning: uncommitted changes, the zip does not match its commit" >&2
    files=(Wow.exe Wow.map XvidDecoder.dll)
    # Not there in a build without hooks (cmake/Hooks.cmake). The .pdb stays here.
    [[ -f "$root/bin/Win/Wow.hooks" ]] && files+=(Wow.hooks)
    archive="$root/bin/WarcraftXL-$(git -C "$root" rev-parse --short=7 HEAD).zip"
    stage="$(mktemp -d)"
    trap 'rm -rf "$stage"' EXIT
    (cd "$root/bin/Win" && cp "${files[@]}" "$stage/")
    rm -f "$archive"
    # Windows' own tar writes zip archives; Git's does not.
    "$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -a -c -f "$(cygpath -w "$archive")" -C "$(cygpath -w "$stage")" "${files[@]}"
    echo "Created $archive"
fi
