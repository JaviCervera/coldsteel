#ifndef STEELBASIC_BLITZ_API_H
#define STEELBASIC_BLITZ_API_H

/*
 * Generated SteelBasic API metadata (produced by PawnWrapperBuilder.hx from
 * steelbasic.xml). The compiler uses this table for semantic checking, and the
 * runtime wrappers use matching native names (sb_<Name>).
 */

#define BLITZ_API_MAX_PARAMS 24

typedef enum {
    BLITZ_API_VOID = 0,
    BLITZ_API_INT,
    BLITZ_API_FLOAT,
    BLITZ_API_STRING,
    BLITZ_API_OPAQUE,
    BLITZ_API_RAW
} blitz_api_type;

typedef struct {
    const char *name;
    const char *native;
    blitz_api_type ret;
    const char *ret_type;
    int param_count;
    blitz_api_type params[BLITZ_API_MAX_PARAMS];
    const char *param_types[BLITZ_API_MAX_PARAMS];
    const char *defaults[BLITZ_API_MAX_PARAMS];
} blitz_api_func;

typedef struct {
    const char *name;
    int value;
} blitz_api_const;

extern const blitz_api_func blitz_api_funcs[];
extern const int blitz_api_func_count;
extern const blitz_api_const blitz_api_consts[];
extern const int blitz_api_const_count;
extern const char *const blitz_api_opaque_types[];
extern const int blitz_api_opaque_type_count;

#endif /* STEELBASIC_BLITZ_API_H */
