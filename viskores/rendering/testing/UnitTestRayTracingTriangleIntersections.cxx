//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/ArrayHandleBasic.h>
#include <viskores/cont/ArrayHandleIndex.h>
#include <viskores/cont/Invoker.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/raytracing/TriangleIntersections.h>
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

void RunTests()
{
  TestFloat64SharedEdge();
}

} // namespace

int UnitTestRayTracingTriangleIntersections(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
