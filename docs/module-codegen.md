# Module lowering in Chi

Chi compiles modules to plain C types and function tables. This document
describes the lowering implemented by `gen.c`, so generated code stays
predictable and easy to debug.

## Signature

For a signature `S`:

```chi
Stringer :: signature {
	string :: fun () ^u8;
}
```

The compiler emits:

```c
typedef struct Stringer Stringer;

// function pointer typedefs
typedef u8* (*string_fn)(void);

// vtable
struct Stringer {
	string_fn string;
};
```

Structs declared inside a signature are prefixed with the signature name:

```chi
Point :: signature {
	Vec :: struct { x: i32; y: i32; }
}
```

```c
typedef struct Point__Vec Point__Vec;
struct Point__Vec {
	i32 x;
	i32 y;
};
```

Generic parameters are erased to `void*` at the C boundary (generics are only
allowed behind pointers in signatures). An implementation or skeleton that
uses concrete generic arguments is cast to the matching function pointer type
when it is stored in a vtable.

## Module parameters

A signature may take module parameters:

```chi
HashMap :: signature [K, V] (H: Hasher[K]) { ... }
```

When a signature has module parameters, the compiler emits a
`S__Modules` struct that holds a pointer to each parameter's vtable. Module
functions receive it as an extra first parameter:

```c
struct HashMap__Modules {
	Hasher *H;
};

typedef bool (*insert_fn)(HashMap__Modules *__M, HashMap__Map map, void* key, void* value);
```

If a parameter's own signature takes module parameters, the bundle also holds a
pointer to that module's bundle (`Hasher__Modules *H_Modules`). Signatures
without module parameters have no `__Modules` type and their functions take no
`__M` argument.

Inside module code, a call `H.hash(key)` is lowered to:

```c
__M->H->hash(key);                 // Hasher has no module parameters
__M->H->hash(__M->H_Modules, key); // Hasher itself takes module parameters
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

If the implemented signature has module parameters, the implementation also
emits a bundle value:

```c
HashMap__Modules MachinChose_Modules = {
	.H = &HasherI32,
};
```

A skeleton is reusable code written against a signature. Its functions are
emitted with the skeleton name as prefix and are generic over the signature
parameters (erased to `void*` in C):

```c
static bool SHashMap__insert(HashMap__Modules *__M, ...) { ... }
```

A definition instantiates a skeleton into a concrete module. The generated
vtable points at the skeleton functions and the bundle binds the concrete
module parameters:

```c
HashMap I32Map = (HashMap) {
	.insert = SHashMap__insert,
	.get = SHashMap__get,
};
HashMap__Modules I32Map_Modules = {
	.H = &HasherI32,
};
```

Definitions and implementations are declared `extern` before the module
section so bundles can refer to modules defined later in the same file.

## Own functions

Module bodies can call functions of their own signature without qualification
(including recursively). The analyzer resolves such calls against the current
signature and the generator emits a direct call to the matching implementation
or skeleton function, forwarding `__M` when the signature has module
parameters:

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

Calls to top-level functions (for example a prototype such as `malloc` or
`puts`) remain normal C calls.

## Data types and generic erasure

- Signature structs are prefixed with `<Signature>__`.
- Generic parameters (`[K, V]`) are erased to `void*`; signature validation
  requires generic types to be used through pointers.
- Concrete implementations may use concrete C types (`i32*`, `MyStruct*`);
  their function pointers are cast when installed in a generic vtable.
- Dereferences and subscripts cast their operand to the statically known Chi
  type, which keeps operations on erased generic fields type-correct in C.
