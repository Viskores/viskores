//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/rendering/raytracing/ConnectivityTracer.h>

#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/DeviceAdapterAlgorithm.h>
#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/Invoker.h>
#include <viskores/cont/Timer.h>
#include <viskores/cont/TryExecute.h>
#include <viskores/cont/internal/DeviceAdapterListHelpers.h>

#include <viskores/cont/ArrayHandleCast.h>
#include <viskores/cont/ArrayHandleGroupVec.h>
#include <viskores/cont/ArrayHandleIndex.h>
#include <viskores/cont/ArrayHandleMultiplexer.h>
#include <viskores/cont/CellSetExplicit.h>
#include <viskores/rendering/internal/Hexahedron.h>
#include <viskores/rendering/internal/Pyramid.h>
#include <viskores/rendering/internal/VolumeCell.h>
#include <viskores/rendering/internal/Wedge.h>
#include <viskores/rendering/raytracing/BVHTraverser.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/CellIntersector.h>
#include <viskores/rendering/raytracing/CellSampler.h>
#include <viskores/rendering/raytracing/CellTables.h>
#include <viskores/rendering/raytracing/MeshConnectivityBuilder.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>
#include <viskores/rendering/raytracing/RayTracingTypeDefs.h>
#include <viskores/rendering/raytracing/Worklets.h>

#include <viskores/worklet/DispatcherMapField.h>
#include <viskores/worklet/DispatcherMapTopology.h>
#include <viskores/worklet/WorkletMapField.h>
#include <viskores/worklet/WorkletMapTopology.h>

#include <iomanip>
#include <limits>

#ifndef CELL_SHAPE_ZOO
#define CELL_SHAPE_ZOO 255
#endif

#ifndef CELL_SHAPE_STRUCTURED
#define CELL_SHAPE_STRUCTURED 254
#endif

namespace viskores
{
namespace rendering
{
namespace raytracing
{
namespace detail
{
namespace hex = viskores::rendering::internal::hex;

// Keep storage dispatch inside the portals rather than instantiating the large
// aligned worklets for every coordinate/scalar storage pair. Cast views promote
// Float32 values losslessly and retain the original arrays without copying.
template <typename Target, typename Source>
struct VolumeArrayTypes
{
  template <typename Storage>
  using IsInvalid = viskores::cont::internal::IsInvalidArrayHandle<Source, Storage>;

  template <typename Storage>
  using Cast =
    viskores::cont::ArrayHandleCast<Target, viskores::cont::ArrayHandle<Source, Storage>>;

  using Arrays =
    viskores::ListTransform<viskores::ListRemoveIf<VISKORES_DEFAULT_STORAGE_LIST, IsInvalid>, Cast>;
};

using VolumeCoordinates = viskores::cont::ArrayHandleMultiplexerFromList<
  viskores::ListAppend<VolumeArrayTypes<viskores::Vec3f_64, viskores::Vec3f_64>::Arrays,
                       VolumeArrayTypes<viskores::Vec3f_64, viskores::Vec3f_32>::Arrays>>;
using VolumeScalars = viskores::cont::ArrayHandleMultiplexerFromList<
  viskores::ListAppend<VolumeArrayTypes<viskores::Float64, viskores::Float64>::Arrays,
                       VolumeArrayTypes<viskores::Float64, viskores::Float32>::Arrays>>;


// Which side of an exact face owns a ray sample? First move forward along the
// ray; if it lies in the face, symbolically perturb in world +x, then +y, +z.
// Canonical vertex ordering makes the decision independent of local cell IDs.
VISKORES_EXEC double OwnershipDot(const viskores::Vec3f_64& normal,
                                  const viskores::Vec3f_64& vector)
{
  return hex::PlanarDot(normal, vector);
}

VISKORES_EXEC bool OwnsTetraFace(const viskores::Vec3f_64 points[4],
                                 int opposite,
                                 const viskores::Vec3f_64& direction)
{
  int vertices[3], count = 0;
  for (int v = 0; v < 4; ++v)
    if (v != opposite)
      vertices[count++] = v;
  for (int a = 0; a < 3; ++a)
    for (int b = a + 1; b < 3; ++b)
    {
      bool less = false;
      for (int c = 0; c < 3; ++c)
        if (points[vertices[b]][c] != points[vertices[a]][c])
        {
          less = points[vertices[b]][c] < points[vertices[a]][c];
          break;
        }
      if (less)
      {
        const int swap = vertices[a];
        vertices[a] = vertices[b];
        vertices[b] = swap;
      }
    }
  const auto normal = viskores::Cross(points[vertices[1]] - points[vertices[0]],
                                      points[vertices[2]] - points[vertices[0]]);
  const auto inward = viskores::Dot(normal, points[opposite] - points[vertices[0]]);
  auto side = OwnershipDot(normal, direction);
  for (int axis = 0; axis < 3 && side == 0.; ++axis)
    side = normal[axis];
  return inward != 0. && side != 0. && (inward > 0.) == (side > 0.);
}

template <typename T, typename Vertices>
VISKORES_EXEC int TetraOwnershipFace(const viskores::Vec<T, 3>& location,
                                     const viskores::Vec<T, 3>& direction,
                                     viskores::Id cell,
                                     viskores::Vec<T, 3>& pcoords,
                                     const Vertices& vertices,
                                     const MeshConnectivity& mesh)
{
  viskores::Id indices[8];
  mesh.GetCellIndices(indices, cell);
  viskores::Vec3f_64 points[4];
  for (int v = 0; v < 4; ++v)
    points[v] = viskores::Vec3f_64(vertices.Get(indices[v]));
  const viskores::Vec<viskores::Vec<T, 3>, 4> positions{ viskores::Vec<T, 3>(points[0]),
                                                         viskores::Vec<T, 3>(points[1]),
                                                         viskores::Vec<T, 3>(points[2]),
                                                         viskores::Vec<T, 3>(points[3]) };
  if (viskores::exec::WorldCoordinatesToParametricCoordinates(
        positions, location, viskores::CellShapeTagTetra{}, pcoords) !=
      viskores::ErrorCode::Success)
    return -2;
  int outside = -1;
  for (int opposite = 0; opposite < 4; ++opposite)
  {
    int face[3], n = 0;
    for (int v = 0; v < 4; ++v)
      if (v != opposite)
        face[n++] = v;
    for (int i = 0; i < 3; ++i)
      for (int j = i + 1; j < 3; ++j)
      {
        bool less = false;
        for (int c = 0; c < 3; ++c)
          if (points[face[j]][c] != points[face[i]][c])
          {
            less = points[face[j]][c] < points[face[i]][c];
            break;
          }
        if (less)
        {
          const int swap = face[i];
          face[i] = face[j];
          face[j] = swap;
        }
      }
    const auto normal =
      viskores::Cross(points[face[1]] - points[face[0]], points[face[2]] - points[face[0]]);
    const double inward = viskores::Dot(normal, points[opposite] - points[face[0]]);
    const double side = OwnershipDot(normal, viskores::Vec3f_64(location) - points[face[0]]);
    if ((side != 0. && (side > 0.) != (inward > 0.)) ||
        (side == 0. && !OwnsTetraFace(points, opposite, viskores::Vec3f_64(direction))))
    {
      outside = opposite;
      break;
    }
  }
  if (outside < 0)
  {
    for (int c = 0; c < 3; ++c)
      pcoords[c] = viskores::Max(T(0), pcoords[c]);
    const T sum = pcoords[0] + pcoords[1] + pcoords[2];
    if (sum > T(1))
      pcoords = pcoords / sum;
    return -1;
  }
  CellTables tables;
  const auto offset = tables.FaceLookUp(tables.CellTypeLookUp(viskores::CELL_SHAPE_TETRA), 0);
  for (int face = 0; face < 4; ++face)
  {
    bool contains = false;
    for (int v = 1; v <= 3; ++v)
      contains = contains || tables.ShapesFaceList(offset + face, v) == outside;
    if (!contains)
      return face;
  }
  return -2;
}

// Share the same trilinear inverse with warped-face containment and validation.
template <typename T>
VISKORES_EXEC bool HexCoordinates(const viskores::Vec<viskores::Vec<T, 3>, 8>& points,
                                  const viskores::Vec<T, 3>& location,
                                  viskores::Vec<T, 3>& pc)
{
  return hex::Coordinates(points, location, pc);
}

template <typename T, typename Vertices>
VISKORES_EXEC int HexOwnershipFace(const viskores::Vec<T, 3>& location,
                                   const viskores::Vec<T, 3>& direction,
                                   viskores::Id cell,
                                   const Vertices& vertices,
                                   const MeshConnectivity& mesh)
{
  viskores::Id indices[8];
  mesh.GetCellIndices(indices, cell);
  viskores::Vec<viskores::Vec<T, 3>, 8> points;
  for (int v = 0; v < 8; ++v)
    points[v] = viskores::Vec<T, 3>(vertices.Get(indices[v]));
  viskores::Vec<T, 3> pc;
  if (!hex::Coordinates(points, location, pc))
    return -2;
  viskores::Vec<T, 3> mapped, jacobian[3];
  hex::Evaluate(points, pc, mapped, jacobian);
  const T tolerance = viskores::Max(T(1.e-7), T(128) * std::numeric_limits<T>::epsilon());
  const int lowFace[3] = { 3, 0, 4 }, highFace[3] = { 1, 2, 5 };
  for (int axis = 0; axis < 3; ++axis)
  {
    if (pc[axis] < -tolerance)
      return lowFace[axis];
    if (pc[axis] > T(1) + tolerance)
      return highFace[axis];
    for (int side = 0; side < 2; ++side)
      if (viskores::Abs(pc[axis] - T(side)) <= tolerance)
      {
        const int face = side ? highFace[axis] : lowFace[axis];
        hex::Patch patch;
        for (int v = 0; v < 4; ++v)
          patch[v] = viskores::Vec3f_64(points[hex::FaceCorner(face, v)]);
        const auto inward = viskores::Vec3f_64(jacobian[axis]) * (side ? -1. : 1.);
        if (!hex::Owns(patch, viskores::Vec3f_64(location), viskores::Vec3f_64(direction), inward))
          return face;
      }
  }
  return -1;
}

// Planar wedge/pyramid boundary predicates use canonical world-coordinate vertices,
// followed by ray direction and world-axis ties, just like planar tet faces.
template <typename T, typename Vertices>
VISKORES_EXEC int PlanarOwnershipFace(const viskores::Vec<T, 3>& location,
                                      const viskores::Vec<T, 3>& direction,
                                      viskores::Id cell,
                                      const Vertices& vertices,
                                      const MeshConnectivity& mesh)
{
  namespace wedge = viskores::rendering::internal::wedge;
  namespace pyramid = viskores::rendering::internal::pyramid;
  const bool isPyramid = mesh.GetCellShape(cell) == viskores::CELL_SHAPE_PYRAMID;
  const int verticesPerCell = isPyramid ? 5 : 6;
  viskores::Id indices[8];
  mesh.GetCellIndices(indices, cell);
  viskores::Vec3f_64 points[6], center(0.);
  for (int v = 0; v < verticesPerCell; ++v)
  {
    points[v] = viskores::Vec3f_64(vertices.Get(indices[v]));
    center += (points[v] - viskores::Vec3f_64(vertices.Get(indices[0]))) / double(verticesPerCell);
  }
  for (int face = 0; face < 5; ++face)
  {
    int order[4];
    const int count = isPyramid ? pyramid::FaceSize(face) : wedge::FaceSize(face);
    for (int v = 0; v < count; ++v)
      order[v] = isPyramid ? pyramid::FaceCorner(face, v) : wedge::FaceCorner(face, v);
    for (int a = 0; a < count; ++a)
      for (int b = a + 1; b < count; ++b)
        if (hex::Less(points[order[b]], points[order[a]]))
        {
          const int swap = order[a];
          order[a] = order[b];
          order[b] = swap;
        }
    const auto anchor = points[order[0]];
    const auto normal = viskores::Cross(points[order[1]] - anchor, points[order[2]] - anchor);
    const double inward = viskores::Dot(normal, center - (anchor - points[0]));
    double side = OwnershipDot(normal, viskores::Vec3f_64(location) - anchor);
    if (side == 0.)
      side = OwnershipDot(normal, viskores::Vec3f_64(direction));
    for (int axis = 0; side == 0. && axis < 3; ++axis)
      side = normal[axis];
    if ((side > 0.) != (inward > 0.))
      return face;
  }
  return -1;
}

template <typename T, typename Vertices>
VISKORES_EXEC int VolumeOwnershipFace(const viskores::Vec<T, 3>& location,
                                      const viskores::Vec<T, 3>& direction,
                                      viskores::Id cell,
                                      viskores::Vec<T, 3>& pcoords,
                                      const Vertices& vertices,
                                      const MeshConnectivity& mesh)
{
  if (mesh.GetCellShape(cell) == viskores::CELL_SHAPE_HEXAHEDRON)
    return HexOwnershipFace(location, direction, cell, vertices, mesh);
  if (mesh.GetCellShape(cell) == viskores::CELL_SHAPE_WEDGE ||
      mesh.GetCellShape(cell) == viskores::CELL_SHAPE_PYRAMID)
    return PlanarOwnershipFace(location, direction, cell, vertices, mesh);
  return TetraOwnershipFace(location, direction, cell, pcoords, vertices, mesh);
}

template <typename T, typename Vertices>
VISKORES_EXEC bool ExactVolumeCell(const viskores::Vec<T, 3>& location,
                                   viskores::Id& cell,
                                   viskores::Vec<T, 3>& pcoords,
                                   const Vertices& vertices,
                                   const MeshConnectivity& mesh,
                                   viskores::Id cellCount,
                                   const viskores::Vec<T, 3>& direction)
{
  for (viskores::Id attempt = 0; attempt < cellCount && cell >= 0; ++attempt)
  {
    const int face = VolumeOwnershipFace(location, direction, cell, pcoords, vertices, mesh);
    if (face == -1)
      return true;
    if (face < 0)
      break;
    cell = mesh.GetConnectingCell(cell, face);
  }
  // A partition may own disconnected fans around a shared edge or vertex.
  // If the adjacency walk exits the local partition, its true owner can still
  // be another local cell. This boundary-only fallback avoids a rank-ID tie.
  for (viskores::Id candidate = 0; candidate < cellCount; ++candidate)
    if (VolumeOwnershipFace(location, direction, candidate, pcoords, vertices, mesh) == -1)
    {
      cell = candidate;
      return true;
    }
  return false;
}

struct VolumeBounds : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn,
                                ExecObject,
                                WholeArrayIn,
                                FieldOut,
                                FieldOut,
                                FieldOut,
                                FieldOut,
                                FieldOut,
                                FieldOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9);
  template <typename Portal>
  VISKORES_EXEC void operator()(viskores::Id cell,
                                const MeshConnectivity& mesh,
                                const Portal& vertices,
                                float& xmin,
                                float& ymin,
                                float& zmin,
                                float& xmax,
                                float& ymax,
                                float& zmax) const
  {
    viskores::Id indices[8];
    const int count = mesh.GetCellIndices(indices, cell);
    viskores::Vec3f_64 low(vertices.Get(indices[0])), high = low;
    for (int v = 1; v < count; ++v)
      for (int c = 0; c < 3; ++c)
      {
        const double value = vertices.Get(indices[v])[c];
        low[c] = viskores::Min(low[c], value);
        high[c] = viskores::Max(high[c], value);
      }
    for (int c = 0; c < 3; ++c)
    {
      const double pad = 4. * std::numeric_limits<float>::epsilon() *
        viskores::Max(1., viskores::Max(viskores::Abs(low[c]), viskores::Abs(high[c])));
      low[c] -= pad;
      high[c] += pad;
    }
    xmin = float(low[0]);
    ymin = float(low[1]);
    zmin = float(low[2]);
    xmax = float(high[0]);
    ymax = float(high[1]);
    zmax = float(high[2]);
  }
};
struct VolumeLeaf
{
  MeshConnectivity Mesh;
  explicit VolumeLeaf(const MeshConnectivity& mesh)
    : Mesh(mesh)
  {
  }
  template <typename Points, typename Leafs, typename T>
  VISKORES_EXEC void IntersectLeaf(viskores::Int32 node,
                                   const viskores::Vec<T, 3>& origin,
                                   const viskores::Vec<T, 3>& direction,
                                   const Points& points,
                                   viskores::Id& hit,
                                   T& closest,
                                   T& u,
                                   T& v,
                                   const Leafs& leafs,
                                   T minimum) const
  {
    const auto leafCount = leafs.Get(node);
    for (viskores::Id leaf = 1; leaf <= leafCount; ++leaf)
    {
      const auto cell = leafs.Get(node + leaf);
      viskores::Id indices[8];
      this->Mesh.GetCellIndices(indices, cell);
      const auto shape = this->Mesh.GetCellShape(cell);
      namespace volume = viskores::rendering::internal::volume;
      WaterTight triangle;
      for (int face = 0; face < volume::Faces(shape); ++face)
      {
        double distances[2];
        int hits = 0;
        if (shape == viskores::CELL_SHAPE_HEXAHEDRON)
        {
          hex::Patch patch;
          for (int corner = 0; corner < 4; ++corner)
            patch[corner] = viskores::Vec3f_64(points.Get(indices[hex::FaceCorner(face, corner)]));
          hits = hex::Intersections(
            patch, viskores::Vec3f_64(origin), viskores::Vec3f_64(direction), distances);
        }
        else
        {
          const int count = volume::FaceSize(shape, face);
          for (int t = 0; t < (count == 4 ? 2 : 1); ++t)
          {
            viskores::Vec3f_64 p[3] = {
              viskores::Vec3f_64(points.Get(indices[volume::FaceCorner(shape, face, 0)])),
              viskores::Vec3f_64(points.Get(indices[volume::FaceCorner(shape, face, t ? 2 : 1)])),
              viskores::Vec3f_64(points.Get(indices[volume::FaceCorner(shape, face, t ? 3 : 2)]))
            };
            for (int i = 0; i < 3; ++i)
              for (int j = i + 1; j < 3; ++j)
                if (hex::Less(p[j], p[i]))
                {
                  const auto swap = p[i];
                  p[i] = p[j];
                  p[j] = swap;
                }
            double distance = -1., uHit, vHit;
            // Match homogeneous triangle tracing: the Float64 specialization
            // uses compensated edge products and rejects coplanar face events.
            triangle.IntersectTri(p[0],
                                  p[1],
                                  p[2],
                                  viskores::Vec3f_64(direction),
                                  distance,
                                  uHit,
                                  vHit,
                                  viskores::Vec3f_64(origin));
            if (distance != -1.)
              distances[hits++] = distance;
          }
        }
        for (int root = 0; root < hits; ++root)
          if (distances[root] > double(minimum) && distances[root] < double(closest))
          {
            closest = T(distances[root]);
            hit = cell;
            u = v = T(0);
          }
      }
    }
  }
};
struct VolumeLeafWrapper : viskores::cont::ExecutionObjectBase
{
  const MeshConnectivityContainer* Mesh;
  explicit VolumeLeafWrapper(const MeshConnectivityContainer* mesh)
    : Mesh(mesh)
  {
  }
  template <typename Device>
  VolumeLeaf PrepareForExecution(Device device, viskores::cont::Token& token) const
  {
    return VolumeLeaf(this->Mesh->PrepareForExecution(device, token));
  }
};
template <typename T>
void IntersectVolumeRays(Ray<T>& rays,
                         LinearBVH& bvh,
                         const MeshConnectivityContainer* mesh,
                         const VolumeCoordinates& coords)
{
  viskores::cont::Invoker invoke;
  invoke(BVHTraverser::Intersector{},
         rays.Dir,
         rays.Origin,
         rays.Distance,
         rays.MinDistance,
         rays.MaxDistance,
         rays.U,
         rays.V,
         rays.HitIdx,
         coords,
         VolumeLeafWrapper(mesh),
         bvh.FlatBVH,
         bvh.Leafs);
  RayOperations::UpdateRayStatus(rays);
}

// Include internal wedge faces as interval events. The legacy mesh builder
// exposes external triangles only, which cannot bound per-cell sampling.
struct WedgeTriangles : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, ExecObject, FieldOut);
  using ExecutionSignature = void(_1, _2, _3);
  VISKORES_EXEC void operator()(viskores::Id cell,
                                const MeshConnectivity& mesh,
                                viskores::Vec<viskores::Id4, 8>& triangles) const
  {
    namespace wedge = viskores::rendering::internal::wedge;
    viskores::Id indices[8];
    mesh.GetCellIndices(indices, cell);
    int out = 0;
    for (int face = 0; face < 5; ++face)
    {
      const auto a = indices[wedge::FaceCorner(face, 0)];
      const auto b = indices[wedge::FaceCorner(face, 1)];
      const auto c = indices[wedge::FaceCorner(face, 2)];
      triangles[out++] = { cell, a, b, c };
      if (wedge::FaceSize(face) == 4)
        triangles[out++] = { cell, a, c, indices[wedge::FaceCorner(face, 3)] };
    }
  }
};

