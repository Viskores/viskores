//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#ifndef viskores_rendering_PixelCenter_h
#define viskores_rendering_PixelCenter_h

#include <viskores/Math.h>
#include <viskores/Matrix.h>
#include <viskores/Types.h>

#include <limits>

namespace viskores
{
namespace rendering
{
namespace internal
{

/// Convert a position on the canvas to pixel coordinates, in one dimension.
///
/// Rays pass through the centers of the pixels, so pixel `i` covers the positions from `i` to
/// `i + 1` on the canvas, and the center of the pixel has the pixel coordinate `i`. Round the
/// result to get the index of the pixel.
///
/// Positions at the border between two pixels are common, e.g., at the edge of the canvas and at
/// the center of a symmetric view. So that floating point errors do not decide which pixel they
/// belong to, the offset is smaller than half a pixel, by at least the `error` of the position.
VISKORES_EXEC_CONT inline viskores::Float32 CanvasToPixel(viskores::Float32 position,
                                                          viskores::Float32 error = 0.0f)
{
  return position - (0.5f - viskores::Min(viskores::Max(error, 0.01f), 0.5f));
}

/// Transform a point to pixel coordinates (x and y, see `CanvasToPixel()`) and depth (-1 to 1).
///
/// `size` is the size of the viewport in pixels, which is not always a whole number, and
/// `firstPixel` is its lower left pixel.
VISKORES_EXEC_CONT inline viskores::Vec3f_32 WorldToPixel(
  const viskores::Matrix<viskores::Float32, 4, 4>& worldToProjection,
  const viskores::Vec3f_32& point,
  const viskores::Vec2f_32& size,
  const viskores::Vec2f_32& firstPixel = viskores::Vec2f_32(0.0f))
{
  const viskores::Vec4f_32 world(point[0], point[1], point[2], 1.0f);
  const viskores::Vec4f_32 projected = viskores::MatrixMultiply(worldToProjection, world);

  // `viskores::Epsilon32()` is a tolerance that is much larger than the rounding errors
  constexpr viskores::Float32 epsilon = std::numeric_limits<viskores::Float32>::epsilon();

  viskores::Vec3f_32 pixel;
  for (viskores::IdComponent i = 0; i < 3; ++i)
  {
    pixel[i] = projected[i] / projected[3];
  }
  for (viskores::IdComponent i = 0; i < 2; ++i)
  {
    // The terms of the matrix product cancel each other. If the view is small compared to its
    // distance from the origin, the terms, and with them their rounding errors, are large compared
    // to a pixel. The largest errors seen are `epsilon * terms`: use twice as much.
    viskores::Float32 terms = 0.0f;
    for (viskores::IdComponent j = 0; j < 4; ++j)
    {
      terms += viskores::Abs(worldToProjection(i, j) * world[j]);
    }
    const viskores::Float32 scale = 0.5f * size[i];
    const viskores::Float32 error = 2.0f * epsilon * terms / viskores::Abs(projected[3]) * scale;
    pixel[i] = CanvasToPixel((pixel[i] * 0.5f + 0.5f) * size[i] + firstPixel[i], error);
  }
  return pixel;
}

/// Keep the end of a line at the left or bottom edge of the viewport on the canvas.
///
/// These positions are common, too, and rounding errors can put them in front of the first pixel.
/// Move everything up to about half a pixel in front of the viewport to the first pixel. Use this
/// only for pixel coordinates that are rounded next, because it changes them by up to one pixel.
VISKORES_EXEC_CONT inline viskores::Vec3f_32 KeepOnCanvas(
  viskores::Vec3f_32 pixel,
  const viskores::Vec2f_32& firstPixel = viskores::Vec2f_32(0.0f))
{
  for (viskores::IdComponent i = 0; i < 2; ++i)
  {
    if (pixel[i] < firstPixel[i] && pixel[i] > firstPixel[i] - 1.0f)
    {
      pixel[i] = firstPixel[i];
    }
  }
  return pixel;
}

}
}
} // namespace viskores::rendering::internal

#endif // viskores_rendering_PixelCenter_h
