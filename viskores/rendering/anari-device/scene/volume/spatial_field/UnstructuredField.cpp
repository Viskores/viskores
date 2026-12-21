//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "UnstructuredField.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <array>
#include <stdexcept>
#include <vector>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/CellSetSingleType.h>
#include <viskores/cont/CellSetExplicit.h>
#include <viskores/rendering/internal/VolumeCell.h>
#include <viskores/rendering/internal/Hexahedron.h>
#include <viskores/rendering/internal/Wedge.h>
#include <viskores/rendering/internal/Pyramid.h>

namespace viskores_device
{
namespace
{
namespace hex = viskores::rendering::internal::hex;
// A sufficient global injectivity certificate. For one fixed linear transform
// (positive diagonal weights times inverse center Jacobian), require the
// symmetric Jacobian to be positive definite at all eight corners. Its interior
// is a convex combination of those corner matrices, so strong monotonicity
// excludes folds and self-intersections throughout the closed reference cube.
void ValidateWarpedHex(const viskores::Vec3f_64 points[8])
{
  viskores::Vec<viskores::Vec3f_64, 8> positions;
  for (int v = 0; v < 8; ++v)
    positions[v] = points[v];
  viskores::Vec3f_64 value, center[3], normalized[8][3];
  hex::Evaluate(positions, viskores::Vec3f_64(.5), value, center);
  for (int corner = 0; corner < 8; ++corner)
  {
    viskores::Vec3f_64 j[3];
    hex::Evaluate(
      positions,
      viskores::Vec3f_64(double(corner & 1), double((corner >> 1) & 1), double((corner >> 2) & 1)),
      value,
      j);
    for (int column = 0; column < 3; ++column)
      if (!hex::Solve(center, j[column], normalized[corner][column]))
        throw std::runtime_error("Singular warped hexahedron");
  }
  // Small fixed preconditioner search also certifies steep graph/shear cells.
  // Every accepted candidate still uses the same transform at all corners.
  const double weights[] = { 1., .125, .015625 };
  for (double wx : weights)
    for (double wy : weights)
      for (double wz : weights)
      {
        const double weight[] = { wx, wy, wz };
        bool certified = true;
        for (int corner = 0; corner < 8; ++corner)
        {
          double s[3][3], scale = 1.;
          for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
            {
              s[r][c] =
                .5 * (weight[r] * normalized[corner][c][r] + weight[c] * normalized[corner][r][c]);
              scale = std::max(scale, std::abs(s[r][c]));
            }
          const double minor = s[0][0] * s[1][1] - s[0][1] * s[0][1];
          const double determinant = s[0][0] * (s[1][1] * s[2][2] - s[1][2] * s[1][2]) -
            s[0][1] * (s[0][1] * s[2][2] - s[1][2] * s[0][2]) +
            s[0][2] * (s[0][1] * s[1][2] - s[1][1] * s[0][2]);
          const double tolerance = 1024. * std::numeric_limits<double>::epsilon() * scale;
          if (!(s[0][0] > tolerance && minor > tolerance * scale &&
                determinant > tolerance * scale * scale))
          {
            certified = false;
            break;
          }
        }
        if (certified)
          return;
      }
  throw std::runtime_error(
    "Warped hexahedron is folded, degenerate, or fails the conservative injectivity certificate");
}
// Match coincident face vertices even when the input duplicates point IDs.
// This is interface validation, not a general overlap/AMR mesh validator.
void ValidateMixedInterfaces(const std::vector<viskores::Vec3f_32>& points,
                             const std::vector<viskores::UInt8>& shapes,
                             const std::vector<viskores::Id>& connectivity,
                             const std::vector<viskores::Id>& offsets)
{
  namespace volume = viskores::rendering::internal::volume;
  struct Face
  {
    viskores::UInt8 Shape;
    std::vector<viskores::Id> Cycle;
    hex::Patch Patch;
  };
  std::map<std::array<float, 3>, viskores::Id> labels;
  std::vector<viskores::Id> ids(points.size());
  for (std::size_t i = 0; i < points.size(); ++i)
  {
    const auto p = points[i];
    const std::array<float, 3> key = { p[0], p[1], p[2] };
    ids[i] = labels.emplace(key, viskores::Id(labels.size())).first->second;
  }
  std::map<std::vector<viskores::Id>, std::vector<Face>> faces;
  for (std::size_t cell = 0; cell < shapes.size(); ++cell)
    for (int face = 0; face < volume::Faces(shapes[cell]); ++face)
    {
      Face record;
      record.Shape = shapes[cell];
      for (int v = 0; v < volume::FaceSize(shapes[cell], face); ++v)
      {
        const auto id =
          connectivity[std::size_t(offsets[cell]) + volume::FaceCorner(shapes[cell], face, v)];
        record.Cycle.push_back(ids[std::size_t(id)]);
        record.Patch[v] = viskores::Vec3f_64(points[std::size_t(id)]);
      }
      auto key = record.Cycle;
      std::sort(key.begin(), key.end());
      auto& sharing = faces[key];
      sharing.push_back(record);
      if (sharing.size() > 2)
        throw std::runtime_error("Nonmanifold mixed-cell face");
      if (key.size() == 4 && sharing.size() == 2)
      {
        const auto edges = [](const std::vector<viskores::Id>& cycle)
        {
          std::vector<std::pair<viskores::Id, viskores::Id>> result;
          for (std::size_t i = 0; i < cycle.size(); ++i)
            result.push_back(std::minmax(cycle[i], cycle[(i + 1) % cycle.size()]));
          std::sort(result.begin(), result.end());
          return result;
        };
        if (edges(sharing[0].Cycle) != edges(sharing[1].Cycle))
          throw std::runtime_error("Incompatible mixed-cell quad parameterizations");
        if ((sharing[0].Shape != viskores::CELL_SHAPE_HEXAHEDRON ||
             sharing[1].Shape != viskores::CELL_SHAPE_HEXAHEDRON) &&
            !hex::IsPlanar(record.Patch))
          throw std::runtime_error("Warped quad interfaces require matching hexahedra");
      }
    }
  for (const auto& item : faces)
    if (item.first.size() == 4)
      for (int omitted = 0; omitted < 4; ++omitted)
      {
        auto triangle = item.first;
        triangle.erase(triangle.begin() + omitted);
        if (faces.find(triangle) != faces.end())
          throw std::runtime_error("Split triangle-on-quad mixed interfaces are unsupported");
      }
}

// A convex planar quadrilateral base and an off-plane apex define a
// nonsingular bilinear-base cone for t<1. Only the apex has collapsed coordinates.
void ValidatePyramid(const viskores::Vec3f_64 points[8])
{
  namespace pyramid = viskores::rendering::internal::pyramid;
  double scale = 0.;
  viskores::Vec3f_64 center(0.);
  for (int v = 0; v < 5; ++v)
  {
    scale = std::max(scale, viskores::Magnitude(points[v] - points[0]));
    center += (points[v] - points[0]) / 5.;
    for (int other = 0; other < v; ++other)
      if (points[v] == points[other])
        throw std::runtime_error("Pyramid has coincident vertices");
  }
  if (!(scale > 0.) || !std::isfinite(scale))
    throw std::runtime_error("Degenerate pyramid");
  const double tolerance = 128. * std::numeric_limits<double>::epsilon() * scale;
  for (int face = 0; face < 5; ++face)
  {
    const int count = pyramid::FaceSize(face);
    const auto a = points[pyramid::FaceCorner(face, 0)];
    auto normal = viskores::Cross(points[pyramid::FaceCorner(face, 1)] - a,
                                  points[pyramid::FaceCorner(face, 2)] - a);
    const double length = viskores::Magnitude(normal);
    if (!(length > tolerance * scale))
      throw std::runtime_error("Degenerate pyramid face");
    normal /= length;
    if (count == 4 &&
        std::abs(viskores::Dot(normal, points[pyramid::FaceCorner(face, 3)] - a)) > tolerance)
      throw std::runtime_error("Pyramid base must be planar");
    const double inward = viskores::Dot(normal, center - (a - points[0]));
    if (std::abs(inward) <= tolerance)
      throw std::runtime_error("Pyramid apex must be off the base plane");
    if (inward < 0.)
      normal = -normal;
    for (int v = 0; v < 5; ++v)
    {
      bool onFace = false;
      for (int corner = 0; corner < count; ++corner)
        onFace = onFace || v == pyramid::FaceCorner(face, corner);
      if (!onFace && viskores::Dot(normal, points[v] - a) <= tolerance)
        throw std::runtime_error("Pyramid must have a strictly convex interior");
    }
    double orientation = 0.;
    for (int v = 0; v < count; ++v)
    {
      const auto edge =
        points[pyramid::FaceCorner(face, (v + 1) % count)] - points[pyramid::FaceCorner(face, v)];
      const auto next = points[pyramid::FaceCorner(face, (v + 2) % count)] -
        points[pyramid::FaceCorner(face, (v + 1) % count)];
      const double turn = viskores::Dot(normal, viskores::Cross(edge, next));
      if (std::abs(turn) <= tolerance * scale || (v && turn * orientation <= 0.))
        throw std::runtime_error("Crossed, concave, or degenerate pyramid base");
      orientation = turn;
    }
  }
}
// Initial wedge contract: convex planar faces and a nonsingular native
// six-node map throughout the prism, not a tetrahedral approximation.
void ValidateWedge(const viskores::Vec3f_64 input[8])
{
  namespace wedge = viskores::rendering::internal::wedge;
  viskores::Vec<viskores::Vec3f_64, 6> points;
  viskores::Vec3f_64 center(0.);
  double scale = 0.;
  for (int v = 0; v < 6; ++v)
  {
    points[v] = input[v];
    center += (input[v] - input[0]) / 6.;
    scale = std::max(scale, viskores::Magnitude(input[v] - input[0]));
    for (int other = 0; other < v; ++other)
      if (input[v] == input[other])
        throw std::runtime_error("Wedge has coincident vertices");
  }
  if (!(scale > 0.) || !std::isfinite(scale))
    throw std::runtime_error("Degenerate wedge");
  const double tolerance = 128. * std::numeric_limits<double>::epsilon() * scale;
  for (int face = 0; face < 5; ++face)
  {
    const int count = wedge::FaceSize(face);
    const auto a = points[wedge::FaceCorner(face, 0)];
    auto normal = viskores::Cross(points[wedge::FaceCorner(face, 1)] - a,
                                  points[wedge::FaceCorner(face, 2)] - a);
    const double length = viskores::Magnitude(normal);
    if (!(length > tolerance * scale))
      throw std::runtime_error("Degenerate wedge face");
    normal /= length;
    if (count == 4 &&
        std::abs(viskores::Dot(normal, points[wedge::FaceCorner(face, 3)] - a)) > tolerance)
      throw std::runtime_error("Warped wedge faces are not supported in this milestone");
    const double inward = viskores::Dot(normal, center - (a - points[0]));
    if (std::abs(inward) <= tolerance)
      throw std::runtime_error("Degenerate wedge interior");
    if (inward < 0.)
      normal = -normal;
    for (int v = 0; v < 6; ++v)
    {
      bool onFace = false;
      for (int corner = 0; corner < count; ++corner)
        onFace = onFace || v == wedge::FaceCorner(face, corner);
      if (!onFace && viskores::Dot(normal, points[v] - a) <= tolerance)
        throw std::runtime_error("Wedge must have a strictly convex interior");
    }
    double orientation = 0.;
    for (int v = 0; v < count; ++v)
    {
      const auto edge =
        points[wedge::FaceCorner(face, (v + 1) % count)] - points[wedge::FaceCorner(face, v)];
      const auto next = points[wedge::FaceCorner(face, (v + 2) % count)] -
        points[wedge::FaceCorner(face, (v + 1) % count)];
      const double turn = viskores::Dot(normal, viskores::Cross(edge, next));
      if (std::abs(turn) <= tolerance * scale || (v && turn * orientation <= 0.))
        throw std::runtime_error("Crossed or degenerate wedge face");
      orientation = turn;
    }
  }
  // det(J) is affine over the reference triangle and quadratic along t.
  // Check each triangular corner's quadratic, including its interior extremum.
  double orientation = 0.;
  for (int vertex = 0; vertex < 3; ++vertex)
  {
    double d[3];
    for (int axial = 0; axial < 3; ++axial)
    {
      viskores::Vec3f_64 value, j[3];
      wedge::Evaluate(points,
                      viskores::Vec3f_64(vertex == 1 ? 1. : 0., vertex == 2 ? 1. : 0., .5 * axial),
                      value,
                      j);
      d[axial] = viskores::Dot(j[0], viskores::Cross(j[1], j[2]));
    }
    if (!vertex)
      orientation = d[0] > 0. ? 1. : -1.;
    const double a = 2. * (d[2] + d[0] - 2. * d[1]), b = d[2] - d[0] - a;
    double minimum = std::min({ orientation * d[0], orientation * d[1], orientation * d[2] });
    if (a != 0.)
    {
      const double t = -b / (2. * a);
      if (t > 0. && t < 1.)
        minimum = std::min(minimum, orientation * (d[0] + t * (b + t * a)));
    }
    if (!std::isfinite(minimum) || minimum <= tolerance * scale * scale)
      throw std::runtime_error("Folded or singular wedge map");
  }
}
// Retain the planar convex contract; warped cells need an injectivity certificate.
bool ValidateHex(const viskores::Vec3f_64 points[8])
{
  constexpr int faces[6][4] = { { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 },
                                { 0, 4, 7, 3 }, { 0, 3, 2, 1 }, { 4, 5, 6, 7 } };
  double scale = 0.;
  viskores::Vec3f_64 center(0.);
  for (int v = 0; v < 8; ++v)
  {
    scale = std::max(scale, viskores::Magnitude(points[v] - points[0]));
    center += (points[v] - points[0]) / 8.;
    for (int other = 0; other < v; ++other)
      if (points[v] == points[other])
        throw std::runtime_error("Hexahedron has coincident vertices");
  }
  const double tolerance = 128. * std::numeric_limits<double>::epsilon() * scale;
  if (!(scale > 0.) || !std::isfinite(scale))
    throw std::runtime_error("Degenerate hexahedron");
  bool warped = false;
  for (const auto& face : faces)
  {
    const auto a = points[face[0]];
    const auto normal = viskores::Cross(points[face[1]] - a, points[face[2]] - a);
    const double area = viskores::Magnitude(normal);
    if (!(area > tolerance * scale))
      throw std::runtime_error("Degenerate hexahedral face");
    warped = warped || std::abs(viskores::Dot(normal, points[face[3]] - a)) > tolerance * area;
  }
  if (warped)
  {
    ValidateWarpedHex(points);
    return true;
  }
  for (const auto& face : faces)
  {
    const auto a = points[face[0]];
    auto normal = viskores::Cross(points[face[1]] - a, points[face[2]] - a);
    const double length = viskores::Magnitude(normal);
    if (!(length > tolerance * scale))
      throw std::runtime_error("Degenerate hexahedral face");
    normal /= length;
    const double inward = viskores::Dot(normal, center - (a - points[0]));
    if (std::abs(inward) <= tolerance)
      throw std::runtime_error("Degenerate hexahedral interior");
    if (inward < 0.)
      normal = -normal;
    for (int v = 0; v < 8; ++v)
    {
      bool onFace = false;
      for (int corner : face)
        onFace = onFace || v == corner;
      if (!onFace && viskores::Dot(normal, points[v] - a) <= tolerance)
        throw std::runtime_error("Hexahedron must have a strictly convex interior");
    }
    // Reject crossed, concave, and collinear quad edges.
    double orientation = 0.;
    for (int corner = 0; corner < 4; ++corner)
    {
      const auto edge = points[face[(corner + 1) % 4]] - points[face[corner]];
      const auto next = points[face[(corner + 2) % 4]] - points[face[(corner + 1) % 4]];
      const double turn = viskores::Dot(normal, viskores::Cross(edge, next));
      if (std::abs(turn) <= tolerance * scale || (corner && turn * orientation <= 0.))
        throw std::runtime_error("Hexahedral faces must be strictly convex quads");
      orientation = turn;
    }
  }
  return false;
}
}

UnstructuredField::UnstructuredField(ViskoresDeviceGlobalState* state)
  : SpatialField(state)
  , m_positions(this)
  , m_vertexData(this)
  , m_cellData(this)
  , m_indices(this)
  , m_cellTypes(this)
  , m_cellStarts(this)
  , m_cellGhost(this)
{
}

void UnstructuredField::commitParameters()
{
  this->m_positions = getParamObject<Array1D>("vertex.position");
  this->m_vertexData = getParamObject<Array1D>("vertex.data");
  this->m_cellData = getParamObject<Array1D>("cell.data");
  this->m_indices = getParamObject<Array1D>("index");
  this->m_cellTypes = getParamObject<Array1D>("cell.type");
  this->m_cellStarts = getParamObject<Array1D>("cell.index");
  this->m_cellGhost = getParamObject<Array1D>("viskores.cellGhost");
}

void UnstructuredField::finalize()
{
  this->m_valid = false;
  this->m_hasGhostCells = false;
  this->m_hasWarpedCells = false;
  this->m_hasMixedCells = false;
  this->m_dataSet = {};
  try
  {
    const auto* values = this->m_vertexData ? this->m_vertexData.get() : this->m_cellData.get();
    if (!this->m_positions || !values || !this->m_indices || !this->m_cellTypes ||
        !this->m_cellStarts)
      throw std::runtime_error("Required unstructured arrays are missing");
    if (this->m_positions->elementType() != ANARI_FLOAT32_VEC3 ||
        this->m_indices->elementType() != ANARI_UINT32 ||
        this->m_cellTypes->elementType() != ANARI_UINT8 ||
        this->m_cellStarts->elementType() != ANARI_UINT32)
      throw std::runtime_error("Unstructured array element types do not match the ANARI schema");
    const auto type = values->elementType();
    if (type != ANARI_FLOAT32 && type != ANARI_FLOAT64 && type != ANARI_UFIXED8 &&
        type != ANARI_FIXED16 && type != ANARI_UFIXED16)
      throw std::runtime_error("Unsupported unstructured scalar element type");

    viskores::cont::ArrayHandle<viskores::Vec3f_32> positions;
    viskores::cont::ArrayHandle<viskores::UInt32> indices, starts;
    viskores::cont::ArrayHandle<viskores::UInt8> types;
    viskores::cont::ArrayHandle<float> scalars;
    viskores::cont::ArrayCopy(this->m_positions->dataAsViskoresArray(), positions);
    viskores::cont::ArrayCopy(this->m_indices->dataAsViskoresArray(), indices);
    viskores::cont::ArrayCopy(this->m_cellStarts->dataAsViskoresArray(), starts);
    viskores::cont::ArrayCopy(this->m_cellTypes->dataAsViskoresArray(), types);
    viskores::cont::ArrayCopy(values->dataAsViskoresArray(), scalars);
    const auto points = positions.GetNumberOfValues(), cells = starts.GetNumberOfValues();
    if (!points || !cells || types.GetNumberOfValues() != cells ||
        scalars.GetNumberOfValues() != (this->m_vertexData ? points : cells))
      throw std::runtime_error("Unstructured array lengths are inconsistent or empty");
    viskores::cont::ArrayHandle<viskores::UInt8> ghosts;
    if (this->m_cellGhost)
    {
      if (this->m_cellGhost->elementType() != ANARI_UINT8)
        throw std::runtime_error("viskores.cellGhost requires one UInt8 value per cell");
      viskores::cont::ArrayCopy(this->m_cellGhost->dataAsViskoresArray(), ghosts);
      if (ghosts.GetNumberOfValues() != cells)
        throw std::runtime_error("viskores.cellGhost requires one UInt8 value per cell");
    }
    const auto ghostValues = ghosts.ReadPortal();
    const auto xyz = positions.ReadPortal();
    for (viskores::Id i = 0; i < points; ++i)
      for (int c = 0; c < 3; ++c)
        if (!std::isfinite(xyz.Get(i)[c]))
          throw std::runtime_error("Nonfinite unstructured vertex position");
    {
      auto scalar = scalars.WritePortal();
      const float divisor = type == ANARI_UFIXED8
        ? 255.f
        : (type == ANARI_UFIXED16 ? 65535.f : (type == ANARI_FIXED16 ? 32767.f : 1.f));
      for (viskores::Id i = 0; i < scalars.GetNumberOfValues(); ++i)
      {
        const float value = scalar.Get(i);
        if (!std::isfinite(value))
          throw std::runtime_error("Nonfinite unstructured scalar value");
        scalar.Set(i, type == ANARI_FIXED16 ? std::max(-1.f, value / divisor) : value / divisor);
      }
    }
    const auto input = indices.ReadPortal(), offsets = starts.ReadPortal();
    const auto shapes = types.ReadPortal();
    std::vector<viskores::Id> connectivity, cellOffsets, activeCells;
    std::vector<viskores::UInt8> cellShapes;
    for (viskores::Id cell = 0; cell < cells; ++cell)
    {
      const auto shape = shapes.Get(cell);
      const int verticesPerCell = viskores::rendering::internal::volume::Vertices(shape);
      if (!verticesPerCell)
        throw std::runtime_error("Unsupported unstructured cell type");
      const auto start = static_cast<viskores::Id>(offsets.Get(cell));
      if (start > indices.GetNumberOfValues() ||
          indices.GetNumberOfValues() - start < verticesPerCell)
        throw std::runtime_error("Unstructured cell.index is outside the index array");
      viskores::Vec3f_64 p[8];
      for (int v = 0; v < verticesPerCell; ++v)
      {
        const auto index = static_cast<viskores::Id>(input.Get(start + v));
        if (index >= points)
          throw std::runtime_error("Unstructured vertex index is outside vertex.position");
        p[v] = viskores::Vec3f_64(xyz.Get(index));
      }
      bool warped = false;
      if (shape == viskores::CELL_SHAPE_HEXAHEDRON)
        warped = ValidateHex(p);
      else if (shape == viskores::CELL_SHAPE_WEDGE)
        ValidateWedge(p);
      else if (shape == viskores::CELL_SHAPE_PYRAMID)
        ValidatePyramid(p);
      else
      {
        const auto determinant =
          viskores::Dot(p[1] - p[0], viskores::Cross(p[2] - p[0], p[3] - p[0]));
        if (!std::isfinite(determinant) || determinant == 0.)
          throw std::runtime_error("Degenerate tetrahedron");
      }
      // Validate source arrays/cells, but retain only visible topology. Removing
      // ghosts before adjacency/locator construction also handles duplicates.
      if (this->m_cellGhost && ghostValues.Get(cell) != 0)
      {
        this->m_hasGhostCells = true;
        continue;
      }
      this->m_hasMixedCells =
        this->m_hasMixedCells || (!cellShapes.empty() && shape != cellShapes.front());
      this->m_hasWarpedCells = this->m_hasWarpedCells || warped;
      cellOffsets.push_back(viskores::Id(connectivity.size()));
      cellShapes.push_back(shape);
      if (this->m_cellGhost && !this->m_vertexData)
        activeCells.push_back(cell);
      for (int v = 0; v < verticesPerCell; ++v)
        connectivity.push_back(static_cast<viskores::Id>(input.Get(start + v)));
    }
    cellOffsets.push_back(viskores::Id(connectivity.size()));
    if (this->m_hasGhostCells)
    {
      // Compact points as well: ghost-only coordinates must not expand bounds
      // or alter automatic world-space sample spacing of this/other volumes.
      const auto scalar = scalars.ReadPortal();
      std::vector<viskores::Id> remap(static_cast<std::size_t>(points), -1);
      std::vector<viskores::Vec3f_32> compactPoints;
      std::vector<float> compactScalars;
      for (auto& index : connectivity)
      {
        auto& mapped = remap[std::size_t(index)];
        if (mapped < 0)
        {
          mapped = viskores::Id(compactPoints.size());
          compactPoints.push_back(xyz.Get(index));
          if (this->m_vertexData)
            compactScalars.push_back(scalar.Get(index));
        }
        index = mapped;
      }
      if (!this->m_vertexData)
        for (auto cell : activeCells)
          compactScalars.push_back(scalar.Get(cell));
      positions = viskores::cont::make_ArrayHandleMove(std::move(compactPoints));
      scalars = viskores::cont::make_ArrayHandleMove(std::move(compactScalars));
    }
    const auto retainedPoints = positions.GetNumberOfValues();
    const auto firstShape = cellShapes.empty() ? shapes.Get(0) : cellShapes.front();
    this->m_dataSet.AddCoordinateSystem(viskores::cont::CoordinateSystem("coords", positions));
    if (this->m_hasMixedCells)
    {
      std::vector<viskores::Vec3f_32> hostPoints(static_cast<std::size_t>(retainedPoints));
      const auto retained = positions.ReadPortal();
      for (viskores::Id i = 0; i < retainedPoints; ++i)
        hostPoints[std::size_t(i)] = retained.Get(i);
      ValidateMixedInterfaces(hostPoints, cellShapes, connectivity, cellOffsets);
      viskores::cont::CellSetExplicit<> cellSet;
      cellSet.Fill(retainedPoints,
                   viskores::cont::make_ArrayHandleMove(std::move(cellShapes)),
                   viskores::cont::make_ArrayHandleMove(std::move(connectivity)),
                   viskores::cont::make_ArrayHandleMove(std::move(cellOffsets)));
      this->m_dataSet.SetCellSet(cellSet);
    }
    else
    {
      viskores::cont::CellSetSingleType<> cellSet;
      cellSet.Fill(retainedPoints,
                   firstShape,
                   viskores::rendering::internal::volume::Vertices(firstShape),
                   viskores::cont::make_ArrayHandleMove(std::move(connectivity)));
      this->m_dataSet.SetCellSet(cellSet);
    }
    if (this->m_vertexData)
      this->m_dataSet.AddPointField("data", scalars);
    else
      this->m_dataSet.AddCellField("data", scalars);
    this->m_valid = true;
  }
  catch (const std::exception& error)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR, "Invalid unstructured field: %s", error.what());
  }
}

bool UnstructuredField::isValid() const
{
  return this->m_valid;
}
}
