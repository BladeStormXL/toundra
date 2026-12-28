#!/usr/bin/env bash
# Proves the list of the hooks against what the compiler wrote for the link: every function the list offers must carry, in its object file, a
# place, and the attributes that keep it out of its callers (noinline), its callers from guessing (noipa) and its own calls whole
# (disable-tail-calls). No later step of the compiler may take one of them away. From Git Bash; llvm-mingw on the PATH.
#
#   prove.sh <build folder> <list of a program, .hooks.txt>
#
# Exit code: 0 every function is proven, 1 some are not (each is printed), 2 wrong use.
set -euo pipefail
[[ $# -eq 2 && -d "$1" && -f "$2" ]] || { sed -n '2,10p' "$0" >&2; exit 2; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# One line for each function with a body: file, line, whether it is proven.
cat > "$work/read.awk" <<'AWK'
/^define / {
    group = ""; debug = ""
    for (i = 1; i <= NF; i++) { if ($i ~ /^#[0-9]+$/) group = $i; if ($i == "!dbg") debug = $(i + 1) }
    if (debug != "") { n++; groups[n] = group; debugs[n] = debug}
}
/^attributes #/ { proven[$2] = / noinline / && / noipa / && /"patchable-function-entry"="2"/ && /"patchable-function-prefix"="16"/ && /"disable-tail-calls"="true"/ }
/^![0-9]+ = .*!DISubprogram\(/ {
    match($0, /scopeLine: [0-9]+/); lines[$1] = substr($0, RSTART + 11, RLENGTH - 11)
    match($0, /file: ![0-9]+/); files[$1] = substr($0, RSTART + 6, RLENGTH - 6)
}
/^![0-9]+ = !DIFile\(/ { match($0, /filename: "[^"]*"/); names[$1] = substr($0, RSTART + 11, RLENGTH - 12) }
END { for (i = 1; i <= n; i++) { f = names[files[debugs[i]]]; gsub(/\\5C|\\\\/, "/", f); print f "\t" lines[debugs[i]] "\t" (proven[groups[i]] ? "yes" : "no") } }
AWK

export work
find "$1/game" "$1/engine" -name '*.cpp.obj' -print0 | xargs -0 -P "$(nproc)" -n 8 bash -c '
    for object in "$@"; do clang -x ir "$object" -S -emit-llvm -Xclang -disable-llvm-passes -o - 2>/dev/null | awk -f "$work/read.awk" > "$work/$(echo "$object" | tr -c "A-Za-z0-9\n" _).tsv"; done' _
cat "$work"/*.tsv > "$work/all"
awk -F '\t' '
    FNR == NR { at = match($1, /(game|engine)\/.*/); key = substr($1, RSTART) ":" $2; if ($3 == "no") bad[key] = 1; else good[key] = 1; next }
    $3 == "yes" { offered++; if (bad[$6]) { print "NOT PROVEN " $1 " " $6; wrong++ } else if (!good[$6]) { print "NOT FOUND " $1 " " $6; wrong++ } }
    END { print offered - wrong " of " offered " functions proven"; exit wrong > 0 }' "$work/all" "$2"
