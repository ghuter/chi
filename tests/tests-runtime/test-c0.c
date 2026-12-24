/*
 * Runtime tests for the helpers defined in runtime/c0.h.
 *
 * The compiler embeds runtime/c0.h at the top of the generated C file and
 * emits calls to these helpers from gen.c's optype2inst table.  This test
 * compiles runtime/c0.h directly with a normal C compiler and checks the arithmetic,
 * bitwise, shift, comparison, float and i128 helpers against C semantics.
 *
 * Build and run from the repository root:
 *   cc -std=gnu11 -Wall -Wextra -Werror tests/tests-runtime/test-c0.c \
 *      -o tests/tests-runtime/test-c0
 *   tests/tests-runtime/test-c0
 *
 * Or run: sh tests/tests-runtime/run.sh
 */

#include <math.h>
#include <stdio.h>

#include "../../runtime/c0.h"

#define I128_MIN ((i128)((u128)1 << 127))
#define I128_MAX ((i128)(((u128)1 << 127) - 1))

static int checks;
static int failures;

#define CHECK(cond) \
	do { \
		checks++; \
		if (!(cond)) { \
			failures++; \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)

/*
 * Check that every helper has the exact signature gen.c expects and that
 * runtime/c0.h defines all of them.  This also catches incomplete i128 support.
 */
#define CHECK_BINOP(name, T) \
	_Static_assert(__builtin_types_compatible_p(__typeof__(name), T (T, T)), \
	               #name " has the wrong signature")
#define CHECK_CMP(name, T) \
	_Static_assert(__builtin_types_compatible_p(__typeof__(name), bool (T, T)), \
	               #name " has the wrong signature")
#define CHECK_RD(name, T) \
	_Static_assert(__builtin_types_compatible_p(__typeof__(name), T (T *)), \
	               #name " has the wrong signature")
#define CHECK_WR(name, T) \
	_Static_assert(__builtin_types_compatible_p(__typeof__(name), void (T *, T)), \
	               #name " has the wrong signature")

#define CHECK_INT_FAMILY(op) \
	CHECK_BINOP(op##u8, u8); \
	CHECK_BINOP(op##u16, u16); \
	CHECK_BINOP(op##u32, u32); \
	CHECK_BINOP(op##u64, u64); \
	CHECK_BINOP(op##u128, u128); \
	CHECK_BINOP(op##i8, i8); \
	CHECK_BINOP(op##i16, i16); \
	CHECK_BINOP(op##i32, i32); \
	CHECK_BINOP(op##i64, i64); \
	CHECK_BINOP(op##i128, i128)

CHECK_INT_FAMILY(add);
CHECK_INT_FAMILY(sub);
CHECK_INT_FAMILY(mul);
CHECK_INT_FAMILY(quo);
CHECK_INT_FAMILY(rem);
CHECK_INT_FAMILY(shl);
CHECK_INT_FAMILY(shr);
CHECK_INT_FAMILY(and);
CHECK_INT_FAMILY(xor);
CHECK_INT_FAMILY(or);

#define CHECK_CMP_FAMILY(op) \
	CHECK_CMP(op##u8, u8); \
	CHECK_CMP(op##u16, u16); \
	CHECK_CMP(op##u32, u32); \
	CHECK_CMP(op##u64, u64); \
	CHECK_CMP(op##u128, u128); \
	CHECK_CMP(op##i8, i8); \
	CHECK_CMP(op##i16, i16); \
	CHECK_CMP(op##i32, i32); \
	CHECK_CMP(op##i64, i64); \
	CHECK_CMP(op##i128, i128)

CHECK_CMP_FAMILY(eq);
CHECK_CMP_FAMILY(neq);
CHECK_CMP_FAMILY(lt);
CHECK_CMP_FAMILY(gt);
CHECK_CMP_FAMILY(lteq);
CHECK_CMP_FAMILY(gteq);

CHECK_BINOP(addf32, f32);
CHECK_BINOP(addf64, f64);
CHECK_BINOP(subf32, f32);
CHECK_BINOP(subf64, f64);
CHECK_BINOP(mulf32, f32);
CHECK_BINOP(mulf64, f64);
CHECK_BINOP(divf32, f32);
CHECK_BINOP(divf64, f64);

CHECK_CMP(eqf32, f32);
CHECK_CMP(eqf64, f64);
CHECK_CMP(neqf32, f32);
CHECK_CMP(neqf64, f64);
CHECK_CMP(ltf32, f32);
CHECK_CMP(ltf64, f64);
CHECK_CMP(gtf32, f32);
CHECK_CMP(gtf64, f64);
CHECK_CMP(lteqf32, f32);
CHECK_CMP(lteqf64, f64);
CHECK_CMP(gteqf32, f32);
CHECK_CMP(gteqf64, f64);

#define CHECK_RDWR(suffix, T) \
	CHECK_RD(rd##suffix, T); \
	CHECK_WR(wr##suffix, T)

CHECK_RDWR(i8, i8);
CHECK_RDWR(i16, i16);
CHECK_RDWR(i32, i32);
CHECK_RDWR(i64, i64);
CHECK_RDWR(i128, i128);
CHECK_RDWR(u8, u8);
CHECK_RDWR(u16, u16);
CHECK_RDWR(u32, u32);
CHECK_RDWR(u64, u64);
CHECK_RDWR(u128, u128);

_Static_assert((u8)-1 == 255, "u8 must be unsigned");
_Static_assert(sizeof(i128) == 16, "i128 must be 16 bytes");
_Static_assert(sizeof(u128) == 16, "u128 must be 16 bytes");

/* Compare all six relational helpers with the C operators. */
#define CHECK_CMP_ALL(T, a, b) \
	do { \
		T _a = (a); \
		T _b = (b); \
		CHECK(eq##T(_a, _b) == (_a == _b)); \
		CHECK(neq##T(_a, _b) == (_a != _b)); \
		CHECK(lt##T(_a, _b) == (_a < _b)); \
		CHECK(gt##T(_a, _b) == (_a > _b)); \
		CHECK(lteq##T(_a, _b) == (_a <= _b)); \
		CHECK(gteq##T(_a, _b) == (_a >= _b)); \
	} while (0)

static void
test_read_write(void)
{
	i8 vi8 = -100;
	i16 vi16 = -20000;
	i32 vi32 = -2000000000;
	i64 vi64 = -9000000000000000000LL;
	i128 vi128 = -((i128)1 << 100);

	u8 vu8 = 200;
	u16 vu16 = 50000;
	u32 vu32 = 4000000000u;
	u64 vu64 = 18000000000000000000ULL;
	u128 vu128 = ((u128)1 << 127) + 7;

	CHECK(rdi8(&vi8) == -100);
	wri8(&vi8, -42);
	CHECK(vi8 == -42);
	CHECK(rdi16(&vi16) == -20000);
	wri16(&vi16, -12345);
	CHECK(vi16 == -12345);
	CHECK(rdi32(&vi32) == -2000000000);
	wri32(&vi32, -1234567890);
	CHECK(vi32 == -1234567890);
	CHECK(rdi64(&vi64) == -9000000000000000000LL);
	wri64(&vi64, -1234567890123456789LL);
	CHECK(vi64 == -1234567890123456789LL);
	CHECK(rdi128(&vi128) == -((i128)1 << 100));
	wri128(&vi128, -((i128)1 << 80));
	CHECK(vi128 == -((i128)1 << 80));

	CHECK(rdu8(&vu8) == 200);
	CHECK((i32)rdu8(&vu8) == 200);
	wru8(&vu8, 250);
	CHECK(vu8 == 250);
	CHECK((i32)vu8 == 250);

	CHECK(rdu16(&vu16) == 50000);
	CHECK((i32)rdu16(&vu16) == 50000);
	wru16(&vu16, 65000);
	CHECK(vu16 == 65000);
	CHECK((i32)vu16 == 65000);

	CHECK(rdu32(&vu32) == 4000000000u);
	wru32(&vu32, 4294967295u);
	CHECK(vu32 == 4294967295u);
	CHECK(rdu64(&vu64) == 18000000000000000000ULL);
	wru64(&vu64, 18446744073709551615ULL);
	CHECK(vu64 == 18446744073709551615ULL);
	CHECK(rdu128(&vu128) == (((u128)1 << 127) + 7));
	wru128(&vu128, (u128)-1);
	CHECK(vu128 == (u128)-1);
}

static void
test_unsigned_arithmetic(void)
{
	/* u8 */
	CHECK(addu8(200, 100) == 44);
	CHECK(addu8(255, 1) == 0);
	CHECK(subu8(10, 20) == 246);
	CHECK(subu8(0, 1) == 255);
	CHECK(mulu8(200, 2) == 144);
	CHECK(mulu8(16, 17) == 16);
	CHECK(quou8(200, 3) == 66);
	CHECK(quou8(255, 2) == 127);
	CHECK(remu8(200, 3) == 2);
	CHECK(remu8(255, 10) == 5);

	/* u16 */
	CHECK(addu16(65535, 2) == 1);
	CHECK(subu16(0, 1) == 65535);
	CHECK(mulu16(50000, 2) == 34464);
	CHECK(mulu16(65535, 65535) == 1);
	CHECK(mulu16(65535, 2) == 65534);
	CHECK(mulu16(65280, 65280) == 0);
	CHECK(quou16(60000, 7) == 8571);
	CHECK(remu16(60000, 7) == 3);

	/* u32 */
	CHECK(addu32(4000000000u, 500000000u) == 205032704u);
	CHECK(subu32(0u, 1u) == 4294967295u);
	CHECK(mulu32(4000000000u, 3u) == 3410065408u);
	CHECK(quou32(4000000000u, 3u) == 1333333333u);
	CHECK(remu32(4000000000u, 3u) == 1u);

	/* u64 */
	CHECK(addu64(18446744073709551615ULL, 1ULL) == 0ULL);
	CHECK(subu64(0ULL, 1ULL) == 18446744073709551615ULL);
	CHECK(mulu64(10000000000000000000ULL, 2ULL) == 1553255926290448384ULL);
	CHECK(quou64(18000000000000000000ULL, 3ULL) == 6000000000000000000ULL);
	CHECK(remu64(18000000000000000000ULL, 3ULL) == 0ULL);

	/* u128 */
	CHECK(addu128(((u128)1 << 127), ((u128)1 << 127)) == (u128)0);
	CHECK(subu128(0, 1) == (u128)-1);
	CHECK(mulu128((u128)1 << 64, (u128)1 << 64) == (u128)0);
	CHECK(mulu128(((u128)1 << 100), 3) == ((u128)3 << 100));
	CHECK(quou128(((u128)1 << 127), ((u128)1 << 64)) == ((u128)1 << 63));
	CHECK(remu128((((u128)1 << 100) + 7), ((u128)1 << 64)) == (u128)7);
}

static void
test_signed_arithmetic(void)
{
	/* i8 */
	CHECK(addi8(100, 50) == -106);
	CHECK(addi8(-128, -1) == 127);
	CHECK(subi8(-128, 1) == 127);
	CHECK(subi8(100, -100) == -56);
	CHECK(muli8(-100, 2) == 56);
	CHECK(muli8(-128, -1) == -128);
	CHECK(quoi8(-7, 2) == -3);
	CHECK(quoi8(7, -2) == -3);
	CHECK(quoi8(-7, -2) == 3);
	CHECK(quoi8(-128, -1) == -128);
	CHECK(remi8(-7, 2) == -1);
	CHECK(remi8(7, -2) == 1);
	CHECK(remi8(-7, -2) == -1);
	CHECK(remi8(-128, -1) == 0);

	/* i16 */
	CHECK(addi16(32767, 1) == -32768);
	CHECK(subi16(-32768, 1) == 32767);
	CHECK(muli16(20000, 2) == -25536);
	CHECK(muli16(-1, -1) == 1);
	CHECK(muli16(-1, 2) == -2);
	CHECK(muli16(-256, -256) == 0);
	CHECK(muli16(-32768, -32768) == 0);
	CHECK(muli16(30000, 2) == -5536);
	CHECK(quoi16(-7, 2) == -3);
	CHECK(quoi16(32767, -2) == -16383);
	CHECK(quoi16(-32768, -1) == -32768);
	CHECK(remi16(-7, 2) == -1);
	CHECK(remi16(32767, -2) == 1);
	CHECK(remi16(-32768, -1) == 0);

	/* i32 */
	CHECK(addi32(INT32_MAX, 1) == INT32_MIN);
	CHECK(subi32(INT32_MIN, 1) == INT32_MAX);
	CHECK(muli32(100000, 100000) == 1410065408);
	CHECK(muli32(INT32_MAX, 2) == -2);
	CHECK(quoi32(-7, 2) == -3);
	CHECK(quoi32(7, -2) == -3);
	CHECK(quoi32(-7, -2) == 3);
	CHECK(quoi32(INT32_MIN, -1) == INT32_MIN);
	CHECK(remi32(-7, 2) == -1);
	CHECK(remi32(7, -2) == 1);
	CHECK(remi32(INT32_MIN, -1) == 0);

	/* i64 */
	CHECK(addi64(INT64_MAX, 1) == INT64_MIN);
	CHECK(subi64(INT64_MIN, 1) == INT64_MAX);
	CHECK(muli64(INT64_MAX, 2) == -2);
	CHECK(quoi64(-7, 2) == -3);
	CHECK(quoi64(INT64_MIN, -1) == INT64_MIN);
	CHECK(remi64(-7, 2) == -1);
	CHECK(remi64(INT64_MIN, -1) == 0);

	/* i128 */
	CHECK(addi128(I128_MAX, 1) == I128_MIN);
	CHECK(subi128(I128_MIN, 1) == I128_MAX);
	CHECK(addi128(((i128)1 << 100), ((i128)1 << 100)) == ((i128)1 << 101));
	CHECK(subi128(0, ((i128)1 << 100)) == -((i128)1 << 100));
	CHECK(muli128(-3, 7) == -21);
	CHECK(muli128(I128_MAX, 2) == -2);
	CHECK(muli128(((i128)1 << 64), ((i128)1 << 64)) == 0);
	CHECK(quoi128(-7, 2) == -3);
	CHECK(quoi128(7, -2) == -3);
	CHECK(quoi128(-7, -2) == 3);
	CHECK(quoi128(I128_MIN, -1) == I128_MIN);
	CHECK(quoi128(((i128)1 << 100) + 123, ((i128)1 << 50)) == ((i128)1 << 50));
	CHECK(remi128(-7, 2) == -1);
	CHECK(remi128(7, -2) == 1);
	CHECK(remi128(-7, -2) == -1);
	CHECK(remi128(I128_MIN, -1) == 0);
	CHECK(remi128(((i128)1 << 100) + 123, ((i128)1 << 50)) == 123);
}

static void
test_bitwise(void)
{
	/* Bitwise AND must not be logical &&. */
	CHECK(andu8(0xF0, 0x3C) == 0x30);
	CHECK(andu8(200, 100) == 64);
	CHECK(andu16(0xF0F0, 0x0FF0) == 0x00F0);
	CHECK(andu32(0xF0F0F0F0u, 0x0FF00FF0u) == 0x00F000F0u);
	CHECK(andu64(0xF0F0F0F0F0F0F0F0ULL,
	             0x0FF00FF00FF00FF0ULL) == 0x00F000F000F000F0ULL);
	CHECK(andu128((((u128)1 << 127) | 0xFF), 0x1FF) == (u128)0xFF);

	CHECK(andi8(-1, 0x55) == 0x55);
	CHECK(andi8(6, 3) == 2);
	CHECK(andi16(-1, 0x7FFF) == 0x7FFF);
	CHECK(andi32(-1, 0x12345678) == 0x12345678);
	CHECK(andi32(6, 3) == 2);
	CHECK(andi64(-1, 0x123456789ABCDEFLL) == 0x123456789ABCDEFLL);
	CHECK(andi128(-1, (i128)0x1234) == (i128)0x1234);
	CHECK(andi128((i128)0xF0F0, (i128)0x0FF0) == (i128)0x00F0);

	/* Bitwise OR */
	CHECK(oru8(0xF0, 0x0F) == 0xFF);
	CHECK(oru8(200, 100) == 236);
	CHECK(oru16(0x8001, 0x0102) == 0x8103);
	CHECK(oru32(0x80000000u, 1u) == 0x80000001u);
	CHECK(oru64(0x8000000000000000ULL, 1ULL) == 0x8000000000000001ULL);
	CHECK(oru128(((u128)1 << 127), 1) == (((u128)1 << 127) | 1));
	CHECK(ori8(-128, 1) == -127);
	CHECK(ori16(-32768, 1) == -32767);
	CHECK(ori32(INT32_MIN, 1) == -2147483647);
	CHECK(ori64(INT64_MIN, 1) == (INT64_MIN + 1));
	CHECK(ori128(-((i128)1 << 100), 1) == (-((i128)1 << 100) + 1));

	/* Bitwise XOR */
	CHECK(xoru8(0xFF, 0x0F) == 0xF0);
	CHECK(xoru8(200, 100) == 172);
	CHECK(xoru16(0xFFFF, 0x00FF) == 0xFF00);
	CHECK(xoru32(0xFFFFFFFFu, 0x0000FFFFu) == 0xFFFF0000u);
	CHECK(xoru64(0xFFFFFFFFFFFFFFFFULL,
	             0x00000000FFFFFFFFULL) == 0xFFFFFFFF00000000ULL);
	CHECK(xoru128((((u128)1 << 127) | 0xAA),
	              (((u128)1 << 127) | 0x55)) == 0xFF);
	CHECK(xori8(-1, 0x0F) == -16);
	CHECK(xori16(-1, 0x00FF) == -256);
	CHECK(xori32(-1, 0x7FFFFFFF) == INT32_MIN);
	CHECK(xori64(-1, INT64_MAX) == INT64_MIN);
	CHECK(xori128((i128)0xFFFF, (i128)0x0F0F) == (i128)0xF0F0);
	CHECK(xori128(I128_MIN, I128_MIN) == 0);
}

static void
test_shifts(void)
{
	/* Unsigned left shift */
	CHECK(shlu8(1, 7) == 128);
	CHECK(shlu8(200, 1) == 144);
	CHECK(shlu16(1, 15) == 0x8000);
	CHECK(shlu16(0xFFFF, 1) == 0xFFFE);
	CHECK(shlu32(1u, 31) == 0x80000000u);
	CHECK(shlu32(0x80000000u, 1) == 0u);
	CHECK(shlu64(1ULL, 63) == 0x8000000000000000ULL);
	CHECK(shlu64(0x8000000000000000ULL, 1) == 0ULL);
	CHECK(shlu128((u128)1, 127) == ((u128)1 << 127));
	CHECK(shlu128(((u128)1 << 64), 64) == (u128)0);

	/* Unsigned right shift is logical */
	CHECK(shru8(200, 1) == 100);
	CHECK(shru8(200, 2) == 50);
	CHECK(shru8(128, 7) == 1);
	CHECK(shru16(0x8000, 15) == 1);
	CHECK(shru16(0xFFFF, 8) == 0xFF);
	CHECK(shru32(0x80000000u, 31) == 1u);
	CHECK(shru32(0xFFFFFFFFu, 16) == 0xFFFFu);
	CHECK(shru64(0x8000000000000000ULL, 63) == 1ULL);
	CHECK(shru64(0xFFFFFFFFFFFFFFFFULL, 32) == 0xFFFFFFFFULL);
	CHECK(shru128(((u128)1 << 127), 127) == (u128)1);
	CHECK(shru128((u128)-1, 64) == (((u128)1 << 64) - 1));

	/* Signed left shift keeps the low bits (wrap around) */
	CHECK(shli8(-1, 1) == -2);
	CHECK(shli8(-128, 1) == 0);
	CHECK(shli8(127, 1) == -2);
	CHECK(shli8(1, 7) == -128);
	CHECK(shli16(-1, 1) == -2);
	CHECK(shli16(16384, 1) == -32768);
	CHECK(shli32(-1, 1) == -2);
	CHECK(shli32(1, 31) == INT32_MIN);
	CHECK(shli32(INT32_MAX, 1) == -2);
	CHECK(shli64(-1, 1) == -2);
	CHECK(shli64(1, 63) == INT64_MIN);
	CHECK(shli128(-1, 1) == -2);
	CHECK(shli128(1, 127) == I128_MIN);

	/* Signed right shift is arithmetic */
	CHECK(shri8(-8, 1) == -4);
	CHECK(shri8(-8, 0) == -8);
	CHECK(shri8(-1, 7) == -1);
	CHECK(shri8(-128, 7) == -1);
	CHECK(shri8(127, 7) == 0);
	CHECK(shri16(-8, 1) == -4);
	CHECK(shri16(-32768, 15) == -1);
	CHECK(shri16(32767, 15) == 0);
	CHECK(shri32(-8, 1) == -4);
	CHECK(shri32(INT32_MIN, 31) == -1);
	CHECK(shri32(INT32_MAX, 31) == 0);
	CHECK(shri32(-1, 31) == -1);
	CHECK(shri64(-8, 1) == -4);
	CHECK(shri64(INT64_MIN, 63) == -1);
	CHECK(shri128(-8, 1) == -4);
	CHECK(shri128(I128_MIN, 127) == -1);
	CHECK(shri128(-1, 127) == -1);
	CHECK(shri128(-((i128)1 << 100), 50) == -((i128)1 << 50));
}

static void
test_comparisons(void)
{
	/* Unsigned comparisons must treat the high bit as a magnitude. */
	CHECK_CMP_ALL(u8, 200, 100);
	CHECK_CMP_ALL(u8, 100, 200);
	CHECK_CMP_ALL(u8, 200, 200);
	CHECK_CMP_ALL(u8, 255, 0);

	CHECK_CMP_ALL(i8, -1, 0);
	CHECK_CMP_ALL(i8, 0, -1);
	CHECK_CMP_ALL(i8, -128, 127);
	CHECK_CMP_ALL(i8, -5, -5);

	CHECK_CMP_ALL(u16, 50000, 100);
	CHECK_CMP_ALL(u16, 100, 50000);
	CHECK_CMP_ALL(u16, 65535, 0);
	CHECK_CMP_ALL(u16, 7, 7);

	CHECK_CMP_ALL(i16, -1, 0);
	CHECK_CMP_ALL(i16, 0, -1);
	CHECK_CMP_ALL(i16, INT16_MIN, INT16_MAX);
	CHECK_CMP_ALL(i16, INT16_MAX, INT16_MIN);
	CHECK_CMP_ALL(i16, -123, -123);

	CHECK_CMP_ALL(u32, 4000000000u, 100u);
	CHECK_CMP_ALL(u32, 100u, 4000000000u);
	CHECK_CMP_ALL(u32, 0u, 4294967295u);
	CHECK_CMP_ALL(u32, 42u, 42u);

	CHECK_CMP_ALL(i32, -1, 0);
	CHECK_CMP_ALL(i32, 0, -1);
	CHECK_CMP_ALL(i32, INT32_MIN, INT32_MAX);
	CHECK_CMP_ALL(i32, INT32_MAX, INT32_MIN);
	CHECK_CMP_ALL(i32, INT32_MIN, INT32_MIN);

	CHECK_CMP_ALL(u64, 18000000000000000000ULL, 100ULL);
	CHECK_CMP_ALL(u64, 100ULL, 18000000000000000000ULL);
	CHECK_CMP_ALL(u64, 0ULL, UINT64_MAX);
	CHECK_CMP_ALL(u64, UINT64_MAX, 0ULL);
	CHECK_CMP_ALL(u64, 1234567890123456789ULL, 1234567890123456789ULL);

	CHECK_CMP_ALL(i64, -1, 0);
	CHECK_CMP_ALL(i64, 0, -1);
	CHECK_CMP_ALL(i64, INT64_MIN, INT64_MAX);
	CHECK_CMP_ALL(i64, INT64_MAX, INT64_MIN);
	CHECK_CMP_ALL(i64, -1234567890123456789LL, -1234567890123456789LL);

	CHECK_CMP_ALL(u128, ((u128)1 << 127), ((u128)1 << 126));
	CHECK_CMP_ALL(u128, ((u128)1 << 126), ((u128)1 << 127));
	CHECK_CMP_ALL(u128, (u128)0, (u128)-1);
	CHECK_CMP_ALL(u128, (u128)-1, (u128)0);
	CHECK_CMP_ALL(u128, ((u128)1 << 100), ((u128)1 << 100));

	CHECK_CMP_ALL(i128, -1, 0);
	CHECK_CMP_ALL(i128, 0, -1);
	CHECK_CMP_ALL(i128, I128_MIN, I128_MAX);
	CHECK_CMP_ALL(i128, I128_MAX, I128_MIN);
	CHECK_CMP_ALL(i128, I128_MIN, I128_MIN);

	/* Float comparisons, including NaN. */
	CHECK_CMP_ALL(f32, 1.5f, 1.5f);
	CHECK_CMP_ALL(f32, 1.0f, 2.0f);
	CHECK_CMP_ALL(f32, 2.0f, 1.0f);
	CHECK_CMP_ALL(f32, -1.0f, -2.0f);
	CHECK_CMP_ALL(f32, (f32)NAN, 1.0f);
	CHECK_CMP_ALL(f32, 1.0f, (f32)NAN);

	CHECK_CMP_ALL(f64, 1.5, 1.5);
	CHECK_CMP_ALL(f64, 1.0, 2.0);
	CHECK_CMP_ALL(f64, 2.0, 1.0);
	CHECK_CMP_ALL(f64, -1.0, -2.0);
	CHECK_CMP_ALL(f64, NAN, 1.0);
	CHECK_CMP_ALL(f64, 1.0, NAN);
}

static void
test_float_arithmetic(void)
{
	/* f32 */
	CHECK(addf32(1.5f, 2.25f) == 3.75f);
	CHECK(subf32(1.5f, 2.25f) == -0.75f);
	CHECK(mulf32(1.5f, -2.0f) == -3.0f);
	CHECK(divf32(7.5f, 2.5f) == 3.0f);
	CHECK(divf32(1.0f, 3.0f) == (1.0f / 3.0f));
	CHECK(addf32(1.0f, 1e-8f) == 1.0f);
	CHECK(addf32(16777216.0f, 1.0f) == 16777216.0f);
	CHECK(isnan(addf32((f32)NAN, 1.0f)));
	CHECK(isnan(divf32(0.0f, 0.0f)));
	CHECK(isinf(divf32(1.0f, 0.0f)));
	CHECK(divf32(1.0f, 0.0f) > 0.0f);
	CHECK(isinf(divf32(-1.0f, 0.0f)));
	CHECK(divf32(-1.0f, 0.0f) < 0.0f);
	CHECK(isinf(mulf32(1.0e20f, 1.0e20f)));
	CHECK(signbit(divf32(0.0f, -1.0f)));
	CHECK(signbit(mulf32(-1.0f, 0.0f)));

	/* f64 */
	CHECK(addf64(1.5, 2.25) == 3.75);
	CHECK(subf64(1.5, 2.25) == -0.75);
	CHECK(mulf64(1.5, -2.0) == -3.0);
	CHECK(divf64(7.5, 2.5) == 3.0);
	CHECK(divf64(1.0, 3.0) == (1.0 / 3.0));
	CHECK(addf64(1.0, 1e-15) != 1.0);
	CHECK(addf64(1.0, 1e-15) == (1.0 + 1e-15));
	CHECK(isnan(addf64(NAN, 1.0)));
	CHECK(isnan(divf64(0.0, 0.0)));
	CHECK(isinf(divf64(1.0, 0.0)));
	CHECK(divf64(1.0, 0.0) > 0.0);
	CHECK(isinf(mulf64(1e308, 10.0)));
	CHECK(signbit(divf64(0.0, -1.0)));
	CHECK(signbit(mulf64(-1.0, 0.0)));
}

static void
test_i128_wide(void)
{
	/* Operations that must not be narrowed to 64 bits. */
	CHECK(addu128(((u128)1 << 64), ((u128)1 << 64)) == ((u128)1 << 65));
	CHECK(subu128(((u128)1 << 65), ((u128)1 << 64)) == ((u128)1 << 64));
	CHECK(mulu128(1000000000000ULL, 1000000000000ULL) ==
	      ((u128)1000000000000ULL * (u128)1000000000000ULL));
	CHECK(quou128(((u128)1 << 65), ((u128)1 << 64)) == (u128)2);
	CHECK(remu128((((u128)1 << 65) + 1), ((u128)1 << 64)) == (u128)1);

	CHECK(addi128(((i128)1 << 62), ((i128)1 << 62)) == ((i128)1 << 63));
	CHECK(subi128(((i128)1 << 70), ((i128)1 << 64)) ==
	      (((i128)1 << 70) - ((i128)1 << 64)));
	CHECK(muli128(((i128)1 << 40), ((i128)1 << 40)) == ((i128)1 << 80));
	CHECK(quoi128(((i128)1 << 80), ((i128)1 << 40)) == ((i128)1 << 40));
	CHECK(remi128((((i128)1 << 80) + 3), ((i128)1 << 40)) == 3);
	CHECK(shli128(1, 64) == ((i128)1 << 64));
	CHECK(shri128(((i128)1 << 64), 64) == 1);
}

int
main(void)
{
	test_read_write();
	test_unsigned_arithmetic();
	test_signed_arithmetic();
	test_bitwise();
	test_shifts();
	test_comparisons();
	test_float_arithmetic();
	test_i128_wide();

	if (failures != 0) {
		fprintf(stderr, "%d of %d checks FAILED\n", failures, checks);
		return 1;
	}

	printf("All %d c0 runtime checks passed\n", checks);
	return 0;
}
