/** @file
 * 2D and 3D immediate-mode drawing functions.
 */
#pragma once

#include "common.h"

#ifdef __cplusplus
extern "C"
{
#endif

  struct Font;

  /**
   * Sets the render target texture.
   *
   * @param tex The render target texture, or NULL to render to the screen.
   * @param clear True to clear the color buffer.
   * @param clearDepth True to clear the depth buffer.
   * @param color The clear color.
   */
  EXPORT void CALL SetRenderTarget(ITexture *tex, bool_t clear, bool_t clearDepth, int color);

  /**
   * Sets the viewport rectangle for subsequent rendering.
   *
   * @param x The viewport X position.
   * @param y The viewport Y position.
   * @param width The viewport width.
   * @param height The viewport height.
   */
  EXPORT void CALL SetViewport(int x, int y, int width, int height);

  /**
   * Draws a single pixel.
   *
   * @param x The screen X position.
   * @param y The screen Y position.
   * @param color The pixel color.
   */
  EXPORT void CALL DrawPoint(int x, int y, int color);

  /**
   * Draws a 2D line between two points.
   *
   * @param x1 The first point X coordinate.
   * @param y1 The first point Y coordinate.
   * @param x2 The second point X coordinate.
   * @param y2 The second point Y coordinate.
   * @param color The line color.
   */
  EXPORT void CALL DrawLine(int x1, int y1, int x2, int y2, int color);

  /**
   * Draws a filled 2D rectangle.
   *
   * @param x The rectangle X position.
   * @param y The rectangle Y position.
   * @param width The rectangle width.
   * @param height The rectangle height.
   * @param color The rectangle color.
   */
  EXPORT void CALL DrawRect(int x, int y, int width, int height, int color);

  /**
   * Draws a filled 2D oval inside the given bounding rectangle.
   *
   * @param x The oval bounding rectangle X position.
   * @param y The oval bounding rectangle Y position.
   * @param width The oval bounding rectangle width.
   * @param height The oval bounding rectangle height.
   * @param color The oval color.
   */
  EXPORT void CALL DrawOval(int x, int y, int width, int height, int color);

  /**
   * Draws a texture at a 2D screen position at full size and full opacity.
   *
   * @param tex The texture to draw.
   * @param x The destination X position in screen pixels.
   * @param y The destination Y position in screen pixels.
   */
  EXPORT void CALL DrawTexture(ITexture *tex, int x, int y);

  /**
   * Draws a texture scaled to a destination size with a color tint.
   *
   * @param tex The texture to draw.
   * @param x The destination X position in screen pixels.
   * @param y The destination Y position in screen pixels.
   * @param width The destination width in pixels.
   * @param height The destination height in pixels.
   * @param color The color tint and alpha to apply.
   */
  EXPORT void CALL DrawTextureEx(ITexture *tex, int x, int y, int width, int height, int color);

  /**
   * Draws a sub-region of a texture to a destination rectangle with a color tint.
   *
   * @param tex The texture to draw.
   * @param src_x The source X position in texture pixels.
   * @param src_y The source Y position in texture pixels.
   * @param src_width The source width in texture pixels.
   * @param src_height The source height in texture pixels.
   * @param dst_x The destination X position in screen pixels.
   * @param dst_y The destination Y position in screen pixels.
   * @param dst_width The destination width in screen pixels.
   * @param dst_height The destination height in screen pixels.
   * @param color The color tint and alpha to apply.
   */
  EXPORT void CALL DrawTextureEx2(ITexture *tex, int src_x, int src_y, int src_width, int src_height, int dst_x, int dst_y, int dst_width, int dst_height, int color);

  /**
   * Draws text on the screen using the given font.
   *
   * @param font The font to use for drawing.
   * @param text The text to draw.
   * @param x The screen X position.
   * @param y The screen Y position.
   * @param color The text color.
   */
  EXPORT void CALL DrawText(Font *font, const char *text, int x, int y, int color);

  /**
   * Sets the font used by Print. Passing NULL or 0 restores the built-in font.
   *
   * @param font The font to use for printing, or NULL for the built-in font.
   */
  EXPORT void CALL SetPrintFont(Font *font);

  /**
   * Sets the text color used by subsequent Print calls. The default is COLOR_WHITE.
   *
   * @param color The text color.
   */
  EXPORT void CALL SetPrintColor(int color);

  /**
   * Sets the screen position used by subsequent Print calls.
   * ClearScreen resets the print location to 0, 0.
   *
   * @param x The screen X position.
   * @param y The screen Y position.
   */
  EXPORT void CALL SetPrintLocation(int x, int y);

  /**
   * Prints a line of text at the current print location using the selected print font and color.
   * After printing, the print Y position is advanced by the selected font's line height.
   * Use SetPrintFont, SetPrintColor and SetPrintLocation to configure printing.
   *
   * @param message The text to print.
   */
  EXPORT void CALL Print(const char *message);

  /**
   * Draws a 3D line between two world-space points.
   *
   * @param x1 The first point X coordinate.
   * @param y1 The first point Y coordinate.
   * @param z1 The first point Z coordinate.
   * @param x2 The second point X coordinate.
   * @param y2 The second point Y coordinate.
   * @param z2 The second point Z coordinate.
   * @param color The line color.
   */
  EXPORT void CALL Draw3DLine(float x1, float y1, float z1, float x2, float y2, float z2, int color);

#ifndef SWIG
  void _ResetPrintLocation();
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif
