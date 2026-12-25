#ifndef B3D_BLITZ_EMIT_H
#define B3D_BLITZ_EMIT_H

/*
 * blitz_emit.h - deterministic BlitzBasic to Pawn source emitter.
 *
 * The emitter is the Phase A lowering path. It consumes the annotated tree
 * produced by blitz_sem_check() and writes readable Pawn source. The result is
 * compiled by the embedded Pawn compiler; it is never part of the AMX.
 *
 * 8.5.4 supports scalars, strings, globals/locals, functions, the structured
 * statements and API/builtin calls. Object, array, data and unstructured-flow
 * lowering arrive in 8.5.5; unsupported constructs fail with a source position
 * instead of producing invalid Pawn.
 */

#include "blitz/blitz_ast.h"

typedef struct blitz_emit blitz_emit;

blitz_emit *blitz_emit_create(void);
void blitz_emit_destroy(blitz_emit *emit);

/* Returns 1 on success. `source` is used only in the generated header. */
int blitz_emit_program(blitz_emit *emit, blitz_program *program,
                       const char *source);

const char *blitz_emit_output(const blitz_emit *emit);
const char *blitz_emit_error(const blitz_emit *emit);
const blitz_pos *blitz_emit_error_pos(const blitz_emit *emit);

#endif /* B3D_BLITZ_EMIT_H */
