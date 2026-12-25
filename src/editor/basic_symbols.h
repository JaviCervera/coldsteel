#pragma once

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

enum ScriptSymbolKind
{
  SCRIPT_SYMBOL_FUNCTION,
  SCRIPT_SYMBOL_TYPE,
  SCRIPT_SYMBOL_FIELD,
  SCRIPT_SYMBOL_GLOBAL,
  SCRIPT_SYMBOL_LOCAL,
  SCRIPT_SYMBOL_CONST
};

struct ScriptSymbol
{
  ScriptSymbolKind kind;
  irr::core::stringc name;
  int line;

  ScriptSymbol();
  ScriptSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line);
};

// Line-based SteelBasic symbol scanner used for completion and navigation aids.
// It recognises functions, types, fields, global/local declarations, constants,
// parameters, loop variables and implicit local assignments.
void scanBasicSymbols(const irr::core::stringc &text, irr::core::array<ScriptSymbol> &symbols);

} // namespace editor
