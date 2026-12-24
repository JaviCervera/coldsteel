#include "lua_highlighter.h"

#include <cstring>

namespace editor
{

LuaTokenSpan::LuaTokenSpan()
    : start(0), end(0), type(LUA_TOKEN_PLAIN)
{
}

LuaTokenSpan::LuaTokenSpan(int start, int end, LuaTokenType type)
    : start(start), end(end), type(type)
{
}

LuaHighlighter::LuaHighlighter()
    : m_lines(), m_empty()
{
}

namespace
{

enum LexState
{
  LEX_NORMAL,
  LEX_SHORT_SINGLE,
  LEX_SHORT_DOUBLE,
  LEX_LONG_STRING,
  LEX_LONG_COMMENT
};

struct LexerState
{
  LexState state;
  int level;

  LexerState() : state(LEX_NORMAL), level(0) {}
};

static bool isDigit(char c)
{
  return c >= '0' && c <= '9';
}

static bool isHexDigit(char c)
{
  return (c >= '0' && c <= '9') ||
         (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

static bool isIdentifierStart(char c)
{
  return (c >= 'a' && c <= 'z') ||
         (c >= 'A' && c <= 'Z') ||
         c == '_';
}

static bool isIdentifierPart(char c)
{
  return isIdentifierStart(c) || isDigit(c);
}

static bool isKeyword(const char *text, int length)
{
  static const char *const keywords[] = {
      "and", "break", "do", "else", "elseif", "end", "false",
      "for", "function", "if", "in", "local", "nil", "not",
      "or", "repeat", "return", "then", "true", "until", "while"};
  const int keywordCount = (int)(sizeof(keywords) / sizeof(keywords[0]));
  for (int i = 0; i < keywordCount; ++i)
  {
    if ((int)strlen(keywords[i]) == length &&
        strncmp(text, keywords[i], (size_t)length) == 0)
      return true;
  }
  return false;
}

static int longBracketOpen(const irr::core::stringc &line, int pos)
{
  int length = (int)line.size();
  if (pos < 0 || pos >= length || line[(irr::u32)pos] != '[')
    return -1;
  int j = pos + 1;
  int level = 0;
  while (j < length && line[(irr::u32)j] == '=')
  {
    ++level;
    ++j;
  }
  if (j < length && line[(irr::u32)j] == '[')
    return level;
  return -1;
}

static int longBracketCloseEnd(const irr::core::stringc &line, int pos, int level)
{
  int length = (int)line.size();
  for (int i = pos; i < length; ++i)
  {
    if (line[(irr::u32)i] != ']')
      continue;
    int j = i + 1;
    int equals = 0;
    while (j < length && equals < level && line[(irr::u32)j] == '=')
    {
      ++equals;
      ++j;
    }
    if (equals == level && j < length && line[(irr::u32)j] == ']')
      return j + 1;
  }
  return -1;
}

static void addSpan(irr::core::array<LuaTokenSpan> &spans, int start, int end,
                    LuaTokenType type)
{
  if (end <= start)
    return;
  if (spans.size() > 0)
  {
    LuaTokenSpan &last = spans.getLast();
    if (last.type == type && last.end == start)
    {
      last.end = end;
      return;
    }
  }
  spans.push_back(LuaTokenSpan(start, end, type));
}

static int scanNumber(const irr::core::stringc &line, int start)
{
  int length = (int)line.size();
  int j = start;
  if (line[(irr::u32)j] == '0' && j + 1 < length &&
      (line[(irr::u32)(j + 1)] == 'x' || line[(irr::u32)(j + 1)] == 'X'))
  {
    j += 2;
    while (j < length && isHexDigit(line[(irr::u32)j]))
      ++j;
    if (j < length && line[(irr::u32)j] == '.' &&
        !(j + 1 < length && line[(irr::u32)(j + 1)] == '.'))
    {
      ++j;
      while (j < length && isHexDigit(line[(irr::u32)j]))
        ++j;
    }
    if (j < length && (line[(irr::u32)j] == 'p' || line[(irr::u32)j] == 'P'))
    {
      int k = j + 1;
      if (k < length && (line[(irr::u32)k] == '+' || line[(irr::u32)k] == '-'))
        ++k;
      int digits = 0;
      while (k < length && isDigit(line[(irr::u32)k]))
      {
        ++k;
        ++digits;
      }
      if (digits > 0)
        j = k;
    }
    return j;
  }

  while (j < length && isDigit(line[(irr::u32)j]))
    ++j;
  if (j < length && line[(irr::u32)j] == '.' &&
      !(j + 1 < length && line[(irr::u32)(j + 1)] == '.'))
  {
    ++j;
    while (j < length && isDigit(line[(irr::u32)j]))
      ++j;
  }
  if (j < length && (line[(irr::u32)j] == 'e' || line[(irr::u32)j] == 'E'))
  {
    int k = j + 1;
    if (k < length && (line[(irr::u32)k] == '+' || line[(irr::u32)k] == '-'))
      ++k;
    int digits = 0;
    while (k < length && isDigit(line[(irr::u32)k]))
    {
      ++k;
      ++digits;
    }
    if (digits > 0)
      j = k;
  }
  return j;
}

static int scanShortString(const irr::core::stringc &line, int start, char quote,
                           bool &escapedLineEnd)
{
  int length = (int)line.size();
  int j = start + 1;
  escapedLineEnd = false;
  while (j < length)
  {
    char c = line[(irr::u32)j];
    if (c == '\\')
    {
      if (j + 1 < length)
      {
        j += 2;
      }
      else
      {
        escapedLineEnd = true;
        j = length;
        break;
      }
    }
    else if (c == quote)
    {
      ++j;
      return j;
    }
    else
    {
      ++j;
    }
  }
  return j;
}

} // namespace

void LuaHighlighter::update(const TextDocument &document)
{
  m_lines.clear();
  LexerState state;
  int lineCount = document.lineCount();
  for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex)
  {
    m_lines.push_back(LuaLineTokens());
    irr::core::array<LuaTokenSpan> &spans = m_lines.getLast().spans;
    const irr::core::stringc &line = document.line(lineIndex);
    int length = (int)line.size();

    if (lineIndex == 0 && length > 0 && line[0] == '#')
    {
      addSpan(spans, 0, length, LUA_TOKEN_COMMENT);
      continue;
    }

    int i = 0;
    if (state.state == LEX_LONG_STRING || state.state == LEX_LONG_COMMENT)
    {
      LuaTokenType type = state.state == LEX_LONG_STRING ? LUA_TOKEN_STRING : LUA_TOKEN_COMMENT;
      int closeEnd = longBracketCloseEnd(line, 0, state.level);
      if (closeEnd >= 0)
      {
        addSpan(spans, 0, closeEnd, type);
        state.state = LEX_NORMAL;
        state.level = 0;
        i = closeEnd;
      }
      else
      {
        addSpan(spans, 0, length, type);
        continue;
      }
    }
    else if (state.state == LEX_SHORT_SINGLE || state.state == LEX_SHORT_DOUBLE)
    {
      char quote = state.state == LEX_SHORT_SINGLE ? '\'' : '"';
      bool escapedLineEnd = false;
      int end = scanShortString(line, -1, quote, escapedLineEnd);
      addSpan(spans, 0, end, LUA_TOKEN_STRING);
      if (escapedLineEnd)
        continue;
      state.state = LEX_NORMAL;
      i = end;
    }

    while (i < length)
    {
      char c = line[(irr::u32)i];
      if (c == '-' && i + 1 < length && line[(irr::u32)(i + 1)] == '-')
      {
        int level = longBracketOpen(line, i + 2);
        if (level >= 0)
        {
          int bodyStart = i + 4 + level;
          int closeEnd = longBracketCloseEnd(line, bodyStart, level);
          if (closeEnd >= 0)
          {
            addSpan(spans, i, closeEnd, LUA_TOKEN_COMMENT);
            i = closeEnd;
            continue;
          }
          addSpan(spans, i, length, LUA_TOKEN_COMMENT);
          state.state = LEX_LONG_COMMENT;
          state.level = level;
          break;
        }
        addSpan(spans, i, length, LUA_TOKEN_COMMENT);
        break;
      }

      if (c == '"' || c == '\'')
      {
        bool escapedLineEnd = false;
        int end = scanShortString(line, i, c, escapedLineEnd);
        addSpan(spans, i, end, LUA_TOKEN_STRING);
        if (escapedLineEnd)
        {
          state.state = c == '\'' ? LEX_SHORT_SINGLE : LEX_SHORT_DOUBLE;
          break;
        }
        i = end;
        continue;
      }

      if (isIdentifierStart(c))
      {
        int end = i + 1;
        while (end < length && isIdentifierPart(line[(irr::u32)end]))
          ++end;
        if (isKeyword(line.c_str() + i, end - i))
          addSpan(spans, i, end, LUA_TOKEN_KEYWORD);
        i = end;
        continue;
      }

      if (isDigit(c) || (c == '.' && i + 1 < length && isDigit(line[(irr::u32)(i + 1)])))
      {
        int end = scanNumber(line, i);
        if (end <= i)
          end = i + 1;
        addSpan(spans, i, end, LUA_TOKEN_NUMBER);
        i = end;
        continue;
      }

      if (c == '[')
      {
        int level = longBracketOpen(line, i);
        if (level >= 0)
        {
          int bodyStart = i + 2 + level;
          int closeEnd = longBracketCloseEnd(line, bodyStart, level);
          if (closeEnd >= 0)
          {
            addSpan(spans, i, closeEnd, LUA_TOKEN_STRING);
            i = closeEnd;
            continue;
          }
          addSpan(spans, i, length, LUA_TOKEN_STRING);
          state.state = LEX_LONG_STRING;
          state.level = level;
          break;
        }
      }

      ++i;
    }
  }
}

const irr::core::array<LuaTokenSpan> &LuaHighlighter::spansForLine(int lineIndex) const
{
  if (lineIndex >= 0 && lineIndex < (int)m_lines.size())
    return m_lines[(irr::u32)lineIndex].spans;
  return m_empty;
}

}
