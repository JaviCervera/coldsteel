#include "color.h"
#include "core.h"
#include "gui.h"
#include "input.h"
#include "listener.h"
#include "screen.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
struct SBScreenClientRect
{
  long left;
  long top;
  long right;
  long bottom;
};
extern "C" __declspec(dllimport) int __stdcall GetClientRect(void *hwnd,
                                                              SBScreenClientRect *rect);
extern "C" __declspec(dllimport) int __stdcall MoveWindow(void *hwnd, int x, int y,
                                                           int width, int height,
                                                           int repaint);
#endif

#if defined(__linux__) && !defined(__EMSCRIPTEN__)
// SteelBasic declares its own Font type, which clashes with Xlib's typedef.
#define Font X11Font
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#undef Font
#endif

#include "../lib/irrlicht190_ogles/include/IGUIFileOpenDialog.h"

class EventReceiver : public IEventReceiver
{
  virtual bool OnEvent(const SEvent &event)
  {
    switch (event.EventType)
    {
    case EET_GUI_EVENT:
      switch (event.GUIEvent.EventType)
      {
      case EGET_ELEMENT_FOCUS_LOST:
        _PostEvent(CONTROL_LOSTFOCUS, event.GUIEvent.Caller, -1);
        break;
      case EGET_ELEMENT_HOVERED:
        _PostEvent(CONTROL_ENTER, event.GUIEvent.Caller, -1);
        break;
      case EGET_ELEMENT_LEFT:
        _PostEvent(CONTROL_EXIT, event.GUIEvent.Caller, -1);
        break;
      case EGET_BUTTON_CLICKED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_SCROLL_BAR_CHANGED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_CHECKBOX_CHANGED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_LISTBOX_CHANGED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_LISTBOX_SELECTED_AGAIN:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_TAB_CHANGED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_EDITBOX_ENTER:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_MENU_ITEM_SELECTED:
        _PostEvent(
            CONTROL_ACTION,
            event.GUIEvent.Caller,
            ((IGUIContextMenu *)event.GUIEvent.Caller)->getItemCommandId(((IGUIContextMenu *)event.GUIEvent.Caller)->getSelectedItem()));
        break;
      case EGET_COMBO_BOX_CHANGED:
        _PostEvent(CONTROL_ACTION, event.GUIEvent.Caller, -1);
        break;
      case EGET_FILE_SELECTED:
        _SetDialogResult(((IGUIFileOpenDialog *)event.GUIEvent.Caller)->getFileName());
        _PostEvent(CONTROL_FILESELECTED, event.GUIEvent.Caller, -1);
        break;
      case EGET_DIRECTORY_SELECTED:
        break;
      case EGET_FILE_CHOOSE_DIALOG_CANCELLED:
        _PostEvent(CONTROL_FILECANCELLED, event.GUIEvent.Caller, -1);
        break;
      case EGET_MESSAGEBOX_OK:
        _PostEvent(CONTROL_MESSAGEBOX_OK, event.GUIEvent.Caller, -1);
        break;
      case EGET_MESSAGEBOX_CANCEL:
        _PostEvent(CONTROL_MESSAGEBOX_CANCEL, event.GUIEvent.Caller, -1);
        break;
      case EGET_MESSAGEBOX_YES:
        _PostEvent(CONTROL_MESSAGEBOX_YES, event.GUIEvent.Caller, -1);
        break;
      case EGET_MESSAGEBOX_NO:
        _PostEvent(CONTROL_MESSAGEBOX_NO, event.GUIEvent.Caller, -1);
        break;
      case EGET_ELEMENT_CLOSED:
        _PostEvent(CONTROL_ELEMENT_CLOSED, NULL, -1);
        break;
      default:
        break;
      }
      break;
    case EET_JOYSTICK_INPUT_EVENT:
      _SetJoystickEvent(event.JoystickEvent);
      break;
    case EET_KEY_INPUT_EVENT:
      _SetKeyDown(event.KeyInput.Key, event.KeyInput.PressedDown);
      if (event.KeyInput.PressedDown)
        _AddInputChar(event.KeyInput.Char);
#ifndef STEELBASIC_RUNTIME_ONLY
      if (event.KeyInput.PressedDown && event.KeyInput.Key == KEY_X &&
          (KeyDown(KEY_MENU) || KeyDown(KEY_LMENU) || KeyDown(KEY_RMENU)))
        _RequestEditorScriptAbort();
#endif
      break;
    case EET_MOUSE_INPUT_EVENT:
      switch (event.MouseInput.Event)
      {
      case EMIE_MOUSE_MOVED:
        _SetCursorMoved();
        break;
      case EMIE_LMOUSE_PRESSED_DOWN:
        _SetButtonDown(BUTTON_LEFT, true);
        break;
      case EMIE_RMOUSE_PRESSED_DOWN:
        _SetButtonDown(BUTTON_RIGHT, true);
        break;
      case EMIE_MMOUSE_PRESSED_DOWN:
        _SetButtonDown(BUTTON_MIDDLE, true);
        break;
      case EMIE_LMOUSE_LEFT_UP:
        _SetButtonDown(BUTTON_LEFT, false);
        break;
      case EMIE_RMOUSE_LEFT_UP:
        _SetButtonDown(BUTTON_RIGHT, false);
        break;
      case EMIE_MMOUSE_LEFT_UP:
        _SetButtonDown(BUTTON_MIDDLE, false);
        break;
      case EMIE_MOUSE_WHEEL:
        _IncCursorWheel(int(event.MouseInput.Wheel));
        break;
      default:
        break;
      }
      if (_IsScreenScaled())
      {
        SEvent scaledEvent = event;
        scaledEvent.MouseInput.X = _ScreenToLogicalX(event.MouseInput.X);
        scaledEvent.MouseInput.Y = _ScreenToLogicalY(event.MouseInput.Y);
        bool_t absorbed = false;
        IGUIEnvironment *gui = _Device()->getGUIEnvironment();
        if (gui)
          absorbed = gui->postEventFromUser(scaledEvent);
        if (!absorbed && _Device()->getSceneManager())
          absorbed = _Device()->getSceneManager()->postEventFromUser(scaledEvent);
        return true;
      }
      break;
    default:
      break;
    }
    return false;
  }
};

