#pragma once

#include "lua_symbols.h"

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

struct OpenScriptBuffer
{
  irr::core::stringc path;
  irr::core::stringc text;

  OpenScriptBuffer();
  OpenScriptBuffer(const irr::core::stringc &path, const irr::core::stringc &text);
};

// Walks up from the file's directory looking for a main.lua.
bool findProjectRoot(const irr::core::stringc &filePath, irr::core::stringc &projectRoot);

void appendLuaBuiltinNames(irr::core::array<irr::core::stringc> &names);

void appendScriptSymbolNames(const irr::core::array<ScriptSymbol> &symbols, bool globalsOnly,
                             irr::core::array<irr::core::stringc> &names);

void collectProjectSymbolNames(const irr::core::stringc &projectRoot,
                               const irr::core::array<OpenScriptBuffer> &openBuffers,
                               irr::core::array<irr::core::stringc> &names);

void sortUniqueCompletionNames(irr::core::array<irr::core::stringc> &names);

// Appends case-insensitive prefix matches to results, up to maxResults
// (0 means unlimited). Returns the number of matches appended.
int filterCompletionNames(const irr::core::array<irr::core::stringc> &names, const char *prefix,
                          irr::core::array<irr::core::stringc> &results, int maxResults);

} // namespace editor
