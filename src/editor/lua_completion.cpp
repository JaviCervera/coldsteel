#ifdef __STRICT_ANSI__
#define COLDSTEEL_WAS_STRICT_ANSI
#undef __STRICT_ANSI__
#endif
#include "../builder/dir.hh"
#ifdef COLDSTEEL_WAS_STRICT_ANSI
#define __STRICT_ANSI__
#undef COLDSTEEL_WAS_STRICT_ANSI
#endif

#include "lua_completion.h"

#include "file_utils.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32) && !defined(S_ISDIR)
#define S_ISDIR(m) (((m) & _S_IFDIR) == _S_IFDIR)
#endif

namespace editor
{

namespace
{
  const int MAX_PROJECT_FILES = 200;
  const int MAX_PROJECT_DEPTH = 8;
  const unsigned long MAX_PROJECT_FILE_SIZE = 256UL * 1024UL;
  const unsigned long MAX_PROJECT_TOTAL_SIZE = 1024UL * 1024UL;

  bool isDirPath(const char *path)
  {
    struct stat info;
    if (!path || stat(path, &info) != 0)
      return false;
    return S_ISDIR(info.st_mode) != 0;
  }

  bool fileExists(const irr::core::stringc &path)
  {
    FILE *file = fopen(path.c_str(), "rb");
    if (!file)
      return false;
    fclose(file);
    return true;
  }

  irr::core::stringc joinPath(const irr::core::stringc &dir, const irr::core::stringc &name)
  {
    irr::core::stringc result(dir);
    if (result.size() > 0)
    {
      char last = result[result.size() - 1];
      if (last != '/' && last != '\\')
        result.append('/');
    }
    result += name;
    return result;
  }

