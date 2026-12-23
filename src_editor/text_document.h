#pragma once

#include <irrString.h>
#include <irrArray.h>

namespace editor
{

struct TextPosition
{
  int line;
  int column;

  TextPosition();
  TextPosition(int line, int column);
};

bool operator==(const TextPosition &a, const TextPosition &b);
bool operator!=(const TextPosition &a, const TextPosition &b);
bool operator<(const TextPosition &a, const TextPosition &b);
bool operator<=(const TextPosition &a, const TextPosition &b);

enum LineEnding
{
  LINE_ENDING_LF,
  LINE_ENDING_CRLF,
  LINE_ENDING_CR
};

class TextDocument
{
public:
  TextDocument();

  void clear();
  void loadText(const char *text, int length = -1);
  irr::core::stringc getText() const;
  void appendText(irr::core::stringc &out) const;
  LineEnding lineEnding() const;
  const char *lineEndingText() const;
  void setLineEnding(LineEnding ending);

  int lineCount() const;
  int lineLength(int line) const;
  const irr::core::stringc &line(int line) const;
  const char *lineCStr(int line) const;

  TextPosition endPosition() const;
  TextPosition clamp(const TextPosition &pos) const;
  bool isValid(const TextPosition &pos) const;

  TextPosition insert(const TextPosition &pos, const char *text, int length = -1);
  void erase(const TextPosition &start, const TextPosition &end);
  irr::core::stringc textInRange(const TextPosition &start, const TextPosition &end) const;

  int visualColumn(int line, int column, int tabSize) const;
  int columnAtVisualColumn(int line, int visualColumn, int tabSize) const;
  int maxVisualColumn(int tabSize) const;

  unsigned int revision() const;

private:
  irr::core::array<irr::core::stringc> m_lines;
  LineEnding m_lineEnding;
  unsigned int m_revision;

  void touch();
};

}
