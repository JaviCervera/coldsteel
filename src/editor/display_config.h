#pragma once

namespace editor
{

struct DisplayConfig
{
  int width;
  int height;
  bool maximize;

  DisplayConfig();
};

// Resolves the editor window/fullscreen size from config.ini values.
// In fullscreen mode, zero dimensions use the desktop size.
// In windowed mode, 0x0 means the default 640x480 window, maximized.
DisplayConfig resolveDisplayConfig(int width, int height, bool fullscreen,
                                   int desktopWidth, int desktopHeight);

} // namespace editor