// Four triangular sides plus two triangles for the planar quad base.
struct PyramidTriangles : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, ExecObject, FieldOut);
  using ExecutionSignature = void(_1, _2, _3);
  VISKORES_EXEC void operator()(viskores::Id cell,
                                const MeshConnectivity& mesh,
                                viskores::Vec<viskores::Id4, 6>& triangles) const
  {
    namespace pyramid = viskores::rendering::internal::pyramid;
    viskores::Id indices[8];
    mesh.GetCellIndices(indices, cell);
    for (int face = 0; face < 5; ++face)
      triangles[face] = { cell,
                          indices[pyramid::FaceCorner(face, 0)],
                          indices[pyramid::FaceCorner(face, 1)],
                          indices[pyramid::FaceCorner(face, 2)] };
    triangles[5] = { cell, indices[3], indices[1], indices[0] };
  }
};

struct SeedInside : viskores::worklet::WorkletMapField
{
  viskores::Id Cells;
  explicit SeedInside(viskores::Id cells)
    : Cells(cells)
  {
  }
  using ControlSignature = void(FieldIn,
                                FieldIn,
                                FieldIn,
                                FieldIn,
                                FieldInOut,
                                FieldInOut,
                                FieldInOut,
                                ExecObject,
                                WholeArrayIn,
                                ExecObject);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10);
  template <typename T, typename Locator, typename Vertices>
  VISKORES_EXEC void operator()(const viskores::Vec<T, 3>& origin,
                                const viskores::Vec<T, 3>& dir,
                                T nearDistance,
                                T farDistance,
                                T& distance,
                                viskores::Id& cell,
                                viskores::UInt8& status,
                                const Locator& locator,
                                const Vertices& vertices,
                                const MeshConnectivity& mesh) const
  {
    if (!(nearDistance < farDistance))
      return;
    viskores::Id inside = -1;
    viskores::Vec3f pcoords;
    locator.FindCell(origin + dir * nearDistance, inside, pcoords);
    viskores::Vec<T, 3> exactPcoords;
    if (ExactVolumeCell(
          origin + dir * nearDistance, inside, exactPcoords, vertices, mesh, Cells, dir))
    {
      cell = inside;
      distance = nearDistance;
      status = RAY_ACTIVE;
    }
  }
};

struct AdvanceInterval : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldInOut);
  using ExecutionSignature = void(_1, _2);
  template <typename T>
  VISKORES_EXEC void operator()(T entry, T& minimum) const
  {
    minimum = entry + viskores::Max(T(1), viskores::Abs(entry)) * std::numeric_limits<T>::epsilon();
  }
};

