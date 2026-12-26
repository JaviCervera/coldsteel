#include "color.h"
#include "core.h"
#include "font.h"
#include "graphics.h"
#include "math.h"
#include "screen.h"

#include <math.h>

namespace
{

IGUIFont *_AsIrrFont(Font *font)
{
  if (font)
    return reinterpret_cast<IGUIFont *>(font);
  IGUIEnvironment *env = _Device()->getGUIEnvironment();
  return env ? env->getBuiltInFont() : NULL;
}

Font *_printFont = NULL;
int _printX = 0;
int _printY = 0;
int _printColor = COLOR_WHITE;

void DrawOvalScanlines(IVideoDriver *driver, int x, int y, int width, int height,
                       const SColor &color)
{
  const double cx = x + width * 0.5;
  const double cy = y + height * 0.5;
  const double rx = width * 0.5;
  const double ry = height * 0.5;
  for (int row = 0; row < height; ++row)
  {
    const double dy = ((double)row + 0.5 - height * 0.5) / ry;
    if (dy <= -1.0 || dy >= 1.0)
      continue;
    const double half = rx * sqrt(1.0 - dy * dy);
    const int left = (int)floor(cx - half + 0.5);
    const int right = (int)ceil(cx + half - 0.5);
    if (right > left)
      driver->draw2DRectangle(color, recti(left, y + row, right, y + row + 1));
  }
}

} // namespace

