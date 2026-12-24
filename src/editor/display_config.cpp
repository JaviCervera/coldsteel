#include "display_config.h"

namespace editor
{

DisplayConfig::DisplayConfig()
    : width(640), height(480), maximize(false)
{
}

DisplayConfig resolveDisplayConfig(int width, int height, bool fullscreen,
                                   int desktopWidth, int desktopHeight)
{
  DisplayConfig result;
  if (fullscreen)
  {
    result.width = width == 0 ? desktopWidth : width;
    result.height = height == 0 ? desktopHeight : height;
    result.maximize = false;
  }
  else
  {
    result.maximize = width == 0 && height == 0;
    result.width = width == 0 ? 640 : width;
    result.height = height == 0 ? 480 : height;
  }
  if (result.width < 1)
    result.width = 640;
  if (result.height < 1)
    result.height = 480;
  return result;
}

} // namespace editor
