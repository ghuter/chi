# Monomorphization plan for by-value generics

> **Status:** implemented. The naming, instantiation discovery, skeleton
> sharing, by-value field/parameter/return lowering and C output described
> here are in place; see [module-codegen.md](module-codegen.md) for the
> implemented lowering. The analyzer records canonical instantiated type
> identifiers in an instantiation registry (instead of the full `RType`
> structure proposed below), while keeping legacy type identifiers for
> existing analyzer snapshots.

Status: implementation plan for the current `main` tree (commit `79c7aa9`).
This document describes how Chi should replace the current `void*` erasure of
generic types with true monomorphization, so that generic parameters can be
used by value while keeping existing non-generic output stable. It assumes
that `import` and `enum` (with the syntax in `tests/planned`) are implemented
first; the hooks required from those features are described in
[Interaction with imports and enums](#interaction-with-imports-and-enums).

The plan is written against the current implementation in `parser.h`,
`src/parser.c`, `src/analyzer.c`, `src/gen.c`, `src/main-gen.c` and the existing tests. All
code fragments below are illustrative C for the compiler or its generated
output, not patches.

## Summary of the design

1. Every generic signature instantiation is emitted as a concrete slice of C:
   a vtable type, a module bundle type (if the signature has module
   parameters), its structs, its function-pointer typedefs and its
   specialized skeleton functions. The vtable has concrete parameter and
   result types; no `void*` casts are used for generic types.
2. Non-generic signatures keep their current lowering byte for byte. Module,
   implementation, definition and skeleton *names* are not mangled by type
   arguments; only the C types and the skeleton function prefix depend on the
   instantiation.
3. Instantiations are keyed by `(signature declaration, concrete type
   arguments)`. Definitions and implementations are concrete modules; the
   module parameter arguments of a signature are resolved recursively into
   further instantiations. Skeleton specializations are keyed by
   `(skeleton declaration, signature type arguments)` and are shared by every
   definition that uses the same skeleton with the same type arguments,
   regardless of the module arguments it binds.
4. The analyzer gets a real, structural type descriptor (`RType`) that knows
   about langtypes, global structs, enums, generic parameters, signature
   instantiations and signature structs (including their owner signature and
   type arguments). Resolved `RType`s are stored as metadata on AST nodes
   (`rtype` fields) and in `SymInfo`; the legacy `type`/`ptrlvl` fields are
   kept and derived from `RType` so existing analyzer output remains
   unchanged.
5. Skeleton ASTs stay symbolic. They are analyzed once, generically, and
   specialized at generation time with a `GenCtx` substitution. Concrete
   types are never written into a shared skeleton AST, so one AST can emit
   any number of instantiations.
6. Naming uses `Sig__arg__arg`, `Sig__Struct__arg__arg`,
   `Sig__arg__arg__Modules` and `Skel__arg__arg__fn`. Segments are
   underscore-escaped (`_` becomes `_u`) in mangled names so that identifier
   underscores cannot create ambiguity. A name registry rejects collisions
   between generated and user-declared C names with a clear diagnostic.

## Current state and concrete failure points

The parser stores types as interned identifier tokens plus a pointer level.
Langtypes are interned before lexing and recognized by an integer range
(`typeoffset..typeend`). Generic parameter names are single uppercase letters
(`isgeneric` in `analyzer.c`). Signature structs live in the same flat
`genstructsym` table as everything else, without an owner or type arguments.

Relevant existing code:

- `parser.h`: `SDecl`, `SMember`, `SFun`/`SSign`, `SModSign`, `SModImpl`,
  `SModSkel`, `SModDef`, `SGenerics`, `SSignature`, and all expression nodes
  carry only `type` (identifier) and `ptrlvl`; a signature's structs are plain
  `SStruct` statements in `SModSign.stmts`.
- `parser.c`: `parse_generic_types` (1293), `parse_signature_params` (1388),
  `parse_toplevel_signature/impl/skeleton/define` (1467-1661). A skeleton has
  no generic list of its own; it uses the generic parameters of its signature.
  Definitions and implementations carry the concrete type arguments and
  module arguments.
- `analyzer.c`: `sign_is_type_exist` (2414) currently requires a generic
  parameter to have `ptrlvl > 0` in signature struct fields, function
  parameters and return types. `signature_args_defined` (2329) accepts any
  `genstructsym` name as a generic argument, which is too broad. `getrealtype`
  (39) substitutes signature generics only for implementations and only when
  the declared type is a generic identifier; signature structs such as `Map`
  and `Node` are not substituted at all. `searchstruct` (1085) resolves struct
  names globally, and `analyzeaccess` (1710) asserts if the struct is not found.
  `searchskelcall`/`analyzeskelparams`/`analyzeskelreturn` (1295-1469) and
  `searchimplcall`/`analyzeimplcall` (1348-1405) resolve calls through module
  parameters, but they apply the *enclosing* implementation's conversion table
  to the *target* signature's functions; this is wrong for module parameters
  whose own signature has a generic result (for example `get :: fun () T`).
- `gen.c`: `gentype` (470) prints `void` for a generic identifier and guesses
  the owner signature of a struct by scanning `struct_owner` (433).
  `genexpr` (622) already emits casts for dereference, subscript, pointer
  operands and `sizeof` based on the stored type; those casts currently fall
  back to `void*` for generics. `genimpl` (1152) casts implementation function
  pointers with `(insert_fn)` when the signature is generic. `genskel` (1203)
  emits one generic function set for a skeleton; `gendef` (1234) uses those
  functions. `genbundle` (1120) and `genmod` (1258) emit raw
  `Sig__Modules`/`Sig` names.
- `docs/module-codegen.md` documents the erasure behavior this plan replaces.

Two diagnostics from the current tree show why the type representation, not
just code generation, has to change. A signature with a by-value generic
field is rejected immediately:

```chi
Holder :: signature [T] {
	Box :: struct { value: T; }
	make :: fun (v: T) Box;
}
```

`analyzefun` reports `Using of <T ptrlvl(0)> which is undefined or a generic
but not a pointer.` at `analyzer.c:2452`. And even with pointer-only generics,
top-level code cannot use a struct returned by a module call:

```chi
n :: B32.make(@x);
raw :: n.val;
```

The call itself is accepted (`Map`/`Node` flow out as raw identifiers), then
`analyzeaccess` calls `searchstruct` with `ctx == NULL`; it errors with `The
generic struct <Node> can't be initialized outside of it's module.` and then
hits `assert(s != NULL)` at `analyzer.c:1735`. Both failures disappear once
signature struct types carry their owner and type arguments in the analyzer
and top-level expressions can hold an instantiated `RType`.

## Naming and mangling

### Guarantees

- Names of non-generic signatures, their structs, bundles, function-pointer
  typedefs and skeleton functions are exactly what the current generator
  emits. This keeps the non-generic c0gen snapshots and docs examples stable.
- Names of modules (implementations and definitions), their bundle variables,
  implementation functions and skeleton declarations are never mangled by
  type arguments. A module is a concrete C value whose *type* is the
  instantiated vtable; its *name* stays the source name (`HasherI32`,
  `I32Map`, `I32HashMap`, `SHashMap`).
- Generic signature types are always instantiated. There is no `Hasher` or
  `HashMap` vtable type once a signature has generic parameters; only
  `Hasher__i32`, `HashMap__i32__i32`, etc. exist. The old `void*` erasure is
  not kept as a base type. This is required for by-value fields and for
  bundle fields whose vtable pointer types must be concrete.
- A signature without generic parameters is emitted unconditionally, as it
  is today. A generic signature is emitted only for the instantiations
  discovered by the planner (see below).

### Rules

Let a signature `Sig` have `n` generic parameters `g0..g(n-1)` and let
`I = Sig[a0..a(n-1)]` be a concrete instantiation. Each `a_i` is a concrete
type: a langtype, a global struct, or an enum. A signature with no generic
parameters has `n = 0`.

Write `TName(a)` for the canonical C base name of a concrete type argument
(see "Imports and private names" below) and `Escape(s)` for a segment escape:
replace every `_` in `s` with `_u`. Names containing no underscore are
unchanged. `JT(...)` means joining the escaped segments with `__`.

| Entity | `n == 0` (compatibility form) | `n > 0` |
| --- | --- | --- |
| Signature vtable type | `Sig` (`Stringer`) | `JT(Sig, a0, ..., a(n-1))` (`HashMap__i32__i32`) |
| Signature struct | `Sig__Struct` (`Signature__Struct`) | `JT(Sig, Struct, a0, ..., a(n-1))` (`HashMap__Node__i32__i32`) |
| Module bundle type | `Sig__Modules` (`Stringer__Modules`) | `JT(Sig, a0, ..., a(n-1))__Modules` (`HashMap__i32__i32__Modules`) |
| Signature function pointer | `fn_fn` (`string_fn`) | `JT(Sig, a0, ..., a(n-1))__fn_fn` (`HashMap__i32__i32__insert_fn`) |
| Skeleton function prefix | `Skel` (`SStringer`) | `JT(Skel, a0, ..., a(n-1))` (`SHashMap__i32__i32`) |
| Skeleton function | `Skel__fn` (`SStringer__string`) | `JT(Skel, a0, ..., a(n-1))__fn` (`SHashMap__i32__i32__insert`) |
| Implementation function | `Impl__fn` (`HelloString__string`) | unchanged (`I32HashMap__insert`) |
| Module value | `Module` (`I32Map`) | unchanged (`I32Map`) |
| Module bundle value | `Module_Modules` (`I32Map_Modules`) | unchanged (`I32Map_Modules`) |

Notes:

- `__Modules` is emitted only when the signature has module parameters, just
  as today. A generic signature with module parameters has both
  `HashMap__i32__i32` and `HashMap__i32__i32__Modules`; `Hasher` has no module
  parameters so it has `Hasher__i32` but no `Hasher__i32__Modules`.
- The skeleton function prefix uses the *signature* type arguments supplied
  by the definition. Module arguments do not appear in the prefix because
  they do not affect the generated function body or its C signature; they
  are passed at run time through the bundle (the `__M` argument).
- Function-pointer typedef names are internal details, but they must be
  unique per signature instantiation. The non-generic names (`string_fn`,
  `insert_fn`) are preserved; new generic typedefs are prefixed with the
  instantiated vtable name. Existing non-generic names do not encode the
  signature and could collide in new code; see collision handling.
- Skeleton declarations themselves are not C declarations; only their
  instantiated functions are emitted. For a non-generic signature the current
  `Skel__fn` names are kept.

### Examples

| Chi source | Generated C type/function names |
| --- | --- |
| `Stringer :: signature { ... }`, `HelloString :: impl Stringer` | `Stringer`, `Stringer__Modules` (if any), `HelloString`, `HelloString__string` (unchanged) |
| `Hasher :: signature [T]`, `HasherI32 :: impl Hasher [i32]` | `Hasher__i32`, `Hasher__i32__hash_fn`, struct `Hasher__AStruct__i32`, module `HasherI32` of type `Hasher__i32` |
| `Hasher[Point]` with global `Point` | `Hasher__Point`, `Hasher__AStruct__Point`, `Hasher__Point__hash_fn` |
| `Hasher[Couleur]` with enum `Couleur` | `Hasher__Couleur`, `Hasher__AStruct__Couleur` |
| `HashMap :: signature [K, V] (H: Hasher[K])` instantiated `[i32, i32]` | `HashMap__i32__i32`, `HashMap__i32__i32__Modules`, `HashMap__Node__i32__i32`, `HashMap__Map__i32__i32`, `HashMap__i32__i32__insert_fn` |
| `SHashMap` skeleton of `HashMap` instantiated by `I32Map` | `SHashMap__i32__i32__insert`, `SHashMap__i32__i32__get`; `I32Map` has type `HashMap__i32__i32`; `I32Map_Modules` has type `HashMap__i32__i32__Modules` |
| `I32HashMap :: impl HashMap [i32, i32] (H: HasherI32)` | `I32HashMap` has type `HashMap__i32__i32`; functions `I32HashMap__insert`; `I32HashMap_Modules` has type `HashMap__i32__i32__Modules` |

The existing examples use non-generic signatures (`Stringer`, `Printer`,
`Say`, `Counter`, `Greeter`) or generic signatures (`Hasher`, `HashMap`,
`Equals`, `HasherText`). The former names stay unchanged. The latter
necessarily change from erased base names to instantiated names; their
module names (`HasherI32`, `I32Map`, `I32HasherText`) and runtime output do
not change. Existing c0gen snapshot `tests/tests-c0gen/test-complex-mod.out`
will be regenerated for this reason; all non-generic `.out` snapshots should
remain byte-identical.

### Escaping, ambiguity and collision handling

Identifiers may contain `_` in Chi. Raw C names such as `A__B` could therefore
collide with a mangled `A` instantiated with `B`. The mapping above avoids
ambiguity among mangled names by escaping every segment:

- `HashMap_Node` as a signature becomes `HashMap_uNode` in a mangled name.
- A type argument `My_Point` becomes `My_uPoint`.
- `Sig[A__B, C]` becomes `Sig__A_u_uB__C`, which is distinct from
  `Sig[A, B, C]` (`Sig__A__B__C`).
- Escaped segments never contain `__`: every `_` becomes `_u` (which still
  contains a single `_` followed by `u`). Therefore `__` is an unambiguous
  separator, and escaping is injective.

Non-generic compatibility names are not escaped, because they must match
current output (for example `Signer_uX` is only transformed inside a mangled
name; a non-generic signature named `Signer_uX` keeps that spelling).
Consequently a raw non-generic name can still happen to equal a generated
mangled name. The planner therefore maintains a **C name registry**:

- Before emission, register every C identifier that will be emitted in the
  ordinary identifier namespace: global struct/enum typedefs, signature
  vtable/struct/bundle/function-pointer typedef names, module globals,
  bundle globals, implementation/skeleton functions and top-level
  function/global names. Struct tags are emitted with the same spelling as
  their typedefs, so checking the ordinary namespace is sufficient.
- On insertion, compare the owning entity (for example "signature
  `HashMap[i32, i32]` vtable" versus "global struct `HashMap__i32__i32`").
  If two different entities produce the same C identifier, fail compilation
  with both source names and the colliding C name. No silent suffixing is
  done: generated C stays predictable, and the user can rename the Chi
  declaration.
- Also reject a declaration whose source name is a langtype name (`i32`,
  `u8`, ...), and reserve single uppercase letters for generic parameters
  (the existing struct check in `analyzetype` must be extended to enums and
  any other type declaration). Reject duplicate module parameters in a
  signature and any module parameter named such that both `p` and
  `p_Modules` cannot be fields (the analyzer currently does not check
  duplicate signature parameters).
- The collision registry is populated after the planner has resolved all
  instantiation names. Collisions that depend on an imported private name
  are resolved by the import layer's canonical names before the registry runs
  (see below).

### Imports and private names

`import` allows two files to contain private declarations with the same
source name, e.g. a private struct `Point` in `a.chi` and in `b.chi`. The
monomorphizer must not use raw source identifiers as the identity or C base
name of such types. The import layer should provide, for every top-level
declaration:

- a unique `TypeDecl`/`ModuleDecl` identity (for type equality and
  deduplication of instantiations), and
- a canonical C base name (`cname`): the raw source name for a public
  declaration in the flat public namespace, and a file-disambiguated name for
  private or otherwise renamed declarations.

For single-file programs (and public declarations in multi-file programs),
`cname` is the source identifier, so all existing generated C is unchanged.
Mangled names use `Escape(cname)` for every segment. Public generic
instantiations are shared across files because their signature and type
argument identities are the same; private types with the same source name in
different files produce different `cname`s and therefore distinct
instantiations. Private modules/bundles also use their canonical C names; the
same import layer decides whether they get `static` linkage in the merged
output.

## Instantiation discovery and sharing

### Entities to emit

For each emitted signature instantiation `I = (Sig, [a0..a(n-1)])`:

1. `typedef struct` forward declarations for its vtable type, its structs,
   and (when needed) its bundle type.
2. Definitions (`struct ... { ... }`) for every `SStruct` declared in `Sig`,
   with member types resolved against `I` (all signature generic parameters
   substituted by `a_i`). Struct definitions are topologically ordered by
   by-value dependencies; see "Recursive structs and layout" below.
3. The bundle struct `struct VName(I)__Modules` if `Sig` has module
   parameters. Each parameter field points to the target signature
   instantiation's vtable and, if that target has module parameters, to its
   bundle.
4. One function-pointer typedef per `SSign` in `Sig`, with concrete return
   and parameter types and, when `Sig` has module parameters, the extra first
   parameter `VName(I)__Modules *__M`.
5. The vtable struct `struct VName(I)` with one function-pointer field per
   signature function.

For each emitted skeleton specialization `(Skel, [a0..a(n-1)])`:

- prototypes and definitions for every function in `Skel`, named
  `JT(Skel, args)__fn`, with concrete parameter/return types and `__M` when
  the signature has module parameters.

For each implementation/definition:

- The module global of the instantiated vtable type and, when the signature
  has module parameters, its bundle global and initializer.
- Implementation functions (`Impl__fn`) with concrete types; definition
  function tables point at the shared skeleton specialization functions.

### Roots and closure

A worklist builds the instantiation set:

1. **Seed all non-generic signatures.** They are emitted unconditionally, as
   today, whether or not any module uses them.
2. **Seed every implementation and definition.** Each has a signature and a
   concrete type-argument list (`impl->generics` / `def->generics`). Resolve
   these arguments to `RType`s and add the resulting signature instantiation
   to the worklist. Every top-level implementation and definition is a root,
   including ones not referenced from `main`, because its module global is
   emitted.
3. **Process a signature instantiation `I`.** For each module parameter
   declaration `p: TargetSig[arg0, ..., arg(m-1)]` in `Sig`:
   - Resolve each `arg_j` in `I`'s substitution environment. An `arg_j` that
     is a generic parameter of `Sig` becomes the corresponding concrete
     `a_i`; a concrete type name becomes the corresponding `TypeDecl`.
     After substitution every argument must be a concrete type.
   - Form the target instantiation `J = (TargetSig, resolved args)` and add
     it to the worklist if not already present. This is how
     `HashMap[i32, i32]` discovers `Hasher[i32]` and `Equals[i32]`, and how a
     module parameter whose target signature itself has module parameters
     recursively discovers those instantiations.
   - If `TargetSig` has no generic parameters, its instantiation is the base
     `TargetSig` (raw names) and must have zero arguments.
4. **Skeleton specializations.** For each definition `D` using skeleton
   `S`, add `(S, D's signature instantiation args)` to the skeleton worklist.
   A skeleton belongs to a signature; its generic parameters are exactly
   that signature's generic parameters. If `S` is a skeleton of a
   non-generic signature, its current raw specialization `S__fn` is always
   emitted (preserving today's behavior for unused skeletons such as
   `tests/tests-c0gen/test-skel.in`). A skeleton of a generic signature has no
   standalone emission; only the specializations required by definitions are
   emitted.
5. Deduplicate with a table keyed by declaration identity plus resolved
   argument identities. Since type arguments can only be langtypes, global
   structs or enums (no nested type expressions in the syntax), the
   instantiation graph is shallow and finite. Recursive module-parameter
   references (a signature that names itself with the same arguments through
   a module parameter) terminate because the key is already present.
6. Module parameter *actual* modules in an implementation or definition are
   not used to discover the target instantiation: discovery comes from the
   target signature declaration in the signature's module-parameter list.
   Their actual modules are themselves roots (step 2), and validation checks
   that their instantiated signature matches the declared target
   instantiation. This keeps discovery independent of which module is bound.

Validation performed while resolving roots and module parameters:

- The number of type arguments supplied by an implementation/definition must
  equal the signature's generic parameter count (and be zero for a
  non-generic signature). Generic names in an implementation's or
  definition's argument list are unresolved errors; those lists are concrete.
- Each argument must be a concrete declared type: langtype, global struct or
  enum. Signature structs and signature instantiations as arguments are
  rejected in this version (see "Out of scope").
- For a signature's module parameters, the declared target signature must be
  compatible with the target signature named in its declaration
  (`issignatureequivalent` checks generic count), and if a module-parameter
  argument names a global type it must be in scope. Unlike current
  `signature_args_defined`, do not accept an arbitrary `genstructsym` name:
  signature structs are not valid generic arguments here.
- Actual module parameters supplied by an implementation/definition are
  validated against the expected target instantiation as described in
  "Implementations are concrete".

Implementation note: `parse_signature_params` stores the identifier after
`:` in `SSignature.signature`. In a signature's module-parameter list it is
the *target signature* name (`H: Hasher[K]`); in an implementation's or
definition's module list it is the *actual module* name
(`H: HasherI32`). The planner and `resolve` helpers must use the context to
distinguish the two; `getmodinfo` maps an actual module name to its signature
and instantiation. Module entries in implementation/definition lists may
also carry a `generics` array; the actual module's own instantiation from
`getmodinfo` is authoritative, and any listed arguments should be validated
against it rather than used to invent a new instantiation.

### Skeleton sharing across definitions

The skeleton specialization key is `(skeleton declaration, signature type
arguments)`. Module arguments are deliberately not part of the key:

```chi
MapA :: define SHashMap [i32, i32] (H: HasherI32A);
MapB :: define SHashMap [i32, i32] (H: HasherI32B);
```

Both definitions share `SHashMap__i32__i32__insert` and
`SHashMap__i32__i32__get`. They have separate vtable globals (`MapA`, `MapB`)
of type `HashMap__i32__i32` and separate bundles `MapA_Modules` and
`MapB_Modules` of type `HashMap__i32__i32__Modules`, whose `.H` fields point
inside to `&HasherI32A` and `&HasherI32B` respectively. The skeleton body only
reads its module arguments through `__M`, so the same specialized function is
valid for both. This is the direct analogue of today's single `SHashMap__insert`
being shared by all definitions, but specialized per type arguments.

If two definitions use the same skeleton with different type arguments
(`HashMap[i32, i32]` versus `HashMap[Point, i32]`), they get distinct
specializations and distinct vtable/struct types. If two different
implementations implement the same signature and type arguments, each still
emits its own `Impl__fn` functions and module global; only the vtable type is
shared.

### Emission order and determinism

The planner records instantiations in deterministic order:

- Signature instantiations are grouped by signature declaration order in
  `modsym[MODSIGN]`. Non-generic signatures come first within their own
  position (their existing order is unchanged); generic instantiations of a
  signature are ordered by first discovery from roots in module declaration
  order and FIFO worklist processing.
- Skeleton specializations are grouped by definition order (or first
  discovery order for shared skeletons), then skeleton declaration order.
- Implementations, skeletons and definitions are emitted in the current
  order: all implementations, then all skeletons, then all definitions.

`tests/tests-c0gen/test-complex-mod.out` will change because `Hasher` and
`HashMap` are generic and now emit instantiated types. No non-generic
`tests/tests-c0gen` expectation should change.

## Type representation in the analyzer

### Why identifier tokens are not enough

With monomorphization, a type is no longer determined by an identifier and a
pointer level:

- `Map` means a struct owned by a signature, and its C name depends on that
  signature's type arguments (`HashMap__Map__i32__i32`).
- Two different signatures can each declare a struct named `Node`; they are
  distinct types and must generate distinct C names.
- A module call can return a signature struct (`I32Map.make()`) into top-level
  code, where the struct's signature owner is not in any analyzer context.
  Its fields must still be resolved and its type must survive into local
  declarations (`m := ...`, `n := ...`), field accesses (`m.nodes`, `n.value`),
  address-of, dereference, subscript and `sizeof`.
- A skeleton body is shared by all instantiations. Its types must stay
  symbolic (generic `T`, signature struct `HashMap.Node` with symbolic
  arguments `[K, V]`) until generation for a particular instantiation.

Canonicalizing the existing `type` fields to mangled C names is not
sufficient: it would lose structural information (which signature, which
arguments), break existing analyzer output and generic-name handling, and
would still require a way to express symbolic generic types. Keeping erasure
and inserting casts is also impossible for by-value fields: C cannot lay out
or pass an unknown-size `T` by value without knowing `T`.

### Proposed `RType`

Introduce a structural descriptor in `analyzer.h` (or a small shared
`rtypes.h`/`rtypes.c` linked into both `analyzer` and `gen`):

```c
typedef enum {
    RT_UNSET = 0,
    RT_VOID,
    RT_LANG,       // langtype
    RT_ENUM,       // declared enum
    RT_STRUCT,     // declared global struct
    RT_GENERIC,    // generic parameter (symbolic)
    RT_SIGINST,    // instantiated signature module type
    RT_SIGSTRUCT,  // struct declared inside a signature
} ERTypeKind;

typedef intptr RTypeId;

typedef struct RType {
    ERTypeKind kind;
    intptr base;       // langtype ident; enum/struct ident; generic index/ident;
                       // struct ident inside owner signature
    intptr owner;      // signature declaration for RT_SIGINST/RT_SIGSTRUCT
    int nargs;         // number of signature type arguments (0 for non-generic)
    RTypeId *args;     // resolved argument RTypes, including symbolic ones
    int ptrlvl;        // number of ^ levels
} RType;
```

`RType` values are interned in a type table (arena-allocated) keyed by
`(kind, base identity, owner identity, args[], ptrlvl)`, or compared with a
structural equality helper if not interned. `RTypeId` is an offset/handle into
that table; `0` means "unset" (allocate a dummy at index 0 or reserve it).
`RT_VOID` is a distinct kind for functions that return nothing; it must not be
confused with an unset metadata field.

Key points about the fields:

- `base` for `RT_STRUCT`/`RT_ENUM` references a declaration identity, not just
  a source spelling; `TypeDecl` records the import-aware canonical C name.
  Under the import layer, `Point` in two files can have different identities
  and C names even if their source spelling is the same.
- `RT_GENERIC` is scoped to an owning signature and generic index. When
  resolving a function from a target signature (for example `Hasher`'s
  functions during `HashMap` analysis), resolve the target signature's
  declarations in the target context and immediately substitute the target's
  generic parameters by the target instantiation's arguments. The resulting
  `RT_GENERIC` nodes, if any, belong to the *enclosing* skeleton/signature
  (for example `Hasher[K]` yields argument `K` of `HashMap`). This invariant
  keeps substitution simple: all `RT_GENERIC` nodes in a skeleton AST refer to
  the skeleton's signature generic parameters, and in concrete contexts they
  never remain after substitution.
- `RT_SIGSTRUCT` carries both `owner` and `args`. Its identity is nominal:
  `(owner signature identity, struct declaration, args[])`, not its field
  layout. `HashMap.Map[i32, i32]` and another signature's `Map` with the same
  fields are distinct types.
- Pointer levels are part of the `RType` (or of a wrapper `{RTypeId base; int
  ptrlvl;}`). Keeping them in the descriptor makes equality, casts and
  `gentype` uniform. Helper operations: `rtype_ptr(t, n)`, `rtype_deref(t)`,
  `rtype_eq(a, b)` (structural, including `ptrlvl`), `rtype_is_concrete(t)`,
  and `rtype_subst(t, subst)`.

### Where `RType` is stored

Add an integer `rtype` field (a `RTypeId`, unset by default) to the AST nodes
that already carry inferred types, and to `SymInfo`:

- `SMember.rtype` — struct fields, function parameters and module-function
  parameters. One field serves both signature structs and function signatures;
  each declaration is analyzed in exactly one context.
- `SDecl.rtype` — local and global declarations.
- `SFun.rtype` / `SSign.rtype` — return type (`RT_VOID` for no return).
- `Mem.rtype`, `EBinop.rtype` (result) and `EBinop.optype_rtype` (promoted
  operand type used to select C helpers), `EUnop.rtype` and
  `EUnop.ttype_rtype` (type operand of `sizeof`), `ECall.rtype`,
  `EAccess.rtype`, `ESubscr.rtype`, `EStruct.rtype`, `ECast.rtype`,
  `EElem.rtype` — expression result types.
- `SymInfo.rtype` — local/global symbols. This is needed so an `EMEM` node can
  copy its variable's full type (for example an instantiated `Map`) and so
  field access can recover the owner/arguments.

At the same time, keep the legacy `type`/`ptrlvl`/`optype`/`ttype` fields.
Set them from `RType` with a `legacy_ident(RType)` helper:

- `RT_LANG`, `RT_ENUM`, `RT_STRUCT`, `RT_SIGSTRUCT`, `RT_GENERIC` use their
  source identifier (`i32`, `Couleur`, `Point`, `Map`, `Node`, `T`);
- `RT_SIGINST` uses the signature identifier;
- `RT_VOID` is `PTRNIL`;
- pointer level is copied.

This reproduces the values the current analyzer stores in all existing tests
(including `tests/tests-analyzer/test-complex-mod.out`), while `RType` is
authoritative and is what the generator reads. `printstmt`/`printexpr` need no
changes, so analyzer snapshots remain byte-identical. Module instantiation
metadata (an implementation's/definition's `SigInst`) is stored alongside the
module declaration (either a new `inst` field on `SModImpl`/`SModDef` ignored
by printers, or a symbol-keyed map in a planning table).

Using AST fields rather than an address-keyed side table keeps lookups cheap
and idiomatic for this codebase (the existing analyzer already writes inferred
`type` into expression nodes). A side table keyed by node address would also
work, but adds hashing to every generator type query and is harder to
maintain when nodes are created in arrays. Either way, the important rule is:
do not overwrite the shared symbolic metadata while specializing.

### Resolution rules

The analyzer gets a context carrying the current signature, current
implementation (if any), the current signature instantiation and whether
generic names are legal:

```c
typedef struct {
    SModSign *sign;      // current module signature, NULL at top level
    SModImpl *impl;      // concrete implementation context, NULL otherwise
    SigInst  *inst;      // current signature instantiation
    Bool allow_generics; // true in signatures and skeleton bodies
} TypeCtx;
```

Resolution of a source type occurrence `(ident, ptrlvl)`:

1. `input == PTRNIL` yields `RT_VOID` (only valid as a function return).
2. Look up the name in the type namespace for the current context:
   - language type -> `RT_LANG`;
   - global struct -> `RT_STRUCT` (including imported public/visible structs);
   - enum -> `RT_ENUM`;
   - if `ident` matches a generic parameter of the current signature and
     `allow_generics` is true -> `RT_GENERIC(owner=sign, index=i)`;
   - if inside a signature (`sign != NULL`) and `ident` names a struct declared
     in that signature -> `RT_SIGSTRUCT(owner=sign, struct=ident, args=current
     signature generic arguments)`.
   Resolution must check global types before signature-local names to preserve
   current shadowing behavior, and should diagnose an ambiguous name if a
   signature declares a struct with the same name as a global type. Do not use
   `genstructsym` as the lookup: it is a flat table and cannot distinguish
   owners. `searchgenstruct(ctx->sign, ident)` (scoped resolution) is the
   model.
3. Attach `ptrlvl` and return the `RType`.
4. Substitute `inst` arguments where the context requires concrete types. For
   example, when resolving a signature's function signature in an
   implementation, first resolve it in the signature's generic context and
   then substitute the implementation's concrete `inst`; when resolving a
   skeleton body, keep symbolic `inst` arguments (the signature's own generic
   parameters).
5. A generic name used in an implementation body or top-level declaration is
   an error (implementations are concrete); a generic name used in a skeleton
   signature/body is symbolic and valid.

When resolving a function signature for an instantiation `I`, use one shared
helper everywhere:

```c
resolve_sig_fun(SModSign *sig, SigInst *inst, SSign *fun,
                RTypeId *ret, RTypeId *param_types);
```

This resolves `fun->type` and each parameter in `sig`'s generic context (the
same logic used by `analyzemodsign`) and then applies `inst`'s substitution.
It is used for own-signature calls, implementation calls, skeleton calls,
module-parameter calls and top-level module calls. It is the replacement for
the current `getrealtype`/`convgen`/`analyzesignreturn`/`analyzeskelreturn`
paths, and it fixes the module-parameter bug noted above.

