#include "../_build/sdk/sdk.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <irrString.h>
#include <irrArray.h>

#include "../src/screen.h"
#include "../src/gui.h"
#include "../src/input.h"
#include "text_view.h"
#undef EXPORT
#undef CALL

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#define CALL __stdcall
#else
#define EXPORT
#define CALL
#endif

static ColdSteelSDK *g_sdk = NULL;
static Font *g_fixedsys = NULL;
static irr::core::stringc g_bindir;
static Texture *g_surface = NULL;
static int g_surfaceWidth = 0;
static int g_surfaceHeight = 0;

struct EditorTab
{
  editor::TextEditor text;
  editor::TextView view;
  irr::core::stringc name;
  bool shownDirty;

  EditorTab() : text(), view(), name(), shownDirty(false) {}
};

static EditorTab *tabAt(irr::core::array<EditorTab*> &tabs, int idx)
{
  if (idx <= 0 || idx > (int)tabs.size())
    return NULL;
  return tabs[(irr::u32)(idx - 1)];
}

static void updateTabLabel(Control *tabbar, const irr::core::array<EditorTab*> &tabs, int idx)
{
  if (idx <= 0 || idx > (int)tabs.size())
    return;
  Control *tab = g_sdk->ControlChild(tabbar, idx);
  if (!tab)
    return;
  EditorTab *state = tabs[(irr::u32)(idx - 1)];
  irr::core::stringc label;
  if (state->name != "")
    label = state->name;
  else
    label = "<untitled>";
  state->shownDirty = state->text.isDirty();
  if (state->shownDirty)
    label = irr::core::stringc("* ") + label;
  g_sdk->SetControlText(tab, label.c_str());
}

static void ensureSurface(irr::core::array<EditorTab*> &tabs)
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
  for (irr::u32 i = 0; i < tabs.size(); ++i)
    tabs[i]->view.setRenderTexture(g_surface, g_surfaceWidth, g_surfaceHeight);
}

static int newTab(Control *tabbar, irr::core::array<EditorTab*> &tabs, int headerHeight,
                  const char *filename, const char *content)
{
  int idx = g_sdk->AddControlItem(tabbar, "<untitled>", 0);
  Control *tab = g_sdk->ControlChild(tabbar, idx);
  EditorTab *state = new EditorTab();
  if (content)
    state->text.loadText(content);
  else
    state->text.clear();
  if (filename)
    state->name = filename;
  else
    state->name = "";
  ensureSurface(tabs);
  state->view.init(g_sdk, g_fixedsys, &state->text, tab, g_surface, g_surfaceWidth, g_surfaceHeight);
  tabs.push_back(state);
  updateTabLabel(tabbar, tabs, idx);
  g_sdk->SelectControlItem(tabbar, idx);
  g_sdk->SetFocusedControl(NULL);
  state->view.invalidate();
  if (filename)
  {
    irr::core::stringc title = irr::core::stringc("ColdSteel - ") + filename;
    g_sdk->SetScreenTitle(title.c_str());
  }
  return idx;
}

static void saveTab(Control *tabbar, irr::core::array<EditorTab*> &tabs, int idx, const char *path)
{
  EditorTab *state = tabAt(tabs, idx);
  if (!state)
    return;
  FILE *file = fopen(path, "w");
  if (!file)
    return;
  irr::core::stringc text = state->text.document().getText();
  if (text.size() > 0)
    fwrite(text.c_str(), 1, text.size(), file);
  fclose(file);
  state->name = path;
  state->text.markSaved();
  updateTabLabel(tabbar, tabs, idx);
  irr::core::stringc title = irr::core::stringc("ColdSteel - ") + path;
  g_sdk->SetScreenTitle(title.c_str());
}

static void focusActiveTab(Control *tabbar, irr::core::array<EditorTab*> &tabs)
{
  int active = g_sdk->SelectedControlItem(tabbar);
  EditorTab *state = tabAt(tabs, active);
  if (state)
  {
    g_sdk->SetFocusedControl(NULL);
    state->view.resetInput();
    state->view.invalidate();
  }
}

