//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "StructuredRectilinearField.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleCartesianProduct.h>
#include <viskores/cont/CellSetSingleType.h>
#include <viskores/cont/DataSetBuilderRectilinear.h>

namespace viskores_device
{
StructuredRectilinearField::StructuredRectilinearField(ViskoresDeviceGlobalState* state)
  : SpatialField(state)
  , m_x(this)
  , m_y(this)
  , m_z(this)
  , m_vertexData(this)
  , m_cellData(this)
  , m_ghosts(this)
{
}
void StructuredRectilinearField::commitParameters()
{
  this->m_x = getParamObject<Array1D>("axis.x");
  this->m_y = getParamObject<Array1D>("axis.y");
  this->m_z = getParamObject<Array1D>("axis.z");
  this->m_vertexData = getParamObject<Array1D>("vertex.data");
  this->m_cellData = getParamObject<Array1D>("cell.data");
  this->m_ghosts = getParamObject<Array1D>("viskores.cellGhost");
}
void StructuredRectilinearField::finalize()
{
  this->m_valid = false;
  this->m_dataSet = {};
  try
  {
    const Array1D* sourceAxes[] = { this->m_x.get(), this->m_y.get(), this->m_z.get() };
    viskores::cont::ArrayHandle<float> axes[3];
    viskores::Id points = 1, cells = 1, dimensions[3];
    for (int axis = 0; axis < 3; ++axis)
    {
      if (!sourceAxes[axis] || sourceAxes[axis]->elementType() != ANARI_FLOAT32)
        throw std::runtime_error("Rectilinear axes require Float32 arrays");
      viskores::cont::ArrayCopy(sourceAxes[axis]->dataAsViskoresArray(), axes[axis]);
      const auto count = axes[axis].GetNumberOfValues();
      if (count < 2 || count > std::numeric_limits<viskores::Id>::max() / points ||
          count - 1 > std::numeric_limits<viskores::Id>::max() / cells)
        throw std::runtime_error("Rectilinear dimensions are invalid or overflow Id");
      const auto values = axes[axis].ReadPortal();
      for (viskores::Id i = 0; i < count; ++i)
        if (!std::isfinite(values.Get(i)) || (i > 0 && !(values.Get(i) > values.Get(i - 1))))
          throw std::runtime_error("Rectilinear axes must be finite and strictly increasing");
      dimensions[axis] = count;
      points *= count;
      cells *= count - 1;
    }
    const auto* source = this->m_vertexData ? this->m_vertexData.get() : this->m_cellData.get();
    if (!source)
      throw std::runtime_error("Rectilinear vertex.data or cell.data is required");
    const auto type = source->elementType();
    if (type != ANARI_FLOAT32 && type != ANARI_FLOAT64 && type != ANARI_UFIXED8 &&
        type != ANARI_FIXED16 && type != ANARI_UFIXED16)
      throw std::runtime_error("Unsupported rectilinear scalar element type");
    viskores::cont::ArrayHandle<float> scalars;
    viskores::cont::ArrayCopy(source->dataAsViskoresArray(), scalars);
    if (scalars.GetNumberOfValues() != (this->m_vertexData ? points : cells))
      throw std::runtime_error("Rectilinear scalar length does not match its association");
    {
      auto values = scalars.WritePortal();
      const float divisor = type == ANARI_UFIXED8
        ? 255.f
        : (type == ANARI_UFIXED16 ? 65535.f : (type == ANARI_FIXED16 ? 32767.f : 1.f));
      for (viskores::Id i = 0; i < scalars.GetNumberOfValues(); ++i)
      {
        const float value = values.Get(i);
        if (!std::isfinite(value))
          throw std::runtime_error("Nonfinite rectilinear scalar");
        values.Set(i, type == ANARI_FIXED16 ? std::max(-1.f, value / divisor) : value / divisor);
      }
    }
    viskores::cont::ArrayHandle<viskores::UInt8> ghosts;
    bool excluded = false;
    if (this->m_ghosts)
    {
      if (this->m_ghosts->elementType() != ANARI_UINT8)
        throw std::runtime_error("viskores.cellGhost requires UInt8 values");
      viskores::cont::ArrayCopy(this->m_ghosts->dataAsViskoresArray(), ghosts);
      if (ghosts.GetNumberOfValues() != cells)
        throw std::runtime_error("Rectilinear ghost mask requires one value per source cell");
      const auto mask = ghosts.ReadPortal();
      for (viskores::Id cell = 0; cell < cells; ++cell)
        excluded = excluded || mask.Get(cell) != 0;
    }
    if (!excluded)
      this->m_dataSet =
        viskores::cont::DataSetBuilderRectilinear::Create(axes[0], axes[1], axes[2]);
    else
    {
      // Arbitrary holes require retained-cell topology. Compact only the used
      // corners so ghost-only points cannot alter bounds or sample spacing.
      if (cells > std::numeric_limits<viskores::Id>::max() / 8)
        throw std::runtime_error("Rectilinear retained connectivity overflows Id");
      const auto coordinates =
        viskores::cont::make_ArrayHandleCartesianProduct(axes[0], axes[1], axes[2]);
      const auto xyz = coordinates.ReadPortal();
      const auto mask = ghosts.ReadPortal();
      const auto data = scalars.ReadPortal();
      std::vector<viskores::Id> remap(static_cast<std::size_t>(points), -1), connectivity;
      std::vector<viskores::Vec3f_32> retainedPoints;
      std::vector<float> retainedScalars;
      const auto nx = dimensions[0], ny = dimensions[1];
      viskores::Id cell = 0;
      for (viskores::Id k = 0; k < dimensions[2] - 1; ++k)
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
                if (this->m_vertexData)
                  retainedScalars.push_back(data.Get(old));
              }
              connectivity.push_back(id);
            }
            if (!this->m_vertexData)
              retainedScalars.push_back(data.Get(cell));
          }
      viskores::cont::CellSetSingleType<> topology;
      topology.Fill(viskores::Id(retainedPoints.size()),
                    viskores::CELL_SHAPE_HEXAHEDRON,
                    8,
                    viskores::cont::make_ArrayHandleMove(std::move(connectivity)));
      this->m_dataSet.SetCellSet(topology);
      this->m_dataSet.AddCoordinateSystem(viskores::cont::CoordinateSystem(
        "coords", viskores::cont::make_ArrayHandleMove(std::move(retainedPoints))));
      scalars = viskores::cont::make_ArrayHandleMove(std::move(retainedScalars));
    }
    if (this->m_vertexData)
      this->m_dataSet.AddPointField("data", scalars);
    else
      this->m_dataSet.AddCellField("data", scalars);
    std::vector<viskores::UInt8> geometryGhosts;
    if (excluded)
    {
      const auto mask = ghosts.ReadPortal();
      geometryGhosts.reserve(static_cast<std::size_t>(cells));
      for (viskores::Id cell = 0; cell < cells; ++cell)
        geometryGhosts.push_back(mask.Get(cell) == 0 ? 0 : 1);
    }
    std::vector<float> geometryAxes;
    for (int axis = 0; axis < 3; ++axis)
    {
      const auto values = axes[axis].ReadPortal();
      for (viskores::Id i = 0; i < dimensions[axis]; ++i)
        geometryAxes.push_back(values.Get(i));
    }
    this->updateGeometryVersion({ dimensions[0], dimensions[1], dimensions[2] },
                                std::move(geometryAxes),
                                std::move(geometryGhosts));
    this->m_valid = true;
  }
  catch (const std::exception& error)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR, "Invalid rectilinear field: %s", error.what());
  }
}
bool StructuredRectilinearField::isValid() const
{
  return this->m_valid;
}
}
