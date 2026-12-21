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
namespace wedge
{
// Face numbering matches the connectivity tracer's CellTables.
VISKORES_EXEC_CONT inline int FaceSize(int face)
{
  return face < 2 ? 3 : 4;
}
VISKORES_EXEC_CONT inline int FaceCorner(int face, int corner)
{
  const int faces[5][4] = {
    { 0, 1, 2, -1 }, { 3, 5, 4, -1 }, { 3, 0, 2, 5 }, { 1, 4, 5, 2 }, { 0, 3, 4, 1 }
  };
  return faces[face][corner];
}
// Linear triangular basis times linear axial basis. Return coordinates relative
// to vertex zero to avoid cancellation after translating a small cell far away.
template <typename T>
VISKORES_EXEC_CONT void Evaluate(const viskores::Vec<viskores::Vec<T, 3>, 6>& points,
                                 const viskores::Vec<T, 3>& pc,
                                 viskores::Vec<T, 3>& relative,
                                 viskores::Vec<T, 3> jacobian[3])
{
  const T bary[3] = { T(1) - pc[0] - pc[1], pc[0], pc[1] };
  const T dr[3] = { T(-1), T(1), T(0) }, ds[3] = { T(-1), T(0), T(1) };
  relative = viskores::Vec<T, 3>(T(0));
  for (int c = 0; c < 3; ++c)
    jacobian[c] = viskores::Vec<T, 3>(T(0));
  for (int v = 0; v < 6; ++v)
  {
    const T axial = v < 3 ? T(1) - pc[2] : pc[2];
    const T sign = v < 3 ? T(-1) : T(1);
    const auto offset = points[v] - points[0];
    relative += offset * (bary[v % 3] * axial);
    jacobian[0] += offset * (dr[v % 3] * axial);
    jacobian[1] += offset * (ds[v % 3] * axial);
    jacobian[2] += offset * (bary[v % 3] * sign);
  }
}
template <typename T>
VISKORES_EXEC_CONT bool Coordinates(const viskores::Vec<viskores::Vec<T, 3>, 6>& points,
                                    const viskores::Vec<T, 3>& location,
                                    viskores::Vec<T, 3>& pc)
{
  pc = { T(1) / T(3), T(1) / T(3), T(.5) };
  const auto target = location - points[0];
  for (int iteration = 0; iteration < 40; ++iteration)
  {
    viskores::Vec<T, 3> mapped, j[3], delta;
    Evaluate(points, pc, mapped, j);
    const auto rhs = mapped - target;
    if (!hex::Solve(j, rhs, delta))
      return false;
    const T change = viskores::Max(viskores::Abs(delta[0]),
                                   viskores::Max(viskores::Abs(delta[1]), viskores::Abs(delta[2])));
    if (change <= T(128) * std::numeric_limits<T>::epsilon())
    {
      pc -= delta;
      return true;
    }
    T factor = T(1);
    viskores::Vec<T, 3> candidate, trial, unused[3];
    for (int backtrack = 0; backtrack < 12; ++backtrack)
    {
      candidate = pc - factor * delta;
      Evaluate(points, candidate, trial, unused);
      const auto error = trial - target;
      if (viskores::Dot(error, error) <= viskores::Dot(rhs, rhs))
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
