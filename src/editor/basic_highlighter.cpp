#include "basic_highlighter.h"

#include <cstring>

namespace editor
{

BasicTokenSpan::BasicTokenSpan()
    : start(0), end(0), type(BASIC_TOKEN_PLAIN)
{
}

BasicTokenSpan::BasicTokenSpan(int start, int end, BasicTokenType type)
    : start(start), end(end), type(type)
{
}

BasicHighlighter::BasicHighlighter()
    : m_lines(), m_empty()
{
}

namespace
{

bool isDigit(char c)
{
  return c >= '0' && c <= '9';
}

bool isHexDigit(char c)
{
  return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool isIdentifierStart(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isIdentifierPart(char c)
{
  return isIdentifierStart(c) || isDigit(c) || c == '_';
}

bool equalsIgnoreCase(const char *text, int length, const char *other)
{
  int i = 0;
  for (; i < length; ++i)
  {
    char a = text[i];
    char b = other[i];
    if (b == 0)
      return false;
    if (a >= 'A' && a <= 'Z')
      a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z')
      b = (char)(b - 'A' + 'a');
    if (a != b)
      return false;
  }
  return other[i] == 0;
}

bool isKeyword(const char *text, int length)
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
  const int count = (int)(sizeof(keywords) / sizeof(keywords[0]));
  for (int i = 0; i < count; ++i)
  {
    if (equalsIgnoreCase(text, length, keywords[i]))
      return true;
  }
  return false;
}

void addSpan(irr::core::array<BasicTokenSpan> &spans, int start, int end,
             BasicTokenType type)
{
  if (end <= start)
    return;
  if (spans.size() > 0)
  {
    BasicTokenSpan &last = spans.getLast();
    if (last.type == type && last.end == start)
    {
      last.end = end;
      return;
    }
  }
  spans.push_back(BasicTokenSpan(start, end, type));
}

int scanNumber(const irr::core::stringc &line, int start)
{
  int length = (int)line.size();
  int j = start;

  if (line[(irr::u32)j] == '$' || line[(irr::u32)j] == '%')
  {
    j++;
    while (j < length &&
           (line[(irr::u32)j] == '0' || line[(irr::u32)j] == '1' ||
            (line[(irr::u32)start] == '$' && isHexDigit(line[(irr::u32)j]))))
      ++j;
    return j;
  }
  if (line[(irr::u32)j] == '0' && j + 1 < length &&
      (line[(irr::u32)(j + 1)] == 'x' || line[(irr::u32)(j + 1)] == 'X'))
  {
    j += 2;
    while (j < length && isHexDigit(line[(irr::u32)j]))
      ++j;
    return j;
  }
  if (line[(irr::u32)j] == '0' && j + 1 < length &&
      (line[(irr::u32)(j + 1)] == 'b' || line[(irr::u32)(j + 1)] == 'B'))
  {
    j += 2;
    while (j < length && (line[(irr::u32)j] == '0' || line[(irr::u32)j] == '1'))
      ++j;
    return j;
  }
  while (j < length && isDigit(line[(irr::u32)j]))
    ++j;
  if (j < length && line[(irr::u32)j] == '.')
  {
    ++j;
    while (j < length && isDigit(line[(irr::u32)j]))
      ++j;
  }
  return j;
}

} // namespace

void BasicHighlighter::update(const TextDocument &document)
{
  m_lines.clear();
  bool inBlockComment = false;
  int lineCount = document.lineCount();
  for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex)
  {
    m_lines.push_back(BasicLineTokens());
    irr::core::array<BasicTokenSpan> &spans = m_lines.getLast().spans;
    const irr::core::stringc &line = document.line(lineIndex);
    int length = (int)line.size();
    int i = 0;

    if (inBlockComment)
    {
      int close = -1;
      for (int j = 0; j + 1 < length; ++j)
      {
        if (line[(irr::u32)j] == '*' && line[(irr::u32)(j + 1)] == '/')
        {
          close = j;
          break;
        }
      }
      if (close < 0)
      {
        addSpan(spans, 0, length, BASIC_TOKEN_COMMENT);
        continue;
      }
      addSpan(spans, 0, close + 2, BASIC_TOKEN_COMMENT);
      inBlockComment = false;
      i = close + 2;
    }

    while (i < length)
    {
      char c = line[(irr::u32)i];

      if (c == '\'')
      {
        addSpan(spans, i, length, BASIC_TOKEN_COMMENT);
        break;
      }
      if (c == '/' && i + 1 < length && line[(irr::u32)(i + 1)] == '*')
      {
        int close = -1;
        for (int j = i + 2; j + 1 < length; ++j)
        {
          if (line[(irr::u32)j] == '*' && line[(irr::u32)(j + 1)] == '/')
          {
            close = j;
            break;
          }
        }
        if (close >= 0)
        {
          addSpan(spans, i, close + 2, BASIC_TOKEN_COMMENT);
          i = close + 2;
          continue;
        }
        addSpan(spans, i, length, BASIC_TOKEN_COMMENT);
        inBlockComment = true;
        break;
      }
      if (c == '"')
      {
        int j = i + 1;
        while (j < length && line[(irr::u32)j] != '"')
          ++j;
        if (j < length)
          ++j;
        addSpan(spans, i, j, BASIC_TOKEN_STRING);
        i = j;
        continue;
      }
      if (c == ';')
      {
        addSpan(spans, i, i + 1, BASIC_TOKEN_SEPARATOR);
        ++i;
        continue;
      }
      if (c == ':' && i + 1 < length && isIdentifierStart(line[(irr::u32)(i + 1)]))
      {
        int j = i + 2;
        while (j < length && isIdentifierPart(line[(irr::u32)j]))
          ++j;
        addSpan(spans, i, j, BASIC_TOKEN_TAG);
        i = j;
        continue;
      }
      if (c == '#' || c == '$' || c == '%')
      {
        if (c == '$' && i + 1 < length && isHexDigit(line[(irr::u32)(i + 1)]))
        {
          int end = scanNumber(line, i);
          addSpan(spans, i, end, BASIC_TOKEN_NUMBER);
          i = end;
          continue;
        }
        if (c == '%' && i + 1 < length &&
            (line[(irr::u32)(i + 1)] == '0' || line[(irr::u32)(i + 1)] == '1'))
        {
          int end = scanNumber(line, i);
          addSpan(spans, i, end, BASIC_TOKEN_NUMBER);
          i = end;
          continue;
        }
        addSpan(spans, i, i + 1, BASIC_TOKEN_TAG);
        ++i;
        continue;
      }
      if (c == '.')
      {
        if (i + 1 < length && isDigit(line[(irr::u32)(i + 1)]))
        {
          int end = scanNumber(line, i);
          addSpan(spans, i, end, BASIC_TOKEN_NUMBER);
          i = end;
          continue;
        }
        addSpan(spans, i, i + 1, BASIC_TOKEN_FIELD);
        ++i;
        continue;
      }
      if (isIdentifierStart(c))
      {
        int end = i + 1;
        while (end < length && isIdentifierPart(line[(irr::u32)end]))
          ++end;
        if (isKeyword(line.c_str() + i, end - i))
          addSpan(spans, i, end, BASIC_TOKEN_KEYWORD);
        i = end;
        continue;
      }
      if (isDigit(c))
      {
        int end = scanNumber(line, i);
        if (end <= i)
          end = i + 1;
        addSpan(spans, i, end, BASIC_TOKEN_NUMBER);
        i = end;
        continue;
      }
      ++i;
    }
  }
}

const irr::core::array<BasicTokenSpan> &BasicHighlighter::spansForLine(int lineIndex) const
{
  if (lineIndex >= 0 && lineIndex < (int)m_lines.size())
    return m_lines[(irr::u32)lineIndex].spans;
  return m_empty;
}

}
