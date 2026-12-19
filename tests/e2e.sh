#!/bin/sh
# End-to-end tests: compile Chi sources with `chic -b` and run the resulting
# executables.
#
# For tests/e2e/test-<name>.chi:
#   test-<name>.out     expected stdout (required)
#   test-<name>.args    command line arguments (optional, whitespace separated)
#   test-<name>.in      stdin (optional)
#   test-<name>.status  expected exit status (optional, default 0)
#   test-<name>.err     expected stderr (optional, default empty)
#
# For examples/<name>.chi the same optional sidecar files are honored; stdout
# and stderr are only checked when the sidecar exists.

chic=$1
e2e_dir=$2
examples_dir=${3:-}

[ -x "$chic" ] || { printf 'no chic driver: %s\n' "$chic" >&2; exit 1; }
[ -d "$e2e_dir" ] || { printf 'no e2e directory: %s\n' "$e2e_dir" >&2; exit 1; }

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT INT TERM

pass=0
fail=0

report_pass() {
	printf 'E2E %s: Passed\n' "$1"
	pass=$((pass + 1))
}

report_fail() {
	printf 'E2E %s: Failed (%s)\n' "$1" "$2"
	fail=$((fail + 1))
}

# run_case <label> <infile> <base> <require-stdout>
run_case() {
	name=$1
	infile=$2
	base=$3
	require_out=$4

	c0=$tmp/$name.c0
	exe=$tmp/$name

	if ! "$chic" -b -o "$c0" "$infile" > "$tmp/$name.build.out" 2> "$tmp/$name.build.err"; then
		report_fail "$name" "compile failed"
		sed 's/^/  /' "$tmp/$name.build.err"
		return
	fi

	status_expected=0
	if [ -f "$base.status" ]; then
		status_expected=$(cat "$base.status")
	fi

	if [ -f "$base.in" ]; then
		if [ -f "$base.args" ]; then
			# shellcheck disable=SC2046
			"$exe" $(cat "$base.args") < "$base.in" > "$tmp/$name.out" 2> "$tmp/$name.err"
		else
			"$exe" < "$base.in" > "$tmp/$name.out" 2> "$tmp/$name.err"
		fi
	else
		if [ -f "$base.args" ]; then
			# shellcheck disable=SC2046
			"$exe" $(cat "$base.args") > "$tmp/$name.out" 2> "$tmp/$name.err"
		else
			"$exe" > "$tmp/$name.out" 2> "$tmp/$name.err"
		fi
	fi
	status=$?

	if [ "$status" -ne "$status_expected" ]; then
		report_fail "$name" "exit status $status, expected $status_expected"
		sed 's/^/  /' "$tmp/$name.err"
		return
	fi

	if [ -f "$base.out" ]; then
		if ! diff -u "$base.out" "$tmp/$name.out" > "$tmp/$name.diff"; then
			report_fail "$name" "stdout mismatch"
			cat "$tmp/$name.diff"
			return
		fi
	elif [ "$require_out" = 1 ]; then
		report_fail "$name" "missing $base.out"
		return
	fi

	if [ -f "$base.err" ]; then
		if ! diff -u "$base.err" "$tmp/$name.err" > "$tmp/$name.diff"; then
			report_fail "$name" "stderr mismatch"
			cat "$tmp/$name.diff"
			return
		fi
	elif [ -s "$tmp/$name.err" ]; then
		report_fail "$name" "unexpected stderr"
		sed 's/^/  /' "$tmp/$name.err"
		return
	fi

	report_pass "$name"
}

printf 'End-to-end tests in %s:\n' "$e2e_dir"
for infile in "$e2e_dir"/test-*.chi; do
	[ -e "$infile" ] || continue
	base=${infile%.chi}
	name=$(basename "$base")
	run_case "$name" "$infile" "$base" 1
done

if [ -n "$examples_dir" ] && [ -d "$examples_dir" ]; then
	printf 'Examples in %s:\n' "$examples_dir"
	for infile in "$examples_dir"/*.chi; do
		[ -e "$infile" ] || continue
		base=${infile%.chi}
		name="example-$(basename "$base")"
		run_case "$name" "$infile" "$base" 0
	done
fi

printf 'E2E summary: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]
