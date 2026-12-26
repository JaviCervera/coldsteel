#include "file_utils.h"

#include <irrArray.h>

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

bool isBasicFile(const char *path)
{
  if (!path || !path[0])
    return true;
  irr::core::stringc name = fileNamePart(path);
  int length = (int)name.size();
  if (length < 3)
    return false;
  const char *extension = name.c_str() + length - 3;
  return extension[0] == '.' &&
         (extension[1] == 's' || extension[1] == 'S') &&
         (extension[2] == 'b' || extension[2] == 'B');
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

static int pushHelpSegments(irr::core::array<irr::core::stringc> &segments,
                            const char *path)
{
  if (!path)
    return 1;

  int i = 0;
  while (path[i] != '\0')
  {
    while (path[i] == '/' || path[i] == '\\')
      ++i;
    if (path[i] == '\0')
      break;

    int start = i;
    while (path[i] != '\0' && path[i] != '/' && path[i] != '\\')
      ++i;
    int length = i - start;
    if (length == 1 && path[start] == '.')
      continue;
    if (length == 2 && path[start] == '.' && path[start + 1] == '.')
    {
      if (segments.size() == 0)
        return 0;
      segments.erase(segments.size() - 1);
      continue;
    }

    irr::core::stringc segment;
    for (int j = 0; j < length; ++j)
      segment.append(path[start + j]);
    segments.push_back(segment);
  }
  return 1;
}

irr::core::stringc resolveHelpPage(const char *currentPage, const char *target)
{
  if (!target || !target[0])
    return irr::core::stringc();
  if (target[0] == '/' || target[0] == '\\' || isAbsolutePath(target))
    return irr::core::stringc();

  irr::core::array<irr::core::stringc> segments;
  if (currentPage && currentPage[0])
  {
    if (!pushHelpSegments(segments, currentPage) || segments.size() == 0)
      return irr::core::stringc();
    segments.erase(segments.size() - 1);
  }
  if (!pushHelpSegments(segments, target) || segments.size() == 0)
    return irr::core::stringc();

  irr::core::stringc result;
  for (irr::u32 i = 0; i < segments.size(); ++i)
  {
    if (i > 0)
      result.append('/');
    result.append(segments[i]);
  }
  return result;
}

}