struct CanonicalTriangle : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, WholeArrayIn, FieldOut);
  using ExecutionSignature = void(_1, _2, _3);
  template <typename Portal>
  VISKORES_EXEC void operator()(const viskores::Id4& input,
                                const Portal& vertices,
                                viskores::Id4& output) const
  {
    output = input;
    for (int a = 1; a < 4; ++a)
      for (int b = a + 1; b < 4; ++b)
      {
        const auto p = vertices.Get(output[a]), q = vertices.Get(output[b]);
        bool less = false;
        for (int c = 0; c < 3; ++c)
          if (q[c] != p[c])
          {
            less = q[c] < p[c];
            break;
          }
        if (less)
        {
          const auto swap = output[a];
          output[a] = output[b];
          output[b] = swap;
        }
      }
  }
};

struct SampleAlignedInterval : viskores::worklet::WorkletMapField
{
  float Step, MinScalar, InvDelta;
  bool Points;
  viskores::Id Cells;
  SampleAlignedInterval(float step, const viskores::Range& range, bool points, viskores::Id cells)
    : Step(step)
    , MinScalar(static_cast<float>(range.Min))
    , InvDelta(range.Length() == 0. ? 1.f : static_cast<float>(1. / range.Length()))
    , Points(points)
    , Cells(cells)
  {
  }
  using ControlSignature = void(FieldIn,
                                FieldIn,
                                FieldInOut,
                                FieldIn,
                                FieldIn,
                                FieldInOut,
                                WholeArrayIn,
                                WholeArrayIn,
                                WholeArrayIn,
                                ExecObject,
                                ExecObject,
                                WholeArrayIn,
                                WholeArrayInOut);
  using ExecutionSignature =
    void(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, WorkIndex);
  template <typename T,
            typename Vertices,
            typename Scalars,
            typename Ghosts,
            typename Locator,
            typename Colors,
            typename Buffer>
  VISKORES_EXEC void operator()(const viskores::Vec<T, 3>& origin,
                                const viskores::Vec<T, 3>& direction,
                                T& entry,
                                T exit,
                                T limit,
                                viskores::UInt8& status,
                                const Vertices& vertices,
                                const Scalars& scalars,
                                const Ghosts& ghosts,
                                const MeshConnectivity& mesh,
                                const Locator& locator,
                                const Colors& colors,
                                const Buffer& buffer,
                                viskores::Id ray) const
  {
    viskores::Vec4f_32 color(0.f);
    // A cell-face interval has one owner, including rays lying exactly in a
    // shared face/edge. Classify a midpoint so empty gaps never become segments.
    const auto midpoint = origin + (entry + (exit - entry) * T(.5)) * direction;
    viskores::Id cell = -1;
    viskores::Vec3f approximate;
    locator.FindCell(midpoint, cell, approximate);
    viskores::Vec<T, 3> exactPcoords;
    const bool owned =
      ExactVolumeCell(midpoint, cell, exactPcoords, vertices, mesh, Cells, direction) &&
      ghosts.Get(cell) == 0;
    // Empty gaps extend as far as the camera limit and contain no samples.
    // Do not reject their unused lattice indices as unrepresentable.
    T begin = owned ? viskores::rendering::internal::volume::LatticeIndex(entry, T(Step)) : T(0);
    T end = owned ? viskores::rendering::internal::volume::LatticeIndex(exit, T(Step)) : T(0);
    if (!viskores::IsFinite(end) || end >= T(16777216) || !viskores::IsFinite(begin))
    {
      this->RaiseError("Sample spacing is too small for the ray interval");
      return;
    }
    if (!owned)
      entry = viskores::Infinity<T>();
    viskores::Id connectivity[8];
    if (owned)
      mesh.GetCellIndices(connectivity, cell);
    for (T index = begin; owned && index < end; index += T(1))
    {
      const auto location = origin + (index * T(Step)) * direction;
      float value;
      if (this->Points && mesh.GetCellShape(cell) == viskores::CELL_SHAPE_HEXAHEDRON)
      {
        viskores::Vec<viskores::Vec<T, 3>, 8> positions;
        viskores::Vec<T, 8> relative;
        const T base = static_cast<T>(scalars.Get(connectivity[0]));
        for (int v = 0; v < 8; ++v)
        {
          positions[v] = viskores::Vec<T, 3>(vertices.Get(connectivity[v]));
          relative[v] = static_cast<T>(scalars.Get(connectivity[v])) - base;
        }
        if (!HexCoordinates(positions, location, exactPcoords))
        {
          this->RaiseError("Hexahedral trilinear coordinate inversion failed");
          return;
        }
        T interpolated;
        viskores::exec::CellInterpolate(
          relative, exactPcoords, viskores::CellShapeTagHexahedron{}, interpolated);
        value = static_cast<float>(base + interpolated);
      }
      else if (this->Points && mesh.GetCellShape(cell) == viskores::CELL_SHAPE_WEDGE)
      {
        viskores::Vec<viskores::Vec<T, 3>, 6> positions;
        viskores::Vec<T, 6> relative;
        const T base = static_cast<T>(scalars.Get(connectivity[0]));
        for (int v = 0; v < 6; ++v)
        {
          positions[v] = viskores::Vec<T, 3>(vertices.Get(connectivity[v]));
          relative[v] = static_cast<T>(scalars.Get(connectivity[v])) - base;
        }
        if (!viskores::rendering::internal::wedge::Coordinates(positions, location, exactPcoords))
        {
          this->RaiseError("Wedge coordinate inversion failed");
          return;
        }
        T interpolated;
        viskores::exec::CellInterpolate(
          relative, exactPcoords, viskores::CellShapeTagWedge{}, interpolated);
        value = static_cast<float>(base + interpolated);
      }
      else if (this->Points && mesh.GetCellShape(cell) == viskores::CELL_SHAPE_PYRAMID)
      {
        viskores::Vec<viskores::Vec<T, 3>, 5> positions;
        const T apex = static_cast<T>(scalars.Get(connectivity[4]));
        viskores::Vec<T, 4> relative;
        for (int v = 0; v < 5; ++v)
          positions[v] = viskores::Vec<T, 3>(vertices.Get(connectivity[v]));
        for (int v = 0; v < 4; ++v)
          relative[v] = static_cast<T>(scalars.Get(connectivity[v])) - apex;
        T baseFraction = viskores::Infinity<T>();
        const bool inverted = viskores::rendering::internal::pyramid::Coordinates(
          positions, location, exactPcoords, baseFraction);
        // The shared lattice rule can round an entry back onto a sample plane.
        // A slightly off-axis perspective ray then samples on/above the apex
        // plane away from the apex, where no finite inverse exists. Use the
        // continuous apex value only for that rounded-back entering sample.
        if (index == begin && index * T(Step) < entry && baseFraction <= T(0))
          value = static_cast<float>(apex);
        else
        {
          if (!inverted)
          {
            this->RaiseError("Pyramid base coordinate inversion failed");
            return;
          }
          // Retain the base fraction independently near the apex, preserving
          // native field variation and exactly constant fields.
          T interpolated;
          viskores::exec::CellInterpolate(
            relative, exactPcoords, viskores::CellShapeTagQuad{}, interpolated);
          value = static_cast<float>(apex + baseFraction * interpolated);
        }
      }
      else if (Points)
      {
        const viskores::Vec<viskores::Vec<T, 3>, 4> positions(
          viskores::Vec<T, 3>(vertices.Get(connectivity[0])),
          viskores::Vec<T, 3>(vertices.Get(connectivity[1])),
          viskores::Vec<T, 3>(vertices.Get(connectivity[2])),
          viskores::Vec<T, 3>(vertices.Get(connectivity[3])));
        if (viskores::exec::WorldCoordinatesToParametricCoordinates(
              positions, location, viskores::CellShapeTagTetra{}, exactPcoords) !=
            viskores::ErrorCode::Success)
          continue;
        const viskores::Vec<float, 4> values(static_cast<float>(scalars.Get(connectivity[0])),
                                             static_cast<float>(scalars.Get(connectivity[1])),
                                             static_cast<float>(scalars.Get(connectivity[2])),
                                             static_cast<float>(scalars.Get(connectivity[3])));
        // Relative interpolation preserves a constant field exactly. A weighted
        // sum can round just below a transfer-function knot and change its bin.
        const viskores::Vec<T, 3> delta(
          T(values[1]) - T(values[0]), T(values[2]) - T(values[0]), T(values[3]) - T(values[0]));
        value = static_cast<float>(T(values[0]) + viskores::Dot(exactPcoords, delta));
      }
      else
        value = static_cast<float>(scalars.Get(cell));
      const auto last = colors.GetNumberOfValues() - 1;
      const auto at =
        viskores::Min(last,
                      viskores::Max(viskores::Id(0),
                                    static_cast<viskores::Id>((value - MinScalar) * InvDelta *
                                                              static_cast<float>(last))));
      const auto sample = colors.Get(at);
      const float alpha = sample[3] * (1.f - color[3]);
      for (int c = 0; c < 3; ++c)
        color[c] += sample[c] * alpha;
      color[3] += alpha;
      if (color[3] >= 1.f)
        break;
    }
    for (int c = 0; c < 4; ++c)
      buffer.Set(4 * ray + c, static_cast<T>(color[c]));
    status = exit >= limit || color[3] >= 1.f ? RAY_TERMINATED : RAY_ACTIVE;
  }
};

class AdjustSample : public viskores::worklet::WorkletMapField
{
  viskores::Float64 SampleDistance;

public:
  VISKORES_CONT
  AdjustSample(const viskores::Float64 sampleDistance)
    : SampleDistance(sampleDistance)
  {
  }
  using ControlSignature = void(FieldIn, FieldInOut);
  using ExecutionSignature = void(_1, _2);
  template <typename FloatType>
  VISKORES_EXEC inline void operator()(const viskores::UInt8& status,
                                       FloatType& currentDistance) const
  {
    if (status != RAY_ACTIVE)
      return;

    currentDistance += FMod(currentDistance, (FloatType)SampleDistance);
  }
}; //class AdvanceRay

template <typename FloatType>
void RayTracking<FloatType>::Compact(viskores::cont::ArrayHandle<FloatType>& compactedDistances,
                                     viskores::cont::ArrayHandle<UInt8>& masks)
{
  //
  // These distances are stored in the rays, and it has
  // already been compacted.
  //
  this->CurrentDistance = compactedDistances;

  viskores::cont::ArrayHandleCast<viskores::Id, viskores::cont::ArrayHandle<viskores::UInt8>>
    castedMasks(masks);

  bool distance1IsEnter = this->EnterDist == &this->Distance1;

  viskores::cont::ArrayHandle<FloatType> compactedDistance1;
  viskores::cont::Algorithm::CopyIf(this->Distance1, masks, compactedDistance1);
  this->Distance1 = compactedDistance1;

  viskores::cont::ArrayHandle<FloatType> compactedDistance2;
  viskores::cont::Algorithm::CopyIf(this->Distance2, masks, compactedDistance2);
  this->Distance2 = compactedDistance2;

  viskores::cont::ArrayHandle<viskores::Int32> compactedExitFace;
  viskores::cont::Algorithm::CopyIf(this->ExitFace, masks, compactedExitFace);
  this->ExitFace = compactedExitFace;

  if (distance1IsEnter)
  {
    this->EnterDist = &this->Distance1;
    this->ExitDist = &this->Distance2;
  }
  else
  {
    this->EnterDist = &this->Distance2;
    this->ExitDist = &this->Distance1;
  }
}

