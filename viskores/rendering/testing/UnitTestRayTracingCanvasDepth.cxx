//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/Matrix.h>
#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/ColorTable.h>
#include <viskores/cont/DataSetBuilderUniform.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Camera.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperPoint.h>
#include <viskores/rendering/MapperRayTracer.h>
#include <viskores/rendering/MapperWireframer.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>

#include <vector>

namespace
{

constexpr viskores::Int32 WIDTH = 64;
constexpr viskores::Int32 HEIGHT = 48;

// Depth in the canvas, from 0 (near) to 1 (far), of a point in world coordinates.
viskores::Float32 CanvasDepth(const viskores::rendering::raytracing::Camera& camera,
                              const viskores::Vec3f_32& point)
{
  const viskores::Vec4f_32 projected = viskores::MatrixMultiply(
    camera.GetViewProjectionMatrix(), viskores::Vec4f_32(point[0], point[1], point[2], 1.0f));
  return 0.5f * (projected[2] / projected[3]) + 0.5f;
}

// Fill the canvas with the depth of a plane of constant z, and check that the rays end there.
void CheckRaysEndAtPlane(viskores::rendering::raytracing::Camera& camera,
                         const viskores::Vec3f_32& pointOnPlane)
{
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  camera.CreateRays(rays, viskores::Bounds{});
  VISKORES_TEST_ASSERT(rays.NumRays == WIDTH * HEIGHT, "Expected one ray per pixel");

  viskores::cont::ArrayHandle<viskores::Float32> depths;
  depths.AllocateAndFill(WIDTH * HEIGHT, CanvasDepth(camera, pointOnPlane));
  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(rays, camera, depths);

  const auto origins = rays.Origin.ReadPortal();
  const auto directions = rays.Dir.ReadPortal();
  const auto maxDistances = rays.MaxDistance.ReadPortal();
  for (viskores::Id ray = 0; ray < rays.NumRays; ++ray)
  {
    const viskores::Float32 expected =
      (pointOnPlane[2] - origins.Get(ray)[2]) / directions.Get(ray)[2];
    // The tolerance covers the position within a pixel, and that rays end just before the plane.
    VISKORES_TEST_ASSERT(test_equal(maxDistances.Get(ray), expected, 0.005),
                         "Ray ",
                         ray,
                         " must end at the depth in the canvas");
  }
}

// Check that nothing in the canvas ends the rays.
void CheckRaysDoNotEnd(viskores::rendering::raytracing::Camera& camera,
                       const viskores::cont::ArrayHandle<viskores::Float32>& depths)
{
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  camera.CreateRays(rays, viskores::Bounds{});

  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(rays, camera, depths);

  const auto maxDistances = rays.MaxDistance.ReadPortal();
  for (viskores::Id ray = 0; ray < rays.NumRays; ++ray)
  {
    VISKORES_TEST_ASSERT(viskores::IsInf(maxDistances.Get(ray)), "Ray ", ray, " must not end");
  }
}

// The rays of a 2D camera are parallel: each one has its own origin.
// The size is the height of the view in world coordinates.
void Test2D(viskores::Float32 size)
{
  viskores::rendering::raytracing::Camera2DStruct view;
  view.Left = 2.0f * size;
  view.Right = view.Left + size * WIDTH / HEIGHT;
  view.Bottom = 5.0f * size;
  view.Top = view.Bottom + size;

  viskores::rendering::raytracing::Camera camera;
  camera.SetWidth(WIDTH);
  camera.SetHeight(HEIGHT);
  camera.SetIsOrthogonalProjection(true);
  camera.SetCamera2D(view);
  camera.SetClippingRange(0.1f, 10.0f);
  const viskores::Vec3f_32 center(
    0.5f * (view.Left + view.Right), 0.5f * (view.Bottom + view.Top), 0.0f);
  CheckRaysEndAtPlane(camera, center);

  // The rays start at z = -1: what is behind them is also behind the data.
  viskores::cont::ArrayHandle<viskores::Float32> depths;
  depths.AllocateAndFill(WIDTH * HEIGHT,
                         CanvasDepth(camera, center - viskores::Vec3f_32(0.0f, 0.0f, 5.0f)));
  CheckRaysDoNotEnd(camera, depths);

  // An empty canvas must not end the rays, even if the far plane is close to the data. This is
  // the case for small domains.
  viskores::rendering::CanvasRayTracer canvas(WIDTH, HEIGHT);
  canvas.Clear();
  for (viskores::Float32 farPlane : { 0.5f, 1.5f, 10.0f })
  {
    camera.SetClippingRange(0.01f * farPlane, farPlane);
    CheckRaysDoNotEnd(camera, canvas.GetDepthBuffer());

    // wireframes set the depth of empty pixels to exactly 1
    depths.AllocateAndFill(WIDTH * HEIGHT, 1.0f);
    CheckRaysDoNotEnd(camera, depths);
  }
}

// The rays of a 3D camera all start at the position of the camera.
void Test3D()
{
  viskores::rendering::raytracing::Camera camera;
  camera.SetWidth(WIDTH);
  camera.SetHeight(HEIGHT);
  camera.SetPosition({ 1.0f, 2.0f, 5.0f });
  camera.SetLookAt({ 1.0f, 2.0f, 0.0f });
  camera.SetUp({ 0.0f, 1.0f, 0.0f });
  camera.SetFieldOfView(40.0f);
  camera.SetClippingRange(1.0f, 10.0f);

  CheckRaysEndAtPlane(camera, { 1.0f, 2.0f, 0.0f });
}

// Number of pixels in which one color channel is the only one that is set.
viskores::Id CountPixels(const viskores::rendering::Canvas& canvas, viskores::IdComponent channel)
{
  const auto colors = canvas.GetColorBuffer().ReadPortal();
  viskores::Id count = 0;
  for (viskores::Id pixel = 0; pixel < colors.GetNumberOfValues(); ++pixel)
  {
    const viskores::Vec4f_32 color = colors.Get(pixel);
    if (color[channel] > 0.5f && color[(channel + 1) % 3] < 0.4f && color[(channel + 2) % 3] < 0.4f)
    {
      ++count;
    }
  }
  return count;
}

// Draw several plots on the same canvas in 2D.
void TestLayers2D(viskores::Float32 size)
{
  constexpr viskores::IdComponent NUM_POINTS = 5;
  const auto makeGrid = [&](viskores::Float32 origin, viskores::Float32 length)
  {
    viskores::cont::DataSet grid = viskores::cont::DataSetBuilderUniform::Create(
      viskores::Id2(NUM_POINTS),
      viskores::Vec2f(origin * size),
      viskores::Vec2f(length * size / (NUM_POINTS - 1)));
    grid.AddPointField("field", std::vector<viskores::Float32>(NUM_POINTS * NUM_POINTS, 0.5f));
    return grid;
  };
  const viskores::cont::DataSet surface = makeGrid(0.0f, 1.0f);

  viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
  camera.ResetToBounds(surface.GetCoordinateSystem().GetBounds());

  const auto draw = [&](viskores::rendering::Mapper& mapper,
                        viskores::rendering::CanvasRayTracer& canvas,
                        const viskores::cont::DataSet& dataSet,
                        viskores::IdComponent channel)
  {
    viskores::Vec3f_32 color(0.0f);
    color[channel] = 1.0f;
    viskores::cont::ColorTable colorTable(viskores::ColorSpace::RGB);
    colorTable.AddPoint(0.0, color);
    colorTable.AddPoint(1.0, color);
    mapper.SetCanvas(&canvas);
    mapper.SetActiveColorTable(colorTable);
    mapper.RenderCells(dataSet.GetCellSet(),
                       dataSet.GetCoordinateSystem(),
                       dataSet.GetField("field"),
                       colorTable,
                       camera,
                       viskores::Range(0.0, 1.0));
  };

  constexpr viskores::Id CANVAS_SIZE = 200;
  viskores::rendering::MapperPoint points;
  points.UseNodes();
  points.SetRadius(0.02f * size);
  points.SetCompositeBackground(false);
  viskores::rendering::MapperRayTracer rayTracer;
  rayTracer.SetCompositeBackground(false);

  // Two sets of points that do not overlap, then a surface: all points must stay visible.
  {
    viskores::rendering::CanvasRayTracer canvas(CANVAS_SIZE, CANVAS_SIZE);
    canvas.SetBackgroundColor(viskores::rendering::Color(0.0f, 0.0f, 0.0f, 0.0f));
    canvas.Clear();
    const viskores::Float32 clearDepth = canvas.GetDepthBuffer().ReadPortal().Get(0);

    draw(points, canvas, makeGrid(0.05f, 0.8f), 0);
    const viskores::Id numFirst = CountPixels(canvas, 0);
    VISKORES_TEST_ASSERT(numFirst > 0, "Expected visible points");
    const auto colors = canvas.GetColorBuffer().ReadPortal();
    const auto depths = canvas.GetDepthBuffer().ReadPortal();
    for (viskores::Id pixel = 0; pixel < depths.GetNumberOfValues(); ++pixel)
    {
      VISKORES_TEST_ASSERT(colors.Get(pixel)[3] > 0.0f || depths.Get(pixel) == clearDepth,
                           "Rays without a hit must not change the depth");
    }

    draw(points, canvas, makeGrid(0.15f, 0.8f), 1);
    const viskores::Id numSecond = CountPixels(canvas, 1);
    VISKORES_TEST_ASSERT(numSecond > 0, "Expected visible points");

    draw(rayTracer, canvas, surface, 2);
    VISKORES_TEST_ASSERT(CountPixels(canvas, 0) == numFirst, "The surface hides the first points");
    VISKORES_TEST_ASSERT(CountPixels(canvas, 1) == numSecond,
                         "The surface hides the second points");
  }

  // A wireframe must not hide a surface in the pixels between its lines.
  {
    viskores::rendering::CanvasRayTracer canvas(CANVAS_SIZE, CANVAS_SIZE);
    canvas.SetBackgroundColor(viskores::rendering::Color(0.0f, 0.0f, 0.0f, 0.0f));
    canvas.Clear();
    viskores::rendering::MapperWireframer wireframer;
    wireframer.SetShowInternalZones(true);
    wireframer.SetCompositeBackground(false);
    draw(wireframer, canvas, surface, 0);
    draw(rayTracer, canvas, surface, 2);
    VISKORES_TEST_ASSERT(CountPixels(canvas, 2) > CANVAS_SIZE * CANVAS_SIZE * 9 / 10,
                         "The surface is missing");
  }
}

void RunTests()
{
  for (viskores::Float32 size : { 0.1f, 0.15f, 1.0f, 10.0f })
  {
    TestLayers2D(size);
  }
  for (viskores::Float32 size : { 0.1f, 3.0f, 10000.0f })
  {
    Test2D(size);
  }
  Test3D();
}

} // namespace

int UnitTestRayTracingCanvasDepth(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
