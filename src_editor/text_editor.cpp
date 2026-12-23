#include "text_editor.h"
#include "text_search.h"

#include <cstring>

namespace editor
{

TextEditor::Command::Command()
    : kind(COMMAND_OTHER), start(), cursorBefore(), anchorBefore(), cursorAfter(), anchorAfter(),
      stateBefore(0), stateAfter(0)
{
}

TextEditor::TextEditor()
    : m_document(), m_cursor(), m_anchor(), m_desiredColumn(0), m_hasDesiredColumn(false),
      m_tabSize(4), m_undo(), m_redo(), m_stateId(0), m_nextStateId(1), m_savedStateId(0),
      m_canCoalesce(false)
{
}

void TextEditor::clear()
{
  m_document.clear();
  m_undo.clear();
  m_redo.clear();
  m_cursor = TextPosition();
  m_anchor = TextPosition();
  m_stateId = 0;
  m_nextStateId = 1;
  m_savedStateId = 0;
  m_canCoalesce = false;
  resetDesiredColumn();
}

void TextEditor::loadText(const char *text, int length)
{
  m_document.loadText(text, length);
  m_undo.clear();
  m_redo.clear();
  m_cursor = TextPosition();
  m_anchor = TextPosition();
  m_stateId = 0;
  m_nextStateId = 1;
  m_savedStateId = 0;
  m_canCoalesce = false;
  resetDesiredColumn();
}

const TextDocument &TextEditor::document() const
{
  return m_document;
}

TextPosition TextEditor::cursor() const
{
  return m_cursor;
}

TextPosition TextEditor::anchor() const
{
  return m_anchor;
}

bool TextEditor::hasSelection() const
{
  return m_cursor != m_anchor;
}

TextPosition TextEditor::selectionStart() const
{
  if (m_anchor <= m_cursor)
    return m_anchor;
  return m_cursor;
}

TextPosition TextEditor::selectionEnd() const
{
  if (m_anchor <= m_cursor)
    return m_cursor;
  return m_anchor;
}

irr::core::stringc TextEditor::selectedText() const
{
  if (!hasSelection())
    return irr::core::stringc();
  return m_document.textInRange(selectionStart(), selectionEnd());
}

bool TextEditor::isDirty() const
{
  return m_stateId != m_savedStateId;
}

void TextEditor::markSaved()
{
  m_savedStateId = m_stateId;
  m_canCoalesce = false;
}

int TextEditor::tabSize() const
{
  return m_tabSize;
}

void TextEditor::setTabSize(int tabSize)
{
  if (tabSize < 1)
    tabSize = 1;
  if (m_tabSize != tabSize)
  {
    m_tabSize = tabSize;
    resetDesiredColumn();
  }
}

void TextEditor::setCursor(const TextPosition &pos, bool extendSelection)
{
  TextPosition clamped = m_document.clamp(pos);
  if (extendSelection)
  {
    if (!hasSelection())
      m_anchor = m_cursor;
    m_cursor = clamped;
  }
  else
  {
    m_cursor = clamped;
    m_anchor = clamped;
  }
  resetDesiredColumn();
  m_canCoalesce = false;
}

void TextEditor::setSelection(const TextPosition &anchor, const TextPosition &cursor)
{
  m_anchor = m_document.clamp(anchor);
  m_cursor = m_document.clamp(cursor);
  resetDesiredColumn();
  m_canCoalesce = false;
}

void TextEditor::selectAll()
{
  m_anchor = TextPosition(0, 0);
  m_cursor = m_document.endPosition();
  resetDesiredColumn();
  m_canCoalesce = false;
}

void TextEditor::selectWordAt(const TextPosition &position)
{
  TextPosition pos = m_document.clamp(position);
  const irr::core::stringc &text = m_document.line(pos.line);
  if (text.size() == 0)
  {
    setCursor(pos, false);
    return;
  }
  int index = pos.column;
  if (index >= (int)text.size())
    index = (int)text.size() - 1;
  if (!isWordChar(text[(irr::u32)index]))
  {
    setCursor(pos, false);
    return;
  }
  int start = index;
  while (start > 0 && isWordChar(text[(irr::u32)(start - 1)]))
    --start;
  int end = index + 1;
  while (end < (int)text.size() && isWordChar(text[(irr::u32)end]))
    ++end;
  setSelection(TextPosition(pos.line, start), TextPosition(pos.line, end));
}

void TextEditor::clearSelection()
{
  m_anchor = m_cursor;
  resetDesiredColumn();
  m_canCoalesce = false;
}

void TextEditor::moveLeft(bool shift)
{
  if (!shift && hasSelection())
  {
    moveTo(selectionStart(), false);
    return;
  }
  TextPosition pos = m_cursor;
  if (pos.column > 0)
  {
    --pos.column;
  }
  else if (pos.line > 0)
  {
    --pos.line;
    pos.column = m_document.lineLength(pos.line);
  }
  moveTo(pos, shift);
}

void TextEditor::moveRight(bool shift)
{
  if (!shift && hasSelection())
  {
    moveTo(selectionEnd(), false);
    return;
  }
  TextPosition pos = m_cursor;
  if (pos.column < m_document.lineLength(pos.line))
  {
    ++pos.column;
  }
  else if (pos.line + 1 < m_document.lineCount())
  {
    ++pos.line;
    pos.column = 0;
  }
  moveTo(pos, shift);
}

void TextEditor::moveUp(bool shift)
{
  moveVertical(-1, shift);
}

void TextEditor::moveDown(bool shift)
{
  moveVertical(1, shift);
}

void TextEditor::moveLineStart(bool shift)
{
  moveTo(TextPosition(m_cursor.line, 0), shift);
}

void TextEditor::moveLineEnd(bool shift)
{
  moveTo(TextPosition(m_cursor.line, m_document.lineLength(m_cursor.line)), shift);
}

void TextEditor::moveDocumentStart(bool shift)
{
  moveTo(TextPosition(0, 0), shift);
}

void TextEditor::moveDocumentEnd(bool shift)
{
  moveTo(m_document.endPosition(), shift);
}

void TextEditor::movePageUp(int lines, bool shift)
{
  if (lines < 0)
    lines = 0;
  moveVertical(-lines, shift);
}

void TextEditor::movePageDown(int lines, bool shift)
{
  if (lines < 0)
    lines = 0;
  moveVertical(lines, shift);
}

void TextEditor::moveWordLeft(bool shift)
{
  if (!shift && hasSelection())
  {
    moveTo(selectionStart(), false);
    return;
  }
  moveTo(wordBoundaryBackward(m_cursor), shift);
}

void TextEditor::moveWordRight(bool shift)
{
  if (!shift && hasSelection())
  {
    moveTo(selectionEnd(), false);
    return;
  }
  moveTo(wordBoundaryForward(m_cursor), shift);
}

void TextEditor::typeText(const char *text, int length)
{
  irr::core::stringc normalized = normalizeText(text, length);
  if (normalized.size() == 0)
    return;
  TextPosition start;
  irr::core::stringc oldText;
  if (hasSelection())
  {
    start = selectionStart();
    oldText = selectedText();
  }
  else
  {
    start = m_cursor;
  }
  applyEdit(COMMAND_TYPING, start, oldText, normalized, true);
}

void TextEditor::insertText(const char *text, int length)
{
  irr::core::stringc normalized = normalizeText(text, length);
  if (normalized.size() == 0)
    return;
  TextPosition start;
  irr::core::stringc oldText;
  if (hasSelection())
  {
    start = selectionStart();
    oldText = selectedText();
  }
  else
  {
    start = m_cursor;
  }
  applyEdit(COMMAND_OTHER, start, oldText, normalized, false);
}

void TextEditor::insertNewline()
{
  insertText("\n", 1);
}

void TextEditor::deleteBackward()
{
  if (hasSelection())
  {
    deleteSelection();
    return;
  }
  if (m_cursor.line == 0 && m_cursor.column == 0)
  {
    m_canCoalesce = false;
    return;
  }
  if (m_cursor.column > 0)
  {
    TextPosition start(m_cursor.line, m_cursor.column - 1);
    char c = m_document.line(m_cursor.line)[(irr::u32)start.column];
    irr::core::stringc oldText;
    oldText.append(c);
    applyEdit(COMMAND_BACKSPACE, start, oldText, irr::core::stringc(), true);
  }
  else
  {
    TextPosition start(m_cursor.line - 1, m_document.lineLength(m_cursor.line - 1));
    irr::core::stringc oldText;
    oldText.append('\n');
    applyEdit(COMMAND_BACKSPACE, start, oldText, irr::core::stringc(), true);
  }
}

void TextEditor::deleteForward()
{
  if (hasSelection())
  {
    deleteSelection();
    return;
  }
  if (m_cursor.column < m_document.lineLength(m_cursor.line))
  {
    char c = m_document.line(m_cursor.line)[(irr::u32)m_cursor.column];
    irr::core::stringc oldText;
    oldText.append(c);
    applyEdit(COMMAND_DELETE_FORWARD, m_cursor, oldText, irr::core::stringc(), true);
  }
  else if (m_cursor.line + 1 < m_document.lineCount())
  {
    irr::core::stringc oldText;
    oldText.append('\n');
    applyEdit(COMMAND_DELETE_FORWARD, m_cursor, oldText, irr::core::stringc(), true);
  }
  else
  {
    m_canCoalesce = false;
  }
}

void TextEditor::deleteWordBackward()
{
  if (hasSelection())
  {
    deleteSelection();
    return;
  }
  TextPosition end = m_cursor;
  TextPosition start = wordBoundaryBackward(end);
  if (start == end)
  {
    m_canCoalesce = false;
    return;
  }
  irr::core::stringc oldText = m_document.textInRange(start, end);
  applyEdit(COMMAND_OTHER, start, oldText, irr::core::stringc(), false);
}

void TextEditor::deleteWordForward()
{
  if (hasSelection())
  {
    deleteSelection();
    return;
  }
  TextPosition start = m_cursor;
  TextPosition end = wordBoundaryForward(start);
  if (start == end)
  {
    m_canCoalesce = false;
    return;
  }
  irr::core::stringc oldText = m_document.textInRange(start, end);
  applyEdit(COMMAND_OTHER, start, oldText, irr::core::stringc(), false);
}

void TextEditor::deleteSelection()
{
  if (!hasSelection())
    return;
  TextPosition start = selectionStart();
  irr::core::stringc oldText = selectedText();
  applyEdit(COMMAND_OTHER, start, oldText, irr::core::stringc(), false);
}

int TextEditor::replaceAll(const irr::core::stringc &needle,
                           const irr::core::stringc &replacement,
                           bool caseSensitive)
{
  irr::core::array<TextMatch> matches;
  collectMatches(m_document, needle, caseSensitive, matches);
  if (matches.size() == 0)
    return 0;

  irr::core::stringc normalizedReplacement =
      normalizeText(replacement.c_str(), (int)replacement.size());
  TextPosition rangeStart = matches[0].start;
  TextPosition rangeEnd = matches[matches.size() - 1].end;
  irr::core::stringc oldText = m_document.textInRange(rangeStart, rangeEnd);
  irr::core::stringc newText;
  TextPosition cursor = rangeStart;
  for (irr::u32 i = 0; i < matches.size(); ++i)
  {
    const TextMatch &match = matches[i];
    if (cursor != match.start)
      newText.append(m_document.textInRange(cursor, match.start));
    newText.append(normalizedReplacement);
    cursor = match.end;
  }
  if (cursor != rangeEnd)
    newText.append(m_document.textInRange(cursor, rangeEnd));

  if (oldText != newText)
    applyEdit(COMMAND_OTHER, rangeStart, oldText, newText, false);
  return (int)matches.size();
}

bool TextEditor::canUndo() const
{
  return m_undo.size() > 0;
}

bool TextEditor::canRedo() const
{
  return m_redo.size() > 0;
}

void TextEditor::undo()
{
  if (m_undo.size() == 0)
    return;
  Command cmd = m_undo.getLast();
  m_undo.erase(m_undo.size() - 1);
  applyRaw(cmd.start, cmd.newText, cmd.oldText);
  m_redo.push_back(cmd);
  m_cursor = m_document.clamp(cmd.cursorBefore);
  m_anchor = m_document.clamp(cmd.anchorBefore);
  m_stateId = cmd.stateBefore;
  m_canCoalesce = false;
  resetDesiredColumn();
}

void TextEditor::redo()
{
  if (m_redo.size() == 0)
    return;
  Command cmd = m_redo.getLast();
  m_redo.erase(m_redo.size() - 1);
  applyRaw(cmd.start, cmd.oldText, cmd.newText);
  m_undo.push_back(cmd);
  m_cursor = m_document.clamp(cmd.cursorAfter);
  m_anchor = m_document.clamp(cmd.anchorAfter);
  m_stateId = cmd.stateAfter;
  m_canCoalesce = false;
  resetDesiredColumn();
}

irr::core::stringc TextEditor::normalizeText(const char *text, int length)
{
  irr::core::stringc result;
  if (!text)
    return result;
  if (length < 0)
    length = (int)strlen(text);
  for (int i = 0; i < length; ++i)
  {
    char c = text[i];
    if (c == '\r')
    {
      if (i + 1 < length && text[i + 1] == '\n')
        ++i;
      result.append('\n');
    }
    else
    {
      result.append(c);
    }
  }
  return result;
}

TextPosition TextEditor::advancePosition(const TextPosition &start, const irr::core::stringc &text)
{
  TextPosition pos = start;
  for (irr::u32 i = 0; i < text.size(); ++i)
  {
    if (text[i] == '\n')
    {
      ++pos.line;
      pos.column = 0;
    }
    else
    {
      ++pos.column;
    }
  }
  return pos;
}

bool TextEditor::isWordChar(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

bool TextEditor::isWhitespace(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

char TextEditor::charBefore(const TextPosition &pos) const
{
  if (pos.column > 0)
    return m_document.line(pos.line)[(irr::u32)(pos.column - 1)];
  if (pos.line > 0)
    return '\n';
  return 0;
}

char TextEditor::charAfter(const TextPosition &pos) const
{
  if (pos.column < m_document.lineLength(pos.line))
    return m_document.line(pos.line)[(irr::u32)pos.column];
  if (pos.line + 1 < m_document.lineCount())
    return '\n';
  return 0;
}

void TextEditor::stepBackward(TextPosition &pos) const
{
  if (pos.column > 0)
  {
    --pos.column;
  }
  else if (pos.line > 0)
  {
    --pos.line;
    pos.column = m_document.lineLength(pos.line);
  }
}

void TextEditor::stepForward(TextPosition &pos) const
{
  if (pos.column < m_document.lineLength(pos.line))
  {
    ++pos.column;
  }
  else if (pos.line + 1 < m_document.lineCount())
  {
    ++pos.line;
    pos.column = 0;
  }
}

TextPosition TextEditor::wordBoundaryBackward(const TextPosition &position) const
{
  TextPosition pos = m_document.clamp(position);
  TextPosition start(0, 0);
  while (pos != start && isWhitespace(charBefore(pos)))
    stepBackward(pos);
  if (pos == start)
    return pos;
  if (isWordChar(charBefore(pos)))
  {
    while (pos != start && isWordChar(charBefore(pos)))
      stepBackward(pos);
  }
  else
  {
    while (pos != start)
    {
      char c = charBefore(pos);
      if (isWhitespace(c) || isWordChar(c))
        break;
      stepBackward(pos);
    }
  }
  return pos;
}

TextPosition TextEditor::wordBoundaryForward(const TextPosition &position) const
{
  TextPosition pos = m_document.clamp(position);
  TextPosition end = m_document.endPosition();
  while (pos != end && isWhitespace(charAfter(pos)))
    stepForward(pos);
  if (pos == end)
    return pos;
  if (isWordChar(charAfter(pos)))
  {
    while (pos != end && isWordChar(charAfter(pos)))
      stepForward(pos);
  }
  else
  {
    while (pos != end)
    {
      char c = charAfter(pos);
      if (isWhitespace(c) || isWordChar(c))
        break;
      stepForward(pos);
    }
  }
  return pos;
}

void TextEditor::moveTo(const TextPosition &pos, bool extendSelection)
{
  TextPosition clamped = m_document.clamp(pos);
  if (extendSelection)
  {
    if (!hasSelection())
      m_anchor = m_cursor;
    m_cursor = clamped;
  }
  else
  {
    m_cursor = clamped;
    m_anchor = clamped;
  }
  resetDesiredColumn();
  m_canCoalesce = false;
}

void TextEditor::moveVertical(int deltaLines, bool extendSelection)
{
  if (!m_hasDesiredColumn)
  {
    m_desiredColumn = m_document.visualColumn(m_cursor.line, m_cursor.column, m_tabSize);
    m_hasDesiredColumn = true;
  }
  int targetLine = m_cursor.line + deltaLines;
  if (targetLine < 0)
    targetLine = 0;
  int last = m_document.lineCount() - 1;
  if (targetLine > last)
    targetLine = last;
  int column = m_document.columnAtVisualColumn(targetLine, m_desiredColumn, m_tabSize);
  TextPosition target = m_document.clamp(TextPosition(targetLine, column));
  if (extendSelection)
  {
    if (!hasSelection())
      m_anchor = m_cursor;
    m_cursor = target;
  }
  else
  {
    m_cursor = target;
    m_anchor = target;
  }
  m_canCoalesce = false;
}

TextPosition TextEditor::applyRaw(const TextPosition &start, const irr::core::stringc &oldText,
                                  const irr::core::stringc &newText)
{
  TextPosition clamped = m_document.clamp(start);
  if (oldText.size() > 0)
    m_document.erase(clamped, advancePosition(clamped, oldText));
  if (newText.size() > 0)
    return m_document.insert(clamped, newText.c_str(), (int)newText.size());
  return m_document.clamp(clamped);
}

void TextEditor::applyEdit(CommandKind kind, const TextPosition &start, const irr::core::stringc &oldText,
                           const irr::core::stringc &newText, bool allowCoalesce)
{
  TextPosition clamped = m_document.clamp(start);
  if (allowCoalesce && m_canCoalesce && m_redo.size() == 0 && m_undo.size() > 0)
  {
    Command &top = m_undo.getLast();
    if (kind == COMMAND_TYPING && top.kind == COMMAND_TYPING &&
        oldText.size() == 0 && newText.size() > 0 &&
        clamped == advancePosition(top.start, top.newText))
    {
      TextPosition after = applyRaw(clamped, oldText, newText);
      unsigned int nextState = m_nextStateId++;
      top.newText.append(newText);
      top.cursorAfter = after;
      top.anchorAfter = after;
      top.stateAfter = nextState;
      m_stateId = nextState;
      m_cursor = after;
      m_anchor = after;
      resetDesiredColumn();
      return;
    }
    if (kind == COMMAND_BACKSPACE && top.kind == COMMAND_BACKSPACE &&
        top.newText.size() == 0 && newText.size() == 0 && oldText.size() > 0 &&
        advancePosition(clamped, oldText) == top.start)
    {
      TextPosition after = applyRaw(clamped, oldText, newText);
      unsigned int nextState = m_nextStateId++;
      irr::core::stringc merged = oldText;
      merged.append(top.oldText);
      top.start = clamped;
      top.oldText = merged;
      top.cursorAfter = after;
      top.anchorAfter = after;
      top.stateAfter = nextState;
      m_stateId = nextState;
      m_cursor = after;
      m_anchor = after;
      resetDesiredColumn();
      return;
    }
    if (kind == COMMAND_DELETE_FORWARD && top.kind == COMMAND_DELETE_FORWARD &&
        top.newText.size() == 0 && newText.size() == 0 && oldText.size() > 0 &&
        clamped == top.start)
    {
      TextPosition after = applyRaw(clamped, oldText, newText);
      unsigned int nextState = m_nextStateId++;
      top.oldText.append(oldText);
      top.cursorAfter = after;
      top.anchorAfter = after;
      top.stateAfter = nextState;
      m_stateId = nextState;
      m_cursor = after;
      m_anchor = after;
      resetDesiredColumn();
      return;
    }
  }

  Command cmd;
  cmd.kind = kind;
  cmd.start = clamped;
  cmd.oldText = oldText;
  cmd.newText = newText;
  cmd.cursorBefore = m_cursor;
  cmd.anchorBefore = m_anchor;
  cmd.stateBefore = m_stateId;
  unsigned int nextState = m_nextStateId++;
  cmd.stateAfter = nextState;
  TextPosition after = applyRaw(clamped, oldText, newText);
  cmd.cursorAfter = after;
  cmd.anchorAfter = after;
  m_undo.push_back(cmd);
  m_redo.clear();
  m_stateId = nextState;
  m_cursor = after;
  m_anchor = after;
  m_canCoalesce = allowCoalesce && (kind == COMMAND_TYPING || kind == COMMAND_BACKSPACE || kind == COMMAND_DELETE_FORWARD);
  resetDesiredColumn();
}

void TextEditor::resetDesiredColumn()
{
  m_hasDesiredColumn = false;
}

}
