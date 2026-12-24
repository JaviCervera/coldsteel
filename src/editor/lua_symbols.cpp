#include "lua_symbols.h"

#include <ctype.h>

namespace editor
{

ScriptSymbol::ScriptSymbol()
    : kind(SCRIPT_SYMBOL_GLOBAL), name(), line(0)
{
}

ScriptSymbol::ScriptSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line)
    : kind(kind), name(name), line(line)
{
}

namespace
{

bool isNameChar(char c)
{
  return isalnum((unsigned char)c) != 0 || c == '_';
}

bool isIdentifierStart(char c)
{
  return isalpha((unsigned char)c) != 0 || c == '_';
}

void trimString(irr::core::stringc &text)
{
  irr::u32 start = 0;
  irr::u32 end = text.size();
  while (start < end && isspace((unsigned char)text[start]))
    ++start;
  while (end > start && isspace((unsigned char)text[end - 1]))
    --end;
  text = text.subString(start, (irr::s32)(end - start));
}

bool isKeyword(const irr::core::stringc &word)
{
  static const char *const keywords[] = {
      "and", "break", "do", "else", "elseif", "end", "false", "for", "function",
      "if", "in", "local", "nil", "not", "or", "repeat", "return", "then",
      "true", "until", "while"};
  for (unsigned int i = 0; i < sizeof(keywords) / sizeof(keywords[0]); ++i)
  {
    if (word == keywords[i])
      return true;
  }
  return false;
}

bool isName(const irr::core::stringc &word)
{
  if (word.size() == 0 || !isIdentifierStart(word[0]))
    return false;
  for (irr::u32 i = 1; i < word.size(); ++i)
  {
    if (!isNameChar(word[i]))
      return false;
  }
  return !isKeyword(word);
}

bool startsWith(const irr::core::stringc &text, const char *prefix)
{
  irr::u32 length = 0;
  while (prefix[length])
    ++length;
  if (text.size() < length)
    return false;
  for (irr::u32 i = 0; i < length; ++i)
  {
    if (text[i] != prefix[i])
      return false;
  }
  return true;
}

bool startsWithWord(const irr::core::stringc &text, const char *word)
{
  if (!startsWith(text, word))
    return false;
  irr::u32 length = 0;
  while (word[length])
    ++length;
  return text.size() == length || !isNameChar(text[length]);
}

bool hasWord(const irr::core::stringc &text, const char *word, irr::s32 &position)
{
  irr::u32 length = 0;
  while (word[length])
    ++length;
  if (text.size() < length)
    return false;
  for (irr::u32 i = 0; i + length <= text.size(); ++i)
  {
    bool match = true;
    for (irr::u32 j = 0; j < length; ++j)
    {
      if (text[i + j] != word[j])
      {
        match = false;
        break;
      }
    }
    if (!match)
      continue;
    if (i > 0 && isNameChar(text[i - 1]))
      continue;
    if (i + length < text.size() && isNameChar(text[i + length]))
      continue;
    position = (irr::s32)i;
    return true;
  }
  return false;
}

void splitNames(const irr::core::stringc &list, irr::core::array<irr::core::stringc> &names)
{
  names.clear();
  irr::core::stringc current;
  for (irr::u32 i = 0; i <= list.size(); ++i)
  {
    char c = i < list.size() ? list[i] : ',';
    if (c == ',')
    {
      trimString(current);
      if (isName(current))
        names.push_back(current);
      current = "";
    }
    else
    {
      current.append(c);
    }
  }
}

struct Block
{
  bool isFunction;
  irr::core::array<irr::core::stringc> locals;

  explicit Block(bool isFunction)
      : isFunction(isFunction), locals() {}
};

class Scanner
{
public:
  Scanner(irr::core::array<ScriptSymbol> &symbols)
      : m_symbols(symbols), m_blocks(), m_globals(), m_pendingParam(false),
        m_pendingParamName(), m_pendingParamBlock(-1)
  {
    m_blocks.push_back(Block(false));
  }

