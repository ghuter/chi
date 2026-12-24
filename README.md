# Chi Programming Language

Chi is a systems programming language that builds on the foundations of C and
adds modularity through a four-layer module system: signatures,
implementations, skeletons and definitions.

## Features

- **Performance** - Compiles to C for high performance.
- **Modularity** - Signatures, implementations, skeletons and aliases with
  generic parameters and module parameters.
- **Imports and enums** - Multi-file programs with `pub` visibility and
  distinct enum types.
- **Basic standard library** - `std/` provides memory, strings, I/O, `StrBuf`,
  formatted output and generic `Vec[T]` built on the module system.
- **By-value generics** - Monomorphized generic signature instantiations with
  specialized C structs, vtables, bundles and skeleton functions.
- **Interoperability** - Seamless integration with existing C code and
  libraries through function prototypes.
- **Predictable code generation** - The generated C is plain, readable and
  only relies on the small runtime header embedded from `runtime/c0.h`.

## Getting Started

### Prerequisites

- A C compiler (`cc`)
- Make
- A POSIX shell

### Building

```sh
git clone https://github.com/ghuter/chi
cd chi
make
```

This builds the compiler stage binaries (`lexer`, `parser`, `analyzer`, `gen`)
plus the small `mapper` and `c0` tools in `build/`. The `chic` driver at the
repository root invokes `build/gen`; run `make` after cloning before using
`chic`.

### Usage

Compile a `.chi` source file to C:

```sh
./chic source.chi            # writes source.c0
./chic source.chi -o out.c0  # writes out.c0
```

Compile to C and build an executable:

```sh
./chic -b source.chi             # writes source.c0, builds ./source
./chic -b -o /tmp/prog.c0 source.chi  # writes /tmp/prog.c0, builds /tmp/prog
```

`import "path.chi";` loads another source file. Imports are searched relative
to the importing file and any `-I DIR` directories passed to `chic`:

```sh
./chic -b -I include -o prog.c0 main.chi
```

The repository root is also searched automatically, so programs anywhere can
use the standard library with `import "std/prelude.chi";` (or individual
modules such as `std/io.chi`, `std/vec.chi`). See
[docs/stdlib.md](docs/stdlib.md) for the API and generic design.

The compiler itself reads from stdin and writes C to stdout:

```sh
./build/gen < source.chi > source.c0
./build/gen < source.chi | cc -std=gnu11 -x c - -o prog
```

Run `./chic -h` for the full usage.

## Language at a glance

```chi
// Declare an external C function (prototype without body).
puts :: fun (text: ^u8) i32;

// Structs and struct literals.
Point :: struct {
	x: i32;
	y: i32;
}

// `::` declares a constant, `:=` a mutable variable.
MAX :: 100;
make_point :: fun (x: i32, y: i32) Point {
	return Point { x: x, y: y };
}

main :: fun () i32 {
	p := make_point(3, 4);
	total := 0;
	for i := 1; i <= MAX; i += 1 {
		total += i;
	}
	puts("Hello from Chi!");
	return 0;
}
```

### Modules

```chi
// A signature declares the functions a module provides.
Stringer :: signature {
	string :: fun () ^u8;
}

// An implementation provides concrete code.
HelloString :: impl Stringer {
	string :: fun () ^u8 {
		return "hello";
	}
}

// A skeleton is reusable code written against a signature.
SStringer :: skeleton Stringer {
	string :: fun () ^u8 {
		return "hello from a skeleton";
	}
}

// A definition turns a skeleton into a concrete module.
AStringer :: define SStringer;

main :: fun () i32 {
	puts(HelloString.string());
	puts(AStringer.string());
	return 0;
}
```

Signatures can take generic parameters (`signature [K, V]`) and module
parameters (`signature (H: Hasher[K])`). Module bodies can call their own
functions (including recursively), module parameters (`H.hash(...)`) and
top-level functions.

Generic instantiations are monomorphized: each concrete type argument (an
integer/float/bool type, a global struct or an enum) produces concrete C types
and functions, e.g. `HashMap__i32__i32`, `HashMap__Node__i32__i32`,
`HashMap__i32__i32__Modules` and `SHashMap__i32__i32__insert`. Generic values
can be stored, copied, passed and returned by value; non-generic signatures
keep the existing names. See the [module lowering notes](docs/module-codegen.md)
for the generated C representation.

### Imports, enums and globals

```chi
import "geometry.chi";

Color :: enum { Red; Green; Blue; }
Code :: enum { Ok = 0; NotFound = 404; }

N :: 10;
M :: N * 2;            // folded into a C constant initializer

make :: fun () i32 {  // runtime global initializer
	return M;
}

R :: make();           // assigned by generated chi_init() before main
```

