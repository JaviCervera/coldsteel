#ifndef STEELBASIC_SCRIPT_MATH_H
#define STEELBASIC_SCRIPT_MATH_H

/* IEEE-754 single-precision language maths helpers. */

#include "../compiler/core/types.h"

#ifdef __cplusplus
extern "C" {
#endif

void script_math_init(void);
f32_t script_math_exp(f32_t value);
f32_t script_math_log(f32_t value);
f32_t script_math_log10(f32_t value);
f32_t script_math_pow(f32_t base, f32_t exponent);
int script_math_failed(void);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_MATH_H */
