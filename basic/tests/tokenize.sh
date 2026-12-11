#!/bin/bash
# Type the same program into the reference BASIC and into ours, and compare the tokenized
# program and the variable tables byte for byte.
#   basic/tests/tokenize.sh FILE...     each FILE is a program listing
cd "$(dirname "$0")/../.."
BIN=${BIN:-./fujibench}
D='[0082]-[0088],[0088]-[008C]'
fail=0
for f in "$@"; do
    # a pause after each line: keys typed while the line is being stored are lost
    text=$(sed 's/$/~/' "$f")
    frames=$((300 + 150 * $(wc -l < "$f")))
    ref=$(A800HW_DUMP="$D" A800HW_TYPE="$text"$'\n' $BIN --800 --headless $frames 2>&1 | grep '^dump' | sed 's/^dump ....://')
    our=$(A800HW_DUMP="$D" A800HW_TYPE="$text"$'\n' $BIN --800 basic/build/basic.rom --headless $frames 2>&1 | grep '^dump' | sed 's/^dump ....://')
    if [ -n "$ref" ] && [ "$ref" = "$our" ]; then echo "PASS  $f"
    else echo "FAIL  $f"; diff <(echo "$ref" | tr ' ' '\n') <(echo "$our" | tr ' ' '\n') | head -${DIFF_LINES:-12}; fail=$((fail + 1)); fi
done
exit $fail
