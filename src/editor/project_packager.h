#pragma once

#include "project_package.h"

namespace editor
{

// Builds a standalone executable and matching <program>.bcd bytecode file
// (without data.bin) at outputPath.
bool buildExecutableScript(const irr::core::stringc &scriptPath,
                           const irr::core::stringc &outputPath,
                           irr::core::stringc &error);

// Packages the script and assets into data.bin alongside the runtime
// executable at outputPath. The archive contains <program>.bcd.
bool packageScript(const irr::core::stringc &scriptPath, const irr::core::stringc &outputPath,
                   irr::core::stringc &error);

} // namespace editor
