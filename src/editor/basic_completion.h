#pragma once

#include "basic_symbols.h"

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

void appendBasicBuiltinNames(irr::core::array<irr::core::stringc> &names);

void appendScriptSymbolNames(const irr::core::array<ScriptSymbol> &symbols, bool globalsOnly,
                             irr::core::array<irr::core::stringc> &names);

void sortUniqueCompletionNames(irr::core::array<irr::core::stringc> &names);

// Appends case-insensitive prefix matches to results, up to maxResults
// (0 means unlimited). Returns the number of matches appended.
int filterCompletionNames(const irr::core::array<irr::core::stringc> &names, const char *prefix,
                          irr::core::array<irr::core::stringc> &results, int maxResults);

} // namespace editor
