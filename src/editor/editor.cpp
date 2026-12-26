#include "../../_build/sdk/sdk.h"

#include <ctype.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <irrString.h>
#include <irrArray.h>

#include "../screen.h"
#include "../gui.h"
#include "../input.h"
#include "display_config.h"
#include "editor.h"
#include "../internal/scripting.h"
#include "file_utils.h"
#include "basic_completion.h"
#include "project_package.h"
#include "project_packager.h"
#include "text_search.h"
#include "text_view.h"
#ifdef _WIN32
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFDIR) == _S_IFDIR)
#endif
#endif

static SteelBasicSDK *g_sdk = NULL;
static Font *g_fixedsys = NULL;
static Font *g_helpFont = NULL;
static irr::core::stringc g_bindir;
static Texture *g_surface = NULL;
static int g_surfaceWidth = 0;
static int g_surfaceHeight = 0;
static const int STATUS_BAR_HEIGHT = 20;
static const int FIND_BAR_HEIGHT = 50;

static bool isConfigSpace(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool equalsIgnoreCase(const char *a, const char *b)
{
  if (!a || !b)
    return false;
  while (*a && *b)
  {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
      return false;
    ++a;
    ++b;
  }
  return *a == 0 && *b == 0;
}

static bool parseConfigBool(const char *value, bool defaultValue)
{
  if (!value || !value[0])
    return defaultValue;
  if (equalsIgnoreCase(value, "true") || equalsIgnoreCase(value, "yes") ||
      equalsIgnoreCase(value, "on"))
    return true;
  if (equalsIgnoreCase(value, "false") || equalsIgnoreCase(value, "no") ||
      equalsIgnoreCase(value, "off"))
    return false;
  char *end = NULL;
  const long parsed = strtol(value, &end, 10);
  if (end == value)
    return defaultValue;
  while (*end && isConfigSpace(*end))
    ++end;
  if (*end)
    return defaultValue;
  return parsed != 0;
}

static int parseConfigInt(const char *value, int defaultValue)
{
  if (!value || !value[0])
    return defaultValue;
  char *end = NULL;
  const long parsed = strtol(value, &end, 10);
  if (end == value)
    return defaultValue;
  while (*end && isConfigSpace(*end))
    ++end;
  if (*end)
    return defaultValue;
  return (int)parsed;
}

enum PendingAction
{
  ACTION_NONE,
  ACTION_CLOSE_TAB,
  ACTION_CLOSE_ALL,
  ACTION_EXIT,
  ACTION_SAVE_ALL,
  ACTION_RUN,
  ACTION_PACKAGE
};

enum BuildKind
{
  BUILD_EXECUTABLE,
  BUILD_PACKAGE
};

enum DialogKind
{
  DIALOG_NONE,
  DIALOG_OPEN,
  DIALOG_SAVE_AS,
  DIALOG_PACKAGE,
  DIALOG_CONFIRM_CLOSE,
  DIALOG_CONFIRM_OVERWRITE,
  DIALOG_CONFIRM_RUN,
  DIALOG_CONFIRM_PACKAGE,
  DIALOG_MESSAGE,
  DIALOG_SYMBOLS
};

struct EditorTab
{
  editor::TextEditor text;
  editor::TextView view;
  irr::core::stringc name;
  bool shownDirty;
  bool discardAllowed;
  bool isHelp;

  EditorTab() : text(), view(), name(), shownDirty(false), discardAllowed(false), isHelp(false) {}
};

struct EditorSession
{
  irr::core::array<EditorTab *> tabs;
  int activeIndex;
  irr::core::array<irr::core::stringc> helpHistory;
  int helpHistoryIndex;
  irr::core::stringc helpCurrentPage;
  irr::core::stringc statusMessage;

  EditorSession()
      : tabs(), activeIndex(1), helpHistory(), helpHistoryIndex(-1),
        helpCurrentPage(), statusMessage() {}
};

static EditorSession g_session;
static irr::core::stringc g_pendingStatus;
static irr::core::stringc g_pendingError;
static irr::core::stringc g_pendingErrorFile;
static int g_pendingErrorLine = 0;
static int g_pendingErrorColumn = 0;
static irr::core::stringc g_runPath;
static irr::core::array<irr::core::stringc> g_startupPaths;
static bool g_editorFullscreen = false;
static bool g_sessionFullscreenSet = false;
static bool g_sessionFullscreen = false;

struct HelpUi
{
  Control *menu;
  Control *homeButton;
  Control *prevButton;
  Control *nextButton;
  Texture *prevIcon;
  Texture *prevDisabledIcon;
  Texture *nextIcon;
  Texture *nextDisabledIcon;

  HelpUi()
      : menu(NULL), homeButton(NULL), prevButton(NULL), nextButton(NULL),
        prevIcon(NULL), prevDisabledIcon(NULL), nextIcon(NULL), nextDisabledIcon(NULL)
  {
  }
};

static bool isDirectory(const char *path)
{
  struct stat info;
  if (!path || stat(path, &info) != 0)
    return false;
  return S_ISDIR(info.st_mode) != 0;
}

static bool readFile(const char *path, irr::core::stringc &out)
{
  if (isDirectory(path))
    return false;
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  if (fseek(file, 0, SEEK_END) != 0)
  {
    fclose(file);
    return false;
  }
  long length = ftell(file);
  if (length < 0 || fseek(file, 0, SEEK_SET) != 0)
  {
    fclose(file);
    return false;
  }
  char *buffer = (char *)malloc((size_t)length + 1);
  if (!buffer)
  {
    fclose(file);
    return false;
  }
  size_t read = fread(buffer, 1, (size_t)length, file);
  int closeResult = fclose(file);
  if (read != (size_t)length || closeResult != 0)
  {
    free(buffer);
    return false;
  }
  buffer[length] = '\0';
  out = irr::core::stringc(buffer, (irr::u32)length);
  free(buffer);
  return true;
}

static bool writeFile(const char *path, const irr::core::stringc &text)
{
  FILE *file = fopen(path, "wb");
  if (!file)
    return false;
  bool ok = true;
  if (text.size() > 0 && fwrite(text.c_str(), 1, text.size(), file) != text.size())
    ok = false;
  if (fclose(file) != 0)
    ok = false;
  return ok;
}

static bool fileExists(const char *path)
{
  struct stat info;
  if (!path || stat(path, &info) != 0)
    return false;
  return !S_ISDIR(info.st_mode);
}

static bool parseErrorLocation(const irr::core::stringc &message,
                               irr::core::stringc &file, int &line, int &column)
{
  for (irr::u32 i = 0; i < message.size(); ++i)
  {
    if (message[i] != '(')
      continue;
    irr::u32 j = i + 1;
    if (j >= message.size() || message[j] < '0' || message[j] > '9')
      continue;
    int parsedLine = 0;
    while (j < message.size() && message[j] >= '0' && message[j] <= '9')
    {
      parsedLine = parsedLine * 10 + (message[j] - '0');
      ++j;
    }
    if (j >= message.size() || message[j] != ',')
      continue;
    ++j;
    if (j >= message.size() || message[j] < '0' || message[j] > '9')
      continue;
    int parsedColumn = 0;
    while (j < message.size() && message[j] >= '0' && message[j] <= '9')
    {
      parsedColumn = parsedColumn * 10 + (message[j] - '0');
      ++j;
    }
    if (j + 1 >= message.size() || message[j] != ')' || message[j + 1] != ':')
      continue;
    file = message.subString(0, (irr::s32)i);
    if (file.size() == 0)
      continue;
    line = parsedLine;
    column = parsedColumn;
    return true;
  }
  return false;
}

static bool pathsEqual(const irr::core::stringc &a, const irr::core::stringc &b)
{
  if (a.size() != b.size())
    return false;
  for (irr::u32 i = 0; i < a.size(); ++i)
  {
    char ca = a[i];
    char cb = b[i];
    if (ca == '\\')
      ca = '/';
    if (cb == '\\')
      cb = '/';
#ifdef _WIN32
    if (ca >= 'A' && ca <= 'Z')
      ca = (char)(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z')
      cb = (char)(cb - 'A' + 'a');
#endif
    if (ca != cb)
      return false;
  }
  return true;
}

static irr::core::stringc formatMenuLabel(Font *font, const char *label, const char *shortcut,
                                          int shortcutColumn)
{
  irr::core::stringc text(label ? label : "");
  if (!shortcut || !shortcut[0])
    return text;
  int spaceWidth = font ? g_sdk->TextWidth(font, " ") : 0;
  if (spaceWidth < 1)
    spaceWidth = 1;
  int width = font ? g_sdk->TextWidth(font, text.c_str()) : 0;
  int spaces = 2;
  int needed = shortcutColumn - width;
  if (needed > 0)
  {
    spaces = (needed + spaceWidth / 2) / spaceWidth;
    if (spaces < 2)
      spaces = 2;
  }
  for (int i = 0; i < spaces; ++i)
    text.append(' ');
  text.append(shortcut);
  return text;
}

static int maxMenuLabelWidth(Font *font, const char *const labels[], int count)
{
  int result = 0;
  if (!font)
    return result;
  for (int i = 0; i < count; ++i)
  {
    int width = g_sdk->TextWidth(font, labels[i]);
    if (width > result)
      result = width;
  }
  return result;
}

static void addMenuItem(Control *menu, Font *font, const char *label, const char *shortcut,
                        int shortcutColumn, int id)
{
  irr::core::stringc text = formatMenuLabel(font, label, shortcut, shortcutColumn);
  g_sdk->AddControlItem(menu, text.c_str(), id);
}

static void addToolbarSeparator(Control *toolbar, Control *beforeButton)
{
  if (!toolbar || !beforeButton)
    return;
  int buttonX = g_sdk->ControlX(beforeButton);
  int toolbarHeight = g_sdk->ControlHeight(toolbar);
  int separatorHeight = toolbarHeight - 8;
  if (separatorHeight < 4)
    separatorHeight = 4;
  int separatorY = (toolbarHeight - separatorHeight) / 2;
  Control *separator = g_sdk->CreateText(
      buttonX - 2, separatorY, 1, separatorHeight, "", false, toolbar);
  g_sdk->SetControlBackgroundColor(separator, g_sdk->RGB(85, 85, 85));
}

static Texture *createDisabledIcon(const char *path)
{
  Pixmap *pixmap = g_sdk->LoadPixmap(path);
  if (!pixmap)
    return NULL;
  int width = g_sdk->PixmapWidth(pixmap);
  int height = g_sdk->PixmapHeight(pixmap);
  for (int y = 0; y < height; ++y)
  {
    for (int x = 0; x < width; ++x)
    {
      int color = g_sdk->ReadPixel(pixmap, x, y);
      int red = g_sdk->RedVal(color) * 40 / 100;
      int green = g_sdk->GreenVal(color) * 40 / 100;
      int blue = g_sdk->BlueVal(color) * 40 / 100;
      int alpha = g_sdk->AlphaVal(color);
      g_sdk->WritePixel(pixmap, x, y, g_sdk->RGBA(red, green, blue, alpha));
    }
  }
  Texture *texture = g_sdk->CreateTextureFromPixmap(pixmap);
  g_sdk->FreePixmap(pixmap);
  return texture;
}

static void ensureSurfaceSize()
{
  int width = g_sdk->ScreenWidth();
  int height = g_sdk->ScreenHeight();
  if (width < 1)
    width = 1;
  if (height < 1)
    height = 1;
  if (g_surface && width <= g_surfaceWidth && height <= g_surfaceHeight)
    return;
  if (width > g_surfaceWidth)
    g_surfaceWidth = width;
  if (height > g_surfaceHeight)
    g_surfaceHeight = height;
  g_surface = g_sdk->CreateRenderTexture(g_surfaceWidth, g_surfaceHeight);
}

static void ensureSurface(irr::core::array<EditorTab *> &tabs)
{
  int width = g_sdk->ScreenWidth();
  int height = g_sdk->ScreenHeight();
  if (width < 1)
    width = 1;
  if (height < 1)
    height = 1;
  if (g_surface && width <= g_surfaceWidth && height <= g_surfaceHeight)
    return;
  ensureSurfaceSize();
  for (irr::u32 i = 0; i < tabs.size(); ++i)
    tabs[i]->view.setRenderTexture(g_surface, g_surfaceWidth, g_surfaceHeight);
}

class EditorApp
{
public:
  EditorApp(Control *tabbar, Control *programMenu, Control *runToolbarButton,
            Texture *runIcon, Texture *runDisabledIcon,
            Control *buildExecutableToolbarButton, Control *buildPackageToolbarButton,
            Texture *buildIcon, Texture *buildDisabledIcon, const HelpUi &helpUi,
            Control *statusBar, Control *statusText, Control *statusCursor,
            Font *statusFont, int headerHeight, Control *completionList)
      : m_tabbar(tabbar), m_programMenu(programMenu), m_runToolbarButton(runToolbarButton),
        m_runIcon(runIcon), m_runDisabledIcon(runDisabledIcon),
        m_buildExecutableToolbarButton(buildExecutableToolbarButton),
        m_buildPackageToolbarButton(buildPackageToolbarButton), m_buildIcon(buildIcon),
        m_buildDisabledIcon(buildDisabledIcon),
        m_statusBar(statusBar), m_statusText(statusText),
        m_statusCursor(statusCursor), m_statusFont(statusFont), m_headerHeight(headerHeight),
        m_completionList(completionList), m_completionBuiltinNames(), m_completionCandidates(),
        m_completionItems(), m_completionPrefix(), m_completionOpen(false), m_completionManual(false),
        m_completionSelection(0), m_completionTab(0),
        m_tabs(g_session.tabs), m_lastActive(-1), m_dialogKind(DIALOG_NONE),
        m_buildKind(BUILD_EXECUTABLE), m_pendingAction(ACTION_NONE),
        m_pendingTab(0), m_pendingPath(), m_fileDialog(NULL), m_fileEdit(NULL),
        m_messageBox(NULL), m_shouldExit(false), m_suppressEditorInput(false), m_runRequested(false),
        m_reopenRequested(false),
        m_statusMessage(g_pendingStatus.size() > 0 ? g_pendingStatus : (g_session.statusMessage.size() > 0 ? g_session.statusMessage : irr::core::stringc("Ready"))),
        m_shownStatusMessage(), m_shownStatusCursor(),
        m_findBar(NULL), m_findLabel(NULL), m_findEdit(NULL), m_replaceLabel(NULL),
        m_replaceEdit(NULL), m_findPrevButton(NULL), m_findNextButton(NULL),
        m_replaceButton(NULL), m_replaceAllButton(NULL), m_caseCheck(NULL),
        m_findCloseButton(NULL), m_findBarOpen(false),
        m_runAvailableKnown(false), m_runAvailable(false),
        m_helpDocument(), m_helpSymbols(), m_helpHistory(g_session.helpHistory),
        m_helpHistoryIndex(g_session.helpHistoryIndex),
        m_helpCurrentPage(g_session.helpCurrentPage), m_helpUi(helpUi), m_helpPrevKnown(false),
        m_helpPrevAvailable(false), m_helpNextKnown(false), m_helpNextAvailable(false),
        m_lastQuickHelpSymbol(),
        m_symbolWindow(NULL), m_symbolModal(NULL), m_symbolList(NULL),
        m_symbolCheckFunctions(NULL), m_symbolCheckTypes(NULL),
        m_symbolCheckConstants(NULL), m_symbolCheckVars(NULL),
        m_symbolCountLabel(NULL), m_symbolGoButton(NULL),
        m_projectSymbols(), m_symbolItems(), m_symbolLastClickIndex(-1),
        m_symbolLastClickTime(-10000)
  {
    g_pendingStatus = "";
    createFindBar();
    loadHelpSymbols();
    if (m_tabs.size() == 0)
      addHelpTab();
    else
      restoreTabs();
    openStartupPaths();
    buildCompletionBuiltins();
    updateRunAvailability();
    if (g_pendingError.size() > 0)
    {
      irr::core::stringc error = g_pendingError;
      irr::core::stringc errorFile = g_pendingErrorFile;
      int errorLine = g_pendingErrorLine;
      int errorColumn = g_pendingErrorColumn;
      g_pendingError = "";
      g_pendingErrorFile = "";
      g_pendingErrorLine = 0;
      g_pendingErrorColumn = 0;
      if (errorFile.size() > 0 && errorLine > 0)
        goToFileLine(errorFile, errorLine, errorColumn);
      showError(error.c_str());
    }
  }

  ~EditorApp()
  {
  }

  bool runRequested() const
  {
    return m_runRequested;
  }

  bool reopenRequested() const
  {
    return m_reopenRequested;
  }

  void saveToSession()
  {
    g_session.activeIndex = activeIndex();
    g_session.helpHistory = m_helpHistory;
    g_session.helpHistoryIndex = m_helpHistoryIndex;
    g_session.helpCurrentPage = m_helpCurrentPage;
    g_session.statusMessage = m_statusMessage;
  }

  void run()
  {
    while (!g_sdk->ScreenShouldClose() && !m_shouldExit && !m_runRequested && !m_reopenRequested)
    {
      DialogKind dialogBefore = m_dialogKind;
      processEvents();
      if (m_dialogKind == DIALOG_SAVE_AS || m_dialogKind == DIALOG_OPEN ||
          m_dialogKind == DIALOG_PACKAGE)
      {
        if (g_sdk->KeyHit(KEY_RETURN) && m_fileEdit && g_sdk->FocusedControl() == m_fileEdit)
          handleFileDialogOkTyped();
      }
      if (m_dialogKind == DIALOG_SYMBOLS && m_symbolList &&
          g_sdk->FocusedControl() == m_symbolList && g_sdk->KeyHit(KEY_RETURN))
        activateSelectedSymbol();
      handleShortcuts();
      if (m_findBarOpen && m_dialogKind == DIALOG_NONE)
      {
        if (g_sdk->KeyHit(KEY_ESC))
          closeFindBar();
      }
      else if (g_sdk->KeyHit(KEY_ESC))
      {
        // Message boxes handle Escape themselves in the GUI layer. File dialogs do not.
        if (m_completionOpen && m_dialogKind == DIALOG_NONE)
        {
          closeCompletion();
          m_suppressEditorInput = true;
        }
        else if (m_dialogKind == DIALOG_OPEN || m_dialogKind == DIALOG_SAVE_AS ||
                 m_dialogKind == DIALOG_PACKAGE || m_dialogKind == DIALOG_SYMBOLS)
          handleEscape();
        else if (m_dialogKind == DIALOG_NONE && dialogBefore == DIALOG_NONE)
          handleEscape();
      }
      drawFrame();
    }
  }

private:
  Control *m_tabbar;
  Control *m_programMenu;
  Control *m_runToolbarButton;
  Texture *m_runIcon;
  Texture *m_runDisabledIcon;
  Control *m_buildExecutableToolbarButton;
  Control *m_buildPackageToolbarButton;
  Texture *m_buildIcon;
  Texture *m_buildDisabledIcon;
  Control *m_statusBar;
  Control *m_statusText;
  Control *m_statusCursor;
  Font *m_statusFont;
  int m_headerHeight;
  Control *m_completionList;
  irr::core::array<irr::core::stringc> m_completionBuiltinNames;
  irr::core::array<irr::core::stringc> m_completionCandidates;
  irr::core::array<irr::core::stringc> m_completionItems;
  irr::core::stringc m_completionPrefix;
  bool m_completionOpen;
  bool m_completionManual;
  int m_completionSelection;
  int m_completionTab;
  irr::core::array<EditorTab *> &m_tabs;
  int m_lastActive;
  DialogKind m_dialogKind;
  BuildKind m_buildKind;
  PendingAction m_pendingAction;
  int m_pendingTab;
  irr::core::stringc m_pendingPath;
  Control *m_fileDialog;
  Control *m_fileEdit;
  Control *m_messageBox;
  bool m_shouldExit;
  bool m_suppressEditorInput;
  bool m_runRequested;
  bool m_reopenRequested;
  irr::core::stringc m_statusMessage;
  irr::core::stringc m_shownStatusMessage;
  irr::core::stringc m_shownStatusCursor;
  Control *m_findBar;
  Control *m_findLabel;
  Control *m_findEdit;
  Control *m_replaceLabel;
  Control *m_replaceEdit;
  Control *m_findPrevButton;
  Control *m_findNextButton;
  Control *m_replaceButton;
  Control *m_replaceAllButton;
  Control *m_caseCheck;
  Control *m_findCloseButton;
  bool m_findBarOpen;
  bool m_runAvailableKnown;
  bool m_runAvailable;
  editor::HelpDocument m_helpDocument;
  editor::HelpSymbolTable m_helpSymbols;
  irr::core::array<irr::core::stringc> m_helpHistory;
  int m_helpHistoryIndex;
  irr::core::stringc m_helpCurrentPage;
  HelpUi m_helpUi;
  bool m_helpPrevKnown;
  bool m_helpPrevAvailable;
  bool m_helpNextKnown;
  bool m_helpNextAvailable;
  irr::core::stringc m_lastQuickHelpSymbol;
  Control *m_symbolWindow;
  Control *m_symbolModal;
  Control *m_symbolList;
  Control *m_symbolCheckFunctions;
  Control *m_symbolCheckTypes;
  Control *m_symbolCheckConstants;
  Control *m_symbolCheckVars;
  Control *m_symbolCountLabel;
  Control *m_symbolGoButton;
  irr::core::array<editor::ProjectSymbol> m_projectSymbols;
  irr::core::array<editor::ProjectSymbol> m_symbolItems;
  int m_symbolLastClickIndex;
  int m_symbolLastClickTime;

  EditorTab *tabAt(int idx) const
  {
    if (idx <= 0 || idx > (int)m_tabs.size())
      return NULL;
    return m_tabs[(irr::u32)(idx - 1)];
  }

  int activeIndex() const
  {
    return g_sdk->SelectedControlItem(m_tabbar);
  }

  EditorTab *activeTab() const
  {
    return tabAt(activeIndex());
  }

  Control *findChildOfType(Control *parent, int type) const
  {
    if (!parent)
      return NULL;
    int count = g_sdk->ControlNumChildren(parent);
    for (int i = 1; i <= count; ++i)
    {
      Control *child = g_sdk->ControlChild(parent, i);
      if (child && g_sdk->ControlType(child) == type)
        return child;
    }
    return NULL;
  }

  int findTabByPath(const irr::core::stringc &path) const
  {
    if (path == "")
      return 0;
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
    {
      if (m_tabs[i]->name != "" && pathsEqual(m_tabs[i]->name, path))
        return (int)i + 1;
    }
    return 0;
  }

  static bool isIdentifierChar(char c)
  {
    return isalnum((unsigned char)c) != 0 || c == '_';
  }

  void buildCompletionBuiltins()
  {
    m_completionBuiltinNames.clear();
    editor::appendBasicBuiltinNames(m_completionBuiltinNames);
    m_helpSymbols.appendNames(m_completionBuiltinNames);
    editor::sortUniqueCompletionNames(m_completionBuiltinNames);
  }

  void getCompletionPrefix(const EditorTab *state, irr::core::stringc &prefix) const
  {
    prefix = "";
    if (!state)
      return;
    const editor::TextDocument &doc = state->text.document();
    const editor::TextPosition cursor = state->text.cursor();
    if (cursor.line < 0 || cursor.line >= doc.lineCount())
      return;
    const irr::core::stringc &line = doc.line(cursor.line);
    int column = cursor.column;
    if (column > (int)line.size())
      column = (int)line.size();
    int start = column;
    while (start > 0 && isIdentifierChar(line[(irr::u32)(start - 1)]))
      --start;
    if (column > start)
      prefix = line.subString((irr::u32)start, column - start);
  }

  bool completionContextValid(EditorTab *state)
  {
    if (!state || state->isHelp || !editor::isBasicFile(state->name.c_str()))
      return false;
    return state->view.isBasicCodeAt(state->text.cursor());
  }

  void rebuildCompletionCandidates()
  {
    m_completionCandidates = m_completionBuiltinNames;

    EditorTab *active = activeTab();
    if (active && !active->isHelp)
    {
      irr::core::array<editor::ScriptSymbol> symbols;
      const irr::core::stringc text = active->text.document().getText();
      editor::scanBasicSymbols(text, symbols);
      editor::appendScriptSymbolNames(symbols, false, m_completionCandidates);
    }
    editor::sortUniqueCompletionNames(m_completionCandidates);
  }

  void layoutCompletionPopup()
  {
    if (!m_completionList || !m_completionOpen)
      return;
    EditorTab *active = activeTab();
    if (!active)
      return;
    int caretX = 8;
    int caretY = m_headerHeight + 24;
    int lineHeight = 16;
    active->view.caretScreenPosition(caretX, caretY, lineHeight);

    Font *completionFont = m_statusFont ? m_statusFont : g_fixedsys;
    int rowHeight = g_sdk->TextHeight(completionFont, "A") + 4;
    if (rowHeight < 8)
      rowHeight = 16;
    int count = (int)m_completionItems.size();
    if (count < 1)
      count = 1;
    int rows = count < 8 ? count : 8;
    int width = 120;
    for (irr::u32 i = 0; i < m_completionItems.size(); ++i)
    {
      int itemWidth = g_sdk->TextWidth(completionFont, m_completionItems[i].c_str()) + 30;
      if (itemWidth > width)
        width = itemWidth;
    }
    const int screenWidth = g_sdk->ScreenWidth();
    const int screenHeight = g_sdk->ScreenHeight();
    if (width > screenWidth - 4)
      width = screenWidth - 4;
    if (width < 40)
      width = 40;
    int height = rows * rowHeight + 4;
    if (height > screenHeight - 4)
      height = screenHeight - 4;
    int x = caretX;
    int maxX = screenWidth - width - 2;
    if (x < 2)
      x = 2;
    if (maxX < 2)
      maxX = 2;
    if (x > maxX)
      x = maxX;
    int y = caretY + lineHeight;
    if (y + height > screenHeight - 2)
      y = caretY - height;
    if (y < 2)
      y = 2;
    if (y + height > screenHeight - 2)
      y = screenHeight - height - 2;
    if (y < 0)
      y = 0;
    g_sdk->SetControlShape(m_completionList, x, y, width, height);
  }

  void updateCompletionList()
  {
    if (!m_completionList || !m_completionOpen)
      return;
    g_sdk->RemoveControlItems(m_completionList);
    for (irr::u32 i = 0; i < m_completionItems.size(); ++i)
      g_sdk->AddControlItem(m_completionList, m_completionItems[i].c_str(), 0);
    if (m_completionItems.size() == 0)
    {
      closeCompletion();
      return;
    }
    if (m_completionSelection < 0)
      m_completionSelection = 0;
    if (m_completionSelection >= (int)m_completionItems.size())
      m_completionSelection = (int)m_completionItems.size() - 1;
    layoutCompletionPopup();
    g_sdk->SetControlVisible(m_completionList, true);
    g_sdk->SelectControlItem(m_completionList, m_completionSelection + 1);
    g_sdk->SetFocusedControl(NULL);
  }

  void closeCompletion()
  {
    m_completionOpen = false;
    m_completionManual = false;
    m_completionItems.clear();
    m_completionPrefix = "";
    m_completionSelection = 0;
    if (m_completionList)
    {
      g_sdk->RemoveControlItems(m_completionList);
      g_sdk->SetControlVisible(m_completionList, false);
      if (g_sdk->FocusedControl() == m_completionList)
        g_sdk->SetFocusedControl(NULL);
    }
  }

  void openCompletion(bool manual)
  {
    EditorTab *active = activeTab();
    if (!active || !completionContextValid(active))
      return;
    irr::core::stringc prefix;
    getCompletionPrefix(active, prefix);
    if (!manual && prefix.size() < 2)
      return;
    rebuildCompletionCandidates();
    m_completionPrefix = prefix;
    m_completionManual = manual;
    m_completionSelection = 0;
    m_completionTab = activeIndex();
    const int count = editor::filterCompletionNames(m_completionCandidates, prefix.c_str(),
                                                    m_completionItems, 80);
    if (count == 0)
    {
      closeCompletion();
      return;
    }
    m_completionOpen = true;
    updateCompletionList();
  }

  void updateOpenCompletion()
  {
    if (!m_completionOpen)
      return;
    EditorTab *active = activeTab();
    if (!active || activeIndex() != m_completionTab || active->isHelp ||
        !editor::isBasicFile(active->name.c_str()))
    {
      closeCompletion();
      return;
    }
    if (!active->view.isBasicCodeAt(active->text.cursor()))
    {
      closeCompletion();
      return;
    }
    irr::core::stringc prefix;
    getCompletionPrefix(active, prefix);
    if (prefix == m_completionPrefix)
      return;
    if (prefix.size() == 0 || (!m_completionManual && prefix.size() < 2))
    {
      closeCompletion();
      return;
    }
    m_completionPrefix = prefix;
    rebuildCompletionCandidates();
    const int count = editor::filterCompletionNames(m_completionCandidates, prefix.c_str(),
                                                    m_completionItems, 80);
    if (count == 0)
    {
      closeCompletion();
      return;
    }
    m_completionSelection = 0;
    updateCompletionList();
  }

  void moveCompletionSelection(int delta)
  {
    const int count = (int)m_completionItems.size();
    if (!m_completionOpen || count <= 0)
      return;
    m_completionSelection = (m_completionSelection + delta + count) % count;
    if (m_completionList)
      g_sdk->SelectControlItem(m_completionList, m_completionSelection + 1);
  }

  void acceptCompletion()
  {
    if (!m_completionOpen || m_completionItems.size() == 0)
    {
      closeCompletion();
      return;
    }
    int selection = m_completionSelection;
    if (selection < 0 || selection >= (int)m_completionItems.size())
      selection = 0;
    EditorTab *active = activeTab();
    if (!active)
    {
      closeCompletion();
      return;
    }
    const editor::TextPosition cursor = active->text.cursor();
    int prefixLength = (int)m_completionPrefix.size();
    if (prefixLength > cursor.column)
      prefixLength = cursor.column;
    const editor::TextPosition start(cursor.line, cursor.column - prefixLength);
    const irr::core::stringc choice = m_completionItems[(irr::u32)selection];
    active->text.setSelection(start, cursor);
    active->text.insertText(choice.c_str());
    active->view.invalidate();
    active->view.ensureCursorVisible();
    g_sdk->SetFocusedControl(NULL);
    closeCompletion();
  }

  bool isProjectFileVisited(const irr::core::array<irr::core::stringc> &visited,
                            const irr::core::stringc &path) const
  {
    if (path.size() == 0)
      return false;
    for (irr::u32 i = 0; i < visited.size(); ++i)
    {
      if (pathsEqual(visited[i], path))
        return true;
    }
    return false;
  }

  void collectProjectSymbolsFromText(const irr::core::stringc &file,
                                     const irr::core::stringc &text, int tabIndex,
                                     irr::core::array<irr::core::stringc> &visited)
  {
    editor::appendProjectSymbols(file, text, tabIndex, m_projectSymbols);
    irr::core::array<irr::core::stringc> includes;
    editor::scanBasicIncludes(text, includes);
    if (includes.size() == 0)
      return;
    irr::core::stringc baseDir;
    if (file.size() > 0)
      baseDir = editor::directoryPart(file.c_str());
    else
    {
      const char *current = g_sdk->CurrentDir();
      baseDir = current && current[0] ? irr::core::stringc(current) : irr::core::stringc(".");
    }
    if (baseDir.size() == 0)
      baseDir = ".";
    for (irr::u32 i = 0; i < includes.size(); ++i)
    {
      const irr::core::stringc &include = includes[i];
      if (include.size() == 0)
        continue;
      irr::core::stringc path = editor::isAbsolutePath(include.c_str())
                                    ? include
                                    : editor::resolvePath(include.c_str(), baseDir.c_str());
      if (path.size() == 0 || isProjectFileVisited(visited, path))
        continue;
      int openTab = findTabByPath(path);
      if (openTab > 0)
      {
        EditorTab *tab = tabAt(openTab);
        if (!tab || tab->isHelp)
          continue;
        if (!isProjectFileVisited(visited, tab->name))
        {
          visited.push_back(tab->name);
          collectProjectSymbolsFromText(tab->name, tab->text.document().getText(),
                                        openTab, visited);
        }
        if (!isProjectFileVisited(visited, path))
          visited.push_back(path);
        continue;
      }
      irr::core::stringc content;
      if (!readFile(path.c_str(), content))
        continue;
      visited.push_back(path);
      collectProjectSymbolsFromText(path, content, 0, visited);
    }
  }

  void rescanProjectSymbols()
  {
    m_projectSymbols.clear();
    irr::core::array<irr::core::stringc> visited;
    for (int i = 1; i <= (int)m_tabs.size(); ++i)
    {
      EditorTab *state = tabAt(i);
      if (!state || state->isHelp || !editor::isBasicFile(state->name.c_str()))
        continue;
      if (state->name.size() > 0)
      {
        if (isProjectFileVisited(visited, state->name))
          continue;
        visited.push_back(state->name);
      }
      collectProjectSymbolsFromText(state->name, state->text.document().getText(), i, visited);
    }
  }

  unsigned int symbolBrowserFilterMask() const
  {
    unsigned int mask = 0;
    if (!m_symbolCheckFunctions || g_sdk->ControlChecked(m_symbolCheckFunctions))
      mask |= editor::SCRIPT_SYMBOL_CATEGORY_FUNCTION;
    if (!m_symbolCheckTypes || g_sdk->ControlChecked(m_symbolCheckTypes))
      mask |= editor::SCRIPT_SYMBOL_CATEGORY_TYPE;
    if (!m_symbolCheckConstants || g_sdk->ControlChecked(m_symbolCheckConstants))
      mask |= editor::SCRIPT_SYMBOL_CATEGORY_CONST;
    if (!m_symbolCheckVars || g_sdk->ControlChecked(m_symbolCheckVars))
      mask |= editor::SCRIPT_SYMBOL_CATEGORY_VAR;
    return mask;
  }

  void updateSymbolBrowserList()
  {
    if (!m_symbolList)
      return;
    const unsigned int mask = symbolBrowserFilterMask();
    editor::filterAndSortProjectSymbols(m_projectSymbols, mask, m_symbolItems);
    g_sdk->RemoveControlItems(m_symbolList);
    for (irr::u32 i = 0; i < m_symbolItems.size(); ++i)
    {
      const irr::core::stringc text = editor::formatProjectSymbol(m_symbolItems[i]);
      g_sdk->AddControlItem(m_symbolList, text.c_str(), 0);
    }
    m_symbolLastClickIndex = -1;
    m_symbolLastClickTime = -10000;
    if (m_symbolItems.size() > 0)
      g_sdk->SelectControlItem(m_symbolList, 1);
    if (m_symbolCountLabel)
    {
      char buffer[128];
      sprintf(buffer, "%u symbol%s", (unsigned int)m_symbolItems.size(),
              m_symbolItems.size() == 1 ? "" : "s");
      g_sdk->SetControlText(m_symbolCountLabel, buffer);
    }
  }

  void clearSymbolBrowserState()
  {
    m_symbolWindow = NULL;
    m_symbolModal = NULL;
    m_symbolList = NULL;
    m_symbolCheckFunctions = NULL;
    m_symbolCheckTypes = NULL;
    m_symbolCheckConstants = NULL;
    m_symbolCheckVars = NULL;
    m_symbolCountLabel = NULL;
    m_symbolGoButton = NULL;
    m_projectSymbols.clear();
    m_symbolItems.clear();
    m_symbolLastClickIndex = -1;
    m_symbolLastClickTime = -10000;
  }

  void closeSymbolBrowser()
  {
    if (m_dialogKind != DIALOG_SYMBOLS)
      return;
    Control *window = m_symbolWindow;
    Control *modal = m_symbolModal;
    m_dialogKind = DIALOG_NONE;
    clearSymbolBrowserState();
    g_sdk->SetFocusedControl(NULL);
    if (window)
      g_sdk->FreeControl(window);
    if (modal)
      g_sdk->FreeControl(modal);
    m_suppressEditorInput = true;
  }

  void handleSymbolWindowClosed()
  {
    if (m_dialogKind != DIALOG_SYMBOLS)
      return;
    Control *modal = m_symbolModal;
    m_dialogKind = DIALOG_NONE;
    clearSymbolBrowserState();
    g_sdk->SetFocusedControl(NULL);
    if (modal)
      g_sdk->FreeControl(modal);
    m_suppressEditorInput = true;
  }

  void activateProjectSymbol(int index)
  {
    if (index < 0 || index >= (int)m_symbolItems.size())
      return;
    const editor::ProjectSymbol target = m_symbolItems[(irr::u32)index];
    closeSymbolBrowser();
    int tabIndex = 0;
    if (target.file.size() == 0)
    {
      if (target.tabIndex > 0 && tabAt(target.tabIndex))
        tabIndex = target.tabIndex;
    }
    else
    {
      tabIndex = findTabByPath(target.file);
      if (tabIndex <= 0)
      {
        openFilePath(target.file.c_str());
        tabIndex = findTabByPath(target.file);
      }
    }
    if (tabIndex <= 0)
      return;
    selectTab(tabIndex);
    EditorTab *state = tabAt(tabIndex);
    if (!state || state->isHelp)
      return;
    int line = target.line > 0 ? target.line - 1 : 0;
    int lineCount = state->text.document().lineCount();
    if (line >= lineCount)
      line = lineCount - 1;
    if (line < 0)
      line = 0;
    state->text.setCursor(editor::TextPosition(line, 0));
    state->view.invalidate();
    state->view.ensureCursorVisible();
  }

  void activateSelectedSymbol()
  {
    if (!m_symbolList)
      return;
    int selected = g_sdk->SelectedControlItem(m_symbolList);
    activateProjectSymbol(selected);
  }

  bool handleSymbolBrowserAction(Control *control)
  {
    if (m_dialogKind != DIALOG_SYMBOLS || !control)
      return false;
    if (control == m_symbolCheckFunctions || control == m_symbolCheckTypes ||
        control == m_symbolCheckConstants || control == m_symbolCheckVars)
    {
      updateSymbolBrowserList();
      return true;
    }
    if (control == m_symbolGoButton)
    {
      activateSelectedSymbol();
      return true;
    }
    if (control == m_symbolList)
    {
      const int selected = g_sdk->SelectedControlItem(m_symbolList);
      const int now = g_sdk->Millisecs();
      const bool doubleClick =
          selected >= 0 && selected == m_symbolLastClickIndex &&
          now - m_symbolLastClickTime <= 500;
      m_symbolLastClickIndex = selected;
      m_symbolLastClickTime = now;
      if (doubleClick)
        activateProjectSymbol(selected);
      return true;
    }
    return false;
  }

  void openSymbolBrowser()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    closeCompletion();
    rescanProjectSymbols();
    const int screenWidth = g_sdk->ScreenWidth();
    const int screenHeight = g_sdk->ScreenHeight();
    int width = 520;
    if (width > screenWidth - 20)
      width = screenWidth - 20;
    if (width < 320)
      width = screenWidth > 300 ? screenWidth - 10 : 300;
    int height = 340;
    if (height > screenHeight - 20)
      height = screenHeight - 20;
    if (height < 220)
      height = screenHeight > 200 ? screenHeight - 10 : 200;
    int x = (screenWidth - width) / 2;
    int y = (screenHeight - height) / 2;
    if (x < 0)
      x = 0;
    if (y < 0)
      y = 0;

    m_dialogKind = DIALOG_SYMBOLS;
    m_symbolWindow = g_sdk->CreateWindow(x, y, width, height, true, NULL);
    if (!m_symbolWindow)
    {
      m_dialogKind = DIALOG_NONE;
      clearSymbolBrowserState();
      return;
    }
    m_symbolModal = g_sdk->ControlParent(m_symbolWindow);
    g_sdk->SetControlText(m_symbolWindow, "Symbol Browser");

    const int margin = 12;
    const int top = 30;
    const int checkHeight = 20;
    int checkX = margin;
    m_symbolCheckFunctions =
        g_sdk->CreateCheckBox(checkX, top, 96, checkHeight, "Functions", m_symbolWindow);
    checkX += 96 + 8;
    m_symbolCheckTypes =
        g_sdk->CreateCheckBox(checkX, top, 74, checkHeight, "Types", m_symbolWindow);
    checkX += 74 + 8;
    m_symbolCheckConstants =
        g_sdk->CreateCheckBox(checkX, top, 98, checkHeight, "Constants", m_symbolWindow);
    checkX += 98 + 8;
    m_symbolCheckVars =
        g_sdk->CreateCheckBox(checkX, top, 64, checkHeight, "Vars", m_symbolWindow);
    if (m_symbolCheckFunctions)
      g_sdk->SetControlChecked(m_symbolCheckFunctions, true);
    if (m_symbolCheckTypes)
      g_sdk->SetControlChecked(m_symbolCheckTypes, true);
    if (m_symbolCheckConstants)
      g_sdk->SetControlChecked(m_symbolCheckConstants, true);
    if (m_symbolCheckVars)
      g_sdk->SetControlChecked(m_symbolCheckVars, true);

    const int listX = margin;
    const int listY = top + checkHeight + 8;
    const int listWidth = width - margin * 2;
    const int listHeight = height - listY - 44;
    m_symbolList = g_sdk->CreateListBox(listX, listY, listWidth, listHeight, m_symbolWindow);

    const int goWidth = 72;
    const int goHeight = 24;
    const int goX = width - margin - goWidth;
    const int goY = height - margin - goHeight;
    m_symbolCountLabel =
        g_sdk->CreateText(margin, listY + listHeight + 8, goX - margin - 8, 20,
                          "", false, m_symbolWindow);
    if (m_symbolCountLabel)
      g_sdk->SetControlColor(m_symbolCountLabel, g_sdk->RGB(200, 200, 200));
    m_symbolGoButton =
        g_sdk->CreateButton(goX, goY, goWidth, goHeight, "Go", m_symbolWindow);

    updateSymbolBrowserList();
    if (m_symbolList)
      g_sdk->SetFocusedControl(m_symbolList);
    m_suppressEditorInput = true;
  }

  void actionSymbolBrowser()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    openSymbolBrowser();
  }

  void removeCleanUntitledTabs()
  {
    for (int i = (int)m_tabs.size(); i >= 1; --i)
    {
      EditorTab *state = tabAt(i);
      if (state->name == "" && !state->text.isDirty())
      {
        g_sdk->RemoveControlItem(m_tabbar, i);
        delete m_tabs[(irr::u32)(i - 1)];
        m_tabs.erase((irr::u32)(i - 1));
      }
    }
    m_lastActive = -1;
  }

  void updateTabLabel(int idx)
  {
    if (idx <= 0 || idx > (int)m_tabs.size())
      return;
    Control *tab = g_sdk->ControlChild(m_tabbar, idx);
    EditorTab *state = tabAt(idx);
    if (!tab || !state)
      return;
    irr::core::stringc label;
    if (state->name != "")
      label = editor::fileNamePart(state->name.c_str());
    if (label == "")
      label = "<untitled>";
    state->shownDirty = state->text.isDirty();
    if (state->shownDirty)
      label = irr::core::stringc("* ") + label;
    g_sdk->SetControlText(tab, label.c_str());
    irr::core::stringc tooltip = state->name != "" ? state->name : irr::core::stringc("<untitled>");
    g_sdk->SetControlTooltip(tab, tooltip.c_str());
  }

  void updateWindowTitle()
  {
    EditorTab *state = activeTab();
    irr::core::stringc title("SteelBasic - ");
    if (state && state->name != "")
      title += state->name;
    else
      title += "<untitled>";
    g_sdk->SetScreenTitle(title.c_str());
  }

  void setStatus(const irr::core::stringc &message)
  {
    m_statusMessage = message;
  }

  void loadHelpSymbols()
  {
    irr::core::stringc content;
    if (readFile((g_bindir + "/help/api/symbols.txt").c_str(), content))
      m_helpSymbols.parse(content);
  }

  int helpTabIndex() const
  {
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
    {
      if (m_tabs[i]->isHelp)
        return (int)i + 1;
    }
    return 0;
  }

  void updateHelpAvailability()
  {
    bool canPrev = m_helpHistoryIndex > 0;
    bool canNext = m_helpHistoryIndex >= 0 &&
                   m_helpHistoryIndex + 1 < (int)m_helpHistory.size();
    if (!m_helpPrevKnown || canPrev != m_helpPrevAvailable)
    {
      m_helpPrevKnown = true;
      m_helpPrevAvailable = canPrev;
      if (m_helpUi.menu && g_sdk->ControlNumItems(m_helpUi.menu) >= 3)
        g_sdk->SetControlItemEnabled(m_helpUi.menu, 2, canPrev);
      if (m_helpUi.prevButton)
      {
        g_sdk->SetControlEnabled(m_helpUi.prevButton, canPrev);
        Texture *icon = canPrev ? m_helpUi.prevIcon : m_helpUi.prevDisabledIcon;
        if (icon)
          g_sdk->SetControlTexture(m_helpUi.prevButton, icon, 1);
      }
    }
    if (!m_helpNextKnown || canNext != m_helpNextAvailable)
    {
      m_helpNextKnown = true;
      m_helpNextAvailable = canNext;
      if (m_helpUi.menu && g_sdk->ControlNumItems(m_helpUi.menu) >= 3)
        g_sdk->SetControlItemEnabled(m_helpUi.menu, 3, canNext);
      if (m_helpUi.nextButton)
      {
        g_sdk->SetControlEnabled(m_helpUi.nextButton, canNext);
        Texture *icon = canNext ? m_helpUi.nextIcon : m_helpUi.nextDisabledIcon;
        if (icon)
          g_sdk->SetControlTexture(m_helpUi.nextButton, icon, 1);
      }
    }
  }

  bool openHelpPage(const char *page, bool addHistory)
  {
    if (!page || !page[0])
      return false;
    irr::core::stringc pageName = editor::resolveHelpPage(0, page);
    if (pageName.size() == 0)
    {
      showError("Could not open help page.");
      return false;
    }
    irr::core::stringc path = g_bindir + "/help/" + pageName;
    irr::core::stringc content;
    if (!readFile(path.c_str(), content))
    {
      showError("Could not open help page.");
      return false;
    }

    int helpIndex = helpTabIndex();
    EditorTab *helpTab = tabAt(helpIndex);
    if (!helpTab)
      return false;

    m_helpDocument.parse(content);
    irr::core::stringc display = m_helpDocument.displayText();
    helpTab->text.loadText(display.c_str(), (int)display.size());
    helpTab->name = "Help";
    helpTab->view.resetInput();
    helpTab->view.setHelpDocument(&m_helpDocument);
    helpTab->view.scrollTo(0);
    helpTab->view.scrollToColumn(0);

    bool pageChanged = pageName != m_helpCurrentPage;
    m_helpCurrentPage = pageName;
    if (addHistory && pageChanged)
    {
      if (m_helpHistoryIndex >= 0 && m_helpHistoryIndex + 1 < (int)m_helpHistory.size())
      {
        m_helpHistory.erase((irr::u32)(m_helpHistoryIndex + 1),
                            (irr::s32)(m_helpHistory.size() -
                                       (irr::u32)(m_helpHistoryIndex + 1)));
      }
      if (m_helpHistory.size() == 0 || m_helpHistory.getLast() != pageName)
      {
        m_helpHistory.push_back(pageName);
        m_helpHistoryIndex = (int)m_helpHistory.size() - 1;
      }
      else if (m_helpHistoryIndex < 0)
      {
        m_helpHistoryIndex = (int)m_helpHistory.size() - 1;
      }
    }
    if (m_helpHistoryIndex < 0 && m_helpHistory.size() > 0)
      m_helpHistoryIndex = 0;

    updateTabLabel(helpIndex);
    if (activeIndex() == helpIndex)
      updateWindowTitle();
    updateHelpAvailability();
    return true;
  }

  void selectHelpTab()
  {
    int idx = helpTabIndex();
    if (idx > 0 && activeIndex() != idx)
      selectTab(idx);
  }

  void actionHelpHome()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    selectHelpTab();
    openHelpPage("home.md", true);
  }

  void actionHelpPrevious()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (m_helpHistoryIndex <= 0)
      return;
    selectHelpTab();
    --m_helpHistoryIndex;
    openHelpPage(m_helpHistory[(irr::u32)m_helpHistoryIndex].c_str(), false);
  }

  void actionHelpNext()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (m_helpHistoryIndex < 0 ||
        m_helpHistoryIndex + 1 >= (int)m_helpHistory.size())
      return;
    selectHelpTab();
    ++m_helpHistoryIndex;
    openHelpPage(m_helpHistory[(irr::u32)m_helpHistoryIndex].c_str(), false);
  }

  void actionQuickHelp()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
    {
      m_lastQuickHelpSymbol = "";
      return;
    }
    editor::TextPosition cursor = state->text.cursor();
    irr::core::stringc symbol;
    if (!editor::findIdentifierAt(state->text.document().line(cursor.line),
                                  cursor.column, symbol))
    {
      m_lastQuickHelpSymbol = "";
      return;
    }
    const editor::HelpSymbol *entry = m_helpSymbols.find(symbol.c_str());
    if (entry)
    {
      if (symbol == m_lastQuickHelpSymbol && entry->page.size() > 0)
      {
        m_lastQuickHelpSymbol = "";
        selectHelpTab();
        openHelpPage(entry->page.c_str(), true);
        return;
      }
      m_lastQuickHelpSymbol = symbol;
      setStatus(entry->signature);
    }
    else
    {
      m_lastQuickHelpSymbol = "";
      irr::core::stringc message("No quick help for ");
      message += symbol;
      setStatus(message);
    }
  }

  void actionAbout()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    cancelPendingAction();
    m_dialogKind = DIALOG_MESSAGE;
    m_messageBox = g_sdk->CreateMessageBox(
        "About SteelBasic", "Made by Javi \"Jedive\" Cervera.", MESSAGEBOX_OK);
    if (!m_messageBox)
      m_dialogKind = DIALOG_NONE;
  }

  void layoutStatusBar()
  {
    if (!m_statusBar)
      return;
    int w = g_sdk->ScreenWidth();
    int h = g_sdk->ScreenHeight();
    int top = h - STATUS_BAR_HEIGHT;
    if (top < 0)
      top = 0;
    int textTop = top + 3;
    int textHeight = STATUS_BAR_HEIGHT - 3;
    if (textHeight < 1)
      textHeight = 1;
    g_sdk->SetControlShape(m_statusBar, 0, top, w, STATUS_BAR_HEIGHT);

    int cursorWidth = 0;
    if (m_statusCursor && m_statusFont)
      cursorWidth = g_sdk->TextWidth(m_statusFont, m_shownStatusCursor.c_str());
    int cursorX = w - cursorWidth - 8;
    if (cursorX < 40)
      cursorX = 40;
    if (cursorX > w - 1)
      cursorX = w - 1;
    if (m_statusCursor)
      g_sdk->SetControlShape(m_statusCursor, cursorX, textTop, w - cursorX - 4, textHeight);
    if (m_statusText)
    {
      int messageWidth = cursorX - 12;
      if (messageWidth < 1)
        messageWidth = 1;
      g_sdk->SetControlShape(m_statusText, 6, textTop, messageWidth, textHeight);
    }
  }

  void updateStatus()
  {
    int line = 1;
    int column = 1;
    EditorTab *state = activeTab();
    if (state)
    {
      editor::TextPosition pos = state->text.cursor();
      line = pos.line + 1;
      column = pos.column + 1;
    }
    char buffer[64];
    sprintf(buffer, "Ln %d, Col %d", line, column);
    if (m_shownStatusCursor != buffer)
    {
      m_shownStatusCursor = buffer;
      if (m_statusCursor)
        g_sdk->SetControlText(m_statusCursor, buffer);
    }
    if (m_shownStatusMessage != m_statusMessage)
    {
      m_shownStatusMessage = m_statusMessage;
      if (m_statusText)
        g_sdk->SetControlText(m_statusText, m_statusMessage.c_str());
    }
    layoutStatusBar();
    if (m_findBarOpen)
      layoutFindBar();
    updateRunAvailability();
    updateHelpAvailability();
  }

  bool canRunActive() const
  {
    EditorTab *state = activeTab();
    return state && state->name != "" && editor::isBasicFile(state->name.c_str());
  }

  bool hasDirtyBasicTabs() const
  {
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
    {
      if (m_tabs[i]->text.isDirty() && editor::isBasicFile(m_tabs[i]->name.c_str()))
        return true;
    }
    return false;
  }

  void updateRunAvailability()
  {
    bool canRun = canRunActive();
    if (m_runAvailableKnown && m_runAvailable == canRun)
      return;
    m_runAvailableKnown = true;
    m_runAvailable = canRun;
    if (m_programMenu && g_sdk->ControlNumItems(m_programMenu) >= 1)
      g_sdk->SetControlItemEnabled(m_programMenu, 1, canRun);
    if (m_programMenu && g_sdk->ControlNumItems(m_programMenu) >= 2)
      g_sdk->SetControlItemEnabled(m_programMenu, 2, canRun);
    if (m_programMenu && g_sdk->ControlNumItems(m_programMenu) >= 3)
      g_sdk->SetControlItemEnabled(m_programMenu, 3, canRun);
    if (m_runToolbarButton)
    {
      g_sdk->SetControlEnabled(m_runToolbarButton, canRun);
      Texture *icon = canRun ? m_runIcon : m_runDisabledIcon;
      if (icon)
        g_sdk->SetControlTexture(m_runToolbarButton, icon, 1);
    }
    Texture *buildIcon = canRun ? m_buildIcon : m_buildDisabledIcon;
    if (m_buildExecutableToolbarButton)
    {
      g_sdk->SetControlEnabled(m_buildExecutableToolbarButton, canRun);
      if (buildIcon)
        g_sdk->SetControlTexture(m_buildExecutableToolbarButton, buildIcon, 1);
    }
    if (m_buildPackageToolbarButton)
    {
      g_sdk->SetControlEnabled(m_buildPackageToolbarButton, canRun);
      if (buildIcon)
        g_sdk->SetControlTexture(m_buildPackageToolbarButton, buildIcon, 1);
    }
  }

  irr::core::stringc controlText(Control *control) const
  {
    if (!control)
      return irr::core::stringc();
    const char *text = g_sdk->ControlText(control);
    return text ? irr::core::stringc(text) : irr::core::stringc();
  }

  void setFindBarVisible(bool visible)
  {
    Control *controls[] = {m_findBar, m_findLabel, m_findEdit, m_replaceLabel, m_replaceEdit,
                           m_findPrevButton, m_findNextButton, m_replaceButton,
                           m_replaceAllButton, m_caseCheck, m_findCloseButton};
    const int count = (int)(sizeof(controls) / sizeof(controls[0]));
    for (int i = 0; i < count; ++i)
    {
      if (controls[i])
        g_sdk->SetControlVisible(controls[i], visible);
    }
  }

  void createFindBar()
  {
    m_findBar = g_sdk->CreateText(0, 0, 10, 10, "", false, NULL);
    g_sdk->SetControlBackgroundColor(m_findBar, g_sdk->RGB(34, 34, 34));
    m_findLabel = g_sdk->CreateText(0, 0, 10, 10, "Find:", false, NULL);
    g_sdk->SetControlColor(m_findLabel, g_sdk->RGB(210, 210, 210));
    m_findEdit = g_sdk->CreateEditBox(0, 0, 10, 10, EDITBOX_SIMPLE, NULL);
    m_replaceLabel = g_sdk->CreateText(0, 0, 10, 10, "Replace:", false, NULL);
    g_sdk->SetControlColor(m_replaceLabel, g_sdk->RGB(210, 210, 210));
    m_replaceEdit = g_sdk->CreateEditBox(0, 0, 10, 10, EDITBOX_SIMPLE, NULL);
    m_findPrevButton = g_sdk->CreateButton(0, 0, 10, 10, "Prev", NULL);
    m_findNextButton = g_sdk->CreateButton(0, 0, 10, 10, "Next", NULL);
    m_replaceButton = g_sdk->CreateButton(0, 0, 10, 10, "Replace", NULL);
    m_replaceAllButton = g_sdk->CreateButton(0, 0, 10, 10, "Replace All", NULL);
    m_caseCheck = g_sdk->CreateCheckBox(0, 0, 10, 10, "Case", NULL);
    m_findCloseButton = g_sdk->CreateButton(0, 0, 10, 10, "Close", NULL);
    setFindBarVisible(false);
  }

  void layoutFindBar()
  {
    if (!m_findBar)
      return;
    int w = g_sdk->ScreenWidth();
    int h = g_sdk->ScreenHeight();
    int top = h - STATUS_BAR_HEIGHT - FIND_BAR_HEIGHT;
    if (top < 0)
      top = 0;
    g_sdk->SetControlShape(m_findBar, 0, top, w, FIND_BAR_HEIGHT);
    int row1 = top + 4;
    int row2 = top + 28;
    int rowHeight = 20;
    int margin = 8;
    int labelWidth = 58;
    int editX = margin + labelWidth + 4;
    int gap = 6;
    int prevWidth = 42;
    int nextWidth = 42;
    int closeWidth = 48;
    int caseWidth = 52;
    int replaceWidth = 58;
    int replaceAllWidth = 82;
    if (m_statusFont)
    {
      prevWidth = g_sdk->TextWidth(m_statusFont, "Prev") + 16;
      if (prevWidth < 42)
        prevWidth = 42;
      nextWidth = g_sdk->TextWidth(m_statusFont, "Next") + 16;
      if (nextWidth < 42)
        nextWidth = 42;
      closeWidth = g_sdk->TextWidth(m_statusFont, "Close") + 16;
      if (closeWidth < 48)
        closeWidth = 48;
      caseWidth = g_sdk->TextWidth(m_statusFont, "Case") + 28;
      if (caseWidth < 52)
        caseWidth = 52;
      replaceWidth = g_sdk->TextWidth(m_statusFont, "Replace") + 16;
      if (replaceWidth < 58)
        replaceWidth = 58;
      replaceAllWidth = g_sdk->TextWidth(m_statusFont, "Replace All") + 16;
      if (replaceAllWidth < 82)
        replaceAllWidth = 82;
    }
    int closeX = w - margin - closeWidth;
    int caseX = closeX - gap - caseWidth;
    int nextX = caseX - gap - nextWidth;
    int prevX = nextX - gap - prevWidth;
    int editWidth = prevX - gap - editX;
    if (editWidth < 80)
      editWidth = 80;
    g_sdk->SetControlShape(m_findLabel, margin, row1 + 1, labelWidth, rowHeight);
    g_sdk->SetControlShape(m_findEdit, editX, row1, editWidth, rowHeight);
    g_sdk->SetControlShape(m_findPrevButton, prevX, row1, prevWidth, rowHeight);
    g_sdk->SetControlShape(m_findNextButton, nextX, row1, nextWidth, rowHeight);
    g_sdk->SetControlShape(m_caseCheck, caseX, row1, caseWidth, rowHeight);
    g_sdk->SetControlShape(m_findCloseButton, closeX, row1, closeWidth, rowHeight);
    g_sdk->SetControlShape(m_replaceLabel, margin, row2 + 1, labelWidth, rowHeight);
    g_sdk->SetControlShape(m_replaceEdit, editX, row2, editWidth, rowHeight);
    int replaceX = editX + editWidth + gap;
    g_sdk->SetControlShape(m_replaceButton, replaceX, row2, replaceWidth, rowHeight);
    g_sdk->SetControlShape(m_replaceAllButton, replaceX + replaceWidth + gap, row2,
                           replaceAllWidth, rowHeight);
  }

  void focusFindControl(Control *control)
  {
    if (!control)
      return;
    if (g_sdk->FocusedControl() != control)
      g_sdk->SetFocusedControl(control);
    const char *text = g_sdk->ControlText(control);
    int length = text ? (int)strlen(text) : 0;
    g_sdk->SetEditBoxCursorPos(control, length);
  }

  bool caseSensitiveEnabled() const
  {
    return m_caseCheck && g_sdk->ControlChecked(m_caseCheck) != 0;
  }

  void openFindBar(bool replaceMode)
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    closeCompletion();
    EditorTab *state = activeTab();
    if (state && state->text.hasSelection())
    {
      irr::core::stringc selected = state->text.selectedText();
      bool singleLine = selected.size() > 0;
      for (irr::u32 i = 0; i < selected.size(); ++i)
      {
        if (selected[i] == '\n' || selected[i] == '\r')
        {
          singleLine = false;
          break;
        }
      }
      if (singleLine)
      {
        g_sdk->SetControlText(m_findEdit, selected.c_str());
        g_sdk->SetEditBoxCursorPos(m_findEdit, (int)selected.size());
      }
    }
    if (!m_findBarOpen)
    {
      m_findBarOpen = true;
      setFindBarVisible(true);
    }
    layoutFindBar();
    irr::core::stringc query = controlText(m_findEdit);
    bool focusReplace = replaceMode && query.size() > 0;
    focusFindControl(focusReplace ? m_replaceEdit : m_findEdit);
    m_suppressEditorInput = true;
  }

  void closeFindBar()
  {
    if (!m_findBarOpen)
      return;
    m_findBarOpen = false;
    setFindBarVisible(false);
    g_sdk->SetFocusedControl(NULL);
    m_suppressEditorInput = true;
  }

  void updateAfterSearch(EditorTab *state)
  {
    state->view.ensureCursorVisible();
    state->view.invalidate();
  }

  void doFindNext()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    irr::core::stringc query = controlText(m_findEdit);
    if (query.size() == 0)
    {
      setStatus("Find text is empty");
      return;
    }
    editor::TextPosition from =
        state->text.hasSelection() ? state->text.selectionEnd() : state->text.cursor();
    editor::TextMatch match;
    if (!editor::findNextMatch(state->text.document(), from, query,
                               caseSensitiveEnabled(), match))
    {
      setStatus(irr::core::stringc("Not found: ") + query);
      return;
    }
    state->text.setSelection(match.start, match.end);
    updateAfterSearch(state);
    setStatus(irr::core::stringc("Found: ") + query);
  }

  void doFindPrevious()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    irr::core::stringc query = controlText(m_findEdit);
    if (query.size() == 0)
    {
      setStatus("Find text is empty");
      return;
    }
    editor::TextPosition from =
        state->text.hasSelection() ? state->text.selectionStart() : state->text.cursor();
    editor::TextMatch match;
    if (!editor::findPreviousMatch(state->text.document(), from, query,
                                   caseSensitiveEnabled(), match))
    {
      setStatus(irr::core::stringc("Not found: ") + query);
      return;
    }
    state->text.setSelection(match.start, match.end);
    updateAfterSearch(state);
    setStatus(irr::core::stringc("Found: ") + query);
  }

  void doReplaceOne()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    irr::core::stringc query = controlText(m_findEdit);
    irr::core::stringc replacement = controlText(m_replaceEdit);
    if (query.size() == 0)
    {
      setStatus("Find text is empty");
      return;
    }
    bool caseSensitive = caseSensitiveEnabled();
    editor::TextMatch match;
    bool hasCurrentMatch = false;
    if (state->text.hasSelection())
    {
      editor::TextPosition selectionStart = state->text.selectionStart();
      editor::TextPosition selectionEnd = state->text.selectionEnd();
      if (editor::findNextMatch(state->text.document(), selectionStart, query,
                                caseSensitive, match) &&
          match.start == selectionStart && match.end == selectionEnd)
        hasCurrentMatch = true;
    }
    if (!hasCurrentMatch)
    {
      editor::TextPosition from =
          state->text.hasSelection() ? state->text.selectionEnd() : state->text.cursor();
      if (!editor::findNextMatch(state->text.document(), from, query, caseSensitive, match))
      {
        setStatus(irr::core::stringc("Not found: ") + query);
        return;
      }
      state->text.setSelection(match.start, match.end);
    }
    if (replacement.size() == 0)
      state->text.deleteSelection();
    else
      state->text.insertText(replacement.c_str(), (int)replacement.size());
    updateTabLabel(activeIndex());
    updateAfterSearch(state);
    editor::TextPosition nextFrom = state->text.cursor();
    if (editor::findNextMatch(state->text.document(), nextFrom, query, caseSensitive, match))
    {
      state->text.setSelection(match.start, match.end);
      updateAfterSearch(state);
    }
    setStatus("Replaced 1 occurrence");
  }

  void doReplaceAll()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    irr::core::stringc query = controlText(m_findEdit);
    irr::core::stringc replacement = controlText(m_replaceEdit);
    if (query.size() == 0)
    {
      setStatus("Find text is empty");
      return;
    }
    int count = state->text.replaceAll(query, replacement, caseSensitiveEnabled());
    if (count == 0)
    {
      setStatus(irr::core::stringc("Not found: ") + query);
      return;
    }
    updateTabLabel(activeIndex());
    updateAfterSearch(state);
    char buffer[128];
    sprintf(buffer, "Replaced %d occurrence%s", count, count == 1 ? "" : "s");
    setStatus(buffer);
  }

  bool handleFindBarAction(Control *control)
  {
    if (!m_findBarOpen || !control)
      return false;
    if (control == m_findEdit)
    {
      doFindNext();
      focusFindControl(m_findEdit);
      return true;
    }
    if (control == m_replaceEdit)
    {
      doReplaceOne();
      focusFindControl(m_replaceEdit);
      return true;
    }
    if (control == m_findNextButton)
    {
      doFindNext();
      focusFindControl(m_findEdit);
      return true;
    }
    if (control == m_findPrevButton)
    {
      doFindPrevious();
      focusFindControl(m_findEdit);
      return true;
    }
    if (control == m_replaceButton)
    {
      doReplaceOne();
      focusFindControl(m_replaceEdit);
      return true;
    }
    if (control == m_replaceAllButton)
    {
      doReplaceAll();
      focusFindControl(m_replaceEdit);
      return true;
    }
    if (control == m_caseCheck)
    {
      focusFindControl(m_findEdit);
      return true;
    }
    if (control == m_findCloseButton)
    {
      closeFindBar();
      return true;
    }
    return false;
  }

  bool controlDown() const
  {
    return g_sdk->KeyDown(KEY_CONTROL) || g_sdk->KeyDown(KEY_LCONTROL) ||
           g_sdk->KeyDown(KEY_RCONTROL);
  }

  bool shiftDown() const
  {
    return g_sdk->KeyDown(KEY_SHIFT) || g_sdk->KeyDown(KEY_LSHIFT) ||
           g_sdk->KeyDown(KEY_RSHIFT);
  }

  bool altDown() const
  {
    return g_sdk->KeyDown(KEY_MENU) || g_sdk->KeyDown(KEY_LMENU) ||
           g_sdk->KeyDown(KEY_RMENU);
  }

  void handleShortcuts()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    bool control = controlDown();
    bool shift = shiftDown();
    bool alt = altDown();
    bool handled = true;
    if (alt && g_sdk->KeyHit(KEY_RETURN))
      actionToggleFullscreen();
    else if (alt && g_sdk->KeyHit(KEY_LEFT))
      actionHelpPrevious();
    else if (alt && g_sdk->KeyHit(KEY_RIGHT))
      actionHelpNext();
    else if (control && g_sdk->KeyHit(KEY_N))
      actionNew();
    else if (control && g_sdk->KeyHit(KEY_O))
      actionOpen();
    else if (control && alt && g_sdk->KeyHit(KEY_S))
      actionSaveAll();
    else if (control && shift && g_sdk->KeyHit(KEY_S))
      actionSaveAs();
    else if (control && g_sdk->KeyHit(KEY_S))
      actionSave();
    else if (control && shift && g_sdk->KeyHit(KEY_W))
      actionCloseAll();
    else if (control && g_sdk->KeyHit(KEY_W))
      actionClose();
    else if (control && shift && g_sdk->KeyHit(KEY_TAB))
      actionPreviousTab();
    else if (control && g_sdk->KeyHit(KEY_TAB))
      actionNextTab();
    else if (control && g_sdk->KeyHit(KEY_Q))
      actionExit();
    else if (g_sdk->KeyHit(KEY_F5))
      actionRun();
    else if (control && g_sdk->KeyHit(KEY_SPACE))
      openCompletion(true);
    else if (control && g_sdk->KeyHit(KEY_F))
      openFindBar(false);
    else if (control && g_sdk->KeyHit(KEY_H))
      openFindBar(true);
    else if (g_sdk->KeyHit(KEY_F1))
      actionQuickHelp();
    else if (g_sdk->KeyHit(KEY_F8))
      actionSymbolBrowser();
    else if (g_sdk->KeyHit(KEY_F3))
    {
      if (!m_findBarOpen)
        openFindBar(false);
      if (m_findBarOpen)
      {
        if (shift)
          doFindPrevious();
        else
          doFindNext();
        focusFindControl(m_findEdit);
      }
    }
    else
      handled = false;
    if (handled)
      m_suppressEditorInput = true;
  }

  void actionFind()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    openFindBar(false);
  }

  void actionReplace()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    openFindBar(true);
  }

  void actionToggleFullscreen()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    g_sessionFullscreenSet = true;
    g_sessionFullscreen = !g_editorFullscreen;
    m_reopenRequested = true;
  }

  void actionRun()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (!canRunActive())
      return;
    if (hasDirtyBasicTabs())
    {
      m_pendingAction = ACTION_RUN;
      m_pendingTab = 0;
      m_pendingPath = "";
      m_dialogKind = DIALOG_CONFIRM_RUN;
      m_messageBox = g_sdk->CreateMessageBox(
          "SteelBasic", "Save changes before running?",
          MESSAGEBOX_YES | MESSAGEBOX_NO | MESSAGEBOX_CANCEL);
      if (!m_messageBox)
      {
        m_dialogKind = DIALOG_NONE;
        cancelPendingAction();
      }
      return;
    }
    startRun();
  }

  void actionBuildExecutable()
  {
    m_buildKind = BUILD_EXECUTABLE;
    actionPackage();
  }

  void actionBuildPackage()
  {
    m_buildKind = BUILD_PACKAGE;
    actionPackage();
  }

  void actionPackage()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (!canRunActive())
      return;
    closeCompletion();
    if (hasDirtyBasicTabs())
    {
      m_pendingAction = ACTION_PACKAGE;
      m_pendingTab = 0;
      m_pendingPath = "";
      m_dialogKind = DIALOG_CONFIRM_PACKAGE;
      m_messageBox = g_sdk->CreateMessageBox(
          "SteelBasic", "Save changes before building?",
          MESSAGEBOX_YES | MESSAGEBOX_NO | MESSAGEBOX_CANCEL);
      if (!m_messageBox)
      {
        m_dialogKind = DIALOG_NONE;
        cancelPendingAction();
      }
      return;
    }
    startPackage();
  }

  bool saveDirtyBasicTabs(PendingAction action)
  {
    for (int i = 1; i <= (int)m_tabs.size(); ++i)
    {
      EditorTab *state = tabAt(i);
      if (!state->text.isDirty() || !editor::isBasicFile(state->name.c_str()))
        continue;
      if (state->name != "")
      {
        irr::core::stringc path = state->name;
        if (!saveTab(i, path.c_str()))
        {
          showError("Could not save file.");
          return false;
        }
      }
      else
      {
        m_pendingAction = action;
        m_pendingTab = i;
        openSaveAsDialog(i);
        return false;
      }
    }
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    m_pendingPath = "";
    return true;
  }

  void continueRunSave()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (saveDirtyBasicTabs(ACTION_RUN))
      startRun();
  }

  void continuePackageSave()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    if (saveDirtyBasicTabs(ACTION_PACKAGE))
      startPackage();
  }

  void startRun()
  {
    EditorTab *state = activeTab();
    if (!state || !canRunActive())
      return;
    irr::core::stringc scriptPath = editor::resolvePath(state->name.c_str(), g_sdk->CurrentDir());
    if (!fileExists(scriptPath.c_str()))
    {
      showError("Could not find script file.");
      return;
    }
    Scripting &scripting = Scripting::Get();
    if (!scripting.Compile(scriptPath.c_str()))
    {
      const irr::core::stringc error = scripting.Error();
      const irr::core::stringc errorFile = scripting.ErrorFile();
      const int errorLine = scripting.ErrorLine();
      const int errorColumn = scripting.ErrorColumn();
      if (errorFile.size() > 0 && errorLine > 0)
        goToFileLine(errorFile, errorLine, errorColumn);
      showError(error.c_str());
      return;
    }
    g_runPath = scriptPath;
    m_runRequested = true;
  }

  void startPackage()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    EditorTab *state = activeTab();
    if (!state || !canRunActive())
      return;
    irr::core::stringc scriptPath = editor::resolvePath(state->name.c_str(), g_sdk->CurrentDir());
    if (!fileExists(scriptPath.c_str()))
    {
      showError("Could not find script file.");
      return;
    }
    const irr::core::stringc initial = editor::defaultPackagePath(scriptPath);
    m_dialogKind = DIALOG_PACKAGE;
    m_fileDialog = g_sdk->CreateFileOpenDialog(
        m_buildKind == BUILD_PACKAGE ? "Build Package" : "Build Executable", NULL);
    if (!m_fileDialog)
    {
      m_dialogKind = DIALOG_NONE;
      cancelPendingAction();
      return;
    }
    m_fileEdit = findChildOfType(m_fileDialog, CONTROL_EDITBOX);
    if (m_fileEdit)
    {
      g_sdk->SetControlText(m_fileEdit, initial.c_str());
      g_sdk->SetEditBoxCursorPos(m_fileEdit, (int)initial.size());
      g_sdk->SetFocusedControl(m_fileEdit);
    }
  }

  void doPackage(const char *rawPath)
  {
    EditorTab *state = activeTab();
    if (!state || !canRunActive())
      return;
    irr::core::stringc scriptPath = editor::resolvePath(state->name.c_str(), g_sdk->CurrentDir());
    if (!fileExists(scriptPath.c_str()))
    {
      showError("Could not find script file.");
      return;
    }
    irr::core::stringc outputPath = editor::resolvePath(rawPath, g_sdk->CurrentDir());
    if (outputPath == "")
    {
      showError("Invalid package destination.");
      return;
    }
#if !(defined(__APPLE__) && defined(__MACH__))
    if (isDirectory(outputPath.c_str()))
    {
      showError("Build destination is a directory.");
      return;
    }
#endif
    outputPath = editor::ensurePackageExtension(outputPath);
    const bool packageMode = m_buildKind == BUILD_PACKAGE;
    irr::core::stringc error;
    const bool ok = packageMode
        ? editor::packageScript(scriptPath, outputPath, error)
        : editor::buildExecutableScript(scriptPath, outputPath, error);
    if (!ok)
    {
      irr::core::stringc errorFile;
      int errorLine = 0;
      int errorColumn = 0;
      if (parseErrorLocation(error, errorFile, errorLine, errorColumn))
        goToFileLine(errorFile, errorLine, errorColumn);
      showError(error.size() > 0
                    ? error.c_str()
                    : (packageMode ? "Could not package script." : "Could not build executable."));
      return;
    }
    setStatus(irr::core::stringc(packageMode ? "Packaged " : "Built ") + outputPath);
    g_sdk->SetFocusedControl(NULL);
    m_suppressEditorInput = true;
  }

  void resizeTabs()
  {
    int w = g_sdk->ScreenWidth();
    int h = g_sdk->ScreenHeight() - m_headerHeight - STATUS_BAR_HEIGHT -
            (m_findBarOpen ? FIND_BAR_HEIGHT : 0);
    if (h < 1)
      h = 1;
    g_sdk->SetControlShape(m_tabbar, 0, m_headerHeight, w, h);
    int tabbarX = g_sdk->ControlX(m_tabbar);
    int tabbarY = g_sdk->ControlY(m_tabbar);
    int n = g_sdk->ControlNumItems(m_tabbar);
    for (int i = 1; i <= n; ++i)
    {
      Control *tab = g_sdk->ControlChild(m_tabbar, i);
      EditorTab *state = tabAt(i);
      if (tab && state)
      {
        int x = tabbarX + g_sdk->ControlX(tab);
        int y = tabbarY + g_sdk->ControlY(tab);
        state->view.setBounds(x, y, g_sdk->ControlWidth(tab), g_sdk->ControlHeight(tab));
      }
    }
    ensureSurface(m_tabs);
  }

  void restoreTabs()
  {
    ensureSurfaceSize();
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
    {
      EditorTab *state = m_tabs[i];
      int idx = g_sdk->AddControlItem(m_tabbar, "<untitled>", 0);
      Control *tab = g_sdk->ControlChild(m_tabbar, idx);
      if (state->isHelp)
      {
        state->view.init(g_sdk, g_helpFont ? g_helpFont : g_fixedsys, &state->text, tab,
                         g_surface, g_surfaceWidth, g_surfaceHeight);
        state->view.setCodeFont(g_fixedsys);
        state->view.setHelpDocument(&m_helpDocument);
      }
      else
      {
        state->view.init(g_sdk, g_fixedsys, &state->text, tab,
                         g_surface, g_surfaceWidth, g_surfaceHeight);
        state->view.setBasicHighlighting(editor::isBasicFile(state->name.c_str()));
      }
      updateTabLabel(idx);
    }
    int active = g_session.activeIndex;
    if (active < 1 || active > (int)m_tabs.size())
      active = helpTabIndex();
    if (active < 1 || active > (int)m_tabs.size())
      active = 1;
    if (m_tabs.size() > 0)
    {
      g_sdk->SelectControlItem(m_tabbar, active);
      g_sdk->SetFocusedControl(NULL);
      m_lastActive = -1;
    }
    if (m_helpCurrentPage != "")
      openHelpPage(m_helpCurrentPage.c_str(), false);
    focusActiveTab();
  }

  void openStartupPaths()
  {
    if (g_startupPaths.size() == 0)
      return;
    irr::core::array<irr::core::stringc> paths = g_startupPaths;
    g_startupPaths.clear();
    const irr::core::stringc firstPath = editor::resolvePath(paths[0].c_str(), g_sdk->CurrentDir());
    for (irr::u32 i = 0; i < paths.size(); ++i)
      openFilePath(paths[i].c_str());
    const int firstIndex = findTabByPath(firstPath);
    if (firstIndex > 0)
      selectTab(firstIndex);
  }

  int addHelpTab()
  {
    int idx = g_sdk->AddControlItem(m_tabbar, "Help", 0);
    Control *tab = g_sdk->ControlChild(m_tabbar, idx);
    EditorTab *state = new EditorTab();
    state->isHelp = true;
    state->name = "Help";
    ensureSurface(m_tabs);
    state->view.init(g_sdk, g_helpFont ? g_helpFont : g_fixedsys, &state->text, tab,
                     g_surface, g_surfaceWidth, g_surfaceHeight);
    state->view.setCodeFont(g_fixedsys);
    state->view.setHelpDocument(&m_helpDocument);
    m_tabs.push_back(state);
    updateTabLabel(idx);
    g_sdk->SelectControlItem(m_tabbar, idx);
    g_sdk->SetFocusedControl(NULL);
    state->view.invalidate();
    m_lastActive = -1;
    openHelpPage("home.md", true);
    return idx;
  }

  int addTab(const char *filename, const char *content, int contentLength = -1)
  {
    int idx = g_sdk->AddControlItem(m_tabbar, "<untitled>", 0);
    Control *tab = g_sdk->ControlChild(m_tabbar, idx);
    EditorTab *state = new EditorTab();
    if (content)
      state->text.loadText(content, contentLength);
    else
      state->text.clear();
    if (filename)
      state->name = filename;
    ensureSurface(m_tabs);
    state->view.init(g_sdk, g_fixedsys, &state->text, tab, g_surface, g_surfaceWidth, g_surfaceHeight);
    state->view.setBasicHighlighting(editor::isBasicFile(state->name.c_str()));
    m_tabs.push_back(state);
    updateTabLabel(idx);
    g_sdk->SelectControlItem(m_tabbar, idx);
    g_sdk->SetFocusedControl(NULL);
    state->view.invalidate();
    m_lastActive = -1;
    updateWindowTitle();
    return idx;
  }

  void focusActiveTab()
  {
    closeCompletion();
    EditorTab *state = activeTab();
    if (state)
    {
      g_sdk->SetFocusedControl(NULL);
      state->view.resetInput();
      state->view.invalidate();
      m_lastActive = -1;
      updateWindowTitle();
    }
  }

  void selectTab(int idx)
  {
    if (!tabAt(idx))
      return;
    g_sdk->SelectControlItem(m_tabbar, idx);
    focusActiveTab();
  }

  void removeTab(int idx)
  {
    EditorTab *state = tabAt(idx);
    if (!state || state->isHelp || idx > g_sdk->ControlNumItems(m_tabbar))
      return;
    irr::core::stringc closedName = state->name != "" ? state->name : irr::core::stringc("<untitled>");
    g_sdk->RemoveControlItem(m_tabbar, idx);
    delete m_tabs[(irr::u32)(idx - 1)];
    m_tabs.erase((irr::u32)(idx - 1));
    int active = activeIndex();
    if (active < 1 || active > (int)m_tabs.size())
    {
      active = 1;
      g_sdk->SelectControlItem(m_tabbar, active);
    }
    focusActiveTab();
    updateWindowTitle();
    setStatus(irr::core::stringc("Closed ") + closedName);
  }

  bool saveTab(int idx, const char *rawPath)
  {
    EditorTab *state = tabAt(idx);
    if (!state || state->isHelp || !rawPath || !rawPath[0])
      return false;
    irr::core::stringc path = editor::resolvePath(rawPath, g_sdk->CurrentDir());
    irr::core::stringc text = state->text.document().getText();
    if (!writeFile(path.c_str(), text))
      return false;
    state->name = path;
    state->view.setBasicHighlighting(editor::isBasicFile(state->name.c_str()));
    state->text.markSaved();
    updateTabLabel(idx);
    updateWindowTitle();
    setStatus(irr::core::stringc("Saved ") + path);
    return true;
  }

  void cancelPendingAction()
  {
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    m_pendingPath = "";
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
      m_tabs[i]->discardAllowed = false;
  }

  void showError(const char *message)
  {
    cancelPendingAction();
    if (message)
      setStatus(message);
    m_dialogKind = DIALOG_MESSAGE;
    m_messageBox = g_sdk->CreateMessageBox("SteelBasic", message, MESSAGEBOX_OK);
    if (!m_messageBox)
      m_dialogKind = DIALOG_NONE;
  }

  void cancelActiveDialog()
  {
    m_suppressEditorInput = true;
    g_sdk->SetFocusedControl(NULL);
    if (m_fileDialog)
    {
      g_sdk->FreeControl(m_fileDialog);
      m_fileDialog = NULL;
    }
    m_fileEdit = NULL;
    if (m_messageBox)
    {
      g_sdk->FreeControl(m_messageBox);
      m_messageBox = NULL;
    }
    m_dialogKind = DIALOG_NONE;
    cancelPendingAction();
  }

  void openOpenDialog(const char *startDir = NULL)
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    cancelPendingAction();
    m_dialogKind = DIALOG_OPEN;
    m_fileDialog = g_sdk->CreateFileOpenDialog("Open File", startDir);
    if (!m_fileDialog)
    {
      m_dialogKind = DIALOG_NONE;
      return;
    }
    m_fileEdit = findChildOfType(m_fileDialog, CONTROL_EDITBOX);
  }

  void openSaveAsDialog(int tabIdx, const char *defaultPath = NULL)
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    EditorTab *state = tabAt(tabIdx);
    if (!state)
    {
      cancelPendingAction();
      return;
    }
    irr::core::stringc initial;
    if (defaultPath && defaultPath[0])
      initial = defaultPath;
    else if (state->name != "")
      initial = state->name;
    else
      initial = editor::resolvePath("untitled.sb", g_sdk->CurrentDir());
    m_pendingTab = tabIdx;
    m_dialogKind = DIALOG_SAVE_AS;
    m_fileDialog = g_sdk->CreateFileOpenDialog("Save As...", NULL);
    if (!m_fileDialog)
    {
      m_dialogKind = DIALOG_NONE;
      cancelPendingAction();
      return;
    }
    m_fileEdit = findChildOfType(m_fileDialog, CONTROL_EDITBOX);
    if (m_fileEdit)
    {
      g_sdk->SetControlText(m_fileEdit, initial.c_str());
      g_sdk->SetEditBoxCursorPos(m_fileEdit, (int)initial.size());
      g_sdk->SetFocusedControl(m_fileEdit);
    }
  }

  void handleFileDialogOkTyped()
  {
    if ((m_dialogKind != DIALOG_SAVE_AS && m_dialogKind != DIALOG_OPEN &&
         m_dialogKind != DIALOG_PACKAGE) ||
        !m_fileEdit)
      return;
    const char *editText = g_sdk->ControlText(m_fileEdit);
    if (!editText || !editText[0])
      return;
    irr::core::stringc path = editor::resolvePath(editText, g_sdk->CurrentDir());
    if (path.size() == 0)
      return;
    DialogKind kind = m_dialogKind;
    char last = path[path.size() - 1];
    if (last == '/' || last == '\\')
      return;
    if (kind != DIALOG_PACKAGE && isDirectory(path.c_str()))
      return;
    Control *dialog = m_fileDialog;
    m_dialogKind = DIALOG_NONE;
    m_suppressEditorInput = true;
    m_fileDialog = NULL;
    m_fileEdit = NULL;
    g_sdk->SetFocusedControl(NULL);
    if (dialog)
      g_sdk->FreeControl(dialog);
    if (kind == DIALOG_SAVE_AS)
      handleSaveAsPath(path.c_str());
    else if (kind == DIALOG_PACKAGE)
      doPackage(path.c_str());
    else
    {
      cancelPendingAction();
      openFilePath(path.c_str());
    }
  }

  void handleSaveAsPath(const char *rawPath)
  {
    if (m_dialogKind != DIALOG_NONE || m_pendingTab <= 0)
      return;
    EditorTab *state = tabAt(m_pendingTab);
    if (!state)
    {
      cancelPendingAction();
      return;
    }
    irr::core::stringc path = editor::resolvePath(rawPath, g_sdk->CurrentDir());
    if (path == "")
    {
      cancelPendingAction();
      return;
    }
    m_pendingPath = path;
    if (state->name == path || !fileExists(path.c_str()))
    {
      finishSaveAs(path.c_str());
      return;
    }
    m_dialogKind = DIALOG_CONFIRM_OVERWRITE;
    m_messageBox = g_sdk->CreateMessageBox("Save As", "File exists. Overwrite?",
                                           MESSAGEBOX_YES | MESSAGEBOX_NO);
    if (!m_messageBox)
    {
      m_dialogKind = DIALOG_NONE;
      cancelPendingAction();
    }
  }

  void finishSaveAs(const char *path)
  {
    PendingAction action = m_pendingAction;
    int tabIdx = m_pendingTab;
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    m_pendingPath = "";
    if (!saveTab(tabIdx, path))
    {
      showError("Could not save file.");
      return;
    }
    resolveAfterSave(action, tabIdx);
  }

  void resolveAfterSave(PendingAction action, int tabIdx)
  {
    switch (action)
    {
    case ACTION_CLOSE_TAB:
      removeTab(tabIdx);
      break;
    case ACTION_CLOSE_ALL:
      continueCloseAll();
      break;
    case ACTION_EXIT:
      continueExit();
      break;
    case ACTION_SAVE_ALL:
      continueSaveAll();
      break;
    case ACTION_RUN:
      continueRunSave();
      break;
    case ACTION_PACKAGE:
      continuePackageSave();
      break;
    default:
      updateWindowTitle();
      break;
    }
  }

  void openFilePath(const char *rawPath, bool showOpenError = true)
  {
    if (!rawPath || !rawPath[0])
      return;
    irr::core::stringc path = editor::resolvePath(rawPath, g_sdk->CurrentDir());
    int existing = findTabByPath(path);
    if (existing > 0)
    {
      removeCleanUntitledTabs();
      existing = findTabByPath(path);
      if (existing > 0)
        selectTab(existing);
      setStatus(irr::core::stringc("Already open: ") + path);
      return;
    }
    irr::core::stringc content;
    if (!readFile(path.c_str(), content))
    {
      if (showOpenError)
        showError("Could not open file.");
      return;
    }
    removeCleanUntitledTabs();
    addTab(path.c_str(), content.c_str(), (int)content.size());
    setStatus(irr::core::stringc("Opened ") + path);
  }

  void goToFileLine(const irr::core::stringc &rawPath, int line, int column)
  {
    if (rawPath.size() == 0)
      return;
    const irr::core::stringc path =
        editor::resolvePath(rawPath.c_str(), g_sdk->CurrentDir());
    int tabIndex = findTabByPath(path);
    if (tabIndex <= 0)
    {
      openFilePath(path.c_str(), false);
      tabIndex = findTabByPath(path);
    }
    if (tabIndex <= 0)
      return;
    selectTab(tabIndex);
    EditorTab *state = tabAt(tabIndex);
    if (!state || state->isHelp)
      return;
    int lineIndex = line > 0 ? line - 1 : 0;
    int lineCount = state->text.document().lineCount();
    if (lineIndex >= lineCount)
      lineIndex = lineCount - 1;
    if (lineIndex < 0)
      lineIndex = 0;
    int columnIndex = column > 0 ? column - 1 : 0;
    int lineLength = state->text.document().lineLength(lineIndex);
    if (columnIndex > lineLength)
      columnIndex = lineLength;
    if (columnIndex < 0)
      columnIndex = 0;
    state->text.setCursor(editor::TextPosition(lineIndex, columnIndex));
    state->view.invalidate();
    state->view.ensureCursorVisible();
  }

  void handleFileSelected(Control *control, const char *path)
  {
    if (!control || control != m_fileDialog)
      return;
    DialogKind kind = m_dialogKind;
    m_fileDialog = NULL;
    m_fileEdit = NULL;
    m_dialogKind = DIALOG_NONE;
    m_suppressEditorInput = true;
    g_sdk->SetFocusedControl(NULL);
    if (!path || !path[0])
    {
      cancelPendingAction();
      return;
    }
    if (kind == DIALOG_OPEN)
    {
      cancelPendingAction();
      openFilePath(path);
    }
    else if (kind == DIALOG_SAVE_AS)
    {
      handleSaveAsPath(path);
    }
    else if (kind == DIALOG_PACKAGE)
    {
      doPackage(path);
    }
    else
      cancelPendingAction();
  }

  void handleFileCancelled(Control *control)
  {
    if (control && m_fileDialog && control != m_fileDialog)
      return;
    m_fileDialog = NULL;
    m_fileEdit = NULL;
    m_dialogKind = DIALOG_NONE;
    m_suppressEditorInput = true;
    g_sdk->SetFocusedControl(NULL);
    cancelPendingAction();
  }

  void showClosePrompt()
  {
    m_dialogKind = DIALOG_CONFIRM_CLOSE;
    m_messageBox = g_sdk->CreateMessageBox("SteelBasic", "Save changes?",
                                           MESSAGEBOX_YES | MESSAGEBOX_NO | MESSAGEBOX_CANCEL);
    if (!m_messageBox)
    {
      m_dialogKind = DIALOG_NONE;
      cancelPendingAction();
    }
  }

  void closePromptYes()
  {
    PendingAction action = m_pendingAction;
    int tabIdx = m_pendingTab;
    EditorTab *state = tabAt(tabIdx);
    if (!state)
    {
      cancelPendingAction();
      return;
    }
    if (state->name != "")
    {
      irr::core::stringc path = state->name;
      if (!saveTab(tabIdx, path.c_str()))
      {
        showError("Could not save file.");
        return;
      }
      m_pendingAction = ACTION_NONE;
      m_pendingTab = 0;
      m_pendingPath = "";
      resolveAfterSave(action, tabIdx);
    }
    else
    {
      openSaveAsDialog(tabIdx);
    }
  }

  void closePromptNo()
  {
    PendingAction action = m_pendingAction;
    int tabIdx = m_pendingTab;
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    m_pendingPath = "";
    EditorTab *state = tabAt(tabIdx);
    if (!state)
      return;
    switch (action)
    {
    case ACTION_CLOSE_TAB:
      removeTab(tabIdx);
      break;
    case ACTION_CLOSE_ALL:
      state->discardAllowed = true;
      continueCloseAll();
      break;
    case ACTION_EXIT:
      state->discardAllowed = true;
      continueExit();
      break;
    default:
      cancelPendingAction();
      break;
    }
  }

  void handleMessageBox(int eventType, Control *control)
  {
    if (!m_messageBox || control != m_messageBox)
      return;
    DialogKind kind = m_dialogKind;
    m_messageBox = NULL;
    m_dialogKind = DIALOG_NONE;
    m_suppressEditorInput = true;
    if (kind == DIALOG_MESSAGE)
    {
      cancelPendingAction();
    }
    else if (kind == DIALOG_CONFIRM_CLOSE)
    {
      if (eventType == CONTROL_MESSAGEBOX_YES)
        closePromptYes();
      else if (eventType == CONTROL_MESSAGEBOX_NO)
        closePromptNo();
      else
        cancelPendingAction();
    }
    else if (kind == DIALOG_CONFIRM_OVERWRITE)
    {
      if (eventType == CONTROL_MESSAGEBOX_YES)
      {
        irr::core::stringc path = m_pendingPath;
        finishSaveAs(path.c_str());
      }
      else if (eventType == CONTROL_MESSAGEBOX_NO)
      {
        int tabIdx = m_pendingTab;
        irr::core::stringc path = m_pendingPath;
        openSaveAsDialog(tabIdx, path.c_str());
      }
      else
      {
        cancelPendingAction();
      }
    }
    else if (kind == DIALOG_CONFIRM_RUN)
    {
      if (eventType == CONTROL_MESSAGEBOX_YES)
      {
        continueRunSave();
      }
      else if (eventType == CONTROL_MESSAGEBOX_NO)
      {
        cancelPendingAction();
        startRun();
      }
      else
      {
        cancelPendingAction();
      }
    }
    else if (kind == DIALOG_CONFIRM_PACKAGE)
    {
      if (eventType == CONTROL_MESSAGEBOX_YES)
      {
        continuePackageSave();
      }
      else if (eventType == CONTROL_MESSAGEBOX_NO)
      {
        cancelPendingAction();
        startPackage();
      }
      else
      {
        cancelPendingAction();
      }
    }
    else
    {
      cancelPendingAction();
    }
  }

  void continueCloseAll()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    for (int i = 1; i <= (int)m_tabs.size(); ++i)
    {
      EditorTab *state = tabAt(i);
      if (state->isHelp)
        continue;
      if (state->text.isDirty() && !state->discardAllowed)
      {
        m_pendingAction = ACTION_CLOSE_ALL;
        m_pendingTab = i;
        showClosePrompt();
        return;
      }
    }
    for (int i = (int)m_tabs.size(); i >= 1; --i)
    {
      EditorTab *state = tabAt(i);
      if (!state || state->isHelp)
        continue;
      g_sdk->RemoveControlItem(m_tabbar, i);
      delete m_tabs[(irr::u32)(i - 1)];
      m_tabs.erase((irr::u32)(i - 1));
    }
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    m_pendingPath = "";
    m_lastActive = -1;
    int helpIndex = helpTabIndex();
    if (helpIndex > 0)
      g_sdk->SelectControlItem(m_tabbar, helpIndex);
    focusActiveTab();
    updateWindowTitle();
    setStatus("Closed all files");
  }

  void continueExit()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    for (int i = 1; i <= (int)m_tabs.size(); ++i)
    {
      EditorTab *state = tabAt(i);
      if (state->isHelp)
        continue;
      if (state->text.isDirty() && !state->discardAllowed)
      {
        m_pendingAction = ACTION_EXIT;
        m_pendingTab = i;
        showClosePrompt();
        return;
      }
    }
    for (irr::u32 i = 0; i < m_tabs.size(); ++i)
      m_tabs[i]->discardAllowed = false;
    m_shouldExit = true;
  }

  void continueSaveAll()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    for (int i = 1; i <= (int)m_tabs.size(); ++i)
    {
      EditorTab *state = tabAt(i);
      if (!state->text.isDirty())
        continue;
      if (state->name != "")
      {
        irr::core::stringc path = state->name;
        if (!saveTab(i, path.c_str()))
        {
          showError("Could not save file.");
          return;
        }
      }
      else
      {
        m_pendingAction = ACTION_SAVE_ALL;
        m_pendingTab = i;
        openSaveAsDialog(i);
        return;
      }
    }
    m_pendingAction = ACTION_NONE;
    m_pendingTab = 0;
    updateWindowTitle();
    setStatus("All files saved");
  }

  void requestCloseTab(int idx, PendingAction action)
  {
    EditorTab *state = tabAt(idx);
    if (!state || state->isHelp)
      return;
    if (state->text.isDirty() && !state->discardAllowed)
    {
      m_pendingAction = action;
      m_pendingTab = idx;
      showClosePrompt();
      return;
    }
    if (action == ACTION_CLOSE_TAB)
      removeTab(idx);
    else if (action == ACTION_CLOSE_ALL)
      continueCloseAll();
    else if (action == ACTION_EXIT)
      continueExit();
  }

  void actionNew()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    addTab(NULL, NULL);
    setStatus("New file");
  }

  void actionOpen()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    openOpenDialog();
  }

  void actionOpenExamples()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    irr::core::stringc examplesDir = g_bindir + "/examples";
    if (!isDirectory(examplesDir.c_str()))
    {
      showError("Could not find examples directory.");
      return;
    }
    openOpenDialog(examplesDir.c_str());
  }

  void actionSave()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    int active = activeIndex();
    EditorTab *state = tabAt(active);
    if (!state || state->isHelp)
      return;
    if (state->name != "")
    {
      irr::core::stringc path = state->name;
      if (!saveTab(active, path.c_str()))
        showError("Could not save file.");
      else
        updateWindowTitle();
    }
    else
    {
      m_pendingAction = ACTION_NONE;
      m_pendingTab = active;
      openSaveAsDialog(active);
    }
  }

  void actionSaveAs()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    int active = activeIndex();
    EditorTab *state = tabAt(active);
    if (!state || state->isHelp)
      return;
    m_pendingAction = ACTION_NONE;
    m_pendingTab = active;
    openSaveAsDialog(active);
  }

  void actionSaveAll()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    continueSaveAll();
  }

  void actionClose()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    requestCloseTab(activeIndex(), ACTION_CLOSE_TAB);
  }

  void actionCloseAll()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    continueCloseAll();
  }

  void actionNextTab()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    int n = (int)m_tabs.size();
    if (n > 0)
    {
      int active = activeIndex();
      active = (active >= 1 && active < n) ? active + 1 : 1;
      selectTab(active);
    }
  }

  void actionPreviousTab()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    int n = (int)m_tabs.size();
    if (n > 0)
    {
      int active = activeIndex();
      active = (active > 1) ? active - 1 : n;
      selectTab(active);
    }
  }

  void actionExit()
  {
    if (m_dialogKind != DIALOG_NONE)
      return;
    continueExit();
  }

  void refreshAfterTextAction(EditorTab *state)
  {
    state->view.invalidate();
    state->view.ensureCursorVisible();
    g_sdk->SetFocusedControl(NULL);
    updateTabLabel(activeIndex());
    updateWindowTitle();
  }

  void actionUndo()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp || !state->text.canUndo())
      return;
    state->text.undo();
    refreshAfterTextAction(state);
  }

  void actionRedo()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp || !state->text.canRedo())
      return;
    state->text.redo();
    refreshAfterTextAction(state);
  }

  void actionCut()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp || !state->text.hasSelection())
      return;
    irr::core::stringc selected = state->text.selectedText();
    g_sdk->CopyToClipboard(selected.c_str());
    state->text.deleteSelection();
    refreshAfterTextAction(state);
  }

  void actionCopy()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp || !state->text.hasSelection())
      return;
    irr::core::stringc selected = state->text.selectedText();
    g_sdk->CopyToClipboard(selected.c_str());
    g_sdk->SetFocusedControl(NULL);
  }

  void actionPaste()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    const char *clipboard = g_sdk->PasteFromClipboard();
    if (!clipboard || !clipboard[0])
      return;
    state->text.insertText(clipboard);
    refreshAfterTextAction(state);
  }

  void actionSelectAll()
  {
    EditorTab *state = activeTab();
    if (!state || state->isHelp)
      return;
    state->text.selectAll();
    state->view.invalidate();
    g_sdk->SetFocusedControl(NULL);
  }

  void handleMenu(int menuId)
  {
    switch (menuId)
    {
    case 101: actionNew(); break;
    case 102: actionOpen(); break;
    case 103: actionSave(); break;
    case 104: actionSaveAs(); break;
    case 105: actionSaveAll(); break;
    case 106: actionClose(); break;
    case 107: actionCloseAll(); break;
    case 108: actionNextTab(); break;
    case 109: actionPreviousTab(); break;
    case 110: actionExit(); break;
    case 201: actionUndo(); break;
    case 202: actionRedo(); break;
    case 203: actionCut(); break;
    case 204: actionCopy(); break;
    case 205: actionPaste(); break;
    case 206: actionSelectAll(); break;
    case 207: actionFind(); return;
    case 208: actionReplace(); return;
    case 301: actionRun(); break;
    case 302: actionBuildExecutable(); break;
    case 303: actionBuildPackage(); break;
    case 304: actionSymbolBrowser(); break;
    case 401: actionHelpHome(); break;
    case 402: actionHelpPrevious(); break;
    case 403: actionHelpNext(); break;
    case 404: actionQuickHelp(); break;
    case 405: actionAbout(); break;
    default: break;
    }
    if (m_dialogKind == DIALOG_NONE)
      g_sdk->SetFocusedControl(NULL);
    m_suppressEditorInput = true;
  }

  void handleButton(int btnId)
  {
    switch (btnId)
    {
    case 101: actionNew(); break;
    case 102: actionOpen(); break;
    case 103: actionSave(); break;
    case 104: actionClose(); break;
    case 207: actionFind(); return;
    case 301: actionRun(); break;
    case 302: actionBuildExecutable(); break;
    case 303: actionBuildPackage(); break;
    case 401: actionHelpHome(); break;
    case 402: actionHelpPrevious(); break;
    case 403: actionHelpNext(); break;
    default: break;
    }
    if (m_dialogKind == DIALOG_NONE)
      g_sdk->SetFocusedControl(NULL);
    m_suppressEditorInput = true;
  }

  void processEvents()
  {
    while (g_sdk->PrepareNextGUIEvent())
    {
      int eventType = g_sdk->GUIEventType();
      Control *eventCtrl = g_sdk->GUIEventControl();
      int menuId = g_sdk->GUIEventMenuId();

      if (eventType == CONTROL_ACTION)
      {
        if (menuId != -1)
        {
          handleMenu(menuId);
        }
        else if (eventCtrl)
        {
          if (handleFindBarAction(eventCtrl))
          {
            int controlType = g_sdk->ControlType(eventCtrl);
            if (controlType == CONTROL_EDITBOX)
              m_suppressEditorInput = true;
          }
          else if (handleSymbolBrowserAction(eventCtrl))
          {
            m_suppressEditorInput = true;
          }
          else
          {
            int controlType = g_sdk->ControlType(eventCtrl);
            if (m_completionOpen && eventCtrl == m_completionList)
            {
              int selected = g_sdk->SelectedControlItem(eventCtrl);
              if (selected >= 0 && selected < (int)m_completionItems.size())
                m_completionSelection = selected;
              acceptCompletion();
              m_suppressEditorInput = true;
            }
            else if (controlType == CONTROL_SCROLLBAR)
            {
              m_suppressEditorInput = true;
              for (irr::u32 i = 0; i < m_tabs.size(); ++i)
              {
                if (m_tabs[i]->view.scrollbarControl() == eventCtrl)
                {
                  m_tabs[i]->view.scrollTo(g_sdk->ControlValue(eventCtrl));
                  break;
                }
                if (m_tabs[i]->view.horizontalScrollbarControl() == eventCtrl)
                {
                  m_tabs[i]->view.scrollToColumn(g_sdk->ControlValue(eventCtrl));
                  break;
                }
              }
            }
            else if (controlType == CONTROL_TABBAR)
            {
              m_suppressEditorInput = true;
              focusActiveTab();
            }
            else if (controlType == CONTROL_BUTTON)
            {
              if (m_fileDialog && g_sdk->ControlParent(eventCtrl) == m_fileDialog)
              {
                if (m_dialogKind == DIALOG_SAVE_AS || m_dialogKind == DIALOG_OPEN ||
                    m_dialogKind == DIALOG_PACKAGE)
                  handleFileDialogOkTyped();
              }
              else
              {
                handleButton(g_sdk->ControlId(eventCtrl));
              }
            }
          }
        }
      }
      else if (eventType == CONTROL_ELEMENT_CLOSED)
      {
        if (m_dialogKind == DIALOG_SYMBOLS)
          handleSymbolWindowClosed();
      }
      else if (eventType == CONTROL_FILESELECTED)
      {
        handleFileSelected(eventCtrl, g_sdk->DialogResult());
      }
      else if (eventType == CONTROL_FILECANCELLED)
      {
        handleFileCancelled(eventCtrl);
      }
      else if (eventType == CONTROL_MESSAGEBOX_YES ||
               eventType == CONTROL_MESSAGEBOX_NO ||
               eventType == CONTROL_MESSAGEBOX_OK ||
               eventType == CONTROL_MESSAGEBOX_CANCEL)
      {
        handleMessageBox(eventType, eventCtrl);
      }
    }
  }

  void handleEscape()
  {
    if (m_dialogKind == DIALOG_SYMBOLS)
    {
      closeSymbolBrowser();
      return;
    }
    if (m_dialogKind == DIALOG_OPEN || m_dialogKind == DIALOG_SAVE_AS ||
        m_dialogKind == DIALOG_PACKAGE)
    {
      cancelActiveDialog();
      return;
    }
    if (m_dialogKind != DIALOG_NONE)
      return;
    Control *focused = g_sdk->FocusedControl();
    if (focused)
    {
      int type = g_sdk->ControlType(focused);
      if (type == CONTROL_MENU || type == CONTROL_WINDOW || type == CONTROL_EDITBOX ||
          type == CONTROL_TABBAR || type == CONTROL_BUTTON || type == CONTROL_TOOLBAR)
      {
        g_sdk->SetFocusedControl(NULL);
        return;
      }
    }
  }

  void drawFrame()
  {
    if (m_dialogKind == DIALOG_NONE && !g_sdk->ButtonDown(BUTTON_LEFT))
    {
      Control *focused = g_sdk->FocusedControl();
      if (focused)
      {
        int type = g_sdk->ControlType(focused);
        if (type == CONTROL_TABBAR || type == CONTROL_BUTTON || type == CONTROL_TOOLBAR ||
            type == CONTROL_LISTBOX)
          g_sdk->SetFocusedControl(NULL);
      }
      if (m_findBarOpen && g_sdk->FocusedControl() == NULL)
        focusFindControl(m_findEdit);
    }

    resizeTabs();

    int activeIdx = activeIndex();
    EditorTab *active = tabAt(activeIdx);
    if (active)
    {
      int now = g_sdk->Millisecs();
      active->view.prepare();
      if (activeIdx != m_lastActive)
      {
        m_lastActive = activeIdx;
        active->view.resetInput();
        active->view.invalidate();
        if (!active->isHelp)
          active->view.ensureCursorVisible();
        updateWindowTitle();
        closeCompletion();
      }
      Control *focused = g_sdk->FocusedControl();
      int focusType = focused ? g_sdk->ControlType(focused) : 0;
      bool modalOpen = m_dialogKind != DIALOG_NONE;
      bool guiModalFocus = focusType == CONTROL_MENU || focusType == CONTROL_WINDOW || focusType == CONTROL_EDITBOX;
      if (m_completionOpen && (modalOpen || guiModalFocus || m_findBarOpen || active->isHelp))
        closeCompletion();
      bool editorInput = !modalOpen && !guiModalFocus && !m_suppressEditorInput && !m_findBarOpen;
      bool keyboardFocus = editorInput && (active->isHelp || focusType != CONTROL_SCROLLBAR);
      if (editorInput)
        active->view.handleMouse(now);
      else
        active->view.resetInput();

      bool completionWasOpen = m_completionOpen;
      const unsigned int revisionBefore = active->text.document().revision();
      bool completionKeyHandled = false;
      if (m_completionOpen && !modalOpen && !guiModalFocus && !m_findBarOpen && !active->isHelp)
      {
        if (g_sdk->KeyHit(KEY_UP))
        {
          moveCompletionSelection(-1);
          completionKeyHandled = true;
        }
        else if (g_sdk->KeyHit(KEY_DOWN))
        {
          moveCompletionSelection(1);
          completionKeyHandled = true;
        }
        else if (g_sdk->KeyHit(KEY_RETURN) || g_sdk->KeyHit(KEY_TAB))
        {
          acceptCompletion();
          completionKeyHandled = true;
        }
        else if (g_sdk->KeyHit(KEY_ESC))
        {
          closeCompletion();
          completionKeyHandled = true;
        }
      }
      if (completionKeyHandled)
      {
        m_suppressEditorInput = true;
        keyboardFocus = false;
        active->view.resetInput();
      }
      else
      {
        active->view.handleKeyboard(keyboardFocus, now);
        if (completionWasOpen)
        {
          if (m_completionOpen)
          {
            active->view.prepare();
            updateOpenCompletion();
          }
        }
        else if (editorInput && keyboardFocus && !active->isHelp &&
                 active->text.document().revision() != revisionBefore)
        {
          active->view.prepare();
          const char *typed = g_sdk->InputText();
          bool endsWithNameChar = false;
          if (typed && typed[0])
          {
            char last = typed[0];
            for (const char *p = typed; *p; ++p)
              last = *p;
            endsWithNameChar = isIdentifierChar(last);
          }
          if (endsWithNameChar && completionContextValid(active))
          {
            irr::core::stringc prefix;
            getCompletionPrefix(active, prefix);
            if (prefix.size() >= 2)
              openCompletion(false);
          }
        }
      }
      irr::core::stringc helpLink = active->view.takeHelpLink();
      if (helpLink.size() > 0)
      {
        if (helpLink == "@examples")
          actionOpenExamples();
        else
        {
          irr::core::stringc resolved =
              editor::resolveHelpPage(m_helpCurrentPage.c_str(), helpLink.c_str());
          if (resolved.size() > 0)
            openHelpPage(resolved.c_str(), true);
        }
        active->view.prepare();
      }
      if (!active->isHelp && active->shownDirty != active->text.isDirty())
        updateTabLabel(activeIdx);
      active->view.prepare();
      active->view.renderIfNeeded(g_surface, keyboardFocus && !active->isHelp, now);
    }
    m_suppressEditorInput = false;
    updateStatus();

    g_sdk->ClearScreen(g_sdk->RGB(40, 40, 40));
    g_sdk->DrawGUI();
    g_sdk->RefreshScreen();
  }
};

