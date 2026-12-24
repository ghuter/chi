# Basic standard library

Chi ships a small standard library written in Chi under `std/`. It relies on
the C library for allocation, raw memory, `strlen` and `write`; those externs
are private implementation details of each module. Everything else is plain
Chi using structs, pointers, enums, imports, generic signatures, skeletons
and monomorphized definitions.

## Importing

The compiler adds the repository root as a built-in import search directory
(after the importing file's directory and any explicit `-I` directories).
Programs therefore import standard modules directly:

```chi
import "std/prelude.chi";       // everything below
// or
import "std/io.chi";
import "std/fmt.chi";
import "std/vec.chi";
```

`std/prelude.chi` imports `core`, `mem`, `arena`, `str`, `io`, `fmt`, `math`
and `vec`;
all public symbols of those modules become visible to the importer.

Public names are flat across the import closure. Standard modules use
distinct prefixes (`mem_`, `str_`, `io_`, `sb_`, `math_`, traits such as
`Display`/`Eq`, and concrete types such as `StrBuf`/`VecI32`) to stay out of
the way, but a program cannot declare a *public* symbol with the same name as
an imported public stdlib symbol.

## Modules and API

### `std/mem.chi` — allocation and raw memory

Addresses are byte pointers (`^u8`); cast to a typed pointer with `as`.

| Function | Behaviour |
| --- | --- |
| `mem_alloc(size: u64) ^u8` | Allocate `size` bytes; null on failure |
| `mem_realloc(ptr: ^u8, size: u64) ^u8` | Resize allocation; null on failure |
| `mem_free(ptr: ^u8)` | Release allocation (null accepted) |
| `mem_copy(dst: ^u8, src: ^u8, count: u64)` | Non-overlapping copy |
| `mem_move(dst: ^u8, src: ^u8, count: u64)` | Overlap-safe copy |
| `mem_set(dst: ^u8, value: u8, count: u64)` | Fill bytes |
| `mem_zero(dst: ^u8, count: u64)` | Zero bytes |
| `mem_cmp(a: ^u8, b: ^u8, count: u64) i32` | Byte comparison |

### `std/arena.chi` — fixed-capacity bump allocator

`Arena` is a Chi bump allocator modelled on the compiler's
`src/lib/fatarena.c`: one backing block, bump allocation by byte offset and
random access by offset. It is deliberately simple and fixed-size (allocations
are never reused or freed individually).

```chi
pub Arena :: struct {
	addr: ^u8;
	remain: u64;
	size: u64;
}
```

| Function | Behaviour |
| --- | --- |
| `arena_new(a: ^Arena, capacity: u64) bool` | Allocate a zero-filled block of exactly `capacity` bytes; false on allocation failure |
| `arena_free(a: ^Arena)` | Release the block and reset the arena |
| `arena_reset(a: ^Arena)` | Rewind the bump pointer; existing bytes are not cleared |
| `arena_alloc(a: ^Arena, span: u64) i64` | Reserve `span` bytes and return the starting offset, or -1 when full |
| `arena_ptr(a: ^Arena, offset: i64) ^u8` | Pointer to an offset (0 through `size`); null if out of range |
| `arena_write(a: ^Arena, offset: i64, src: ^u8, span: u64) bool` | Bounds-checked copy into the arena |
| `arena_read(a: ^Arena, offset: i64, dst: ^u8, span: u64) bool` | Bounds-checked copy out of the arena |
| `arena_idx(a: ^Arena, ptr: ^u8) i64` | Offset of an arena pointer, or -1 when outside |
| `arena_used(a: ^Arena) u64` | Bytes consumed |
| `arena_remaining(a: ^Arena) u64` | Bytes still available |

Usage:

```chi
a := Arena { addr: 0 as ^u8, remain: 0 as u64, size: 0 as u64 };
arena_new(@a, 4096 as u64);

offset := arena_alloc(@a, sizeof(Point));
p := (arena_ptr(@a, offset)) as ^Point;
(^p).x = 10;
(^p).y = 20;

arena_free(@a);
```

Differences from the compiler's `FatArena`: the backing block comes from
`std.mem` (`malloc`/`free`) instead of `mmap`, so its size is rounded to exact
bytes rather than OS pages; `arena_new` zero-fills the block; and this version
adds `arena_free`, `arena_reset` and used/remaining queries. As in `FatArena`,
allocation is byte-granular (no automatic alignment) and offsets returned by
`arena_alloc` are stable for the lifetime of the arena.

### `std/str.chi` — NUL-terminated strings (`^u8`)

| Function | Behaviour |
| --- | --- |
| `str_len(text: ^u8) u64` | Byte length excluding terminator |
| `str_is_empty(text: ^u8) bool` | True for `""` |
| `str_eq(a: ^u8, b: ^u8) bool` | Equality |
| `str_cmp(a: ^u8, b: ^u8) i32` | Lexicographic -1 / 0 / 1 |
| `str_copy(dst: ^u8, cap: u64, src: ^u8) u64` | Copy at most `cap - 1` bytes, terminate, return copied count |
| `str_dup(text: ^u8) ^u8` | Fresh allocation copy (free with `mem_free`) |
| `str_concat(a: ^u8, b: ^u8) ^u8` | Fresh allocation of `a + b` (free with `mem_free`) |
| `str_find_byte(text: ^u8, ch: u8) i64` | First index or -1 (NUL is never found) |
| `str_starts_with(text: ^u8, prefix: ^u8) bool` | Prefix test |
| `str_ends_with(text: ^u8, suffix: ^u8) bool` | Suffix test |

### `std/io.chi` — standard streams and `Writer`

| Function | Behaviour |
| --- | --- |
| `io_print(text: ^u8) i64` | Write string to stdout without newline |
| `io_println(text: ^u8) i64` | Write string plus newline to stdout |
| `io_eprint(text: ^u8) i64` | Write string to stderr |
| `io_eprintln(text: ^u8) i64` | Write string plus newline to stderr |
| `io_putc(ch: u8) i64` | Write one byte to stdout |
| `io_eputc(ch: u8) i64` | Write one byte to stderr |
| `io_newline() i64` | Write newline to stdout |

Output is unbuffered through the C `write` call; the returned `i64` is the
byte count or a negative value on error.

`Writer` is a generic output sink signature and `StdoutWriter` /
`StderrWriter` are implementations:

```chi
pub Writer :: signature {
	write_bytes :: fun (data: ^u8, len: u64) i64;
	flush :: fun () i32;
}
```

### `std/fmt.chi` — `StrBuf`, `Display`, `Show`

`StrBuf` is a growable NUL-terminated buffer:

```chi
pub StrBuf :: struct { data: ^u8; len: u64; cap: u64; }
```

| Function | Behaviour |
| --- | --- |
| `sb_new(initial_cap: u64) StrBuf` | New builder (capacity at least 16) |
| `sb_from_str(text: ^u8) StrBuf` | New builder containing a copy of `text` |
| `sb_free(buf: ^StrBuf)` | Release storage and reset |
| `sb_clear(buf: ^StrBuf)` | Reset contents, keep capacity |
| `sb_len(buf: ^StrBuf) u64` | Current byte length |
| `sb_capacity(buf: ^StrBuf) u64` | Current capacity |
| `sb_str(buf: ^StrBuf) ^u8` | Borrowed NUL-terminated view (never null) |
| `sb_reserve(buf: ^StrBuf, additional: u64) bool` | Ensure room for `additional` bytes plus terminator |
| `sb_push(buf: ^StrBuf, ch: u8) bool` | Append one byte |
| `sb_append_bytes(buf: ^StrBuf, bytes: ^u8, count: u64) bool` | Append raw bytes |
| `sb_append(buf: ^StrBuf, text: ^u8) bool` | Append a string |
| `sb_append_i32(buf: ^StrBuf, value: i32) bool` | Append decimal i32 |
| `sb_append_i64(buf: ^StrBuf, value: i64) bool` | Append decimal i64 |
| `sb_append_u32(buf: ^StrBuf, value: u32) bool` | Append decimal u32 |
| `sb_append_u64(buf: ^StrBuf, value: u64) bool` | Append decimal u64 |
| `sb_append_bool(buf: ^StrBuf, value: bool) bool` | Append `true` or `false` |
| `sb_dup(buf: ^StrBuf) ^u8` | Fresh allocation copy (free with `mem_free`) |

`Display[T]` is a generic formatting trait:

```chi
pub Display :: signature [T] {
	format :: fun (out: ^StrBuf, value: T);
}
```

Built-in implementations: `DisplayI32`, `DisplayI64`, `DisplayU32`,
`DisplayU64`, `DisplayBool`.

`Show[T]` combines a `Display[T]` and a `Writer`:

```chi
pub Show :: signature [T] (D: Display[T], W: Writer) {
	print :: fun (value: T);
	println :: fun (value: T);
	to_str :: fun (value: T) ^u8;   // owned allocation
}

pub SShow :: skeleton Show { ... }
```

Predefined definitions print to stdout: `ShowI32`, `ShowI64`, `ShowU32`,
`ShowU64`, `ShowBool`. Convenience functions `print_i32`, `println_i32`,
`print_i64`, `println_i64`, `print_u32`, `println_u32`, `print_u64`,
`println_u64`, `print_bool`, `println_bool` call them.

User types plug in by implementing `Display[MyType]` and defining `SShow`
for the type:

```chi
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
// PointShow.println(Point { x: 3, y: 4 });
```

### `std/core.chi` — traits

```chi
pub Eq    :: signature [T] { equal :: fun (a: T, b: T) bool; }
pub Clone :: signature [T] { clone :: fun (value: T) T; }
pub Hash  :: signature [T] { hash :: fun (value: T) u64; }
```

Implementations are provided for `i32`, `u64`, `bool` and `u8`: `EqI32`,
`EqU64`, `EqBool`, `EqU8`, `CloneI32`, `CloneU64`, `CloneBool`, `CloneU8`,
`HashI32`, `HashU64`, `HashBool`, `HashU8`.

Generic code takes a trait implementation as a module parameter and lets
monomorphization specialize it:

```chi
Same :: signature [T] (E: Eq[T]) {
	check :: fun (a: T, b: T) bool;
}

SSame :: skeleton Same {
	check :: fun (a: T, b: T) bool {
		return E.equal(a, b);
	}
}

PointEq :: impl Eq [Point] { equal :: fun (a: Point, b: Point) bool { ... } }
PointSame :: define SSame [Point] (E: PointEq);
I32Same :: define SSame [i32] (E: EqI32);
```

### `std/vec.chi` — generic `Vec[T]`

`Vec[T]` is a generic signature with a `Buf` struct holding `data: ^T`,
`len: u64`, `cap: u64`. `SVec` is its reusable skeleton; `VecI32` and `VecU64`
are ready-made definitions. User structs and enums get their own vector with
one definition:

```chi
PointVec :: define SVec [Point];
```

| Method on a `Vec` module | Behaviour |
| --- | --- |
| `new() Buf` | Empty vector, no allocation |
| `with_capacity(capacity: u64) Buf` | Vector with storage for `capacity` elements |
| `free(v: ^Buf)` | Release storage and reset |
| `len(v: ^Buf) u64` | Number of elements |
| `capacity(v: ^Buf) u64` | Element capacity |
| `push(v: ^Buf, value: T) bool` | Append; grows by doubling (starts at 8), false on allocation failure |
| `pop(v: ^Buf) T` | Remove and return the last element; requires `len > 0` |
| `get(v: ^Buf, index: u64) ^T` | Pointer to element, or null when out of bounds |
| `set(v: ^Buf, index: u64, value: T) bool` | Replace element, false when out of bounds |
| `clear(v: ^Buf)` | Set length to zero |

Elements are copied by value using `sizeof(T)`; there is no drop
finalizer, so vectors of pointers remain borrowed/handled by the caller.
Both the value type and the vector are monomorphized: `PointVec` has its own
`Vec__Buf__Point` struct, vtable and skeleton functions.

### `std/math.chi` — scalar helpers

`math_abs_i32`, `math_min_i32`, `math_max_i32`, `math_clamp_i32`,
`math_abs_i64`, `math_min_i64`, `math_max_i64`, `math_min_u64`,
`math_max_u64`, `math_abs_f64`, `math_min_f64`, `math_max_f64`.

### `std/prelude.chi` — umbrella import

Imports `core`, `mem`, `arena`, `str`, `io`, `fmt`, `math` and `vec`. Use
`import "std/prelude.chi";` to get the whole basic library in one line.

## How it uses generics

- `Display[T]`, `Eq[T]`, `Clone[T]`, `Hash[T]`, `Show[T]`, `Vec[T]`: generic
  signatures holding type-specific function tables.
- `SShow` and `SVec`: skeletons specialized per concrete type argument by the
  monomorphizing generator. `SShow` takes `D: Display[T]` (nested generic
  module parameter) and `W: Writer` (non-generic module parameter); its
  bundle contains both pointers and nested `_Modules` forwarding.
- User types participate by writing `impl` modules for a trait and `define`
  skeletons for instantiations; no compiler changes are needed.
- Traits are ordinary Chi interfaces: dispatch is static via module
  parameters and monomorphization, not runtime vtable lookup.

## Current limitations

These follow the language rules described in the main README:

- Generic arguments must be named types (integer/float/`bool`/`u8` language
  types, global structs or enums). Pointer types such as `^u8` cannot be generic
  arguments yet, so strings are handled by `std.str` / `sb_append` rather than
  `Display[^u8]`; the core traits cover `i32`, `u64`, `bool` and `u8`.
- There is no generic top-level function syntax: generic reusable operations
  are written as generic signatures/skeletons and instantiated with `define`.
- `Vec.pop` requires a non-empty vector; `Vec.get` returns a pointer so
  callers can decide how to handle missing elements.
- `StrBuf` is NUL-terminated; `sb_append_bytes` permits embedded NUL bytes, but
  `sb_str`/`sb_dup` stop at the first NUL.
- `sb_append_*` and `Vec.push` report allocation failure with `false`; the
  convenience print helpers ignore the result.
- Formatting covers integers and booleans; floating-point formatting is not
  implemented yet.
- Allocation failures are reported by the wrappers, but there is no panic or
  error-handling framework in this first basic layer.