static float _uiScale = 1.0f;
static ITexture *_frameTexture = NULL;
static ITexture *_screenTexture = NULL;
static int _logicalWidth = 0;
static int _logicalHeight = 0;
static int _physicalWidth = 0;
static int _physicalHeight = 0;

static EventReceiver _eventReceiver;
static int _selectedDriver = DRIVER_OPENGL;
static bool _editorFullscreen = false;
static int _triedDrivers = 0;
static int _screenFrameMsecs = 0;
static bool_t _run = true;
static bool _fullscreenMode = false;
static int _fullscreenScreenWidth = 0;
static int _fullscreenScreenHeight = 0;
static int _fullscreenClientWidth = 0;
static int _fullscreenClientHeight = 0;

#ifdef _WIN32
static void *_GetNativeWindow(IVideoDriver *driver)
{
  if (!driver)
    return NULL;
  switch (driver->getDriverType())
  {
  case EDT_OPENGL:
    return driver->getExposedVideoData().OpenGLWin32.HWnd;
  case EDT_DIRECT3D9:
    return driver->getExposedVideoData().D3D9.HWnd;
  default:
    return NULL;
  }
}

static bool _GetNativeClientSize(void *nativeWindow, int &width, int &height)
{
  if (!nativeWindow)
    return false;
  SBScreenClientRect client;
  if (!GetClientRect(nativeWindow, &client))
    return false;
  width = (int)(client.right - client.left);
  height = (int)(client.bottom - client.top);
  return width > 0 && height > 0;
}