extern "C"
{

  EXPORT void CALL SetRenderTarget(ITexture *tex, bool_t clear, bool_t clearDepth, int color)
  {
    if (!tex && _IsScreenScaled())
      tex = _FrameRenderTarget();
    _Device()->getVideoDriver()->setRenderTarget(tex, clear, clearDepth, _Color(color));
  }

  EXPORT void CALL SetViewport(int x, int y, int width, int height)
  {
    _Device()->getVideoDriver()->setViewPort(recti(x, y, width + x, height + y));
  }

  EXPORT void CALL DrawPoint(int x, int y, int color)
  {
    DrawLine(x, y, x, y, color);
  }

  EXPORT void CALL DrawLine(int x1, int y1, int x2, int y2, int color)
  {
    _Device()->getVideoDriver()->draw2DLine(vector2di(x1, y1), vector2di(x2, y2), _Color(color));
  }

  EXPORT void CALL DrawRect(int x, int y, int width, int height, int color)
  {
    _Device()->getVideoDriver()->draw2DRectangle(_Color(color), recti(x, y, x + width, y + height));
  }

  EXPORT void CALL DrawOval(int x, int y, int width, int height, int color)
  {
    if (width <= 0 || height <= 0)
      return;
    IVideoDriver *driver = _Device()->getVideoDriver();
    if (!driver)
      return;
    const SColor col = _Color(color);
    const E_DRIVER_TYPE driverType = driver->getDriverType();
    if (driverType != EDT_OPENGL && driverType != EDT_DIRECT3D9 &&
        driverType != EDT_BURNINGSVIDEO)
    {
      DrawOvalScanlines(driver, x, y, width, height, col);
      return;
    }

    const int maxDimension = width > height ? width : height;
    int segments = 16 + maxDimension / 3;
    if (segments > 128)
      segments = 128;
    if (segments < 16)
      segments = 16;

    S3DVertex vertices[129];
    u16 indices[130];
    const f32 cx = (f32)x + (f32)width * 0.5f;
    const f32 cy = (f32)y + (f32)height * 0.5f;
    const f32 rx = (f32)width * 0.5f;
    const f32 ry = (f32)height * 0.5f;

    vertices[0].Pos = vector3df(cx, cy, 0.0f);
    vertices[0].Normal = vector3df(0.0f, 0.0f, 0.0f);
    vertices[0].TCoords = vector2df(0.0f, 0.0f);
    vertices[0].Color = col;
    for (int i = 0; i < segments; ++i)
    {
      const f32 angle =
          (f32)i * (2.0f * 3.14159265358979323846f / (f32)segments);
      vertices[i + 1].Pos =
          vector3df(cx + cos(angle) * rx, cy + sin(angle) * ry, 0.0f);
      vertices[i + 1].Normal = vector3df(0.0f, 0.0f, 0.0f);
      vertices[i + 1].TCoords = vector2df(0.0f, 0.0f);
      vertices[i + 1].Color = col;
    }
    indices[0] = 0;
    for (int i = 1; i <= segments; ++i)
      indices[i] = (u16)i;
    indices[segments + 1] = 1;

    SMaterial material;
    material.Lighting = false;
    material.ZBuffer = ECFN_DISABLED;
    material.ZWriteEnable = EZW_OFF;
    material.BackfaceCulling = false;
    material.MaterialType =
        col.getAlpha() < 255 ? EMT_TRANSPARENT_VERTEX_ALPHA : EMT_SOLID;
    driver->setMaterial(material);
    driver->draw2DVertexPrimitiveList(
        vertices, (u32)(segments + 1), indices, (u32)segments,
        EVT_STANDARD, scene::EPT_TRIANGLE_FAN, EIT_16BIT);
  }

  EXPORT void CALL Draw3DLine(float x1, float y1, float z1, float x2, float y2, float z2, int color)
  {
    SMaterial mat;
    mat.setFlag(EMF_LIGHTING, false);
    _Device()->getVideoDriver()->setTransform(ETS_WORLD, IdentityMatrix);
    _Device()->getVideoDriver()->setMaterial(mat);
    _Device()->getVideoDriver()->draw3DLine(vector3df(x1, y1, z1), vector3df(x2, y2, z2), _Color(color));
  }

  EXPORT void CALL DrawTexture(ITexture *tex, int x, int y)
  {
    _Device()->getVideoDriver()->draw2DImage(tex, vector2di(x, y));
    DrawTextureEx(tex, x, y, tex->getOriginalSize().Width, tex->getOriginalSize().Height, RGB(255, 255, 255));
  }

  EXPORT void CALL DrawTextureEx(ITexture *tex, int x, int y, int width, int height, int color)
  {
    DrawTextureEx2(tex, 0, 0, tex->getSize().Width, tex->getSize().Height, x, y, width, height, color);
  }

  EXPORT void CALL DrawTextureEx2(ITexture *tex, int src_x, int src_y, int src_width, int src_height, int dst_x, int dst_y, int dst_width, int dst_height, int color)
  {
    const SColor col = _Color(color);
    const SColor colors[] = {col, col, col, col};
    _Device()->getVideoDriver()->draw2DImage(
        tex,
        recti(dst_x, dst_y, dst_x + dst_width, dst_y + dst_height),
        recti(src_x, src_y, src_x + src_width, src_y + src_height), NULL, colors, true);
  }

  EXPORT void CALL DrawText(Font *font, const char *text, int x, int y, int color)
  {
    IGUIFont *f = _AsIrrFont(font);
    if (!f) return;
    dimension2du dim = f->getDimension(_WSTR(text));
    f->draw(_WSTR(text), rect<s32>(x, y, x + (s32)dim.Width, y + (s32)dim.Height), _Color(color), false, false, NULL);
  }

  EXPORT void CALL SetPrintFont(Font *font)
  {
    _printFont = font;
  }

  EXPORT void CALL SetPrintColor(int color)
  {
    _printColor = color;
  }

  EXPORT void CALL SetPrintLocation(int x, int y)
  {
    _printX = x;
    _printY = y;
  }

  EXPORT void CALL Print(const char *message)
  {
    IGUIFont *f = _AsIrrFont(_printFont);
    if (!f) return;
    const wchar_t *text = _WSTR(message ? message : "");
    dimension2du dim = f->getDimension(text);
    f->draw(text, rect<s32>(_printX, _printY, _printX + (s32)dim.Width,
                            _printY + (s32)dim.Height),
            _Color(_printColor), false, false, NULL);
    _printY += (int)f->getDimension(_WSTR("Mg")).Height;
  }

#ifndef SWIG
  void _ResetPrintLocation()
  {
    _printX = 0;
    _printY = 0;
  }
#endif

} // extern "C"
