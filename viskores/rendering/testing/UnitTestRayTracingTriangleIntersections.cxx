//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleBasic.h>
#include <viskores/cont/ArrayHandleIndex.h>
#include <viskores/cont/Invoker.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/raytracing/BVHTraverser.h>
#include <viskores/rendering/raytracing/TriangleIntersections.h>
#include <viskores/rendering/raytracing/TriangleIntersector.h>

#include <cstring>
#include <iostream>
#include <viskores/worklet/WorkletMapField.h>

namespace
{

// Keep the test inputs in Float64 to exercise the precision-preserving fallback.
using Precision = viskores::Float64;
using PointType = viskores::Vec<Precision, 3>;
using DirectionIndices = viskores::Vec<viskores::Int32, 3>;
using viskores::rendering::raytracing::WaterTight;

// IntersectTriSn is execution-only, so run it inside a worklet on the selected device.
struct Float64SharedEdgeWorklet : viskores::worklet::WorkletMapField
{
  // The input field supplies two work indices; each writes one triangle hit distance.
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(WorkIndex, _2);

  VISKORES_EXEC void operator()(viskores::Id triangleIndex, Precision& distance) const
  {
    // The triangle is tiny so its projected edge products are about 1e-50. These are
    // representable in Float64 but narrow to zero in Float32.
    const Precision scale = 1e-25;
    // These four points form a square split into triangles (a,b,c) and (b,d,c).
    const PointType a(0.0, 0.0, 0.0);
    const PointType b(scale, 0.0, 0.0);
    const PointType c(0.0, scale, 0.0);
    const PointType d(scale, scale, 0.0);

    // Shoot through shared vertex b. The other edge functions are tiny nonzero values that
    // underflow if the Float64 fallback narrows them to Float32.
    const PointType direction(0.0, 0.0, -1.0);
    const PointType origin(scale, 0.0, 1.0);

    WaterTight intersector;
    PointType shear;
    DirectionIndices indices;
    // Precompute the dominant-axis projection used by IntersectTriSn for this ray direction.
    intersector.FindDir(direction, shear, indices);

    // The barycentric outputs are not needed here; the distance distinguishes a hit from a miss.
    Precision u = 0.0;
    Precision v = 0.0;
    // Test each triangle independently; both must accept a ray exactly on their shared edge.
    if (triangleIndex == 0)
      intersector.IntersectTriSn(a, b, c, shear, indices, distance, u, v, origin);
    else
      intersector.IntersectTriSn(b, d, c, shear, indices, distance, u, v, origin);
  }
};

void TestFloat64SharedEdge()
{
  viskores::cont::ArrayHandleBasic<Precision> distances;
  viskores::cont::Invoker{}(
    Float64SharedEdgeWorklet{}, viskores::cont::ArrayHandleIndex(2), distances);

  const auto portal = distances.ReadPortal();
  // Both triangles sharing b must report the one-unit ray hit.
  for (viskores::Id index = 0; index < portal.GetNumberOfValues(); ++index)
  {
    VISKORES_TEST_ASSERT(test_equal(portal.Get(index), Precision(1.0)),
                         "Float64 ray through a shared triangle vertex must register a hit");
  }
}

// Use the same uploaded inputs as the failing texture test, without BVH traversal.
struct MollerProbe : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldIn, WholeArrayIn, WholeArrayIn, FieldOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);

  template <typename Points, typename Triangles>
  VISKORES_EXEC void operator()(const viskores::Vec3f_32& origin,
                                const viskores::Vec3f_32& direction,
                                const Points& points,
                                const Triangles& triangles,
                                viskores::Vec3f_32& result) const
  {
    if (origin != viskores::Vec3f_32(.25f, .25f, 1.f) ||
        direction != viskores::Vec3f_32(0.f, 0.f, -1.f) ||
        triangles.Get(0) != viskores::Id4(0, 0, 1, 2) ||
        points.Get(0) != viskores::Vec3f_32(0.f, 0.f, 0.f) ||
        points.Get(1) != viskores::Vec3f_32(1.f, 0.f, 0.f) ||
        points.Get(2) != viskores::Vec3f_32(0.f, 1.f, 0.f))
    {
      this->RaiseError("Triangle probe received incorrect device inputs");
      return;
    }
    result = viskores::Vec3f_32(-1.f, 0.f, 0.f);
    viskores::rendering::raytracing::Moller{}.IntersectTri(points.Get(0),
                                                           points.Get(1),
                                                           points.Get(2),
                                                           direction,
                                                           result[0],
                                                           result[1],
                                                           result[2],
                                                           origin);
  }
};

