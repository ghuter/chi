# Feature test fixtures

This directory holds fixtures for imports, enums, global constant folding +
`chi_init()` runtime initialization, single-statement control flow /
expression statements, and enum use as a generic argument (monomorphized
by-value generics).

The fixtures are wired into `make feature-test`, which is part of `make check`.

## Layout

```
tests/planned/
  README.md
  run.sh                     proposal runner (not in the Makefile)
  imports/<case>/main.chi    multi-file import projects + main.* sidecars
  enums/test-*.chi           single-file positives (+ .out sidecars)
  globals/test-*.chi         single-file positives (+ .out sidecars)
  control-flow/test-*.chi    single-file positives (+ .out sidecars)
  errors/<case>/main.chi     compile-error cases + expected-error
```

## Conventions

### Positive cases

Positive fixtures follow `tests/e2e.sh` conventions:

| File | Meaning |
| --- | --- |
| `test-<name>.chi` (or `<case>/main.chi`) | entry source |
| `test-<name>.out` (or `<case>/main.out`) | expected stdout (required) |
| `.args` | runtime arguments, whitespace separated (optional) |
| `.in` | stdin (optional) |
| `.status` | expected exit status (optional, default `0`) |
| `.err` | expected runtime stderr (optional, default empty) |
| `compile.args` / `<base>.compile.args` | extra compiler flags (optional) |

Single-file positives are named `test-*.chi` so they can be copied directly
into `tests/e2e/`. Multi-file import projects live in a directory with a
`main.chi` entry point; `tests/e2e.sh` is flat today, so `run.sh` shows the
extra discovery needed (`<dir>/main.chi` with sidecars based on `main`).

`compile.args` contains whitespace-separated flags passed to the compiler
driver before the input file. The runner invokes the compiler from the
repository root, so relative paths in `compile.args` are repository-root
relative (for example `-I tests/planned/imports/include-dir/include`). Update
those paths when moving an import fixture. This assumes the driver accepts
`-I DIR`; the `chic` driver needs that option for `imports/include-dir` to
pass.

### Compile-error cases

Each directory under `errors/` contains:

- `main.chi` (the compile entry point) and any support `.chi` files;
- `expected-error`: a list of substrings that must all appear in the compiler's
  stderr;
- optional `compile.args` (same rules as above).

A compile-error case passes when the compiler exits non-zero **and** every
non-empty, non-`#` line of `expected-error` occurs in stderr. Matching is
case-insensitive fixed-string matching (`grep -iF`), so `import cycle` matches
`Import cycle detected: ...`. Diagnostics are intentionally not asserted as
line numbers or full messages.

## Running

From the repository root:

```sh
sh tests/planned/run.sh ./chic                 # all planned fixtures
sh tests/planned/run.sh ./chic imports/        # filter by path substring
sh tests/planned/run.sh ./chic errors/enum-    # filter by path substring
make feature-test                              # same as the first command
```

The runner mirrors `tests/e2e.sh` for positive cases and implements the
`expected-error` check for negative cases. It compiles into `mktemp` files only
and leaves the source tree untouched.

## Fixtures

### Imports

Agreed semantics: `import "path.chi";` is top-level; the namespace is flat;
only `pub` top-level declarations (functions, structs, globals, enums,
signatures, impls, skeletons, definitions) are visible to importers,
transitively through imports; non-`pub` symbols are private (emitted
`static`/mangled in C); paths resolve relative to the importing file and `-I`
directories; import cycles are compile errors.

| Fixture | What it verifies | Expected output |
| --- | --- | --- |
| `imports/simple/main.chi` | Same-directory relative import; importer calls a `pub` function in the flat namespace. | `hello from helper` |
| `imports/pub-api/main.chi` | `pub` function, struct, constant global and module (`signature`, `impl`, `skeleton`, `define`) exported from two files. | `hello from impl` / `hello from skeleton` / `pub api: ok` |
| `imports/transitive/main.chi` | `main` imports `middle`; `middle` imports `leaf`; `pub` symbols of `leaf` are visible transitively to `main`. | `transitive: ok` |
| `imports/same-private-name/main.chi` | `alpha.chi` and `beta.chi` each define a private `helper` function and a private `Point` struct with the same source names; both are importable without a C name collision and each file's calls resolve to its own declarations. | `same-private-name: ok` |
| `imports/relative-path/main.chi` | Import path with a subdirectory (`lib/helper.chi`), then a nested relative import (`extra.chi`) resolved from the importing file's directory. | `relative-path: ok` |
| `imports/include-dir/main.chi` | `-I` search via `compile.args`: `main.chi` imports `util.chi` which is only found under `include/`; `util.chi` then imports `extra.chi` relative to itself. | `include-dir: ok` |
| `imports/pub-enum/main.chi` | Public enum and public struct containing it are exported and used from another file (also depends on enums). | `pub enum: ok` |

### Enums

