# Self-hosted Chi compiler

This directory contains a real, self-hosting compiler for the core Chi
language, written in Chi.  It is an independent implementation: it does not
call, link against, or shell out to the existing C compiler in `../src` or the
root `../chic` driver.  The root compiler is only used once, as a **bootstrap**
to build the first native `build/chic-self` binary.

The compiler is a traditional four-stage pipeline:

| File | Role |
| --- | --- |
| `src/util.chi` | allocation, buffer/string/path helpers, primitive type tables, diagnostics |
| `src/ast.chi` | tokens, AST nodes, symbols/types/modules, shared compiler context |
| `src/lexer.chi` | tokenizer with line/column tracking, comments, literals, operator table |
| `src/parser.chi` | recursive-descent parser producing the AST |
| `src/analyze.chi` | symbol collection, import visibility, type resolution, semantic checks, type annotation |
| `src/codegen.chi` | C code generation (types, globals, `chi_init`, functions, `main` wrapper) |
| `src/main.chi` | CLI, file/import loader, orchestration, output writing |
| `chic` | shell driver around `build/chic-self`, modeled on the root `chic` |
| `Makefile` | bootstrap, self-host and test targets |
| `tests/` | positive/negative fixtures and `run.sh` |

Everything specific to the self-hosted compiler lives under `selfhost/`.  The
existing root compiler, root driver and existing standard-library modules are
untouched.  This work adds the non-generic standard-library modules
`std/buf.chi`, `std/fs.chi`, `std/map.chi` and `std/rawvec.chi`, which the
self-hosted compiler uses and which are covered by `tests/stdlib/`.

## Building

From `selfhost/` (or with `make -C selfhost`):

```sh
make              # bootstrap: root ../chic builds build/chic-self
make selfhost     # use build/chic-self to build the second-generation compiler
make test         # run tests/run.sh (builds first if missing)
make clean        # remove build/
```

The bootstrap command is equivalent to:

```sh
../chic -b -I .. -o build/chic-self.c0 src/main.chi
```

`../chic` compiles the Chi source to C and invokes the system C compiler
(`cc -std=gnu11 -Wno-builtin-declaration-mismatch`).  The resulting native
binary is `build/chic-self`.  The C source generated during bootstrap is
`build/chic-self.c0`.

The compiler source is deliberately kept within the language subset described
below so that it can compile itself.  It uses the non-generic standard library
modules `std/mem`, `std/str`, `std/buf`, `std/fs`, `std/map` and `std/rawvec`.
`std/io` is not imported by the compiler source itself (diagnostics use a
direct `write` prototype to keep the bootstrap small); the compiler does
compile `std/io.chi` and programs importing it, as covered by the tests.

## Usage: `build/chic-self`

```sh
build/chic-self [options] [input.chi]
```

| Option | Meaning |
| --- | --- |
| `-I DIR` | add an import search directory (repeatable; `CHI_INCLUDES` colon list also accepted) |
| `-o FILE` | write generated C to `FILE` (default: standard output) |
| `--runtime PATH` | path to `runtime/c0.h`, embedded at the top of the generated C |
| `-d`, `--debug` | trace phases, token stream and top-level AST summary to stderr |
| `--tokens` | dump the token stream to stderr (compilation still continues) |
| `-h`, `--help` | print help and exit 0 |

With no input file the program is read from standard input.  Diagnostics are
written to stderr as:

```
path:line:col: error: message
```

and the process exits non-zero.  Output files are written only after a
successful compile; a failed compile never leaves a partial output file.
Compilation output is never written to stdout on error.

If `--runtime` is omitted, the compiler looks for `runtime/c0.h` and then
`../runtime/c0.h`.  The `chic` driver always passes the repository runtime and
repository root include directory.

`selfhost/chic` mirrors the root driver:

```sh
selfhost/chic [-b] [-d] [--tokens] [-I dir]... [-o file.c0] [file.chi]
```

* `-b` compiles the generated C with `cc -std=gnu11 -Wno-builtin-declaration-mismatch`
  and prints `chic: built <exe>` (same executable naming rules as root `chic`).
* `-I` directories and the repository root are passed to the compiler; the
  repository `runtime/c0.h` is passed via `--runtime`.
* stdin is supported when no input file is given (without `-b`).

### Examples

```sh
# generate C to stdout
selfhost/build/chic-self -I . --runtime runtime/c0.h examples/hello.chi

# build a test with the driver
selfhost/chic -b -o /tmp/hello.c0 examples/hello.chi
/tmp/hello

# debug trace
selfhost/chic -d -o /tmp/enums.c0 examples/enums.chi

# compile from stdin
cat examples/hello.chi | selfhost/chic -I . > /tmp/hello.c
```