struct BVHProbe : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldIn, WholeArrayIn, WholeArrayIn, FieldOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);

  template <typename Nodes, typename Leaves>
  VISKORES_EXEC void operator()(const viskores::Vec3f_32& origin,
                                const viskores::Vec3f_32& direction,
                                const Nodes& nodes,
                                const Leaves& leaves,
                                viskores::Vec<viskores::Id, 6>& result) const
  {
    result = viskores::Vec<viskores::Id, 6>(-1);
    if (nodes.GetNumberOfValues() != 4 || leaves.GetNumberOfValues() != 4)
    {
      this->RaiseError("Singleton BVH must have one root and two leaf records");
      return;
    }
    viskores::Vec3f_32 inverse;
    for (int axis = 0; axis < 3; ++axis)
      inverse[axis] = 1.f / (viskores::Abs(direction[axis]) < 1.e-8f ? 1.e-8f : direction[axis]);
    bool left = false, right = false;
    viskores::rendering::raytracing::IntersectAABB(
      nodes, 0, origin * inverse, inverse, 10.f, left, right, 0.f);
    result[0] = left;
    result[1] = right;
    const auto children = nodes.Get(3);
    for (int child = 0; child < 2; ++child)
    {
      viskores::Int32 index;
      memcpy(&index, &children[child], sizeof(index));
      result[child + 2] = index;
      // Check the encoded offset before dereferencing potentially corrupt GPU data.
      if (index != -1 && index != -3)
      {
        // Retain the decoded value for the host diagnostic without dereferencing it.
        return;
      }
      const viskores::Id offset = -viskores::Id(index) - 1;
      if (leaves.Get(offset) != 1)
      {
        this->RaiseError("Singleton BVH leaf must contain exactly one primitive");
        return;
      }
      result[child + 4] = leaves.Get(offset + 1);
    }
  }
};

// Isolate the production traverser from triangle arithmetic and its execution object.
// The first visited leaf records the distance limits passed by the traverser.
struct KnownHitLeaf
{
  template <typename Points, typename Leaves, typename T>
  VISKORES_EXEC void IntersectLeaf(const viskores::Int32& node,
                                   const viskores::Vec<T, 3>&,
                                   const viskores::Vec<T, 3>&,
                                   const Points&,
                                   viskores::Id& hit,
                                   T& distance,
                                   T& u,
                                   T& v,
                                   const Leaves& leaves,
                                   const T& minimum) const
  {
    if (hit == -1)
    {
      hit = leaves.Get(node + 1);
      u = minimum;
      v = distance;
      distance = T(1);
    }
  }
};

struct KnownHitExec : viskores::cont::ExecutionObjectBase
{
  template <typename Device>
  VISKORES_CONT KnownHitLeaf PrepareForExecution(Device, viskores::cont::Token&) const
  {
    return {};
  }
};

using TraceValues = viskores::Vec<viskores::Float32, 10>;

template <bool RunTraversal>
struct TraversalTrace : viskores::rendering::raytracing::BVHTraverser::Intersector
{
  using ControlSignature = void(FieldIn,
                                FieldIn,
                                FieldIn,
                                FieldIn,
                                WholeArrayIn,
                                ExecObject,
                                WholeArrayIn,
                                WholeArrayIn,
                                FieldOut,
                                FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10);

