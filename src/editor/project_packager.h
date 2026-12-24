#pragma once

#include "project_package.h"

namespace editor
{

// Packages the project (runtime + data.bin) at outputPath. On failure returns
// false and fills error with a user-facing message.
bool packageProject(const irr::core::stringc &projectDir, const irr::core::stringc &outputPath,
                    irr::core::stringc &error);

} // namespace editor
