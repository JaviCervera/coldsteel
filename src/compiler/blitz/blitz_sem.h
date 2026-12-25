#ifndef B3D_BLITZ_SEM_H
#define B3D_BLITZ_SEM_H

/*
 * BlitzBasic semantic analysis.
 *
 * Resolves names and type tags, checks scopes and signatures, fills the
 * expression annotations left by the parser, and folds constant expressions in
 * IEEE-754 single precision. It does not emit code.
 */

#include "blitz/blitz_ast.h"

typedef struct blitz_sem blitz_sem;

blitz_sem *blitz_sem_create(void);
void blitz_sem_destroy(blitz_sem *sem);

/* Checks one parsed program. Returns 1 on success, 0 on the first error. */
int blitz_sem_check(blitz_sem *sem, blitz_program *program);

const char *blitz_sem_error(const blitz_sem *sem);
const blitz_pos *blitz_sem_error_pos(const blitz_sem *sem);

/* Type names for diagnostics and tests; `type` is an expression->sem_type. */
const char *blitz_sem_type_name(const void *type);
const char *blitz_sem_expr_type_name(const blitz_expr *expr);

/* Parses a decimal floating-point literal into an IEEE-754 float. */
int blitz_sem_parse_float(const char *text, f32_t *out);

#endif /* B3D_BLITZ_SEM_H */
