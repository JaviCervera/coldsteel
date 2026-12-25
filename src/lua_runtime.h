#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "lua.h"

/* Registers the private SteelBasic runtime helpers and installs the Lua
   prelude used by generated scripts. Returns 1 on success. */
int lua_runtime_open(lua_State *L);

void lua_runtime_reset_failure(void);
int lua_runtime_failed(void);
const char *lua_runtime_failure(void);

#ifdef __cplusplus
}
#endif
