#include "text_search.h"

namespace editor
{

TextMatch::TextMatch()
    : start(), end()
{
}

TextMatch::TextMatch(const TextPosition &start, const TextPosition &end)
    : start(start), end(end)
{
}

namespace
{

char lowerAscii(char c)
{
  if (c >= 'A' && c <= 'Z')
    return (char)(c - 'A' + 'a');
  return c;
}

bool charactersEqual(char a, char b, bool caseSensitive)
{
  if (caseSensitive)
    return a == b;
  return lowerAscii(a) == lowerAscii(b);
}

bool matchAt(const irr::core::stringc &line, int position,
             const irr::core::stringc &needle, bool caseSensitive)
{
  int needleLength = (int)needle.size();
  for (int i = 0; i < needleLength; ++i)
  {
    if (!charactersEqual(line[(irr::u32)(position + i)], needle[(irr::u32)i], caseSensitive))
      return false;
  }
  return true;
}

} // namespace

void collectMatches(const TextDocument &document, const irr::core::stringc &needle,
                    bool caseSensitive, irr::core::array<TextMatch> &out)
{
  out.clear();
  int needleLength = (int)needle.size();
  if (needleLength <= 0)
    return;

  int lineCount = document.lineCount();
  for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex)
  {
    const irr::core::stringc &line = document.line(lineIndex);
    int lineLength = (int)line.size();
    int position = 0;
    while (position + needleLength <= lineLength)
    {
      if (matchAt(line, position, needle, caseSensitive))
      {
        out.push_back(TextMatch(TextPosition(lineIndex, position),
                                TextPosition(lineIndex, position + needleLength)));
        position += needleLength;
      }
      else
      {
        ++position;
      }
    }
  }
}

bool findNextMatch(const TextDocument &document, const TextPosition &from,
                   const irr::core::stringc &needle, bool caseSensitive,
                   TextMatch &out)
{
  irr::core::array<TextMatch> matches;
  collectMatches(document, needle, caseSensitive, matches);
  if (matches.size() == 0)
    return false;

  TextPosition start = document.clamp(from);
  for (irr::u32 i = 0; i < matches.size(); ++i)
  {
    if (!(matches[i].start < start))
    {
      out = matches[i];
      return true;
    }
  }
  out = matches[0];
  return true;
}

bool findPreviousMatch(const TextDocument &document, const TextPosition &from,
                       const irr::core::stringc &needle, bool caseSensitive,
                       TextMatch &out)
{
  irr::core::array<TextMatch> matches;
  collectMatches(document, needle, caseSensitive, matches);
  if (matches.size() == 0)
    return false;

  TextPosition start = document.clamp(from);
  for (int i = (int)matches.size() - 1; i >= 0; --i)
  {
    if (matches[(irr::u32)i].start < start)
    {
      out = matches[(irr::u32)i];
      return true;
    }
  }
  out = matches[matches.size() - 1];
  return true;
}

}