static void performClose(Control *tabbar, irr::core::array<EditorTab*> &tabs,
                         int headerHeight, int idx)
{
  if (idx <= 0 || idx > (int)tabs.size() || idx > g_sdk->ControlNumItems(tabbar))
    return;
  g_sdk->RemoveControlItem(tabbar, idx);
  delete tabs[(irr::u32)(idx - 1)];
  tabs.erase((irr::u32)(idx - 1));
  if (g_sdk->ControlNumItems(tabbar) == 0)
  {
    newTab(tabbar, tabs, headerHeight, NULL, NULL);
  }
  else
  {
    int active = g_sdk->SelectedControlItem(tabbar);
    if (active == 0)
    {
      active = 1;
      g_sdk->SelectControlItem(tabbar, 1);
    }
    focusActiveTab(tabbar, tabs);
  }
}

static void closeAllTabs(Control *tabbar, irr::core::array<EditorTab*> &tabs, int headerHeight)
{
  g_sdk->RemoveControlItems(tabbar);
  for (irr::u32 i = 0; i < tabs.size(); ++i)
    delete tabs[i];
  tabs.clear();
  newTab(tabbar, tabs, headerHeight, NULL, NULL);
}

static void resizeTabs(Control *tabbar, irr::core::array<EditorTab*> &tabs, int headerHeight)
{
  int w = g_sdk->ScreenWidth();
  int h = g_sdk->ScreenHeight() - headerHeight - 20;
  if (h < 1)
    h = 1;
  g_sdk->SetControlShape(tabbar, 0, headerHeight, w, h);
  int tabbarX = g_sdk->ControlX(tabbar);
  int tabbarY = g_sdk->ControlY(tabbar);
  int n = g_sdk->ControlNumItems(tabbar);
  for (int i = 1; i <= n; ++i)
  {
    Control *tab = g_sdk->ControlChild(tabbar, i);
    EditorTab *state = tabAt(tabs, i);
    if (tab && state)
    {
      int x = tabbarX + g_sdk->ControlX(tab);
      int y = tabbarY + g_sdk->ControlY(tab);
      state->view.setBounds(x, y, g_sdk->ControlWidth(tab), g_sdk->ControlHeight(tab));
    }
  }
  ensureSurface(tabs);
}

static EditorTab *findScrollbarTab(irr::core::array<EditorTab*> &tabs, Control *control,
                                   bool &horizontal)
{
  if (!control)
    return NULL;
  for (irr::u32 i = 0; i < tabs.size(); ++i)
  {
    if (tabs[i]->view.scrollbarControl() == control)
    {
      horizontal = false;
      return tabs[i];
    }
    if (tabs[i]->view.horizontalScrollbarControl() == control)
    {
      horizontal = true;
      return tabs[i];
    }
  }
  return NULL;
}

