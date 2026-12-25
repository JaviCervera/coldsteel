#ifndef B3D_BLITZ_BUILTIN_H
#define B3D_BLITZ_BUILTIN_H

/*
 * Blitz language built-ins that are not engine API commands.
 *
 * This table is the compiler's view of every `lang` row in docs/api/api.tsv.
 * Keywords, operators, statements and casts are present with no signature;
 * function entries carry Blitz-visible return and parameter types plus trailing
 * defaults. The engine API table is generated separately from bb3d.h.
 */

#include "blitz_api.h"

typedef enum {
    BLITZ_LANG_KEYWORD = 0,
    BLITZ_LANG_OPERATOR,
    BLITZ_LANG_STATEMENT,
    BLITZ_LANG_CAST,
    BLITZ_LANG_FUNCTION
} blitz_lang_kind;

typedef struct {
    const char *name;
    blitz_lang_kind kind;
    blitz_api_type ret;
    int param_count;
    blitz_api_type params[8];
    const char *defaults[8];
} blitz_lang_func;

extern const blitz_lang_func blitz_lang_funcs[];
extern const int blitz_lang_func_count;

const blitz_lang_func *blitz_lang_find(const char *name);
int blitz_lang_has(const char *name);

#endif /* B3D_BLITZ_BUILTIN_H */
