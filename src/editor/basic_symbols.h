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

enum ScriptSymbolCategory
{
  SCRIPT_SYMBOL_CATEGORY_FUNCTION = 1 << 0,
  SCRIPT_SYMBOL_CATEGORY_TYPE = 1 << 1,
  SCRIPT_SYMBOL_CATEGORY_CONST = 1 << 2,
  SCRIPT_SYMBOL_CATEGORY_VAR = 1 << 3
};

struct ProjectSymbol
{
  ScriptSymbolKind kind;
  irr::core::stringc name;
  irr::core::stringc file;
  int line;
  int tabIndex;

  ProjectSymbol();
  ProjectSymbol(ScriptSymbolKind kind, const irr::core::stringc &name,
                const irr::core::stringc &file, int line, int tabIndex = 0);
};

// Line-based SteelBasic symbol scanner used for completion and navigation aids.
// It recognises functions, types, fields, global/local declarations, constants,
// parameters, loop variables and implicit local assignments.
void scanBasicSymbols(const irr::core::stringc &text, irr::core::array<ScriptSymbol> &symbols);

// Extracts the quoted file paths from Include statements in a script.
void scanBasicIncludes(const irr::core::stringc &text,
                       irr::core::array<irr::core::stringc> &includes);

unsigned int scriptSymbolCategory(ScriptSymbolKind kind);
bool scriptSymbolMatchesFilter(ScriptSymbolKind kind, unsigned int filterMask);
const char *scriptSymbolKindLabel(ScriptSymbolKind kind);

void appendProjectSymbols(const irr::core::stringc &file, const irr::core::stringc &text,
                          int tabIndex, irr::core::array<ProjectSymbol> &symbols);
void filterAndSortProjectSymbols(const irr::core::array<ProjectSymbol> &source,
                                 unsigned int filterMask,
                                 irr::core::array<ProjectSymbol> &result);
irr::core::stringc formatProjectSymbol(const ProjectSymbol &symbol);

} // namespace editor