static void _CaptureFullscreenMetrics(IVideoDriver *driver, bool fullscreen)
{
  _fullscreenMode = fullscreen;
  _fullscreenScreenWidth = 0;
  _fullscreenScreenHeight = 0;
  _fullscreenClientWidth = 0;
  _fullscreenClientHeight = 0;
  if (!fullscreen || !driver)
    return;
  _fullscreenScreenWidth = (int)driver->getScreenSize().Width;
  _fullscreenScreenHeight = (int)driver->getScreenSize().Height;
  int width = 0;
  int height = 0;
  if (_GetNativeClientSize(_GetNativeWindow(driver), width, height))
  {
    _fullscreenClientWidth = width;
    _fullscreenClientHeight = height;
  }
}

// After Alt+Tab, Irrlicht's Win32 fullscreen restore can resize the window
// back to the desktop and leave the video driver reporting that larger size.
// Restore the window and driver to the metrics captured at screen creation.
static void _SyncNativeWindowSize()
{
  IrrlichtDevice *device = _Device();
  if (!device)
    return;
  IVideoDriver *driver = device->getVideoDriver();
  void *nativeWindow = _GetNativeWindow(driver);
  if (!nativeWindow)
    return;
  int width = 0;
  int height = 0;
  if (!_GetNativeClientSize(nativeWindow, width, height))
    return;
  if (_fullscreenMode && _fullscreenClientWidth > 0 && _fullscreenClientHeight > 0 &&
      (width != _fullscreenClientWidth || height != _fullscreenClientHeight))
  {
    MoveWindow(nativeWindow, 0, 0, _fullscreenClientWidth, _fullscreenClientHeight, 1);
    int restoredWidth = 0;
    int restoredHeight = 0;
    if (_GetNativeClientSize(nativeWindow, restoredWidth, restoredHeight))
    {
      width = restoredWidth;
      height = restoredHeight;
    }
  }
  int targetWidth = width;
  int targetHeight = height;
  if (_fullscreenMode && _fullscreenScreenWidth > 0 && _fullscreenScreenHeight > 0)
  {
    targetWidth = _fullscreenScreenWidth;
    targetHeight = _fullscreenScreenHeight;
  }
  const dimension2du screen = driver->getScreenSize();
  if ((int)screen.Width != targetWidth || (int)screen.Height != targetHeight)
    driver->OnResize(dimension2du((u32)targetWidth, (u32)targetHeight));
}
#else
static void _CaptureFullscreenMetrics(IVideoDriver *, bool)
{
}

static void _SyncNativeWindowSize()
{
}
#endif

static float _GetDesktopScale()
{
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
  Display *display = XOpenDisplay(NULL);
  if (display)
  {
    float scale = 1.0f;
    char *dpi = XGetDefault(display, "Xft", "dpi");
    if (dpi)
    {
      double value = atof(dpi);
      if (value > 0.0)
        scale = (float)(value / 96.0);
    }
    XCloseDisplay(display);
    if (scale < 1.0f)
      scale = 1.0f;
    if (scale > 4.0f)
      scale = 4.0f;
    return scale;
  }
#endif
  return 1.0f;
}

static int _ScaleCoordinate(int value, float scale)
{
  if (scale <= 1.0f)
    return value;
  float scaled = (float)value / scale;
  int result = (int)scaled;
  if (scaled < 0.0f && (float)result != scaled)
    --result;
  return result;
}

static int _UnscaleCoordinate(int value, float scale)
{
  if (scale <= 1.0f)
    return value;
  return (int)((float)value * scale + (value >= 0 ? 0.5f : -0.5f));
}

