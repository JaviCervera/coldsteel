#ifndef STEELBASIC_BLITZ_BINDING_H
#define STEELBASIC_BLITZ_BINDING_H

#include "blitz/blitz_api.h"

int blitz_name_eq(const char *a, const char *b);

const blitz_api_func *blitz_api_find(const char *name);
const blitz_api_const *blitz_const_find(const char *name);
int blitz_api_is_opaque_type(const char *name);
int blitz_api_is_raw_type(const char *name);

#endif /* STEELBASIC_BLITZ_BINDING_H */
