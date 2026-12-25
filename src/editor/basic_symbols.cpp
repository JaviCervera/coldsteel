#include "basic_symbols.h"

#include <ctype.h>
#include <stdio.h>

#include "file_utils.h"

namespace editor
{

ScriptSymbol::ScriptSymbol()
    : kind(SCRIPT_SYMBOL_LOCAL), name(), line(0)
{
}

ScriptSymbol::ScriptSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line)
    : kind(kind), name(name), line(line)
{
}

ProjectSymbol::ProjectSymbol()
    : kind(SCRIPT_SYMBOL_LOCAL), name(), file(), line(0), tabIndex(0)
{
}

ProjectSymbol::ProjectSymbol(ScriptSymbolKind kind, const irr::core::stringc &name,
                             const irr::core::stringc &file, int line, int tabIndex)
    : kind(kind), name(name), file(file), line(line), tabIndex(tabIndex)
{
}

namespace
{

bool isNameStart(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isNameChar(char c)
{
  return isNameStart(c) || (c >= '0' && c <= '9') || c == '_';
}

bool equalsIgnoreCase(const irr::core::stringc &a, const char *b)
{
  irr::u32 i = 0;
  for (; i < a.size() && b[i]; ++i)
  {
    char x = a[i];
    char y = b[i];
    if (x >= 'A' && x <= 'Z')
      x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z')
      y = (char)(y - 'A' + 'a');
    if (x != y)
      return false;
  }
  return i == a.size() && b[i] == 0;
}

void trim(irr::core::stringc &text)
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
      "abs", "after", "and", "before", "case", "const", "data", "default",
      "delete", "dim", "each", "else", "elseif", "end", "endfunction", "endif",
      "endselect", "endtype", "exit", "false", "field", "first", "float", "for",
      "forever", "function", "global", "gosub", "goto", "handle", "if", "include",
      "insert", "int", "last", "local", "mod", "new", "next", "not", "null",
      "object", "or", "pi", "read", "repeat", "restore", "return", "sar", "select",
      "sgn", "shl", "shr", "step", "str", "then", "to", "true", "type", "until",
      "wend", "while", "xor"};
  for (unsigned int i = 0; i < sizeof(keywords) / sizeof(keywords[0]); ++i)
  {
    if (equalsIgnoreCase(word, keywords[i]))
      return true;
  }
  return false;
}

bool readIdentifier(const irr::core::stringc &text, irr::u32 start,
                    irr::core::stringc &name, irr::u32 &end)
{
  if (start >= text.size() || !isNameStart(text[start]))
    return false;
  end = start + 1;
  while (end < text.size() && isNameChar(text[end]))
    ++end;
  name = text.subString(start, (irr::s32)(end - start));
  return true;
}

irr::core::stringc leadingName(const irr::core::stringc &text)
{
  irr::core::stringc trimmed = text;
  trim(trimmed);
  irr::core::stringc name;
  irr::u32 end = 0;
  if (!readIdentifier(trimmed, 0, name, end))
    return "";
  if (isKeyword(name))
    return "";
  return name;
}

void splitTopLevel(const irr::core::stringc &text, char separator,
                   irr::core::array<irr::core::stringc> &parts)
{
  parts.clear();
  int depth = 0;
  bool inString = false;
  irr::core::stringc current;
  for (irr::u32 i = 0; i < text.size(); ++i)
  {
    char c = text[i];
    if (c == '"')
      inString = !inString;
    if (!inString)
    {
      if (c == '(' || c == '[')
        ++depth;
      else if ((c == ')' || c == ']') && depth > 0)
        --depth;
      else if (c == separator && depth == 0)
      {
        parts.push_back(current);
        current = "";
        continue;
      }
    }
    current.append(c);
  }
  parts.push_back(current);
}

