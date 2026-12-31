//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#ifndef viskores_rendering_PixelCenter_h
#define viskores_rendering_PixelCenter_h

#include <viskores/Types.h>

namespace viskores
{
namespace rendering
{
namespace internal
{

/// Distance from the lower left corner of a pixel to the position that belongs to its index.
///
/// Rays pass through the centers of the pixels, so pixel `i` covers the positions from `i` to
/// `i + 1` on the canvas. Subtract this offset from a position before rounding it to get `i`.
///
/// The offset is slightly smaller than half a pixel. Positions at the border between two pixels
/// are common, e.g., at the edge of the canvas and at the center of a symmetric view. With
/// exactly 0.5, floating point errors would decide which pixel they belong to.
constexpr viskores::Float32 PIXEL_CENTER_OFFSET = 0.5f - 0.01f;

}
}
} // namespace viskores::rendering::internal

#endif // viskores_rendering_PixelCenter_h
