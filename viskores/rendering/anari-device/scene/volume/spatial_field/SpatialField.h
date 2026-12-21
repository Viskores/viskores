//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#pragma once

#include "Object.h"
// Viskores
#include <viskores/cont/DataSet.h>
#include <array>
#include <cstdint>
#include <vector>

namespace viskores_device
{

struct SpatialField : public Object
{
  SpatialField(ViskoresDeviceGlobalState* d);
  virtual ~SpatialField();
  static SpatialField* createInstance(std::string_view subtype, ViskoresDeviceGlobalState* d);

  viskores::cont::DataSet getDataSet() const { return this->m_dataSet; }

  std::uint64_t geometryVersion() const
  {
    return this->m_geometryVersion;
  }

protected:
  // Structured builders compare original axes/dimensions and normalized ghosts.
  // Scalar-only commits leave the geometry revision unchanged.
  void updateGeometryVersion(const std::array<viskores::Id, 3>& dimensions,
                             std::vector<float> coordinates,
                             std::vector<viskores::UInt8> ghosts);
  viskores::cont::DataSet m_dataSet;

private:
  std::uint64_t m_geometryVersion{ 0 };
  std::array<viskores::Id, 3> m_geometryDimensions{};
  std::vector<float> m_geometryCoordinates;
  std::vector<viskores::UInt8> m_geometryGhosts;
};

struct UnknownSpatialField : public SpatialField
{
  UnknownSpatialField(ViskoresDeviceGlobalState* d);

  void commitParameters() override;
  void finalize() override;

  bool isValid() const override;
};

} // namespace viskores_device

VISKORES_ANARI_TYPEFOR_SPECIALIZATION(viskores_device::SpatialField*, ANARI_SPATIAL_FIELD);
