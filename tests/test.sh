#!/bin/sh
# Snapshot tests: run `test_exe` on every test-*.in in `test_dir` and compare
# stdout with the matching test-*.out. Fails on non-zero status or stderr.

test_exe=$1
test_dir=$2

[ -x "$test_exe" ] || { printf 'no executable: %s\n' "$test_exe" >&2; exit 1; }
[ -d "$test_dir" ] || { printf 'no test directory: %s\n' "$test_dir" >&2; exit 1; }

pass=0
fail=0

printf 'Test %s on %s:\n' "$test_exe" "$test_dir"

for infile in "$test_dir"/test-*.in; do
	[ -e "$infile" ] || continue
	base=${infile%.in}
	name=$(basename "$base")
	outfile=$base.out
	resfile=$base.res
	errfile=$base.err
	stderrfile=$base.stderr

	if [ ! -f "$outfile" ]; then
		printf 'Test %s: Failed (missing %s)\n' "$name" "$outfile"
		fail=$((fail + 1))
		continue
	fi

	# Keep the historical invocation (strip trailing newlines) so snapshots
	# stay platform independent.
	printf '%s' "$(cat "$infile")" | "$test_exe" > "$resfile" 2> "$stderrfile"
	status=$?

	if [ "$status" -ne 0 ]; then
		printf 'Test %s: Failed (exit status %d, see %s)\n' "$name" "$status" "$stderrfile"
		fail=$((fail + 1))
		continue
	fi

	if [ -s "$stderrfile" ]; then
		cp "$stderrfile" "$errfile"
		printf 'Test %s: Failed (unexpected stderr, see %s)\n' "$name" "$errfile"
		fail=$((fail + 1))
		continue
	fi

	if diff -u "$outfile" "$resfile" > "$errfile"; then
		printf 'Test %s: Passed\n' "$name"
		rm -f "$resfile" "$errfile" "$stderrfile"
		pass=$((pass + 1))
	else
		printf 'Test %s: Failed, see %s\n' "$name" "$errfile"
		fail=$((fail + 1))
	fi
done

printf '%s: %d passed, %d failed\n' "$test_dir" "$pass" "$fail"
[ "$fail" -eq 0 ]
