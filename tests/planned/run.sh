#!/bin/sh
# Feature tests: compile and run the fixtures under tests/planned/. Wired into
# `make feature-test` and `make check`; mirrors the positive-case conventions
# of tests/e2e.sh and adds compile-error fixtures. See tests/planned/README.md.
#
# Usage: sh tests/planned/run.sh [chic] [filter]
#   chic     compiler driver (default: ./chic at the repository root)
#   filter   optional substring matched against the case path
#
# Positive single-file case:
#   <feature>/test-*.chi            entry source
#   <feature>/test-*.out            expected stdout (required)
#   <feature>/test-*.args           runtime arguments (optional)
#   <feature>/test-*.in             stdin (optional)
#   <feature>/test-*.status         expected exit status (optional, default 0)
#   <feature>/test-*.err            expected stderr (optional, default empty)
#   <feature>/test-*.compile.args   extra compiler flags (optional)
#
# Positive multi-file (imports) case:
#   <feature>/<case>/main.chi       entry source
#   <feature>/<case>/main.out       expected stdout (required)
#   <feature>/<case>/main.args      runtime arguments (optional)
#   <feature>/<case>/main.in        stdin (optional)
#   <feature>/<case>/main.status    expected exit status (optional, default 0)
#   <feature>/<case>/main.err       expected stderr (optional, default empty)
#   <feature>/<case>/compile.args   extra compiler flags (optional)
#   other .chi files in the case directory are support files
#
# Compile-error case:
#   errors/<case>/main.chi          entry source
#   errors/<case>/expected-error    substrings that must appear in stderr
#   errors/<case>/compile.args      extra compiler flags (optional)
#   other .chi files in the case directory are support files
#
# expected-error format: one fixed substring per line; blank lines and lines
# starting with '#' are ignored. Matching is case-insensitive, and every listed
# substring must be present in the compiler's stderr. The compile must exit
# non-zero. No .out file is used for compile-error cases.
#
# compile.args is whitespace-separated and is passed to the compiler verbatim
# before the input file. The runner executes the compiler from the repository
# root, so relative -I paths in compile.args are repository-root-relative.

root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
repo=$(CDPATH= cd -- "$root/../.." && pwd) || exit 1

chic=${1:-"$repo/chic"}
filter=${2:-}