template <typename FloatType>
void RayTracking<FloatType>::Init(const viskores::Id size,
                                  viskores::cont::ArrayHandle<FloatType>& distances)
{

  this->ExitFace.Allocate(size);
  this->Distance1.Allocate(size);
  this->Distance2.Allocate(size);

  this->CurrentDistance = distances;
  //
  // Set the initial Distances
  //
  viskores::worklet::DispatcherMapField<CopyAndOffset<FloatType>> resetDistancesDispatcher(
    CopyAndOffset<FloatType>(0.0f));
  resetDistancesDispatcher.Invoke(distances, *this->EnterDist);

  //
  // Init the exit faces. This value is used to load the next cell
  // base on the cell and face it left
  //
  viskores::cont::ArrayHandleConstant<viskores::Int32> negOne(-1, size);
  viskores::cont::Algorithm::Copy(negOne, this->ExitFace);

  viskores::cont::ArrayHandleConstant<FloatType> negOnef(-1.f, size);
  viskores::cont::Algorithm::Copy(negOnef, *this->ExitDist);
}

template <typename FloatType>
void RayTracking<FloatType>::Swap()
{
  viskores::cont::ArrayHandle<FloatType>* tmpPtr;
  tmpPtr = this->EnterDist;
  this->EnterDist = this->ExitDist;
  this->ExitDist = tmpPtr;
}

} //namespace detail

void ConnectivityTracer::Init()
{
  //
  // Check to see if a sample distance was set
  //
  viskores::Bounds coordsBounds = this->Coords.GetBounds();
  viskores::Float64 maxLength = 0.;
  maxLength = viskores::Max(maxLength, coordsBounds.X.Length());
  maxLength = viskores::Max(maxLength, coordsBounds.Y.Length());
  maxLength = viskores::Max(maxLength, coordsBounds.Z.Length());
  this->BumpDistance = maxLength * this->BumpEpsilon;

  if (this->SampleDistance <= 0)
  {
    this->BoundingBox[0] = viskores::Float32(coordsBounds.X.Min);
    this->BoundingBox[1] = viskores::Float32(coordsBounds.X.Max);
    this->BoundingBox[2] = viskores::Float32(coordsBounds.Y.Min);
    this->BoundingBox[3] = viskores::Float32(coordsBounds.Y.Max);
    this->BoundingBox[4] = viskores::Float32(coordsBounds.Z.Min);
    this->BoundingBox[5] = viskores::Float32(coordsBounds.Z.Max);

    this->BackgroundColor[0] = 1.f;
    this->BackgroundColor[1] = 1.f;
    this->BackgroundColor[2] = 1.f;
    this->BackgroundColor[3] = 1.f;
    const viskores::Float32 defaultSampleRate = 200.f;
    // We need to set some default sample distance
    viskores::Vec3f_32 extent;
    extent[0] = this->BoundingBox[1] - this->BoundingBox[0];
    extent[1] = this->BoundingBox[3] - this->BoundingBox[2];
    extent[2] = this->BoundingBox[5] - this->BoundingBox[4];
    this->SampleDistance = viskores::Magnitude(extent) / defaultSampleRate;
  }
}

viskores::Id ConnectivityTracer::GetNumberOfMeshCells() const
{
  return this->CellSet.GetNumberOfCells();
}

void ConnectivityTracer::SetUseRayAlignedSampling(bool enabled)
{
  this->UseRayAlignedSampling = enabled;
}

template <typename T>
std::vector<PartialComposite<T>> ConnectivityTracer::AlignedPartialTrace(Ray<T>& rays)
{
  this->ValidateRayBuffers(rays);
  this->Init();
  const auto coordinates = this->Coords.GetData().AsArrayHandle<detail::VolumeCoordinates>();
  const auto scalars =
    GetScalarFieldArray(this->ScalarField).AsArrayHandle<detail::VolumeScalars>();
  RayOperations::ResetStatus(rays, RAY_EXITED_MESH);
  viskores::cont::Invoker invoke;
  std::vector<PartialComposite<T>> partials;
  // Keep INTERNAL faces too: every consecutive face event bounds one cell
  // interval. This allows boundary ownership to change along a partition edge.
  const bool cellFaces = this->CellSet.GetCellShape(0) == viskores::CELL_SHAPE_HEXAHEDRON ||
    this->CellSet.CanConvert<viskores::cont::CellSetExplicit<>>();
  TriangleIntersector faces;
  LinearBVH hexBVH;
  if (cellFaces)
  {
    AABBs bounds;
    invoke(detail::VolumeBounds{},
           viskores::cont::ArrayHandleIndex(this->GetNumberOfMeshCells()),
           this->MeshContainer,
           coordinates,
           bounds.xmins,
           bounds.ymins,
           bounds.zmins,
           bounds.xmaxs,
           bounds.ymaxs,
           bounds.zmaxs);
    hexBVH.SetData(bounds);
    hexBVH.Construct();
    detail::IntersectVolumeRays(rays, hexBVH, this->MeshContainer, coordinates);
  }
  else
  {
    viskores::cont::ArrayHandle<viskores::Id4> input = this->AlignedTriangles, triangles;
    if (this->CellSet.GetCellShape(0) == viskores::CELL_SHAPE_WEDGE)
    {
      input.Allocate(8 * this->GetNumberOfMeshCells());
      auto groups = viskores::cont::make_ArrayHandleGroupVec<8>(input);
      invoke(detail::WedgeTriangles{},
             viskores::cont::ArrayHandleIndex(this->GetNumberOfMeshCells()),
             this->MeshContainer,
             groups);
    }
    else if (this->CellSet.GetCellShape(0) == viskores::CELL_SHAPE_PYRAMID)
    {
      input.Allocate(6 * this->GetNumberOfMeshCells());
      auto groups = viskores::cont::make_ArrayHandleGroupVec<6>(input);
      invoke(detail::PyramidTriangles{},
             viskores::cont::ArrayHandleIndex(this->GetNumberOfMeshCells()),
             this->MeshContainer,
             groups);
    }
    invoke(detail::CanonicalTriangle{}, input, coordinates, triangles);
    faces.SetUseWaterTight(true);
    faces.SetData(this->Coords, triangles);
    faces.IntersectRays(rays, true);
  }
  invoke(detail::SeedInside(this->GetNumberOfMeshCells()),
         rays.Origin,
         rays.Dir,
         rays.MinDistance,
         rays.MaxDistance,
         rays.Distance,
         rays.HitIdx,
         rays.Status,
         &this->Locator,
         coordinates,
         this->MeshContainer);
  RayOperations::CompactActiveRays(rays);
  while (rays.NumRays)
  {
    if (partials.size() > 12 * static_cast<std::size_t>(this->GetNumberOfMeshCells()) + 4)
      throw viskores::cont::ErrorBadValue("Aligned interval traversal failed to make progress");
    PartialComposite<T> partial;
    viskores::cont::ArrayCopy(rays.Distance, partial.EntryDistances);
    invoke(detail::AdvanceInterval{}, partial.EntryDistances, rays.MinDistance);
    if (cellFaces)
      detail::IntersectVolumeRays(rays, hexBVH, this->MeshContainer, coordinates);
    else
      faces.IntersectRays(rays, true);
    viskores::cont::ArrayCopy(rays.Distance, partial.Distances);
    invoke(detail::SampleAlignedInterval(this->SampleDistance,
                                         this->ScalarBounds,
                                         this->FieldAssocPoints,
                                         this->GetNumberOfMeshCells()),
           rays.Origin,
           rays.Dir,
           partial.EntryDistances,
           partial.Distances,
           rays.MaxDistance,
           rays.Status,
           coordinates,
           scalars,
           this->GhostField.GetData().ExtractComponent<viskores::UInt8>(0),
           this->MeshContainer,
           &this->Locator,
           this->ColorMap,
           rays.Buffers.at(0).Buffer);
    partial.Buffer = rays.Buffers.at(0).Copy();
    viskores::cont::ArrayCopy(rays.PixelIdx, partial.PixelIds);
    partials.push_back(partial);
    // Distance remains the geometric event even when the partial was unowned.
    RayOperations::CompactActiveRays(rays);
  }
  return partials;
}

void ConnectivityTracer::SetColorMap(
  const viskores::cont::ArrayHandle<viskores::Vec4f_32>& colorMap)
{
  this->ColorMap = colorMap;
}

void ConnectivityTracer::SetVolumeData(const viskores::cont::Field& scalarField,
                                       const viskores::Range& scalarBounds,
                                       const viskores::cont::UnknownCellSet& cellSet,
                                       const viskores::cont::CoordinateSystem& coords,
                                       const viskores::cont::Field& ghostField)
{
  //TODO: Need a way to tell if we have been updated
  this->ScalarField = scalarField;
  this->GhostField = ghostField;
  this->ScalarBounds = scalarBounds;
  this->CellSet = cellSet;
  this->Coords = coords;
  this->MeshConnIsConstructed = false;

  const bool isSupportedField = this->ScalarField.IsCellField() || this->ScalarField.IsPointField();
  if (!isSupportedField)
  {
    throw viskores::cont::ErrorBadValue("Field not associated with cell set or points");
  }
  this->FieldAssocPoints = this->ScalarField.IsPointField();
  if (this->ScalarField.GetData().GetNumberOfComponentsFlat() != 1)
    throw viskores::cont::ErrorBadValue("Volume scalar field must have one component");
  // Clear energy-only state so this tracer can safely switch back to volume data.
  this->NumberOfBins = 0;
  this->HasEmission = false;

  this->Integrator = Volume;

  if (this->MeshContainer != nullptr)
  {
    delete this->MeshContainer;
    this->MeshContainer = nullptr;
  }
  MeshConnectivityBuilder builder;
  this->MeshContainer = builder.BuildConnectivity(cellSet, coords);
  this->AlignedTriangles = builder.GetTriangles();

  this->Locator.SetCellSet(this->CellSet);
  this->Locator.SetCoordinates(this->Coords);
  this->Locator.Update();
}

void ConnectivityTracer::SetEnergyData(const viskores::cont::Field& absorption,
                                       const viskores::Int32 numBins,
                                       const viskores::cont::UnknownCellSet& cellSet,
                                       const viskores::cont::CoordinateSystem& coords,
                                       const viskores::cont::Field& emission)
{
  bool isSupportedField = absorption.GetAssociation() == viskores::cont::Field::Association::Cells;
  if (!isSupportedField)
    throw viskores::cont::ErrorBadValue("Absorption Field '" + absorption.GetName() +
                                        "' not associated with cells");
  this->ScalarField = absorption;
  this->CellSet = cellSet;
  this->Coords = coords;
  this->MeshConnIsConstructed = false;
  // Check for emission
  this->HasEmission = false;

  if (emission.GetAssociation() != viskores::cont::Field::Association::Any)
  {
    if (emission.GetAssociation() != viskores::cont::Field::Association::Cells)
      throw viskores::cont::ErrorBadValue("Emission Field '" + emission.GetName() +
                                          "' not associated with cells");
    this->HasEmission = true;
    this->EmissionField = emission;
  }
  // Do some basic range checking
  if (numBins < 1)
    throw viskores::cont::ErrorBadValue("Number of energy bins is less than 1");
  if (absorption.GetData().GetNumberOfComponentsFlat() != 1)
    throw viskores::cont::ErrorBadValue("Absorption field must have one component");
  viskores::Id binCount = this->ScalarField.GetNumberOfValues();
  viskores::Id cellCount = this->GetNumberOfMeshCells();
  if (cellCount > 0 && viskores::Id(numBins) > std::numeric_limits<viskores::Id>::max() / cellCount)
    throw viskores::cont::ErrorBadValue("Absorption bin count overflows Id");
  // Require an exact cell-by-bin layout; division alone would accept trailing values.
  const viskores::Id expectedBinCount = cellCount * viskores::Id(numBins);
  if (binCount != expectedBinCount)
  {
    std::stringstream message;
    message << "Invalid number of absorption bins\n";
    message << "Number of cells: " << cellCount << "\n";
    message << "Number of field values: " << binCount << "\n";
    message << "Number of bins: " << numBins << "\n";
    throw viskores::cont::ErrorBadValue(message.str());
  }
  if (this->HasEmission)
  {
    if (this->EmissionField.GetData().GetNumberOfComponentsFlat() != 1)
      throw viskores::cont::ErrorBadValue("Emission field must have one component");
    binCount = this->EmissionField.GetNumberOfValues();
    if (binCount != expectedBinCount)
    {
      std::stringstream message;
      message << "Invalid number of emission bins\n";
      message << "Number of cells: " << cellCount << "\n";
      message << "Number of field values: " << binCount << "\n";
      message << "Number of bins: " << numBins << "\n";
      throw viskores::cont::ErrorBadValue(message.str());
    }
  }
  this->NumberOfBins = numBins;
  //TODO: Need a way to tell if we have been updated
  this->Integrator = Energy;

  if (this->MeshContainer != nullptr)
  {
    // Replace the prior dataset's connectivity before building the new mesh.
    delete this->MeshContainer;
    this->MeshContainer = nullptr;
  }

  MeshConnectivityBuilder builder;
  this->MeshContainer = builder.BuildConnectivity(cellSet, coords);
  this->Locator.SetCellSet(this->CellSet);
  this->Locator.SetCoordinates(this->Coords);
  this->Locator.Update();
}

