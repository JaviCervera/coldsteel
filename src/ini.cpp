#include <ctype.h>
#include <string.h>

#include "core.h"
#include "ini.h"
#include "string.h"

namespace
{
  struct IniEntry
  {
    irr::core::stringc section;
    irr::core::stringc key;
    irr::core::stringc value;

    IniEntry() : section(), key(), value() {}
    IniEntry(const irr::core::stringc &section, const irr::core::stringc &key,
             const irr::core::stringc &value)
        : section(section), key(key), value(value) {}
  };

  irr::core::array<IniEntry> g_entries;

  bool isSpace(char c)
  {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
  }

  irr::core::stringc trim(const irr::core::stringc &text)
  {
    irr::u32 start = 0;
    irr::u32 end = text.size();
    while (start < end && isSpace(text[start]))
      ++start;
    while (end > start && isSpace(text[end - 1]))
      --end;
    return text.subString(start, end - start);
  }

  bool equalsIgnoreCase(const irr::core::stringc &a, const irr::core::stringc &b)
  {
    if (a.size() != b.size())
      return false;
    for (irr::u32 i = 0; i < a.size(); ++i)
    {
      if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
        return false;
    }
    return true;
  }

  void parseText(const char *text)
  {
    g_entries.clear();
    if (!text)
      return;

    irr::core::stringc section;
    const char *cursor = text;
    while (*cursor)
    {
      const char *lineStart = cursor;
      while (*cursor && *cursor != '\n')
        ++cursor;
      irr::core::stringc line(lineStart, (irr::u32)(cursor - lineStart));
      if (*cursor == '\n')
        ++cursor;
      line = trim(line);
      if (line.size() == 0 || line[0] == ';' || line[0] == '#')
        continue;

      if (line[0] == '[')
      {
        irr::s32 close = line.findLast(']');
        if (close > 0)
          section = trim(line.subString(1, (irr::u32)close - 1));
        continue;
      }

      irr::s32 equals = line.findFirst('=');
      if (equals <= 0)
        continue;
      irr::core::stringc key = trim(line.subString(0, (irr::u32)equals));
      if (key.size() == 0)
        continue;
      irr::core::stringc value = trim(line.subString((irr::u32)equals + 1,
                                                     line.size() - (irr::u32)equals - 1));
      g_entries.push_back(IniEntry(section, key, value));
    }
  }
} // namespace

extern "C"
{

  EXPORT bool_t CALL ParseIni(const char *text)
  {
    parseText(text);
    return text != NULL;
  }

  EXPORT bool_t CALL LoadIni(const char *filename)
  {
    g_entries.clear();
    if (!filename || !filename[0])
      return FALSE;

    const char *text = LoadString(filename);
    if (text && text[0] != 0)
      return ParseIni(text);

    IReadFile *file = _Device()->getFileSystem()->createAndOpenFile(filename);
    if (!file)
      return FALSE;
    file->drop();
    return ParseIni("");
  }

  EXPORT const char *CALL IniGet(const char *section, const char *key)
  {
    if (!key)
      return NULL;
    const irr::core::stringc wantedSection(section ? section : "");
    for (irr::s32 i = (irr::s32)g_entries.size() - 1; i >= 0; --i)
    {
      const IniEntry &entry = g_entries[(irr::u32)i];
      if (equalsIgnoreCase(entry.section, wantedSection) &&
          equalsIgnoreCase(entry.key, key))
        return entry.value.c_str();
    }
    return NULL;
  }

} // extern "C"
