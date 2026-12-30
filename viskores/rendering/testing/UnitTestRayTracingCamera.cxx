//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/Matrix.h>
#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/ArrayHandleUniformPointCoordinates.h>
#include <viskores/cont/CoordinateSystem.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>

namespace
{

using Camera = viskores::rendering::raytracing::Camera;
using RayOperations = viskores::rendering::raytracing::RayOperations;
template <typename Precision>
using Ray = viskores::rendering::raytracing::Ray<Precision>;

constexpr viskores::Float32 DISTANCE = 5.0f;

// A 3D camera that looks at the origin, along the z axis.
Camera MakeCamera3D(viskores::Int32 width, viskores::Int32 height)
{
  Camera camera;
  camera.SetWidth(width);
  camera.SetHeight(height);
  camera.SetPosition({ 0.0f, 0.0f, DISTANCE });
  camera.SetLookAt({ 0.0f, 0.0f, 0.0f });
  camera.SetUp({ 0.0f, 1.0f, 0.0f });
  camera.SetFieldOfView(40.0f);
  camera.SetClippingRange(1.0f, 10.0f);
  return camera;
}

Camera MakeCamera2D(viskores::Int32 width, viskores::Int32 height)
{
  viskores::rendering::raytracing::Camera2DStruct view;
  view.Left = 10.0f;
  view.Right = 14.0f;
  view.Bottom = 20.0f;
  view.Top = 23.0f;

  Camera camera;
  camera.SetWidth(width);
  camera.SetHeight(height);
  camera.SetIsOrthogonalProjection(true);
  camera.SetCamera2D(view);
  camera.SetClippingRange(0.1f, 10.0f);
  return camera;
}

// Project a point in world coordinates to the canvas: x and y in pixels, z from 0 to 1.
viskores::Vec3f_32 ProjectToCanvas(const Camera& camera, const viskores::Vec3f_32& point)
{
  const viskores::Vec4f_32 projected = viskores::MatrixMultiply(
    camera.GetViewProjectionMatrix(), viskores::Vec4f_32(point[0], point[1], point[2], 1.0f));
  return { (0.5f * (projected[0] / projected[3]) + 0.5f) * camera.GetWidth(),
           (0.5f * (projected[1] / projected[3]) + 0.5f) * camera.GetHeight(),
           0.5f * (projected[2] / projected[3]) + 0.5f };
}

template <typename Precision>
void CheckRaysThroughPixelCenters(Camera camera, const viskores::Bounds& bounds)
{
  Ray<Precision> rays;
  camera.CreateRays(rays, bounds);
  VISKORES_TEST_ASSERT(rays.NumRays > 0, "Expected rays");

  const auto pixels = rays.PixelIdx.ReadPortal();
  const auto origins = rays.Origin.ReadPortal();
  const auto directions = rays.Dir.ReadPortal();
  for (viskores::Id ray = 0; ray < rays.NumRays; ++ray)
  {
    const viskores::Vec3f_32 position = ProjectToCanvas(
      camera, viskores::Vec3f_32(origins.Get(ray) + Precision(DISTANCE) * directions.Get(ray)));
    const viskores::Id column = pixels.Get(ray) % camera.GetWidth();
    const viskores::Id row = pixels.Get(ray) / camera.GetWidth();
    VISKORES_TEST_ASSERT(
      viskores::Abs(position[0] - (static_cast<viskores::Float32>(column) + 0.5f)) < 0.01f &&
        viskores::Abs(position[1] - (static_cast<viskores::Float32>(row) + 0.5f)) < 0.01f,
      "The ray of pixel (",
      column,
      ", ",
      row,
      ") passes the canvas at (",
      position[0],
      ", ",
      position[1],
      ")");
  }
}

void TestCreateRays()
{
  const viskores::Bounds allPixels;
  CheckRaysThroughPixelCenters<viskores::Float32>(MakeCamera2D(64, 48), allPixels);
  CheckRaysThroughPixelCenters<viskores::Float32>(MakeCamera3D(64, 48), allPixels);
  CheckRaysThroughPixelCenters<viskores::Float64>(MakeCamera3D(64, 48), allPixels);

  // Only the pixels around these bounds get a ray.
  const viskores::Bounds bounds(0.2, 0.6, 0.3, 0.8, -0.1, 0.1);
  CheckRaysThroughPixelCenters<viskores::Float32>(MakeCamera3D(64, 48), bounds);
}

void TestCreateDebugRay()
{
  constexpr viskores::Int32 SIZE = 32;
  Camera camera = MakeCamera3D(SIZE, SIZE);
  viskores::rendering::raytracing::Camera3DStruct view = camera.GetCamera3D();
  view.AspectRatio = 1.0f;
  camera.SetCamera3D(view);
  Ray<viskores::Float32> rays;
  camera.CreateRays(rays, viskores::Bounds{});

  // The rows of a debug ray count from the top, starting at 1.
  const viskores::Id2 pixel(20, 9);
  Ray<viskores::Float32> debugRay;
  camera.CreateDebugRay(viskores::Vec2i_32(20, SIZE - 9), debugRay);
  VISKORES_TEST_ASSERT(debugRay.PixelIdx.ReadPortal().Get(0) == pixel[1] * SIZE + pixel[0]);
  VISKORES_TEST_ASSERT(test_equal(debugRay.Dir.ReadPortal().Get(0),
                                  rays.Dir.ReadPortal().Get(pixel[1] * SIZE + pixel[0])),
                       "The debug ray of a pixel must match its ray");
}

void TestGetPixelData()
{
  constexpr viskores::Int32 SIZE = 32;
  Camera camera = MakeCamera3D(SIZE, SIZE);

  // A flat box from pixel position 18.25 to 25.75 contains the centers of 8 x 8 pixels,
  // but only 7 x 7 of their corners.
  const viskores::Float32 pixelSize =
    2.0f * DISTANCE * viskores::Tan(20.0f * viskores::Pi_180f()) / SIZE;
  const viskores::Float32 lower = (18.25f - 0.5f * SIZE) * pixelSize;
  const viskores::Float32 length = 7.5f * pixelSize;
  const viskores::cont::CoordinateSystem coordinates(
    "coordinates",
    viskores::cont::ArrayHandleUniformPointCoordinates(
      { 2, 2, 1 }, { lower, lower, 0.0f }, { length, length, 1.0f }));

  viskores::Int32 activePixels = 0;
  viskores::Float32 averageDistance = 0.0f;
  camera.GetPixelData(coordinates, activePixels, averageDistance);
  VISKORES_TEST_ASSERT(activePixels == 64, "Expected 64 active pixels, got ", activePixels);
}

// The depth of the canvas at a pixel must limit its ray where the ray reaches that depth.
void TestMapCanvasToRays()
{
  Camera camera = MakeCamera3D(64, 48);
  Ray<viskores::Float32> rays;
  camera.CreateRays(rays, viskores::Bounds{});

  viskores::cont::ArrayHandle<viskores::Float32> depths;
  depths.AllocateAndFill(rays.NumRays, ProjectToCanvas(camera, { 0.0f, 0.0f, 0.0f })[2]);
  RayOperations::MapCanvasToRays(rays, camera, depths);

  const auto directions = rays.Dir.ReadPortal();
  const auto maxDistances = rays.MaxDistance.ReadPortal();
  for (viskores::Id ray = 0; ray < rays.NumRays; ++ray)
  {
    const viskores::Float32 expected = -DISTANCE / directions.Get(ray)[2];
    VISKORES_TEST_ASSERT(test_equal(maxDistances.Get(ray), expected, 0.0001),
                         "Ray ",
                         ray,
                         " ends at ",
                         maxDistances.Get(ray),
                         " instead of ",
                         expected);
  }
}

void RunTests()
{
  TestCreateRays();
  TestCreateDebugRay();
  TestGetPixelData();
  TestMapCanvasToRays();
}

} // namespace

int UnitTestRayTracingCamera(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
