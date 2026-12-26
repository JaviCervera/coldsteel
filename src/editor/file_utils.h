#pragma once

#include <irrString.h>

namespace editor
{

// Returns the final component of a path using either '/' or '\\' separators.
irr::core::stringc fileNamePart(const char *path);

// Returns the directory component of a path, or "." when no directory is present.
irr::core::stringc directoryPart(const char *path);

// Returns true if the path is absolute (POSIX root or Windows drive/UNC).
bool isAbsolutePath(const char *path);

// Returns true if the path is a SteelBasic source file (.sb, case-insensitive).
// Empty or null paths represent untitled documents and default to SteelBasic.
bool isBasicFile(const char *path);

// Resolves a relative path against cwd, preserving already-absolute paths.
irr::core::stringc resolvePath(const char *path, const char *cwd);

// Resolves a help link target against the current help page and returns a
// normalized path relative to the help root using '/' separators. Passing a
// null or empty current page resolves against the help root. Returns an empty
// string for invalid targets or paths that escape the help root.
irr::core::stringc resolveHelpPage(const char *currentPage, const char *target);

}
