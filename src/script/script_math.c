/*
 * script_math.c - IEEE-754 single-precision Exp/Log/Log10/Pow helpers.
 */

#include "script_math.h"

#include <math.h>

static int g_failed;

void script_math_init(void)
{
    g_failed = 0;
}

f32_t script_math_log(f32_t value)
{
    if (!(value > 0.0f)) {
        g_failed = 1;
        return 0.0f;
    }
    return (f32_t)logf(value);
}

f32_t script_math_log10(f32_t value)
{
    if (!(value > 0.0f)) {
        g_failed = 1;
        return 0.0f;
    }
    return (f32_t)log10f(value);
}

f32_t script_math_exp(f32_t value)
{
    f32_t result = (f32_t)expf(value);
    if (result > 3.4028234e38f || !(result == result)) {
        g_failed = 1;
        return 0.0f;
    }
    return result;
}

f32_t script_math_pow(f32_t base, f32_t exponent)
{
    if (exponent == 0.0f) {
        return 1.0f;
    }
    if (base == 0.0f && exponent < 0.0f) {
        g_failed = 1;
        return 0.0f;
    }
    if (base < 0.0f && exponent != (f32_t)(int)exponent) {
        g_failed = 1;
        return 0.0f;
    }
    {
        f32_t result = (f32_t)powf(base, exponent);
        if (!(result == result)) {
            g_failed = 1;
            return 0.0f;
        }
        return result;
    }
}

int script_math_failed(void)
{
    return g_failed;
}