void ConnectivityTracer::SetBackgroundColor(const viskores::Vec4f_32& backgroundColor)
{
  this->BackgroundColor = backgroundColor;
}

void ConnectivityTracer::SetSampleDistance(const viskores::Float32& distance)
{
  if (distance <= 0.f)
    throw viskores::cont::ErrorBadValue("Sample distance must be positive.");
  this->SampleDistance = distance;
}

void ConnectivityTracer::ResetTimers()
{
  this->IntersectTime = 0.;
  this->IntegrateTime = 0.;
  this->SampleTime = 0.;
  this->LostRayTime = 0.;
  this->MeshEntryTime = 0.;
}

void ConnectivityTracer::LogTimers()
{
  Logger* logger = Logger::GetInstance();
  logger->AddLogData("intersect ", this->IntersectTime);
  logger->AddLogData("integrate ", this->IntegrateTime);
  logger->AddLogData("sample_cells ", this->SampleTime);
  logger->AddLogData("lost_rays ", this->LostRayTime);
  logger->AddLogData("mesh_entry", this->LostRayTime);
}

template <typename FloatType>
void ConnectivityTracer::PrintRayStatus(Ray<FloatType>& rays)
{
  viskores::Id raysExited = RayOperations::GetStatusCount(rays, RAY_EXITED_MESH);
  viskores::Id raysActive = RayOperations::GetStatusCount(rays, RAY_ACTIVE);
  viskores::Id raysAbandoned = RayOperations::GetStatusCount(rays, RAY_ABANDONED);
  viskores::Id raysExitedDom = RayOperations::GetStatusCount(rays, RAY_EXITED_DOMAIN);
  std::cout << "\r Ray Status " << std::setw(10) << std::left << " Lost " << std::setw(10)
            << std::left << this->RaysLost << std::setw(10) << std::left << " Exited "
            << std::setw(10) << std::left << raysExited << std::setw(10) << std::left << " Active "
            << std::setw(10) << raysActive << std::setw(10) << std::left << " Abandoned "
            << std::setw(10) << raysAbandoned << " Exited Domain " << std::setw(10) << std::left
            << raysExitedDom << "\n";
}

//
//  Advance Ray
//      After a ray leaves the mesh, we need to check to see
//      of the ray re-enters the mesh within this domain. This
//      function moves the ray forward some offset to prevent
//      "shadowing" and hitting the same exit point.
//
template <typename FloatType>
class AdvanceRay : public viskores::worklet::WorkletMapField
{
  FloatType Offset;

public:
  VISKORES_CONT
  AdvanceRay(const FloatType offset = 0.00001)
    : Offset(offset)
  {
  }
  using ControlSignature = void(FieldIn, FieldInOut);
  using ExecutionSignature = void(_1, _2);

  VISKORES_EXEC inline void operator()(const viskores::UInt8& status, FloatType& distance) const
  {
    if (status == RAY_EXITED_MESH)
      distance += Offset;
  }
}; //class AdvanceRay

class LocateCell : public viskores::worklet::WorkletMapField
{
private:
  CellIntersector<255> Intersector;

public:
  LocateCell() {}

  using ControlSignature = void(FieldInOut,
                                WholeArrayIn,
                                FieldIn,
                                FieldInOut,
                                FieldInOut,
                                FieldInOut,
                                FieldInOut,
                                FieldIn,
                                ExecObject meshConnectivity);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9);

  template <typename FloatType, typename PointPortalType>
  VISKORES_EXEC inline void operator()(viskores::Id& currentCell,
                                       PointPortalType& vertices,
                                       const viskores::Vec<FloatType, 3>& dir,
                                       FloatType& enterDistance,
                                       FloatType& exitDistance,
                                       viskores::Int32& enterFace,
                                       viskores::UInt8& rayStatus,
                                       const viskores::Vec<FloatType, 3>& origin,
                                       const MeshConnectivity& meshConn) const
  {
    if (enterFace != -1 && rayStatus == RAY_ACTIVE)
    {
      currentCell = meshConn.GetConnectingCell(currentCell, enterFace);
      if (currentCell == -1)
        rayStatus = RAY_EXITED_MESH;
      enterFace = -1;
    }
    //This ray is dead or exited the mesh and needs re-entry
    if (rayStatus != RAY_ACTIVE)
    {
      return;
    }
    FloatType xpoints[8];
    FloatType ypoints[8];
    FloatType zpoints[8];
    viskores::Id cellConn[8];
    FloatType distances[6];

    const viskores::Int32 numIndices = meshConn.GetCellIndices(cellConn, currentCell);
    //load local cell data
    for (int i = 0; i < numIndices; ++i)
    {
      BOUNDS_CHECK(vertices, cellConn[i]);
      viskores::Vec<FloatType, 3> point = viskores::Vec<FloatType, 3>(vertices.Get(cellConn[i]));
      xpoints[i] = point[0];
      ypoints[i] = point[1];
      zpoints[i] = point[2];
    }
    const viskores::UInt8 cellShape = meshConn.GetCellShape(currentCell);
    Intersector.IntersectCell(xpoints, ypoints, zpoints, dir, origin, distances, cellShape);

    CellTables tables;
    const viskores::Int32 numFaces = tables.FaceLookUp(tables.CellTypeLookUp(cellShape), 1);
    //viskores::Int32 minFace = 6;
    viskores::Int32 maxFace = -1;

    FloatType minDistance = static_cast<FloatType>(1e32);
    FloatType maxDistance = static_cast<FloatType>(-1);
    for (viskores::Int32 i = 0; i < numFaces; ++i)
    {
      FloatType dist = distances[i];

      if (dist != -1)
      {
        if (dist < minDistance)
        {
          minDistance = dist;
          //minFace = i;
        }
        if (dist > maxDistance)
        {
          maxDistance = dist;
          maxFace = i;
        }
      }
    }

    if (maxDistance <= enterDistance || minDistance == maxDistance)
    {
      rayStatus = RAY_LOST;
    }
    else
    {
      enterDistance = minDistance;
      exitDistance = maxDistance;
      enterFace = maxFace;
    }

  } //operator
};  //class LocateCell

class RayBumper : public viskores::worklet::WorkletMapField
{
private:
  CellIntersector<255> Intersector;
  viskores::Float64 BumpDistance;

public:
  RayBumper(viskores::Float64 bumpDistance)
    : BumpDistance(bumpDistance)
  {
  }


  using ControlSignature = void(FieldInOut,
                                WholeArrayIn,
                                FieldInOut,
                                FieldInOut,
                                FieldInOut,
                                FieldInOut,
                                FieldIn,
                                FieldInOut,
                                ExecObject meshConnectivity,
                                ExecObject locator);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10);

  template <typename FloatType, typename PointPortalType, typename LocatorType>
  VISKORES_EXEC inline void operator()(viskores::Id& currentCell,
                                       PointPortalType& vertices,
                                       FloatType& enterDistance,
                                       FloatType& exitDistance,
                                       viskores::Int32& enterFace,
                                       viskores::UInt8& rayStatus,
                                       const viskores::Vec<FloatType, 3>& origin,
                                       viskores::Vec<FloatType, 3>& rdir,
                                       const MeshConnectivity& meshConn,
                                       const LocatorType& locator) const
  {
    // We only process lost rays
    if (rayStatus != RAY_LOST)
    {
      return;
    }
    const FloatType bumpDistance = static_cast<FloatType>(BumpDistance);
    FloatType query_distance = enterDistance + bumpDistance;

    bool valid_cell = false;

    viskores::Id cellId = currentCell;

    while (!valid_cell)
    {
      // push forward and look for a new cell
      while (cellId == currentCell)
      {
        query_distance += bumpDistance;
        viskores::Vec<FloatType, 3> location = origin + rdir * (query_distance);
        viskores::Vec<viskores::FloatDefault, 3> pcoords;
        locator.FindCell(location, cellId, pcoords);
      }

      currentCell = cellId;
      if (currentCell == -1)
      {
        rayStatus = RAY_EXITED_MESH;
        return;
      }

      FloatType xpoints[8];
      FloatType ypoints[8];
      FloatType zpoints[8];
      viskores::Id cellConn[8];
      FloatType distances[6];

      const viskores::Int32 numIndices = meshConn.GetCellIndices(cellConn, currentCell);
      //load local cell data
      for (int i = 0; i < numIndices; ++i)
      {
        BOUNDS_CHECK(vertices, cellConn[i]);
        viskores::Vec<FloatType, 3> point = viskores::Vec<FloatType, 3>(vertices.Get(cellConn[i]));
        xpoints[i] = point[0];
        ypoints[i] = point[1];
        zpoints[i] = point[2];
      }

      const viskores::UInt8 cellShape = meshConn.GetCellShape(currentCell);
      Intersector.IntersectCell(xpoints, ypoints, zpoints, rdir, origin, distances, cellShape);

      CellTables tables;
      const viskores::Int32 numFaces = tables.FaceLookUp(tables.CellTypeLookUp(cellShape), 1);

      //viskores::Int32 minFace = 6;
      viskores::Int32 maxFace = -1;
      FloatType minDistance = static_cast<FloatType>(1e32);
      FloatType maxDistance = static_cast<FloatType>(-1);
      for (int i = 0; i < numFaces; ++i)
      {
        FloatType dist = distances[i];

        if (dist != -1)
        {
          if (dist < minDistance)
          {
            minDistance = dist;
            //minFace = i;
          }
          if (dist >= maxDistance)
          {
            maxDistance = dist;
            maxFace = i;
          }
        }
      }

      if (minDistance < maxDistance && minDistance > exitDistance)
      {
        enterDistance = minDistance;
        exitDistance = maxDistance;
        enterFace = maxFace;
        rayStatus = RAY_ACTIVE; //re-activate ray
        valid_cell = true;
      }
    }

  } //operator
};  //class RayBumper

class AddPathLengths : public viskores::worklet::WorkletMapField
{
public:
  VISKORES_CONT
  AddPathLengths() {}

  using ControlSignature = void(FieldIn,     // ray status
                                FieldIn,     // cell enter distance
                                FieldIn,     // cell exit distance
                                FieldInOut); // ray absorption data

  using ExecutionSignature = void(_1, _2, _3, _4);

  template <typename FloatType>
  VISKORES_EXEC inline void operator()(const viskores::UInt8& rayStatus,
                                       const FloatType& enterDistance,
                                       const FloatType& exitDistance,
                                       FloatType& distance) const
  {
    if (rayStatus != RAY_ACTIVE)
    {
      return;
    }

    if (exitDistance <= enterDistance)
    {
      return;
    }

    FloatType segmentLength = exitDistance - enterDistance;
    distance += segmentLength;
  }
};

