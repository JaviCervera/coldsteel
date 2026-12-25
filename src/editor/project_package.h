#pragma once

#include <irrString.h>

namespace editor
{

// Returns the executable extension used for packaged apps on the current
// platform: ".exe" on Windows, ".app" on macOS, and none on Linux.
irr::core::stringc platformPackageExtension();

// Appends the platform package extension if it is missing.
irr::core::stringc ensurePackageExtension(const irr::core::stringc &path);

// Builds the default package output path next to the script, named after the
// script with the platform extension (foo/bar.sb -> foo/bar.exe).
irr::core::stringc defaultPackagePath(const irr::core::stringc &scriptPath);

} // namespace editor