Generated C can also be compiled directly:

```sh
cc -std=gnu11 -Wno-builtin-declaration-mismatch -x c out.c -o out
```

## Self-hosting

The self-host check is:

```sh
cd selfhost
make
./build/chic-self -I .. --runtime ../runtime/c0.h -o build/chic-self.gen2.c0 src/main.chi
cc -std=gnu11 -Wno-builtin-declaration-mismatch -x c build/chic-self.gen2.c0 -o build/chic-self.gen2
./build/chic-self.gen2 -I .. --runtime ../runtime/c0.h -o build/chic-self.gen3.c0 src/main.chi
cmp build/chic-self.gen2.c0 build/chic-self.gen3.c0        # fixed point
```

`tests/run.sh` performs these steps automatically, then uses the second- and
third-generation compilers to compile and run `tests/positive/test-core.chi`.
The stage-1 (bootstrap-built) compiler, the stage-2 compiler and the stage-3
compiler all successfully compile the compiler's own source; stage-2 and
stage-3 emit byte-identical C.

## Supported language subset

The compiler supports the core Chi subset used by the examples and most e2e
tests:

* **Top level**: `import "path.chi";`, `pub`, `struct`, `enum`, function
  definitions and C prototypes (`name :: fun (...) ret;`), globals/constants
  (`NAME :: expr;`, `name := expr;`, typed `name : Type = expr;` /
  `Type : expr;`), and `//` / `/* ... */` comments.
* **Types**: `bool`, `u8..u128`, `i8..i128`, `f32`, `f64`, `^` pointer types,
  structs, enums (distinct i32-based types with `Enum.Member`, explicit and
  implicit values, casts and same-enum comparisons).
* **Modules**: non-generic `signature`, `impl`, `skeleton`, and `define`
  aliases.  Module methods are called as `Module.method(...)`; methods inside
  an implementation/skeleton may call their own module's methods unqualified
  (recursion / mutual recursion).  Structs and enums declared inside signatures
  are visible as types.
* **Statements**: local declarations (`x := e;`, `x :: e;`, `x : T = e;`,
  `x : T : e;`), assignments and compound assignments, `if`/`else if`/`else`,
  `while`, C-style `for (init; cond; step)`, single-statement bodies without
  braces, `break`, `continue`, `return` (void and value), blocks/scopes,
  expression statements and calls.
* **Expressions**: calls, member access, subscripting, unary `-`, `!`, `~`,
  `^` (dereference), `@` (address-of), binary arithmetic/bitwise/shift/
  comparison/logical operators, `as` casts, `sizeof(Type)` and `sizeof(expr)`,
  struct literals `T { field: expr, ... }` (omitted fields are zero),
  enum member constants, string/float/int/bool literals.
* **Imports and visibility**: imports resolve relative to the importing file
  and then `-I` directories; imports are transitive and loaded once.  `pub`
  top-level symbols of imported files are visible; non-`pub` symbols are
  file-local (private C names are mangled).  Missing files and import cycles
  are located compile errors.
* **Globals**: all globals are zero-initialized, then assigned in declaration
  order (imported files before importers) from a generated `chi_init()`
  function called at the start of the generated C `main`.  Global initializers
  may call functions; initializers are not constant-folded.
* **C interop**: bodyless function declarations emit extern C prototypes with
  their original C names; generated C embeds `runtime/c0.h` and uses the
  runtime's arithmetic/comparison helpers (`addi32`, `muli64`, ...) for
  defined two's-complement behavior.
* **Entry point**: the entry file's `main` may be `fun () i32`,
  `fun (argc: i32, argv: ^^u8) i32`, or return void.  A real C
  `int main(int argc, char** argv)` wrapper calls `chi_init()` and the user
  main.  Files without `main` are compiled as libraries (no C `main` wrapper),
  which is how the std modules are checked.

## Unsupported features and limitations

The following are detected and reported as located `unsupported: ...` errors
rather than crashing:

* generic signatures/impls/definitions (`signature [T]`, `impl Sig [i32]`,
  `define Skel [i32]`), generic type instantiations (`T[i32]`);
* module parameters (`signature (P: Printer)`, `skeleton ... (P: ...)`,
  `impl ... (P: ...)`, `define ... (P: ...)`).

Other limitations:

* No module parameters and no generics of any kind (including generic structs
  and functions), no traits beyond non-generic modules, no `module` keyword.