// Removes ' line comments and non-nested /* */ block comments while keeping
// string literals intact. Preserves whether a block comment remains open.
irr::core::stringc stripComments(const irr::core::stringc &line, bool &inBlock)
{
  irr::core::stringc out;
  bool inString = false;
  for (irr::u32 i = 0; i < line.size(); ++i)
  {
    char c = line[i];
    if (inBlock)
    {
      if (c == '*' && i + 1 < line.size() && line[i + 1] == '/')
      {
        inBlock = false;
        ++i;
      }
      else
      {
        out.append(' ');
      }
      continue;
    }
    if (c == '"')
    {
      inString = !inString;
      out.append(c);
      continue;
    }
    if (!inString && c == '\'')
      break;
    if (!inString && c == '/' && i + 1 < line.size() && line[i + 1] == '*')
    {
      inBlock = true;
      out.append(' ');
      out.append(' ');
      ++i;
      continue;
    }
    out.append(c);
  }
  return out;
}

void splitStatements(const irr::core::stringc &line,
                     irr::core::array<irr::core::stringc> &statements)
{
  splitTopLevel(line, ';', statements);
}

class Scanner
{
public:
  Scanner(irr::core::array<ScriptSymbol> &symbols)
      : m_symbols(symbols), m_inBlockComment(false), m_pendingParams(false),
        m_pendingParamName(), m_pendingParamText()
  {
  }

  void scanLine(irr::core::stringc line, int number)
  {
    line = stripComments(line, m_inBlockComment);
    trim(line);
    if (m_pendingParams)
    {
      continuePendingParams(line, number);
      return;
    }
    if (line.size() == 0)
      return;

    irr::core::array<irr::core::stringc> statements;
    splitStatements(line, statements);
    for (irr::u32 i = 0; i < statements.size(); ++i)
    {
      irr::core::stringc stmt = statements[i];
      trim(stmt);
      if (stmt.size() > 0)
        scanStatement(stmt, number);
    }
  }

private:
  irr::core::array<ScriptSymbol> &m_symbols;
  bool m_inBlockComment;
  bool m_pendingParams;
  irr::core::stringc m_pendingParamName;
  irr::core::stringc m_pendingParamText;

  void addSymbol(ScriptSymbolKind kind, const irr::core::stringc &name, int line)
  {
    if (name.size() == 0)
      return;
    for (irr::u32 i = 0; i < m_symbols.size(); ++i)
    {
      if (m_symbols[i].name == name && m_symbols[i].kind == kind)
        return;
    }
    m_symbols.push_back(ScriptSymbol(kind, name, line));
  }

  bool isKnownGlobal(const irr::core::stringc &name) const
  {
    for (irr::u32 i = 0; i < m_symbols.size(); ++i)
    {
      if (m_symbols[i].name == name &&
          (m_symbols[i].kind == SCRIPT_SYMBOL_GLOBAL ||
           m_symbols[i].kind == SCRIPT_SYMBOL_CONST))
        return true;
    }
    return false;
  }

  bool isKnownLocal(const irr::core::stringc &name) const
  {
    for (irr::u32 i = 0; i < m_symbols.size(); ++i)
    {
      if (m_symbols[i].name == name && m_symbols[i].kind == SCRIPT_SYMBOL_LOCAL)
        return true;
    }
    return false;
  }

  void addDeclarationNames(const irr::core::stringc &rest, int line,
                           ScriptSymbolKind kind)
  {
    irr::core::array<irr::core::stringc> items;
    splitTopLevel(rest, ',', items);
    for (irr::u32 i = 0; i < items.size(); ++i)
    {
      irr::core::stringc item = items[i];
      trim(item);
      // Stop at an initializer so parameters/expressions do not leak in.
      irr::s32 equals = -1;
      int depth = 0;
      bool inString = false;
      for (irr::u32 j = 0; j < item.size(); ++j)
      {
        char c = item[j];
        if (c == '"')
          inString = !inString;
        if (inString)
          continue;
        if (c == '(' || c == '[')
          ++depth;
        else if ((c == ')' || c == ']') && depth > 0)
          --depth;
        else if (c == '=' && depth == 0)
        {
          equals = (irr::s32)j;
          break;
        }
      }
      if (equals >= 0)
        item = item.subString(0, (irr::u32)equals);
      trim(item);
      irr::core::stringc name = leadingName(item);
      if (name.size() == 0)
        continue;
      if (kind == SCRIPT_SYMBOL_LOCAL && isKnownGlobal(name))
        continue;
      addSymbol(kind, name, line);
    }
  }

