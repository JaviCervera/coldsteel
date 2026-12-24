#pragma once

#include "text_document.h"

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

struct TextMatch
{
  TextPosition start;
  TextPosition end;

  TextMatch();
  TextMatch(const TextPosition &start, const TextPosition &end);
};

// Collects non-overlapping, left-to-right matches within individual lines.
void collectMatches(const TextDocument &document, const irr::core::stringc &needle,
                    bool caseSensitive, irr::core::array<TextMatch> &out);

// Finds the first match at or after from, wrapping to the first match.
bool findNextMatch(const TextDocument &document, const TextPosition &from,
                   const irr::core::stringc &needle, bool caseSensitive,
                   TextMatch &out);

// Finds the last match starting before from, wrapping to the last match.
bool findPreviousMatch(const TextDocument &document, const TextPosition &from,
                       const irr::core::stringc &needle, bool caseSensitive,
                       TextMatch &out);

}
