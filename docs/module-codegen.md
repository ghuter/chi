# Module lowering in Chi

Chi compiles modules to plain C types and function tables, and monomorphizes
generic signature instantiations. This document describes the lowering
implemented by `src/gen.c`, so generated code stays predictable and easy to debug.

## Generic and non-generic signatures

A signature without generic parameters keeps the historical C shape:

```chi
Stringer :: signature {
	string :: fun () ^u8;
}
```

```c
typedef struct Stringer Stringer;
typedef u8* (*string_fn)(void);
struct Stringer {
	string_fn string;
};
```

A signature with generic parameters is never emitted as a `void*`-erased base
type. Instead, every concrete instantiation gets its own C slice. For
`HashMap :: signature [K, V]` instantiated with `i32`, `i32`:

| Entity | Generated C name |
| --- | --- |
| vtable type | `HashMap__i32__i32` |
| module bundle type | `HashMap__i32__i32__Modules` |
| signature structs | `HashMap__Node__i32__i32`, `HashMap__Map__i32__i32` |
| function pointer typedefs | `HashMap__i32__i32__insert_fn`, `HashMap__i32__i32__get_fn` |
| skeleton functions | `SHashMap__i32__i32__insert`, `SHashMap__i32__i32__get` |
| implementation functions | unchanged (`I32HashMap__insert`) |
| module values | unchanged (`I32Map`, `I32Map_Modules`) |

Type arguments may be language types (`i32`, `f64`, `bool`, ...), global
structs or enums. Segments are underscore-escaped (`_` becomes `_u`) and joined
with `__` in mangled names, so `[A__B, C]` cannot collide with `[A, B, C]`.
Non-generic signatures, modules and top-level declarations keep their source
names.

Signature structs declared inside a signature are prefixed with the signature
name. In an instantiation they receive the same type arguments as the vtable:

```chi
HashMap :: signature [K, V] (H: Hasher[K]) {
	Node :: struct {
		key: ^K;
		value: ^V;
	}
}
```

```c
struct HashMap__Node__i32__i32 {
	i32* key;
	i32* value;
};
```

By-value generic fields (`value: T`), parameters and returns are emitted with
the concrete C type:

```chi
Box :: signature [T] {
	Cell :: struct { value: T; }
	make :: fun (v: T) Cell;
	get :: fun (c: Cell) T;
}
```

```c
struct Box__Cell__Point {
	Point value;
};
typedef Box__Cell__Point (*Box__Point__make_fn)(Point v);
typedef Point (*Box__Point__get_fn)(Box__Cell__Point c);
```

Skeletons are type-checked once against the symbolic signature and specialized
at generation time for each concrete type argument vector. Two definitions
with the same skeleton and the same type arguments share the specialized
skeleton functions even when they bind different module implementations;
different type arguments emit different specialized function sets.

## Module parameters

When a signature has module parameters, the compiler emits a bundle struct
holding a pointer to each parameter's concrete vtable. Module functions
receive the bundle as an extra first parameter:

```chi
HashMap :: signature [K, V] (H: Hasher[K]) { ... }
```

```c
struct HashMap__i32__i32__Modules {
	Hasher__i32 *H;
};

typedef bool (*HashMap__i32__i32__insert_fn)(
	HashMap__i32__i32__Modules *__M,
	HashMap__Map__i32__i32 map,
	i32* key,
	i32* value);
```

If a parameter's own signature takes module parameters, the bundle also holds
a pointer to that module's bundle (`Hasher__i32__Modules *H_Modules`).
Non-generic parameter signatures use their plain names
(`Stringer *S`). Signatures without module parameters have no `__Modules` type
and their functions take no `__M` argument.

A generic signature's module parameter instantiation is resolved recursively.
For example `Hasher[K]` inside `HashMap[K, V]` instantiated with
`[i32, i32]` produces `Hasher__i32 *H`; nested module parameters produce
`Hasher2__i32 *H` plus `Hasher2__i32__Modules *H_Modules`.

Inside module code, a call `H.hash(key)` is lowered to:

