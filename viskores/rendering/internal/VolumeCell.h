//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#pragma once
#include <limits>
#include <viskores/CellShape.h>
#include <viskores/Math.h>
#include <viskores/rendering/internal/Hexahedron.h>
#include <viskores/rendering/internal/Pyramid.h>
#include <viskores/rendering/internal/Wedge.h>

namespace viskores
{
namespace rendering
{
namespace internal
{
namespace volume
{
template <typename T>
VISKORES_EXEC_CONT T LatticeIndex(T distance, T spacing)
{
  const T index = distance / spacing;
  const T nearest = viskores::Round(index);
  // Equivalent cell-face intersections differ by a few ulps. Canonicalize
  // boundaries near a sample plane before applying the half-open rule.
  const T tolerance = T(4) * T(std::numeric_limits<viskores::Float32>::epsilon()) *
    viskores::Max(T(1), viskores::Abs(index));
  return viskores::Ceil(viskores::Abs(index - nearest) <= tolerance ? nearest : index);
}

// The same local face numbering is used by MeshConnectivity/CellTables.
VISKORES_EXEC_CONT inline int Vertices(viskores::UInt8 shape)
{
  switch (shape)
  {
    case viskores::CELL_SHAPE_TETRA:
      return 4;
    case viskores::CELL_SHAPE_HEXAHEDRON:
      return 8;
    case viskores::CELL_SHAPE_WEDGE:
      return 6;
    case viskores::CELL_SHAPE_PYRAMID:
      return 5;
    default:
      return 0;
  }
}
VISKORES_EXEC_CONT inline int Faces(viskores::UInt8 shape)
{
  return shape == viskores::CELL_SHAPE_HEXAHEDRON ? 6
                                                  : (shape == viskores::CELL_SHAPE_TETRA ? 4 : 5);
}
VISKORES_EXEC_CONT inline int FaceSize(viskores::UInt8 shape, int face)
{
  if (shape == viskores::CELL_SHAPE_TETRA)
    return 3;
  if (shape == viskores::CELL_SHAPE_HEXAHEDRON)
    return 4;
  return shape == viskores::CELL_SHAPE_WEDGE ? wedge::FaceSize(face) : pyramid::FaceSize(face);
}
VISKORES_EXEC_CONT inline int FaceCorner(viskores::UInt8 shape, int face, int corner)
{
  if (shape == viskores::CELL_SHAPE_HEXAHEDRON)
    return hex::FaceCorner(face, corner);
  if (shape == viskores::CELL_SHAPE_WEDGE)
    return wedge::FaceCorner(face, corner);
  if (shape == viskores::CELL_SHAPE_PYRAMID)
    return pyramid::FaceCorner(face, corner);
  const int tetra[4][3] = { { 0, 3, 1 }, { 1, 2, 3 }, { 0, 2, 3 }, { 0, 2, 1 } };
  return tetra[face][corner];
}
}
}
}
}
