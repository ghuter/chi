#!/bin/sh
# Compile every generated C0 snapshot with the system C compiler. This checks
# that codegen produces valid C, not only the expected text.

gen=$1
test_dir=$2

[ -x "$gen" ] || { printf 'no generator: %s\n' "$gen" >&2; exit 1; }
[ -d "$test_dir" ] || { printf 'no test directory: %s\n' "$test_dir" >&2; exit 1; }
[ "${CC:-cc}" != "" ] || { printf 'no C compiler found\n' >&2; exit 1; }

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT INT TERM

pass=0
fail=0

printf 'Compile generated C from %s:\n' "$test_dir"

for infile in "$test_dir"/test-*.in; do
	[ -e "$infile" ] || continue
	name=$(basename "${infile%.in}")
	c0=$tmp/$name.c0
	obj=$tmp/$name.o

	if ! "$gen" < "$infile" > "$c0" 2> "$tmp/$name.gen.err"; then
		printf 'Compile %s: Failed (gen error)\n' "$name"
		sed 's/^/  /' "$tmp/$name.gen.err"
		fail=$((fail + 1))
		continue
	fi

	if "${CC:-cc}" -std=gnu11 -Wno-builtin-declaration-mismatch -c -x c "$c0" -o "$obj" 2> "$tmp/$name.cc.err"; then
		printf 'Compile %s: Passed\n' "$name"
		pass=$((pass + 1))
	else
		printf 'Compile %s: Failed\n' "$name"
		sed 's/^/  /' "$tmp/$name.cc.err"
		fail=$((fail + 1))
	fi
done

printf '%s: %d passed, %d failed\n' "$test_dir (compile)" "$pass" "$fail"
[ "$fail" -eq 0 ]
