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
struct StructuredRectilinearField : public SpatialField
{
  explicit StructuredRectilinearField(ViskoresDeviceGlobalState* state);
  void commitParameters() override;
  void finalize() override;
  bool isValid() const override;

private:
  helium::ChangeObserverPtr<Array1D> m_x, m_y, m_z;
  helium::ChangeObserverPtr<Array1D> m_vertexData, m_cellData, m_ghosts;
  bool m_valid{ false };
};
}
