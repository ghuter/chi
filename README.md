# Chi Programming Language

Chi is a systems programming language that builds on the foundations of C and
adds modularity through a four-layer module system: signatures,
implementations, skeletons and definitions.

## Features

- **Performance** - Compiles to C for high performance.
- **Modularity** - Signatures, implementations, skeletons and aliases with
  generic parameters and module parameters.
- **Interoperability** - Seamless integration with existing C code and
  libraries through function prototypes.
- **Predictable code generation** - The generated C is plain, readable and
  only relies on the small runtime header embedded from `lib/c0.h`.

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

This builds the compiler stages (`lexer`, `parser`, `analyzer`, `gen`) and the
`chic` driver.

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

The compiler itself reads from stdin and writes C to stdout:

```sh
./gen < source.chi > source.c0
./gen < source.chi | cc -std=gnu11 -x c - -o prog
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
top-level functions. See the [module lowering notes](docs/module-codegen.md)
for the generated C representation.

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
| [interop.chi](examples/interop.chi) | Calling C library functions through prototypes |

Build and run an example:

```sh
./chic -b -o /tmp/hello.c0 examples/hello.chi
/tmp/hello
```

## Tests

The test pipeline has four layers:

```sh
make tests        # lexer/parser/analyzer/gen snapshots + compile every generated C snapshot
make runtime-test # 600 runtime checks on the helpers in lib/c0.h
make e2e          # compile and run tests/e2e/*.chi and all examples/*.chi
make check        # all of the above
```

- Snapshot tests live in `tests/tests-{lexer,parser,analyzer,c0gen}` and are
  driven by `tests/test.sh`; `tests/test-c0gen-compile.sh` compiles each
  generated C snapshot with `cc` to catch invalid C output.
- `tests/tests-runtime` verifies the arithmetic, bitwise, shift, comparison
  and float helpers embedded from `lib/c0.h`.
- End-to-end tests in `tests/e2e` are compiled with `./chic -b`, executed and
  compared against `.out` files (optional `.args`, `.in`, `.status` and `.err`
  sidecars are supported). The same runner also builds and runs every example.
- Regenerate snapshots after an intentional output change with
  `make rebuild-test`.

## Repository layout

| Path | Purpose |
| --- | --- |
| `lex.c`, `lex.h` | Lexer |
| `lexer.c` | Lexer driver |
| `parser.c`, `parser.h`, `main-parser.c` | Parser and AST |
| `analyzer.c`, `analyzer.h`, `main-analyzer.c` | Type analyzer and module checker |
| `gen.c`, `gen.h`, `main-c0gen.c` | C code generator |
| `lib/c0.h` | Runtime helpers embedded in generated C |
| `lib/fatarena.*`, `lib/map.*`, `lib/token.*` | Arenas, hash map and token utilities |
| `chic` | User-facing compile/build driver |
| `examples/` | Documented example programs |
| `tests/` | Unit, runtime and end-to-end test pipelines |
| `docs/` | Module lowering notes and early design sketches |

## Known limitations

- `import` is parsed but file imports are not resolved yet (the compiler
  reports an explicit error).
- `enum` is not implemented.
- Global declarations require constant initializers (literals, operators,
  casts, struct literals or addresses of globals); initialize runtime state in
  `main` or a helper function.
- Struct literals may omit fields; omitted fields are zero-initialized.
- `if`/`for` bodies use braces, and struct literals inside conditions should be
  parenthesized.
- Generic types are only allowed behind pointers and are erased to `void*` in
  the generated C.
- No implicit narrowing between numeric types; use an explicit `as` cast.
- Integer overflow in constant folding and out-of-range shift/division
  operands follow C semantics.

## License

This project is licensed under the [MIT](LICENSE.md).
