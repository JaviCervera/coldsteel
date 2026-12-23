#pragma once

#include "text_document.h"

namespace editor
{

class TextEditor
{
public:
  TextEditor();

  void clear();
  void loadText(const char *text, int length = -1);
  const TextDocument &document() const;

  TextPosition cursor() const;
  TextPosition anchor() const;
  bool hasSelection() const;
  TextPosition selectionStart() const;
  TextPosition selectionEnd() const;
  irr::core::stringc selectedText() const;

  bool isDirty() const;
  void markSaved();

  int tabSize() const;
  void setTabSize(int tabSize);

  void setCursor(const TextPosition &pos, bool extendSelection = false);
  void setSelection(const TextPosition &anchor, const TextPosition &cursor);
  void selectAll();
  void selectWordAt(const TextPosition &position);
  void clearSelection();

  void moveLeft(bool shift = false);
  void moveRight(bool shift = false);
  void moveUp(bool shift = false);
  void moveDown(bool shift = false);
  void moveLineStart(bool shift = false);
  void moveLineEnd(bool shift = false);
  void moveDocumentStart(bool shift = false);
  void moveDocumentEnd(bool shift = false);
  void movePageUp(int lines, bool shift = false);
  void movePageDown(int lines, bool shift = false);
  void moveWordLeft(bool shift = false);
  void moveWordRight(bool shift = false);

  void typeText(const char *text, int length = -1);
  void insertText(const char *text, int length = -1);
  void insertNewline();
  void deleteBackward();
  void deleteForward();
  void deleteWordBackward();
  void deleteWordForward();
  void deleteSelection();
  int replaceAll(const irr::core::stringc &needle, const irr::core::stringc &replacement,
                 bool caseSensitive);

  bool canUndo() const;
  bool canRedo() const;
  void undo();
  void redo();

private:
  enum CommandKind
  {
    COMMAND_OTHER,
    COMMAND_TYPING,
    COMMAND_BACKSPACE,
    COMMAND_DELETE_FORWARD
  };

  struct Command
  {
    CommandKind kind;
    TextPosition start;
    irr::core::stringc oldText;
    irr::core::stringc newText;
    TextPosition cursorBefore;
    TextPosition anchorBefore;
    TextPosition cursorAfter;
    TextPosition anchorAfter;
    unsigned int stateBefore;
    unsigned int stateAfter;

    Command();
  };

  TextDocument m_document;
  TextPosition m_cursor;
  TextPosition m_anchor;
  int m_desiredColumn;
  bool m_hasDesiredColumn;
  int m_tabSize;
  irr::core::array<Command> m_undo;
  irr::core::array<Command> m_redo;
  unsigned int m_stateId;
  unsigned int m_nextStateId;
  unsigned int m_savedStateId;
  bool m_canCoalesce;

  static irr::core::stringc normalizeText(const char *text, int length);
  static TextPosition advancePosition(const TextPosition &start, const irr::core::stringc &text);
  static bool isWordChar(char c);
  static bool isWhitespace(char c);

  char charBefore(const TextPosition &pos) const;
  char charAfter(const TextPosition &pos) const;
  void stepBackward(TextPosition &pos) const;
  void stepForward(TextPosition &pos) const;
  TextPosition wordBoundaryBackward(const TextPosition &pos) const;
  TextPosition wordBoundaryForward(const TextPosition &pos) const;

  void moveTo(const TextPosition &pos, bool extendSelection);
  void moveVertical(int deltaLines, bool extendSelection);
  TextPosition applyRaw(const TextPosition &start, const irr::core::stringc &oldText, const irr::core::stringc &newText);
  void applyEdit(CommandKind kind, const TextPosition &start, const irr::core::stringc &oldText,
                 const irr::core::stringc &newText, bool allowCoalesce);
  void resetDesiredColumn();
};

}