* No function pointers or first-class functions; calls must target top-level
  functions or module methods.
* No arrays as a language type (use pointers and subscripting, as the existing
  Chi core does), no variadic functions, no `switch`, no `for ... in`.
* Struct member access requires a struct value: dereference or subscript a
  pointer first (`(^p).x` or `p[0].x`), matching the existing compiler.
* `~=` compound assignment is not supported; the other compound assignments
  are.
* Constant expressions are only evaluated for enum member values (integer
  arithmetic/bit/shift/unary forms plus casts); other initializers run at
  runtime through `chi_init()`.  Comparison/logical operators are not accepted
  in enum value expressions.
* Enums are represented in C as `i32` typedefs; distinctness is enforced by
  the analyzer, so casts are required between enums and integers.
* Struct field names are emitted as-is in C (valid C identifiers are assumed).
* Character literals, `/* ... */` nesting, and raw string escapes beyond C's
  own escapes are not part of the subset; string literal contents are emitted
  verbatim into C string literals (actual newlines are escaped as `\n`).
* The compiler has no optimizer; generated C mirrors the source fairly
  directly.  The runtime helper calls make behavior match the existing
  compiler for the supported operations.
* The source is intentionally compact because the bootstrap compiler uses a
  fixed-size AST arena (400 KiB); adding large features to the compiler source
  may require trimming or splitting carefully.  The self-hosted compiler
  itself has no such limit.

## Diagnostics

Examples (all include `file:line:col: error:` and exit 1):

```
tests/negative/syntax_error.chi:3:2: error: expected ';', found 'return'
tests/negative/unknown_identifier.chi:2:7: error: undefined identifier 'nope'
tests/negative/unknown_field.chi:4:10: error: struct 'Point' has no field 'z'
tests/negative/unknown_member.chi:3:12: error: enum 'Color' has no member 'Violet'
tests/negative/wrong_arity.chi:3:12: error: wrong number of arguments in call to 'add'
tests/negative/missing_import.chi:1:1: error: import 'does-not-exist.chi' not found
tests/negative/import_cycle/b.chi:1:1: error: import cycle detected: ... -> a.chi -> b.chi -> a.chi
tests/negative/unsupported_generic.chi:1:18: error: unsupported: generic parameters are not supported
```

Other checked errors include: type mismatches, non-bool conditions, invalid
lvalues, assignment to constants, enum mixed comparisons and missing explicit
casts, private symbol access from importers, unterminated strings/comments,
missing fields/members/symbols, duplicate declarations/fields/parameters,
recursive by-value structs, invalid pointer arithmetic, and arity mismatches.

`--debug` / `-d` prints phase traces, every token with its location, a
top-level AST summary and codegen statistics to stderr; generated C is
unchanged.  `--tokens` dumps only the token stream (in addition to normal
output).  The test suite verifies that debug mode produces the trace and the
same generated C as a normal compile.

## Tests

```sh
sh selfhost/tests/run.sh        # or: make -C selfhost test
```

The suite covers:

* `tests/positive/`: core language (`test-core`), omitted-field/compound/
  pointer/sizeof edge cases (`test-edge`), non-generic modules
  (`test-modules`), runtime global initialization/order (`test-globals`),
  std module APIs (`test-std`), and a multi-file relative/transitive import
  project (`imports/`).
* `tests/negative/`: 21 located-error fixtures covering syntax errors,
  unknown identifiers/fields/members, arity, generics/module parameters,
  missing imports and cycles, private imports, lvalues/constants, enum casts
  and mixed comparisons, break/continue outside loops, unterminated
  strings/comments, type mismatches and non-bool conditions.
* Repository compatibility: `examples/{hello,control-flow,operators,structs,enums,interop}`,
  `tests/e2e/{test-hello,test-language,test-structs,test-operators,test-args,test-control,test-fib,test-pub,test-self-call,test-modules}`,
  all non-generic `tests/planned/{globals,enums,control-flow,imports}` fixtures,
  and all `tests/planned/errors` fixtures.
* Standalone compilation of `std/{mem,str,io,buf,fs,map,rawvec,arena}.chi`.
* Self-hosting (stage 2/3) and fixed-point comparison.
* `--debug`, stdin, stdin diagnostics, and the `selfhost/chic` driver.

`examples/generic-values.chi`, `examples/hashmap.chi`, `examples/modules.chi`
(module parameters), `examples/quicksort.chi`, `examples/stdlib.chi` and the
generic e2e tests intentionally fail with a located `unsupported` diagnostic
rather than compiling.
