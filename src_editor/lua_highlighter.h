#pragma once

#include "text_document.h"

#include <irrArray.h>

namespace editor
{

enum LuaTokenType
{
  LUA_TOKEN_PLAIN,
  LUA_TOKEN_KEYWORD,
  LUA_TOKEN_STRING,
  LUA_TOKEN_COMMENT,
  LUA_TOKEN_NUMBER
};

struct LuaTokenSpan
{
  int start;
  int end;
  LuaTokenType type;

  LuaTokenSpan();
  LuaTokenSpan(int start, int end, LuaTokenType type);
};

struct LuaLineTokens
{
  irr::core::array<LuaTokenSpan> spans;
};

class LuaHighlighter
{
public:
  LuaHighlighter();

  void update(const TextDocument &document);
  const irr::core::array<LuaTokenSpan> &spansForLine(int lineIndex) const;

private:
  irr::core::array<LuaLineTokens> m_lines;
  irr::core::array<LuaTokenSpan> m_empty;
};

}
