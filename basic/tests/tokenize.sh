#!/bin/bash
# Type the same program into the reference BASIC and into ours, and compare the tokenized
# program and the variable tables byte for byte.
#   basic/tests/tokenize.sh FILE...     each FILE is a program listing
cd "$(dirname "$0")/../.."
BIN=${BIN:-./fujibench}
D='[0082]-[0088],[0088]-[008C]'
fail=0
[ -s basic/build/basic.rom ] || { echo "FAIL  basic/build/basic.rom is missing: run basic/build.sh"; exit 1; }
for f in "$@"; do
    # a pause after each line: keys typed while the line is being stored are lost
    text=$(sed 's/$/~/' "$f")
    frames=$((900 + 300 * $(wc -l < "$f")))
    # the tables, then the screen after LIST (the two say READY and errors in different letters)
    run() { A800HW_DUMP="$D" A800HW_TYPE="$text"$'\nLIST\n' $BIN --800 $1 --headless $frames --text 2>&1 |
            sed 's/^dump ....://' | grep -v -i -E '^ *(ready|altirra 8k basic.*|)$' | sed -n '/^  LIST$/,$p'; }
    ref=$(run "")
    our=$(run basic/build/basic.rom)
    last=$(tail -1 "$f" | cut -d' ' -f1)
    grep -q "^  $last " <<< "$our" || our="(the last line, $last, is not in the listing: not enough time to type it?)"
    if [ -n "$ref" ] && [ "$ref" = "$our" ]; then echo "PASS  $f"
    else echo "FAIL  $f"; diff <(echo "$ref" | tr ' ' '\n') <(echo "$our" | tr ' ' '\n') | head -${DIFF_LINES:-12}; fail=$((fail + 1)); fi
done
exit $fail