```c
__M->H->hash(key);                        // Hasher has no module parameters
__M->H->h(__M->H_Modules);                // Hasher itself takes module parameters
```

Calls through a top-level module value pass its bundle pointer explicitly:

```c
I32Map.get(&I32Map_Modules, map, key);
```

## Implementation, skeleton and definition

An implementation `HelloString :: impl Stringer { ... }` emits static
functions and a global vtable:

```c
static u8* HelloString__string(void) { return ((u8*)"hello"); }
Stringer HelloString = (Stringer) {
	.string = HelloString__string,
};
```

A generic implementation uses the instantiated vtable type and installs its
concrete functions directly; the parameter and return types match, so no
function-pointer cast is needed:

```c
Hasher__i32 HasherI32 = {
	.hash = HasherI32__hash,
};
```

If the implemented signature has module parameters, the implementation also
emits a bundle value:

```c
HashMap__i32__i32__Modules MachinChose_Modules = {
	.H = &HasherI32,
};
```

A definition instantiates a skeleton into a concrete module. The generated
vtable points at the specialized skeleton functions and the bundle binds the
concrete module parameters:

```c
HashMap__i32__i32 I32Map = {
	.insert = SHashMap__i32__i32__insert,
	.get = SHashMap__i32__i32__get,
};
HashMap__i32__i32__Modules I32Map_Modules = {
	.H = &HasherI32,
};
```

Definitions and implementations are declared `extern` before the module
section so bundles can refer to modules defined later in the same file.

## Top-level values of generic signature structs

A module call at top level may return a signature struct by value:

```chi
m := I32Map.new_map(@slot, 1);
n :: I32Map.new_node();
if m.nodes[0].hash == 0 { ... }
```

The analyzer records the canonical instantiated type (`HashMap__Map__i32__i32`,
`HashMap__Node__i32__i32`) so local declarations, field access, dereference,
subscript, pointer arithmetic and arguments passed back into module functions
all use the concrete C type. Generic signature structs cannot be named
directly in top-level type annotations; their types come from module calls.
Global variables whose inferred type is an instantiated signature struct are
declared after the module types are emitted and initialized by `chi_init()`.

## Own functions

Module bodies can call functions of their own signature without qualification
(including recursively). The analyzer resolves such calls against the current
signature and the generator emits a direct call to the matching implementation
or specialized skeleton function, forwarding `__M` when the signature has
module parameters:

```chi
SCounter :: skeleton Counter {
	sum :: fun (n: i32) i32 {
		if n <= 0 { return 0; }
		return 1 + sum(n - 1);
	}
}
```

```c
static i32 SCounter__sum(i32 n);
static i32 SCounter__sum(i32 n) {
	if (lteqi32(n, 0)) { return 0; }
	return addi32(1, SCounter__sum(subi32(n, 1)));
}
```

For a generic skeleton the prefix includes the type arguments, for example
`SList__i32__len` or `SBox__Point__make`.

Calls to top-level functions (for example a prototype such as `malloc` or
`puts`) remain normal C calls.

## Data types and lowering details

- Non-generic signature structs are prefixed `<Signature>__`; generic
  instantiation structs are `<Signature>__<Struct>__<args>`.
- Generic arguments are concrete types; generic values can be stored, copied,
  passed, returned, addressed and read/written through `^T` pointers or
  subscripts. Bare generic `T` arithmetic, comparisons, casts or field access
  are rejected in skeletons until instantiated.
- A generic signature emits no standalone vtable/struct types; only its
  instantiations are emitted (discovered from implementations, definitions and
  recursive module parameters).
- On the generic path, vtable members are assigned directly (`Skel__args__fn`
  or `Impl__fn`) with no `void*` casts. Non-generic signatures retain the
  historical cast-free/typed-vtable output.
- Dereferences and subscripts cast their operand to the statically known Chi
  type, keeping C types exact for both concrete and generic struct fields.
- The design rationale is recorded in
  [monomorphization-plan.md](monomorphization-plan.md); the implemented naming
  and canonical top-level type handling follow that plan with canonical
  instantiated type identifiers recorded by the analyzer.
