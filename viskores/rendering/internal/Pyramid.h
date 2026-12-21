//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#pragma once

#include <viskores/rendering/internal/Hexahedron.h>

namespace viskores
{
namespace rendering
{
namespace internal
{
namespace pyramid
{
// Face numbering matches the connectivity tracer's CellTables.
VISKORES_EXEC_CONT inline int FaceSize(int face)
{
  return face == 4 ? 4 : 3;
}
VISKORES_EXEC_CONT inline int FaceCorner(int face, int corner)
{
  const int faces[5][4] = {
    { 0, 4, 1, -1 }, { 1, 2, 4, -1 }, { 2, 3, 4, -1 }, { 0, 4, 3, -1 }, { 3, 2, 1, 0 }
  };
  return faces[face][corner];
}
// For a planar base, height is linear in world coordinates. Project away the
// collapsed axial direction before inverting the bilinear base. The base
// fraction is returned separately to avoid cancellation in 1-t near the apex.
template <typename T>
VISKORES_EXEC_CONT bool Coordinates(const viskores::Vec<viskores::Vec<T, 3>, 5>& points,
                                    const viskores::Vec<T, 3>& location,
                                    viskores::Vec<T, 3>& pc,
                                    T& baseFraction)
{
  const auto apex = points[4] - points[0];
  const auto offset = location - points[4];
  const auto normal = viskores::Cross(points[1] - points[0], points[3] - points[0]);
  const T height = viskores::Dot(normal, apex);
  if (!viskores::IsFinite(height) || height == T(0))
    return false;
  T scale = T(0);
  for (int v = 1; v < 5; ++v)
    scale = viskores::Max(scale, viskores::Magnitude(points[v] - points[0]));
  if (viskores::Magnitude(offset) <= T(32) * std::numeric_limits<T>::epsilon() * scale)
  {
    pc = { T(.5), T(.5), T(1) };
    baseFraction = T(0);
    return true;
  }
  baseFraction = -viskores::Dot(normal, offset) / height;
  if (!viskores::IsFinite(baseFraction) || baseFraction == T(0))
    return false;
  const auto target = apex + offset / baseFraction;
  const auto a = points[1] - points[0], b = points[3] - points[0];
  const auto c = (points[2] - points[3]) - a;
  pc = { T(.5), T(.5), T(1) - baseFraction };
  for (int iteration = 0; iteration < 40; ++iteration)
  {
    const auto residual = a * pc[0] + b * pc[1] + c * (pc[0] * pc[1]) - target;
    const viskores::Vec<T, 3> j[3] = { a + c * pc[1], b + c * pc[0], normal };
    viskores::Vec<T, 3> delta;
    if (!hex::Solve(j, residual, delta))
      return false;
    const T change = viskores::Max(viskores::Abs(delta[0]), viskores::Abs(delta[1]));
    if (change <= T(128) * std::numeric_limits<T>::epsilon())
    {
      pc[0] -= delta[0];
      pc[1] -= delta[1];
      return true;
    }
    T factor = T(1);
    viskores::Vec<T, 3> candidate;
    for (int backtrack = 0; backtrack < 12; ++backtrack)
    {
      candidate = pc;
      candidate[0] -= factor * delta[0];
      candidate[1] -= factor * delta[1];
      const auto error =
        a * candidate[0] + b * candidate[1] + c * (candidate[0] * candidate[1]) - target;
      if (viskores::Dot(error, error) <= viskores::Dot(residual, residual))
        break;
      factor *= T(.5);
    }
    pc = candidate;
  }
  return false;
}
}
}
}
}