static void clearEditorSession()
{
  for (irr::u32 i = 0; i < g_session.tabs.size(); ++i)
    delete g_session.tabs[i];
  g_session.tabs.clear();
  g_session.activeIndex = 1;
  g_session.helpHistory.clear();
  g_session.helpHistoryIndex = -1;
  g_session.helpCurrentPage = "";
  g_session.statusMessage = "";
  g_sessionFullscreenSet = false;
  g_sessionFullscreen = false;
}

extern "C"
{

  int editor_load(SteelBasicSDK *sdk, const char *bindir)
  {
    g_sdk = sdk;
    g_bindir = bindir ? bindir : "";
    return STEELBASIC_SDK_VERSION;
  }

  void editor_queue_open_path(const char *path)
  {
    if (path && path[0])
      g_startupPaths.push_back(irr::core::stringc(path));
  }

  const char *editor_current_run_script()
  {
    return g_runPath.c_str();
  }

  void editor_set_status_message(const char *message)
  {
    g_pendingStatus = message ? message : "";
  }

  void editor_set_error_message(const char *message)
  {
    g_pendingError = message ? message : "";
  }

  void editor_set_error_location(const char *file, int line, int column)
  {
    g_pendingErrorFile = file ? file : "";
    g_pendingErrorLine = line;
    g_pendingErrorColumn = column;
  }

  bool editor_is_fullscreen()
  {
    return g_editorFullscreen;
  }

  int editor_run()
  {
    g_fixedsys = NULL;
    g_helpFont = NULL;
    g_surface = NULL;
    g_surfaceWidth = 0;
    g_surfaceHeight = 0;

    const irr::core::stringc configPath = g_bindir + "/editor/config.ini";
    g_sdk->LoadIni(configPath.c_str());
    bool fullscreen = parseConfigBool(g_sdk->IniGet("display", "fullscreen"), false);
    if (g_sessionFullscreenSet)
      fullscreen = g_sessionFullscreen;
    int width = parseConfigInt(g_sdk->IniGet("display", "width"), 640);
    int height = parseConfigInt(g_sdk->IniGet("display", "height"), 480);
    int depth = parseConfigInt(g_sdk->IniGet("display", "depth"), 0);
    const bool toolbarVisible = parseConfigBool(g_sdk->IniGet("display", "toolbar"), false);
    g_sdk->ParseIni("");
    const int desktopWidth = (fullscreen && width == 0) ? g_sdk->DesktopWidth() : 0;
    const int desktopHeight = (fullscreen && height == 0) ? g_sdk->DesktopHeight() : 0;
    const editor::DisplayConfig display =
        editor::resolveDisplayConfig(width, height, fullscreen, desktopWidth, desktopHeight);
    width = display.width;
    height = display.height;
    if (depth <= 0)
      depth = g_sdk->DesktopDepth();
    g_editorFullscreen = fullscreen;

    g_sdk->OpenScreen(width, height, depth, fullscreen ? SCREEN_FULLSCREEN : SCREEN_RESIZABLE);
    if (display.maximize)
      g_sdk->MaximizeWindow();
    g_sdk->SetScreenFPS(EDITOR_FPS_LIMIT);
    g_sdk->SetCursorVisible(true);
    g_sdk->SetScreenTitle("SteelBasic - <untitled>");

    Font *uiFont = g_sdk->LoadFont((g_bindir + "/editor/mssans.xml").c_str());
    g_fixedsys = g_sdk->LoadFont((g_bindir + "/editor/fixedsys.xml").c_str());
    g_helpFont = g_sdk->LoadFont((g_bindir + "/editor/verdana.xml").c_str());
    g_sdk->SetControlFont(NULL, uiFont);

    g_sdk->SetSkinColor(SKINCOLOR_WINDOW, g_sdk->RGB(60, 60, 60));
    g_sdk->SetSkinColor(SKINCOLOR_3D_FACE, g_sdk->RGB(50, 50, 50));
    g_sdk->SetSkinColor(SKINCOLOR_3D_DARK_SHADOW, g_sdk->RGB(30, 30, 30));
    g_sdk->SetSkinColor(SKINCOLOR_3D_SHADOW, g_sdk->RGB(40, 40, 40));
    g_sdk->SetSkinColor(SKINCOLOR_3D_HIGH_LIGHT, g_sdk->RGB(72, 72, 72));
    g_sdk->SetSkinColor(SKINCOLOR_3D_LIGHT, g_sdk->RGB(80, 80, 80));
    g_sdk->SetSkinColor(SKINCOLOR_BUTTON_TEXT, g_sdk->RGB(210, 210, 210));
    g_sdk->SetSkinColor(SKINCOLOR_GRAY_TEXT, g_sdk->RGB(120, 120, 120));
    g_sdk->SetSkinColor(SKINCOLOR_HIGH_LIGHT, g_sdk->RGB(80, 120, 180));
    g_sdk->SetSkinColor(SKINCOLOR_HIGH_LIGHT_TEXT, g_sdk->RGB(245, 245, 245));
    g_sdk->SetSkinColor(SKINCOLOR_WINDOW_SYMBOL, g_sdk->RGB(200, 200, 200));
    g_sdk->SetSkinColor(SKINCOLOR_GRAY_WINDOW_SYMBOL, g_sdk->RGB(100, 100, 100));
    g_sdk->SetSkinColor(SKINCOLOR_EDITABLE, g_sdk->RGB(0, 0, 0));
    g_sdk->SetSkinColor(SKINCOLOR_FOCUSED_EDITABLE, g_sdk->RGB(10, 10, 10));
    g_sdk->SetSkinColor(SKINCOLOR_GRAY_EDITABLE, g_sdk->RGB(20, 20, 20));
    g_sdk->SetSkinColor(SKINCOLOR_SCROLLBAR, g_sdk->RGB(40, 40, 40));
    g_sdk->SetSkinColor(SKINCOLOR_ACTIVE_CAPTION, g_sdk->RGB(210, 210, 210));
    g_sdk->SetSkinColor(SKINCOLOR_INACTIVE_CAPTION, g_sdk->RGB(140, 140, 140));
    g_sdk->SetSkinColor(SKINCOLOR_TOOLTIP_BACKGROUND, g_sdk->RGB(70, 70, 70));
    g_sdk->SetSkinColor(SKINCOLOR_TOOLTIP, g_sdk->RGB(220, 220, 220));
    g_sdk->SetSkinColor(SKINCOLOR_ACTIVE_BORDER, g_sdk->RGB(38, 38, 38));
    g_sdk->SetSkinColor(SKINCOLOR_INACTIVE_BORDER, g_sdk->RGB(32, 32, 32));
    g_sdk->SetSkinColor(SKINCOLOR_APP_WORKSPACE, g_sdk->RGB(40, 40, 40));
    g_sdk->SetSkinColor(SKINCOLOR_ICON, g_sdk->RGB(200, 200, 200));
    g_sdk->SetSkinColor(SKINCOLOR_ICON_HIGH_LIGHT, g_sdk->RGB(255, 255, 255));

    Control *mainMenu = g_sdk->CreateMenu("", NULL);

    static const char *const fileLabels[] = {
        "New", "Open", "Save", "Save As...", "Save All", "Close",
        "Close All", "Next File", "Previous File", "Exit"};
    int fileShortcutColumn =
        maxMenuLabelWidth(uiFont, fileLabels, 10) + 20;
    Control *fileMenu = g_sdk->CreateMenu("File", mainMenu);
    addMenuItem(fileMenu, uiFont, "New", "Ctrl+N", fileShortcutColumn, 101);
    addMenuItem(fileMenu, uiFont, "Open...", "Ctrl+O", fileShortcutColumn, 102);
    addMenuItem(fileMenu, uiFont, "Save", "Ctrl+S", fileShortcutColumn, 103);
    addMenuItem(fileMenu, uiFont, "Save As...", NULL, fileShortcutColumn, 104);
    addMenuItem(fileMenu, uiFont, "Save All", NULL, fileShortcutColumn, 105);
    g_sdk->AddMenuSeparator(fileMenu);
    addMenuItem(fileMenu, uiFont, "Close", "Ctrl+W", fileShortcutColumn, 106);
    addMenuItem(fileMenu, uiFont, "Close All", NULL, fileShortcutColumn, 107);
    g_sdk->AddMenuSeparator(fileMenu);
    addMenuItem(fileMenu, uiFont, "Next File", "Ctrl+Tab", fileShortcutColumn, 108);
    addMenuItem(fileMenu, uiFont, "Previous File", "Ctrl+Shift+Tab", fileShortcutColumn, 109);
    g_sdk->AddMenuSeparator(fileMenu);
    addMenuItem(fileMenu, uiFont, "Exit", NULL, fileShortcutColumn, 110);

    static const char *const editLabels[] = {
        "Undo", "Redo", "Cut", "Copy", "Paste", "Select All", "Find...",
        "Replace..."};
    int editShortcutColumn =
        maxMenuLabelWidth(uiFont, editLabels, 8) + 20;
    Control *editMenu = g_sdk->CreateMenu("Edit", mainMenu);
    addMenuItem(editMenu, uiFont, "Undo", "Ctrl+Z", editShortcutColumn, 201);
    addMenuItem(editMenu, uiFont, "Redo", "Ctrl+Y", editShortcutColumn, 202);
    g_sdk->AddMenuSeparator(editMenu);
    addMenuItem(editMenu, uiFont, "Cut", "Ctrl+X", editShortcutColumn, 203);
    addMenuItem(editMenu, uiFont, "Copy", "Ctrl+C", editShortcutColumn, 204);
    addMenuItem(editMenu, uiFont, "Paste", "Ctrl+V", editShortcutColumn, 205);
    addMenuItem(editMenu, uiFont, "Select All", "Ctrl+A", editShortcutColumn, 206);
    g_sdk->AddMenuSeparator(editMenu);
    addMenuItem(editMenu, uiFont, "Find...", "Ctrl+F", editShortcutColumn, 207);
    addMenuItem(editMenu, uiFont, "Replace...", "Ctrl+H", editShortcutColumn, 208);

    static const char *const programLabels[] = {
        "Run", "Build Executable", "Symbol Browser"};
    int programShortcutColumn =
        maxMenuLabelWidth(uiFont, programLabels, 3) + 20;
    Control *programMenu = g_sdk->CreateMenu("Program", mainMenu);
    addMenuItem(programMenu, uiFont, "Run", "F5",
                programShortcutColumn, 301);
    addMenuItem(programMenu, uiFont, "Build Executable", NULL,
                programShortcutColumn, 302);
    g_sdk->AddMenuSeparator(programMenu);
    addMenuItem(programMenu, uiFont, "Symbol Browser", "F8",
                programShortcutColumn, 304);

    static const char *const helpLabels[] = {
        "Home", "Previous Page", "Next Page", "Quick Help", "About SteelBasic..."};
    int helpShortcutColumn =
        maxMenuLabelWidth(uiFont, helpLabels, 5) + 20;
    Control *helpMenu = g_sdk->CreateMenu("Help", mainMenu);
    addMenuItem(helpMenu, uiFont, "Home", NULL, helpShortcutColumn, 401);
    addMenuItem(helpMenu, uiFont, "Previous Page", "Alt+Left",
                helpShortcutColumn, 402);
    addMenuItem(helpMenu, uiFont, "Next Page", "Alt+Right",
                helpShortcutColumn, 403);
    g_sdk->AddMenuSeparator(helpMenu);
    addMenuItem(helpMenu, uiFont, "Quick Help", "F1",
                helpShortcutColumn, 404);
    g_sdk->AddMenuSeparator(helpMenu);
    addMenuItem(helpMenu, uiFont, "About SteelBasic...", NULL,
                helpShortcutColumn, 405);

    Control *toolbar = NULL;
    Control *runButton = NULL;
    Control *packageButton = NULL;
    Control *buildPackageButton = NULL;
    Control *helpHomeButton = NULL;
    Control *helpPrevButton = NULL;
    Control *helpNextButton = NULL;
    Texture *runIcon = NULL;
    Texture *packageIcon = NULL;
    Texture *prevIcon = NULL;
    Texture *prevDisabledIcon = NULL;
    Texture *nextIcon = NULL;
    Texture *nextDisabledIcon = NULL;
    if (toolbarVisible)
    {
      Texture *icons[6];
      icons[0] = g_sdk->LoadTexture((g_bindir + "/editor/new.png").c_str());
      icons[1] = g_sdk->LoadTexture((g_bindir + "/editor/open.png").c_str());
      icons[2] = g_sdk->LoadTexture((g_bindir + "/editor/save.png").c_str());
      icons[3] = g_sdk->LoadTexture((g_bindir + "/editor/close.png").c_str());
      icons[4] = g_sdk->LoadTexture((g_bindir + "/editor/find.png").c_str());
      icons[5] = g_sdk->LoadTexture((g_bindir + "/editor/run.png").c_str());
      runIcon = icons[5];

      toolbar = g_sdk->CreateToolbar(NULL);
      for (int i = 0; i < 4; i++)
      {
        g_sdk->AddControlItem(toolbar, "   ", 101 + i);
        Control *btn = g_sdk->ControlChild(toolbar, i + 1);
        if (btn && icons[i])
          g_sdk->SetControlTexture(btn, icons[i], 1);
      }

      g_sdk->AddControlItem(toolbar, "   ", 207);
      Control *findButton = g_sdk->ControlChild(toolbar, 5);
      if (findButton)
      {
        if (icons[4])
          g_sdk->SetControlTexture(findButton, icons[4], 1);
        g_sdk->SetControlTooltip(findButton, "Find (Ctrl+F)");
      }

      g_sdk->AddControlItem(toolbar, "   ", 301);
      runButton = g_sdk->ControlChild(toolbar, 6);
      if (runButton)
      {
        if (icons[5])
          g_sdk->SetControlTexture(runButton, icons[5], 1);
        g_sdk->SetControlTooltip(runButton, "Run (F5)");
      }
      packageIcon = g_sdk->LoadTexture((g_bindir + "/editor/package.png").c_str());
      g_sdk->AddControlItem(toolbar, "   ", 302);
      packageButton = g_sdk->ControlChild(toolbar, 7);
      if (packageButton)
      {
        if (packageIcon)
          g_sdk->SetControlTexture(packageButton, packageIcon, 1);
        g_sdk->SetControlTooltip(packageButton, "Build Executable");
      }

      Texture *homeIcon = g_sdk->LoadTexture((g_bindir + "/editor/home.png").c_str());
      prevIcon = g_sdk->LoadTexture((g_bindir + "/editor/prev.png").c_str());
      nextIcon = g_sdk->LoadTexture((g_bindir + "/editor/next.png").c_str());
      prevDisabledIcon = createDisabledIcon((g_bindir + "/editor/prev.png").c_str());
      nextDisabledIcon = createDisabledIcon((g_bindir + "/editor/next.png").c_str());

      g_sdk->AddControlItem(toolbar, "   ", 401);
      helpHomeButton = g_sdk->ControlChild(toolbar, 8);
      if (helpHomeButton)
      {
        if (homeIcon)
          g_sdk->SetControlTexture(helpHomeButton, homeIcon, 1);
        g_sdk->SetControlTooltip(helpHomeButton, "Home");
      }
      g_sdk->AddControlItem(toolbar, "   ", 402);
      helpPrevButton = g_sdk->ControlChild(toolbar, 9);
      if (helpPrevButton)
      {
        if (prevIcon)
          g_sdk->SetControlTexture(helpPrevButton, prevIcon, 1);
        g_sdk->SetControlTooltip(helpPrevButton, "Previous Page");
      }
      g_sdk->AddControlItem(toolbar, "   ", 403);
      helpNextButton = g_sdk->ControlChild(toolbar, 10);
      if (helpNextButton)
      {
        if (nextIcon)
          g_sdk->SetControlTexture(helpNextButton, nextIcon, 1);
        g_sdk->SetControlTooltip(helpNextButton, "Next Page");
      }

      addToolbarSeparator(toolbar, findButton);
      addToolbarSeparator(toolbar, runButton);
      addToolbarSeparator(toolbar, helpHomeButton);
    }

    int headerHeight = g_sdk->ControlHeight(mainMenu);
    if (toolbar)
      headerHeight += g_sdk->ControlHeight(toolbar);

    Control *tabbar = g_sdk->CreateTabbar(
        0, headerHeight,
        g_sdk->ScreenWidth(), g_sdk->ScreenHeight() - headerHeight - STATUS_BAR_HEIGHT,
        NULL);
    g_sdk->SetTabBarHeight(tabbar, 20);
    g_sdk->SetTabFocusNavigation(0);

    int statusTop = g_sdk->ScreenHeight() - STATUS_BAR_HEIGHT;
    Control *statusBar = g_sdk->CreateText(
        0, statusTop, g_sdk->ScreenWidth(), STATUS_BAR_HEIGHT, "", false, NULL);
    g_sdk->SetControlBackgroundColor(statusBar, g_sdk->RGB(30, 30, 30));
    Control *statusText = g_sdk->CreateText(6, statusTop + 3, 1, 1, "", false, NULL);
    g_sdk->SetControlColor(statusText, g_sdk->RGB(200, 200, 200));
    Control *statusCursor = g_sdk->CreateText(0, statusTop + 3, 1, 1, "", false, NULL);
    g_sdk->SetControlColor(statusCursor, g_sdk->RGB(150, 180, 215));

    Texture *runDisabledIcon = NULL;
    Texture *packageDisabledIcon = NULL;
    if (toolbarVisible)
    {
      runDisabledIcon = createDisabledIcon((g_bindir + "/editor/run.png").c_str());
      packageDisabledIcon = createDisabledIcon((g_bindir + "/editor/package.png").c_str());
    }

    Control *completionList = g_sdk->CreateListBox(0, 0, 10, 10, NULL);
    if (completionList)
    {
      Font *completionFont = uiFont ? uiFont : g_fixedsys;
      if (completionFont)
        g_sdk->SetControlFont(completionList, completionFont);
      g_sdk->SetControlVisible(completionList, false);
    }

    HelpUi helpUi;
    helpUi.menu = helpMenu;
    helpUi.homeButton = helpHomeButton;
    helpUi.prevButton = helpPrevButton;
    helpUi.nextButton = helpNextButton;
    helpUi.prevIcon = prevIcon;
    helpUi.prevDisabledIcon = prevDisabledIcon;
    helpUi.nextIcon = nextIcon;
    helpUi.nextDisabledIcon = nextDisabledIcon;

    int result = EDITOR_RESULT_EXIT;
    {
      EditorApp app(tabbar, programMenu, runButton, runIcon, runDisabledIcon,
                    packageButton, buildPackageButton, packageIcon, packageDisabledIcon, helpUi,
                    statusBar, statusText, statusCursor, uiFont, headerHeight, completionList);
      app.run();
      app.saveToSession();
      if (app.reopenRequested())
        result = EDITOR_RESULT_REOPEN;
      else if (app.runRequested())
        result = EDITOR_RESULT_RUN;
      else
        result = EDITOR_RESULT_EXIT;
    }
    g_sdk->CloseScreen();
    if (result == EDITOR_RESULT_EXIT)
    {
      clearEditorSession();
      g_pendingStatus = "";
      g_pendingError = "";
      g_pendingErrorFile = "";
      g_pendingErrorLine = 0;
      g_pendingErrorColumn = 0;
      g_runPath = "";
    }
    return result;
  }

} // extern "C"
