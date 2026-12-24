#pragma once

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

enum ScriptSymbolKind
{
  SCRIPT_SYMBOL_FUNCTION,
  SCRIPT_SYMBOL_LOCAL,
  SCRIPT_SYMBOL_GLOBAL
};

struct ScriptSymbol
{
  ScriptSymbolKind kind;
  irr::core::stringc name;
  int line;

  ScriptSymbol();
  ScriptSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line);
};

// Line-based Lua symbol scanner used for completion and navigation aids.
// It recognizes functions, locals, parameters, for-loop variables and global
// assignments; it is a heuristic, not a full parser.
void scanLuaSymbols(const irr::core::stringc &text, irr::core::array<ScriptSymbol> &symbols);

} // namespace editor
