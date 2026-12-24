#!/bin/sh
# Self-hosted compiler test suite.
#
# Covers:
#   - positive language/module/globals/imports/stdlib tests under tests/positive
#   - negative diagnostic tests under tests/negative (location + message + no output)
#   - core repository examples/e2e/planned fixtures supported by the subset
#   - standalone compilation of the non-generic std modules
#   - self-hosting: compile selfhost/src/main.chi with the bootstrap-built
#     compiler, build the second generation, and use it to compile a test and
#     its own source again (second/third generation C must match)
#   - --debug tracing and stdin input
#   - the selfhost/chic shell driver
#
# Usage: sh selfhost/tests/run.sh   (from anywhere)

set -u

tests_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
selfhost=$(CDPATH= cd -- "$tests_dir/.." && pwd) || exit 1
repo=$(CDPATH= cd -- "$selfhost/.." && pwd) || exit 1
compiler=${CHIC_SELF:-"$selfhost/build/chic-self"}
driver="$selfhost/chic"
runtime="$repo/runtime/c0.h"

[ -x "$compiler" ] || {
	printf 'compiler not built: %s\n' "$compiler" >&2
	printf 'run: make -C selfhost\n' >&2
	exit 1
}

cd "$repo" || exit 1

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT INT TERM

pass=0
fail=0
idx=0

report_pass() {
	printf 'SELFHOST %s: Passed\n' "$1"
	pass=$((pass + 1))
}

report_fail() {
	printf 'SELFHOST %s: Failed (%s)\n' "$1" "$2"
	fail=$((fail + 1))
}

cc_c() {
	cc -std=gnu11 -Wno-builtin-declaration-mismatch -x c "$1" -o "$2" 2>"$tmp/cc.err"
}

# run_positive <label> <entry> <base> <extra-args>
run_positive() {
	rp_label=$1
	rp_entry=$2
	rp_base=$3
	rp_extra=$4

	idx=$((idx + 1))
	rp_key=case$idx
	rp_c=$tmp/$rp_key.c
	rp_exe=$tmp/$rp_key

	# shellcheck disable=SC2086
	if ! "$compiler" -I "$repo" --runtime "$runtime" $rp_extra -o "$rp_c" "$rp_entry" >"$tmp/$rp_key.build.out" 2>"$tmp/$rp_key.build.err"; then
		report_fail "$rp_label" "compile failed"
		sed 's/^/  /' "$tmp/$rp_key.build.err" | head -10
		return
	fi
	if ! cc_c "$rp_c" "$rp_exe"; then
		report_fail "$rp_label" "C compilation failed"
		sed 's/^/  /' "$tmp/cc.err" | head -10
		return
	fi

	rp_expected_status=0
	[ -f "$rp_base.status" ] && rp_expected_status=$(cat "$rp_base.status")

	if [ -f "$rp_base.in" ]; then
		if [ -f "$rp_base.args" ]; then
			# shellcheck disable=SC2046
			"$rp_exe" $(cat "$rp_base.args") < "$rp_base.in" >"$tmp/$rp_key.out" 2>"$tmp/$rp_key.err"
		else
			"$rp_exe" < "$rp_base.in" >"$tmp/$rp_key.out" 2>"$tmp/$rp_key.err"
		fi
	else
		if [ -f "$rp_base.args" ]; then
			# shellcheck disable=SC2046
			"$rp_exe" $(cat "$rp_base.args") >"$tmp/$rp_key.out" 2>"$tmp/$rp_key.err"
		else
			"$rp_exe" >"$tmp/$rp_key.out" 2>"$tmp/$rp_key.err"
		fi
	fi
	rp_status=$?

	if [ "$rp_status" -ne "$rp_expected_status" ]; then
		report_fail "$rp_label" "exit status $rp_status, expected $rp_expected_status"
		sed 's/^/  /' "$tmp/$rp_key.err" | head -10
		return
	fi
	if [ ! -f "$rp_base.out" ]; then
		report_fail "$rp_label" "missing expected output $rp_base.out"
		return
	fi
	if ! diff -u "$rp_base.out" "$tmp/$rp_key.out" >"$tmp/$rp_key.diff"; then
		report_fail "$rp_label" "stdout mismatch"
		head -20 "$tmp/$rp_key.diff" | sed 's/^/  /'
		return
	fi
	if [ -f "$rp_base.err" ]; then
		if ! diff -u "$rp_base.err" "$tmp/$rp_key.err" >"$tmp/$rp_key.diff"; then
			report_fail "$rp_label" "stderr mismatch"
			head -20 "$tmp/$rp_key.diff" | sed 's/^/  /'
			return
		fi
	elif [ -s "$tmp/$rp_key.err" ]; then
		report_fail "$rp_label" "unexpected stderr"
		sed 's/^/  /' "$tmp/$rp_key.err" | head -10
		return
	fi
	report_pass "$rp_label"
}