class Integrate : public viskores::worklet::WorkletMapField
{
private:
  const viskores::Int32 NumBins;
  const viskores::Float32 UnitScalar;

public:
  VISKORES_CONT
  Integrate(const viskores::Int32 numBins, const viskores::Float32 unitScalar)
    : NumBins(numBins)
    , UnitScalar(unitScalar)
  {
  }

  using ControlSignature = void(FieldIn,         // ray status
                                FieldIn,         // cell enter distance
                                FieldIn,         // cell exit distance
                                FieldInOut,      // current distance
                                WholeArrayIn,    // cell absorption data array
                                WholeArrayInOut, // ray absorption data
                                FieldIn);        // current cell

  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, WorkIndex);

  template <typename FloatType, typename CellDataPortalType, typename RayDataPortalType>
  VISKORES_EXEC inline void operator()(const viskores::UInt8& rayStatus,
                                       const FloatType& enterDistance,
                                       const FloatType& exitDistance,
                                       FloatType& currentDistance,
                                       const CellDataPortalType& cellData,
                                       RayDataPortalType& energyBins,
                                       const viskores::Id& currentCell,
                                       const viskores::Id& rayIndex) const
  {
    if (rayStatus != RAY_ACTIVE)
    {
      return;
    }
    if (exitDistance <= enterDistance)
    {
      return;
    }

    FloatType segmentLength = exitDistance - enterDistance;

    viskores::Id rayOffset = NumBins * rayIndex;
    viskores::Id cellOffset = NumBins * currentCell;
    for (viskores::Int32 i = 0; i < NumBins; ++i)
    {
      BOUNDS_CHECK(cellData, cellOffset + i);
      FloatType absorb = static_cast<FloatType>(cellData.Get(cellOffset + i));
      absorb *= UnitScalar;
      absorb = viskores::Exp(-absorb * segmentLength);
      BOUNDS_CHECK(energyBins, rayOffset + i);
      FloatType intensity = static_cast<FloatType>(energyBins.Get(rayOffset + i));
      energyBins.Set(rayOffset + i, intensity * absorb);
    }
    currentDistance = exitDistance;
  }
};

class IntegrateEmission : public viskores::worklet::WorkletMapField
{
private:
  const viskores::Int32 NumBins;
  const viskores::Float32 UnitScalar;
  bool DivideEmisByAbsorb;

public:
  VISKORES_CONT
  IntegrateEmission(const viskores::Int32 numBins,
                    const viskores::Float32 unitScalar,
                    const bool divideEmisByAbsorb)
    : NumBins(numBins)
    , UnitScalar(unitScalar)
    , DivideEmisByAbsorb(divideEmisByAbsorb)
  {
  }

  using ControlSignature = void(FieldIn,         // ray status
                                FieldIn,         // cell enter distance
                                FieldIn,         // cell exit distance
                                FieldInOut,      // current distance
                                WholeArrayIn,    // cell absorption data array
                                WholeArrayIn,    // cell emission data array
                                WholeArrayInOut, // ray absorption data
                                WholeArrayInOut, // ray emission data
                                FieldIn);        // current cell

  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, WorkIndex);

  template <typename FloatType,
            typename CellAbsPortalType,
            typename CellEmisPortalType,
            typename RayDataPortalType>
  VISKORES_EXEC inline void operator()(const viskores::UInt8& rayStatus,
                                       const FloatType& enterDistance,
                                       const FloatType& exitDistance,
                                       FloatType& currentDistance,
                                       const CellAbsPortalType& absorptionData,
                                       const CellEmisPortalType& emissionData,
                                       RayDataPortalType& absorptionBins,
                                       RayDataPortalType& emissionBins,
                                       const viskores::Id& currentCell,
                                       const viskores::Id& rayIndex) const
  {
    if (rayStatus != RAY_ACTIVE)
    {
      return;
    }
    if (exitDistance <= enterDistance)
    {
      return;
    }

    FloatType segmentLength = exitDistance - enterDistance;

    viskores::Id rayOffset = NumBins * rayIndex;
    viskores::Id cellOffset = NumBins * currentCell;
    for (viskores::Int32 i = 0; i < NumBins; ++i)
    {
      BOUNDS_CHECK(absorptionData, cellOffset + i);
      FloatType absorb = static_cast<FloatType>(absorptionData.Get(cellOffset + i));
      BOUNDS_CHECK(emissionData, cellOffset + i);
      FloatType emission = static_cast<FloatType>(emissionData.Get(cellOffset + i));

      absorb *= UnitScalar;
      emission *= UnitScalar;

      if (DivideEmisByAbsorb)
      {
        emission /= absorb;
      }

      FloatType tmp = viskores::Exp(-absorb * segmentLength);
      BOUNDS_CHECK(absorptionBins, rayOffset + i);

      //
      // Traditionally, we would only keep track of a single intensity value per ray
      // per bin and we would integrate from the beginning to end of the ray. In a
      // distributed memory setting, we would move cell data around so that the
      // entire ray could be traced, but in situ, moving that much cell data around
      // could blow memory. Here we are keeping track of two values. Total absorption
      // through this contiguous segment of the mesh, and the amount of emitted energy
      // that makes it out of this mesh segment. If this is really run on a single node,
      // we can get the final energy value by multiplying the background intensity by
      // the total absorption of the mesh segment and add in the amount of emitted
      // energy that escapes.
      //
      FloatType absorbIntensity = static_cast<FloatType>(absorptionBins.Get(rayOffset + i));
      FloatType emissionIntensity = static_cast<FloatType>(emissionBins.Get(rayOffset + i));

      absorptionBins.Set(rayOffset + i, absorbIntensity * tmp);

      emissionIntensity = emissionIntensity * tmp + emission * (1.f - tmp);

      BOUNDS_CHECK(emissionBins, rayOffset + i);
      emissionBins.Set(rayOffset + i, emissionIntensity);
    }
    currentDistance = exitDistance;
  }
};
//
//  IdentifyMissedRay is a debugging routine that detects
//  rays that fail to have any value because of a external
//  intersection and cell intersection mismatch
//
//
class IdentifyMissedRay : public viskores::worklet::WorkletMapField
{
public:
  viskores::Id Width;
  viskores::Id Height;
  viskores::Vec4f_32 BGColor;
  IdentifyMissedRay(const viskores::Id width, const viskores::Id height, viskores::Vec4f_32 bgcolor)
    : Width(width)
    , Height(height)
    , BGColor(bgcolor)
  {
  }
  using ControlSignature = void(FieldIn, WholeArrayIn);
  using ExecutionSignature = void(_1, _2);


  VISKORES_EXEC inline bool IsBGColor(const viskores::Vec4f_32 color) const
  {
    bool isBG = false;

    if (color[0] == BGColor[0] && color[1] == BGColor[1] && color[2] == BGColor[2] &&
        color[3] == BGColor[3])
      isBG = true;
    return isBG;
  }

  template <typename ColorBufferType>
  VISKORES_EXEC inline void operator()(const viskores::Id& pixelId, ColorBufferType& buffer) const
  {
    viskores::Id x = pixelId % Width;
    viskores::Id y = pixelId / Width;

    // Conservative check, we only want to check pixels in the middle
    if (x <= 0 || y <= 0)
      return;
    if (x >= Width - 1 || y >= Height - 1)
      return;
    viskores::Vec4f_32 pixel;
    pixel[0] = static_cast<viskores::Float32>(buffer.Get(pixelId * 4 + 0));
    pixel[1] = static_cast<viskores::Float32>(buffer.Get(pixelId * 4 + 1));
    pixel[2] = static_cast<viskores::Float32>(buffer.Get(pixelId * 4 + 2));
    pixel[3] = static_cast<viskores::Float32>(buffer.Get(pixelId * 4 + 3));
    if (!IsBGColor(pixel))
      return;
    viskores::Id p0 = (y)*Width + (x + 1);
    viskores::Id p1 = (y)*Width + (x - 1);
    viskores::Id p2 = (y + 1) * Width + (x);
    viskores::Id p3 = (y - 1) * Width + (x);
    pixel[0] = static_cast<viskores::Float32>(buffer.Get(p0 * 4 + 0));
    pixel[1] = static_cast<viskores::Float32>(buffer.Get(p0 * 4 + 1));
    pixel[2] = static_cast<viskores::Float32>(buffer.Get(p0 * 4 + 2));
    pixel[3] = static_cast<viskores::Float32>(buffer.Get(p0 * 4 + 3));
    if (IsBGColor(pixel))
      return;
    pixel[0] = static_cast<viskores::Float32>(buffer.Get(p1 * 4 + 0));
    pixel[1] = static_cast<viskores::Float32>(buffer.Get(p1 * 4 + 1));
    pixel[2] = static_cast<viskores::Float32>(buffer.Get(p1 * 4 + 2));
    pixel[3] = static_cast<viskores::Float32>(buffer.Get(p1 * 4 + 3));
    if (IsBGColor(pixel))
      return;
    pixel[0] = static_cast<viskores::Float32>(buffer.Get(p2 * 4 + 0));
    pixel[1] = static_cast<viskores::Float32>(buffer.Get(p2 * 4 + 1));
    pixel[2] = static_cast<viskores::Float32>(buffer.Get(p2 * 4 + 2));
    pixel[3] = static_cast<viskores::Float32>(buffer.Get(p2 * 4 + 3));
    if (IsBGColor(pixel))
      return;
    pixel[0] = static_cast<viskores::Float32>(buffer.Get(p3 * 4 + 0));
    pixel[1] = static_cast<viskores::Float32>(buffer.Get(p3 * 4 + 1));
    pixel[2] = static_cast<viskores::Float32>(buffer.Get(p3 * 4 + 2));
    pixel[3] = static_cast<viskores::Float32>(buffer.Get(p3 * 4 + 3));
    if (IsBGColor(pixel))
      return;

    printf("Possible error ray missed ray %d\n", (int)pixelId);
  }
};

template <typename FloatType>
class SampleCellAssocCells : public viskores::worklet::WorkletMapField
{
private:
  CellSampler<255> Sampler;
  FloatType SampleDistance;
  FloatType MinScalar;
  FloatType InvDeltaScalar;

public:
  SampleCellAssocCells(const FloatType& sampleDistance,
                       const FloatType& minScalar,
                       const FloatType& maxScalar)
    : SampleDistance(sampleDistance)
    , MinScalar(minScalar)
  {
    InvDeltaScalar = (minScalar == maxScalar) ? 1.f : 1.f / (maxScalar - minScalar);
  }

