//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#ifndef viskores_rendering_PixelCenter_h
#define viskores_rendering_PixelCenter_h

#include <viskores/Matrix.h>
#include <viskores/Types.h>

namespace viskores
{
namespace rendering
{
namespace internal
{

/// Positions at the border between two pixels are common, e.g., at the edge of the canvas and at the
/// center of a symmetric view. Positions up to this distance in front of a border belong to the
/// next pixel, so that small rounding errors do not decide which pixel they belong to.
constexpr viskores::Float32 PIXEL_BORDER_TOLERANCE = 0.01f;

/// The pixels of a 2D viewport, in one dimension.
struct ViewportPixels
{
  /// The first pixel that has a ray.
  viskores::Int32 First;
  /// The number of pixels that have a ray.
  viskores::Int32 Count;
  /// The size of the viewport in pixels, which is often not a whole number.
  viskores::Float32 Size;
};

/// Get the pixels of a viewport from `begin` to `end`, for a canvas from -1 to 1.
///
/// The rays and everything that is drawn on top of them have to use the same pixels.
VISKORES_CONT inline ViewportPixels GetViewportPixels(viskores::Id canvasSize,
                                                      viskores::Float32 begin,
                                                      viskores::Float32 end)
{
  const viskores::Float32 canvas = static_cast<viskores::Float32>(canvasSize);
  const viskores::Float32 first = canvas * (1.0f + begin) / 2.0f;
  const viskores::Float32 size = canvas * (end - begin) / 2.0f;
  return { static_cast<viskores::Int32>(first + PIXEL_BORDER_TOLERANCE),
           static_cast<viskores::Int32>(size + PIXEL_BORDER_TOLERANCE),
           size };
}

/// Transform a point to pixel coordinates (x and y) and depth (-1 to 1).
///
/// Rays pass through the centers of the pixels, so pixel `i` covers the positions from `i` to
/// `i + 1` on the canvas, and its center has the pixel coordinate `i`. Round the pixel coordinates
/// to get the index of the pixel.
///
/// `size` is the size of the viewport in pixels, and `firstPixel` is its lower left pixel.
VISKORES_EXEC_CONT inline viskores::Vec3f_32 WorldToPixel(
  const viskores::Matrix<viskores::Float32, 4, 4>& worldToProjection,
  const viskores::Vec3f_32& point,
  const viskores::Vec2f_32& size,
  const viskores::Vec2f_32& firstPixel = viskores::Vec2f_32(0.0f))
{
  const viskores::Vec4f_32 projected = viskores::MatrixMultiply(
    worldToProjection, viskores::Vec4f_32(point[0], point[1], point[2], 1.0f));

  viskores::Vec3f_32 pixel;
  for (viskores::IdComponent i = 0; i < 3; ++i)
  {
    pixel[i] = projected[i] / projected[3];
  }
  for (viskores::IdComponent i = 0; i < 2; ++i)
  {
    pixel[i] = (pixel[i] * 0.5f + 0.5f) * size[i] + firstPixel[i] - (0.5f - PIXEL_BORDER_TOLERANCE);
  }
  return pixel;
}

/// Keep the end of a line at the edge of the canvas on the canvas.
///
/// These positions are common, too. The right and top edge of the canvas belong to the pixel after
/// the last one, and rounding errors can put the left and bottom edge of the viewport in front of
/// its first pixel. Move everything up to about half a pixel outside to the closest pixel. Use this
/// only for pixel coordinates that are rounded next, because it changes them by up to one pixel.
VISKORES_EXEC_CONT inline viskores::Vec3f_32 KeepOnCanvas(
  viskores::Vec3f_32 pixel,
  const viskores::Vec2f_32& canvasSize,
  const viskores::Vec2f_32& firstPixel = viskores::Vec2f_32(0.0f))
{
  for (viskores::IdComponent i = 0; i < 2; ++i)
  {
    const viskores::Float32 lastPixel = canvasSize[i] - 1.0f;
    if (pixel[i] < firstPixel[i] && pixel[i] > firstPixel[i] - 1.0f)
    {
      pixel[i] = firstPixel[i];
    }
    else if (pixel[i] > lastPixel && pixel[i] < lastPixel + 1.0f)
    {
      pixel[i] = lastPixel;
    }
  }
  return pixel;
}

}
}
} // namespace viskores::rendering::internal

#endif // viskores_rendering_PixelCenter_h