# run_negative <label> <entry> <expected-substrings-file>
run_negative() {
	rn_label=$1
	rn_entry=$2
	rn_exp=$3

	idx=$((idx + 1))
	rn_key=neg$idx
	rn_c=$tmp/$rn_key.c
	rm -f "$rn_c"

	if "$compiler" -I "$repo" --runtime "$runtime" -o "$rn_c" "$rn_entry" >"$tmp/$rn_key.out" 2>"$tmp/$rn_key.err"; then
		report_fail "$rn_label" "compile succeeded, expected failure"
		return
	fi
	if [ -e "$rn_c" ]; then
		report_fail "$rn_label" "output file left behind after error"
		return
	fi
	if ! grep -Eq ':[0-9]+:[0-9]+: error: ' "$tmp/$rn_key.err"; then
		report_fail "$rn_label" "diagnostic lacks file:line:col: error:"
		sed 's/^/  /' "$tmp/$rn_key.err" | head -10
		return
	fi
	if grep -q 'Segmentation fault\|internal error' "$tmp/$rn_key.err"; then
		report_fail "$rn_label" "compiler crashed or reported internal error"
		sed 's/^/  /' "$tmp/$rn_key.err" | head -10
		return
	fi
	while IFS= read -r rn_raw || [ -n "$rn_raw" ]; do
		rn_line=$(printf '%s\n' "$rn_raw" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
		case $rn_line in
		''|'#'*) continue ;;
		esac
		if ! grep -qiF -e "$rn_line" "$tmp/$rn_key.err"; then
			report_fail "$rn_label" "stderr missing expected substring: $rn_line"
			sed 's/^/  /' "$tmp/$rn_key.err" | head -10
			return
		fi
	done < "$rn_exp"
	report_pass "$rn_label"
}

# run_repo_case <label> <entry> <base> [extra-args]
run_repo_case() {
	rr_extra=$4
	if [ -z "$rr_extra" ] && [ -f "$3.compile.args" ]; then
		rr_extra=$(cat "$3.compile.args")
	fi
	run_positive "$1" "$2" "$3" "$rr_extra"
}

# ---------------------------------------------------------------------------
# Positive tests under selfhost/tests/positive
# ---------------------------------------------------------------------------

printf '== Selfhost positive tests ==\n'
for rp_in in selfhost/tests/positive/test-*.chi; do
	[ -f "$rp_in" ] || continue
	rp_name=$(basename "$rp_in" .chi)
	run_positive "positive/$rp_name" "$rp_in" "${rp_in%.chi}" ""
done
run_positive "positive/imports" selfhost/tests/positive/imports/main.chi selfhost/tests/positive/imports/main ""

# ---------------------------------------------------------------------------
# Negative tests under selfhost/tests/negative
# ---------------------------------------------------------------------------

printf '== Selfhost negative tests ==\n'
for rn_exp in selfhost/tests/negative/*.expected; do
	[ -f "$rn_exp" ] || continue
	rn_base=${rn_exp%.expected}
	[ -f "$rn_base.chi" ] || continue
	run_negative "negative/$(basename "$rn_base")" "$rn_base.chi" "$rn_exp"
done
for rn_dir in selfhost/tests/negative/*/; do
	[ -f "$rn_dir/expected" ] || continue
	rn_name=$(basename "$rn_dir")
	run_negative "negative/$rn_name" "$rn_dir/main.chi" "$rn_dir/expected"
