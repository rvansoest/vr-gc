// Minimale vervanger voor de MAME-types die de V60- en TGP-code gebruiken.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

typedef uint8_t u8;   typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8;    typedef int16_t s16;  typedef int32_t s32;  typedef int64_t s64;
typedef u32 offs_t;

static inline float u2f(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static inline u32 f2u(float f) { u32 v; memcpy(&v, &f, 4); return v; }

#define BIT(x, n) (((x) >> (n)) & 1)
#define CLEAR_LINE 0
#define ASSERT_LINE 1
#define HOLD_LINE 2

#ifdef GEKKO
extern "C" void core_log(const char *fmt, ...);   // op de Cube is stderr onzichtbaar: naar het verslag
#define fatalerror(...) do { core_log(__VA_ARGS__); abort(); } while (0)
#else
#define fatalerror(...) do { fprintf(stderr, __VA_ARGS__); abort(); } while (0)
#endif
#define logerror(...) do { } while (0)
#define osd_printf_debug(...) do { } while (0)
#define osd_printf_verbose(...) do { } while (0)
#define osd_printf_error(...) fprintf(stderr, __VA_ARGS__)

#include <cassert>
static inline s64 mul_32x32(s32 a, s32 b) { return (s64)a * b; }
static inline u64 mulu_32x32(u32 a, u32 b) { return (u64)a * b; }
static inline s32 div_64x32_rem(s64 a, s32 b, s32 &rem) { rem = a % b; return a / b; }
static inline u32 divu_64x32_rem(u64 a, u32 b, u32 &rem) { rem = a % b; return a / b; }
static inline u32 swapendian_int32(u32 v) { return __builtin_bswap32(v); }
/// MAME's bitswap<N>: bits opgesomd van hoog naar laag.
template <int N, typename T, typename... B> static inline T bitswap(T v, B... bits)
{
	const int list[N] = { static_cast<int>(bits)... };
	T r = 0;
	for (int i = 0; i < N; i++) r |= ((v >> list[i]) & 1) << (N - 1 - i);
	return r;
}