  void scanLine(irr::core::stringc line, int number)
  {
    const irr::s32 comment = findComment(line);
    if (comment >= 0)
      line = line.subString(0, comment);
    trimString(line);

    if (m_pendingParam)
      continueParameters(line, number);

    if (line.size() == 0)
      return;

    irr::core::array<irr::core::stringc> loopNames;
    if (isFunctionStart(line))
    {
      const bool localFunction = startsWith(line, "local function");
      irr::core::stringc name = functionName(line);
      if (name.size() > 0)
      {
        addSymbol(localFunction ? SCRIPT_SYMBOL_LOCAL : SCRIPT_SYMBOL_FUNCTION, name, number);
        if (localFunction)
          declareLocal(name);
        else if (!containsChar(name, '.') && !containsChar(name, ':') && !isLocalInScope(name))
          addGlobalName(name);
      }
    }
    else if (startsWithWord(line, "local"))
    {
      irr::core::stringc list = line.subString(5, (irr::s32)line.size() - 5);
      const irr::s32 equals = findChar(list, '=');
      if (equals >= 0)
        list = list.subString(0, equals);
      addNames(list, number, SCRIPT_SYMBOL_LOCAL);
    }
    else if (startsWithWord(line, "for"))
    {
      addForVariables(line, number, loopNames);
    }
    else
    {
      irr::core::stringc resultPart;
      if (isGlobalAssignment(line, resultPart))
        addNames(resultPart, number, SCRIPT_SYMBOL_GLOBAL);
    }

    countBlocks(line, number, loopNames);
  }

private:
  irr::core::array<ScriptSymbol> &m_symbols;
  irr::core::array<Block> m_blocks;
  irr::core::array<irr::core::stringc> m_globals;
  bool m_pendingParam;
  irr::core::stringc m_pendingParamName;
  int m_pendingParamBlock;

  static irr::s32 findComment(const irr::core::stringc &text)
  {
    for (irr::u32 i = 0; i + 1 < text.size(); ++i)
    {
      if (text[i] == '-' && text[i + 1] == '-')
        return (irr::s32)i;
    }
    return -1;
  }

  static irr::s32 findChar(const irr::core::stringc &text, char c)
  {
    for (irr::u32 i = 0; i < text.size(); ++i)
    {
      if (text[i] == c)
        return (irr::s32)i;
    }
    return -1;
  }

  static bool containsChar(const irr::core::stringc &text, char c)
  {
    return findChar(text, c) >= 0;
  }

  static bool isFunctionStart(const irr::core::stringc &code)
  {
    return startsWithWord(code, "function") ||
           (startsWith(code, "local function") &&
            (code.size() == 14 || !isNameChar(code[14])));
  }

  static irr::core::stringc functionName(const irr::core::stringc &code)
  {
    const irr::u32 start = startsWith(code, "local function") ? 14 : 8;
    irr::core::stringc rest = code.subString(start, (irr::s32)code.size() - (irr::s32)start);
    trimString(rest);
    irr::core::stringc name;
    for (irr::u32 i = 0; i < rest.size(); ++i)
    {
      char c = rest[i];
      if (isNameChar(c) || c == '.' || c == ':')
        name.append(c);
      else
        break;
    }
    return name;
  }

  static bool isGlobalAssignment(const irr::core::stringc &code, irr::core::stringc &resultPart)
  {
    const irr::s32 equals = findChar(code, '=');
    if (equals <= 0 || equals + 1 >= (irr::s32)code.size() || code[(irr::u32)(equals + 1)] == '=')
      return false;
    if (equals > 0)
    {
      char before = code[(irr::u32)(equals - 1)];
      if (before == '=' || before == '~' || before == '<' || before == '>')
        return false;
    }
    resultPart = code.subString(0, (irr::u32)equals);
    irr::core::stringc first;
    for (irr::u32 i = 0; i < resultPart.size() && !isspace((unsigned char)resultPart[i]); ++i)
      first.append(resultPart[i]);
    if (isKeyword(first))
      return false;
    irr::core::array<irr::core::stringc> names;
    splitNames(resultPart, names);
    return names.size() > 0;
  }

  int addSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line)
  {
    ScriptSymbol symbol(kind, name, line);
    m_symbols.push_back(symbol);
    return (int)m_symbols.size() - 1;
  }

  void addNames(const irr::core::stringc &list, int line, ScriptSymbolKind kind)
  {
    irr::core::array<irr::core::stringc> names;
    splitNames(list, names);
    for (irr::u32 i = 0; i < names.size(); ++i)
    {
      const irr::core::stringc &name = names[i];
      if (kind == SCRIPT_SYMBOL_LOCAL)
      {
        declareLocal(name);
        addSymbol(kind, name, line);
      }
      else if (!isLocalInScope(name) && !isKnownGlobal(name))
      {
        addGlobalName(name);
        addSymbol(kind, name, line);
      }
    }
  }

  void addForVariables(const irr::core::stringc &code, int line,
                       irr::core::array<irr::core::stringc> &names)
  {
    irr::core::stringc rest = code.subString(3, (irr::s32)code.size() - 3);
    irr::s32 stop = findChar(rest, '=');
    irr::s32 inPos = -1;
    if (hasWord(rest, "in", inPos) && (stop < 0 || inPos < stop))
      stop = inPos;
    if (stop >= 0)
      rest = rest.subString(0, stop);
    splitNames(rest, names);
    for (irr::u32 i = 0; i < names.size(); ++i)
      addSymbol(SCRIPT_SYMBOL_LOCAL, names[i], line);
  }