  irr::core::stringc normalizePath(const irr::core::stringc &path)
  {
    irr::core::stringc result;
    for (irr::u32 i = 0; i < path.size(); ++i)
    {
      char c = path[i];
      if (c == '\\')
        c = '/';
#ifdef _WIN32
      if (c >= 'A' && c <= 'Z')
        c = (char)(c - 'A' + 'a');
#endif
      result.append(c);
    }
    return result;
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

  bool endsWithIgnoreCase(const irr::core::stringc &text, const char *suffix)
  {
    irr::u32 length = 0;
    while (suffix[length])
      ++length;
    if (text.size() < length)
      return false;
    for (irr::u32 i = 0; i < length; ++i)
    {
      char a = text[text.size() - length + i];
      char b = suffix[i];
      if (tolower((unsigned char)a) != tolower((unsigned char)b))
        return false;
    }
    return true;
  }

  bool startsWithPath(const irr::core::stringc &path, const irr::core::stringc &prefix)
  {
    if (path.size() < prefix.size())
      return false;
    for (irr::u32 i = 0; i < prefix.size(); ++i)
    {
      if (path[i] != prefix[i])
        return false;
    }
    return true;
  }

  bool isWithinProjectRoot(const irr::core::stringc &path, const irr::core::stringc &root)
  {
    irr::core::stringc p = normalizePath(path);
    irr::core::stringc r = normalizePath(root);
    if (r.size() == 0 || p.size() == 0)
      return false;
    if (r == ".")
    {
      if (p[0] == '/' || p[0] == '\\')
        return false;
      if (p.size() > 1 && p[1] == ':')
        return false;
      return true;
    }
    if (r[r.size() - 1] == '/')
    {
      if (!startsWithPath(p, r) || p.size() == r.size())
        return false;
      return true;
    }
    if (!startsWithPath(p, r) || p.size() <= r.size())
      return false;
    return p[r.size()] == '/';
  }

  bool isValidIdentifier(const irr::core::stringc &name)
  {
    if (name.size() == 0)
      return false;
    char first = name[0];
    if (!(isalpha((unsigned char)first) || first == '_'))
      return false;
    for (irr::u32 i = 1; i < name.size(); ++i)
    {
      char c = name[i];
      if (!(isalnum((unsigned char)c) || c == '_'))
        return false;
    }
    return true;
  }

  void appendWords(const char *text, irr::core::array<irr::core::stringc> &names)
  {
    irr::core::stringc word;
    for (const char *p = text; p; ++p)
    {
      char c = *p;
      if (c == 0 || isspace((unsigned char)c))
      {
        if (word.size() > 0)
        {
          names.push_back(word);
          word = "";
        }
        if (c == 0)
          break;
      }
      else
      {
        word.append(c);
      }
    }
  }

  bool readFileLimited(const irr::core::stringc &path, irr::core::stringc &text,
                       unsigned long maxSize)
  {
    FILE *file = fopen(path.c_str(), "rb");
    if (!file)
      return false;
    if (fseek(file, 0, SEEK_END) != 0)
    {
      fclose(file);
      return false;
    }
    long size = ftell(file);
    if (size < 0 || (unsigned long)size > maxSize || fseek(file, 0, SEEK_SET) != 0)
    {
      fclose(file);
      return false;
    }
    text = "";
    if (size > 0)
    {
      char *buffer = new char[(size_t)size];
      size_t read = fread(buffer, 1, (size_t)size, file);
      if (read != (size_t)size)
      {
        delete[] buffer;
        fclose(file);
        return false;
      }
      text = irr::core::stringc(buffer, (irr::u32)size);
      delete[] buffer;
    }
    fclose(file);
    return true;
  }

  int compareNames(const irr::core::stringc &a, const irr::core::stringc &b)
  {
    irr::u32 count = a.size() < b.size() ? a.size() : b.size();
    for (irr::u32 i = 0; i < count; ++i)
    {
      int ca = tolower((unsigned char)a[i]);
      int cb = tolower((unsigned char)b[i]);
      if (ca != cb)
        return ca < cb ? -1 : 1;
    }
    if (a.size() != b.size())
      return a.size() < b.size() ? -1 : 1;
    for (irr::u32 i = 0; i < count; ++i)
    {
      if (a[i] != b[i])
        return (unsigned char)a[i] < (unsigned char)b[i] ? -1 : 1;
    }
    return 0;
  }

  void scanDirectory(const irr::core::stringc &dirPath, int depth,
                     const irr::core::array<OpenScriptBuffer> &openBuffers,
                     irr::core::array<irr::core::stringc> &names, int &filesScanned,
                     unsigned long &bytesScanned)
  {
    if (depth > MAX_PROJECT_DEPTH || filesScanned >= MAX_PROJECT_FILES ||
        bytesScanned >= MAX_PROJECT_TOTAL_SIZE)
      return;

    irr::core::array<irr::core::stringc> entries = dir::contents(dirPath);
    for (irr::u32 i = 0; i < entries.size(); ++i)
    {
      const irr::core::stringc &entry = entries[i];
      if (entry.size() == 0 || entry[0] == '.')
        continue;
      if (filesScanned >= MAX_PROJECT_FILES || bytesScanned >= MAX_PROJECT_TOTAL_SIZE)
        return;
      const irr::core::stringc fullPath = joinPath(dirPath, entry);
      if (isDirPath(fullPath.c_str()))
      {
        if (!endsWithIgnoreCase(entry, ".build"))
          scanDirectory(fullPath, depth + 1, openBuffers, names, filesScanned, bytesScanned);
        continue;
      }
      if (!isLuaFile(entry.c_str()))
        continue;

      irr::core::stringc text;
      bool foundOpen = false;
      const irr::core::stringc normalizedFull = normalizePath(fullPath);
      for (irr::u32 j = 0; j < openBuffers.size(); ++j)
      {
        if (normalizePath(openBuffers[j].path) == normalizedFull)
        {
          text = openBuffers[j].text;
          foundOpen = true;
          break;
        }
      }
      if (!foundOpen)
      {
        const unsigned long remaining = MAX_PROJECT_TOTAL_SIZE - bytesScanned;
        const unsigned long limit =
            remaining < MAX_PROJECT_FILE_SIZE ? remaining : MAX_PROJECT_FILE_SIZE;
        if (!readFileLimited(fullPath, text, limit))
          continue;
      }
      bytesScanned += (unsigned long)text.size();
      ++filesScanned;
      irr::core::array<ScriptSymbol> symbols;
      scanLuaSymbols(text, symbols);
      appendScriptSymbolNames(symbols, true, names);
    }
  }
} // namespace

OpenScriptBuffer::OpenScriptBuffer()
    : path(), text()
{
}

OpenScriptBuffer::OpenScriptBuffer(const irr::core::stringc &path, const irr::core::stringc &text)
    : path(path), text(text)
{
}

bool findProjectRoot(const irr::core::stringc &filePath, irr::core::stringc &projectRoot)
{
  if (filePath.size() == 0)
    return false;
  irr::core::stringc dir = directoryPart(filePath.c_str());
  if (dir.size() == 0)
    return false;
  for (;;)
  {
    if (fileExists(joinPath(dir, "main.lua")))
    {
      projectRoot = dir;
      return true;
    }
    if (dir == "/" || dir == "\\")
      break;
    if (dir.size() == 3 && dir[1] == ':' && (dir[2] == '/' || dir[2] == '\\'))
      break;
    irr::core::stringc parent = directoryPart(dir.c_str());
    if (parent.size() == 0 || parent == dir)
      break;
    dir = parent;
  }
  return false;
}

void appendLuaBuiltinNames(irr::core::array<irr::core::stringc> &names)
{
  appendWords("and break do else elseif end false for function if in local nil not or repeat "
              "return then true until while",
              names);
  appendWords("assert collectgarbage dofile error getfenv getmetatable ipairs load loadfile "
              "loadstring module next pairs pcall print rawequal rawget rawset require select "
              "setfenv setmetatable tonumber tostring type unpack xpcall _G _VERSION",
              names);
  appendWords("arg coroutine debug gcinfo io math newproxy os package string table", names);
  appendWords("format gmatch gsub len lower match rep reverse sub upper", names);
  appendWords("concat insert maxn remove sort", names);
  appendWords("abs acos asin atan ceil cos cosh deg exp floor fmod frexp huge ldexp log log10 "
              "max min modf pi pow rad random randomseed sin sinh sqrt tan tanh",
              names);
  appendWords("close flush input lines open output read seek setvbuf tmpfile write", names);
  appendWords("clock date difftime execute exit getenv remove rename setlocale time tmpname",
              names);
  appendWords("create resume running status wrap yield", names);
  appendWords("traceback getinfo", names);
  appendWords("import", names);
}

void appendScriptSymbolNames(const irr::core::array<ScriptSymbol> &symbols, bool globalsOnly,
                             irr::core::array<irr::core::stringc> &names)
{
  for (irr::u32 i = 0; i < symbols.size(); ++i)
  {
    const ScriptSymbol &symbol = symbols[i];
    if (globalsOnly && symbol.kind == SCRIPT_SYMBOL_LOCAL)
      continue;
    if (isValidIdentifier(symbol.name))
      names.push_back(symbol.name);
  }
}

void collectProjectSymbolNames(const irr::core::stringc &projectRoot,
                               const irr::core::array<OpenScriptBuffer> &openBuffers,
                               irr::core::array<irr::core::stringc> &names)
{
  names.clear();
  if (projectRoot.size() == 0)
    return;
  int filesScanned = 0;
  unsigned long bytesScanned = 0;
  scanDirectory(projectRoot, 0, openBuffers, names, filesScanned, bytesScanned);

  // Include unsaved buffers located inside the project even if they do not
  // exist on disk yet. Duplicates are removed when the list is sorted.
  for (irr::u32 i = 0; i < openBuffers.size(); ++i)
  {
    const OpenScriptBuffer &buffer = openBuffers[i];
    if (!isLuaFile(buffer.path.c_str()))
      continue;
    if (!isWithinProjectRoot(buffer.path, projectRoot))
      continue;
    irr::core::array<ScriptSymbol> symbols;
    scanLuaSymbols(buffer.text, symbols);
    appendScriptSymbolNames(symbols, true, names);
  }
  sortUniqueCompletionNames(names);
}

void sortUniqueCompletionNames(irr::core::array<irr::core::stringc> &names)
{
  const irr::u32 count = names.size();
  for (irr::u32 gap = count / 2; gap > 0; gap /= 2)
  {
    for (irr::u32 i = gap; i < count; ++i)
    {
      irr::core::stringc temp = names[i];
      irr::u32 j = i;
      while (j >= gap && compareNames(temp, names[j - gap]) < 0)
      {
        names[j] = names[j - gap];
        j -= gap;
      }
      names[j] = temp;
    }
  }

  irr::u32 writeIndex = 0;
  for (irr::u32 i = 0; i < count; ++i)
  {
    if (writeIndex == 0 || !equalsIgnoreCase(names[i], names[writeIndex - 1]))
      names[writeIndex++] = names[i];
  }
  if (writeIndex < count)
    names.erase(writeIndex, (irr::s32)(count - writeIndex));
}

int filterCompletionNames(const irr::core::array<irr::core::stringc> &names, const char *prefix,
                          irr::core::array<irr::core::stringc> &results, int maxResults)
{
  results.clear();
  const char *rawPrefix = prefix ? prefix : "";
  irr::u32 prefixLength = (irr::u32)strlen(rawPrefix);
  int added = 0;
  for (irr::u32 i = 0; i < names.size(); ++i)
  {
    if (maxResults > 0 && added >= maxResults)
      break;
    const irr::core::stringc &name = names[i];
    if (name.size() < prefixLength)
      continue;
    bool matches = true;
    for (irr::u32 j = 0; j < prefixLength; ++j)
    {
      if (tolower((unsigned char)name[j]) != tolower((unsigned char)rawPrefix[j]))
      {
        matches = false;
        break;
      }
    }
    if (matches)
    {
      results.push_back(name);
      ++added;
    }
  }
  return added;
}

} // namespace editor
