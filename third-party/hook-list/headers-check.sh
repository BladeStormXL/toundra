#!/usr/bin/env bash
# Checks the headers of the hooks (Headers.h): each one compiles alone, all of them in one program after windows.h, without a warning; what
# they say is what the list inside the client says; no path of a computer is in them. From Git Bash; llvm-mingw on the PATH.
#
#   headers-check.sh <client.exe> <folder that holds wxl/hooks> <work folder, made here> [<launcher that takes: -- program arguments>...]
#
# Exit code: 0 all hold, 1 something does not (it is printed), 2 wrong use.
set -euo pipefail
[[ $# -ge 3 && -f "$1" && -f "$2/wxl/hooks/Version.h" ]] || { sed -n '2,8p' "$0" >&2; exit 2; }
client="$1"; headers="$2"; work="$3"; shift 3
sources="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -W)"
[[ ! -e "$work" ]] || { echo "$work exists: give a folder that does not." >&2; exit 2; }
mkdir -p "$work"
headers="$(cd "$headers" && pwd -W)"; work="$(cd "$work" && pwd -W)"
flags=(--target=x86_64-w64-mingw32 -std=c++20 -Wall -Wextra -Werror "-I$headers")

if grep -rnE '[A-Za-z]:[\\/]|\\|lambda' "$headers/wxl" | head -5 | grep .; then
    echo "a path is in the headers"
    exit 1
fi

(cd "$headers" && find wxl/hooks -name '*.h*' | sort) > "$work/files"
export work headers
xargs -a "$work/files" -d '\n' -P "$(nproc)" -n 1 bash -c 'printf "#include \"%s\"\n" "${!#}" | clang++ "${@:1:$#-1}" -x c++ -fsyntax-only - 2>> "$work/alone.$$" || echo "${!#}" >> "$work/refused"' _ "${flags[@]}" < /dev/null

if [[ -e "$work/refused" ]]; then
    cat "$work"/alone.* | head -40
    echo "$(wc -l < "$work/refused") headers do not compile alone"
    exit 1
fi

echo "$(wc -l < "$work/files") headers compile alone"
sed 's/.*/#include "&"/' "$work/files" > "$work/headers.inc"
(cd "$headers" && cat $(grep -vx 'wxl/hooks/Types.hpp' "$work/files")) | sed -n 's/^    struct \([A-Za-z0-9_]*\)\r*$/    Of<wxl::hooks::\1>(),/p' > "$work/functions.inc"
clang++ "${flags[@]}" -O1 -static "-I$work" "-I$sources" "$sources/third-party/hook-list/HeadersCheck.cpp" -o "$work/HeadersCheck.exe"
echo "all of them compile in one program"

if [[ $# -gt 0 ]]; then
    "$@" -- "$work/HeadersCheck.exe" "$client"
else
    "$work/HeadersCheck.exe" "$client"
fi
