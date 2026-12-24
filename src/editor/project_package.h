#pragma once

#include <irrString.h>

namespace editor
{

// Returns the executable extension used for packaged apps on the current
// platform: ".exe" on Windows, ".app" on macOS, and none on Linux.
irr::core::stringc platformPackageExtension();

// Appends the platform package extension if it is missing.
irr::core::stringc ensurePackageExtension(const irr::core::stringc &path);

// Builds the default package output path inside the project directory, named
// after the project directory with the platform extension.
irr::core::stringc defaultPackagePath(const irr::core::stringc &projectDir);

} // namespace editor
