#pragma once

#include "text_document.h"

#include <irrArray.h>

namespace editor
{

enum BasicTokenType
{
  BASIC_TOKEN_PLAIN,
  BASIC_TOKEN_KEYWORD,
  BASIC_TOKEN_STRING,
  BASIC_TOKEN_COMMENT,
  BASIC_TOKEN_NUMBER,
  BASIC_TOKEN_TAG,
  BASIC_TOKEN_SEPARATOR,
  BASIC_TOKEN_FIELD
};

struct BasicTokenSpan
{
  int start;
  int end;
  BasicTokenType type;

  BasicTokenSpan();
  BasicTokenSpan(int start, int end, BasicTokenType type);
};

struct BasicLineTokens
{
  irr::core::array<BasicTokenSpan> spans;
};

class BasicHighlighter
{
public:
  BasicHighlighter();

  void update(const TextDocument &document);
  const irr::core::array<BasicTokenSpan> &spansForLine(int lineIndex) const;

private:
  irr::core::array<BasicLineTokens> m_lines;
  irr::core::array<BasicTokenSpan> m_empty;
};

}
