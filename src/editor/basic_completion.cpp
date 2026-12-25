#include "basic_completion.h"

#include <ctype.h>
#include <string.h>

namespace editor
{

namespace
{

bool isValidIdentifier(const irr::core::stringc &name)
{
  if (name.size() == 0)
    return false;
  char first = name[0];
  if (!(isalpha((unsigned char)first)))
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

} // namespace

void appendBasicBuiltinNames(irr::core::array<irr::core::stringc> &names)
{
  appendWords("Abs After And Before Case Const Data Default Delete Dim Each Else ElseIf "
              "End EndFunction EndIf EndSelect EndType Exit False Field First Float For "
              "Forever Function Global Gosub Goto Handle If Include Insert Int Last Local "
              "Mod New Next Not Null Object Or Pi Read Repeat Restore Return Sar Select "
              "Sgn Shl Shr Step Str Then To True Type Until Wend While Xor",
              names);
  appendWords("Entity Texture Camera Mesh Surface Material Font Control Light Pixmap "
              "Memblock Model Shader Sound Channel Sprite ParticleSystem Terrain CSGBuilder "
              "Ptr",
              names);
}

void appendScriptSymbolNames(const irr::core::array<ScriptSymbol> &symbols, bool globalsOnly,
                             irr::core::array<irr::core::stringc> &names)
{
  for (irr::u32 i = 0; i < symbols.size(); ++i)
  {
    const ScriptSymbol &symbol = symbols[i];
    if (globalsOnly && (symbol.kind == SCRIPT_SYMBOL_LOCAL ||
                        symbol.kind == SCRIPT_SYMBOL_FIELD))
      continue;
    if (isValidIdentifier(symbol.name))
      names.push_back(symbol.name);
  }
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
