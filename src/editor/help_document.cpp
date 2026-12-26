#include "help_document.h"

namespace editor
{

HelpSpan::HelpSpan()
    : start(0), end(0), style(HELP_STYLE_NORMAL)
{
}

HelpSpan::HelpSpan(int start, int end, HelpStyle style)
    : start(start), end(end), style(style)
{
}

HelpLink::HelpLink()
    : line(0), start(0), end(0), target()
{
}

HelpLink::HelpLink(int line, int start, int end, const irr::core::stringc &target)
    : line(line), start(start), end(end), target(target)
{
}

HelpLine::HelpLine()
    : text(), spans(), noWrap(false)
{
}

HelpDocument::HelpDocument()
    : m_lines(), m_emptyLine(), m_links()
{
}

HelpSymbol::HelpSymbol()
    : name(), signature(), page()
{
}

HelpSymbol::HelpSymbol(const irr::core::stringc &name, const irr::core::stringc &signature,
                       const irr::core::stringc &page)
    : name(name), signature(signature), page(page)
{
}

HelpSymbolTable::HelpSymbolTable()
    : m_symbols()
{
}

namespace
{

void addSpan(irr::core::array<HelpSpan> &spans, int start, int end, HelpStyle style)
{
  if (end <= start)
    return;
  if (spans.size() > 0)
  {
    HelpSpan &last = spans.getLast();
    if (last.style == style && last.end == start)
    {
      last.end = end;
      return;
    }
  }
  spans.push_back(HelpSpan(start, end, style));
}

int findChar(const irr::core::stringc &text, char target, int start)
{
  int length = (int)text.size();
  for (int i = start; i < length; ++i)
  {
    if (text[(irr::u32)i] == target)
      return i;
  }
  return -1;
}

bool isIdentifierChar(char c)
{
  return (c >= 'a' && c <= 'z') ||
         (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') ||
         c == '_';
}

bool isFenceLine(const irr::core::stringc &line)
{
  int start = 0;
  int end = (int)line.size();
  while (start < end && (line[(irr::u32)start] == ' ' || line[(irr::u32)start] == '\t'))
    ++start;
  while (end > start && (line[(irr::u32)(end - 1)] == ' ' || line[(irr::u32)(end - 1)] == '\t'))
    --end;
  return end - start == 3 &&
         line[(irr::u32)start] == '`' &&
         line[(irr::u32)(start + 1)] == '`' &&
         line[(irr::u32)(start + 2)] == '`';
}

void parseInline(const irr::core::stringc &raw, int start, int lineIndex,
                 HelpLine &out, irr::core::array<HelpLink> &links)
{
  int length = (int)raw.size();
  int i = start;
  while (i < length)
  {
    char c = raw[(irr::u32)i];
    if (c == '`')
    {
      int close = findChar(raw, '`', i + 1);
      if (close >= 0)
      {
        int spanStart = (int)out.text.size();
        for (int j = i + 1; j < close; ++j)
          out.text.append(raw[(irr::u32)j]);
        int spanEnd = (int)out.text.size();
        addSpan(out.spans, spanStart, spanEnd, HELP_STYLE_CODE);
        i = close + 1;
        continue;
      }
    }
    else if (c == '[')
    {
      int closeBracket = findChar(raw, ']', i + 1);
      if (closeBracket >= 0 && closeBracket + 1 < length &&
          raw[(irr::u32)(closeBracket + 1)] == '(')
      {
        int closeParen = findChar(raw, ')', closeBracket + 2);
        if (closeParen >= 0)
        {
          int displayStart = i + 1;
          int displayLength = closeBracket - displayStart;
          int targetStart = closeBracket + 2;
          int targetLength = closeParen - targetStart;
          int spanStart = (int)out.text.size();
          for (int j = displayStart; j < displayStart + displayLength; ++j)
            out.text.append(raw[(irr::u32)j]);
          int spanEnd = (int)out.text.size();
          if (spanEnd > spanStart)
            out.spans.push_back(HelpSpan(spanStart, spanEnd, HELP_STYLE_LINK));
          irr::core::stringc target = raw.subString((irr::u32)targetStart, targetLength);
          links.push_back(HelpLink(lineIndex, spanStart, spanEnd, target));
          i = closeParen + 1;
          continue;
        }
      }
    }
    out.text.append(c);
    ++i;
  }
}

} // namespace

void HelpDocument::parse(const irr::core::stringc &source)
{
  m_lines.clear();
  m_links.clear();

  irr::core::array<irr::core::stringc> rawLines;
  irr::core::stringc current;
  int sourceLength = (int)source.size();
  for (int i = 0; i < sourceLength; ++i)
  {
    char c = source[(irr::u32)i];
    if (c == '\r' || c == '\n')
    {
      rawLines.push_back(current);
      current = "";
      if (c == '\r' && i + 1 < sourceLength && source[(irr::u32)(i + 1)] == '\n')
        ++i;
    }
    else
    {
      current.append(c);
    }
  }
  rawLines.push_back(current);

  bool inCode = false;
  for (irr::u32 lineIndex = 0; lineIndex < rawLines.size(); ++lineIndex)
  {
    const irr::core::stringc &raw = rawLines[lineIndex];
    if (isFenceLine(raw))
    {
      inCode = !inCode;
      continue;
    }

    HelpLine out;
    int headingLevel = 0;
    if (inCode)
    {
      out.text = raw;
      addSpan(out.spans, 0, (int)raw.size(), HELP_STYLE_CODE);
      out.noWrap = true;
    }
    else
    {
      int contentStart = 0;
      if (raw.size() >= 4 && raw[0] == '#' && raw[1] == '#' && raw[2] == '#' &&
          raw[3] == ' ')
      {
        headingLevel = 3;
        contentStart = 4;
      }
      else if (raw.size() >= 3 && raw[0] == '#' && raw[1] == '#' && raw[2] == ' ')
      {
        headingLevel = 2;
        contentStart = 3;
      }
      else if (raw.size() >= 2 && raw[0] == '#' && raw[1] == ' ')
      {
        headingLevel = 1;
        contentStart = 2;
      }
      parseInline(raw, contentStart, (int)m_lines.size(), out, m_links);
    }
    m_lines.push_back(out);
    if (headingLevel > 0 && out.text.size() > 0)
    {
      HelpLine underline;
      underline.noWrap = true;
      const char marker = headingLevel == 1 ? '=' : (headingLevel == 2 ? '-' : '~');
      for (irr::u32 i = 0; i < out.text.size(); ++i)
        underline.text.append(marker);
      m_lines.push_back(underline);
    }
  }
}

int HelpDocument::lineCount() const
{
  return (int)m_lines.size();
}

const irr::core::stringc &HelpDocument::line(int lineIndex) const
{
  if (lineIndex >= 0 && lineIndex < (int)m_lines.size())
    return m_lines[(irr::u32)lineIndex].text;
  return m_emptyLine.text;
}

const irr::core::array<HelpSpan> &HelpDocument::spansForLine(int lineIndex) const
{
  if (lineIndex >= 0 && lineIndex < (int)m_lines.size())
    return m_lines[(irr::u32)lineIndex].spans;
  return m_emptyLine.spans;
}

bool HelpDocument::lineNoWrap(int lineIndex) const
{
  if (lineIndex >= 0 && lineIndex < (int)m_lines.size())
    return m_lines[(irr::u32)lineIndex].noWrap;
  return false;
}

const irr::core::array<HelpLink> &HelpDocument::links() const
{
  return m_links;
}

int HelpDocument::linkIndexAt(int lineIndex, int column) const
{
  for (irr::u32 i = 0; i < m_links.size(); ++i)
  {
    const HelpLink &link = m_links[i];
    if (link.line == lineIndex && column >= link.start && column < link.end)
      return (int)i;
  }
  return -1;
}

bool HelpDocument::linkAt(int lineIndex, int column, irr::core::stringc &target) const
{
  int index = linkIndexAt(lineIndex, column);
  if (index < 0)
    return false;
  target = m_links[(irr::u32)index].target;
  return true;
}

irr::core::stringc HelpDocument::displayText() const
{
  irr::core::stringc result;
  for (irr::u32 i = 0; i < m_lines.size(); ++i)
  {
    if (i > 0)
      result.append('\n');
    result.append(m_lines[i].text);
  }
  return result;
}

void HelpSymbolTable::parse(const irr::core::stringc &source)
{
  m_symbols.clear();
  irr::core::stringc line;
  int length = (int)source.size();
  int i = 0;
  while (i <= length)
  {
    char c = i < length ? source[(irr::u32)i] : '\n';
    if (c == '\r' || c == '\n' || i == length)
    {
      if (line.size() > 0)
      {
        int firstTab = findChar(line, '\t', 0);
        if (firstTab > 0)
        {
          int secondTab = findChar(line, '\t', firstTab + 1);
          if (secondTab > firstTab + 1)
          {
            irr::core::stringc name = line.subString(0, firstTab);
            irr::core::stringc signature =
                line.subString((irr::u32)(firstTab + 1), secondTab - firstTab - 1);
            irr::core::stringc page =
                line.subString((irr::u32)(secondTab + 1),
                               (irr::s32)line.size() - secondTab - 1);
            m_symbols.push_back(HelpSymbol(name, signature, page));
          }
        }
      }
      line = "";
      if (c == '\r' && i + 1 < length && source[(irr::u32)(i + 1)] == '\n')
        ++i;
    }
    else
    {
      line.append(c);
    }
    ++i;
  }
}

const HelpSymbol *HelpSymbolTable::find(const char *name) const
{
  if (!name || !name[0])
    return NULL;
  for (irr::u32 i = 0; i < m_symbols.size(); ++i)
  {
    if (m_symbols[i].name == name)
      return &m_symbols[i];
  }
  return NULL;
}

void HelpSymbolTable::appendNames(irr::core::array<irr::core::stringc> &names) const
{
  for (irr::u32 i = 0; i < m_symbols.size(); ++i)
    names.push_back(m_symbols[i].name);
}

bool findIdentifierAt(const irr::core::stringc &line, int column, irr::core::stringc &out)
{
  int length = (int)line.size();
  if (column < 0)
    column = 0;
  if (column > length)
    column = length;

  int start = -1;
  if (column < length && isIdentifierChar(line[(irr::u32)column]))
    start = column;
  else if (column > 0 && isIdentifierChar(line[(irr::u32)(column - 1)]))
    start = column - 1;
  if (start < 0)
    return false;

  int end = start;
  while (start > 0 && isIdentifierChar(line[(irr::u32)(start - 1)]))
    --start;
  while (end < length && isIdentifierChar(line[(irr::u32)end]))
    ++end;
  if (end <= start)
    return false;
  out = line.subString((irr::u32)start, end - start);
  return out.size() > 0;
}

}