  void parsePendingParams(const irr::core::stringc &params, int line)
  {
    irr::core::array<irr::core::stringc> parts;
    splitTopLevel(params, ',', parts);
    for (irr::u32 i = 0; i < parts.size(); ++i)
    {
      irr::core::stringc item = parts[i];
      trim(item);
      // Remove default value.
      for (irr::u32 j = 0; j < item.size(); ++j)
      {
        if (item[j] == '=')
        {
          item = item.subString(0, j);
          break;
        }
      }
      trim(item);
      irr::core::stringc name;
      irr::u32 end = 0;
      if (readIdentifier(item, 0, name, end) && !isKeyword(name))
        addSymbol(SCRIPT_SYMBOL_LOCAL, name, line);
    }
  }

  void continuePendingParams(const irr::core::stringc &line, int number)
  {
    irr::s32 close = -1;
    for (irr::u32 i = 0; i < line.size(); ++i)
    {
      if (line[i] == ')')
      {
        close = (irr::s32)i;
        break;
      }
    }
    if (close < 0)
    {
      m_pendingParamText.append(" ");
      m_pendingParamText.append(line);
      return;
    }
    m_pendingParamText.append(" ");
    m_pendingParamText.append(line.subString(0, (irr::u32)close));
    parsePendingParams(m_pendingParamText, number);
    m_pendingParams = false;
    m_pendingParamName = "";
    m_pendingParamText = "";
  }

  void parseFunction(const irr::core::stringc &stmt, int line)
  {
    irr::core::stringc rest = stmt.subString(8, (irr::s32)stmt.size() - 8);
    trim(rest);
    irr::core::stringc name;
    irr::u32 end = 0;
    if (!readIdentifier(rest, 0, name, end) || isKeyword(name))
      return;
    addSymbol(SCRIPT_SYMBOL_FUNCTION, name, line);

    irr::s32 open = -1;
    for (irr::u32 i = 0; i < rest.size(); ++i)
    {
      if (rest[i] == '(')
      {
        open = (irr::s32)i;
        break;
      }
    }
    if (open < 0)
      return;
    irr::core::stringc params;
    irr::s32 close = -1;
    for (irr::u32 i = (irr::u32)open + 1; i < rest.size(); ++i)
    {
      if (rest[i] == ')')
      {
        close = (irr::s32)i;
        break;
      }
    }
    if (close < 0)
    {
      params = rest.subString((irr::u32)open + 1, (irr::s32)rest.size() - open - 1);
      m_pendingParams = true;
      m_pendingParamText = params;
      return;
    }
    params = rest.subString((irr::u32)open + 1, close - open - 1);
    parsePendingParams(params, line);
  }

  void scanAssignment(const irr::core::stringc &stmt, int line)
  {
    irr::core::stringc name;
    irr::u32 end = 0;
    if (!readIdentifier(stmt, 0, name, end) || isKeyword(name))
      return;
    irr::u32 i = end;
    while (i < stmt.size() && (stmt[i] == ' ' || stmt[i] == '\t'))
      ++i;
    if (i < stmt.size() && (stmt[i] == ':' || stmt[i] == '#' || stmt[i] == '$' || stmt[i] == '%'))
    {
      ++i;
      if (stmt[i - 1] == ':')
      {
        irr::core::stringc ignored;
        if (!readIdentifier(stmt, i, ignored, i))
          return;
      }
      while (i < stmt.size() && (stmt[i] == ' ' || stmt[i] == '\t'))
        ++i;
    }
    if (i >= stmt.size() || stmt[i] != '=')
      return;
    if (i + 1 < stmt.size() && (stmt[i + 1] == '=' || stmt[i + 1] == '>'))
      return;
    if (isKnownGlobal(name) || isKnownLocal(name))
      return;
    addSymbol(SCRIPT_SYMBOL_LOCAL, name, line);
  }

