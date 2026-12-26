#pragma once

#include "text_document.h"

#include <irrArray.h>
#include <irrString.h>

namespace editor
{

enum HelpStyle
{
  HELP_STYLE_NORMAL,
  HELP_STYLE_CODE,
  HELP_STYLE_LINK
};

struct HelpSpan
{
  int start;
  int end;
  HelpStyle style;

  HelpSpan();
  HelpSpan(int start, int end, HelpStyle style);
};

struct HelpLink
{
  int line;
  int start;
  int end;
  irr::core::stringc target;

  HelpLink();
  HelpLink(int line, int start, int end, const irr::core::stringc &target);
};

struct HelpLine
{
  irr::core::stringc text;
  irr::core::array<HelpSpan> spans;
  bool noWrap;
  int headingLevel;

  HelpLine();
};

class HelpDocument
{
public:
  HelpDocument();

  void parse(const irr::core::stringc &source);
  int lineCount() const;
  const irr::core::stringc &line(int lineIndex) const;
  const irr::core::array<HelpSpan> &spansForLine(int lineIndex) const;
  bool lineNoWrap(int lineIndex) const;
  int lineHeadingLevel(int lineIndex) const;
  const irr::core::array<HelpLink> &links() const;
  int linkIndexAt(int line, int column) const;
  bool linkAt(int line, int column, irr::core::stringc &target) const;
  irr::core::stringc displayText() const;

private:
  irr::core::array<HelpLine> m_lines;
  HelpLine m_emptyLine;
  irr::core::array<HelpLink> m_links;
};

struct HelpSymbol
{
  irr::core::stringc name;
  irr::core::stringc signature;
  irr::core::stringc page;

  HelpSymbol();
  HelpSymbol(const irr::core::stringc &name, const irr::core::stringc &signature,
             const irr::core::stringc &page);
};

class HelpSymbolTable
{
public:
  HelpSymbolTable();

  void parse(const irr::core::stringc &source);
  const HelpSymbol *find(const char *name) const;
  void appendNames(irr::core::array<irr::core::stringc> &names) const;

private:
  irr::core::array<HelpSymbol> m_symbols;
};

bool findIdentifierAt(const irr::core::stringc &line, int column, irr::core::stringc &out);

}
