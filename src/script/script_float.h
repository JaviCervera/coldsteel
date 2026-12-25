#ifndef STEELBASIC_SCRIPT_FLOAT_H
#define STEELBASIC_SCRIPT_FLOAT_H

/* IEEE-754 single-precision helpers shared by the SteelBasic runtime. */

#ifdef __cplusplus
extern "C" {
#endif

unsigned int script_float_bits(float value);
float script_float_from_bits(unsigned int bits);

/* Rounds to nearest integer, ties to even (Blitz3D Int conversion). */
int script_float_to_int(float value);

/* Formats a float for Str()/Data string conversion. */
void script_format_float(char *buffer, int capacity, float value);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_FLOAT_H */