extern "C"
{

  EXPORT int CALL editor_load(ColdSteelSDK *sdk, const char *bindir)
  {
    g_sdk = sdk;
    g_bindir = bindir ? bindir : "";
    return COLDSTEEL_SDK_VERSION;
  }

  EXPORT void CALL editor_run()
  {
    g_sdk->SetDriver(DRIVER_SOFTWAREFAST);
    g_sdk->OpenScreen(640, 480, g_sdk->DesktopDepth(), SCREEN_RESIZABLE);
    g_sdk->SetScreenFPS(60);
    g_sdk->SetScreenTitle("ColdSteel - <untitled>");

    Font *liberationSans = g_sdk->LoadFont((g_bindir + "/editor/segoe_ui.xml").c_str());
    g_fixedsys = g_sdk->LoadFont((g_bindir + "/editor/fixedsys.xml").c_str());
    g_sdk->SetControlFont(NULL, liberationSans);

    g_sdk->SetSkinColor(SKINCOLOR_WINDOW, g_sdk->RGB(60, 60, 60));
    g_sdk->SetSkinColor(SKINCOLOR_3D_FACE, g_sdk->RGB(50, 50, 50));
    g_sdk->SetSkinColor(SKINCOLOR_3D_DARK_SHADOW, g_sdk->RGB(30, 30, 30));
    g_sdk->SetSkinColor(SKINCOLOR_3D_SHADOW, g_sdk->RGB(40, 40, 40));
    g_sdk->SetSkinColor(SKINCOLOR_3D_HIGH_LIGHT, g_sdk->RGB(72, 72, 72));
    g_sdk->SetSkinColor(SKINCOLOR_3D_LIGHT, g_sdk->RGB(80, 80, 80));
    g_sdk->SetSkinColor(SKINCOLOR_BUTTON_TEXT, g_sdk->RGB(210, 210, 210));
    g_sdk->SetSkinColor(SKINCOLOR_GRAY_TEXT, g_sdk->RGB(120, 120, 120));
    g_sdk->SetSkinColor(SKINCOLOR_HIGH_LIGHT, g_sdk->RGB(80, 120, 180));
    g_sdk->SetSkinColor(SKINCOLOR_HIGH_LIGHT_TEXT, g_sdk->RGB(255, 255, 255));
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
    g_sdk->SetSkinColor(SKINCOLOR_ACTIVE_BORDER, g_sdk->RGB(100, 100, 100));
    g_sdk->SetSkinColor(SKINCOLOR_INACTIVE_BORDER, g_sdk->RGB(50, 50, 50));
    g_sdk->SetSkinColor(SKINCOLOR_APP_WORKSPACE, g_sdk->RGB(40, 40, 40));
    g_sdk->SetSkinColor(SKINCOLOR_ICON, g_sdk->RGB(200, 200, 200));
    g_sdk->SetSkinColor(SKINCOLOR_ICON_HIGH_LIGHT, g_sdk->RGB(255, 255, 255));

    Texture *icons[4];
    icons[0] = g_sdk->LoadTexture((g_bindir + "/editor/new.png").c_str());
    icons[1] = g_sdk->LoadTexture((g_bindir + "/editor/open.png").c_str());
    icons[2] = g_sdk->LoadTexture((g_bindir + "/editor/save.png").c_str());
    icons[3] = g_sdk->LoadTexture((g_bindir + "/editor/close.png").c_str());

    Control *mainMenu = g_sdk->CreateMenu("", NULL);

    Control *fileMenu = g_sdk->CreateMenu("File", mainMenu);
    g_sdk->AddControlItem(fileMenu, "New", 101);
    g_sdk->AddControlItem(fileMenu, "Open", 102);
    g_sdk->AddControlItem(fileMenu, "Save", 103);
    g_sdk->AddControlItem(fileMenu, "Save As...", 104);
    g_sdk->AddControlItem(fileMenu, "Save All", 105);
    g_sdk->AddMenuSeparator(fileMenu);
    g_sdk->AddControlItem(fileMenu, "Close", 106);
    g_sdk->AddControlItem(fileMenu, "Close All", 107);
    g_sdk->AddMenuSeparator(fileMenu);
    g_sdk->AddControlItem(fileMenu, "Next File", 108);
    g_sdk->AddControlItem(fileMenu, "Previous File", 109);
    g_sdk->AddMenuSeparator(fileMenu);
    g_sdk->AddControlItem(fileMenu, "Exit", 110);

    g_sdk->CreateMenu("Edit", mainMenu);
    g_sdk->CreateMenu("Program", mainMenu);
    g_sdk->CreateMenu("Help", mainMenu);

    Control *toolbar = g_sdk->CreateToolbar(NULL);
    for (int i = 0; i < 4; i++)
    {
      g_sdk->AddControlItem(toolbar, "   ", 101 + i);
      Control *btn = g_sdk->ControlChild(toolbar, i + 1);
      if (btn && icons[i])
        g_sdk->SetControlTexture(btn, icons[i], 1);
    }

    int headerHeight = g_sdk->ControlHeight(mainMenu) + g_sdk->ControlHeight(toolbar);

    Control *tabbar = g_sdk->CreateTabbar(
        0, headerHeight,
        g_sdk->ScreenWidth(), g_sdk->ScreenHeight() - headerHeight - 20,
        NULL);
    g_sdk->SetTabBarHeight(tabbar, 20);
    g_sdk->SetTabFocusNavigation(0);

    irr::core::array<EditorTab*> tabs;

    int dialogState = 0;
    bool fileDialogOpen = false;
    int dialogTabIdx = 0;
    irr::core::stringc dialogFilename;
    bool dialogCloseAfter = false;

    newTab(tabbar, tabs, headerHeight, NULL, NULL);

    bool shouldExit = false;
    int lastActive = -1;

    while (!g_sdk->ScreenShouldClose() && !g_sdk->KeyHit(KEY_ESC) && !shouldExit)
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
            if (menuId == 101)
            {
              newTab(tabbar, tabs, headerHeight, NULL, NULL);
            }
            else if (menuId == 102)
            {
              fileDialogOpen = true;
              g_sdk->CreateFileOpenDialog("Open File", NULL);
            }
            else if (menuId == 103)
            {
              int active = g_sdk->SelectedControlItem(tabbar);
              EditorTab *state = tabAt(tabs, active);
              if (state)
              {
                if (state->name != "")
                  saveTab(tabbar, tabs, active, state->name.c_str());
                else
                {
                  dialogState = 1;
                  dialogTabIdx = active;
                  dialogCloseAfter = false;
                  fileDialogOpen = true;
                  g_sdk->CreateFileOpenDialog("Save As...", NULL);
                }
              }
            }
            else if (menuId == 104)
            {
              int active = g_sdk->SelectedControlItem(tabbar);
              if (tabAt(tabs, active))
              {
                dialogState = 1;
                dialogTabIdx = active;
                dialogCloseAfter = false;
                fileDialogOpen = true;
                g_sdk->CreateFileOpenDialog("Save As...", NULL);
              }
            }
            else if (menuId == 105)
            {
              int n = (int)tabs.size();
              for (int i = 1; i <= n; i++)
              {
                EditorTab *state = tabAt(tabs, i);
                if (state && state->text.isDirty() && state->name != "")
                  saveTab(tabbar, tabs, i, state->name.c_str());
              }
            }
            else if (menuId == 106)
            {
              int active = g_sdk->SelectedControlItem(tabbar);
              EditorTab *state = tabAt(tabs, active);
              if (state && state->text.isDirty())
              {
                dialogState = 2;
                dialogTabIdx = active;
                g_sdk->CreateMessageBox("ColdSteel", "Save changes?",
                                        MESSAGEBOX_YES | MESSAGEBOX_NO | MESSAGEBOX_CANCEL);
              }
              else if (state)
              {
                performClose(tabbar, tabs, headerHeight, active);
              }
            }
            else if (menuId == 107)
            {
              closeAllTabs(tabbar, tabs, headerHeight);
            }
            else if (menuId == 108)
            {
              int n = g_sdk->ControlNumItems(tabbar);
              if (n > 0)
              {
                int active = g_sdk->SelectedControlItem(tabbar);
                active = (active < n) ? active + 1 : 1;
                g_sdk->SelectControlItem(tabbar, active);
                focusActiveTab(tabbar, tabs);
              }
            }
            else if (menuId == 109)
            {
              int n = g_sdk->ControlNumItems(tabbar);
              if (n > 0)
              {
                int active = g_sdk->SelectedControlItem(tabbar);
                active = (active > 1) ? active - 1 : n;
                g_sdk->SelectControlItem(tabbar, active);
                focusActiveTab(tabbar, tabs);
              }
            }
            else if (menuId == 110)
            {
              shouldExit = true;
            }
          }
          else if (eventCtrl)
          {
            int controlType = g_sdk->ControlType(eventCtrl);
            if (controlType == CONTROL_SCROLLBAR)
            {
              bool horizontal = false;
              EditorTab *state = findScrollbarTab(tabs, eventCtrl, horizontal);
              if (state)
              {
                if (horizontal)
                  state->view.scrollToColumn(g_sdk->ControlValue(eventCtrl));
                else
                  state->view.scrollTo(g_sdk->ControlValue(eventCtrl));
              }
            }
            else if (controlType == CONTROL_TABBAR)
            {
              focusActiveTab(tabbar, tabs);
            }
            else if (controlType == CONTROL_BUTTON)
            {
              int btnId = g_sdk->ControlId(eventCtrl);
              if (btnId == 101)
                newTab(tabbar, tabs, headerHeight, NULL, NULL);
              else if (btnId == 102)
              {
                fileDialogOpen = true;
                g_sdk->CreateFileOpenDialog("Open File", NULL);
              }
              else if (btnId == 103)
              {
                int active = g_sdk->SelectedControlItem(tabbar);
                EditorTab *state = tabAt(tabs, active);
                if (state)
                {
                  if (state->name != "")
                    saveTab(tabbar, tabs, active, state->name.c_str());
                  else
                  {
                    dialogState = 1;
                    dialogTabIdx = active;
                    dialogCloseAfter = false;
                    fileDialogOpen = true;
                    g_sdk->CreateFileOpenDialog("Save As...", NULL);
                  }
                }
              }
              else if (btnId == 104)
              {
                int active = g_sdk->SelectedControlItem(tabbar);
                EditorTab *state = tabAt(tabs, active);
                if (state && state->text.isDirty())
                {
                  dialogState = 2;
                  dialogTabIdx = active;
                  g_sdk->CreateMessageBox("ColdSteel", "Save changes?",
                                          MESSAGEBOX_YES | MESSAGEBOX_NO | MESSAGEBOX_CANCEL);
                }
                else if (state)
                {
                  performClose(tabbar, tabs, headerHeight, active);
                }
              }

              Control *parent = g_sdk->ControlParent(eventCtrl);
              if (parent)
              {
                const char *parentTitle = g_sdk->ControlText(parent);
                if (parentTitle && strcmp(parentTitle, "Save As...") == 0)
                {
                  Control *nameBox = g_sdk->ControlChild(parent, 8);
                  if (nameBox)
                  {
                    const char *editText = g_sdk->ControlText(nameBox);
                    const char *cwd = g_sdk->CurrentDir();
                    if (editText && editText[0] && strcmp(editText, cwd) != 0)
                    {
                      irr::core::stringc fullPath;
                      if (editText[0] == '/')
                        fullPath = editText;
                      else
                        fullPath = irr::core::stringc(cwd) + "/" + editText;

                      int tabIdx = dialogTabIdx;
                      if (tabIdx > 0)
                      {
                        FILE *test = fopen(fullPath.c_str(), "r");
                        if (test)
                        {
                          fclose(test);
                          dialogState = 3;
                          dialogFilename = fullPath;
                          g_sdk->CreateMessageBox("Save As", "File exists. Overwrite?",
                                                  MESSAGEBOX_YES | MESSAGEBOX_NO);
                        }
                        else
                        {
                          saveTab(tabbar, tabs, tabIdx, fullPath.c_str());
                          if (dialogCloseAfter)
                            performClose(tabbar, tabs, headerHeight, tabIdx);
                          dialogState = 0;
                        }
                        fileDialogOpen = false;
                        g_sdk->FreeControl(parent);
                      }
                    }
                  }
                }
              }
            }
          }
        }
        else if (eventType == CONTROL_FILESELECTED)
        {
          fileDialogOpen = false;
          const char *path = g_sdk->DialogResult();
          if (path && path[0])
          {
            const char *title = g_sdk->ControlText(eventCtrl);
            if (title && strcmp(title, "Save As...") == 0)
            {
              int tabIdx = dialogTabIdx;
              FILE *test = fopen(path, "r");
              if (test)
              {
                fclose(test);
                dialogState = 3;
                dialogFilename = path;
                g_sdk->CreateMessageBox("Save As", "File exists. Overwrite?",
                                        MESSAGEBOX_YES | MESSAGEBOX_NO);
              }
              else
              {
                saveTab(tabbar, tabs, tabIdx, path);
                if (dialogCloseAfter)
                  performClose(tabbar, tabs, headerHeight, tabIdx);
                dialogState = 0;
              }
            }
            else
            {
              FILE *file = fopen(path, "r");
              if (file)
              {
                fseek(file, 0, SEEK_END);
                long len = ftell(file);
                fseek(file, 0, SEEK_SET);
                char *buf = (char *)malloc(len + 1);
                if (buf)
                {
                  fread(buf, 1, len, file);
                  buf[len] = '\0';
                }
                fclose(file);
                newTab(tabbar, tabs, headerHeight, path, buf);
                free(buf);
              }
            }
          }
        }
        else if (eventType == CONTROL_FILECANCELLED)
        {
          fileDialogOpen = false;
          dialogState = 0;
        }
        else if (eventType == CONTROL_MESSAGEBOX_YES)
        {
          if (dialogState == 3)
          {
            int tabIdx = dialogTabIdx;
            saveTab(tabbar, tabs, tabIdx, dialogFilename.c_str());
            if (dialogCloseAfter)
              performClose(tabbar, tabs, headerHeight, tabIdx);
            dialogState = 0;
          }
          else if (dialogState == 2)
          {
            int tabIdx = dialogTabIdx;
            EditorTab *state = tabAt(tabs, tabIdx);
            if (state && state->name != "")
            {
              saveTab(tabbar, tabs, tabIdx, state->name.c_str());
              performClose(tabbar, tabs, headerHeight, tabIdx);
            }
            else
            {
              dialogState = 1;
              dialogTabIdx = tabIdx;
              dialogCloseAfter = true;
              fileDialogOpen = true;
              g_sdk->CreateFileOpenDialog("Save As...", NULL);
            }
            dialogState = 0;
          }
        }
        else if (eventType == CONTROL_MESSAGEBOX_NO)
        {
          if (dialogState == 3)
          {
            dialogState = 1;
            fileDialogOpen = true;
            g_sdk->CreateFileOpenDialog("Save As...", NULL);
          }
          else if (dialogState == 2)
          {
            performClose(tabbar, tabs, headerHeight, dialogTabIdx);
            dialogState = 0;
          }
        }
        else if (eventType == CONTROL_MESSAGEBOX_CANCEL)
        {
          if (dialogState != 0)
            dialogState = 0;
        }
      }

      if (!fileDialogOpen && dialogState == 0 && !g_sdk->ButtonDown(BUTTON_LEFT))
      {
        Control *focused = g_sdk->FocusedControl();
        if (focused)
        {
          int type = g_sdk->ControlType(focused);
          if (type == CONTROL_TABBAR || type == CONTROL_BUTTON || type == CONTROL_TOOLBAR)
            g_sdk->SetFocusedControl(NULL);
        }
      }

      resizeTabs(tabbar, tabs, headerHeight);

      int activeIdx = g_sdk->SelectedControlItem(tabbar);
      EditorTab *active = tabAt(tabs, activeIdx);
      if (active)
      {
        int now = g_sdk->Millisecs();
        active->view.prepare();
        if (activeIdx != lastActive)
        {
          lastActive = activeIdx;
          active->view.resetInput();
          active->view.invalidate();
          active->view.ensureCursorVisible();
        }
        Control *focused = g_sdk->FocusedControl();
        int focusType = focused ? g_sdk->ControlType(focused) : 0;
        bool modalOpen = dialogState != 0 || fileDialogOpen;
        bool guiModalFocus = focusType == CONTROL_MENU || focusType == CONTROL_WINDOW || focusType == CONTROL_EDITBOX;
        bool editorInput = !modalOpen && !guiModalFocus;
        bool keyboardFocus = editorInput && focusType != CONTROL_SCROLLBAR;
        if (editorInput)
          active->view.handleMouse(now);
        else
          active->view.resetInput();
        active->view.handleKeyboard(keyboardFocus, now);
        if (active->shownDirty != active->text.isDirty())
          updateTabLabel(tabbar, tabs, activeIdx);
        active->view.prepare();
        active->view.renderIfNeeded(g_surface, keyboardFocus, now);
      }

      g_sdk->ClearScreen(g_sdk->RGB(40, 40, 40));
      g_sdk->DrawGUI();
      g_sdk->RefreshScreen();
    }

    for (irr::u32 i = 0; i < tabs.size(); ++i)
      delete tabs[i];
    tabs.clear();
    g_sdk->CloseScreen();
  }

} // extern "C"
