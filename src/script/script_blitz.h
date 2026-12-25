#ifndef STEELBASIC_SCRIPT_BLITZ_H
#define STEELBASIC_SCRIPT_BLITZ_H

/*
 * script_blitz.h - SteelBasic language ABI helper natives.
 *
 * These natives are private to generated SteelBasic Pawn source. They
 * implement string ownership, conversions, object/array/Data helpers and
 * IEEE-754 float intrinsics.
 */

#include "amx.h"

#ifdef __cplusplus
extern "C" {
#endif

void script_blitz_init(void);
void script_blitz_shutdown(void);
int script_blitz_failed(void);
const char *script_blitz_failure(void);

extern const AMX_NATIVE_INFO blitz_natives[];

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_BLITZ_H */