### Fields, pointers, casts, `sizeof` and substitution

- **Struct fields:** Given an `RType` for a struct value, resolve its declared
  member in the owner's generic context and substitute the struct
  instantiation's arguments:
  - for `RT_SIGSTRUCT`, build substitution `owner signature generic i ->
    struct_type.args[i]`; resolve the member type from the signature
    declaration and apply that substitution; the member's own `ptrlvl` is
    included in the result;
  - for `RT_STRUCT`, resolve the member in the global type context (no
    generics).
  The result is stored as `EAccess.rtype` and is the type passed to enclosing
  expressions. Pointer levels of fields are preserved: a field declared
  `^K` with `K = i32` yields `i32*`; a by-value field `K` yields `i32`.
- **Pointer levels:** `^` (`UOP_AT`) increments `ptrlvl`; dereference
  (`UOP_DEREF`) requires `ptrlvl >= 1` and decrements it; subscript (`ESUBSCR`)
  requires a pointer base and yields the same atomic type with `ptrlvl - 1`.
  The old prohibition on dereferencing a generic `T` (`analyzer.c:1012`) is
  lifted: `^T` becomes `^<concrete>` when specialized, and dereference is
  representation-independent. Field access still requires a struct value
  (`ptrlvl == 0`), as today; dereference a struct pointer first. Field access
  on a bare generic `T` remains an error because fields are unknown.
