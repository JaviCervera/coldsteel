#include "color.h"
#include "core.h"
#include "gui.h"
#include "screen.h"

#include "../lib/irrlicht190_ogles/source/Irrlicht/CGUIEditBox.h"
#include "../lib/irrlicht190_ogles/include/IGUIFileOpenDialog.h"

struct CursorAccess : CGUIEditBox
{
  static s32 get(CGUIEditBox *box) { return static_cast<CursorAccess*>(box)->CursorPos; }
  static void set(CGUIEditBox *box, s32 pos)
  {
    static_cast<CursorAccess*>(box)->CursorPos = pos;
    static_cast<CursorAccess*>(box)->calculateScrollPos();
  }
};

struct ReadOnlyEditBox : CGUIEditBox
{
  ReadOnlyEditBox(const wchar_t *text, bool border, IGUIEnvironment *environment,
                  IGUIElement *parent, s32 id, const core::rect<s32> &rectangle)
      : CGUIEditBox(text, border, environment, parent, id, rectangle) {}

  virtual bool OnEvent(const SEvent &event)
  {
    if (event.EventType == EET_KEY_INPUT_EVENT && event.KeyInput.PressedDown)
    {
      const SEvent::SKeyInput &key = event.KeyInput;
      if (key.Key == KEY_RETURN || key.Key == KEY_BACK || key.Key == KEY_DELETE)
        return true;
      if (key.Control && (key.Key == KEY_KEY_V || key.Key == KEY_KEY_X))
        return true;
      if (key.Char != 0 && !(key.Control && (key.Key == KEY_KEY_C || key.Key == KEY_KEY_A)))
        return true;
    }
    return CGUIEditBox::OnEvent(event);
  }
};