- `import` uses a flat public namespace: `pub` top-level declarations are
  exported to importers (transitively through imports); other declarations
  are private to their file: top-level functions and global variables get
  static linkage, and private imported names are file-mangled in C.
- An enum is a distinct, i32-based type. Members use `Enum.Member`, support
  optional constant integer values, compare with values of the same enum and
  convert with explicit `as` casts.
- Dynamic global initializers are zero-initialized first and assigned in
  declaration order by the generated `chi_init()` at the start of `main`.
- Control flow supports block or single-statement `if`/`else`/`for`/`while`
  bodies, `break`, `continue`, and bare expression statements.

### Standard library

```chi
import "std/prelude.chi";

Point :: struct { x: i32; y: i32; }

PointDisplay :: impl Display [Point] {
	format :: fun (out: ^StrBuf, value: Point) {
		sb_append(out, "(");
		sb_append_i32(out, value.x);
		sb_append(out, ", ");
		sb_append_i32(out, value.y);
		sb_append(out, ")");
	}
}

PointShow :: define SShow [Point] (D: PointDisplay, W: StdoutWriter);
PointVec  :: define SVec [Point];

main :: fun () i32 {
	v := VecI32.new();
	VecI32.push(@v, 42);
	println_i32(^VecI32.get(@v, 0 as u64));
	VecI32.free(@v);
	PointShow.println(Point { x: 3, y: 4 });
	return 0;
}
```

The basic library (`std/`) currently contains:

| Module | Contents |
| --- | --- |
| `std/mem.chi` | `mem_alloc`, `mem_realloc`, `mem_free`, raw copy/move/fill/compare |
| `std/arena.chi` | Fixed-capacity bump `Arena` with offset allocation, checked read/write and pointer lookup |
| `std/str.chi` | NUL-terminated `^u8` strings: length, compare, copy, duplicate, concat, find, prefix/suffix |
| `std/io.chi` | stdout/stderr write helpers and the `Writer` signature with `StdoutWriter`/`StderrWriter` |
| `std/fmt.chi` | `StrBuf` builder, `Display[T]`, generic `Show[T]` skeleton, scalar print helpers |
| `std/core.chi` | `Eq[T]`, `Clone[T]`, `Hash[T]` traits with scalar implementations |
| `std/vec.chi` | `Vec[T]` generic signature and `SVec` skeleton, with `VecI32`/`VecU64` definitions |
| `std/math.chi` | min/max/abs/clamp helpers for integer and float scalars |
| `std/prelude.chi` | umbrella import for the whole basic library |

## Examples

The [examples](examples) directory contains runnable, documented programs:

| Example | Demonstrates |
| --- | --- |
| [hello.chi](examples/hello.chi) | Prototypes, `main`, hello world |
| [control-flow.chi](examples/control-flow.chi) | Variables, `if`/`else if`/`else`, `for`, logic |
| [operators.chi](examples/operators.chi) | Arithmetic, bitwise, shifts, comparisons, floats |
| [structs.chi](examples/structs.chi) | Structs, pointers, casts, subscripting, `sizeof` |
| [modules.chi](examples/modules.chi) | Signatures, implementations, skeletons, definitions, module parameters |
| [hashmap.chi](examples/hashmap.chi) | Generic hash map with `Hasher`/`Equals` module parameters |
| [enums.chi](examples/enums.chi) | Enum declarations, values, casts, comparisons and struct fields |
| [generic-values.chi](examples/generic-values.chi) | Monomorphized by-value generic cells for `i32` and a struct |
| [quicksort.chi](examples/quicksort.chi) | Generic monomorphized Quicksort skeleton with a `Compare[T]` module parameter, instantiating for `i32`, `u64` and a custom `Task` struct |
| [stdlib.chi](examples/stdlib.chi) | Standard library tour: I/O, strings, `StrBuf`, custom `Display`/`Show`, generic `Vec` |
| [interop.chi](examples/interop.chi) | Calling C library functions through prototypes |

Build and run an example:

```sh
./chic -b -o /tmp/hello.c0 examples/hello.chi
/tmp/hello
```

## Tests

The test pipeline has five layers:

```sh
make tests        # lexer/parser/analyzer/gen snapshots + compile every generated C snapshot
make runtime-test # 600 runtime checks on the helpers in runtime/c0.h
make e2e          # compile and run tests/e2e/*.chi and all examples/*.chi
make feature-test # imports, enums, globals, control-flow and monomorphization fixtures
make stdlib-test  # basic standard library end-to-end tests
make check        # all of the above
```

