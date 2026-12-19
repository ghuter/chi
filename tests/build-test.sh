#!/bin/sh
# Regenerate snapshot tests: run `test_exe` on every test-*.in in `test_dir`
# and overwrite the matching test-*.out.

test_exe=$1
test_dir=$2

[ -x "$test_exe" ] || { printf 'no executable: %s\n' "$test_exe" >&2; exit 1; }
[ -d "$test_dir" ] || { printf 'no test directory: %s\n' "$test_dir" >&2; exit 1; }

for infile in "$test_dir"/test-*.in; do
	[ -e "$infile" ] || continue
	base=${infile%.in}
	outfile=$base.out
	stderrfile=$base.stderr

	printf '%s' "$(cat "$infile")" | "$test_exe" > "$outfile" 2> "$stderrfile" || {
		printf 'Failed to build %s, see %s\n' "$outfile" "$stderrfile" >&2
		exit 1
	}
	if [ -s "$stderrfile" ]; then
		printf 'Unexpected stderr while building %s, see %s\n' "$outfile" "$stderrfile" >&2
		exit 1
	fi
	rm -f "$stderrfile"
done
