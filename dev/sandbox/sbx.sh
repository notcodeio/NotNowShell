#!/bin/bash
# usage: sbx.sh <id> '<powershell body>'   runs the body inside the sandbox (lib.ps1 loaded) and prints its output
d="$(dirname "$0")/results/cmd"
printf '. C:\guest\lib.ps1\n%s\n' "$2" > "$d/$1.ps1"
for i in $(seq 1 120); do [ -f "$d/$1.done.txt" ] && break; sleep 1; done
cat "$d/$1.out.txt" 2>/dev/null; cat "$d/$1.err.txt" 2>/dev/null
