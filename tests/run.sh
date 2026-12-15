#!/usr/bin/env bash
# Native Linux, requires GCC, libjson-c-dev, Python 3 and curl.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cc=(gcc -std=c11 -Os -Wall -Wextra -Werror)
"${cc[@]}" src/parse.c tests/parse.c -o "$tmp/parser"
"$tmp/parser"
python3 tests/merge_test.py
"${cc[@]}" -D_GNU_SOURCE -DLF_TEST src/*.c "${JSON_LIB:--ljson-c}" -o "$tmp/lf-test"
python3 tests/service.py "$tmp/lf-test"
if command -v prlimit >/dev/null; then
    "${cc[@]}" src/merge.c tests/merge_cli.c -o "$tmp/merge"
    mkdir "$tmp/inputs"
    count=$(awk 'BEGIN {for (i=399999;i>=0;i--) printf "d:d%06d.example.org\n",i}' | \
        prlimit --as=6291456 "$tmp/merge" "$tmp/inputs" 33554432 0 1 | wc -l)
    test "$count" = 400000
    echo "OK: $count names with the sorter's address space limited to 6 MiB"
fi
