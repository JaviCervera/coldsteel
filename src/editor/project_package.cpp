#include "project_package.h"

#include "file_utils.h"

#include <ctype.h>

namespace editor
{

namespace
{

  bool endsWithIgnoreCase(const irr::core::stringc &text, const char *suffix)
  {
    irr::u32 length = 0;
    while (suffix[length])
      ++length;
    if (length == 0 || text.size() < length)
      return false;
    for (irr::u32 i = 0; i < length; ++i)
    {
      const char a = text[text.size() - length + i];
      const char b = suffix[i];
      if (tolower((unsigned char)a) != tolower((unsigned char)b))
        return false;
    }
    return true;
  }

  char pathSeparator(const irr::core::stringc &path)
  {
    bool hasBackslash = false;
    bool hasSlash = false;
    for (irr::u32 i = 0; i < path.size(); ++i)
    {
      if (path[i] == '\\')
        hasBackslash = true;
      else if (path[i] == '/')
        hasSlash = true;
    }
    return hasBackslash && !hasSlash ? '\\' : '/';
  }

} // namespace

irr::core::stringc platformPackageExtension()
{
#if defined(_WIN32)
  return ".exe";
#elif defined(__APPLE__) && defined(__MACH__)
  return ".app";
#else
  return "";
#endif
}

irr::core::stringc ensurePackageExtension(const irr::core::stringc &path)
{
  const irr::core::stringc extension = platformPackageExtension();
  if (extension.size() == 0 || endsWithIgnoreCase(path, extension.c_str()))
    return path;
  return path + extension;
}

irr::core::stringc defaultPackagePath(const irr::core::stringc &projectDir)
{
  irr::core::stringc directory = projectDir;
  while (directory.size() > 1 &&
         (directory[directory.size() - 1] == '/' || directory[directory.size() - 1] == '\\'))
  {
    if (directory.size() == 3 && directory[1] == ':')
      break;
    directory = directory.subString(0, directory.size() - 1);
  }
  irr::core::stringc name = fileNamePart(directory.c_str());
  if (name.size() == 0)
    name = "game";
  const char separator = pathSeparator(directory);
  irr::core::stringc result = directory;
  if (result.size() > 0 && result[result.size() - 1] != '/' && result[result.size() - 1] != '\\')
    result.append(separator);
  result += name;
  result += platformPackageExtension();
  return result;
}

} // namespace editor