- **Casts:** Resolve the target with the same type resolver and store it in
  `ECast.rtype`. Keep the existing cast shape rules (scalar-to-scalar or
  pointer-involving casts); a by-value struct cannot be cast to/from a scalar,
  and by-value generic `T` casts remain disallowed (see generic rules).
  Pointer casts involving `^T` are allowed: after substitution they are
  ordinary `T*` casts, including `0 as ^T` (null pointer) and `p as ^u8`.
  Generation prints `(<gen_rtype(target)>)(expr)`, so casts contain concrete
  instantiated names instead of `void*`.
- **`sizeof`:** For `sizeof(<type>)`, resolve the type identifier in the
  current context and store the target `RType` in `EUnop.ttype_rtype`; for
  `sizeof(<expr>)`, the operand expression already has its `RType`. `typeof`
  generation prints `sizeof(<gen_rtype>)` after substitution. This handles
  `sizeof(Point)`, `sizeof(Couleur)`, `sizeof(Node)` inside a generic skeleton
  (becoming `sizeof(HashMap__Node__i32__i32)`), and `sizeof(T)` in a skeleton
  (becoming `sizeof(i32)` or `sizeof(Point)`). `sizeof` does not require
  knowing the concrete type at generic type-check time.
- **Substitution:** `rtype_subst(t, subst)` recursively rebuilds an `RType`:
  - `RT_GENERIC` with a matching `(owner, index)` is replaced by the mapped
    argument;
  - `RT_SIGINST`/`RT_SIGSTRUCT` substitute their `args` recursively;
  - atomic types are returned unchanged.
  `subst` maps the current signature's generic parameters to concrete
  `RType`s for an instantiation, or to symbolic outer `RType`s when resolving
  a target signature nested inside a symbolic skeleton. The generator calls
  `rtype_subst`/`gen_rtype` with the current `GenCtx` substitution; it never
  mutates the AST metadata.

