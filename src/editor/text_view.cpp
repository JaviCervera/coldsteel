#include "text_view.h"

#include "../input.h"

namespace editor
{

static const int VIEW_PADDING_X = 2;
static const int VIEW_PADDING_Y = 2;
static const int SCROLLBAR_WIDTH = 16;
static const int REPEAT_DELAY_MS = 400;
static const int REPEAT_RATE_MS = 40;
static const int DOUBLE_CLICK_MS = 350;

static int plainTextColor(SteelBasicSDK *sdk)
{
  return sdk->RGB(255, 255, 255);
}

static int basicTokenColor(SteelBasicSDK *sdk, BasicTokenType type)
{
  switch (type)
  {
  case BASIC_TOKEN_KEYWORD:
    return sdk->RGB(140, 200, 240);
  case BASIC_TOKEN_STRING:
    return sdk->RGB(240, 155, 95);
  case BASIC_TOKEN_COMMENT:
    return sdk->RGB(130, 135, 140);
  case BASIC_TOKEN_NUMBER:
    return sdk->RGB(210, 130, 235);
  case BASIC_TOKEN_TAG:
    return sdk->RGB(238, 230, 165);
  case BASIC_TOKEN_SEPARATOR:
    return sdk->RGB(180, 180, 180);
  case BASIC_TOKEN_FIELD:
    return sdk->RGB(150, 220, 190);
  default:
    return plainTextColor(sdk);
  }
}

static int helpStyleColor(SteelBasicSDK *sdk, HelpStyle style)
{
  switch (style)
  {
  case HELP_STYLE_CODE:
    return sdk->RGB(238, 230, 165);
  case HELP_STYLE_LINK:
    return sdk->RGB(210, 130, 235);
  default:
    return sdk->RGB(255, 255, 255);
  }
}

static int helpHoverLinkColor(SteelBasicSDK *sdk)
{
  return sdk->RGB(240, 180, 255);
}

static int helpHeadingColor(SteelBasicSDK *sdk, int level)
{
  if (level <= 1)
    return sdk->RGB(145, 145, 145);
  return sdk->RGB(100, 100, 100);
}

TextView::TextView()
    : m_sdk(NULL), m_font(NULL), m_codeFont(NULL), m_editor(NULL), m_image(NULL), m_scrollbar(NULL),
      m_hScrollbar(NULL), m_charWidth(8), m_lineHeight(16), m_screenX(0), m_screenY(0),
      m_width(0), m_height(0), m_contentWidth(0), m_contentHeight(0), m_topLine(0),
      m_leftVisual(0), m_scrollbarVisible(false), m_hScrollbarVisible(false),
      m_lastScrollbarMax(-1), m_lastScrollbarLargeStep(-1), m_lastHScrollbarMax(-1),
      m_lastHScrollbarLargeStep(-1), m_maxVisualRevision(0xFFFFFFFFu), m_maxVisualTabSize(-1),
      m_maxVisualColumns(0), m_forceRender(true), m_lastRevision(0), m_lastCursor(),
      m_lastAnchor(), m_lastTopLine(0), m_lastLeftVisual(0), m_lastWidth(-1), m_lastHeight(-1),
      m_lastContentWidth(-1), m_lastContentHeight(-1), m_lastFocused(false),
      m_lastCaretVisible(false), m_lastScrollbarVisible(false), m_lastHScrollbarVisible(false),
      m_lastTabSize(-1), m_dragging(false), m_lastClickTime(-10000), m_lastClickX(0),
      m_lastClickY(0), m_repeatKey(0), m_nextRepeatTime(0), m_highlighter(),
      m_highlightRevision(0xFFFFFFFFu), m_basicHighlighting(true),
      m_helpDocument(NULL), m_helpLink(), m_helpHoverLink(-1), m_helpMaxLineWidth(0),
      m_helpLines(), m_helpLayoutRevision(0xFFFFFFFFu), m_helpLayoutWidth(-1)
{
}

void TextView::init(SteelBasicSDK *sdk, Font *font, TextEditor *editor, Control *parent,
                    Texture *surface, int surfaceWidth, int surfaceHeight)
{
  m_sdk = sdk;
  m_font = font;
  m_codeFont = font;
  m_editor = editor;
  m_charWidth = m_sdk->TextWidth(m_font, "M");
  if (m_charWidth <= 0)
    m_charWidth = 8;
  m_lineHeight = m_sdk->TextHeight(m_font, "Mg");
  if (m_lineHeight <= 0)
    m_lineHeight = 16;
  m_image = m_sdk->CreateImage(0, 0, surfaceWidth, surfaceHeight, surface, parent);
  if (m_image)
    m_sdk->SetControlTexture(m_image, surface, false);
  m_scrollbar = m_sdk->CreateScrollbar(0, 0, SCROLLBAR_WIDTH, 1, false, 1, 1, parent);
  if (m_scrollbar)
    m_sdk->SetControlVisible(m_scrollbar, false);
  m_hScrollbar = m_sdk->CreateScrollbar(0, 0, 1, SCROLLBAR_WIDTH, true, 1, 1, parent);
  if (m_hScrollbar)
    m_sdk->SetControlVisible(m_hScrollbar, false);
  /* init() recreates the controls whenever the editor screen is rebuilt
     (for example after running a script), so their cached state must not
     carry over from the previous screen. */
  m_scrollbarVisible = false;
  m_hScrollbarVisible = false;
  m_lastScrollbarVisible = false;
  m_lastHScrollbarVisible = false;
  m_lastScrollbarMax = -1;
  m_lastScrollbarLargeStep = -1;
  m_lastHScrollbarMax = -1;
  m_lastHScrollbarLargeStep = -1;
  m_contentWidth = surfaceWidth;
  m_contentHeight = surfaceHeight;
  m_forceRender = true;
  m_highlightRevision = 0xFFFFFFFFu;
  m_basicHighlighting = true;
  m_helpDocument = NULL;
  m_helpLink = "";
  m_helpHoverLink = -1;
  m_helpMaxLineWidth = 0;
  m_helpLines.clear();
  m_helpLayoutRevision = 0xFFFFFFFFu;
  m_helpLayoutWidth = -1;
}

TextEditor &TextView::editor()
{
  return *m_editor;
}

const TextEditor &TextView::editor() const
{
  return *m_editor;
}

Control *TextView::imageControl() const
{
  return m_image;
}

Control *TextView::scrollbarControl() const
{
  return m_scrollbar;
}

Control *TextView::horizontalScrollbarControl() const
{
  return m_hScrollbar;
}

void TextView::setRenderTexture(Texture *surface, int surfaceWidth, int surfaceHeight)
{
  if (!m_image)
    return;
  m_sdk->SetControlTexture(m_image, surface, false);
  m_sdk->SetControlShape(m_image, 0, 0, surfaceWidth, surfaceHeight);
  m_forceRender = true;
}

void TextView::setBounds(int screenX, int screenY, int width, int height)
{
  if (width < 1)
    width = 1;
  if (height < 1)
    height = 1;
  if (screenX != m_screenX || screenY != m_screenY || width != m_width || height != m_height)
  {
    m_screenX = screenX;
    m_screenY = screenY;
    m_width = width;
    m_height = height;
    m_forceRender = true;
  }
}

int TextView::lineCapacity(int height) const
{
  int lines = (height - 2 * VIEW_PADDING_Y) / m_lineHeight;
  if (lines < 1)
    lines = 1;
  return lines;
}

int TextView::columnCapacity(int width) const
{
  int columns = (width - 2 * VIEW_PADDING_X) / m_charWidth;
  if (columns < 1)
    columns = 1;
  return columns;
}

int TextView::visibleLineCount() const
{
  return lineCapacity(m_contentHeight);
}

int TextView::visibleColumnCount() const
{
  return columnCapacity(m_contentWidth);
}

int TextView::maxLeftVisual() const
{
  if (m_helpDocument)
  {
    int visiblePixels = m_contentWidth - 2 * VIEW_PADDING_X;
    if (visiblePixels < 1)
      visiblePixels = 1;
    int maxLeft = m_helpMaxLineWidth - visiblePixels;
    return maxLeft > 0 ? maxLeft : 0;
  }
  int maxLeft = m_maxVisualColumns - visibleColumnCount();
  if (maxLeft < 0)
    maxLeft = 0;
  return maxLeft;
}

void TextView::prepare()
{
  if (!m_sdk || !m_editor)
    return;
  const TextDocument &doc = m_editor->document();
  int tabSize = m_editor->tabSize();
  unsigned int revision = doc.revision();
  if (!m_helpDocument && m_basicHighlighting && m_highlightRevision != revision)
  {
    m_highlighter.update(doc);
    m_highlightRevision = revision;
  }
  if (m_helpDocument)
    m_maxVisualColumns = 0;
  else if (m_maxVisualRevision != revision || m_maxVisualTabSize != tabSize)
  {
    m_maxVisualColumns = doc.maxVisualColumn(tabSize);
    m_maxVisualRevision = revision;
    m_maxVisualTabSize = tabSize;
  }

  int lineCount = doc.lineCount();
  bool needScrollbar = false;
  bool needHScrollbar = false;
  for (int pass = 0; pass < 6; ++pass)
  {
    int candidateWidth = m_width - (needScrollbar ? SCROLLBAR_WIDTH : 0);
    if (candidateWidth < 1)
      candidateWidth = 1;
    int candidateHeight = m_height - (needHScrollbar ? SCROLLBAR_WIDTH : 0);
    if (candidateHeight < 1)
      candidateHeight = 1;
    bool nextHScrollbar = false;
    if (m_helpDocument)
    {
      int visiblePixels = candidateWidth - 2 * VIEW_PADDING_X;
      if (visiblePixels < 1)
        visiblePixels = 1;
      ensureHelpLayout(revision, visiblePixels);
      lineCount = (int)m_helpLines.size();
      nextHScrollbar = m_helpMaxLineWidth > visiblePixels;
    }
    else
      nextHScrollbar = m_maxVisualColumns > columnCapacity(candidateWidth);
    bool nextScrollbar = lineCount > lineCapacity(candidateHeight);
    if (nextScrollbar == needScrollbar && nextHScrollbar == needHScrollbar)
      break;
    needScrollbar = nextScrollbar;
    needHScrollbar = nextHScrollbar;
  }

  int columnsWidth = m_width - (needScrollbar ? SCROLLBAR_WIDTH : 0);
  if (columnsWidth < 1)
    columnsWidth = 1;
  int rowsHeight = m_height - (needHScrollbar ? SCROLLBAR_WIDTH : 0);
  if (rowsHeight < 1)
    rowsHeight = 1;
  m_contentWidth = columnsWidth;
  m_contentHeight = rowsHeight;

  int visibleLines = lineCapacity(m_contentHeight);
  int maxLeft = 0;
  int horizontalLargeStep = 1;
  if (m_helpDocument)
  {
    int visiblePixels = m_contentWidth - 2 * VIEW_PADDING_X;
    if (visiblePixels < 1)
      visiblePixels = 1;
    ensureHelpLayout(revision, visiblePixels);
    lineCount = (int)m_helpLines.size();
    maxLeft = m_helpMaxLineWidth > visiblePixels ? m_helpMaxLineWidth - visiblePixels : 0;
    horizontalLargeStep = visiblePixels > 1 ? visiblePixels - 1 : 1;
  }
  else
  {
    int visibleColumns = columnCapacity(m_contentWidth);
    maxLeft = m_maxVisualColumns > visibleColumns ? m_maxVisualColumns - visibleColumns : 0;
    horizontalLargeStep = visibleColumns > 1 ? visibleColumns - 1 : 1;
  }
  int maxScroll = lineCount - visibleLines;
  if (maxScroll < 0)
    maxScroll = 0;
  if (m_topLine > maxScroll)
    m_topLine = maxScroll;
  if (m_topLine < 0)
    m_topLine = 0;
  if (m_leftVisual > maxLeft)
    m_leftVisual = maxLeft;
  if (m_leftVisual < 0)
    m_leftVisual = 0;

  if (m_scrollbar)
  {
    if (m_scrollbarVisible != needScrollbar)
    {
      m_sdk->SetControlVisible(m_scrollbar, needScrollbar);
      m_scrollbarVisible = needScrollbar;
    }
    if (needScrollbar)
    {
      m_sdk->SetControlShape(m_scrollbar, m_contentWidth, 0, SCROLLBAR_WIDTH, m_contentHeight);
      if (m_lastScrollbarMax != maxScroll)
      {
        m_sdk->SetScrollbarMax(m_scrollbar, maxScroll);
        m_lastScrollbarMax = maxScroll;
      }
      int largeStep = visibleLines > 1 ? visibleLines - 1 : 1;
      if (m_lastScrollbarLargeStep != largeStep)
      {
        m_sdk->SetScrollbarLargeStep(m_scrollbar, largeStep);
        m_lastScrollbarLargeStep = largeStep;
      }
      if (m_sdk->ControlValue(m_scrollbar) != m_topLine)
        m_sdk->SetControlValue(m_scrollbar, m_topLine);
    }
  }

  if (m_hScrollbar)
  {
    if (m_hScrollbarVisible != needHScrollbar)
    {
      m_sdk->SetControlVisible(m_hScrollbar, needHScrollbar);
      m_hScrollbarVisible = needHScrollbar;
    }
    if (needHScrollbar)
    {
      m_sdk->SetControlShape(m_hScrollbar, 0, m_contentHeight, m_contentWidth, SCROLLBAR_WIDTH);
      if (m_lastHScrollbarMax != maxLeft)
      {
        m_sdk->SetScrollbarMax(m_hScrollbar, maxLeft);
        m_lastHScrollbarMax = maxLeft;
      }
      if (m_lastHScrollbarLargeStep != horizontalLargeStep)
      {
        m_sdk->SetScrollbarLargeStep(m_hScrollbar, horizontalLargeStep);
        m_lastHScrollbarLargeStep = horizontalLargeStep;
      }
      if (m_sdk->ControlValue(m_hScrollbar) != m_leftVisual)
        m_sdk->SetControlValue(m_hScrollbar, m_leftVisual);
    }
  }
}

void TextView::ensureCursorVisible()
{
  if (!m_editor)
    return;
  prepare();
  int visibleLines = visibleLineCount();
  int visibleColumns = visibleColumnCount();
  TextPosition cursor = m_editor->cursor();
  if (cursor.line < m_topLine)
    m_topLine = cursor.line;
  if (cursor.line >= m_topLine + visibleLines)
    m_topLine = cursor.line - visibleLines + 1;
  int cursorVisual = m_editor->document().visualColumn(cursor.line, cursor.column, m_editor->tabSize());
  if (cursorVisual < m_leftVisual)
    m_leftVisual = cursorVisual;
  if (cursorVisual - m_leftVisual > visibleColumns)
    m_leftVisual = cursorVisual - visibleColumns;
  int maxLeft = maxLeftVisual();
  if (m_leftVisual > maxLeft)
    m_leftVisual = maxLeft;
  if (m_leftVisual < 0)
    m_leftVisual = 0;
  prepare();
}

void TextView::scrollTo(int topLine)
{
  if (topLine < 0)
    topLine = 0;
  m_topLine = topLine;
  prepare();
}

void TextView::scrollToColumn(int leftVisual)
{
  if (leftVisual < 0)
    leftVisual = 0;
  m_leftVisual = leftVisual;
  prepare();
}

void TextView::setBasicHighlighting(bool enabled)
{
  if (m_basicHighlighting == enabled)
    return;
  m_basicHighlighting = enabled;
  m_forceRender = true;
  if (enabled)
    m_highlightRevision = 0xFFFFFFFFu;
}

void TextView::setCodeFont(Font *font)
{
  Font *newFont = font ? font : m_font;
  if (m_codeFont == newFont)
    return;
  m_codeFont = newFont;
  m_helpLayoutRevision = 0xFFFFFFFFu;
  m_helpLayoutWidth = -1;
  m_forceRender = true;
}

void TextView::setHelpDocument(HelpDocument *document)
{
  m_helpDocument = document;
  m_helpLink = "";
  m_helpHoverLink = -1;
  m_helpMaxLineWidth = 0;
  m_helpLines.clear();
  m_helpLayoutRevision = 0xFFFFFFFFu;
  m_helpLayoutWidth = -1;
  m_maxVisualRevision = 0xFFFFFFFFu;
  m_dragging = false;
  m_forceRender = true;
}

int TextView::helpSliceWidth(const irr::core::stringc &text, int start, int end,
                             Font *font) const
{
  if (!m_sdk || end <= start)
    return 0;
  irr::core::stringc slice =
      text.subString((irr::u32)start, (irr::s32)(end - start));
  return m_sdk->TextWidth(font ? font : m_font, slice.c_str());
}

int TextView::helpTextWidth(const irr::core::stringc &text,
                            const irr::core::array<HelpSpan> &spans,
                            int start, int end) const
{
  if (end <= start)
    return 0;
  if (!m_sdk)
    return (end - start) * (m_charWidth > 0 ? m_charWidth : 8);

  int width = 0;
  int cursor = start;
  for (irr::u32 i = 0; i < spans.size(); ++i)
  {
    const HelpSpan &span = spans[i];
    if (span.end <= start || span.start >= end)
      continue;
    int spanStart = span.start > start ? span.start : start;
    int spanEnd = span.end < end ? span.end : end;
    if (spanStart > cursor)
      width += helpSliceWidth(text, cursor, spanStart, m_font);
    if (spanEnd > spanStart)
    {
      Font *font = (span.style == HELP_STYLE_CODE && m_codeFont)
                       ? m_codeFont
                       : m_font;
      width += helpSliceWidth(text, spanStart, spanEnd, font);
    }
    if (spanEnd > cursor)
      cursor = spanEnd;
  }
  if (cursor < end)
    width += helpSliceWidth(text, cursor, end, m_font);
  return width;
}

void TextView::appendHelpViewChunk(int sourceLine, int chunkStart, int chunkEnd,
                                   const irr::core::array<int> &lineLinks)
{
  if (!m_helpDocument)
    return;

  const irr::core::stringc &source = m_helpDocument->line(sourceLine);
  HelpViewLine view;
  view.headingLevel = m_helpDocument->lineHeadingLevel(sourceLine);
  if (chunkEnd > chunkStart)
    view.text = source.subString((irr::u32)chunkStart, (irr::s32)(chunkEnd - chunkStart));

  const irr::core::array<HelpSpan> &baseSpans = m_helpDocument->spansForLine(sourceLine);
  for (irr::u32 i = 0; i < baseSpans.size(); ++i)
  {
    const HelpSpan &span = baseSpans[i];
    int start = span.start > chunkStart ? span.start : chunkStart;
    int end = span.end < chunkEnd ? span.end : chunkEnd;
    if (end > start)
      view.spans.push_back(HelpSpan(start - chunkStart, end - chunkStart, span.style));
  }

  const irr::core::array<HelpLink> &allLinks = m_helpDocument->links();
  for (irr::u32 i = 0; i < lineLinks.size(); ++i)
  {
    int linkIndex = lineLinks[i];
    if (linkIndex < 0 || linkIndex >= (int)allLinks.size())
      continue;
    const HelpLink &link = allLinks[(irr::u32)linkIndex];
    int start = link.start > chunkStart ? link.start : chunkStart;
    int end = link.end < chunkEnd ? link.end : chunkEnd;
    if (end > start)
      view.links.push_back(HelpViewLink(start - chunkStart, end - chunkStart, linkIndex));
  }

  m_helpLines.push_back(view);
  int width = helpTextWidth(view.text, view.spans, 0, (int)view.text.size());
  if (width > m_helpMaxLineWidth)
    m_helpMaxLineWidth = width;
}

void TextView::rebuildHelpLayout(int wrapWidth)
{
  m_helpLines.clear();
  m_helpMaxLineWidth = 0;
  if (!m_helpDocument)
    return;
  if (wrapWidth < 1)
    wrapWidth = 1;

  const irr::core::array<HelpLink> &allLinks = m_helpDocument->links();
  int linkCursor = 0;
  int sourceLineCount = m_helpDocument->lineCount();
  for (int lineIndex = 0; lineIndex < sourceLineCount; ++lineIndex)
  {
    irr::core::array<int> lineLinks;
    while (linkCursor < (int)allLinks.size() &&
           allLinks[(irr::u32)linkCursor].line < lineIndex)
      ++linkCursor;
    int scan = linkCursor;
    while (scan < (int)allLinks.size() &&
           allLinks[(irr::u32)scan].line == lineIndex)
    {
      lineLinks.push_back(scan);
      ++scan;
    }
    linkCursor = scan;

    const irr::core::stringc &text = m_helpDocument->line(lineIndex);
    const irr::core::array<HelpSpan> &spans =
        m_helpDocument->spansForLine(lineIndex);
    int length = (int)text.size();
    if (length == 0)
    {
      appendHelpViewChunk(lineIndex, 0, 0, lineLinks);
      continue;
    }
    if (m_helpDocument->lineNoWrap(lineIndex) || m_sdk == 0)
    {
      appendHelpViewChunk(lineIndex, 0, length, lineLinks);
      continue;
    }

    int start = 0;
    bool firstLine = true;
    while (start < length)
    {
      if (!firstLine)
      {
        while (start < length &&
               (text[(irr::u32)start] == ' ' || text[(irr::u32)start] == '\t'))
          ++start;
        if (start >= length)
          break;
      }

      int maxEnd = start;
      int end = start + 1;
      while (end <= length)
      {
        if (helpTextWidth(text, spans, start, end) <= wrapWidth)
          maxEnd = end;
        else
          break;
        ++end;
      }
      if (maxEnd <= start)
        maxEnd = start + 1;
      if (maxEnd >= length)
      {
        appendHelpViewChunk(lineIndex, start, length, lineLinks);
        break;
      }

      int breakEnd = maxEnd;
      int lastSpace = -1;
      for (int i = maxEnd - 1; i >= start; --i)
      {
        char c = text[(irr::u32)i];
        if (c == ' ' || c == '\t')
        {
          lastSpace = i;
          break;
        }
      }
      if (lastSpace > start)
        breakEnd = lastSpace;
      if (breakEnd <= start)
        breakEnd = start + 1;
      appendHelpViewChunk(lineIndex, start, breakEnd, lineLinks);
      start = breakEnd;
      firstLine = false;
    }
  }
}

void TextView::ensureHelpLayout(unsigned int revision, int wrapWidth)
{
  if (m_helpLayoutRevision == revision && m_helpLayoutWidth == wrapWidth)
    return;
  rebuildHelpLayout(wrapWidth);
  m_helpLayoutRevision = revision;
  m_helpLayoutWidth = wrapWidth;
}

int TextView::helpLinkIndexAt(int viewLine, int column) const
{
  if (viewLine < 0 || viewLine >= (int)m_helpLines.size())
    return -1;
  const HelpViewLine &line = m_helpLines[(irr::u32)viewLine];
  for (irr::u32 i = 0; i < line.links.size(); ++i)
  {
    if (column >= line.links[i].start && column < line.links[i].end)
      return line.links[i].linkIndex;
  }
  return -1;
}

bool TextView::helpSpanHovered(const HelpViewLine &line, int start, int end) const
{
  if (m_helpHoverLink < 0)
    return false;
  for (irr::u32 i = 0; i < line.links.size(); ++i)
  {
    const HelpViewLink &link = line.links[i];
    if (link.linkIndex == m_helpHoverLink && start < link.end && end > link.start)
      return true;
  }
  return false;
}

irr::core::stringc TextView::takeHelpLink()
{
  irr::core::stringc result = m_helpLink;
  m_helpLink = "";
  return result;
}

bool TextView::isBasicCodeAt(const TextPosition &position) const
{
  if (m_helpDocument)
    return false;
  const irr::core::array<BasicTokenSpan> &spans = m_highlighter.spansForLine(position.line);
  const int column = position.column > 0 ? position.column - 1 : 0;
  for (irr::u32 i = 0; i < spans.size(); ++i)
  {
    const BasicTokenSpan &span = spans[i];
    if (span.start <= column && column < span.end)
      return span.type != BASIC_TOKEN_STRING && span.type != BASIC_TOKEN_COMMENT;
  }
  return true;
}

bool TextView::caretScreenPosition(int &x, int &y, int &height) const
{
  if (!m_editor || m_helpDocument)
    return false;
  const TextPosition cursor = m_editor->cursor();
  const int lineIndex = cursor.line - m_topLine;
  const int visibleLines = (m_contentHeight - 2 * VIEW_PADDING_Y) / m_lineHeight;
  if (lineIndex < 0 || lineIndex >= (visibleLines > 0 ? visibleLines : 1))
    return false;
  const int visual = m_editor->document().visualColumn(cursor.line, cursor.column, m_editor->tabSize());
  x = m_screenX + VIEW_PADDING_X + (visual - m_leftVisual) * m_charWidth;
  y = m_screenY + VIEW_PADDING_Y + lineIndex * m_lineHeight;
  height = m_lineHeight;
  return true;
}

void TextView::invalidate()
{
  m_forceRender = true;
}

void TextView::resetInput()
{
  m_dragging = false;
  m_repeatKey = 0;
  m_nextRepeatTime = 0;
  if (m_helpDocument && m_helpHoverLink != -1)
  {
    m_helpHoverLink = -1;
    m_forceRender = true;
  }
}

bool TextView::shiftDown() const
{
  return m_sdk->KeyDown(KEY_SHIFT) || m_sdk->KeyDown(KEY_LSHIFT) || m_sdk->KeyDown(KEY_RSHIFT);
}

bool TextView::controlDown() const
{
  return m_sdk->KeyDown(KEY_CONTROL) || m_sdk->KeyDown(KEY_LCONTROL) || m_sdk->KeyDown(KEY_RCONTROL);
}

void TextView::copySelection()
{
  if (!m_editor || !m_editor->hasSelection())
    return;
  irr::core::stringc text = m_editor->selectedText();
  m_sdk->CopyToClipboard(text.c_str());
}

void TextView::applyKey(int key, bool shift, bool control)
{
  switch (key)
  {
  case KEY_BACK:
    if (control)
      m_editor->deleteWordBackward();
    else
      m_editor->deleteBackward();
    break;
  case KEY_DELETE:
    if (control)
      m_editor->deleteWordForward();
    else
      m_editor->deleteForward();
    break;
  case KEY_LEFT:
    if (control)
      m_editor->moveWordLeft(shift);
    else
      m_editor->moveLeft(shift);
    break;
  case KEY_RIGHT:
    if (control)
      m_editor->moveWordRight(shift);
    else
      m_editor->moveRight(shift);
    break;
  case KEY_UP:
    m_editor->moveUp(shift);
    break;
  case KEY_DOWN:
    m_editor->moveDown(shift);
    break;
  case KEY_HOME:
    if (control)
      m_editor->moveDocumentStart(shift);
    else
      m_editor->moveLineStart(shift);
    break;
  case KEY_END:
    if (control)
      m_editor->moveDocumentEnd(shift);
    else
      m_editor->moveLineEnd(shift);
    break;
  case KEY_PRIOR:
    m_editor->movePageUp(visibleLineCount(), shift);
    break;
  case KEY_NEXT:
    m_editor->movePageDown(visibleLineCount(), shift);
    break;
  case KEY_RETURN:
    m_editor->insertNewline();
    break;
  case KEY_TAB:
    m_editor->insertText("\t", 1);
    break;
  default:
    break;
  }
}

void TextView::handleKeyboard(bool focused, int now)
{
  if (!focused)
  {
    m_repeatKey = 0;
    return;
  }
  if (m_helpDocument)
  {
    m_repeatKey = 0;
    int page = visibleLineCount();
    int step = m_charWidth > 0 ? m_charWidth : 1;
    if (m_sdk->KeyHit(KEY_UP))
      scrollTo(m_topLine - 1);
    if (m_sdk->KeyHit(KEY_DOWN))
      scrollTo(m_topLine + 1);
    if (m_sdk->KeyHit(KEY_PRIOR))
      scrollTo(m_topLine - page);
    if (m_sdk->KeyHit(KEY_NEXT))
      scrollTo(m_topLine + page);
    if (m_sdk->KeyHit(KEY_HOME))
      scrollTo(0);
    if (m_sdk->KeyHit(KEY_END))
      scrollTo((int)m_helpLines.size() - 1);
    if (m_sdk->KeyHit(KEY_LEFT))
      scrollToColumn(m_leftVisual - step);
    if (m_sdk->KeyHit(KEY_RIGHT))
      scrollToColumn(m_leftVisual + step);
    return;
  }
  bool shift = shiftDown();
  bool control = controlDown();
  bool changed = false;

  const char *text = m_sdk->InputText();
  if (text && text[0])
  {
    m_editor->typeText(text);
    changed = true;
  }

  if (control)
  {
    if (m_sdk->KeyHit(KEY_A))
    {
      m_editor->selectAll();
      changed = true;
    }
    if (m_sdk->KeyHit(KEY_C))
      copySelection();
    if (m_sdk->KeyHit(KEY_X))
    {
      copySelection();
      if (m_editor->hasSelection())
      {
        m_editor->deleteSelection();
        changed = true;
      }
    }
    if (m_sdk->KeyHit(KEY_V))
    {
      const char *clipboard = m_sdk->PasteFromClipboard();
      if (clipboard && clipboard[0])
      {
        m_editor->insertText(clipboard);
        changed = true;
      }
    }
    if (m_sdk->KeyHit(KEY_Z))
    {
      if (shift)
        m_editor->redo();
      else
        m_editor->undo();
      changed = true;
    }
    if (m_sdk->KeyHit(KEY_Y))
    {
      m_editor->redo();
      changed = true;
    }
  }

  static const int repeatableKeys[] = {
      KEY_BACK, KEY_DELETE, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME, KEY_END,
      KEY_PRIOR, KEY_NEXT, KEY_RETURN, KEY_TAB};
  int hitKey = 0;
  for (unsigned int i = 0; i < sizeof(repeatableKeys) / sizeof(repeatableKeys[0]); ++i)
  {
    int key = repeatableKeys[i];
    if (control && key == KEY_TAB)
      continue;
    if (m_sdk->KeyHit(key))
    {
      hitKey = key;
      break;
    }
  }
  if (hitKey != 0)
  {
    applyKey(hitKey, shift, control);
    m_repeatKey = hitKey;
    m_nextRepeatTime = now + REPEAT_DELAY_MS;
    changed = true;
  }
  else if (m_repeatKey != 0 && m_sdk->KeyDown(m_repeatKey) &&
           !(control && m_repeatKey == KEY_TAB))
  {
    if (now >= m_nextRepeatTime)
    {
      applyKey(m_repeatKey, shift, control);
      m_nextRepeatTime = now + REPEAT_RATE_MS;
      changed = true;
    }
  }
  else
  {
    m_repeatKey = 0;
  }

  if (changed)
    ensureCursorVisible();
}

bool TextView::hitTest(int relX, int relY, TextPosition &out) const
{
  const TextDocument &doc = m_editor->document();
  int x = relX;
  if (x < 0)
    x = 0;
  if (x >= m_contentWidth)
    x = m_contentWidth - 1;
  int y = relY;
  if (y < 0)
    y = 0;
  if (y >= m_contentHeight)
    y = m_contentHeight - 1;
  if (y < 0)
    y = 0;
  int lineOffset = (y - VIEW_PADDING_Y) / m_lineHeight;
  if (lineOffset < 0)
    lineOffset = 0;
  int visibleLines = visibleLineCount();
  if (lineOffset >= visibleLines)
    lineOffset = visibleLines - 1;
  int totalLines = m_helpDocument ? (int)m_helpLines.size() : doc.lineCount();
  if (totalLines <= 0)
    return false;
  int line = m_topLine + lineOffset;
  if (line >= totalLines)
    line = totalLines - 1;
  if (line < 0)
    line = 0;
  int visualOffset = (x - VIEW_PADDING_X) / m_charWidth;
  if (visualOffset < 0)
    visualOffset = 0;
  if (m_helpDocument)
  {
    const HelpViewLine &viewLine = m_helpLines[(irr::u32)line];
    const irr::core::stringc &lineText = viewLine.text;
    int textX = x - VIEW_PADDING_X + m_leftVisual;
    int column = 0;
    int accumulated = 0;
    int length = (int)lineText.size();
    while (column < length)
    {
      int charWidth = helpTextWidth(lineText, viewLine.spans, column, column + 1);
      if (textX < accumulated + charWidth)
        break;
      accumulated += charWidth;
      ++column;
    }
    out = TextPosition(line, column);
    return true;
  }
  int visual = m_leftVisual + visualOffset;
  int column = doc.columnAtVisualColumn(line, visual, m_editor->tabSize());
  out = TextPosition(line, column);
  return true;
}

void TextView::handleHelpMouse(int now)
{
  if (!m_sdk || !m_editor || !m_helpDocument)
    return;
  int relX = m_sdk->CursorX() - m_screenX;
  int relY = m_sdk->CursorY() - m_screenY;
  bool inside = relX >= 0 && relY >= 0 && relX < m_contentWidth && relY < m_contentHeight;
  bool shift = shiftDown();

  int hoverLink = -1;
  if (inside)
  {
    TextPosition pos;
    if (hitTest(relX, relY, pos))
      hoverLink = helpLinkIndexAt(pos.line, pos.column);
  }
  if (hoverLink != m_helpHoverLink)
  {
    m_helpHoverLink = hoverLink;
    m_forceRender = true;
  }

  if (m_sdk->ButtonHit(BUTTON_LEFT) && inside && hoverLink >= 0)
  {
    const irr::core::array<HelpLink> &links = m_helpDocument->links();
    if (hoverLink < (int)links.size())
      m_helpLink = links[(irr::u32)hoverLink].target;
  }

  int wheel = m_sdk->CursorZ();
  if (wheel != 0 && inside)
  {
    int delta = (wheel > 0 ? -1 : 1) * 3;
    if (wheel > 1 || wheel < -1)
      delta = -wheel * 3;
    if (shift)
      scrollToColumn(m_leftVisual + delta * (m_charWidth > 0 ? m_charWidth : 1));
    else
      scrollTo(m_topLine + delta);
  }
}

void TextView::handleMouse(int now)
{
  if (!m_sdk || !m_editor)
    return;
  if (m_helpDocument)
  {
    handleHelpMouse(now);
    return;
  }
  int relX = m_sdk->CursorX() - m_screenX;
  int relY = m_sdk->CursorY() - m_screenY;
  bool inside = relX >= 0 && relY >= 0 && relX < m_contentWidth && relY < m_contentHeight;
  bool shift = shiftDown();

  if (m_sdk->ButtonHit(BUTTON_LEFT))
  {
    if (inside)
    {
      TextPosition pos;
      if (hitTest(relX, relY, pos))
      {
        bool doubleClick = now - m_lastClickTime <= DOUBLE_CLICK_MS &&
                           relX - m_lastClickX >= -4 && relX - m_lastClickX <= 4 &&
                           relY - m_lastClickY >= -4 && relY - m_lastClickY <= 4;
        if (doubleClick)
        {
          m_editor->selectWordAt(pos);
          m_dragging = false;
          m_lastClickTime = -10000;
        }
        else
        {
          m_editor->setCursor(pos, shift);
          m_dragging = true;
          m_lastClickTime = now;
          m_lastClickX = relX;
          m_lastClickY = relY;
        }
        m_sdk->SetFocusedControl(NULL);
        ensureCursorVisible();
      }
    }
    else
    {
      m_dragging = false;
    }
  }

  if (m_dragging)
  {
    if (!m_sdk->ButtonDown(BUTTON_LEFT))
    {
      m_dragging = false;
    }
    else
    {
      TextPosition pos;
      hitTest(relX, relY, pos);
      m_editor->setCursor(pos, true);
      ensureCursorVisible();
    }
  }

  int wheel = m_sdk->CursorZ();
  if (wheel != 0 && inside)
  {
    int visibleLines = visibleLineCount();
    int delta = (wheel > 0 ? -1 : 1) * 3;
    if (wheel > 1 || wheel < -1)
      delta = -wheel * 3;
    if (shift)
      scrollToColumn(m_leftVisual + delta);
    else
      scrollTo(m_topLine + delta);
  }
}

void TextView::expandLine(int lineIndex, irr::core::stringc &out) const
{
  const irr::core::stringc *lineText = 0;
  if (m_helpDocument)
  {
    if (lineIndex >= 0 && lineIndex < (int)m_helpLines.size())
      lineText = &m_helpLines[(irr::u32)lineIndex].text;
  }
  else
  {
    const TextDocument &doc = m_editor->document();
    lineText = &doc.line(lineIndex);
  }
  if (!lineText)
    return;
  const irr::core::stringc &text = *lineText;
  int tabSize = m_editor->tabSize();
  if (tabSize < 1)
    tabSize = 1;
  int visual = 0;
  for (irr::u32 i = 0; i < text.size(); ++i)
  {
    char c = text[i];
    if (c == '\t')
    {
      int spaces = tabSize - (visual % tabSize);
      for (int j = 0; j < spaces; ++j)
        out.append(' ');
      visual += spaces;
    }
    else
    {
      out.append(c);
      ++visual;
    }
  }
}

void TextView::drawSegment(const irr::core::stringc &expanded, int segmentStart, int segmentEnd,
                           int color, int y)
{
  if (segmentEnd <= segmentStart)
    return;
  int visibleColumns = visibleColumnCount();
  int start = segmentStart > m_leftVisual ? segmentStart : m_leftVisual;
  int endLimit = m_leftVisual + visibleColumns;
  int end = segmentEnd < endLimit ? segmentEnd : endLimit;
  if (end <= start)
    return;
  irr::core::stringc slice = expanded.subString((irr::u32)start, (irr::s32)(end - start));
  if (slice.size() == 0)
    return;
  int x = VIEW_PADDING_X + (start - m_leftVisual) * m_charWidth;
  m_sdk->DrawText(m_font, slice.c_str(), x, y, color);
}

void TextView::drawProportionalSegment(const irr::core::stringc &expanded,
                                       int segmentStart, int segmentEnd,
                                       int &x, int y, int color, Font *font,
                                       bool underline, int underlineColor)
{
  if (segmentEnd <= segmentStart)
    return;
  irr::core::stringc slice = expanded.subString((irr::u32)segmentStart,
                                                (irr::s32)(segmentEnd - segmentStart));
  if (slice.size() == 0)
    return;
  if (!font)
    font = m_font;
  int width = m_sdk->TextWidth(font, slice.c_str());
  if (width <= 0)
    return;
  if (x + width > 0 && x < m_contentWidth)
    m_sdk->DrawText(font, slice.c_str(), x, y, color);
  if (underline)
  {
    int left = x < 0 ? 0 : x;
    int right = x + width;
    if (right > m_contentWidth)
      right = m_contentWidth;
    int underlineY = y + m_lineHeight - 2;
    if (right > left && underlineY >= y)
      m_sdk->DrawRect(left, underlineY, right - left, 1, underlineColor);
  }
  x += width;
}

void TextView::render(Texture *surface, bool focused, bool caretVisible)
{
  const TextDocument &doc = m_editor->document();
  int tabSize = m_editor->tabSize();
  int lineCount = m_helpDocument ? (int)m_helpLines.size() : doc.lineCount();
  int visibleLines = visibleLineCount();
  int background = m_sdk->RGB(0, 0, 0);
  int textColor = m_helpDocument ? m_sdk->RGB(255, 255, 255) : plainTextColor(m_sdk);
  int selectionBackground = m_sdk->RGB(60, 90, 140);
  int selectionText = m_sdk->RGB(255, 255, 255);
  int caretColor = m_sdk->RGB(250, 242, 185);
  bool hasSelection = !m_helpDocument && m_editor->hasSelection();
  TextPosition selectionStart = m_editor->selectionStart();
  TextPosition selectionEnd = m_editor->selectionEnd();

  m_sdk->SetRenderTarget(surface, true, false, background);
  for (int lineIndex = m_topLine; lineIndex < lineCount && lineIndex < m_topLine + visibleLines; ++lineIndex)
  {
    int y = VIEW_PADDING_Y + (lineIndex - m_topLine) * m_lineHeight;
    irr::core::stringc expanded;
    expandLine(lineIndex, expanded);
    int lineVisualLength = (int)expanded.size();
    int selectionVisualStart = 0;
    int selectionVisualEnd = 0;
    bool selectedLine = false;
    if (hasSelection && lineIndex >= selectionStart.line && lineIndex <= selectionEnd.line)
    {
      int startColumn = (lineIndex == selectionStart.line) ? selectionStart.column : 0;
      int endColumn = (lineIndex == selectionEnd.line) ? selectionEnd.column : doc.lineLength(lineIndex);
      if (startColumn < endColumn)
      {
        selectionVisualStart = doc.visualColumn(lineIndex, startColumn, tabSize);
        selectionVisualEnd = doc.visualColumn(lineIndex, endColumn, tabSize);
        selectedLine = true;
      }
    }
    if (selectedLine)
    {
      int x1 = VIEW_PADDING_X + (selectionVisualStart - m_leftVisual) * m_charWidth;
      int x2 = VIEW_PADDING_X + (selectionVisualEnd - m_leftVisual) * m_charWidth;
      int rectLeft = x1 < 0 ? 0 : x1;
      int rectRight = x2 > m_contentWidth ? m_contentWidth : x2;
      if (rectRight > rectLeft)
        m_sdk->DrawRect(rectLeft, y, rectRight - rectLeft, m_lineHeight, selectionBackground);
    }

    if (m_helpDocument)
    {
      if (lineIndex < 0 || lineIndex >= (int)m_helpLines.size())
        continue;
      const HelpViewLine &viewLine = m_helpLines[(irr::u32)lineIndex];
      const irr::core::array<HelpSpan> &spans = viewLine.spans;
      int baseColor = viewLine.headingLevel > 0
                          ? helpHeadingColor(m_sdk, viewLine.headingLevel)
                          : textColor;
      int textCursor = 0;
      int drawX = VIEW_PADDING_X - m_leftVisual;
      for (irr::u32 spanIndex = 0; spanIndex < spans.size(); ++spanIndex)
      {
        const HelpSpan &span = spans[spanIndex];
        int start = span.start;
        int end = span.end;
        if (start < textCursor)
          start = textCursor;
        if (start > lineVisualLength)
          start = lineVisualLength;
        if (end < start)
          end = start;
        if (end > lineVisualLength)
          end = lineVisualLength;
        if (start > textCursor)
          drawProportionalSegment(expanded, textCursor, start, drawX, y, baseColor,
                                  m_font, false, baseColor);
        if (end > start)
        {
          bool hovered = span.style == HELP_STYLE_LINK &&
                         helpSpanHovered(viewLine, start, end);
          int color;
          if (hovered)
            color = helpHoverLinkColor(m_sdk);
          else if (viewLine.headingLevel > 0)
            color = baseColor;
          else
            color = helpStyleColor(m_sdk, span.style);
          Font *font = (span.style == HELP_STYLE_CODE && m_codeFont)
                           ? m_codeFont
                           : m_font;
          drawProportionalSegment(expanded, start, end, drawX, y, color, font,
                                  hovered, color);
        }
        textCursor = end;
        if (textCursor >= lineVisualLength)
          break;
      }
      if (textCursor < lineVisualLength)
        drawProportionalSegment(expanded, textCursor, lineVisualLength, drawX, y,
                                baseColor, m_font, false, baseColor);
    }
    else if (m_basicHighlighting)
    {
      const irr::core::array<BasicTokenSpan> &tokens = m_highlighter.spansForLine(lineIndex);
      int textCursor = 0;
      for (irr::u32 tokenIndex = 0; tokenIndex < tokens.size(); ++tokenIndex)
      {
        const BasicTokenSpan &span = tokens[tokenIndex];
        int start = doc.visualColumn(lineIndex, span.start, tabSize);
        int end = doc.visualColumn(lineIndex, span.end, tabSize);
        if (start < textCursor)
          start = textCursor;
        if (start > lineVisualLength)
          start = lineVisualLength;
        if (end < start)
          end = start;
        if (end > lineVisualLength)
          end = lineVisualLength;
        if (start > textCursor)
          drawSegment(expanded, textCursor, start, textColor, y);
        if (end > start)
          drawSegment(expanded, start, end, basicTokenColor(m_sdk, span.type), y);
        textCursor = end;
        if (textCursor >= lineVisualLength)
          break;
      }
      if (textCursor < lineVisualLength)
        drawSegment(expanded, textCursor, lineVisualLength, textColor, y);
    }
    else
    {
      drawSegment(expanded, 0, lineVisualLength, textColor, y);
    }

    if (selectedLine)
      drawSegment(expanded, selectionVisualStart, selectionVisualEnd, selectionText, y);
  }

  if (!m_helpDocument && focused && caretVisible)
  {
    TextPosition cursor = m_editor->cursor();
    if (cursor.line >= m_topLine && cursor.line < m_topLine + visibleLines)
    {
      int cursorVisual = doc.visualColumn(cursor.line, cursor.column, tabSize);
      int x = VIEW_PADDING_X + (cursorVisual - m_leftVisual) * m_charWidth;
      int y = VIEW_PADDING_Y + (cursor.line - m_topLine) * m_lineHeight;
      if (x >= 0 && x < m_contentWidth)
      {
        int width = 2;
        if (x + width > m_contentWidth)
          width = m_contentWidth - x;
        if (width > 0)
          m_sdk->DrawRect(x, y, width, m_lineHeight, caretColor);
      }
    }
  }
  m_sdk->SetRenderTarget(NULL, false, false, 0);
}

void TextView::renderIfNeeded(Texture *surface, bool focused, int now)
{
  if (!m_sdk || !m_editor || !surface)
    return;
  prepare();
  bool caretVisible = focused && ((now / 500) % 2) == 0;
  unsigned int revision = m_editor->document().revision();
  TextPosition cursor = m_editor->cursor();
  TextPosition anchor = m_editor->anchor();
  int tabSize = m_editor->tabSize();
  bool needsRender = m_forceRender ||
                     m_lastRevision != revision ||
                     m_lastCursor != cursor ||
                     m_lastAnchor != anchor ||
                     m_lastTopLine != m_topLine ||
                     m_lastLeftVisual != m_leftVisual ||
                     m_lastWidth != m_width ||
                     m_lastHeight != m_height ||
                     m_lastContentWidth != m_contentWidth ||
                     m_lastContentHeight != m_contentHeight ||
                     m_lastFocused != focused ||
                     m_lastCaretVisible != caretVisible ||
                     m_lastScrollbarVisible != m_scrollbarVisible ||
                     m_lastHScrollbarVisible != m_hScrollbarVisible ||
                     m_lastTabSize != tabSize;
  if (!needsRender)
    return;
  render(surface, focused, caretVisible);
  m_forceRender = false;
  m_lastRevision = revision;
  m_lastCursor = cursor;
  m_lastAnchor = anchor;
  m_lastTopLine = m_topLine;
  m_lastLeftVisual = m_leftVisual;
  m_lastWidth = m_width;
  m_lastHeight = m_height;
  m_lastContentWidth = m_contentWidth;
  m_lastContentHeight = m_contentHeight;
  m_lastFocused = focused;
  m_lastCaretVisible = caretVisible;
  m_lastScrollbarVisible = m_scrollbarVisible;
  m_lastHScrollbarVisible = m_hScrollbarVisible;
  m_lastTabSize = tabSize;
}

}