  void scanStatement(const irr::core::stringc &stmt, int line)
  {
    irr::core::stringc name;
    irr::u32 end = 0;
    if (!readIdentifier(stmt, 0, name, end))
      return;
    irr::core::stringc lower = name;
    lower.make_lower();

    if (lower == "function")
    {
      parseFunction(stmt, line);
      return;
    }
    if (lower == "type")
    {
      irr::core::stringc rest = stmt.subString(end, (irr::s32)stmt.size() - (irr::s32)end);
      trim(rest);
      irr::core::stringc typeName = leadingName(rest);
      if (typeName.size() > 0)
        addSymbol(SCRIPT_SYMBOL_TYPE, typeName, line);
      return;
    }
    if (lower == "local" || lower == "global" || lower == "field" || lower == "const")
    {
      ScriptSymbolKind kind = SCRIPT_SYMBOL_LOCAL;
      if (lower == "global")
        kind = SCRIPT_SYMBOL_GLOBAL;
      else if (lower == "field")
        kind = SCRIPT_SYMBOL_FIELD;
      else if (lower == "const")
        kind = SCRIPT_SYMBOL_CONST;
      irr::core::stringc rest = stmt.subString(end, (irr::s32)stmt.size() - (irr::s32)end);
      addDeclarationNames(rest, line, kind);
      return;
    }
    if (lower == "for")
    {
      irr::core::stringc rest = stmt.subString(end, (irr::s32)stmt.size() - (irr::s32)end);
      trim(rest);
      irr::core::stringc varName;
      irr::u32 varEnd = 0;
      if (readIdentifier(rest, 0, varName, varEnd) && !isKeyword(varName) &&
          !isKnownGlobal(varName))
        addSymbol(SCRIPT_SYMBOL_LOCAL, varName, line);
      return;
    }
    if (lower == "if" || lower == "elseif" || lower == "while" || lower == "until" ||
        lower == "return" || lower == "case" || lower == "select" || lower == "read" ||
        lower == "dim" || lower == "delete" || lower == "insert" || lower == "data" ||
        lower == "restore" || lower == "goto" || lower == "gosub" || lower == "exit" ||
        lower == "next" || lower == "wend" || lower == "endif" || lower == "endfunction" ||
        lower == "endtype" || lower == "endselect" || lower == "else" || lower == "then" ||
        lower == "repeat" || lower == "forever" || lower == "include" || lower == "end")
      return;

    scanAssignment(stmt, line);
  }
};

} // namespace

void scanBasicSymbols(const irr::core::stringc &text, irr::core::array<ScriptSymbol> &symbols)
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

void scanBasicIncludes(const irr::core::stringc &text,
                       irr::core::array<irr::core::stringc> &includes)
{
  bool inBlockComment = false;
  irr::core::stringc line;
  for (irr::u32 i = 0; i <= text.size(); ++i)
  {
    char c = i < text.size() ? text[i] : '\n';
    if (c != '\n')
    {
      line.append(c);
      continue;
    }
    if (line.size() > 0 && line[line.size() - 1] == '\r')
      line = line.subString(0, (irr::s32)line.size() - 1);
    line = stripComments(line, inBlockComment);
    trim(line);
    if (line.size() > 0)
    {
      irr::core::array<irr::core::stringc> statements;
      splitStatements(line, statements);
      for (irr::u32 s = 0; s < statements.size(); ++s)
      {
        irr::core::stringc stmt = statements[s];
        trim(stmt);
        irr::core::stringc keyword;
        irr::u32 end = 0;
        if (!readIdentifier(stmt, 0, keyword, end))
          continue;
        keyword.make_lower();
        if (keyword != "include")
          continue;
        while (end < stmt.size() && (stmt[end] == ' ' || stmt[end] == '\t'))
          ++end;
        if (end >= stmt.size() || stmt[end] != '"')
          continue;
        irr::s32 close = -1;
        for (irr::u32 j = end + 1; j < stmt.size(); ++j)
        {
          if (stmt[j] == '"')
          {
            close = (irr::s32)j;
            break;
          }
        }
        if (close < 0)
          continue;
        includes.push_back(stmt.subString(end + 1, (irr::s32)((irr::u32)close - end - 1)));
      }
    }
    line = "";
  }
}

