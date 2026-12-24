#include "../builder/builder.h"

#include "project_packager.h"

namespace editor
{

bool packageProject(const irr::core::stringc &projectDir, const irr::core::stringc &outputPath,
                    irr::core::stringc &error)
{
  error = "";
  const irr::core::stringc target = ensurePackageExtension(outputPath);
  Builder builder(NULL, NULL, false);
  return builder.Package(projectDir.c_str(), target.c_str(), true, error);
}

} // namespace editor