  template <typename Points, typename Nodes, typename Leaves>
  VISKORES_EXEC void operator()(const viskores::Vec3f_32& dir,
                                const viskores::Vec3f_32& origin,
                                const viskores::Float32& minimum,
                                const viskores::Float32& maximum,
                                const Points& points,
                                KnownHitLeaf& leaf,
                                const Nodes& nodes,
                                const Leaves& leaves,
                                TraceValues& trace,
                                viskores::Vec4f_32& checkpoint) const
  {
    // Record the inputs independently of the trace buffer and the traverser.
    checkpoint[0] = 1.f;
    checkpoint[1] = minimum;
    checkpoint[2] = maximum;
    if constexpr (RunTraversal)
    {
      viskores::Float32 distance = 0.f, u = 0.f, v = 0.f;
      viskores::Id hit = -1;
      this->template Traverse<true>(
        dir, origin, distance, minimum, maximum, u, v, hit, points, leaf, nodes, leaves, &trace);
    }
    else
    {
      // Exercise the same FieldOut transport without calling Traverse.
      trace = TraceValues(83.f);
      trace[0] = minimum;
      trace[1] = maximum;
    }
    checkpoint[3] = 1.f;
  }
};

class ProbeIntersector : public viskores::rendering::raytracing::TriangleIntersector
{
public:
  viskores::rendering::raytracing::LinearBVH& GetBVH() { return this->BVH; }
};