  bool isLocalInScope(const irr::core::stringc &name) const
  {
    for (irr::u32 i = m_blocks.size(); i > 0; --i)
    {
      const irr::core::array<irr::core::stringc> &locals = m_blocks[i - 1].locals;
      for (irr::u32 j = 0; j < locals.size(); ++j)
      {
        if (locals[j] == name)
          return true;
      }
    }
    return false;
  }

  bool isKnownGlobal(const irr::core::stringc &name) const
  {
    for (irr::u32 i = 0; i < m_globals.size(); ++i)
    {
      if (m_globals[i] == name)
        return true;
    }
    return false;
  }

  void addGlobalName(const irr::core::stringc &name)
  {
    if (!isKnownGlobal(name))
      m_globals.push_back(name);
  }

  void declareLocal(const irr::core::stringc &name)
  {
    m_blocks[m_blocks.size() - 1].locals.push_back(name);
  }

  int pushBlock(bool isFunction)
  {
    m_blocks.push_back(Block(isFunction));
    return (int)m_blocks.size() - 1;
  }

  void scanParameters(const irr::core::stringc &code, irr::u32 pos, int line, int block)
  {
    irr::s32 open = -1;
    for (irr::u32 i = pos; i < code.size(); ++i)
    {
      if (code[i] == '(')
      {
        open = (irr::s32)i;
        break;
      }
    }
    if (open < 0)
      return;
    irr::core::stringc name;
    for (irr::u32 i = (irr::u32)open + 1; i < code.size(); ++i)
    {
      char c = code[i];
      if (c != ')' && c != ',')
      {
        name.append(c);
        continue;
      }
      addParameter(name, line, block);
      name = "";
      if (c == ')')
        return;
    }
    m_pendingParam = true;
    m_pendingParamName = name;
    m_pendingParamBlock = block;
  }

  void continueParameters(const irr::core::stringc &code, int line)
  {
    irr::core::stringc name = m_pendingParamName;
    for (irr::u32 i = 0; i < code.size(); ++i)
    {
      char c = code[i];
      if (c != ')' && c != ',')
      {
        name.append(c);
        continue;
      }
      addParameter(name, line, m_pendingParamBlock);
      name = "";
      if (c == ')')
      {
        m_pendingParam = false;
        m_pendingParamName = "";
        return;
      }
    }
    m_pendingParamName = name;
  }

  void addParameter(irr::core::stringc name, int line, int block)
  {
    trimString(name);
    if (name == "..." || !isName(name))
      return;
    addSymbol(SCRIPT_SYMBOL_LOCAL, name, line);
    if (block >= 0 && block < (int)m_blocks.size())
      m_blocks[(irr::u32)block].locals.push_back(name);
  }

  void countBlocks(const irr::core::stringc &code, int line,
                   const irr::core::array<irr::core::stringc> &loopNames)
  {
    int expectingDo = 0;
    irr::u32 i = 0;
    while (i < code.size())
    {
      if (!isNameChar(code[i]))
      {
        ++i;
        continue;
      }
      irr::u32 start = i;
      while (i < code.size() && isNameChar(code[i]))
        ++i;
      irr::core::stringc token = code.subString(start, (irr::s32)(i - start));
      if (token == "function")
      {
        const int block = pushBlock(true);
        scanParameters(code, i, line, block);
      }
      else if (token == "for" || token == "while")
      {
        const int block = pushBlock(false);
        if (token == "for")
        {
          for (irr::u32 j = 0; j < loopNames.size(); ++j)
            m_blocks[(irr::u32)block].locals.push_back(loopNames[j]);
        }
        ++expectingDo;
      }
      else if (token == "do")
      {
        if (expectingDo > 0)
          --expectingDo;
        else
          pushBlock(false);
      }
      else if (token == "if" || token == "repeat")
      {
        pushBlock(false);
      }
      else if (token == "end" || token == "until")
      {
        if (m_blocks.size() > 1)
          m_blocks.erase(m_blocks.size() - 1);
      }
    }
  }
};

} // namespace

void scanLuaSymbols(const irr::core::stringc &text, irr::core::array<ScriptSymbol> &symbols)
{
  Scanner scanner(symbols);
  irr::core::stringc line;
  int lineNumber = 1;
  for (irr::u32 i = 0; i <= text.size(); ++i)
  {
    char c = i < text.size() ? text[i] : '\n';
    if (c == '\n')
    {
      if (line.size() > 0 && line[line.size() - 1] == '\r')
        line = line.subString(0, (irr::s32)line.size() - 1);
      scanner.scanLine(line, lineNumber);
      line = "";
      ++lineNumber;
    }
    else
    {
      line.append(c);
    }
  }
}

} // namespace editor