- Snapshot tests live in `tests/tests-{lexer,parser,analyzer,c0gen}` and are
  driven by `tests/test.sh`; `tests/test-c0gen-compile.sh` compiles each
  generated C snapshot with `cc` to catch invalid C output.
- `tests/tests-runtime` verifies the arithmetic, bitwise, shift, comparison
  and float helpers embedded from `runtime/c0.h`.
- End-to-end tests in `tests/e2e` are compiled with `./chic -b`, executed and
  compared against `.out` files (optional `.args`, `.in`, `.status` and `.err`
  sidecars are supported). The same runner also builds and runs every example.
- `tests/planned` contains feature fixtures and negative compile tests
  (expected diagnostic substrings, import cycles, privacy, visibility,
  enums/generics). Run them with `make feature-test`.
- `tests/stdlib` contains end-to-end tests for the standard library modules
  and generic traits/containers. Run them with `make stdlib-test`.
- Regenerate snapshots after an intentional output change with
  `make rebuild-test`.

## Repository layout

| Path | Purpose |
| --- | --- |
| `src/lex.c`, `src/lex.h`, `src/main-lexer.c` | Lexer and its driver |
| `src/parser.c`, `src/parser.h`, `src/main-parser.c` | Parser and AST |
| `src/analyzer.c`, `src/analyzer.h`, `src/main-analyzer.c` | Type analyzer and module checker |
| `src/gen.c`, `src/gen.h`, `src/main-gen.c` | C code generator and its driver |
| `src/lib/fatarena.*`, `src/lib/map.*`, `src/lib/token.*` | Compiler support: arenas, hash map, tokens |
| `src/tools/` | Small developer tools (`mapper`, `c0` runtime include check) |
| `runtime/c0.h` | Runtime helpers embedded in generated C |
| `std/` | Basic standard library written in Chi |
| `examples/` | Documented example programs |
| `tests/` | Snapshot, runtime, feature, stdlib and end-to-end tests |
| `docs/` | Module lowering, standard library and monomorphization notes |
| `site/` | Website prototype (HTML/CSS/JS) |
| `build/` | Build outputs created by `make` (ignored by Git) |
| `chic` | User-facing compile/build driver |

## Known limitations

- Imports use one flat public namespace; import cycles are rejected. Private
  declarations are file-local and mangled in C. A public declaration name must
  be unique across the whole compilation; `-I` directories are searched after
  the importing file's directory.
- Enum member values are integer constant expressions without references to
  other enum members or globals; implicit values start at 0 and continue after
  an explicit value. Enum arithmetic requires an explicit `as i32` cast;
  values of different enums cannot be compared directly.
- Global initializers may call functions and modules; such globals are
  computed at runtime in source order by `chi_init()`. Globals are
  zero-initialized before `chi_init()` runs, so avoid reading a later dynamic
  global from an earlier initializer. Direct references to a later global in
  an initializer are compile errors. Constant globals may be folded only from
  earlier constant declarations (literals, operators, casts, `sizeof`, struct
  literals, enum constants and addresses of globals).
- Struct literals may omit fields; omitted fields are zero-initialized.
- `if`/`while`/`for` support single-statement bodies and blocks. Struct
  literals inside conditions must be parenthesized, and single-statement
  bodies starting with `-`, `^` or `(` require braces to avoid ambiguity.
- Generic monomorphization covers signatures, skeletons, implementations and
  definitions instantiated with concrete language types, global structs or
  enums. Pointer types such as `^u8` cannot be generic arguments yet, generic
  top-level functions and nested generic type expressions are not part of the
  language. Generic skeleton values can be copied, passed, stored, returned,
  have their address taken and be read/written through `^T` pointers or
  subscripts, but arithmetic/comparisons/casts/field access on a bare generic
  `T` are rejected until instantiated in an implementation.
- The basic standard library in `std/` covers memory, strings, unbuffered I/O,
  `StrBuf`/`Show` formatting for integers and booleans, generic `Vec[T]` and
  scalar math. Float formatting, slices, maps, file I/O, error handling and
  dynamic strings as `Display` values are not implemented yet.
- Diagnostics currently report compiler line numbers as 0 and do not include
  source file/line context for imported files.
- No implicit narrowing between numeric types; use an explicit `as` cast.
- Integer overflow in constant folding and out-of-range shift/division
  operands follow C semantics.

## License

This project is licensed under the [MIT](LICENSE.md).
