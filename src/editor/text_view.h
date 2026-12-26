#pragma once

#include "help_document.h"
#include "basic_highlighter.h"
#include "text_editor.h"
#include "../../_build/sdk/sdk.h"

namespace editor
{

class TextView
{
public:
  TextView();

  void init(SteelBasicSDK *sdk, Font *font, TextEditor *editor, Control *parent,
            Texture *surface, int surfaceWidth, int surfaceHeight);
  TextEditor &editor();
  const TextEditor &editor() const;
  Control *imageControl() const;
  Control *scrollbarControl() const;
  Control *horizontalScrollbarControl() const;

  void setRenderTexture(Texture *surface, int surfaceWidth, int surfaceHeight);
  void setBounds(int screenX, int screenY, int width, int height);
  void prepare();
  void handleKeyboard(bool focused, int now);
  void handleMouse(int now);
  void renderIfNeeded(Texture *surface, bool focused, int now);
  void setBasicHighlighting(bool enabled);
  void setCodeFont(Font *font);
  void setHelpDocument(HelpDocument *document);
  irr::core::stringc takeHelpLink();
  bool isBasicCodeAt(const TextPosition &position) const;
  bool caretScreenPosition(int &x, int &y, int &height) const;
  void invalidate();
  void ensureCursorVisible();
  void scrollTo(int topLine);
  void scrollToColumn(int leftVisual);
  void resetInput();

private:
  struct HelpViewLink
  {
    int start;
    int end;
    int linkIndex;

    HelpViewLink() : start(0), end(0), linkIndex(-1) {}
    HelpViewLink(int s, int e, int index) : start(s), end(e), linkIndex(index) {}
  };

  struct HelpViewLine
  {
    irr::core::stringc text;
    irr::core::array<HelpSpan> spans;
    irr::core::array<HelpViewLink> links;
    int headingLevel;

    HelpViewLine() : text(), spans(), links(), headingLevel(0) {}
  };

  SteelBasicSDK *m_sdk;
  Font *m_font;
  Font *m_codeFont;
  TextEditor *m_editor;
  Control *m_image;
  Control *m_scrollbar;
  Control *m_hScrollbar;
  int m_charWidth;
  int m_lineHeight;
  int m_screenX;
  int m_screenY;
  int m_width;
  int m_height;
  int m_contentWidth;
  int m_contentHeight;
  int m_topLine;
  int m_leftVisual;
  bool m_scrollbarVisible;
  bool m_hScrollbarVisible;
  int m_lastScrollbarMax;
  int m_lastScrollbarLargeStep;
  int m_lastHScrollbarMax;
  int m_lastHScrollbarLargeStep;
  unsigned int m_maxVisualRevision;
  int m_maxVisualTabSize;
  int m_maxVisualColumns;
  bool m_forceRender;
  unsigned int m_lastRevision;
  TextPosition m_lastCursor;
  TextPosition m_lastAnchor;
  int m_lastTopLine;
  int m_lastLeftVisual;
  int m_lastWidth;
  int m_lastHeight;
  int m_lastContentWidth;
  int m_lastContentHeight;
  bool m_lastFocused;
  bool m_lastCaretVisible;
  bool m_lastScrollbarVisible;
  bool m_lastHScrollbarVisible;
  int m_lastTabSize;
  bool m_dragging;
  int m_lastClickTime;
  int m_lastClickX;
  int m_lastClickY;
  int m_repeatKey;
  int m_nextRepeatTime;
  BasicHighlighter m_highlighter;
  unsigned int m_highlightRevision;
  bool m_basicHighlighting;
  HelpDocument *m_helpDocument;
  irr::core::stringc m_helpLink;
  int m_helpHoverLink;
  int m_helpMaxLineWidth;
  irr::core::array<HelpViewLine> m_helpLines;
  unsigned int m_helpLayoutRevision;
  int m_helpLayoutWidth;

  int lineCapacity(int height) const;
  int columnCapacity(int width) const;
  int visibleLineCount() const;
  int visibleColumnCount() const;
  int maxLeftVisual() const;
  bool shiftDown() const;
  bool controlDown() const;
  void applyKey(int key, bool shift, bool control);
  void handleHelpMouse(int now);
  void copySelection();
  bool hitTest(int relX, int relY, TextPosition &out) const;
  void expandLine(int lineIndex, irr::core::stringc &out) const;
  int helpSliceWidth(const irr::core::stringc &text, int start, int end, Font *font) const;
  int helpTextWidth(const irr::core::stringc &text,
                    const irr::core::array<HelpSpan> &spans,
                    int start, int end) const;
  void appendHelpViewChunk(int sourceLine, int chunkStart, int chunkEnd,
                           const irr::core::array<int> &lineLinks);
  void rebuildHelpLayout(int wrapWidth);
  void ensureHelpLayout(unsigned int revision, int wrapWidth);
  int helpLinkIndexAt(int viewLine, int column) const;
  bool helpSpanHovered(const HelpViewLine &line, int start, int end) const;
  void drawSegment(const irr::core::stringc &expanded, int segmentStart, int segmentEnd,
                   int color, int y);
  void drawProportionalSegment(const irr::core::stringc &expanded, int segmentStart,
                               int segmentEnd, int &x, int y, int color, Font *font,
                               bool underline, int underlineColor);
  void render(Texture *surface, bool focused, bool caretVisible);
};

}