done

# ---------------------------------------------------------------------------
# Core repository examples, e2e fixtures and planned fixtures
# ---------------------------------------------------------------------------

printf '== Repository examples and e2e tests ==\n'
for rr_name in hello control-flow operators structs enums interop; do
	run_repo_case "examples/$rr_name" "examples/$rr_name.chi" "examples/$rr_name" ""
done

for rr_name in test-hello test-language test-structs test-operators test-args \
	test-control test-fib test-pub test-self-call test-modules; do
	run_repo_case "e2e/$rr_name" "tests/e2e/$rr_name.chi" "tests/e2e/$rr_name" ""
done

printf '== Planned feature fixtures ==\n'
for rr_in in tests/planned/globals/test-*.chi tests/planned/enums/test-*.chi tests/planned/control-flow/test-*.chi; do
	[ -f "$rr_in" ] || continue
	case $rr_in in
	*generic*) continue ;;
	esac
	rr_name=$(basename "$rr_in" .chi)
	rr_dir=$(dirname "$rr_in")
	run_repo_case "planned/$(basename "$rr_dir")/$rr_name" "$rr_in" "${rr_in%.chi}" ""
done
for rr_dir in tests/planned/imports/*/; do
	[ -f "$rr_dir/main.chi" ] || continue
	rr_name=$(basename "$rr_dir")
	rr_extra=""
	[ -f "$rr_dir/compile.args" ] && rr_extra=$(cat "$rr_dir/compile.args")
	run_repo_case "planned/imports/$rr_name" "$rr_dir/main.chi" "$rr_dir/main" "$rr_extra"
done
for rr_dir in tests/planned/errors/*/; do
	[ -f "$rr_dir/expected-error" ] || continue
	run_negative "planned-errors/$(basename "$rr_dir")" "$rr_dir/main.chi" "$rr_dir/expected-error"
done

# ---------------------------------------------------------------------------
# Standalone std module compilation (non-generic modules)
# ---------------------------------------------------------------------------

printf '== Standard library modules ==\n'
for std_mod in mem str io buf fs map rawvec arena; do
	idx=$((idx + 1))
	std_key=std_$idx
	std_c=$tmp/$std_key.c
	std_o=$tmp/$std_key.o
	std_label="stdlib/$std_mod"
	if ! "$compiler" -I "$repo" --runtime "$runtime" -o "$std_c" "std/$std_mod.chi" >"$tmp/$std_key.out" 2>"$tmp/$std_key.err"; then
		report_fail "$std_label" "compile failed"
		sed 's/^/  /' "$tmp/$std_key.err" | head -5
		continue
	fi
	if ! cc -std=gnu11 -Wno-builtin-declaration-mismatch -c -x c "$std_c" -o "$std_o" 2>"$tmp/$std_key.ccerr"; then
		report_fail "$std_label" "C compilation failed"
		sed 's/^/  /' "$tmp/$std_key.ccerr" | head -5
		continue
	fi
	report_pass "$std_label"
done

# ---------------------------------------------------------------------------
# Self-hosting
# ---------------------------------------------------------------------------

printf '== Self-hosting ==\n'
gen2_c=$tmp/chic-self.gen2.c0
gen2=$tmp/chic-self.gen2
gen3_c=$tmp/chic-self.gen3.c0
gen3=$tmp/chic-self.gen3
sh_test_entry=selfhost/tests/positive/test-core.chi
sh_test_out=selfhost/tests/positive/test-core.out

idx=$((idx + 1))
if "$compiler" -I "$repo" --runtime "$runtime" -o "$gen2_c" selfhost/src/main.chi >"$tmp/sh1.out" 2>"$tmp/sh1.err"; then
	report_pass "selfhost/gen2-compile"
else
	report_fail "selfhost/gen2-compile" "stage-1 compiler failed on its own source"
	sed 's/^/  /' "$tmp/sh1.err" | head -10