unsigned int scriptSymbolCategory(ScriptSymbolKind kind)
{
  switch (kind)
  {
  case SCRIPT_SYMBOL_FUNCTION:
    return SCRIPT_SYMBOL_CATEGORY_FUNCTION;
  case SCRIPT_SYMBOL_TYPE:
    return SCRIPT_SYMBOL_CATEGORY_TYPE;
  case SCRIPT_SYMBOL_CONST:
    return SCRIPT_SYMBOL_CATEGORY_CONST;
  case SCRIPT_SYMBOL_FIELD:
  case SCRIPT_SYMBOL_GLOBAL:
  case SCRIPT_SYMBOL_LOCAL:
  default:
    return SCRIPT_SYMBOL_CATEGORY_VAR;
  }
}

bool scriptSymbolMatchesFilter(ScriptSymbolKind kind, unsigned int filterMask)
{
  return (scriptSymbolCategory(kind) & filterMask) != 0;
}

const char *scriptSymbolKindLabel(ScriptSymbolKind kind)
{
  switch (kind)
  {
  case SCRIPT_SYMBOL_FUNCTION:
    return "Function";
  case SCRIPT_SYMBOL_TYPE:
    return "Type";
  case SCRIPT_SYMBOL_CONST:
    return "Constant";
  case SCRIPT_SYMBOL_FIELD:
    return "Field";
  case SCRIPT_SYMBOL_GLOBAL:
    return "Global";
  case SCRIPT_SYMBOL_LOCAL:
  default:
    return "Local";
  }
}

void appendProjectSymbols(const irr::core::stringc &file, const irr::core::stringc &text,
                          int tabIndex, irr::core::array<ProjectSymbol> &symbols)
{
  irr::core::array<ScriptSymbol> scanned;
  scanBasicSymbols(text, scanned);
  for (irr::u32 i = 0; i < scanned.size(); ++i)
  {
    symbols.push_back(ProjectSymbol(scanned[i].kind, scanned[i].name, file,
                                    scanned[i].line, tabIndex));
  }
}

namespace
{

int compareProjectSymbolText(const irr::core::stringc &a, const irr::core::stringc &b)
{
  const irr::u32 count = a.size() < b.size() ? a.size() : b.size();
  for (irr::u32 i = 0; i < count; ++i)
  {
    const int ca = tolower((unsigned char)a[i]);
    const int cb = tolower((unsigned char)b[i]);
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

int compareProjectSymbols(const ProjectSymbol &a, const ProjectSymbol &b)
{
  int result = compareProjectSymbolText(a.name, b.name);
  if (result != 0)
    return result;
  if (a.kind != b.kind)
    return (int)a.kind < (int)b.kind ? -1 : 1;
  result = compareProjectSymbolText(a.file, b.file);
  if (result != 0)
    return result;
  if (a.line != b.line)
    return a.line < b.line ? -1 : 1;
  if (a.tabIndex != b.tabIndex)
    return a.tabIndex < b.tabIndex ? -1 : 1;
  return 0;
}

} // namespace

void filterAndSortProjectSymbols(const irr::core::array<ProjectSymbol> &source,
                                 unsigned int filterMask,
                                 irr::core::array<ProjectSymbol> &result)
{
  result.clear();
  for (irr::u32 i = 0; i < source.size(); ++i)
  {
    if (scriptSymbolMatchesFilter(source[i].kind, filterMask))
      result.push_back(source[i]);
  }
  // Insertion sort keeps the list stable for equal keys and is plenty fast for
  // the number of symbols typically found in an editor project.
  for (irr::u32 i = 1; i < result.size(); ++i)
  {
    ProjectSymbol item = result[i];
    irr::u32 j = i;
    while (j > 0 && compareProjectSymbols(item, result[j - 1]) < 0)
    {
      result[j] = result[j - 1];
      --j;
    }
    result[j] = item;
  }
}

irr::core::stringc formatProjectSymbol(const ProjectSymbol &symbol)
{
  irr::core::stringc displayFile;
  if (symbol.file.size() > 0)
    displayFile = fileNamePart(symbol.file.c_str());
  else
    displayFile = "<untitled>";
  char lineText[32];
  sprintf(lineText, "%d", symbol.line);
  irr::core::stringc result(symbol.name);
  result += " (";
  result += scriptSymbolKindLabel(symbol.kind);
  result += ") - ";
  result += displayFile;
  result += ":";
  result += lineText;
  return result;
}

} // namespace editor
