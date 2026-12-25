#pragma once

#include "project_package.h"

namespace editor
{

// Packages the script (runtime + data.bin with __bytecode__) at outputPath.
// On failure returns false and fills error with a user-facing message.
bool packageScript(const irr::core::stringc &scriptPath, const irr::core::stringc &outputPath,
                   irr::core::stringc &error);

} // namespace editor
