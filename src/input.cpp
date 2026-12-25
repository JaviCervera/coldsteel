#include "core.h"
#include "input.h"
#include "math.h"
#include "screen.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

extern "C"
{

  struct Joystick
  {
    SJoystickInfo info;
    SEvent::SJoystickEvent event;
  };

  static int _mouseXSpeed, _mouseYSpeed;
  static int _lastMouseX = 0, _lastMouseY = 0;
  static int _wheel = 0;
  static bool _mouseButton[3];
  static bool _mouseButtonHit[3];
  static bool _mouseButtonWasHit[3];
  static bool _key[irr::KEY_KEY_CODES_COUNT];
  static bool _keyHit[irr::KEY_KEY_CODES_COUNT];
  static bool _keyWasHit[irr::KEY_KEY_CODES_COUNT];
  static stringc _inputText;
  static array<Joystick> _joysticks;

  static int _FindJoystickIndex(u8 id);

#ifdef _WIN32
  // Irrlicht's Win32 cursor control relies on GetCursorInfo() flags, which
  // can stay stale after ShowCursor(FALSE). During a script this makes its
  // WM_SETCURSOR handler decrement Windows' per-thread display counter far
  // below -1, and prevents setVisible(true) from ever calling ShowCursor
  // again. Normalize the counter directly so hiding/showing always sticks.
  static void NormalizeCursorVisible()
  {
    int result = ShowCursor(TRUE);
    while (result < 0)
      result = ShowCursor(TRUE);
    while (result > 0)
      result = ShowCursor(FALSE);
  }

  static void NormalizeCursorHidden()
  {
    int result = ShowCursor(FALSE);
    while (result >= 0)
      result = ShowCursor(FALSE);
    while (result < -1)
      result = ShowCursor(TRUE);
  }
#endif

  EXPORT void CALL SetCursorVisible(bool_t visible)
  {
#ifdef _WIN32
    if (visible)
    {
      NormalizeCursorVisible();
      _Device()->getCursorControl()->setVisible(true);
      NormalizeCursorVisible();
    }
    else
    {
      _Device()->getCursorControl()->setVisible(false);
      NormalizeCursorHidden();
    }
#else
    _Device()->getCursorControl()->setVisible(visible);
#endif
  }

  EXPORT void CALL SetCursorPosition(int x, int y)
  {
    _Device()->getCursorControl()->setPosition(_LogicalToScreenX(x), _LogicalToScreenY(y));
  }

  EXPORT int CALL CursorX()
  {
    return _ScreenToLogicalX(_Device()->getCursorControl()->getPosition().X);
  }

  EXPORT int CALL CursorY()
  {
    return _ScreenToLogicalY(_Device()->getCursorControl()->getPosition().Y);
  }

  EXPORT int CALL CursorZ()
  {
    return _wheel;
  }

  EXPORT bool_t CALL ButtonDown(int button)
  {
    return _mouseButton[button];
  }

  EXPORT bool_t CALL ButtonHit(int button)
  {
    return _mouseButtonHit[button];
  }

  EXPORT bool_t CALL KeyDown(int key)
  {
    return _key[key];
  }

  EXPORT bool_t CALL KeyHit(int key)
  {
    return _keyHit[key];
  }

  EXPORT const char *CALL InputText()
  {
    return _inputText.c_str();
  }

  EXPORT int CALL NumJoysticks()
  {
    return _joysticks.size();
  }

  EXPORT const char *CALL JoystickName(int index)
  {
    return _joysticks[index - 1].info.Name.c_str();
  }

  EXPORT int CALL NumJoystickAxes(int index)
  {
    return _joysticks[index - 1].info.Axes;
  }

  EXPORT int CALL NumJoystickButtons(int index)
  {
    return _joysticks[index - 1].info.Buttons;
  }

  EXPORT bool_t CALL JoystickButtonDown(int index, int button)
  {
    return _joysticks[index - 1].event.IsButtonPressed(button);
  }

  EXPORT float CALL JoystickAxis(int index, int axis)
  {
    const float value = _joysticks[index - 1].event.Axis[axis] * 1.0f / 32768;
    const float fixedValue =
        (Abs(value) <= 0.1f) ? 0.0f : (value >= 0.995f) ? 1.0f
                                                        : value;
    return fixedValue;
  }

} // extern "C"

void _ClearInputs()
{
  memset(_keyHit, false, sizeof(_keyHit));
  memset(_mouseButtonHit, false, sizeof(_mouseButtonHit));
  _wheel = 0;
  _inputText = "";
}

void _ResetInputs()
{
  memset(_mouseButton, false, sizeof(_mouseButton));
  memset(_mouseButtonHit, false, sizeof(_mouseButtonHit));
  memset(_mouseButtonWasHit, false, sizeof(_mouseButtonWasHit));
  memset(_key, false, sizeof(_key));
  memset(_keyHit, false, sizeof(_keyHit));
  memset(_keyWasHit, false, sizeof(_keyWasHit));
  _wheel = 0;
  _inputText = "";
}

void _SetCursorMoved()
{
  _mouseXSpeed = CursorX() - _lastMouseX;
  _mouseYSpeed = CursorY() - _lastMouseY;
  _lastMouseX = CursorX();
  _lastMouseY = CursorY();
}

void _SetButtonDown(int button, bool down)
{
  if (down && !_mouseButtonWasHit[button])
    _mouseButtonHit[button] = down;
  _mouseButtonWasHit[button] = down;
  _mouseButton[button] = down;
}

void _SetKeyDown(int key, bool down)
{
  if (down && !_keyWasHit[key])
    _keyHit[key] = down;
  _keyWasHit[key] = down;
  _key[key] = down;
}

void _AddInputChar(wchar_t character)
{
  unsigned int c = (unsigned int)character;
  if (c < 0x20 || c == 0x7F || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
    return;
  if (c < 0x80)
  {
    _inputText.append((char)c);
  }
  else if (c < 0x800)
  {
    _inputText.append((char)(0xC0 | (c >> 6)));
    _inputText.append((char)(0x80 | (c & 0x3F)));
  }
  else if (c < 0x10000)
  {
    _inputText.append((char)(0xE0 | (c >> 12)));
    _inputText.append((char)(0x80 | ((c >> 6) & 0x3F)));
    _inputText.append((char)(0x80 | (c & 0x3F)));
  }
  else
  {
    _inputText.append((char)(0xF0 | (c >> 18)));
    _inputText.append((char)(0x80 | ((c >> 12) & 0x3F)));
    _inputText.append((char)(0x80 | ((c >> 6) & 0x3F)));
    _inputText.append((char)(0x80 | (c & 0x3F)));
  }
}

void _SetJoysticks(const array<SJoystickInfo> &joysticks)
{
  _joysticks.clear();
  for (u32 i = 0; i < joysticks.size(); ++i)
  {
    _joysticks.push_back(Joystick());
    _joysticks[i].info = joysticks[i];
  }
}

void _IncCursorWheel(int wheel)
{
  _wheel += wheel;
}

void _SetJoystickEvent(const SEvent::SJoystickEvent &event)
{
  int index = _FindJoystickIndex(event.Joystick);
  if (index != -1)
    _joysticks[index].event = event;
}

static int _FindJoystickIndex(u8 id)
{
  for (u32 i = 0; i < _joysticks.size(); ++i)
    if (_joysticks[i].info.Joystick == id)
      return i;
  return -1;
}