case $chic in
	/*) ;;
	*) chic="$(pwd)/$chic" ;;
esac

[ -x "$chic" ] || { printf 'no chic driver: %s\n' "$chic" >&2; exit 1; }

cd "$repo" || exit 1

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT INT TERM

pass=0
fail=0
idx=0

report_pass() {
	printf 'PLAN %s: Passed\n' "$1"
	pass=$((pass + 1))
}

report_fail() {
	printf 'PLAN %s: Failed (%s)\n' "$1" "$2"
	fail=$((fail + 1))
}

run_positive() {
	label=$1
	entry=$2
	base=$3
	cargs=$4

	idx=$((idx + 1))
	key=case$idx
	c0=$tmp/$key.c0
	exe=$tmp/$key

	if [ -f "$cargs" ]; then
		# shellcheck disable=SC2046
		if ! "$chic" $(cat "$cargs") -b -o "$c0" "$entry" > "$tmp/$key.build.out" 2> "$tmp/$key.build.err"; then
			report_fail "$label" "compile failed"
			sed 's/^/  /' "$tmp/$key.build.err"
			return 0
		fi
	else
		if ! "$chic" -b -o "$c0" "$entry" > "$tmp/$key.build.out" 2> "$tmp/$key.build.err"; then
			report_fail "$label" "compile failed"
			sed 's/^/  /' "$tmp/$key.build.err"
			return 0
		fi
	fi

	status_expected=0
	if [ -f "$base.status" ]; then
		status_expected=$(cat "$base.status")
	fi

	if [ -f "$base.in" ]; then
		if [ -f "$base.args" ]; then
			# shellcheck disable=SC2046
			"$exe" $(cat "$base.args") < "$base.in" > "$tmp/$key.out" 2> "$tmp/$key.err"
		else
			"$exe" < "$base.in" > "$tmp/$key.out" 2> "$tmp/$key.err"
		fi
	else
		if [ -f "$base.args" ]; then
			# shellcheck disable=SC2046
			"$exe" $(cat "$base.args") > "$tmp/$key.out" 2> "$tmp/$key.err"
		else
			"$exe" > "$tmp/$key.out" 2> "$tmp/$key.err"
		fi
	fi
	status=$?

	if [ "$status" -ne "$status_expected" ]; then
		report_fail "$label" "exit status $status, expected $status_expected"
		sed 's/^/  /' "$tmp/$key.err"
		return 0
	fi

	if [ ! -f "$base.out" ]; then
		report_fail "$label" "missing $base.out"
		return 0
	fi
	if ! diff -u "$base.out" "$tmp/$key.out" > "$tmp/$key.diff"; then
		report_fail "$label" "stdout mismatch"
		cat "$tmp/$key.diff"
		return 0
	fi

	if [ -f "$base.err" ]; then
		if ! diff -u "$base.err" "$tmp/$key.err" > "$tmp/$key.diff"; then
			report_fail "$label" "stderr mismatch"
			cat "$tmp/$key.diff"
			return 0
		fi
	elif [ -s "$tmp/$key.err" ]; then
		report_fail "$label" "unexpected stderr"
		sed 's/^/  /' "$tmp/$key.err"
		return 0
	fi

	report_pass "$label"
}

run_error() {
	label=$1
	dir=$2

	idx=$((idx + 1))
	key=case$idx
	c0=$tmp/$key.c0

	if [ -f "$dir/compile.args" ]; then
		# shellcheck disable=SC2046
		"$chic" $(cat "$dir/compile.args") -b -o "$c0" "$dir/main.chi" > "$tmp/$key.build.out" 2> "$tmp/$key.err"
	else
		"$chic" -b -o "$c0" "$dir/main.chi" > "$tmp/$key.build.out" 2> "$tmp/$key.err"
	fi
	status=$?

	if [ "$status" -eq 0 ]; then
		report_fail "$label" "compile succeeded, expected failure"
		return 0
	fi

	missing=
	while IFS= read -r raw || [ -n "$raw" ]; do
		line=$(printf '%s\n' "$raw" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
		case $line in
			''|'#'*) continue ;;
		esac
		if ! grep -qiF -e "$line" "$tmp/$key.err"; then
			missing=$line
			break
		fi
	done < "$dir/expected-error"

	if [ -n "$missing" ]; then
		report_fail "$label" "stderr missing expected substring: $missing"
		if [ -s "$tmp/$key.err" ]; then
			sed 's/^/  /' "$tmp/$key.err"
		else
			printf '  (empty stderr)\n'
		fi
		return 0
	fi

	report_pass "$label"
}

find "$root" -type f \( -name 'main.chi' -o -name 'test-*.chi' \) | sort > "$tmp/list"

printf 'Planned feature tests in %s:\n' "$root"
while IFS= read -r infile; do
	rel=${infile#"$root"/}
	dir=$(dirname "$infile")
	base=${infile%.chi}
	name=$(basename "$base")

	if [ -n "$filter" ]; then
		case $rel in
			*"$filter"*) ;;
			*) continue ;;
		esac
	fi

	if [ "$name" = "main" ]; then
		if [ -f "$dir/expected-error" ]; then
			run_error "$rel" "$dir"
		else
			run_positive "$rel" "$infile" "$base" "$dir/compile.args"
		fi
	elif [ ! -f "$dir/expected-error" ]; then
		run_positive "$rel" "$infile" "$base" "$base.compile.args"
	fi
done < "$tmp/list"

printf 'Planned summary: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]
