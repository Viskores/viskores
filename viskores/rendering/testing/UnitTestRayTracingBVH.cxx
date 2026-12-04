//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/raytracing/BoundingVolumeHierarchy.h>
#include <viskores/rendering/raytracing/ChannelBuffer.h>
#include <viskores/rendering/raytracing/RayTracer.h>
#include <viskores/rendering/raytracing/ShapeIntersector.h>
#include <viskores/rendering/raytracing/TriangleIntersections.h>

#include <limits>

namespace
{

using viskores::rendering::raytracing::AABBs;
using viskores::rendering::raytracing::LinearBVH;

AABBs MakeAABBs(const viskores::Id count)
{
  AABBs boxes;
  viskores::cont::ArrayHandle<viskores::Float32>* arrays[] = { &boxes.xmins, &boxes.ymins,
                                                               &boxes.zmins, &boxes.xmaxs,
                                                               &boxes.ymaxs, &boxes.zmaxs };
  for (viskores::IdComponent axis = 0; axis < 3; ++axis)
  {
    arrays[axis]->Allocate(count);
    arrays[axis + 3]->Allocate(count);
    auto minPortal = arrays[axis]->WritePortal();
    auto maxPortal = arrays[axis + 3]->WritePortal();
    for (viskores::Id i = 0; i < count; ++i)
    {
      minPortal.Set(i, static_cast<viskores::Float32>(i));
      maxPortal.Set(i, static_cast<viskores::Float32>(i) + 0.5f);
    }
  }
  return boxes;
}

template <typename Function>
void ExpectBadValue(Function function, const char* message)
{
  bool caught = false;
  try
  {
    function();
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    caught = true;
  }
  VISKORES_TEST_ASSERT(caught, message);
}

void TestSingletonBuildPreservesInput()
{
  AABBs boxes = MakeAABBs(1);
  LinearBVH bvh;
  bvh.SetData(boxes);
  bvh.Construct();

  VISKORES_TEST_ASSERT(bvh.GetNumberOfAABBs() == 1,
                       "Building a BVH must not duplicate caller-owned AABBs");
  VISKORES_TEST_ASSERT(boxes.xmins.GetNumberOfValues() == 1,
                       "Building a BVH must preserve input array lengths");
  VISKORES_TEST_ASSERT(boxes.xmins.ReadPortal().Get(0) == 0.0f,
                       "Building a BVH must preserve input values");
}

void TestMultiBoxBuildPreservesInputOrder()
{
  AABBs boxes = MakeAABBs(8);
  LinearBVH bvh;
  bvh.SetData(boxes);
  bvh.Construct();

  VISKORES_TEST_ASSERT(bvh.GetNumberOfAABBs() == 8,
                       "BVH leaf count must match input primitive count");
  VISKORES_TEST_ASSERT(boxes.xmins.GetNumberOfValues() == 8,
                       "Building a BVH must preserve input array lengths");
  const auto mins = boxes.xmins.ReadPortal();
  for (viskores::Id i = 0; i < mins.GetNumberOfValues(); ++i)
  {
    VISKORES_TEST_ASSERT(mins.Get(i) == static_cast<viskores::Float32>(i),
                         "BVH construction must not reorder caller-owned AABBs");
  }
}

void TestEmptyBuild()
{
  AABBs boxes = MakeAABBs(0);
  LinearBVH bvh;
  bvh.SetData(boxes);
  bvh.Construct();
  VISKORES_TEST_ASSERT(bvh.GetIsConstructed(), "Empty BVH must be constructed");
  VISKORES_TEST_ASSERT(bvh.GetNumberOfAABBs() == 0, "Empty BVH must have no AABBs");
  VISKORES_TEST_ASSERT(bvh.FlatBVH.GetNumberOfValues() == 0,
                       "Empty BVH must have no inner-node storage");
}

void TestBuildLifecycle()
{
  AABBs first = MakeAABBs(2);
  LinearBVH bvh;
  bvh.SetData(first);
  bvh.Construct();
  bvh.Construct();
  VISKORES_TEST_ASSERT(bvh.GetIsConstructed(), "Repeated Construct must keep BVH constructed");
  VISKORES_TEST_ASSERT(bvh.GetNumberOfAABBs() == 2,
                       "Repeated Construct must preserve the input primitive count");

  AABBs second = MakeAABBs(3);
  bvh.SetData(second);
  VISKORES_TEST_ASSERT(!bvh.GetIsConstructed(), "SetData must invalidate the previous tree");
  bvh.Construct();
  VISKORES_TEST_ASSERT(bvh.GetIsConstructed(), "Construct after SetData must rebuild the tree");
  VISKORES_TEST_ASSERT(bvh.GetNumberOfAABBs() == 3,
                       "Rebuilt BVH must report the new input primitive count");
}

void TestMalformedBoxes()
{
  AABBs boxes = MakeAABBs(2);
  boxes.zmaxs.Allocate(1);
  ExpectBadValue(
    [&boxes]()
    {
      LinearBVH bvh;
      bvh.SetData(boxes);
      bvh.Construct();
    },
    "BVH must reject mismatched AABB component lengths");

  boxes = MakeAABBs(1);
  boxes.xmins.WritePortal().Set(0, 2.0f);
  ExpectBadValue(
    [&boxes]()
    {
      LinearBVH bvh;
      bvh.SetData(boxes);
      bvh.Construct();
    },
    "BVH must reject inverted AABB bounds");

  boxes = MakeAABBs(1);
  boxes.ymaxs.WritePortal().Set(0, viskores::Infinity32());
  ExpectBadValue(
    [&boxes]()
    {
      LinearBVH bvh;
      bvh.SetData(boxes);
      bvh.Construct();
    },
    "BVH must reject infinite AABB bounds");
}

class CountingIntersector : public viskores::rendering::raytracing::ShapeIntersector
{
public:
  void IntersectRays(viskores::rendering::raytracing::Ray<viskores::Float32>&,
                     bool = false) override
  {
  }
  void IntersectRays(viskores::rendering::raytracing::Ray<viskores::Float64>&,
                     bool = false) override
  {
  }
  void IntersectionData(viskores::rendering::raytracing::Ray<viskores::Float32>&,
                        const viskores::cont::Field,
                        const viskores::cont::ArrayHandle<viskores::Range>& = {}) override
  {
  }
  void IntersectionData(viskores::rendering::raytracing::Ray<viskores::Float64>&,
                        const viskores::cont::Field,
                        const viskores::cont::ArrayHandle<viskores::Range>& = {}) override
  {
  }
  viskores::Id GetNumberOfShapes() const override { return 3; }
};

void TestRayTracerClearResetsShapeCount()
{
  viskores::rendering::raytracing::RayTracer tracer;
  tracer.AddShapeIntersector(std::make_shared<CountingIntersector>());
  VISKORES_TEST_ASSERT(tracer.GetNumberOfShapes() == 3, "Shape count must include intersectors");
  tracer.Clear();
  VISKORES_TEST_ASSERT(tracer.GetNumberOfShapes() == 0, "Clear must reset shape count");
}

void TestChannelBufferRejectsInvalidSizes()
{
  ExpectBadValue(
    []() { viskores::rendering::raytracing::ChannelBuffer<viskores::Float32> buffer(0, 4); },
    "ChannelBuffer must reject zero channels");

  viskores::rendering::raytracing::ChannelBuffer<viskores::Float32> buffer(4, 1);
  ExpectBadValue([&buffer]() { buffer.Resize(std::numeric_limits<viskores::Id>::max()); },
                 "ChannelBuffer must reject overflowing allocation length");
  VISKORES_TEST_ASSERT(buffer.GetSize() == 1,
                       "Rejected ChannelBuffer resize must preserve its previous size");
}

void TestWatertightFloat64SharedEdge()
{
  using Precision = viskores::Float64;
  const viskores::Vec<Precision, 3> a(0.0, 0.0, 0.0);
  const viskores::Vec<Precision, 3> b(1.0, 0.0, 0.0);
  const viskores::Vec<Precision, 3> c(0.0, 1.0, 0.0);
  const viskores::Vec<Precision, 3> direction(0.0, 0.0, -1.0);
  const viskores::Vec<Precision, 3> origin(0.5, 0.5, 1.0);
  Precision distance = -1.0;
  Precision u = 0.0;
  Precision v = 0.0;

  viskores::rendering::raytracing::WaterTight{}.IntersectTri(
    a, b, c, direction, distance, u, v, origin);

  VISKORES_TEST_ASSERT(test_equal(distance, Precision(1.0)),
                       "Watertight Float64 intersection must include triangle edges");
}

void RunTests()
{
  TestSingletonBuildPreservesInput();
  TestMultiBoxBuildPreservesInputOrder();
  TestEmptyBuild();
  TestBuildLifecycle();
  TestMalformedBoxes();
  TestRayTracerClearResetsShapeCount();
  TestChannelBufferRejectsInvalidSizes();
  TestWatertightFloat64SharedEdge();
}

} // namespace

int UnitTestRayTracingBVH(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
