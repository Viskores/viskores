//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#pragma once

#include "SpatialField.h"
#include "array/Array1D.h"
#include <helium/utility/ChangeObserverPtr.h>

namespace viskores_device
{
// Homogeneous or mixed tetrahedra, validated hexahedra, planar convex wedges, or planar-base convex pyramids with vertex/cell scalars.
struct UnstructuredField : public SpatialField
{
  explicit UnstructuredField(ViskoresDeviceGlobalState* state);
  void commitParameters() override;
  void finalize() override;
  bool isValid() const override;
  bool hasGhostCells() const
  {
    return this->m_hasGhostCells;
  }
  bool hasMixedCells() const
  {
    return this->m_hasMixedCells;
  }
  bool hasWarpedCells() const
  {
    return this->m_hasWarpedCells;
  }

private:
  helium::ChangeObserverPtr<Array1D> m_positions;
  helium::ChangeObserverPtr<Array1D> m_vertexData;
  helium::ChangeObserverPtr<Array1D> m_cellData;
  helium::ChangeObserverPtr<Array1D> m_indices;
  helium::ChangeObserverPtr<Array1D> m_cellTypes;
  helium::ChangeObserverPtr<Array1D> m_cellStarts;
  helium::ChangeObserverPtr<Array1D> m_cellGhost;
  bool m_hasGhostCells{ false };
  bool m_valid{ false };
  bool m_hasMixedCells{ false };
  bool m_hasWarpedCells{ false };
};
}