static void _ScaleFrameToPhysical()
{
  if (!_frameTexture || !_Device())
    return;
  IVideoDriver *driver = _Device()->getVideoDriver();
  if (driver->getDriverType() == EDT_SOFTWARE)
  {
    if (!_screenTexture)
      return;
    const dimension2du srcSize = _frameTexture->getOriginalSize();
    const dimension2du dstSize = _screenTexture->getOriginalSize();
    u16 *src = reinterpret_cast<u16 *>(_frameTexture->lock());
    u16 *dst = reinterpret_cast<u16 *>(_screenTexture->lock());
    if (src && dst)
    {
      const u32 srcW = (u32)_logicalWidth;
      const u32 srcH = (u32)_logicalHeight;
      const u32 srcStride = srcSize.Width;
      const u32 dstW = dstSize.Width;
      const u32 dstH = dstSize.Height;
      if (dstW == srcW * 2 && dstH == srcH * 2)
      {
        for (u32 y = 0; y < srcH; ++y)
        {
          const u16 *srcRow = src + (size_t)y * srcStride;
          u16 *dstRow = dst + (size_t)(y * 2) * dstW;
          for (u32 x = 0; x < srcW; ++x)
          {
            u16 value = srcRow[x];
            dstRow[x * 2] = value;
            dstRow[x * 2 + 1] = value;
          }
          memcpy(dstRow + dstW, dstRow, (size_t)dstW * sizeof(u16));
        }
      }
      else
      {
        for (u32 y = 0; y < dstH; ++y)
        {
          u32 sy = (u32)(((irr::u64)(2 * y + 1) * srcH) / (2 * (irr::u64)dstH));
          if (sy >= srcH)
            sy = srcH - 1;
          const u16 *srcRow = src + (size_t)sy * srcStride;
          u16 *dstRow = dst + (size_t)y * dstW;
          for (u32 x = 0; x < dstW; ++x)
          {
            u32 sx = (u32)(((irr::u64)(2 * x + 1) * srcW) / (2 * (irr::u64)dstW));
            if (sx >= srcW)
              sx = srcW - 1;
            dstRow[x] = srcRow[sx];
          }
        }
      }
    }
    driver->draw2DImage(_screenTexture, position2di(0, 0),
                        recti(0, 0, (s32)dstSize.Width, (s32)dstSize.Height),
                        NULL, SColor(255, 255, 255, 255), false);
    return;
  }
  SMaterial &material = driver->getMaterial2D();
  const bool oldBilinear = material.TextureLayer[0].BilinearFilter;
  const bool oldTrilinear = material.TextureLayer[0].TrilinearFilter;
  material.TextureLayer[0].BilinearFilter = false;
  material.TextureLayer[0].TrilinearFilter = false;
  driver->enableMaterial2D(true);
  driver->draw2DImage(_frameTexture,
                      recti(0, 0, _physicalWidth, _physicalHeight),
                      recti(0, 0, _logicalWidth, _logicalHeight),
                      NULL, NULL, false);
  driver->enableMaterial2D(false);
  material.TextureLayer[0].BilinearFilter = oldBilinear;
  material.TextureLayer[0].TrilinearFilter = oldTrilinear;
}

static E_DRIVER_TYPE irrlichtDriver(int driver)
{
  switch (driver)
  {
  case DRIVER_SOFTWAREFAST:
    return EDT_SOFTWARE;
  case DRIVER_SOFTWARE:
    return EDT_BURNINGSVIDEO;
  case DRIVER_OPENGL:
#ifdef __EMSCRIPTEN__
    return EDT_WEBGL1;
#else
    return EDT_OPENGL;
#endif
  case DRIVER_DIRECT3D:
    return EDT_DIRECT3D9;
  default:
    return EDT_BURNINGSVIDEO;
  }
}

