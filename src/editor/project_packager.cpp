#include "../builder/builder.h"

#include "project_packager.h"

namespace editor
{

bool buildExecutableScript(const irr::core::stringc &scriptPath,
                           const irr::core::stringc &outputPath,
                           irr::core::stringc &error)
{
  error = "";
  const irr::core::stringc target = ensurePackageExtension(outputPath);
  Builder builder(NULL, NULL, false);
  return builder.BuildExecutable(scriptPath.c_str(), target.c_str(), true, error);
}

bool packageScript(const irr::core::stringc &scriptPath, const irr::core::stringc &outputPath,
                   irr::core::stringc &error)
{
  error = "";
  const irr::core::stringc target = ensurePackageExtension(outputPath);
  Builder builder(NULL, NULL, false);
  return builder.Package(scriptPath.c_str(), target.c_str(), true, error);
}

} // namespace editor