fi

if [ -f "$gen2_c" ] && cc_c "$gen2_c" "$gen2"; then
	report_pass "selfhost/gen2-build"
else
	report_fail "selfhost/gen2-build" "C compilation of stage-2 compiler failed"
	sed 's/^/  /' "$tmp/cc.err" | head -10
fi

if [ -x "$gen2" ]; then
	idx=$((idx + 1))
	g2_c=$tmp/${idx}_g2test.c
	g2_exe=$tmp/${idx}_g2test
	if "$gen2" -I "$repo" --runtime "$runtime" -o "$g2_c" "$sh_test_entry" 2>"$tmp/g2test.err" && cc_c "$g2_c" "$g2_exe" && "$g2_exe" >"$tmp/g2test.out" 2>"$tmp/g2test.rerr" && diff -u "$sh_test_out" "$tmp/g2test.out" >/dev/null; then
		report_pass "selfhost/gen2-compiles-test"
	else
		report_fail "selfhost/gen2-compiles-test" "second-generation compiler failed on test"
		sed 's/^/  /' "$tmp/g2test.err" | head -10
	fi

	idx=$((idx + 1))
	if "$gen2" -I "$repo" --runtime "$runtime" -o "$gen3_c" selfhost/src/main.chi >"$tmp/sh3.out" 2>"$tmp/sh3.err" && cmp -s "$gen2_c" "$gen3_c"; then
		report_pass "selfhost/self-compile-fixed-point"
	else
		report_fail "selfhost/self-compile-fixed-point" "stage-2 vs stage-3 C differs or compile failed"
		sed 's/^/  /' "$tmp/sh3.err" | head -10
	fi

	if [ -f "$gen3_c" ] && cc_c "$gen3_c" "$gen3"; then
		idx=$((idx + 1))
		g3_c=$tmp/${idx}_g3test.c
		g3_exe=$tmp/${idx}_g3test
		if "$gen3" -I "$repo" --runtime "$runtime" -o "$g3_c" "$sh_test_entry" 2>"$tmp/g3test.err" && cc_c "$g3_c" "$g3_exe" && "$g3_exe" >"$tmp/g3test.out" 2>"$tmp/g3test.rerr" && diff -u "$sh_test_out" "$tmp/g3test.out" >/dev/null; then
			report_pass "selfhost/gen3-compiles-test"
		else
			report_fail "selfhost/gen3-compiles-test" "third-generation compiler failed on test"
			sed 's/^/  /' "$tmp/g3test.err" | head -10
		fi
	else
		report_fail "selfhost/gen3-build" "C compilation of stage-3 compiler failed"
	fi
else
	report_fail "selfhost/gen2-compiles-test" "second-generation compiler not built"
	report_fail "selfhost/self-compile-fixed-point" "second-generation compiler not built"
	report_fail "selfhost/gen3-build" "second-generation compiler not built"
fi

# ---------------------------------------------------------------------------
# Debug tracing, stdin and shell driver
# ---------------------------------------------------------------------------

printf '== CLI features ==\n'
idx=$((idx + 1))
dbg_key=$idx
dbg_c=$tmp/${dbg_key}_dbg.c
dbg_plain=$tmp/${dbg_key}_plain.c
if "$compiler" -I "$repo" --runtime "$runtime" -o "$dbg_plain" "$sh_test_entry" 2>"$tmp/dbgp.err" \
	&& "$compiler" -d -I "$repo" --runtime "$runtime" -o "$dbg_c" "$sh_test_entry" >"$tmp/dbg.out" 2>"$tmp/dbg.err" \
	&& grep -q '^\[debug\] token ' "$tmp/dbg.err" \
	&& grep -q '^\[debug\] ast ' "$tmp/dbg.err" \
	&& grep -q '^\[debug\] phase: ' "$tmp/dbg.err" \
	&& cmp -s "$dbg_c" "$dbg_plain"; then
	report_pass "cli/debug-trace"
else
	report_fail "cli/debug-trace" "--debug missing trace or changed generated C"