extern "C"
{

  EXPORT void CALL SetDriver(int driver)
  {
    if (driver >= DRIVER_SOFTWAREFAST && driver <= DRIVER_DIRECT3D)
      _selectedDriver = driver;
  }

  void _SetEditorFullscreen(bool_t fullscreen)
  {
    _editorFullscreen = fullscreen != 0;
  }

  EXPORT const char *CALL DriverName()
  {
    static stringc driverName;
    switch (_Device()->getVideoDriver()->getDriverType())
    {
    case EDT_DIRECT3D9:
      driverName = "Direct3D9";
      break;

    case EDT_OPENGL:
      driverName = "OpenGL";
      break;
    case EDT_OGLES1:
      driverName = "GLES1";
      break;
    case EDT_OGLES2:
      driverName = "GLES2";
      break;
    case EDT_WEBGL1:
      driverName = "WebGL1";
      break;
    case EDT_BURNINGSVIDEO:
      driverName = "Software";
      break;
    case EDT_SOFTWARE:
      driverName = "SoftwareFast";
      break;
    default:
      driverName = "Unknown";
      break;
    }
    return driverName.c_str();
  }

  EXPORT void CALL OpenScreen(int width, int height, int depth, int flags)
  {
    OpenScreenEx(width, height, depth, flags, 0, NULL);
  }

  EXPORT void CALL OpenScreenEx(int width, int height, int depth, int flags, int samples, void *win)
  {
    SIrrlichtCreationParameters params;
    params.DriverType = irrlichtDriver(_selectedDriver);
    params.AntiAlias = samples;
    params.Bits = depth;
#ifdef __EMSCRIPTEN__
    params.LoggingLevel = ELL_DEBUG;
#else
    params.LoggingLevel = ELL_ERROR;
#endif
    params.EventReceiver = &_eventReceiver;
    const bool hostFullscreen = _editorFullscreen;
    const bool fullscreen = (flags & SCREEN_FULLSCREEN) == SCREEN_FULLSCREEN || hostFullscreen;
    params.Fullscreen = fullscreen;
    params.Stencilbuffer = true;
    params.Vsync = (flags & SCREEN_VSYNC) == SCREEN_VSYNC;
    params.WindowId = win;
    float scale = 1.0f;
    if (!params.Fullscreen && win == NULL)
      scale = _GetDesktopScale();
    params.WindowSize.Width = scale > 1.0f ? (u32)(width * scale + 0.5f) : (u32)width;
    params.WindowSize.Height = scale > 1.0f ? (u32)(height * scale + 0.5f) : (u32)height;

    // Init device
    IrrlichtDevice *device = createDeviceEx(params);
    if (device)
    {
      _triedDrivers = 0;
      _SetDevice(device, NULL);
      _CaptureFullscreenMetrics(_Device()->getVideoDriver(), fullscreen && win == NULL);
      _Device()->setResizable(!fullscreen && (flags & SCREEN_RESIZABLE) == SCREEN_RESIZABLE);
      _Device()->getVideoDriver()->setTextureCreationFlag(ETCF_ALWAYS_32_BIT, true);
      _Device()->getSceneManager()->setAmbientLight(_Color(RGB(255, 255, 255)));

      // Init gui skin
      IGUISkin *skin = _Device()->getGUIEnvironment()->createSkin(EGST_WINDOWS_CLASSIC);
      for (int i = 0; i < EGDC_COUNT; ++i)
      {
        SColor col = skin->getColor((EGUI_DEFAULT_COLOR)i);
        col.setAlpha(255);
        skin->setColor((EGUI_DEFAULT_COLOR)i, col);
      }
      _Device()->getGUIEnvironment()->setSkin(skin);
      skin->drop();

      _Device()->getVideoDriver()->beginScene(false, false);
      if (scale > 1.0f)
      {
        _uiScale = scale;
        _logicalWidth = width > 0 ? width : 1;
        _logicalHeight = height > 0 ? height : 1;
        _physicalWidth = 0;
        _physicalHeight = 0;
        _SyncScreenFrame();
        if (_frameTexture)
          _Device()->getVideoDriver()->setRenderTarget(_frameTexture, false, false, SColor(0, 0, 0, 0));
      }
      _run = true;
    }
    else
    {
      _triedDrivers |= (1 << _selectedDriver);
      for (int i = 1; i <= DRIVER_DIRECT3D; ++i)
      {
        int driver = (_selectedDriver - i + DRIVER_DIRECT3D + 1) % (DRIVER_DIRECT3D + 1);
        if (!(_triedDrivers & (1 << driver)))
        {
          _selectedDriver = driver;
          OpenScreenEx(width, height, depth, flags, samples, win);
          return;
        }
      }
      _triedDrivers = 0;
    }
  }

  EXPORT void CALL CloseScreen()
  {
    _SetDevice(NULL, NULL);
  }

  EXPORT void CALL ClearScreen(int color)
  {
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      _Device()->getVideoDriver()->setRenderTarget(_frameTexture, true, false, _Color(color));
    }
    else
      _Device()->getVideoDriver()->setRenderTarget(NULL, true, false, _Color(color));
  }

  EXPORT void CALL RefreshScreen()
  {
    _SyncNativeWindowSize();
    IVideoDriver *driver = _Device()->getVideoDriver();
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      driver->setRenderTarget((ITexture *)NULL, false, false, SColor(0, 0, 0, 0));
      _ScaleFrameToPhysical();
    }
    driver->endScene();
    _run = _Run();
    _SyncNativeWindowSize();
    driver->beginScene(false, false);
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      if (_frameTexture)
        driver->setRenderTarget(_frameTexture, false, false, SColor(0, 0, 0, 0));
    }
  }

  EXPORT void CALL SetScreenTitle(const char *caption)
  {
    _Device()->setWindowCaption(_WSTR(caption));
  }

  EXPORT void CALL SetScreenSize(int width, int height)
  {
    _Device()->getVideoDriver()->OnResize(dimension2du(width, height));
  }

  EXPORT bool_t CALL ScreenActive()
  {
    return _Device()->isWindowActive();
  }

  EXPORT bool_t CALL ScreenShouldClose()
  {
    return !_run;
  }

  EXPORT int CALL ScreenWidth()
  {
    _SyncNativeWindowSize();
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      return _logicalWidth;
    }
    return _Device()->getVideoDriver()->getScreenSize().Width;
  }

  EXPORT int CALL ScreenHeight()
  {
    _SyncNativeWindowSize();
    if (_IsScreenScaled())
    {
      _SyncScreenFrame();
      return _logicalHeight;
    }
    return _Device()->getVideoDriver()->getScreenSize().Height;
  }

  EXPORT void CALL SetScreenFPS(int fps)
  {
    _screenFrameMsecs = (fps > 0)
                            ? (1000 / fps)
                            : 0;
  }

  EXPORT int CALL ScreenFPS()
  {
    return _Device()->getVideoDriver()->getFPS();
  }

  EXPORT int CALL ScreenNumModes()
  {
    return _Device()->getVideoModeList()->getVideoModeCount();
  }

  EXPORT int CALL ScreenModeWidth(int index)
  {
    return _Device()->getVideoModeList()->getVideoModeResolution(index - 1).Width;
  }

  EXPORT int CALL ScreenModeHeight(int index)
  {
    return _Device()->getVideoModeList()->getVideoModeResolution(index - 1).Height;
  }

  EXPORT int CALL ScreenModeDepth(int index)
  {
    return _Device()->getVideoModeList()->getVideoModeDepth(index - 1);
  }

  EXPORT int CALL DesktopWidth()
  {
    return _Device()->getVideoModeList()->getDesktopResolution().Width;
  }

  EXPORT int CALL DesktopHeight()
  {
    return _Device()->getVideoModeList()->getDesktopResolution().Height;
  }

  EXPORT int CALL DesktopDepth()
  {
    return _Device()->getVideoModeList()->getDesktopDepth();
  }

  EXPORT void CALL MinimizeWindow()
  {
    _Device()->minimizeWindow();
  }

  EXPORT void CALL MaximizeWindow()
  {
    _Device()->maximizeWindow();
  }

  EXPORT void CALL RestoreWindow()
  {
    _Device()->restoreWindow();
  }

  int _ScreenFrameMsecs()
  {
    return _screenFrameMsecs;
  }

  float _ScreenScale()
  {
    return _uiScale;
  }

  bool_t _IsScreenScaled()
  {
    return _uiScale > 1.0f && _frameTexture != NULL;
  }

  int _ScreenToLogicalX(int x)
  {
    return _ScaleCoordinate(x, _uiScale);
  }

  int _ScreenToLogicalY(int y)
  {
    return _ScaleCoordinate(y, _uiScale);
  }

  int _LogicalToScreenX(int x)
  {
    return _UnscaleCoordinate(x, _uiScale);
  }

  int _LogicalToScreenY(int y)
  {
    return _UnscaleCoordinate(y, _uiScale);
  }

  ITexture *_FrameRenderTarget()
  {
    return _frameTexture;
  }

  void _SyncScreenFrame()
  {
    if (_uiScale <= 1.0f)
      return;
    IrrlichtDevice *device = _Device();
    if (!device)
      return;
    IVideoDriver *driver = device->getVideoDriver();
    if (!driver)
      return;
    const dimension2du screen = driver->getScreenSize();
    int logicalW = (int)((float)screen.Width / _uiScale + 0.5f);
    int logicalH = (int)((float)screen.Height / _uiScale + 0.5f);
    if (logicalW < 1)
      logicalW = 1;
    if (logicalH < 1)
      logicalH = 1;
    const bool needsScreenTexture = driver->getDriverType() == EDT_SOFTWARE;
    if (_frameTexture && (!needsScreenTexture || _screenTexture) &&
        _physicalWidth == (int)screen.Width && _physicalHeight == (int)screen.Height &&
        _logicalWidth == logicalW && _logicalHeight == logicalH)
      return;
    driver->setRenderTarget((ITexture *)NULL, false, false, SColor(0, 0, 0, 0));
    if (_frameTexture)
    {
      driver->removeTexture(_frameTexture);
      _frameTexture = NULL;
    }
    if (_screenTexture)
    {
      driver->removeTexture(_screenTexture);
      _screenTexture = NULL;
    }
    dimension2du frameSize((u32)logicalW, (u32)logicalH);
    if (needsScreenTexture)
      frameSize = frameSize.getOptimalSize();
    _frameTexture = driver->addRenderTargetTexture(frameSize, "", ECF_A8R8G8B8);
    if (needsScreenTexture)
      _screenTexture = driver->addRenderTargetTexture(
          dimension2du(screen.Width, screen.Height), "", ECF_A8R8G8B8);
    _logicalWidth = logicalW;
    _logicalHeight = logicalH;
    _physicalWidth = (int)screen.Width;
    _physicalHeight = (int)screen.Height;
    IGUIEnvironment *gui = device->getGUIEnvironment();
    if (gui && gui->getRootGUIElement())
      gui->getRootGUIElement()->setRelativePosition(recti(0, 0, logicalW, logicalH));
  }

  void _ReleaseScreenScale(IrrlichtDevice *device)
  {
    IVideoDriver *driver = (device && device->getVideoDriver()) ? device->getVideoDriver() : NULL;
    if (driver)
    {
      if (_frameTexture)
        driver->removeTexture(_frameTexture);
      if (_screenTexture)
        driver->removeTexture(_screenTexture);
    }
    _frameTexture = NULL;
    _screenTexture = NULL;
    _uiScale = 1.0f;
    _logicalWidth = 0;
    _logicalHeight = 0;
    _physicalWidth = 0;
    _physicalHeight = 0;
    _fullscreenMode = false;
    _fullscreenScreenWidth = 0;
    _fullscreenScreenHeight = 0;
    _fullscreenClientWidth = 0;
    _fullscreenClientHeight = 0;
  }

} // extern "C"
// force change - build test