extern "C"
{

  struct Event
  {
    int type;
    IGUIElement *control;
    int menuId;
    Event(int type, IGUIElement *control, int menuId) : type(type), control(control), menuId(menuId) {}
  };

  static array<Event> _events;
  static Event _currentEvent(0, NULL, -1);

  static wchar_t _dialogResultW[1024];
  static char _dialogResult[1024];

  void _SetDialogResult(const wchar_t *filename)
  {
    if (filename)
    {
      wcsncpy(_dialogResultW, filename, 1024);
      _dialogResultW[1023] = 0;
      wcstombs(_dialogResult, _dialogResultW, 1024);
      _dialogResult[1023] = 0;
    }
    else
    {
      _dialogResult[0] = 0;
    }
  }

  IGUIEnvironment *_asGUI();
  IGUIElement *_asResolveParent(IGUIElement *parent);

  EXPORT IGUIElement *CALL CreateButton(int x, int y, int width, int height, const char *text, IGUIElement *parent)
  {
    return _asGUI()->addButton(recti(x, y, x + width, y + height), _asResolveParent(parent), -1, _WSTR(text));
  }

  EXPORT IGUIElement *CALL CreateCheckBox(int x, int y, int width, int height, const char *text, IGUIElement *parent)
  {
    return _asGUI()->addCheckBox(false, recti(x, y, x + width, y + height), _asResolveParent(parent), -1, _WSTR(text));
  }

  EXPORT IGUIElement *CALL CreateComboBox(int x, int y, int width, int height, IGUIElement *parent)
  {
    return _asGUI()->addComboBox(recti(x, y, x + width, y + height), _asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateContextMenu(int x, int y, int width, int height, IGUIElement *parent)
  {
    return _asGUI()->addContextMenu(recti(x, y, x + width, y + height), _asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateEditBox(int x, int y, int width, int height, int type, IGUIElement *parent)
  {
    IGUIEditBox *box;
    if (type == EDITBOX_MULTILINE_READONLY)
    {
      ReadOnlyEditBox *readOnly = new ReadOnlyEditBox(L"", true, _asGUI(), _asResolveParent(parent),
                                                      -1, recti(x, y, x + width, y + height));
      readOnly->drop();
      box = readOnly;
    }
    else
    {
      box = _asGUI()->addEditBox(L"", recti(x, y, x + width, y + height), true, _asResolveParent(parent));
    }
    box->setTextAlignment(EGUIA_UPPERLEFT, EGUIA_UPPERLEFT);
    if (type == EDITBOX_PASSWORD)
      box->setPasswordBox(true, L'*');
    else if (type == EDITBOX_MULTILINE || type == EDITBOX_MULTILINE_READONLY)
      box->setMultiLine(true);
    return box;
  }

  EXPORT IGUIElement *CALL CreateImage(int x, int y, int width, int height, ITexture *texture, IGUIElement *parent)
  {
    IGUIImage *image = _asGUI()->addImage(recti(x, y, x + width, y + height), _asResolveParent(parent));
    image->setImage(texture);
    image->setScaleImage(true);
    return image;
  }

  EXPORT IGUIElement *CALL CreateListBox(int x, int y, int width, int height, IGUIElement *parent)
  {
    return _asGUI()->addListBox(recti(x, y, x + width, y + height), _asResolveParent(parent), -1, true);
  }

  EXPORT IGUIElement *CALL CreateMenu(const char *text, IGUIElement *parent)
  {
    parent = _asResolveParent(parent);
    IGUIContextMenu *menu = (parent->getType() == EGUIET_CONTEXT_MENU || parent->getType() == EGUIET_MENU)
                                ? ((IGUIContextMenu *)parent)->getSubMenu(((IGUIContextMenu *)parent)->addItem(_WSTR(text), -1, true, true))
                                : _asGUI()->addMenu((parent->getType() == EGUIET_WINDOW) ? parent : NULL);
    menu->setText(_WSTR(text));
    return menu;
  }

  EXPORT IGUIElement *CALL CreateScrollbar(int x, int y, int width, int height, bool_t horizontal, int max, int step, IGUIElement *parent)
  {
    IGUIScrollBar *scrollbar = _asGUI()->addScrollBar(horizontal, recti(x, y, x + width, y + height), _asResolveParent(parent));
    scrollbar->setMax(max);
    scrollbar->setSmallStep(step);
    return scrollbar;
  }

  EXPORT IGUIElement *CALL CreateTabbar(int x, int y, int width, int height, IGUIElement *parent)
  {
    return _asGUI()->addTabControl(recti(x, y, x + width, y + height), _asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateText(int x, int y, int width, int height, const char *text, bool_t border, IGUIElement *parent)
  {
    return _asGUI()->addStaticText(_WSTR(text), recti(x, y, x + width, y + height), border, true, _asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateToolbar(IGUIElement *parent)
  {
    return _asGUI()->addToolBar(_asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateWindow(int x, int y, int width, int height, bool_t modal, IGUIElement *parent)
  {
    return _asGUI()->addWindow(recti(x, y, x + width, y + height), modal, NULL, _asResolveParent(parent));
  }

  EXPORT IGUIElement *CALL CreateFileOpenDialog(const char *title, const char *startDir)
  {
    IGUIFileOpenDialog *dialog = _asGUI()->addFileOpenDialog(
        title ? _WSTR(title) : L"Open File",
        true, NULL, -1, false,
        startDir ? (io::path::char_type *)startDir : NULL);
    return dialog;
  }

  EXPORT const char *CALL DialogResult()
  {
    return _dialogResult;
  }

  EXPORT IGUIElement *CALL CreateMessageBox(const char *caption, const char *text, int flags)
  {
    return _asGUI()->addMessageBox(
        _WSTR(caption ? caption : "Message"),
        _WSTR(text ? text : ""),
        true, flags, NULL, -1, NULL);
  }

  EXPORT void CALL FreeControl(IGUIElement *control)
  {
    control->remove();
  }

  EXPORT int CALL ControlType(IGUIElement *control)
  {
    if (!control)
      return 0;
    switch (control->getType())
    {
    case EGUIET_BUTTON: return CONTROL_BUTTON;
    case EGUIET_CHECK_BOX: return CONTROL_CHECKBOX;
    case EGUIET_COMBO_BOX: return CONTROL_COMBOBOX;
    case EGUIET_EDIT_BOX: return CONTROL_EDITBOX;
    case EGUIET_IMAGE: return CONTROL_IMAGE;
    case EGUIET_LIST_BOX: return CONTROL_LISTBOX;
    case EGUIET_CONTEXT_MENU: return CONTROL_MENU;
    case EGUIET_MENU: return CONTROL_MENU;
    case EGUIET_SCROLL_BAR: return CONTROL_SCROLLBAR;
    case EGUIET_TAB_CONTROL: return CONTROL_TABBAR;
    case EGUIET_STATIC_TEXT: return CONTROL_TEXT;
    case EGUIET_TOOL_BAR: return CONTROL_TOOLBAR;
    case EGUIET_WINDOW: return CONTROL_WINDOW;
    default: return 0;
    }
  }

  EXPORT void CALL SetControlEnabled(IGUIElement *control, bool_t enabled)
  {
    control->setEnabled(enabled);
  }

  EXPORT bool_t CALL ControlEnabled(IGUIElement *control)
  {
    return control->isEnabled();
  }

  EXPORT void CALL SetControlVisible(IGUIElement *control, bool_t visible)
  {
    control->setVisible(visible);
  }

  EXPORT bool_t CALL ControlVisible(IGUIElement *control)
  {
    return control->isVisible();
  }

  EXPORT IGUIElement *CALL ControlParent(IGUIElement *control)
  {
    return control->getParent();
  }

  EXPORT int CALL ControlNumChildren(IGUIElement *control)
  {
    return control->getChildren().size() - ((ControlType(control) == CONTROL_TABBAR) ? 2 : 0);
  }

  EXPORT IGUIElement *CALL ControlChild(IGUIElement *control, int index)
  {
    return *(control->getChildren().begin() + (index - 1));
  }

  EXPORT void CALL SetControlShape(IGUIElement *control, int x, int y, int width, int height)
  {
    control->setRelativePosition(recti(x, y, x + width, y + height));
  }

  EXPORT int CALL ControlX(IGUIElement *control)
  {
    return control->getRelativePosition().UpperLeftCorner.X;
  }

  EXPORT int CALL ControlY(IGUIElement *control)
  {
    return control->getRelativePosition().UpperLeftCorner.Y;
  }

  EXPORT int CALL ControlWidth(IGUIElement *control)
  {
    return control->getRelativePosition().getWidth();
  }

  EXPORT int CALL ControlHeight(IGUIElement *control)
  {
    return control->getRelativePosition().getHeight();
  }

  EXPORT void CALL SetControlText(IGUIElement *control, const char *text)
  {
    control->setText(_WSTR(text));
  }

  EXPORT const char *CALL ControlText(IGUIElement *control)
  {
    return _CSTR(control->getText());
  }

  EXPORT void CALL SetControlTooltip(IGUIElement *control, const char *tooltip)
  {
    control->setToolTipText(_WSTR(tooltip));
  }

  EXPORT const char *CALL ControlTooltip(IGUIElement *control)
  {
    return _CSTR(control->getToolTipText().c_str());
  }

  EXPORT void CALL SetControlTexture(IGUIElement *control, ITexture *texture, bool_t alpha)
  {
    switch (ControlType(control))
    {
    case CONTROL_BUTTON:
      ((IGUIButton *)control)->setImage(texture);
      ((IGUIButton *)control)->setUseAlphaChannel(alpha);
      break;
    case CONTROL_IMAGE:
      ((IGUIImage *)control)->setImage(texture);
      ((IGUIImage *)control)->setUseAlphaChannel(alpha);
      break;
    }
  }

  EXPORT void CALL SetControlFont(IGUIElement *control, Font *font)
  {
    IGUIFont *irrfont = (IGUIFont *)font;
    if (control != NULL)
    {
      switch (ControlType(control))
      {
      case CONTROL_BUTTON:
        ((IGUIButton *)control)->setOverrideFont(irrfont);
        break;
      case CONTROL_EDITBOX:
        ((IGUIEditBox *)control)->setOverrideFont(irrfont);
        break;
      case CONTROL_TEXT:
        ((IGUIStaticText *)control)->setOverrideFont(irrfont);
        break;
      }
    }
    else
    {
      _asGUI()->getSkin()->setFont(irrfont);
    }
  }

  EXPORT Font *CALL ControlFont(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_BUTTON:
      return (Font *)((IGUIButton *)control)->getOverrideFont();
    case CONTROL_EDITBOX:
      return (Font *)((IGUIEditBox *)control)->getOverrideFont();
    case CONTROL_TEXT:
      return (Font *)((IGUIStaticText *)control)->getOverrideFont();
    default:
      return NULL;
    }
  }

  EXPORT void CALL SetSkinColor(int which, int color)
  {
    IGUISkin *skin = _asGUI()->getSkin();
    if (skin && which >= 0 && which < EGDC_COUNT)
      skin->setColor((EGUI_DEFAULT_COLOR)which, _Color(color));
  }

  EXPORT int CALL GetSkinColor(int which)
  {
    IGUISkin *skin = _asGUI()->getSkin();
    if (skin && which >= 0 && which < EGDC_COUNT)
      return _IntColor(skin->getColor((EGUI_DEFAULT_COLOR)which));
    return RGB(0, 0, 0);
  }

  EXPORT void CALL SetControlColor(IGUIElement *control, int color)
  {
    switch (ControlType(control))
    {
    case CONTROL_EDITBOX:
      ((IGUIEditBox *)control)->setOverrideColor(_Color(color));
      break;
    case CONTROL_TEXT:
      ((IGUIStaticText *)control)->setOverrideColor(_Color(color));
      break;
    }
  }

  EXPORT void CALL ClearControlColor(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_EDITBOX:
      ((IGUIEditBox *)control)->enableOverrideColor(false);
      break;
    case CONTROL_TEXT:
      ((IGUIStaticText *)control)->enableOverrideColor(false);
      break;
    }
  }

  EXPORT int CALL ControlColor(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_EDITBOX:
      return _IntColor(((IGUIEditBox *)control)->getOverrideColor());
    case CONTROL_TEXT:
      return _IntColor(((IGUIStaticText *)control)->getOverrideColor());
    default:
      return RGB(0, 0, 0);
    }
  }

  EXPORT void CALL SetControlBackgroundColor(IGUIElement *control, int color)
  {
    if (control && ControlType(control) == CONTROL_TEXT)
      ((IGUIStaticText *)control)->setBackgroundColor(_Color(color));
  }

  EXPORT void CALL ClearControlBackgroundColor(IGUIElement *control)
  {
    if (control && ControlType(control) == CONTROL_TEXT)
      ((IGUIStaticText *)control)->setDrawBackground(false);
  }

  EXPORT int CALL ControlBackgroundColor(IGUIElement *control)
  {
    if (control && ControlType(control) == CONTROL_TEXT)
      return _IntColor(((IGUIStaticText *)control)->getBackgroundColor());
    return RGB(0, 0, 0);
  }

  EXPORT int CALL EditBoxCursorPos(IGUIElement *control)
  {
    if (control && control->getType() == EGUIET_EDIT_BOX)
      return CursorAccess::get(static_cast<CGUIEditBox*>(control));
    return 0;
  }

  EXPORT void CALL SetEditBoxCursorPos(IGUIElement *control, int pos)
  {
    if (control && control->getType() == EGUIET_EDIT_BOX)
      CursorAccess::set(static_cast<CGUIEditBox*>(control), pos);
  }

  EXPORT void CALL SetControlChecked(IGUIElement *control, bool_t checked)
  {
    switch (ControlType(control))
    {
    case CONTROL_BUTTON:
      ((IGUIButton *)control)->setPressed(checked);
      break;
    case CONTROL_CHECKBOX:
      ((IGUICheckBox *)control)->setChecked(checked);
      break;
    }
  }

  EXPORT bool_t CALL ControlChecked(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_BUTTON:
      return ((IGUIButton *)control)->isPressed();
    case CONTROL_CHECKBOX:
      return ((IGUICheckBox *)control)->isChecked();
    }
    return false;
  }

  EXPORT void CALL SetScrollbarMax(IGUIElement *control, int max)
  {
    if (control && ControlType(control) == CONTROL_SCROLLBAR)
      ((IGUIScrollBar *)control)->setMax(max);
  }

  EXPORT void CALL SetScrollbarLargeStep(IGUIElement *control, int step)
  {
    if (control && ControlType(control) == CONTROL_SCROLLBAR)
      ((IGUIScrollBar *)control)->setLargeStep(step);
  }

  EXPORT void CALL SetTabBarHeight(IGUIElement *control, int height)
  {
    if (control && ControlType(control) == CONTROL_TABBAR)
      ((IGUITabControl *)control)->setTabHeight(height);
  }

  EXPORT int CALL TabBarHeight(IGUIElement *control)
  {
    if (control && ControlType(control) == CONTROL_TABBAR)
      return ((IGUITabControl *)control)->getTabHeight();
    return 0;
  }

  EXPORT void CALL SetControlValue(IGUIElement *control, int value)
  {
    if (ControlType(control) == CONTROL_SCROLLBAR)
      ((IGUIScrollBar *)control)->setPos(value);
  }

  EXPORT int CALL ControlValue(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_SCROLLBAR:
      return ((IGUIScrollBar *)control)->getPos();
    case CONTROL_TABBAR:
      return ((IGUITabControl *)control)->getActiveTab();
    }
    return 0;
  }

  EXPORT int CALL ControlId(IGUIElement *control)
  {
    return control->getID();
  }

  EXPORT int CALL AddControlItem(IGUIElement *control, const char *text, int id)
  {
    switch (ControlType(control))
    {
    case CONTROL_COMBOBOX:
      return ((IGUIComboBox *)control)->addItem(_WSTR(text)) + 1;
    case CONTROL_MENU:
      return ((IGUIContextMenu *)control)->addItem(_WSTR(text), id) + 1;
    case CONTROL_LISTBOX:
      return ((IGUIListBox *)control)->addItem(_WSTR(text)) + 1;
    case CONTROL_TABBAR:
      ((IGUITabControl *)control)->addTab(_WSTR(text), id);
      return ((IGUITabControl *)control)->getTabCount();
    case CONTROL_TOOLBAR:
    {
      IGUIButton *button = ((IGUIToolBar *)control)->addButton(id, _WSTR(text));
      button->setDrawBorder(false);
      return ControlNumChildren(control);
    }
    }
    return 0;
  }

  EXPORT int CALL ControlNumItems(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_COMBOBOX:
      return ((IGUIComboBox *)control)->getItemCount();
    case CONTROL_MENU:
      return ((IGUIContextMenu *)control)->getItemCount();
    case CONTROL_LISTBOX:
      return ((IGUIListBox *)control)->getItemCount();
    case CONTROL_TABBAR:
      return ((IGUITabControl *)control)->getTabCount();
    case CONTROL_TOOLBAR:
      return ControlNumChildren(control);
    }
    return 0;
  }

  EXPORT void CALL SetControlItemEnabled(IGUIElement *control, int index, bool_t enable)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      ((IGUIContextMenu *)control)->setItemEnabled(index - 1, enable);
      break;
    }
  }

  EXPORT bool_t CALL ControlItemEnabled(IGUIElement *control, int index)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      return ((IGUIContextMenu *)control)->isItemEnabled(index - 1);
    }
    return false;
  }

  EXPORT void CALL SetControlItemChecked(IGUIElement *control, int index, bool_t check)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      ((IGUIContextMenu *)control)->setItemChecked(index - 1, check);
      break;
    case CONTROL_TOOLBAR:
      ((IGUIButton *)ControlChild(control, index - 1))->setPressed(check);
      break;
    }
  }

  EXPORT bool_t CALL ControlItemChecked(IGUIElement *control, int index)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      return ((IGUIContextMenu *)control)->isItemChecked(index - 1);
    case CONTROL_TOOLBAR:
      return ((IGUIButton *)ControlChild(control, index - 1))->isPressed();
    }
    return false;
  }

  EXPORT void CALL SelectControlItem(IGUIElement *control, int index)
  {
    switch (ControlType(control))
    {
    case CONTROL_COMBOBOX:
      ((IGUIComboBox *)control)->setSelected(index - 1);
      break;
    case CONTROL_LISTBOX:
      ((IGUIListBox *)control)->setSelected(index - 1);
      break;
    case CONTROL_TABBAR:
      ((IGUITabControl *)control)->setActiveTab(index - 1);
      break;
    }
  }

  EXPORT int CALL SelectedControlItem(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      return ((IGUIContextMenu *)control)->getSelectedItem();
    case CONTROL_COMBOBOX:
      return ((IGUIComboBox *)control)->getSelected();
    case CONTROL_LISTBOX:
      return ((IGUIListBox *)control)->getSelected();
    case CONTROL_TABBAR:
    {
      s32 idx = ((IGUITabControl *)control)->getActiveTab();
      return (idx >= 0) ? idx + 1 : 0;
    }
    }
    return 0;
  }

  EXPORT void CALL SetControlItemText(IGUIElement *control, int index, const char *text)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      ((IGUIContextMenu *)control)->setItemText(index - 1, _WSTR(text));
      break;
    }
  }

  EXPORT const char *CALL ControlItemText(IGUIElement *control, int index)
  {
    switch (ControlType(control))
    {
    case CONTROL_MENU:
      return _CSTR(((IGUIContextMenu *)control)->getItemText(index - 1));
    }
    return _CSTR(L"");
  }

  EXPORT void CALL RemoveControlItem(IGUIElement *control, int index)
  {
    switch (ControlType(control))
    {
    case CONTROL_COMBOBOX:
      ((IGUIComboBox *)control)->removeItem(index - 1);
      break;
    case CONTROL_MENU:
      ((IGUIContextMenu *)control)->removeItem(index - 1);
      break;
    case CONTROL_LISTBOX:
      ((IGUIListBox *)control)->removeItem(index - 1);
      break;
    case CONTROL_TABBAR:
      ((IGUITabControl *)control)->removeTab(index - 1);
      break;
    }
  }

  EXPORT void CALL RemoveControlItems(IGUIElement *control)
  {
    switch (ControlType(control))
    {
    case CONTROL_COMBOBOX:
      ((IGUIComboBox *)control)->clear();
      break;
    case CONTROL_MENU:
      ((IGUIContextMenu *)control)->removeAllItems();
      break;
    case CONTROL_LISTBOX:
      ((IGUIListBox *)control)->clear();
      break;
    case CONTROL_TABBAR:
      ((IGUITabControl *)control)->clear();
      break;
    }
  }

  EXPORT void CALL AddMenuSeparator(IGUIElement *menu)
  {
    if (ControlType(menu) == CONTROL_MENU)
    {
      ((IGUIContextMenu *)menu)->addSeparator();
    }
  }

  EXPORT void CALL DrawGUI()
  {
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      _Device()->getVideoDriver()->setRenderTarget(_FrameRenderTarget(), false, false, SColor(0, 0, 0, 0));
      _asGUI()->drawAll(false);
    }
    else
      _asGUI()->drawAll();
  }

  EXPORT bool_t CALL PrepareNextGUIEvent()
  {
    if (_events.size() > 0)
    {
      _currentEvent = _events[0];
      _events.erase(0);
      return true;
    }
    else
    {
      return false;
    }
  }

  EXPORT int CALL GUIEventType()
  {
    return _currentEvent.type;
  }

  EXPORT IGUIElement *CALL GUIEventControl()
  {
    return _currentEvent.control;
  }

  EXPORT int CALL GUIEventMenuId()
  {
    return _currentEvent.menuId;
  }

  EXPORT void CALL SetFocusedControl(IGUIElement *control)
  {
    _asGUI()->setFocus(control);
  }

  EXPORT IGUIElement *CALL FocusedControl()
  {
    return _asGUI()->getFocus();
  }

  EXPORT void CALL SetTabFocusNavigation(bool_t accept)
  {
    u32 flags = _asGUI()->getFocusBehavior();
    if (accept)
      flags |= EFF_SET_ON_TAB;
    else
      flags &= ~EFF_SET_ON_TAB;
    _asGUI()->setFocusBehavior(flags);
  }

  EXPORT bool_t CALL TabFocusNavigation()
  {
    return (_asGUI()->getFocusBehavior() & EFF_SET_ON_TAB) != 0;
  }

  IGUIEnvironment *_asGUI()
  {
    return _Device()->getGUIEnvironment();
  }

  IGUIElement *_asResolveParent(IGUIElement *parent)
  {
    return (parent != NULL) ? parent : _Device()->getGUIEnvironment()->getRootGUIElement();
  }

  void _PostEvent(int type, IGUIElement *control, int menuId)
  {
    _events.push_back(Event(type, control, menuId));
  }

  void _ClearGUIEvents()
  {
    _events.clear();
    _currentEvent = Event(0, NULL, -1);
  }

} // extern "C"