fi

idx=$((idx + 1))
stdin_c=$tmp/${idx}_stdin.c
stdin_exe=$tmp/${idx}_stdin
if cat "$sh_test_entry" | "$compiler" -I "$repo" --runtime "$runtime" >"$stdin_c" 2>"$tmp/stdin.err" \
	&& cc_c "$stdin_c" "$stdin_exe" \
	&& "$stdin_exe" >"$tmp/stdin.out" 2>"$tmp/stdin.rerr" \
	&& diff -u "$sh_test_out" "$tmp/stdin.out" >/dev/null; then
	report_pass "cli/stdin"
else
	report_fail "cli/stdin" "compiling from stdin failed"
fi

idx=$((idx + 1))
if printf 'main :: fun () i32 {\n\tx := nope;\n\treturn 0;\n}\n' | "$compiler" -I "$repo" --runtime "$runtime" -o "$tmp/${idx}_bad.c" >"$tmp/stdinbad.out" 2>"$tmp/stdinbad.err"; then
	report_fail "cli/stdin-diagnostic" "invalid stdin compiled successfully"
elif grep -q '<stdin>:2:7: error: ' "$tmp/stdinbad.err" && [ ! -e "$tmp/${idx}_bad.c" ]; then
	report_pass "cli/stdin-diagnostic"
else
	report_fail "cli/stdin-diagnostic" "missing <stdin>:line:col diagnostic"
fi

idx=$((idx + 1))
drv_c=$tmp/${idx}_drv.c0
drv_exe=${drv_c%.c0}
if "$driver" -b -I "$repo" -o "$drv_c" selfhost/tests/positive/test-globals.chi >"$tmp/drv.out" 2>"$tmp/drv.err" \
	&& "$drv_exe" >"$tmp/drvrun.out" 2>"$tmp/drvrun.err" \
	&& diff -u selfhost/tests/positive/test-globals.out "$tmp/drvrun.out" >/dev/null; then
	report_pass "cli/chic-driver"
else
	report_fail "cli/chic-driver" "selfhost/chic driver build/run failed"
	sed 's/^/  /' "$tmp/drv.err" | head -10
fi

idx=$((idx + 1))
drv_inc_c=$tmp/${idx}_drvinc.c0
drv_inc_exe=${drv_inc_c%.c0}
if "$driver" -b -I tests/planned/imports/include-dir/include -o "$drv_inc_c" tests/planned/imports/include-dir/main.chi >"$tmp/drvinc.out" 2>"$tmp/drvinc.err" \
	&& "$drv_inc_exe" | grep -q 'include-dir: ok'; then
	report_pass "cli/chic-driver-include"
else
	report_fail "cli/chic-driver-include" "driver -I include directory failed"
	sed 's/^/  /' "$tmp/drvinc.err" | head -10
fi

idx=$((idx + 1))
if CHI_INCLUDES="tests/planned/imports/include-dir/include" "$compiler" -I "$repo" --runtime "$runtime" -o "$tmp/${idx}_env.c" tests/planned/imports/include-dir/main.chi >"$tmp/env.out" 2>"$tmp/env.err" \
	&& cc_c "$tmp/${idx}_env.c" "$tmp/${idx}_env" \
	&& "$tmp/${idx}_env" | grep -q 'include-dir: ok'; then
	report_pass "cli/env-includes"
else
	report_fail "cli/env-includes" "CHI_INCLUDES handling failed"
	sed 's/^/  /' "$tmp/env.err" | head -10
fi

idx=$((idx + 1))
if "$compiler" --tokens -I "$repo" --runtime "$runtime" -o "$tmp/${idx}_tok.c" examples/hello.chi >"$tmp/tok.out" 2>"$tmp/tok.err" \
	&& grep -q '^\[debug\] token ' "$tmp/tok.err" \
	&& [ -s "$tmp/${idx}_tok.c" ]; then
	report_pass "cli/tokens-flag"
else
	report_fail "cli/tokens-flag" "--tokens did not dump tokens or failed to compile"
fi

printf 'Selfhost summary: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]
