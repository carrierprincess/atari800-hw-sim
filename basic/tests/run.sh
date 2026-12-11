#!/bin/bash
# Type each program into our BASIC and into the simulator's bundled BASIC, RUN it, and compare
# what is on the screen. Ready/error message wording differs between the two and is left out.
cd "$(dirname "$0")/../.."
[ -f basic/build/basic.rom ] || { echo "basic/build/basic.rom is missing: build it first"; exit 1; }
fail=0
for f in "$@"; do
    text=$(sed 's/$/~/' "$f")
    frames=$((1500 + 300 * $(wc -l < "$f")))
    run() { A800HW_TYPE="$text"$'\nRUN\n' ./fujibench --800 $1 --headless $frames --text 2>&1 |
            sed -n '/^  RUN$/,$p' | grep -v -i -E '^ *(ready|stopped at line.*|error.*|)$'; }
    ref=$(run ""); our=$(run basic/build/basic.rom)
    if [ -n "$ref" ] && [ "$ref" = "$our" ]; then echo "PASS  $f   ($(wc -l <<< "$our") screen lines)"
    else echo "FAIL  $f"; diff <(echo "$ref") <(echo "$our") | head -${DIFF_LINES:-12}; fail=$((fail + 1)); fi
done
exit $fail
