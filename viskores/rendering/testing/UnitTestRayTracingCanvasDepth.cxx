//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/Matrix.h>
#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>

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

void RunTests()
{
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
