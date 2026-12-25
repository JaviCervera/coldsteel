#pragma once

#include "blitz/blitz_ast.h"

typedef struct blitz_lua_emit blitz_lua_emit;

blitz_lua_emit *blitz_lua_emit_create(void);
void blitz_lua_emit_destroy(blitz_lua_emit *emit);

int blitz_lua_emit_program(blitz_lua_emit *emit, blitz_program *program,
                           const char *source);

const char *blitz_lua_emit_output(const blitz_lua_emit *emit);
const char *blitz_lua_emit_error(const blitz_lua_emit *emit);
const blitz_pos *blitz_lua_emit_error_pos(const blitz_lua_emit *emit);
