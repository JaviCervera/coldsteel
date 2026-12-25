#ifndef B3D_CORE_FLOAT_UTIL_H
#define B3D_CORE_FLOAT_UTIL_H

#include "core/types.h"

/* Rounds to nearest integer, ties to even (Blitz3D Int conversion). */
i32_t float_to_int_even(f32_t value);
u32_t float_bits(f32_t value);
f32_t float_from_bits(u32_t bits);

#endif