### Type equality

Type checking compares `RType`s structurally:

- language types by langtype identity;
- global structs/enums by declaration identity (not by spelling; private
  imported types with the same name are distinct);
- signature structs by `(owner signature, struct declaration, args)` with
  recursive argument equality;
- generic parameters by `(owner signature, index)`;
- pointer levels must match exactly;
- `RT_VOID` only matches `RT_VOID`.

This replaces the current `type1 == type2 && ptrlvl1 == ptrlvl2` checks. For
existing valid code it is equivalent, because there was only one global type
namespace and no generic instantiation arguments. For new code it prevents
mixing e.g. `HashMap__Map__i32__i32` with `HashMap__Map__Point__Point`, or two
signatures' `Node` structs.

### Top-level code receiving instantiated signature types

After `analyzemodimpl`/`analyzemoooddef` have resolved each module's
signature instantiation (and stored it, e.g. in `mod_inst`), a top-level call
to a module is resolved as follows:

1. Identify the module value (`I32Map`, `CouleurTagger`, etc.) and look up its
   implementation or definition. Its stored `SigInst` gives the target
   signature instantiation: `HashMap[i32, i32]`, `Tagger[Couleur]`.
2. Find the signature function (`make`, `new_node`, `insert`, ...) and call
   `resolve_sig_fun(sign, inst, fun, ...)`. For `make :: fun () Map`, the
   result is `RT_SIGSTRUCT(owner=HashMap, struct=Map, args=[i32, i32])`; for
   `value_of :: fun (tag: Tag) T`, the parameter is
   `RT_SIGSTRUCT(owner=Tagger, struct=Tag, args=[Couleur])` and the return is
   `RT_ENUM(Couleur)`.
3. Store the call's result `RType` on `ECall.rtype`. Local declarations infer
   from it (`SDecl.rtype`, `SymInfo.rtype`); subsequent `EMEM` nodes copy it.
4. Field access (`m.nodes`, `tag.value`), dereference, subscript, casts,
   `sizeof`, assignment and calls then operate entirely on `RType`s, so no
   function signature or module context is needed in top-level code.

`SDecl`/`Expression` legacy `type`/`ptrlvl` fields are derived from `RType`
as described above, so source-level diagnostics and snapshots still show
`Map`, `Node`, `Couleur`, etc., while generation uses the concrete C names.
This also makes `struct_owner` in `gen.c` obsolete: the owner and arguments are
in the `RType`.

## Generic type checking rules

### Signatures

- Remove the requirement that a generic parameter be used only behind a
  pointer. In `sign_is_type_exist`, allow `RT_GENERIC` at any `ptrlvl` in
  struct fields, function parameters and return types. A generic field like
  `value: T` is valid for every concrete `T` because C structs can contain
  any complete type; C struct copy/assignment handles both scalars and
  structs.
- Signature structs may be used by value as fields, parameters and returns as
  well (existing `test-generics.chi` already passes `Map` by value). Add a
  by-value containment check to reject infinite-size structs: build a graph
  inside each signature instantiation where `A -> B` exists if `A` has a
  member of type `B` with `ptrlvl == 0` (`B` is a struct of the same
  signature); a cycle is an error (`struct Node contains itself by value`).
  Pointer members do not create an edge. Emit struct definitions in
  topological order (see below).
- Module parameter generic arguments: an argument may be an enclosing generic
  parameter or a concrete type (langtype/global struct/enum). Reject
  signature-local structs, signature names, nested generic expressions and
  undefined names. Update `signature_args_defined` accordingly instead of
  accepting any `genstructsym` entry.
- Keep the existing single-uppercase-letter generic parameter rule and extend
  the "one-letter uppercase names are reserved" restriction to enum
  declarations and any other type declarations.

### Implementations are concrete

- `impl_verify_generics` resolves the implementation's concrete type
  arguments and validates each is a concrete type (langtype/global struct/
  enum). It still builds the legacy `convtab` for snapshot/debug compatibility
  and additionally stores the resolved `SigInst`.