  using ControlSignature = void(FieldIn,
                                WholeArrayIn,
                                WholeArrayIn,
                                FieldIn,
                                FieldIn,
                                FieldInOut,
                                FieldInOut,
                                WholeArrayIn,
                                WholeArrayInOut,
                                FieldIn);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, WorkIndex, _10);

  template <typename ScalarPortalType,
            typename GhostPortalType,
            typename ColorMapType,
            typename FrameBufferType>
  VISKORES_EXEC inline void operator()(const viskores::Id& currentCell,
                                       ScalarPortalType& scalarPortal,
                                       GhostPortalType& ghostPortal,
                                       const FloatType& enterDistance,
                                       const FloatType& exitDistance,
                                       FloatType& currentDistance,
                                       viskores::UInt8& rayStatus,
                                       const ColorMapType& colorMap,
                                       FrameBufferType& frameBuffer,
                                       const viskores::Id& pixelIndex,
                                       const FloatType& maxDistance) const
  {

    if (rayStatus != RAY_ACTIVE)
      return;
    if (int(ghostPortal.Get(currentCell)) != 0)
      return;

    viskores::Vec4f_32 color;
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 0);
    color[0] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 0));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 1);
    color[1] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 1));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 2);
    color[2] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 2));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 3);
    color[3] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 3));

    viskores::Float32 scalar;
    BOUNDS_CHECK(scalarPortal, currentCell);
    scalar = viskores::Float32(scalarPortal.Get(currentCell));
    //
    // There can be mismatches in the initial enter distance and the current distance
    // due to lost rays at cell borders. For now,
    // we will just advance the current position to the enter distance, since otherwise,
    // the pixel would never be sampled.
    //
    if (currentDistance < enterDistance)
      currentDistance = enterDistance;

    const viskores::Id colorMapSize = colorMap.GetNumberOfValues();
    viskores::Float32 lerpedScalar;
    lerpedScalar = static_cast<viskores::Float32>((scalar - MinScalar) * InvDeltaScalar);
    viskores::Id colorIndex = viskores::Id(lerpedScalar * viskores::Float32(colorMapSize));
    if (colorIndex < 0)
      colorIndex = 0;
    if (colorIndex >= colorMapSize)
      colorIndex = colorMapSize - 1;
    BOUNDS_CHECK(colorMap, colorIndex);
    viskores::Vec4f_32 sampleColor = colorMap.Get(colorIndex);

    while (enterDistance <= currentDistance && currentDistance <= exitDistance)
    {
      //composite
      viskores::Float32 alpha = sampleColor[3] * (1.f - color[3]);
      color[0] = color[0] + sampleColor[0] * alpha;
      color[1] = color[1] + sampleColor[1] * alpha;
      color[2] = color[2] + sampleColor[2] * alpha;
      color[3] = alpha + color[3];

      currentDistance += SampleDistance;
      if (color[3] >= 1.f || currentDistance >= maxDistance)
      {
        rayStatus = RAY_TERMINATED;
        break;
      }
    }

    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 0);
    frameBuffer.Set(pixelIndex * 4 + 0, color[0]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 1);
    frameBuffer.Set(pixelIndex * 4 + 1, color[1]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 2);
    frameBuffer.Set(pixelIndex * 4 + 2, color[2]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 3);
    frameBuffer.Set(pixelIndex * 4 + 3, color[3]);
  }
}; //class Sample cell

template <typename FloatType>
class SampleCellAssocPoints : public viskores::worklet::WorkletMapField
{
private:
  CellSampler<255> Sampler;
  FloatType SampleDistance;
  FloatType MinScalar;
  FloatType InvDeltaScalar;

public:
  SampleCellAssocPoints(const FloatType& sampleDistance,
                        const FloatType& minScalar,
                        const FloatType& maxScalar)
    : SampleDistance(sampleDistance)
    , MinScalar(minScalar)
  {
    InvDeltaScalar = (minScalar == maxScalar) ? 1.f : 1.f / (maxScalar - minScalar);
  }


  using ControlSignature = void(FieldIn,
                                WholeArrayIn,
                                WholeArrayIn,
                                FieldIn,
                                FieldIn,
                                FieldInOut,
                                FieldIn,
                                FieldInOut,
                                FieldIn,
                                ExecObject meshConnectivity,
                                WholeArrayIn,
                                WholeArrayInOut,
                                FieldIn);
  using ExecutionSignature =
    void(_1, _2, _3, _4, _5, _6, _7, _8, WorkIndex, _9, _10, _11, _12, _13);

  template <typename PointPortalType,
            typename ScalarPortalType,
            typename ColorMapType,
            typename FrameBufferType>
  VISKORES_EXEC inline void operator()(const viskores::Id& currentCell,
                                       PointPortalType& vertices,
                                       ScalarPortalType& scalarPortal,
                                       const FloatType& enterDistance,
                                       const FloatType& exitDistance,
                                       FloatType& currentDistance,
                                       const viskores::Vec3f_32& dir,
                                       viskores::UInt8& rayStatus,
                                       const viskores::Id& pixelIndex,
                                       const viskores::Vec<FloatType, 3>& origin,
                                       MeshConnectivity& meshConn,
                                       const ColorMapType& colorMap,
                                       FrameBufferType& frameBuffer,
                                       const FloatType& maxDistance) const
  {

    if (rayStatus != RAY_ACTIVE)
      return;

    viskores::Vec4f_32 color;
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 0);
    color[0] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 0));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 1);
    color[1] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 1));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 2);
    color[2] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 2));
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 3);
    color[3] = static_cast<viskores::Float32>(frameBuffer.Get(pixelIndex * 4 + 3));

    if (color[3] >= 1.f)
    {
      rayStatus = RAY_TERMINATED;
      return;
    }
    viskores::Vec<viskores::Float32, 8> scalars;
    viskores::Vec<viskores::Vec<FloatType, 3>, 8> points;
    // silence "may" be uninitialized warning
    for (viskores::Int32 i = 0; i < 8; ++i)
    {
      scalars[i] = 0.f;
      points[i] = viskores::Vec<FloatType, 3>(0.f, 0.f, 0.f);
    }
    //load local scalar cell data
    viskores::Id cellConn[8];
    const viskores::Int32 numIndices = meshConn.GetCellIndices(cellConn, currentCell);
    for (int i = 0; i < numIndices; ++i)
    {
      BOUNDS_CHECK(scalarPortal, cellConn[i]);
      scalars[i] = static_cast<viskores::Float32>(scalarPortal.Get(cellConn[i]));
      BOUNDS_CHECK(vertices, cellConn[i]);
      points[i] = viskores::Vec<FloatType, 3>(vertices.Get(cellConn[i]));
    }
    //
    // There can be mismatches in the initial enter distance and the current distance
    // due to lost rays at cell borders. For now,
    // we will just advance the current position to the enter distance, since otherwise,
    // the pixel would never be sampled.
    //
    if (currentDistance < enterDistance)
    {
      currentDistance = enterDistance;
    }

    const viskores::Id colorMapSize = colorMap.GetNumberOfValues();
    const viskores::Int32 cellShape = meshConn.GetCellShape(currentCell);

    while (enterDistance <= currentDistance && currentDistance <= exitDistance)
    {
      viskores::Vec<FloatType, 3> sampleLoc = origin + currentDistance * dir;
      viskores::Float32 lerpedScalar;
      bool validSample = Sampler.SampleCell(points, scalars, sampleLoc, lerpedScalar, cellShape);
      if (!validSample)
      {
        //
        // There is a slight mismatch between intersections and parametric coordinates
        // which results in a invalid sample very close to the cell edge. Just throw
        // this sample away, and move to the next sample.
        //

        //There should be a sample here, so offset and try again.

        currentDistance += 0.00001f;
        continue;
      }
      lerpedScalar = static_cast<viskores::Float32>((lerpedScalar - MinScalar) * InvDeltaScalar);
      viskores::Id colorIndex = viskores::Id(lerpedScalar * viskores::Float32(colorMapSize));

      colorIndex = viskores::Min(viskores::Max(colorIndex, viskores::Id(0)), colorMapSize - 1);
      BOUNDS_CHECK(colorMap, colorIndex);
      viskores::Vec4f_32 sampleColor = colorMap.Get(colorIndex);
      //composite
      sampleColor[3] *= (1.f - color[3]);
      color[0] = color[0] + sampleColor[0] * sampleColor[3];
      color[1] = color[1] + sampleColor[1] * sampleColor[3];
      color[2] = color[2] + sampleColor[2] * sampleColor[3];
      color[3] = sampleColor[3] + color[3];

      currentDistance += SampleDistance;
      if (color[3] >= 1.0 || currentDistance >= maxDistance)
      {
        rayStatus = RAY_TERMINATED;
        break;
      }
    }

    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 0);
    frameBuffer.Set(pixelIndex * 4 + 0, color[0]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 1);
    frameBuffer.Set(pixelIndex * 4 + 1, color[1]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 2);
    frameBuffer.Set(pixelIndex * 4 + 2, color[2]);
    BOUNDS_CHECK(frameBuffer, pixelIndex * 4 + 3);
    frameBuffer.Set(pixelIndex * 4 + 3, color[3]);
  }
}; //class Sample cell

template <typename FloatType>
void ConnectivityTracer::IntersectCell(Ray<FloatType>& rays,
                                       detail::RayTracking<FloatType>& tracker)
{
  viskores::cont::Timer timer;
  timer.Start();
  viskores::worklet::DispatcherMapField<LocateCell> locateDispatch;
  locateDispatch.Invoke(rays.HitIdx,
                        this->Coords,
                        rays.Dir,
                        *(tracker.EnterDist),
                        *(tracker.ExitDist),
                        tracker.ExitFace,
                        rays.Status,
                        rays.Origin,
                        this->MeshContainer);

  if (this->CountRayStatus)
    this->RaysLost = RayOperations::GetStatusCount(rays, RAY_LOST);
  this->IntersectTime += timer.GetElapsedTime();
}

template <typename FloatType>
void ConnectivityTracer::AccumulatePathLengths(Ray<FloatType>& rays,
                                               detail::RayTracking<FloatType>& tracker)
{
  viskores::worklet::DispatcherMapField<AddPathLengths> dispatcher;
  dispatcher.Invoke(
    rays.Status, *(tracker.EnterDist), *(tracker.ExitDist), rays.GetBuffer("path_lengths").Buffer);
}

template <typename FloatType>
void ConnectivityTracer::FindLostRays(Ray<FloatType>& rays, detail::RayTracking<FloatType>& tracker)
{
  viskores::cont::Timer timer;
  timer.Start();

  viskores::worklet::DispatcherMapField<RayBumper> bumpDispatch(RayBumper(this->BumpDistance));
  bumpDispatch.Invoke(rays.HitIdx,
                      this->Coords,
                      *(tracker.EnterDist),
                      *(tracker.ExitDist),
                      tracker.ExitFace,
                      rays.Status,
                      rays.Origin,
                      rays.Dir,
                      this->MeshContainer,
                      &this->Locator);

  this->LostRayTime += timer.GetElapsedTime();
}

template <typename FloatType>
void ConnectivityTracer::SampleCells(Ray<FloatType>& rays, detail::RayTracking<FloatType>& tracker)
{
  using SampleP = SampleCellAssocPoints<FloatType>;
  using SampleC = SampleCellAssocCells<FloatType>;
  viskores::cont::Timer timer;
  timer.Start();

  VISKORES_ASSERT(rays.Buffers.at(0).GetNumChannels() == 4);

  if (this->FieldAssocPoints)
  {
    viskores::worklet::DispatcherMapField<SampleP> dispatcher(
      SampleP(this->SampleDistance,
              viskores::Float32(this->ScalarBounds.Min),
              viskores::Float32(this->ScalarBounds.Max)));
    dispatcher.Invoke(rays.HitIdx,
                      this->Coords,
                      viskores::rendering::raytracing::GetScalarFieldArray(this->ScalarField),
                      *(tracker.EnterDist),
                      *(tracker.ExitDist),
                      tracker.CurrentDistance,
                      rays.Dir,
                      rays.Status,
                      rays.Origin,
                      this->MeshContainer,
                      this->ColorMap,
                      rays.Buffers.at(0).Buffer,
                      rays.MaxDistance);
  }
  else
  {
    viskores::worklet::DispatcherMapField<SampleC> dispatcher(
      SampleC(this->SampleDistance,
              viskores::Float32(this->ScalarBounds.Min),
              viskores::Float32(this->ScalarBounds.Max)));

    dispatcher.Invoke(rays.HitIdx,
                      viskores::rendering::raytracing::GetScalarFieldArray(this->ScalarField),
                      this->GhostField.GetData().ExtractComponent<viskores::UInt8>(0),
                      *(tracker.EnterDist),
                      *(tracker.ExitDist),
                      tracker.CurrentDistance,
                      rays.Status,
                      this->ColorMap,
                      rays.Buffers.at(0).Buffer,
                      rays.MaxDistance);
  }

  this->SampleTime += timer.GetElapsedTime();
}