Agreed semantics: `Couleur :: enum { Rouge; Vert; Bleu; }` with optional
explicit values (`Rouge = 1;`); implicit values start at `0` and continue after
an explicit value; underlying type is `i32`; member access is
`Couleur.Rouge`; the enum is a distinct type that supports comparisons between
values of the same enum and explicit casts `as i32` / `as Couleur`. It is
usable as a type in structs, function parameters/returns and generic
arguments.

| Fixture | What it verifies | Expected output / status |
| --- | --- | --- |
| `enums/test-enums-basic.chi` | Declaration, member access, implicit values `0..2`, enum variable, enum parameter/return, same-enum `==`/`!=`, `enum as i32`, `sizeof(Couleur) == 4`. | `rouge` / `vert` / `bleu` / `enums: ok` |
| `enums/test-enums-explicit.chi` | Explicit values, default `0` for the first member, continuation after an explicit value (`5`, `6`, `10`, `11`), `i32 as Enum` cast. | `warn` / `retry` / `fatal` / `enums: explicit ok` |
| `enums/test-enums-casts.chi` | Explicit casts both ways, roundtrip, function-boundary casts, `is`-style comparison helper, integer arithmetic after `as i32`. | `enums: casts ok` |
| `enums/test-enums-struct.chi` | Enum as a struct field: struct literal, field read/write, struct passed to and returned from functions. | `green` / `enums: struct ok` |
| `enums/test-enums-generic-arg.chi` | Enum as a generic argument (`impl Tagger [Couleur]`) with a by-value generic struct field and by-value generic parameters. **Depends on monomorphized by-value generics**; matches the acceptance-test shape named in `docs/monomorphization-plan.md`. | `enums: generic arg ok` |
| `enums/test-enums-status.chi` | `enum as i32` used as `main`'s return value; exercises the `.status` sidecar. | exit status `3`, empty stdout |

Notes:

- Casts of a member/field expression are parenthesized in the fixtures
  (`(Couleur.Bleu) as i32`), matching the existing grammar, which accepts
  `(expr) as Type` (for example `(p.x) as i32`); the unparenthesized
  `Couleur.Bleu as i32` form is not assumed.
- Only `==` and `!=` are asserted for enum comparisons. Relational operators
  (`<`, `>`, ...) on enums are not assumed by these fixtures.

### Globals

Agreed semantics: constant global initializers fold references to earlier
constants and to arithmetic/casts/`sizeof`/struct literals; non-constant
initializers (including calls, struct literals with call fields and mutable
globals initialized by calls) are assigned by a generated `chi_init()` called
at the start of `main`; dynamic globals are zero-initialized before `chi_init()`
and initialized in source declaration order; a later initializer's helper sees
earlier runtime-initialized globals. Directly referring to a later global from
an initializer is still a compile error (not asserted here).

| Fixture | What it verifies | Expected output |
| --- | --- | --- |
| `globals/test-globals-fold.chi` | `N :: 10; M :: N * 2;`, nested arithmetic, unary minus, shift, `sizeof(i32)`/`sizeof(Point)` in constants, narrowing/widening casts, struct literal with constant fields, string constant. | `globals` / `globals fold: ok` |
| `globals/test-globals-runtime-init.chi` | Runtime initializers for an immutable scalar, an expression mixing a call with a constant global, an immutable struct with call fields, and a mutable global initialized by a call; `chi_init()` runs before `main`; mutable global is writable afterwards. | `globals runtime init: ok` |
| `globals/test-globals-order.chi` | Source-order execution of dynamic initializers (`step_log == 1234`), and a later initializer whose helper reads an earlier runtime-initialized global (`base` then `scaled :: scale()`). | `globals order: ok` |
| `globals/test-globals-zero-before-init.chi` | Documents the current deterministic rule: an earlier initializer's helper reading a later dynamic global observes the zero value (`0`), while the later initializer still receives its value (`42`). Advisory/documentation fixture, not recommended style; remove or adapt if the rule changes. | `globals zero-before-init: ok` |

Notes:

- Fixtures assert observable runtime behavior only; they do not inspect the
  generated C for `chi_init()` or `static`/mangled names directly.
- Field access on a global struct (for example using `ORIGIN.x` inside another
  global initializer) is not asserted to be constant-foldable; `ORIGIN.x` is
  only read at runtime.

### Control flow and expression statements

Agreed syntax: single-statement bodies without braces for `if`/`else`/`for`/
`while`; canonical loop forms are `for i := 0; i < n; i += 1 stmt;` and
`while cond stmt;` (no `;` between the step/condition and the single-statement
body); calls and assignments remain statements; bare expression statements
such as `a + b;`, `x as i32;` and `p.x;` are allowed; struct literals in
conditions are parenthesized; `while`, `break` and `continue` are in scope.