- `impl_verify_module` resolves each declared module parameter to a target
  `SigInst` using the implementation's type arguments, then compares it
  structurally with the actual supplied module's `SigInst` (from
  `getmodinfo`). This replaces the current raw-name/generics comparison and
  catches mismatches such as passing a `Hasher[i8]` module where
  `Hasher[i32]` is required.
- `impl_verify_funsig` compares resolved signature types (via
  `resolve_sig_fun` with the implementation's `SigInst`) against the
  implementation's declared parameter/return types resolved in the concrete
  context. `Map` in the implementation resolves to the same
  `RT_SIGSTRUCT(owner=HashMap, args=[i32, i32])` as in the signature, so the
  implementation can keep writing `Map`; generic names `K`/`T` are not legal
  in the implementation's own declarations.
- Bodies of implementations are analyzed with the concrete `SigInst`.
  Signature struct field accesses, signature calls and module-parameter calls
  all resolve to concrete `RType`s. No generic value operations are allowed
  in implementations because all types are concrete; the ordinary language
  rules apply.
- `analyzemodskel`/`skel_verify_sign`: a skeleton is checked against its
  signature's symbolic declarations. Resolve both the signature function and
  the skeleton function in the signature's generic context and compare
  `RType`s; copy the signature's symbolic `RType`s onto the skeleton
  `SFun`/`SMember` nodes. Skeleton bodies are analyzed with a symbolic
  `SigInst` (signature generics mapped to themselves).
- `analyzemoddef`: resolve concrete type arguments and module parameters
  exactly as for implementations; validate the skeleton's signature and
  generic count; record the skeleton specialization key for the planner. No
  body is analyzed.

### Allowed operations in generic skeletons

Skeletons are type-checked once, generically. An operation is allowed if it
makes sense for every possible instantiation; operations that require
representation knowledge of `T` are rejected, even if some instantiation
would make them valid. This is the conservative "generic code is
representation-independent" rule; per-instantiation re-typechecking is a
larger design that could later allow more, but is out of scope.

Allowed on a generic value of type `T`:

- declaration, assignment/copy, parameter passing, returning, struct literal
  initialization and field storing;
- taking its address (`@v` -> `^T`), dereferencing `^T` (`^p` -> `T`),
  subscripting `^T`, pointer arithmetic with `^T` and integer operands,
  pointer comparisons (`^T == ^T`, etc.), and pointer casts involving `^T`
  (`0 as ^T`, `p as ^u8`, `p as u64`);
- passing generic values to signature functions whose parameters are the same
  `T`, own/module calls returning `T`, and `sizeof(T)` (resolved at
  specialization);
- using signature structs by value or pointer even when their fields are `T`
  (`Box { value: v }`, `b.value`, `node[0].value`);
- omitted fields in struct literals remain zero-initialized, which yields a
  valid zero value for scalar or struct `T` through a struct literal.

Disallowed/unchanged in a generic skeleton:

- arithmetic, bitwise or shift operators on a by-value generic `T` (even if
  `T` might be `i32`, the analyzer does not know that; pointers support
  pointer +/- integer as above);
- comparisons/equality on by-value generic `T` (pointer comparisons are
  allowed); conditions must be concrete `bool`;
- casts to or from a by-value generic `T` (`0 as T`, `v as u32`), because C
  would be invalid for some `T` (for example a struct). Casts involving `^T`
  are allowed;
- integer/float/string literals where a by-value `T` is expected (same reason;
  use a parameter, a field value, a module call result, or a zero-initialized
  struct field instead of `0 as T`);
- field access on a bare generic value `T` (`^T` does not help: dereferencing
  yields a bare `T` again, and there is no field-table constraint), struct
  literal construction of `T`, using `T` as a loop index or subscript index,
  and using a generic value as a boolean condition.

Consequences for tests: generic skeleton code for a by-value value should
pass values through parameters/fields/module calls rather than synthesizing
literals of type `T`. For example, a skeleton cannot write
`return 0 as V;` for generic `V`; it can return a stored `V` field, a
parameter, or call a module parameter that returns `V`. This is consistent
with existing language rules for concrete struct types (`0 as Point` is
already rejected).

### Struct literals and local declarations

- **Struct literal of a signature struct** (`Box { value: v }`): resolve
  `Box` in the current context to `RT_SIGSTRUCT(owner, args)` (global structs
  behave as today). Resolve each provided member in the owner context and
  substitute the struct's arguments; compare each element expression's
  `RType` with the member `RType` (including `ptrlvl`). Store the struct
  `RType` on `EStruct.rtype`; generated C uses the mangled struct name and
  compound literal. Omitted fields remain omitted in the C initializer, so C
  zero-initializes them.
- A struct literal naming a bare generic `T` is rejected (`T` is not a struct
  declaration in the current signature).
- **Local declarations** (`x :: expr` or explicit annotation):
  - In skeleton bodies, explicit annotations may name `T`, `^T`,
    signature structs, or concrete types; resolve in the signature's symbolic
    context. `x : T = v` and `x :: v` where `v: T` are allowed; `x : T = 0`
    is rejected because a literal cannot initialize an unknown by-value
    generic (see above).
  - In implementation/body/top-level contexts, explicit annotations resolve
    in the concrete context; generic names are errors.
  - In all contexts, store the resolved `RType` on `SDecl.rtype`, and copy it
    into `SymInfo.rtype` when inserting the symbol. Legacy `decl->type` is
    derived with `legacy_ident` for snapshots.
  - Declaration code generation prints `<gen_rtype(decl->rtype)> name = expr;`.
- **Assignments** compare `RType`s structurally (`ptrlvl` included), which
  permits assigning `T` to `T` in a skeleton and instantiations such as
  `Point` to `Point` by value; C struct assignment handles the copy.

### Calls and module parameters

All call forms share target resolution:

- **Own-signature call in an implementation/skeleton:** find the signature
  function in `ctx->sign`; target instantiation is the current `SigInst`
  (concrete for an implementation, symbolic for a skeleton). Resolve
  return/params with `resolve_sig_fun`. Inside a skeleton specialization the
  generated self-call uses the specialized prefix (`SHashMap__i32__i32__fn`);
  inside an implementation it uses the implementation prefix
  (`Impl__fn`).
- **Calls through a module parameter (`H.f`):** the target signature is the
  module parameter's declared signature and the target instantiation is
  resolved from that declaration's generic arguments in the current context.
  In an implementation those arguments resolve to concrete types; in a
  skeleton they remain symbolic (`RT_SIGINST(Hasher, [RT_GENERIC(K)])`),
  becoming `Hasher__i32` when specialized. Resolve target function
  return/params with that target instantiation, not with the enclosing
  implementation's conversion table. This permits by-value generic results
  such as `Getter[T].get() :: T`.
- **Top-level/global module call (`I32Map.f`):** look up the implementation or
  definition, get its stored `SigInst`, resolve `f` with `resolve_sig_fun`.
  No enclosing context is required.
- **Top-level function call:** resolve the top-level function's parameter and
  return `RType`s in the top-level context (concrete only). The existing
  exact-type rules apply, including literal adaptation for concrete numeric
  types.

Argument checking uses `rtype_eq` between each expression's `RType` and the
resolved parameter `RType`. For concrete expected scalar types, retain the
current literal rules (`ECSTI`/`ECSTF` adapt to the expected numeric type;
`bool` literals remain bool; strings remain `^u8`). Module parameters with
their own module parameters are still represented as extra bundle fields and
calls; they do not change the type-level signature resolution except that
their target `SigInst` may recursively have a bundle type.

## Code generation changes

### `GenCtx`

Extend the current `GenCtx` (`gen.c:325`) with the instantiation and
substitution for the section being emitted:

```c
typedef struct {
    SModSign *sign;        // signature for module code
    SModImpl *impl;        // implementation, or NULL for skeleton
    SModSkel *skel;        // skeleton, or NULL for implementation/top level
    const char *prefix;    // implementation name or specialized skeleton prefix
    Bool inmod;
    SigInst *inst;         // current signature instantiation (NULL at top level)
    TypeSubst *subst;      // generic parameter -> concrete RType for this emission
    Bool is_skeleton_spec; // optional: for comments/diagnostics only
} GenCtx;
```

- `inst`/`subst` are set when emitting a signature instantiation's types, an
  implementation (concrete substitution), or a skeleton specialization
  (definition's concrete arguments).
- Top-level code has `ctx == NULL` or an empty context; all its `RType`s are
  already concrete.
- `gen_rtype(rt, ctx)` substitutes through `ctx->subst`, then prints the C
  type name and stars. `gen_vtable_name(inst)` and `gen_bundle_name(inst)`
  implement the naming rules. `gen_rtype` must never mutate the input
  `RType` or AST.
- Add a `GenCtx`-aware type emitter replacing `gentype` for all typed nodes
  and declarations. During staged migration a legacy fallback can remain for
  nodes whose `rtype` is unset, but after the switch all generator paths use
  `RType`. Generated non-generic C must remain byte-identical, so
  `gen_rtype` must produce the same spelling/stars as `gentype` did for those
  cases.

### Signature, implementation, skeleton and definition emission order

`genmod` should emit the module section in this order (keeping current
formatting for non-generic sections):

1. **Forward typedefs.** For each emitted signature instantiation in
   deterministic order:
   - `typedef struct <VName> <VName>;`
   - if the signature has module parameters, `typedef struct
     <VName>__Modules <VName>__Modules;`
   - for every struct declared in the signature, `typedef struct
     <StructName> <StructName>;`
2. **Composite definitions.** For each instantiation:
   - struct definitions in topological order by by-value containment (all
     forward typedefs already exist, so pointer fields to later structs are
     valid);
   - bundle struct definition (if any), with fields referring to target
     instantiation vtable/bundle types;
   - function-pointer typedefs with concrete types;
   - vtable struct definition.
3. **Module declarations.** `extern` declarations for implementation and
   definition module globals and their bundles (or static tentative
   declarations for private imported modules; see imports), before any
   implementation/skeleton/definition section. Each uses the module's
   instantiated vtable/bundle type. Preserve current ordering: implementations
   then definitions.
4. **Implementations.** For each `SModImpl` with a body, emit function
   prototypes, functions and vtable/bundle initializers using its
   instantiation. Update `I`'s vtable type and bundle field types; no casts.
5. **Skeletons.** For each skeleton specialization, emit function prototypes
   and bodies with the specialized prefix. Non-generic skeletons keep raw
   names and are emitted even without definitions, as today.
6. **Definitions.** Emit each `SModDef`'s vtable initializer pointing at its
   skeleton specialization's functions, and its bundle initializer binding
   actual module values.

Top-level generation stays where it is today: `// --- TYPES` (global structs
and enums) first, then constants, top-level function prototypes, the module
section, then top-level function bodies. Global structs/enums are therefore
complete before any module type or by-value instantiation uses them. Top-level
function prototypes cannot name instantiated signature structs because the
syntax provides no qualified type name; top-level function bodies can use
them after module definitions because `genmod` runs before `// --- FUNCTIONS`.

Forward declarations required:

- all signature vtable/bundle/struct typedefs before any composite type using
  them (and before module section bodies);
- all implementation/skeleton function prototypes before their bodies (static
  prototypes are already emitted per section; skeleton specialization
  prototypes must be emitted before skeleton bodies; definitions come after
  skeletons);
- all module globals and bundles declared before implementations, skeletons
  and definitions so bundles can point to modules declared later.

### No `void*` and no vtable casts

Function-pointer typedefs and implementation/skeleton definitions use the
concrete instantiated types everywhere:

```c
/* Hasher[Point] */
typedef i32 (*Hasher__Point__hash_fn)(Point* v);
struct Hasher__Point {
	Hasher__Point__hash_fn hash;
};
static i32 HasherPoint__hash(Point* v);
Hasher__Point HasherPoint = (Hasher__Point) {
	.hash = HasherPoint__hash,          /* no (hash_fn) cast */
};
```

```c
/* HashMap[i32, i32], pointer fields; Node/Map names are illustrative */
typedef struct HashMap__i32__i32__Modules HashMap__i32__i32__Modules;
struct HashMap__i32__i32__Modules {
	Hasher__i32 *H;
};
typedef struct HashMap__Node__i32__i32 HashMap__Node__i32__i32;
struct HashMap__Node__i32__i32 {
	i32* key;
	i32* value;
};
typedef bool (*HashMap__i32__i32__insert_fn)(
	HashMap__i32__i32__Modules *__M,
	HashMap__Map__i32__i32 *map,
	i32* key,
	i32* value);
struct HashMap__i32__i32 {
	HashMap__i32__i32__insert_fn insert;
};
static bool I32HashMap__insert(
	HashMap__i32__i32__Modules *__M,
	HashMap__Map__i32__i32 *map,
	i32* key,
	i32* value);
HashMap__i32__i32 I32HashMap = (HashMap__i32__i32) {
	.insert = I32HashMap__insert,       /* no cast */
};
HashMap__i32__i32__Modules I32HashMap_Modules = {
	.H = &HasherI32,                    /* Hasher__i32* matches */
};
```

For a by-value generic field, the C struct simply has the concrete field
type, for example `struct Tagger__Tag__Couleur { Couleur value; i32 code; };`
and `typedef i32 (*Box__i32__get_fn)(Box__Cell__i32 c);`.

All `sighasmodules`/`hasgen` branches that currently cast function pointers in
`genimpl` are removed for generic signatures; generic and non-generic
vtables both use direct assignments because implementation and skeleton
parameter types have been checked against the instantiated signature. For
non-generic signatures generator output is unchanged.

Bundle construction:

- For each module parameter `p: TargetSig[args]` of the instantiated
  signature, the bundle field is `<TargetVName> *<p.ident>`.
- If `TargetSig` itself has module parameters, add `<TargetVName>__Modules
  *<p.ident>_Modules`.
- A module's bundle initializer assigns `.p = &<ActualModuleCName>` and, when
  needed, `.p_Modules = &<ActualModuleCName>_Modules`. Actual module names
  are the concrete modules named in the implementation/definition's module
  list. For a generic parameter target, `<TargetVName>` uses the resolved
  target instantiation (`Hasher__i32`, `Hasher__Point`); for a non-generic
  target it is the raw signature name (`Stringer`), while the bundle type is
  `Stringer__Modules`.
- Example for `HashMap[i32, i32] (H: Hasher[i32])`:
  `HashMap__i32__i32__Modules { Hasher__i32 *H; }` and initializer
  `.H = &HasherI32`.
- Example where `Hasher` itself takes a module parameter: target has bundle
  `Hasher__i32__Modules`; the outer bundle gets `.H_Modules`; the skeleton
  call emits `__M->H->hash(__M->H_Modules, ...)`; the actual module supplies
  `HasherI32_Modules`.

### Calls, self-calls and module parameters

- **Global module value** (`I32Map.make(...)`, `I32Map.insert(...)`): emit
  `I32Map.make(...)` when the signature has no module parameters, or
  `I32Map.make(&I32Map_Modules, ...)` when it does. `I32Map` is a global struct
  value of type `HashMap__i32__i32`, so `.` is used; `&` supplies the bundle.
  No instantiation-specific syntax is needed beyond the global's type.
- **Module parameter inside an implementation/skeleton** (`H.hash(...)`):
  if the target signature has no module parameters, emit
  `__M->H->hash(...)`; if it does, emit
  `__M->H->hash(__M->H_Modules, ...)`. The target function pointer type is
  concrete, and `__M->H` points to the target instantiation vtable. This is
  the same shape as today's lowering, with concrete types.
- **Own signature function** (including recursion): emit
  `<ctx->prefix>__fn(<__M if the signature has modules>, args)`. `ctx->prefix`
  is the implementation name, or `JT(Skel, args)` for a generic skeleton
  specialization; for a non-generic skeleton it remains the skeleton name.
  Recursive calls therefore target the same specialized symbol and forward
  the current `__M`. Existing recursion tests (`test-self-call.chi`) keep
  working, and a generic recursive skeleton gets a self-call such as
  `SHashMap__i32__i32__insert(__M, ...)`.
- **Top-level functions** called from module bodies or module code: emit the
  normal C symbol name; parameter type checking already matches concrete
  types. There are no generic top-level functions in this scope.
- **Non-generic signatures:** `sighasmodules` false means no `__M` and no
  bundle; function-pointer typedefs are raw `<fn>_fn`; vtable type/struct
  names raw; module globals/bundles raw; definitions assign raw
  `Skel__fn`. All existing tests and examples using non-generic modules
  produce the same C as before (modulo unrelated generator changes being
  avoided).

## Interaction with imports and enums

### Imports

Imports are implemented first and should expose a merged, analyzed program
model. Monomorphization requires:

- **Stable declaration identities and canonical C names.** As described in
  "Imports and private names", type/struct/enum/module/signature/skeleton
  identities must not be raw interned strings alone. The planner keys
  instantiations by declaration identity and uses the import layer's `cname`
  for emitted C base names and mangled segments. Public declarations keep
  their source spelling (flat public namespace); private duplicates get
  file-disambiguated C names and static linkage as decided by the import
  implementation.
- **Merged analysis order.** All imported declarations must be available to
  the existing analysis passes before monomorphization planning runs: global
  types/enums, then signatures (including imported and private ones),
  implementations, skeletons, definitions, top-level functions. Planner roots
  include declarations from all files; generic instantiations of the same
  public signature with the same public type arguments deduplicate across
  files. Private generic instantiations in different files have different
  identities/names and do not collide.
- **Visibility and linkage.** `analyzepub`/visibility checks apply to generic
  arguments and module parameters: a public implementation/definition cannot
  bind a private type as a generic argument or a private module as a module
  parameter. Public modules are exported with external linkage; private
  modules/bundles use the import layer's file-local names/linkage. The
  generated C remains a single translation unit in the current driver.
- **Import fixtures using generics.** Add imported generic modules/structs
  after the basic import tests: e.g. a public generic `Box[T]`/`Hasher[T]`
  in a library file, instantiated by a public implementation/definition or by
  an importer; a public generic module instantiated with an imported public
  enum/struct; and two files using their own private structs with the same
  name as type arguments to the same public generic signature. These exercise
  canonical naming and deduplication.
- If the import implementation later emits more than one C file, the planner's
  instantiation list and skeleton sharing key remain valid, but linkage and
  cross-file sharing would require emitting shared signatures/instantiations
  in a common header or declaring them `extern`; that is outside this plan
  (current `gen` emits one C file).

### Enums

Enums integrate as a new concrete type kind:

- The parser/analyzer/type table gains enum declarations in the global type
  namespace (`SENUM`/an enum table). `RType` gains `RT_ENUM`; a `TypeDecl`
  records its canonical C name and visibility. Enum definitions are emitted in
  the `// --- TYPES` section before global constants and modules, so a by-value
  enum field or parameter is a complete type before any module type uses it.
- `isconcretetype` for generic arguments and implementation/definition
  arguments includes langtypes, global structs and enums. Enum names are
  validated like struct names (no reserved one-letter uppercase/generic
  names, no langtype collisions).
- Instantiating a generic signature with an enum produces names such as
  `Hasher__Couleur`, `Tagger__Tag__Couleur`, `Tagger__Couleur`; the enum C
  type is used by value/pointer exactly like a scalar/struct type. The
  planned fixture `tests/planned/enums/test-enums-generic-arg.chi` is a direct
  acceptance test: `Tag` has a by-value `value: T` field, `CouleurTagger`
  implements `Tagger[Couleur]`, and top-level code receives `Tag`, accesses
  `.value`/`.code`, and passes it to `value_of`.
- Generic skeleton rules still apply: a skeleton does not know `T` is an enum
  and therefore cannot perform enum-specific comparisons/arithmetic on `T`; it
  can copy, pass, store, return, take addresses of and dereference enum
  values. Concrete enum implementations use the enum's ordinary language
  rules (same-enum comparisons, explicit casts per the enum feature).
- `sizeof(Couleur)` is supported via the ordinary `RType` path.

## Staged implementation order and checkpoints

The work is split so that each checkpoint runs the existing test suite; only
generic c0gen snapshots intentionally change.

### Stage 0 — prerequisites (imports, enums)

Land the import merge/canonical-name layer and enum support first, including
their fixtures. No monomorphization changes yet. Checkpoint: `make check` on
the existing suite plus any new import/enum tests as they are integrated.

### Stage 1 — `RType` infrastructure and analyzer metadata

- Add `RType`/`RTypeId`, type table, `TypeDecl`/declaration identities and
  helpers (`rtype_ptr`, `rtype_eq`, `rtype_subst`, `rtype_is_concrete`,
  `legacy_ident`). Add `rtype` fields to AST nodes and `SymInfo`; add module
  instantiation storage.
- Resolve existing types in the analyzer and populate `RType` metadata while
  preserving legacy fields/output: global types, langtypes, signature structs
  (owner + current signature arguments), signature function signatures,
  generic parameters symbolically in skeleton contexts, concrete types in
  implementation/top-level contexts. Make `analyzefun`/`impl_verify_funsig`/
  `skel_verify_sign`/`analyzemodsign`/body analysis populate metadata.
- Replace `searchstruct`/`struct_owner` resolution for signature structs with
  scoped `(owner, args)` resolution; remove reliance on the flat
  `genstructsym` lookups. Fix `resolve_sig_fun` target-instantiation resolution
  for module-parameter calls (including symbolic target generic substitutions).
- Keep by-value generic validation disabled for now (still reject generic at
  `ptrlvl == 0`) and keep the old generator paths untouched.
- Suggested verification: build compiler and run an internal/debug assertion
  that every `type` field touched by existing tests has a matching
  `legacy_ident(rtype)`; compare generated C for all existing tests.
- Checkpoint: `make tests`, `make runtime-test`, `make e2e` all pass with
  **zero output changes** (analyzer, parser and c0gen snapshots unchanged).
  Existing generic pointer-only tests now carry RType metadata but still use
  old codegen.

### Stage 2 — monomorphized generic signatures (pointer-only generic subset)

- Implement the instantiation planner: roots, module-parameter closure,
  skeleton specializations, deterministic ordering, name registry.
- Implement naming/mangling and `GenCtx` substitution; switch module type,
  struct, bundle, function-pointer, implementation, skeleton and definition
  emission to `RType` for generic signatures. Remove vtable casts and `void*`
  generic names in generic output. Keep non-generic emission byte-identical.
- Allow signature structs in top-level locals/field access via `RType` (this
  already works for pointer-only generic signatures; no by-value generic
  fields yet).
- Regenerate `tests/tests-c0gen/test-complex-mod.out`; add a generic c0gen
  snapshot if helpful. Run the C compile check over all c0gen snapshots.
- Checkpoint: `make tests` passes with non-generic snapshots unchanged and
  `test-complex-mod` regenerated; `make e2e` passes all existing generic and
  example programs (`test-generics`, `examples/hashmap.chi`,
  `examples/modules.chi`, `test-module-params`, `test-self-call`). Inspect
  generated C for `Hasher__i32`/`HashMap__i32__i32` and absence of `void*`
  casts in their vtables and bundle.
- Add/confirm a pointer-only top-level access test (e.g. receive `Node`, access
  `n.val`) to validate the analyzer side before by-value support.

### Stage 3 — by-value generic support

- Relax signature validation to allow generic parameters at `ptrlvl == 0` in
  fields, parameters and returns; add by-value struct containment/cycle
  checking and topological struct emission; implement `sizeof(T)`/by-value
  generic struct literals/locals/assignments per the generic rules above.
- Lift the generic dereference prohibition; ensure casts, `sizeof`,
  pointer arithmetic and field access all use substituted `RType`s.
- Update `impl_verify_module` to compare instantiated module parameters and
  `analyze` target substitutions; ensure generic module-parameter returns
  (`fun() T`) resolve correctly in implementations and skeletons.
- Add the by-value e2e tests listed in the test plan (scalar and `Point` by
  value, generic fields/returns, top-level signature structs, enum generic
  arg fixture if enums are ready).
- Checkpoint: all existing tests/e2e/examples pass, all new by-value tests
  pass, `make tests` (including c0gen compile check) passes. Inspect generated
  C for by-value fields such as `Point value;` and no casts between vtable
  function pointers.

### Stage 4 — sharing, nested module parameters, imports and collision cases

- Add tests for two definitions with the same skeleton/type arguments but
  different module arguments (shared skeleton functions, distinct vtables and
  bundles), two instantiations of the same signature, nested module parameters
  with their own bundles, by-value generic returns through module parameters,
  and generic use across imports/private names.
- Add negative tests for non-concrete arguments, unsupported signature struct
  arguments, recursive by-value structs, disallowed generic operations, and
  mangled-name collisions; implement diagnostics in the planner/analyzer.
- Checkpoint: all above plus `make check`; c0gen snapshot/compile check for a
  fixture with shared skeleton specializations (grep/verify single function
  definition).

### Stage 5 — cleanup and documentation

- Remove legacy generator fallbacks (`gentype` void erasure path,
  `struct_owner` scanning, `hasgen` casts, obsolete `getrealtype` paths where
  no longer used), keeping legacy `type` fields only for diagnostics if still
  needed or migrating printers deliberately.
- Update `docs/module-codegen.md` (replace erasure section with
  instantiation/naming rules), `README.md` known limitations (by-value
  generics no longer pointer-only/erased), and docs examples for the new
  generated C names. Keep `docs/interfaces.txt` or mark it historical.
- Run `make check`, review generated C diffs for all snapshots, and ensure no
  unintended non-generic output changes.

## Risks, edge cases and out of scope

### Risks and mitigations

- **Snapshot churn:** Only generic c0gen output should change; analyzer
  snapshots can remain identical by keeping legacy fields derived from
  `RType` and not modifying `printstmt`. Verify with `git diff` after each
  stage; update only intentionally changed `.out` files.
- **Large analyzer refactor:** Type resolution is spread across
  `analyzer.c` (`analyzefunexpr`, calls, struct literals, casts, `sizeof`).
  Mitigate by introducing `resolve_type`, `resolve_sig_fun`, `resolve_field`
  and using them from all call sites; keep old fields populated for gradual
  migration. Strict assertions/helpers will catch missing metadata during
  stage 1.
- **Generic target substitution bug:** The current implementation applies the
  enclosing implementation's conversion table to module-parameter target
  signatures. Centralizing on `(target signature, target instantiation)` is
  required for by-value generic returns/params through module parameters.
- **C completeness/order:** By-value fields create real C struct layout
  dependencies. Forward typedefs are always complete only for pointers;
  topological order plus by-value cycle detection is required. Global structs
  and enums must be defined before module instantiations that embed them by
  value. `sizeof` of a struct requires its definition before use.
- **C ABI and by-value structs:** Passing/returning structs by value is valid
  C; compound literals with omitted fields zero-initialize; copies are
  supported. Watch for `const`/temporary compound literals in return
  positions (valid in C99/gnu11) and for generated C warnings in c0gen compile
  checks.
- **Skeleton AST reuse:** Never mutate AST `RType`s or legacy fields when
  specializing; the same skeleton function emits once per type-argument set
  and may be shared by multiple definitions. Any generator cache keyed only
  by node address without instantiation is a bug.
- **Name collisions:** Escaping handles underscore ambiguity among mangled
  names; a registry is still required for raw non-generic names, modules,
  bundles and user-declared names that resemble mangled names. Reject early
  with a clear message rather than silently renaming.
- **Imports:** Private duplicate names, file-scoped linkage and cross-file
  deduplication must be settled by the import layer's canonical names; do not
  run monomorphization on raw interned names if private duplicates exist.
- **Enums:** Ensure enum C representations are complete before module types;
  preserve nominal enum identity in `RType`; keep enum-specific operations out
  of unknown generic code.

### Out of scope for this implementation

- Generic top-level functions (no syntax currently) and generic functions
  outside signature/skeleton/implementation/definition modules.
- Generic structs/enums declared at top level (`Struct :: struct [T] ...` is
  not syntax; only signature-internal generic structs exist).
- Nested generic type expressions or generic type aliases (e.g.
  `Foo[Bar[i32]]` as a type argument/field type); parser only accepts plain
  identifier type arguments. In particular, using a signature struct or an
  instantiated signature as a generic argument is rejected in this version.
  Type arguments are restricted to langtypes, global structs and enums.
- Per-instantiation re-analysis/template-style type checking of skeletons
  (e.g. allowing `x + y` on `T` when `T` is later instantiated as `i32`).
  Skeleton semantics stay representation-independent.
- Generic variadic functions, function-pointer source types, arrays/vectors of
  generic types (no language syntax), generic methods outside modules, and
  generic module *values* as first-class arguments beyond existing module
  parameters.
- Automatic dereference/field access through struct pointers (must deref
  first, as today); top-level explicit type annotations naming an instantiated
  signature struct (no syntax exists; inference from module calls works).
- Separately compiled C translation units / cross-TU monomorphization and
  link-time deduplication. The current generator still emits one C file.
- General optimization of monomorphization (e.g. erasure for pointer-only
  generic signatures, structural deduplication of layout-identical
  instantiations, or `static`/section GC). One specialization per concrete
  type-argument tuple is the predictable baseline.

## Test plan

### Existing tests that must keep passing

- **Lexer/parser snapshots:** all `tests/tests-{lexer,parser}` must be
  unchanged.
- **Analyzer snapshots:** all `tests/tests-analyzer` outputs should remain
  unchanged, including `test-complex-mod.out` (source-level AST and legacy
  type names are preserved). New `rtype` metadata is not printed.
- **c0gen snapshots:**
  - All non-generic `.out` files must remain byte-identical:
    `test-access`, `test-as`, `test-def`, `test-for`, `test-fun`, `test-impl`,
    `test-ops`, `test-pub`, `test-sign`, `test-skel`, `test-struct`.
  - `test-complex-mod.out` is the one existing expected change: `Hasher`,
    `HashMap`, `Hasher__AStruct`, `HashMap__Node`, `HashMap__Map`,
    `HashMap__Modules`, `SHashMap__*` and vtable casts are replaced by
    instantiated names and cast-free assignments.
  - `tests/test-c0gen-compile.sh` must compile every generated C snapshot,
    including the regenerated generic one.
- **Runtime tests:** `make runtime-test` unchanged (this plan does not touch
  `runtime/c0.h`).
- **End-to-end tests (`tests/e2e`):** all existing `.out` results unchanged:
  `test-args`, `test-control`, `test-fib`, `test-generics`,
  `test-hello`, `test-language`, `test-module-params`, `test-modules`,
  `test-operators`, `test-pub`, `test-self-call`, `test-structs`.
  `test-generics.chi` directly exercises pointer-generic modules, a
  by-value signature struct `Map` (`make`/`insert`/`get`) and skeleton
  `__M` forwarding; `test-module-params.chi` exercises non-generic module
  parameters; `test-self-call.chi` exercises recursion.
- **Examples:** all `examples/*.chi` outputs unchanged; `hashmap.chi`
  (generic `HashMap`/`Hasher`/`Equals`, definitions and implementation),
  `modules.chi` (non-generic modules, generic `Hasher`/`HasherText` with
  nested module parameter), `structs.chi`, `interop.chi`, etc. must still
  build and run identically.

### New end-to-end tests

Add under `tests/e2e/` (using the existing `.chi`/`.out` convention; no
compiler changes required to run them):

1. **By-value generic fields/returns (scalars):** `Box[T]` with
   `Cell :: struct { value: T; }`, `make(v: T)`, `get(c: Cell) T`, maybe
   `set(p: ^Cell, v: T)`; instantiate i32, f64/u32, bool; verify values by
   value, assignment, copy, address-of/deref, and pointer field mutation.
2. **Struct-by-value generic argument:** global `Point { x, y }`; `Pair[T]` or
   `Holder[T]` with by-value `T` field and by-value returns; instantiate with
   `Point`; verify field access, struct copy, passing/returning `Point` by
   value, and a pointer to the instantiated struct. Also compare with a
   second scalar instantiation to ensure separate types.
3. **Two instantiations of the same signature:** `HashMap[i32, i32]` and
   `HashMap[Point, i32]` (or `HashMap[i32, Point]`) from one skeleton;
   both maps used independently, checking no cross-instantiation names or
   layout leakage. Include a definition and an implementation of the same
   signature/type arguments to verify they share vtable types but keep
   distinct module/function names and bundles.
4. **Module parameters with generic instantiations:** `Hasher[T]` taking `T`
   by value and returning values; `Box[T] (H: Hasher[T])` skeleton calling
   `H.hash(v)`; `Getter[T]` returning `T` by value through a module parameter
   (tests target-instantiation return substitution); a signature whose module
   parameter target itself has module parameters (nested bundles, e.g.
   `Hasher2[T] (F: Foo[T])`), exercising `__M->H->...(__M->H_Modules, ...)`.
5. **Top-level receiving/using signature structs:** module call returning a
   signature struct (`m := I32Map.make()`, `n := I32Map.new_node()`); top-level
   local declarations, field access (`m.nnode`, `n.value`), pointer fields,
   `@m`, dereference, subscript (`m.nodes[i]`), cast/sizeof, passing the
   struct back into module functions (`I32Map.insert(m, ...)`), and a generic
   struct returned from a module parameter call used at top level.
6. **Skeleton sharing:** two definitions of the same skeleton with the same
   type arguments but different module implementations; verify both run with
   their own module behavior (e.g. two hashers producing different hash
   values/order), and check generated C contains one `Skel__...__fn`
   definition. Also test same skeleton with different type arguments.
7. **Generic recursion/self-call:** generic skeleton with recursive function
   operating on a by-value generic node/field and pointer traversal, e.g. a
   linked `Node { value: T; next: ^Node; }` with a `len(^Node) i32` or
   `value_at` function; verifies specialized self-call prefix and `__M`
   forwarding.
8. **Enum generic argument:** move/adapt
   `tests/planned/enums/test-enums-generic-arg.chi` into the e2e suite once
   enums land; ensure `Tag` by-value `Couleur` field, top-level field access,
   enum passing/returning, and names `Tagger__Couleur`/`Tag__Couleur` work.
9. **Imports with generics:** multi-file fixtures (ensure helper files live
   outside the `test-*.chi` glob, e.g. a support subdirectory):
   - public generic library module imported and instantiated in the importer;
   - public generic signature instantiated with an imported public struct/enum;
   - two files each using a private struct with the same source name as a
     generic argument to the same public generic signature/definition (where
     visibility permits) and same-private-name modules, verifying canonical C
     names and no C clashes;
   - public generic module parameter bound to an imported module.
10. **Pointer-only compatibility regression:** retain/expand existing
    `test-generics.chi` and `examples/hashmap.chi` scenarios with top-level
    field access on returned signature structs (the pointer-only version of
    case 5) so pointer generic behavior and by-value behavior are both
    covered.

### Negative tests

Add as compile-failure tests using the same runner proposal as the planned
feature error fixtures (e.g. `tests/negative/...` with an `expected-error`
substring; do not fold them into the success-only e2e runner):

- generic argument is not concrete: `impl Hasher [K]`, `define SHashMap [T]`,
  undefined or wrong arity;
- generic argument is a signature struct or nested generic expression;
- module parameter mismatch: target signature generic arguments differ from
  the actual module's instantiation (`H: Hasher[i32]` bound to `HasherI8`);
- duplicate module parameters or a parameter named to collide with generated
  `_Modules` fields;
- recursive by-value struct (`A` has by-value `B`, `B` has by-value `A`, or a
  struct contains itself directly);
- disallowed generic value operations in a skeleton: arithmetic on `T`,
  comparison of values of type `T`, field access on bare `T`, literal
  initialization of by-value `T`, by-value cast `0 as T`/`v as u32`;
- mangled-name collision between a user declaration and a generated name
  (e.g. a struct/module named `HashMap__i32__i32` or `SHashMap__i32__i32__insert`);
- public implementation/definition using a private type as a generic argument
  (visibility, coordinated with imports); private type from another file used
  as an argument;
- `sizeof` of an incomplete by-value recursive struct instantiation.

### Snapshot/codegen checks

- Add a small generic c0gen snapshot (or extend `test-complex-mod.in`) that
  includes by-value generic fields and two instantiations, so
  `make rebuild-test` pins the exact generated names. Inspect that it contains
  `HashMap__i32__i32`, `HashMap__i32__i32__Modules`,
  `HashMap__Node__i32__i32`, `SHashMap__i32__i32__insert`, and no vtable
  `void*`/casts.
- Keep `tests/test-c0gen-compile.sh` green; this is the primary check that the
  generated C for concrete structs and function-pointer signatures is valid.
- For shared skeleton specializations, add a grep-style assertion in a test
  script (or inspect the snapshot) that the specialized function appears once,
  not once per definition.
- For imports, include a multi-file compile check that private duplicate names
  produce distinct canonical C identifiers and no duplicate symbol errors.

### Commands/checkpoints

At each stage run:

```sh
make
make tests
make runtime-test
make e2e
make check
```

For intentional generic c0gen snapshot changes, run the targeted rebuild
(`sh tests/build-test.sh build/gen tests/tests-c0gen`) and review the diff; avoid
regenerating unrelated snapshots. For a focused probe:

```sh
./chic -b -o /tmp/probe.c0 tests/e2e/test-generics.chi
cc -std=gnu11 -Wno-builtin-declaration-mismatch -x c /tmp/probe.c0 -o /tmp/probe
```

(Existing `tests/tests-c0gen` compile checks already cover generated C
validity across the snapshot set.)

## Alternatives considered

- **Full canonicalization of AST type identifiers:** would replace `type`
  tokens with mangled C names or a new type object everywhere. Rejected
  because it breaks analyzer snapshot text, loses owner/argument structure or
  requires reparsing names, and still cannot represent symbolic generic types
  in shared skeletons.
- **Keep erasure and add casts for by-value generics:** impossible for
  fields/parameters/returns whose C layout/ABI depends on `T`; even `sizeof` or
  stack allocation of a `T` local cannot be generated without the concrete
  type. Pointer-only erasure could remain as an optimization, but it would
  complicate the vtable/bundle type system (mixed erased and concrete
  instantiations) and break the single canonical naming rule. Monomorphize
  all generic instantiations uniformly.
- **Specialize skeletons per module arguments as well as type arguments:**
  unnecessary because skeleton code observes modules only through `__M` and
  its vtable types are determined by signature type arguments. Keying by
  `(skeleton, type args)` allows sharing across definitions with different
  module bindings, matching the current sharing model.
- **Monomorphize only signatures whose generic parameters are used by value:**
  would keep `Hasher`/`HashMap` names for pointer-only code, but makes C type
  names depend on how a signature is used across the program, creates mixed
  erased/concrete target types for module parameters, and conflicts with the
  concrete instantiated vtable/bundle naming required for by-value
  instantiations. The uniform `Sig__args` scheme is simpler and predictable;
  non-generic names remain unchanged.
- **Per-instantiation re-analysis of skeletons:** would allow more generic
  operations (e.g. arithmetic on `T` when instantiated as i32) but requires
  cloning/re-analyzing AST per specialization and storing per-instance
  metadata; deferred as a future extension.
