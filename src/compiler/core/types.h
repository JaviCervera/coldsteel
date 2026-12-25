#ifndef B3D_CORE_TYPES_H
#define B3D_CORE_TYPES_H

/*
 * Base scalar types for the SteelBasic compiler.
 *
 * Deliberately independent of <stdint.h> so host and embedded toolchains
 * agree byte for byte. Boolean values are plain `int` with 0/1. Floats are
 * IEEE-754 single precision, matching Pawn's Float cell encoding.
 */

typedef signed char i8_t;
typedef unsigned char u8_t;
typedef signed short i16_t;
typedef unsigned short u16_t;
typedef signed int i32_t;
typedef unsigned int u32_t;

#if defined(__WATCOMC__)
typedef __int64 i64_t;
typedef unsigned __int64 u64_t;
#else
typedef long long i64_t;
typedef unsigned long long u64_t;
#endif

typedef float f32_t;

#define F32_ZERO 0.0f

#define B3D_INLINE inline
#define B3D_ARRAY_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

#define B3D_JOIN2(a, b) a##b
#define B3D_JOIN(a, b) B3D_JOIN2(a, b)
#define B3D_STATIC_ASSERT(cond) \
    typedef char B3D_JOIN(b3d_static_assert_, __LINE__)[(cond) ? 1 : -1]

B3D_STATIC_ASSERT(sizeof(i8_t) == 1);
B3D_STATIC_ASSERT(sizeof(u8_t) == 1);
B3D_STATIC_ASSERT(sizeof(i16_t) == 2);
B3D_STATIC_ASSERT(sizeof(u16_t) == 2);
B3D_STATIC_ASSERT(sizeof(i32_t) == 4);
B3D_STATIC_ASSERT(sizeof(u32_t) == 4);
B3D_STATIC_ASSERT(sizeof(i64_t) == 8);
B3D_STATIC_ASSERT(sizeof(u64_t) == 8);
B3D_STATIC_ASSERT(sizeof(f32_t) == 4);

#endif /* B3D_CORE_TYPES_H */
