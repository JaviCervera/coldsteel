#include "text_document.h"

#include <cstring>

namespace editor
{

TextPosition::TextPosition()
    : line(0), column(0)
{
}

TextPosition::TextPosition(int line, int column)
    : line(line), column(column)
{
}

bool operator==(const TextPosition &a, const TextPosition &b)
{
  return a.line == b.line && a.column == b.column;
}

bool operator!=(const TextPosition &a, const TextPosition &b)
{
  return !(a == b);
}

bool operator<(const TextPosition &a, const TextPosition &b)
{
  if (a.line != b.line)
    return a.line < b.line;
  return a.column < b.column;
}

bool operator<=(const TextPosition &a, const TextPosition &b)
{
  return !(b < a);
}

TextDocument::TextDocument()
    : m_lineEnding(LINE_ENDING_LF), m_revision(0)
{
  m_lines.push_back(irr::core::stringc());
}

void TextDocument::clear()
{
  m_lines.clear();
  m_lines.push_back(irr::core::stringc());
  m_lineEnding = LINE_ENDING_LF;
  touch();
}

void TextDocument::loadText(const char *text, int length)
{
  if (!text)
  {
    clear();
    return;
  }
  if (length < 0)
    length = (int)strlen(text);

  m_lines.clear();
  m_lineEnding = LINE_ENDING_LF;
  bool endingDetected = false;
  irr::core::stringc current;

  for (int i = 0; i < length; ++i)
  {
    char c = text[i];
    if (c == '\r' || c == '\n')
    {
      if (!endingDetected)
      {
        if (c == '\r')
          m_lineEnding = (i + 1 < length && text[i + 1] == '\n') ? LINE_ENDING_CRLF : LINE_ENDING_CR;
        else
          m_lineEnding = LINE_ENDING_LF;
        endingDetected = true;
      }
      m_lines.push_back(current);
      current = "";
      if (c == '\r' && i + 1 < length && text[i + 1] == '\n')
        ++i;
    }
    else
    {
      current.append(c);
    }
  }
  m_lines.push_back(current);
  touch();
}

irr::core::stringc TextDocument::getText() const
{
  irr::core::stringc result;
  appendText(result);
  return result;
}

void TextDocument::appendText(irr::core::stringc &out) const
{
  const char *ending = lineEndingText();
  for (irr::u32 i = 0; i < m_lines.size(); ++i)
  {
    if (i > 0)
      out.append(ending);
    out.append(m_lines[i]);
  }
}

LineEnding TextDocument::lineEnding() const
{
  return m_lineEnding;
}

const char *TextDocument::lineEndingText() const
{
  switch (m_lineEnding)
  {
  case LINE_ENDING_CRLF:
    return "\r\n";
  case LINE_ENDING_CR:
    return "\r";
  default:
    return "\n";
  }
}

void TextDocument::setLineEnding(LineEnding ending)
{
  if (m_lineEnding != ending)
  {
    m_lineEnding = ending;
    touch();
  }
}

int TextDocument::lineCount() const
{
  return (int)m_lines.size();
}

int TextDocument::lineLength(int lineIndex) const
{
  if (lineIndex < 0 || lineIndex >= (int)m_lines.size())
    return 0;
  return (int)m_lines[(irr::u32)lineIndex].size();
}

const irr::core::stringc &TextDocument::line(int lineIndex) const
{
  return m_lines[(irr::u32)lineIndex];
}

const char *TextDocument::lineCStr(int lineIndex) const
{
  return m_lines[(irr::u32)lineIndex].c_str();
}

TextPosition TextDocument::endPosition() const
{
  int last = (int)m_lines.size() - 1;
  return TextPosition(last, lineLength(last));
}

TextPosition TextDocument::clamp(const TextPosition &pos) const
{
  if (pos.line < 0)
    return TextPosition(0, 0);
  int last = (int)m_lines.size() - 1;
  if (pos.line > last)
    return endPosition();
  int column = pos.column;
  if (column < 0)
    column = 0;
  int len = lineLength(pos.line);
  if (column > len)
    column = len;
  return TextPosition(pos.line, column);
}

bool TextDocument::isValid(const TextPosition &pos) const
{
  return pos.line >= 0 && pos.line < (int)m_lines.size() &&
         pos.column >= 0 && pos.column <= lineLength(pos.line);
}

TextPosition TextDocument::insert(const TextPosition &position, const char *text, int length)
{
  TextPosition pos = clamp(position);
  if (!text)
    return pos;
  if (length < 0)
    length = (int)strlen(text);
  if (length == 0)
    return pos;

  irr::core::array<irr::core::stringc> parts;
  parts.push_back(irr::core::stringc());
  for (int i = 0; i < length; ++i)
  {
    char c = text[i];
    if (c == '\r' || c == '\n')
    {
      parts.push_back(irr::core::stringc());
      if (c == '\r' && i + 1 < length && text[i + 1] == '\n')
        ++i;
    }
    else
    {
      parts.getLast().append(c);
    }
  }

  const irr::core::stringc &oldLine = m_lines[(irr::u32)pos.line];
  irr::core::stringc prefix;
  for (int i = 0; i < pos.column; ++i)
    prefix.append(oldLine[(irr::u32)i]);
  irr::core::stringc suffix;
  for (irr::u32 i = (irr::u32)pos.column; i < oldLine.size(); ++i)
    suffix.append(oldLine[i]);

  if (parts.size() == 1)
  {
    irr::core::stringc merged = prefix;
    merged.append(parts[0]);
    merged.append(suffix);
    m_lines[(irr::u32)pos.line] = merged;
    touch();
    return TextPosition(pos.line, pos.column + (int)parts[0].size());
  }

  irr::core::stringc first = prefix;
  first.append(parts[0]);
  m_lines[(irr::u32)pos.line] = first;

  for (irr::u32 i = 1; i + 1 < parts.size(); ++i)
    m_lines.insert(parts[i], (irr::u32)pos.line + i);

  irr::core::stringc last = parts[parts.size() - 1];
  last.append(suffix);
  m_lines.insert(last, (irr::u32)pos.line + parts.size() - 1);
  touch();
  return TextPosition(pos.line + (int)parts.size() - 1, (int)parts[parts.size() - 1].size());
}

void TextDocument::erase(const TextPosition &startPosition, const TextPosition &endPosition)
{
  TextPosition start = clamp(startPosition);
  TextPosition end = clamp(endPosition);
  if (end < start)
  {
    TextPosition tmp = start;
    start = end;
    end = tmp;
  }
  if (start == end)
    return;

  if (start.line == end.line)
  {
    const irr::core::stringc &oldLine = m_lines[(irr::u32)start.line];
    irr::core::stringc merged;
    for (int i = 0; i < start.column; ++i)
      merged.append(oldLine[(irr::u32)i]);
    for (irr::u32 i = (irr::u32)end.column; i < oldLine.size(); ++i)
      merged.append(oldLine[i]);
    m_lines[(irr::u32)start.line] = merged;
    touch();
    return;
  }

  const irr::core::stringc &startLine = m_lines[(irr::u32)start.line];
  const irr::core::stringc &endLine = m_lines[(irr::u32)end.line];
  irr::core::stringc merged;
  for (int i = 0; i < start.column; ++i)
    merged.append(startLine[(irr::u32)i]);
  for (irr::u32 i = (irr::u32)end.column; i < endLine.size(); ++i)
    merged.append(endLine[i]);
  m_lines[(irr::u32)start.line] = merged;
  m_lines.erase((irr::u32)start.line + 1, (irr::s32)(end.line - start.line));
  touch();
}

irr::core::stringc TextDocument::textInRange(const TextPosition &startPosition, const TextPosition &endPosition) const
{
  TextPosition start = clamp(startPosition);
  TextPosition end = clamp(endPosition);
  if (end < start)
  {
    TextPosition tmp = start;
    start = end;
    end = tmp;
  }

  irr::core::stringc result;
  if (start == end)
    return result;

  const irr::core::stringc &startLine = m_lines[(irr::u32)start.line];
  if (start.line == end.line)
  {
    for (irr::u32 i = (irr::u32)start.column; i < (irr::u32)end.column; ++i)
      result.append(startLine[i]);
    return result;
  }

  for (irr::u32 i = (irr::u32)start.column; i < startLine.size(); ++i)
    result.append(startLine[i]);
  for (int lineIndex = start.line + 1; lineIndex < end.line; ++lineIndex)
  {
    result.append('\n');
    result.append(m_lines[(irr::u32)lineIndex]);
  }
  result.append('\n');
  const irr::core::stringc &endLine = m_lines[(irr::u32)end.line];
  for (int i = 0; i < end.column; ++i)
    result.append(endLine[(irr::u32)i]);
  return result;
}

int TextDocument::visualColumn(int lineIndex, int column, int tabSize) const
{
  if (tabSize < 1)
    tabSize = 1;
  if (lineIndex < 0 || lineIndex >= (int)m_lines.size())
    return 0;
  const irr::core::stringc &text = m_lines[(irr::u32)lineIndex];
  if (column < 0)
    column = 0;
  if (column > (int)text.size())
    column = (int)text.size();
  int visual = 0;
  for (int i = 0; i < column; ++i)
  {
    if (text[(irr::u32)i] == '\t')
      visual += tabSize - (visual % tabSize);
    else
      ++visual;
  }
  return visual;
}

int TextDocument::columnAtVisualColumn(int lineIndex, int targetVisualColumn, int tabSize) const
{
  if (tabSize < 1)
    tabSize = 1;
  if (lineIndex < 0 || lineIndex >= (int)m_lines.size())
    return 0;
  if (targetVisualColumn <= 0)
    return 0;
  const irr::core::stringc &text = m_lines[(irr::u32)lineIndex];
  int visual = 0;
  for (irr::u32 i = 0; i < text.size(); ++i)
  {
    int nextVisual = visual + 1;
    if (text[i] == '\t')
      nextVisual = visual + tabSize - (visual % tabSize);
    if (targetVisualColumn < nextVisual)
      return (int)i;
    visual = nextVisual;
  }
  return (int)text.size();
}

int TextDocument::maxVisualColumn(int tabSize) const
{
  int result = 0;
  for (irr::u32 i = 0; i < m_lines.size(); ++i)
  {
    int visual = visualColumn((int)i, (int)m_lines[i].size(), tabSize);
    if (visual > result)
      result = visual;
  }
  return result;
}

unsigned int TextDocument::revision() const
{
  return m_revision;
}

void TextDocument::touch()
{
  ++m_revision;
}

}
