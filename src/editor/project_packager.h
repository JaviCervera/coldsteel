#pragma once

#include "project_package.h"

namespace editor
{

// Builds a standalone executable with embedded bytecode (or __bytecode__ in
// the macOS app bundle) at outputPath. No data.bin is produced.
bool buildExecutableScript(const irr::core::stringc &scriptPath,
                           const irr::core::stringc &outputPath,
                           irr::core::stringc &error);

// Packages the script and assets into data.bin alongside the runtime
// executable at outputPath. The archive contains __bytecode__.
bool packageScript(const irr::core::stringc &scriptPath, const irr::core::stringc &outputPath,
                   irr::core::stringc &error);

} // namespace editor