void TestFloat32TrianglePipeline()
{
  auto points = viskores::cont::make_ArrayHandle({ viskores::Vec3f_32(0.f, 0.f, 0.f),
                                                   viskores::Vec3f_32(1.f, 0.f, 0.f),
                                                   viskores::Vec3f_32(0.f, 1.f, 0.f) });
  auto triangles = viskores::cont::make_ArrayHandle({ viskores::Id4(0, 0, 1, 2) });
  ProbeIntersector intersector;
  intersector.SetData(viskores::cont::CoordinateSystem("coordinates", points), triangles);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rays.NumRays = 1;
  viskores::cont::ArrayCopy(viskores::cont::make_ArrayHandle({ viskores::Vec3f_64(.25, .25, 1.) }),
                            rays.Origin);
  viskores::cont::ArrayCopy(viskores::cont::make_ArrayHandle({ viskores::Vec3f_64(0., 0., -1.) }),
                            rays.Dir);
  rays.MinDistance.AllocateAndFill(1, 0.f);
  rays.MaxDistance.AllocateAndFill(1, 10.f);
  viskores::cont::ArrayHandle<viskores::Vec3f_32> primitive;
  viskores::cont::Invoker invoke;
  invoke(MollerProbe{}, rays.Origin, rays.Dir, points, triangles, primitive);
  const auto hit = primitive.ReadPortal().Get(0);
  std::cout << "Float32 Moller probe: Id bytes=" << sizeof(viskores::Id) << ", distance/U/V=" << hit
            << std::endl;
  VISKORES_TEST_ASSERT(test_equal(hit, viskores::Vec3f_32(1.f, .25f, .25f)),
                       "Direct device Moller intersection failed before BVH traversal");

  auto& bvh = intersector.GetBVH();
  viskores::cont::ArrayHandle<viskores::Vec<viskores::Id, 6>> nodes;
  invoke(BVHProbe{}, rays.Origin, rays.Dir, bvh.FlatBVH, bvh.Leafs, nodes);
  const auto probe = nodes.ReadPortal().Get(0);
  std::cout << "Singleton BVH probe: left/right hit, child offsets, primitive IDs=" << probe
            << std::endl;
  const auto root = bvh.FlatBVH.ReadPortal();
  for (viskores::Id i = 0; i < 3; ++i)
    std::cout << "BVH bounds record " << i << ": " << root.Get(i) << std::endl;
  VISKORES_TEST_ASSERT(probe[0] == 1 && probe[1] == 1,
                       "Device AABB traversal rejected the singleton triangle bounds");
  VISKORES_TEST_ASSERT(probe[2] != probe[3] && probe[4] == 0 && probe[5] == 0,
                       "Device BVH leaf references do not identify the input triangle");
  // This uses the production worklet with the same coordinate and ray handles, but
  // a known leaf result. A failure here cannot come from triangle intersection math.
  KnownHitExec knownHit;
  auto coordinates = viskores::cont::CoordinateSystem("coordinates", points);
  viskores::rendering::raytracing::BVHTraverser{}.IntersectRays(rays, bvh, knownHit, coordinates);
  const auto knownIndex = rays.HitIdx.ReadPortal().Get(0);
  std::cout << "Known-leaf traversal: hit=" << knownIndex
            << ", distance=" << rays.Distance.ReadPortal().Get(0);
  // FieldOut barycentrics are undefined if no leaf ran.
  if (knownIndex == 0)
    std::cout << ", min/max=" << rays.U.ReadPortal().Get(0) << '/' << rays.V.ReadPortal().Get(0);
  std::cout << std::endl;
  viskores::cont::ArrayHandle<TraceValues> traces, control;
  viskores::cont::ArrayHandle<viskores::Vec4f_32> traceCheckpoint, controlCheckpoint;
  traceCheckpoint.AllocateAndFill(1, viskores::Vec4f_32(-99.f));
  controlCheckpoint.AllocateAndFill(1, viskores::Vec4f_32(-99.f));
  invoke(TraversalTrace<true>{},
         rays.Dir,
         rays.Origin,
         rays.MinDistance,
         rays.MaxDistance,
         coordinates,
         knownHit,
         bvh.FlatBVH,
         bvh.Leafs,
         traces,
         traceCheckpoint);
  invoke(TraversalTrace<false>{},
         rays.Dir,
         rays.Origin,
         rays.MinDistance,
         rays.MaxDistance,
         coordinates,
         knownHit,
         bvh.FlatBVH,
         bvh.Leafs,
         control,
         controlCheckpoint);
  const auto trace = traces.ReadPortal().Get(0);
  const auto traceWrite = traceCheckpoint.ReadPortal().Get(0);
  const auto controlWrite = controlCheckpoint.ReadPortal().Get(0);
  const auto controlValues = control.ReadPortal().Get(0);
  std::cout << "Traversal trace [min,max,left,right,right-closer,left-child,right-child,"
               "first-leaf,hit,leaves-visited]: "
            << trace << std::endl;
  std::cout << "Worklet checkpoints [entry,min,max,exit]: trace=" << traceWrite
            << ", control=" << controlWrite << std::endl;
  std::cout << "No-traversal FieldOut control [min,max,write markers]: " << controlValues
            << std::endl;

  const viskores::Vec4f_32 expectedCheckpoint(1.f, 0.f, 10.f, 1.f);
  TraceValues expectedControl(83.f);
  expectedControl[0] = 0.f;
  expectedControl[1] = 10.f;
  VISKORES_TEST_ASSERT(controlWrite == expectedCheckpoint && controlValues == expectedControl,
                       "No-traversal worklet did not read ray limits or write expected output");
  VISKORES_TEST_ASSERT(traceWrite == expectedCheckpoint,
                       "Trace worklet did not report entry, ray limits, and completion");
  VISKORES_TEST_ASSERT(trace[0] == 0.f && trace[1] == 10.f,
                       "Trace output did not preserve the ray limits read by the worklet");

  VISKORES_TEST_ASSERT(knownIndex == 0 && test_equal(rays.Distance.ReadPortal().Get(0), 1.f) &&
                         test_equal(rays.U.ReadPortal().Get(0), 0.f) &&
                         test_equal(rays.V.ReadPortal().Get(0), 10.f),
                       "Traversal did not deliver the expected leaf and ray distance limits");

  bool fullTraversalCorrect = true;
  for (bool waterTight : { false, true })
  {
    intersector.SetUseWaterTight(waterTight);
    rays.Status.AllocateAndFill(1, RAY_ACTIVE);
    intersector.IntersectRays(rays);
    const auto index = rays.HitIdx.ReadPortal().Get(0);
    std::cout << "Full triangle traversal: waterTight=" << waterTight << ", hit=" << index
              << std::endl;
    const bool correct = index == 0 && test_equal(rays.Distance.ReadPortal().Get(0), 1.f) &&
      test_equal(rays.U.ReadPortal().Get(0), .25f) && test_equal(rays.V.ReadPortal().Get(0), .25f);
    fullTraversalCorrect = fullTraversalCorrect && correct;
  }
  // Report both production modes before failing so one GPU run diagnoses both paths.
  VISKORES_TEST_ASSERT(
    fullTraversalCorrect,
    "Full device traversal returned an incorrect hit, distance, or barycentrics");
}

void RunTests()
{
  TestFloat64SharedEdge();
  TestFloat32TrianglePipeline();
}

} // namespace

int UnitTestRayTracingTriangleIntersections(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