template <typename FloatType>
void ConnectivityTracer::IntegrateCells(Ray<FloatType>& rays,
                                        detail::RayTracking<FloatType>& tracker)
{
  viskores::cont::Timer timer;
  timer.Start();
  if (this->HasEmission)
  {
    bool divideEmisByAbsorp = false;
    viskores::cont::ArrayHandle<FloatType> absorp = rays.Buffers.at(0).Buffer;
    viskores::cont::ArrayHandle<FloatType> emission = rays.GetBuffer("emission").Buffer;
    viskores::worklet::DispatcherMapField<IntegrateEmission> dispatcher(
      IntegrateEmission(rays.Buffers.at(0).GetNumChannels(), this->UnitScalar, divideEmisByAbsorp));
    dispatcher.Invoke(rays.Status,
                      *(tracker.EnterDist),
                      *(tracker.ExitDist),
                      rays.Distance,
                      viskores::rendering::raytracing::GetScalarFieldArray(this->ScalarField),
                      viskores::rendering::raytracing::GetScalarFieldArray(this->EmissionField),
                      absorp,
                      emission,
                      rays.HitIdx);
  }
  else
  {
    viskores::worklet::DispatcherMapField<Integrate> dispatcher(
      Integrate(rays.Buffers.at(0).GetNumChannels(), this->UnitScalar));
    dispatcher.Invoke(rays.Status,
                      *(tracker.EnterDist),
                      *(tracker.ExitDist),
                      rays.Distance,
                      viskores::rendering::raytracing::GetScalarFieldArray(this->ScalarField),
                      rays.Buffers.at(0).Buffer,
                      rays.HitIdx);
  }

  this->IntegrateTime += timer.GetElapsedTime();
}

// template <typename FloatType>
// void ConnectivityTracer<CellType>::PrintDebugRay(Ray<FloatType>& rays, viskores::Id rayId)
// {
//   viskores::Id index = -1;
//   for (viskores::Id i = 0; i < rays.NumRays; ++i)
//   {
//     if (rays.PixelIdx.WritePortal().Get(i) == rayId)
//     {
//       index = i;
//       break;
//     }
//   }
//   if (index == -1)
//   {
//     return;
//   }

//   std::cout << "++++++++RAY " << rayId << "++++++++\n";
//   std::cout << "Status: " << (int)rays.Status.WritePortal().Get(index) << "\n";
//   std::cout << "HitIndex: " << rays.HitIdx.WritePortal().Get(index) << "\n";
//   std::cout << "Dist " << rays.Distance.WritePortal().Get(index) << "\n";
//   std::cout << "MinDist " << rays.MinDistance.WritePortal().Get(index) << "\n";
//   std::cout << "Origin " << rays.Origin.ReadPortal().Get(index) << "\n";
//   std::cout << "Dir " << rays.Dir.ReadPortal().Get(index) << "\n";
//   std::cout << "+++++++++++++++++++++++++\n";
// }

template <typename FloatType>
void ConnectivityTracer::OffsetMinDistances(Ray<FloatType>& rays)
{
  viskores::worklet::DispatcherMapField<AdvanceRay<FloatType>> dispatcher(
    AdvanceRay<FloatType>(FloatType(this->BumpDistance)));
  dispatcher.Invoke(rays.Status, rays.MinDistance);
}

template <typename FloatType>
void ConnectivityTracer::FindMeshEntry(Ray<FloatType>& rays)
{
  viskores::cont::Timer entryTimer;
  entryTimer.Start();
  //
  // if ray misses the external face it will be marked RAY_EXITED_MESH
  //
  this->MeshContainer->FindEntry(rays);
  this->MeshEntryTime += entryTimer.GetElapsedTime();
}

template <typename FloatType>
void ConnectivityTracer::IntegrateMeshSegment(Ray<FloatType>& rays)
{
  this->Init(); // sets sample distance
  detail::RayTracking<FloatType> rayTracker;
  rayTracker.Init(rays.NumRays, rays.Distance);

  bool hasPathLengths = rays.HasBuffer("path_lengths");

  if (this->Integrator == Volume)
  {
    viskores::worklet::DispatcherMapField<detail::AdjustSample> adispatcher(this->SampleDistance);
    adispatcher.Invoke(rays.Status, rayTracker.CurrentDistance);
  }

  while (RayOperations::RaysInMesh(rays))
  {
    //
    // Rays the leave the mesh will be marked as RAYEXITED_MESH
    this->IntersectCell(rays, rayTracker);
    //
    // If the ray was lost due to precision issues, we find it.
    // If it is marked RAY_ABANDONED, then something went wrong.
    //
    this->FindLostRays(rays, rayTracker);
    //
    // integrate along the ray
    //
    if (this->Integrator == Volume)
      this->SampleCells(rays, rayTracker);
    else
      this->IntegrateCells(rays, rayTracker);

    if (hasPathLengths)
    {
      this->AccumulatePathLengths(rays, rayTracker);
    }
    //swap enter and exit distances
    rayTracker.Swap();
    if (this->CountRayStatus)
      this->PrintRayStatus(rays);
  } //for
}

template <typename FloatType>
void ConnectivityTracer::FullTrace(Ray<FloatType>& rays)
{
  // Catch stale or malformed ray-side buffers before any execution-device work begins.
  this->ValidateRayBuffers(rays);

  this->RaysLost = 0;
  RayOperations::ResetStatus(rays, RAY_EXITED_MESH);

  if (this->CountRayStatus)
  {
    this->PrintRayStatus(rays);
  }

  bool cullMissedRays = true;
  bool workRemaining = true;

  do
  {
    this->FindMeshEntry(rays);

    if (cullMissedRays)
    {
      viskores::cont::ArrayHandle<UInt8> activeRays;
      activeRays = RayOperations::CompactActiveRays(rays);
      cullMissedRays = false;
    }

    this->IntegrateMeshSegment(rays);

    workRemaining = RayOperations::RaysProcessed(rays) != rays.NumRays;
    //
    // Ensure that we move the current distance forward some
    // epsilon so we don't re-enter the cell we just left.
    //
    if (workRemaining)
    {
      RayOperations::CopyDistancesToMin(rays);
      this->OffsetMinDistances(rays);
    }
  } while (workRemaining);
}

template <typename FloatType>
std::vector<PartialComposite<FloatType>> ConnectivityTracer::PartialTrace(Ray<FloatType>& rays)
{

  if (this->UseRayAlignedSampling && this->Integrator == Volume)
    return this->AlignedPartialTrace(rays);

  // Keep partial tracing under the same input-buffer contract as full tracing.
  this->ValidateRayBuffers(rays);

  //this->CountRayStatus = true;
  bool hasPathLengths = rays.HasBuffer("path_lengths");
  this->RaysLost = 0;
  RayOperations::ResetStatus(rays, RAY_EXITED_MESH);

  std::vector<PartialComposite<FloatType>> partials;

  if (this->CountRayStatus)
  {
    this->PrintRayStatus(rays);
  }

  bool workRemaining = true;

  do
  {
    this->FindMeshEntry(rays);

    viskores::cont::ArrayHandle<UInt8> activeRays;
    activeRays = RayOperations::CompactActiveRays(rays);

    if (rays.NumRays == 0)
      break;

    this->IntegrateMeshSegment(rays);

    PartialComposite<FloatType> partial;
    partial.Buffer = rays.Buffers.at(0).Copy();
    viskores::cont::Algorithm::Copy(rays.Distance, partial.Distances);
    viskores::cont::Algorithm::Copy(rays.PixelIdx, partial.PixelIds);

    if (this->HasEmission && this->Integrator == Energy)
    {
      partial.Intensities = rays.GetBuffer("emission").Copy();
    }
    if (hasPathLengths)
    {
      partial.PathLengths = rays.GetBuffer("path_lengths").Copy().Buffer;
    }
    partials.push_back(partial);

    // reset buffers
    if (this->Integrator == Volume)
    {
      viskores::cont::ArrayHandle<FloatType> signature;
      signature.Allocate(4);
      signature.WritePortal().Set(0, 0.f);
      signature.WritePortal().Set(1, 0.f);
      signature.WritePortal().Set(2, 0.f);
      signature.WritePortal().Set(3, 0.f);
      rays.Buffers.at(0).InitChannels(signature);
    }
    else
    {
      rays.Buffers.at(0).InitConst(1.f);
      if (this->HasEmission)
      {
        rays.GetBuffer("emission").InitConst(0.f);
      }
      if (hasPathLengths)
      {
        rays.GetBuffer("path_lengths").InitConst(0.f);
      }
    }

    workRemaining = RayOperations::RaysProcessed(rays) != rays.NumRays;
    //
    // Ensure that we move the current distance forward some
    // epsilon so we don't re-enter the cell we just left.
    //
    if (workRemaining)
    {
      RayOperations::CopyDistancesToMin(rays);
      this->OffsetMinDistances(rays);
    }
  } while (workRemaining);

  return partials;
}

template <typename FloatType>
void ConnectivityTracer::ValidateRayBuffers(const Ray<FloatType>& rays) const
{
  // Validate named auxiliary buffers before later lookup or device dispatch assumes their layout.
  if (rays.NumRays < 0 || rays.Buffers.empty())
    throw viskores::cont::ErrorBadValue("ConnectivityTracer requires a valid primary ray buffer");

  const auto& primary = rays.Buffers.front();
  const viskores::Int32 expectedChannels = this->Integrator == Energy ? this->NumberOfBins : 4;
  if (primary.GetSize() != rays.NumRays || primary.GetNumChannels() != expectedChannels)
    throw viskores::cont::ErrorBadValue(
      "ConnectivityTracer primary ray buffer size or channel count is invalid");

  if (this->Integrator == Energy && this->HasEmission)
  {
    bool foundEmission = false;
    for (const auto& buffer : rays.Buffers)
    {
      if (buffer.GetName() == "emission")
      {
        foundEmission = true;
        if (buffer.GetSize() != rays.NumRays || buffer.GetNumChannels() != this->NumberOfBins)
          throw viskores::cont::ErrorBadValue("ConnectivityTracer emission buffer is malformed");
        break;
      }
    }
    if (!foundEmission)
      throw viskores::cont::ErrorBadValue(
        "ConnectivityTracer requires an 'emission' buffer when emission data is set");
  }

  for (const auto& buffer : rays.Buffers)
  {
    if (buffer.GetName() == "path_lengths" &&
        (buffer.GetSize() != rays.NumRays || buffer.GetNumChannels() != 1))
      throw viskores::cont::ErrorBadValue("ConnectivityTracer path_lengths buffer is malformed");
  }
}

template class VISKORES_RENDERING_RAYTRACING_EXPORT detail::RayTracking<viskores::Float32>;
template class VISKORES_RENDERING_RAYTRACING_EXPORT detail::RayTracking<viskores::Float64>;

template struct VISKORES_RENDERING_RAYTRACING_EXPORT PartialComposite<viskores::Float32>;
template struct VISKORES_RENDERING_RAYTRACING_EXPORT PartialComposite<viskores::Float64>;

template VISKORES_RENDERING_RAYTRACING_EXPORT void ConnectivityTracer::FullTrace<viskores::Float32>(
  Ray<viskores::Float32>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT std::vector<PartialComposite<viskores::Float32>>
ConnectivityTracer::PartialTrace<viskores::Float32>(Ray<viskores::Float32>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT void
ConnectivityTracer::IntegrateMeshSegment<viskores::Float32>(Ray<viskores::Float32>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT void
ConnectivityTracer::FindMeshEntry<viskores::Float32>(Ray<viskores::Float32>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT void ConnectivityTracer::FullTrace<viskores::Float64>(
  Ray<viskores::Float64>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT std::vector<PartialComposite<viskores::Float64>>
ConnectivityTracer::PartialTrace<viskores::Float64>(Ray<viskores::Float64>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT void
ConnectivityTracer::IntegrateMeshSegment<viskores::Float64>(Ray<viskores::Float64>& rays);

template VISKORES_RENDERING_RAYTRACING_EXPORT void
ConnectivityTracer::FindMeshEntry<viskores::Float64>(Ray<viskores::Float64>& rays);
}
}
} // namespace viskores::rendering::raytracing
