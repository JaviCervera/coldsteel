#include "file_utils.h"

namespace editor
{

static bool isDriveAbsolute(const char *path)
{
  if (!path || !path[0] || !path[1] || path[1] != ':')
    return false;
  char c = path[0];
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

irr::core::stringc fileNamePart(const char *path)
{
  if (!path)
    return irr::core::stringc();
  int lastSlash = -1;
  int length = 0;
  for (const char *p = path; *p; ++p, ++length)
  {
    if (*p == '/' || *p == '\\')
      lastSlash = length;
  }
  if (lastSlash < 0)
    return irr::core::stringc(path);
  return irr::core::stringc(path + lastSlash + 1);
}

irr::core::stringc directoryPart(const char *path)
{
  if (!path || !path[0])
    return irr::core::stringc();
  int lastSlash = -1;
  int length = 0;
  for (const char *p = path; *p; ++p, ++length)
  {
    if (*p == '/' || *p == '\\')
      lastSlash = length;
  }
  if (lastSlash < 0)
    return irr::core::stringc(".");
  if (lastSlash == 0)
  {
    irr::core::stringc root;
    root.append(path[0]);
    return root;
  }
  if (lastSlash == 2 && path[1] == ':' && isDriveAbsolute(path))
  {
    irr::core::stringc root;
    root.append(path[0]);
    root.append(path[1]);
    root.append(path[2]);
    return root;
  }
  return irr::core::stringc(path, (irr::u32)lastSlash);
}

bool isAbsolutePath(const char *path)
{
  if (!path || !path[0])
    return false;
  if (path[0] == '/' || path[0] == '\\')
    return true;
  if (isDriveAbsolute(path))
  {
    char next = path[2];
    return next == '/' || next == '\\' || next == '\0';
  }
  return false;
}

bool isLuaFile(const char *path)
{
  if (!path || !path[0])
    return true;
  irr::core::stringc name = fileNamePart(path);
  int length = (int)name.size();
  if (length < 4)
    return false;
  const char *extension = name.c_str() + length - 4;
  return extension[0] == '.' &&
         (extension[1] == 'l' || extension[1] == 'L') &&
         (extension[2] == 'u' || extension[2] == 'U') &&
         (extension[3] == 'a' || extension[3] == 'A');
}

irr::core::stringc resolvePath(const char *path, const char *cwd)
{
  if (!path || !path[0])
    return irr::core::stringc();
  if (isAbsolutePath(path) || !cwd || !cwd[0])
    return irr::core::stringc(path);

  irr::core::stringc result(cwd);
  char last = result[result.size() - 1];
  if (last != '/' && last != '\\')
  {
    bool usesBackslash = false;
    for (irr::u32 i = 0; i < result.size(); ++i)
    {
      if (result[i] == '\\')
        usesBackslash = true;
      else if (result[i] == '/')
      {
        usesBackslash = false;
        break;
      }
    }
    result.append(usesBackslash ? '\\' : '/');
  }
  result.append(path);
  return result;
}

}
