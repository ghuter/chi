# Chi examples

Each `.chi` file is a standalone program with a `main` returning `i32`.
Build and run one from the repository root:

```sh
./chic -b -o /tmp/hello.c0 examples/hello.chi
/tmp/hello
```

The matching `.out` file contains the expected standard output. `make e2e`
builds and runs the examples through `tests/e2e.sh`.

| Example | Demonstrates |
| --- | --- |
| `hello.chi` | `puts` prototype, `main`, hello world |
| `control-flow.chi` | Mutable and constant variables, `if`/`else if`/`else`, `for`, logical operators |
| `operators.chi` | Integer and float arithmetic, comparisons, bitwise and shift operators, logical operators |
| `structs.chi` | Struct declarations and literals, field access and assignment, pointers, casts, pointer subscripting, `sizeof` |
| `modules.chi` | Signatures, implementations, skeletons, definitions, module parameters, generic modules |
| `hashmap.chi` | Generic fixed-capacity hash map with `Hasher` and `Equals` module parameters, implementation, skeleton and definition |
| `enums.chi` | Enum declarations with implicit/explicit values, `Enum.Member`, casts, comparisons and struct fields |
| `quicksort.chi` | Generic monomorphized Quicksort skeleton parameterized by a `Compare[T]` module, instantiated for `i32`, `u64` and a custom `Task` struct with enum/string fields, custom ordering and `Display`/`Show` |
| `generic-values.chi` | Monomorphized by-value generic cells instantiated with `i32` and a global struct |
| `stdlib.chi` | Basic standard library: prelude, I/O, strings, `StrBuf`, generic `Show` and `Vec[T]`, bump `Arena` |
| `interop.chi` | Calling C library functions (`puts`, `strlen`) through prototypes |
