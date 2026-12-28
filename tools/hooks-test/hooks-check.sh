#!/usr/bin/env bash
# The hooks of hooks_probe.dll in the real client: scene 1 of ScriptedWorld, off the screen. Nothing leaves the computer. Git Bash.
#
#   hooks-check.sh <ScriptedWorld64.exe, its .hooks beside it> <hooks_probe.dll> <Data folder> <work folder> <hidden-run.exe>
#
# <Data folder> is reached through a junction and not written to. The work folder is made by this script. The lines of the probe are
# printed, and the last line is PASS, exit 0, or FAIL, exit 1.
set -euo pipefail

[[ $# -eq 5 ]] || { sed -n '2,8p' "$0" >&2; exit 2; }
exe="$1"; probe="$2"; data="$3"; work="$4"; hidden="$5"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

[[ ! -e "$work" ]] || { echo "$work exists: give a folder that does not." >&2; exit 2; }
mkdir -p "$work/host"
cp "$probe" "$work/host/WarcraftXL64.dll"

code=0
bash "$here/../scripted-world/run.sh" --exe "$exe" --data "$data" --run "$work/run" --hidden "$hidden" --time 240 \
    --copy "$work/host/WarcraftXL64.dll" --copy "${exe%.exe}.hooks" -- -scene 1 -stay "${HOOKS_STAY:-10000}" || code=$?
echo "the scene ended with $code"
log="$work/run/Logs/Extensions.log"
cat "$log"

if [[ $code -eq 0 ]] && grep -aq 'END' "$log" && ! grep -aq 'FAIL' "$log"; then
    echo PASS
else
    echo FAIL
    exit 1
fi