| Fixture | What it verifies | Expected output |
| --- | --- | --- |
| `control-flow/test-control-if-single.chi` | `if`/`else if`/`else` single-statement bodies, dangling-`else` binding to the nearest `if`, unary minus in a return, call statements as `if`/`else` bodies. | `flag set` / `flag clear` / `control: if single ok` |
| `control-flow/test-control-for-single.chi` | Canonical single-statement `for` bodies, nested single-statement `for` loops, call statement as a loop body, block bodies alongside single-statement bodies. | `control: for single ok` |
| `control-flow/test-control-while.chi` | `while` with block and single-statement bodies, `break` inside a loop, `continue` inside a `for` body. | `control: while ok` |
| `control-flow/test-control-expr-stmts.chi` | Call statements, assignment statements, bare expression statements (`n + 1;`, `n as i64;`, `n as i32;`, `p.x;`), and statement bodies in single-statement `if`/`for`. | `control: expr stmts ok` |
| `control-flow/test-control-struct-cond.chi` | Parenthesized struct literal in `if` and `while` conditions (`(Point { ... }).x`), plus a struct literal as a call argument inside a condition. | `control: struct cond ok` |

## Compile-error cases

`expected-error` substrings below are intentionally minimal and reflect the
diagnostic phrases agreed with the implementation lead. If wording changes,
update the fixture's `expected-error` file; runner matching is case-insensitive
fixed-string.

| Case | Trigger | Expected substrings |
| --- | --- | --- |
| `errors/import-private-fn` | Importer calls non-`pub` `secret()` from `helper.chi`. | `secret`, `private` |
| `errors/import-private-struct` | Importer uses non-`pub` `Secret` struct from `helper.chi`. | `Secret`, `private` |
| `errors/import-private-transitive` | Importer reaches a non-`pub` `hidden()` in a transitively imported file. | `hidden`, `private` |
| `errors/import-cycle` | `main.chi -> a.chi -> b.chi -> a.chi`. | `import cycle`, `a.chi` |
| `errors/import-missing` | Imports `"missing.chi"`, which is not found relative to the importer or `-I`. | `missing.chi`, `not found` |
| `errors/enum-unknown-member` | `Couleur.Violet` where `Violet` is not a member. | `Violet`, `member` |
| `errors/enum-mixed-compare` | `Couleur.Rouge == Taille.Grand`. | `different enum` |
| `errors/enum-no-cast-int-to-enum` | `c : Couleur = 1;` without `as Couleur`. | `explicit cast` |
| `errors/enum-no-cast-enum-to-int` | `n : i32 = Couleur.Vert;` without `as i32`. | `explicit cast` |
| `errors/control-break-outside-loop` | `break;` in `main` outside any loop. | `break`, `loop` |
| `errors/control-continue-outside-loop` | `continue;` in `main` outside any loop. | `continue`, `loop` |

## Integration notes

1. **Single-file positives** (`enums/`, `globals/`, `control-flow/`): copy the
   `test-*.chi` files and their sidecars into `tests/e2e/`. `tests/e2e.sh`
   picks them up unchanged. (Keep `test-enums-generic-arg.chi` out until
   by-value monomorphization lands.)
2. **Import positives** (`imports/<case>/`): either extend `tests/e2e.sh` to
   also discover subdirectories containing `main.chi` and pass `compile.args`,
   or move the directories under `tests/e2e/` and add that discovery loop
   there. When moving `imports/include-dir`, update the `-I` path in its
   `compile.args` to the new location and make sure the driver accepts
   `-I DIR`.
3. **Compile-error cases** (`errors/<case>/`): use the `run_error` logic from
   `run.sh` in a new `tests/test-compile-errors.sh` (or an extension of the e2e
   runner): compile `main.chi`, require a non-zero exit code, and require every
   `expected-error` substring to appear in stderr. These should not be copied
   into `tests/e2e/` as-is, because `tests/e2e.sh` expects successful builds.
4. **Makefile**: not modified. Once the runners are in place, `check` could add
   the error-test target; the planned runner itself is meant to be superseded
   by the permanent e2e/error tests as fixtures move.

## Open assumptions / not covered

- Duplicate `pub` names exported from two imported files are not tested;
  conflict handling is unspecified.
- Relational (`<`, `<=`, `>`, `>=`) comparisons between enums are not asserted.
- Enum values in expanded constant folding (an enum member used in a global
  constant initializer) are not asserted; `sizeof(Couleur)` is asserted in
  `test-enums-basic.chi`.
- Field access on a constant global struct inside another global initializer
  is not asserted to fold.
- The `pub` module re-export forms tested are `signature`, `impl`, `skeleton`
  and `define`; nested module parameters across imports are left to the
  existing module tests.
- `test-enums-generic-arg.chi` uses source syntax only (`signature`, `impl
  [Couleur]`, by-value `T` fields/params); generated names are not asserted.
  The plan in `docs/monomorphization-plan.md` names this fixture as a direct
  acceptance test, so it should only need adaptation if surface syntax changes.
