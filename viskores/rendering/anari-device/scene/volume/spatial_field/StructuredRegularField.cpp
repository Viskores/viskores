//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "StructuredRegularField.h"
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleUniformPointCoordinates.h>
#include <viskores/cont/CellSetSingleType.h>
#include <viskores/cont/DataSetBuilderUniform.h>

namespace viskores_device
{
StructuredRegularField::StructuredRegularField(ViskoresDeviceGlobalState* d)
  : SpatialField(d)
  , m_dataArray(this)
  , m_ghosts(this)
{
}

void StructuredRegularField::commitParameters()
{
  // Observe both arrays so map/unmap updates rebuild the retained topology/data.
  this->m_dataArray = getParamObject<Array3D>("data");
  this->m_ghosts = getParamObject<Array1D>("viskores.cellGhost");
  this->m_origin = getParam("origin", anari::math::float3{ 0, 0, 0 });
  this->m_spacing = getParam("spacing", anari::math::float3{ 1, 1, 1 });
}

void StructuredRegularField::finalize()
{
  this->m_valid = false;
  this->m_dataSet = {};
  try
  {
    if (!this->m_dataArray)
      throw std::runtime_error("structuredRegular requires a data Array3D");
    const auto dimensions = this->m_dataArray->size();
    viskores::Id points = 1, cells = 1;
    for (int a = 0; a < 3; ++a)
    {
      const auto count = static_cast<viskores::Id>(dimensions[a]);
      if (count < 2 || count > std::numeric_limits<viskores::Id>::max() / points ||
          count - 1 > std::numeric_limits<viskores::Id>::max() / cells)
        throw std::runtime_error("structuredRegular dimensions are invalid or overflow Id");
      points *= count;
      cells *= count - 1;
    }
    viskores::cont::ArrayHandle<viskores::UInt8> ghosts;
    bool excluded = false;
    if (this->m_ghosts)
    {
      if (this->m_ghosts->elementType() != ANARI_UINT8)
        throw std::runtime_error("viskores.cellGhost requires UInt8 values");
      viskores::cont::ArrayCopy(this->m_ghosts->dataAsViskoresArray(), ghosts);
      if (ghosts.GetNumberOfValues() != cells)
        throw std::runtime_error("structuredRegular ghost mask requires one value per source cell");
      const auto mask = ghosts.ReadPortal();
      for (viskores::Id cell = 0; cell < cells; ++cell)
        excluded = excluded || mask.Get(cell) != 0;
    }
    this->m_dataSet = viskores::cont::DataSetBuilderUniform::Create(
      viskores::Id3{ static_cast<viskores::Id>(dimensions[0]),
                     static_cast<viskores::Id>(dimensions[1]),
                     static_cast<viskores::Id>(dimensions[2]) },
      viskores::Vec3f{ this->m_origin[0], this->m_origin[1], this->m_origin[2] },
      viskores::Vec3f{ this->m_spacing[0], this->m_spacing[1], this->m_spacing[2] });
    auto scalars = this->m_dataArray->dataAsViskoresArray();
    if (!scalars.IsValueType<viskores::Float32>() && !scalars.IsValueType<viskores::Float64>())
    {
      viskores::cont::ArrayHandle<viskores::FloatDefault> converted;
      viskores::cont::ArrayCopy(scalars, converted);
      scalars = converted;
    }
    if (excluded)
    {
      // Arbitrary holes need explicit retained cells. Copy only used corners:
      // excluded exterior layers must not affect bounds or automatic spacing.
      if (cells > std::numeric_limits<viskores::Id>::max() / 8)
        throw std::runtime_error("structuredRegular retained connectivity overflows Id");
      for (int a = 0; a < 3; ++a)
        if (!std::isfinite(this->m_origin[a]) || !std::isfinite(this->m_spacing[a]) ||
            !(this->m_spacing[a] > 0.f))
          throw std::runtime_error(
            "Masked structuredRegular requires finite origin and positive spacing");
      const auto coordinates =
        this->m_dataSet.GetCoordinateSystem()
          .GetData()
          .AsArrayHandle<viskores::cont::ArrayHandleUniformPointCoordinates>();
      viskores::cont::ArrayHandle<viskores::Float64> values;
      viskores::cont::ArrayCopy(scalars, values);
      const auto xyz = coordinates.ReadPortal();
      const auto data = values.ReadPortal();
      const auto mask = ghosts.ReadPortal();
      std::vector<viskores::Id> remap(static_cast<std::size_t>(points), -1), connectivity;
      std::vector<viskores::Vec3f_32> retainedPoints;
      std::vector<viskores::Float64> retainedScalars;
      const viskores::Id nx = dimensions[0], ny = dimensions[1];
      viskores::Id cell = 0;
      for (viskores::Id k = 0; k < static_cast<viskores::Id>(dimensions[2]) - 1; ++k)
        for (viskores::Id j = 0; j < ny - 1; ++j)
          for (viskores::Id i = 0; i < nx - 1; ++i, ++cell)
          {
            if (mask.Get(cell) != 0)
              continue;
            const auto p = i + nx * (j + ny * k), plane = nx * ny;
            const viskores::Id corners[] = {
              p,         p + 1,         p + nx + 1,         p + nx,
              p + plane, p + plane + 1, p + plane + nx + 1, p + plane + nx
            };
            for (auto old : corners)
            {
              auto& id = remap[std::size_t(old)];
              if (id < 0)
              {
                id = viskores::Id(retainedPoints.size());
                retainedPoints.push_back(xyz.Get(old));
                retainedScalars.push_back(data.Get(old));
              }
              connectivity.push_back(id);
            }
          }
      viskores::cont::CellSetSingleType<> topology;
      topology.Fill(viskores::Id(retainedPoints.size()),
                    viskores::CELL_SHAPE_HEXAHEDRON,
                    8,
                    viskores::cont::make_ArrayHandleMove(std::move(connectivity)));
      this->m_dataSet = {};
      this->m_dataSet.SetCellSet(topology);
      this->m_dataSet.AddCoordinateSystem(viskores::cont::CoordinateSystem(
        "coords", viskores::cont::make_ArrayHandleMove(std::move(retainedPoints))));
      scalars = viskores::cont::make_ArrayHandleMove(std::move(retainedScalars));
    }
    this->m_dataSet.AddPointField("data", scalars);
    std::vector<viskores::UInt8> geometryGhosts;
    if (excluded)
    {
      const auto mask = ghosts.ReadPortal();
      geometryGhosts.reserve(static_cast<std::size_t>(cells));
      for (viskores::Id cell = 0; cell < cells; ++cell)
        geometryGhosts.push_back(mask.Get(cell) == 0 ? 0 : 1);
    }
    this->updateGeometryVersion({ static_cast<viskores::Id>(dimensions[0]),
                                  static_cast<viskores::Id>(dimensions[1]),
                                  static_cast<viskores::Id>(dimensions[2]) },
                                { this->m_origin[0],
                                  this->m_origin[1],
                                  this->m_origin[2],
                                  this->m_spacing[0],
                                  this->m_spacing[1],
                                  this->m_spacing[2] },
                                std::move(geometryGhosts));
    this->m_valid = true;
  }
  catch (const std::exception& error)
  {
    this->m_dataSet = {};
    this->reportMessage(ANARI_SEVERITY_ERROR, "Invalid structuredRegular field: %s", error.what());
  }
}

bool StructuredRegularField::isValid() const
{
  return this->m_valid;
}
} // namespace viskores_device
