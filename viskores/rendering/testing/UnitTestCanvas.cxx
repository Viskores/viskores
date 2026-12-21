//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/Transform3D.h>
#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Canvas.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/testing/RenderTest.h>

namespace
{

template <typename Precision>
void DepthTests()
{
  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, -1.f));
  camera.SetClippingRange(0.1f, 10.f);
  viskores::rendering::CanvasRayTracer canvas(1, 1);
  canvas.Clear();

  viskores::rendering::raytracing::Ray<Precision> rays;
  rays.NumRays = 1;
  rays.PixelIdx.AllocateAndFill(1, 0);
  rays.OriginX.AllocateAndFill(1, Precision{ 3 });
  rays.OriginY.AllocateAndFill(1, Precision{ 0 });
  rays.OriginZ.AllocateAndFill(1, Precision{ 0 });
  rays.DirX.AllocateAndFill(1, Precision{ 0 });
  rays.DirY.AllocateAndFill(1, Precision{ 0 });
  rays.DirZ.AllocateAndFill(1, Precision{ -1 });
  rays.Distance.AllocateAndFill(1, Precision{ 4 });
  auto colors = viskores::cont::make_ArrayHandle<Precision>({ 0, 0, 0, 0 });

  const auto clearDepth = canvas.GetDepthBuffer().ReadPortal().Get(0);
  canvas.WriteToCanvas(rays, colors, camera);
  VISKORES_TEST_ASSERT(canvas.GetDistancesToCamera().ReadPortal().Get(0) == viskores::Infinity32(),
                       "A finite miss must leave camera distance at infinity");
  VISKORES_TEST_ASSERT(canvas.GetDepthBuffer().ReadPortal().Get(0) == clearDepth,
                       "A finite miss must leave projected depth untouched");

  colors.WritePortal().Set(0, Precision{ 1 });
  colors.WritePortal().Set(3, Precision{ 1 });
  canvas.WriteToCanvas(rays, colors, camera);
  VISKORES_TEST_ASSERT(test_equal(canvas.GetDistancesToCamera().ReadPortal().Get(0), 5.f),
                       "Depth must measure camera-to-hit distance, not ray parameter");
  const auto hitDepth = canvas.GetDepthBuffer().ReadPortal().Get(0);
  VISKORES_TEST_ASSERT(hitDepth >= 0.f && hitDepth <= 1.f,
                       "Projected canvas depth must remain separate from camera distance");

  // A later missed ray may carry a smaller finite limit than the existing hit.
  colors.WritePortal().Set(0, Precision{ 0 });
  colors.WritePortal().Set(3, Precision{ 0 });
  rays.Distance.AllocateAndFill(1, Precision{ 1 });
  canvas.WriteToCanvas(rays, colors, camera);
  VISKORES_TEST_ASSERT(test_equal(canvas.GetDistancesToCamera().ReadPortal().Get(0), 5.f) &&
                         canvas.GetDepthBuffer().ReadPortal().Get(0) == hitDepth,
                       "A miss must not replace an existing hit");

  colors.WritePortal().Set(3, Precision{ 1 });
  for (Precision invalid :
       { Precision{ -1 }, viskores::Nan<Precision>(), viskores::Infinity<Precision>() })
  {
    rays.Distance.AllocateAndFill(1, invalid);
    canvas.WriteToCanvas(rays, colors, camera);
    VISKORES_TEST_ASSERT(test_equal(canvas.GetDistancesToCamera().ReadPortal().Get(0), 5.f) &&
                           canvas.GetDepthBuffer().ReadPortal().Get(0) == hitDepth,
                         "Invalid ray distances must not change either depth buffer");
  }

  rays.Distance.AllocateAndFill(1, Precision{ 1 });
  canvas.WriteToCanvas(rays, colors, camera, false);
  VISKORES_TEST_ASSERT(test_equal(canvas.GetDistancesToCamera().ReadPortal().Get(0), 5.f) &&
                         canvas.GetDepthBuffer().ReadPortal().Get(0) == hitDepth,
                       "Color-only writes must preserve both depth buffers");
}

template <typename Precision>
void OrthographicTests()
{
  viskores::rendering::Camera camera;
  VISKORES_TEST_ASSERT(camera.GetOrthographicHeight() == 0.f,
                       "Perspective must remain the default");
  camera.SetModeTo2D();
  camera.SetOrthographicHeight(4.f);
  VISKORES_TEST_ASSERT(camera.GetMode() == viskores::rendering::Camera::Mode::ThreeD &&
                         camera.GetOrthographicHeight() == 4.f,
                       "Positive height selects 3D orthographic projection");
  for (float invalid : { -1.f, viskores::Infinity32(), viskores::Nan32() })
  {
    bool rejected = false;
    try
    {
      camera.SetOrthographicHeight(invalid);
    }
    catch (const viskores::cont::ErrorBadValue&)
    {
      rejected = true;
    }
    VISKORES_TEST_ASSERT(rejected && camera.GetOrthographicHeight() == 4.f,
                         "Invalid height must throw without changing the camera");
  }
  camera.SetPosition(viskores::Vec3f_32(3.f, 2.f, 5.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f));
  camera.Pan(0.2f, -0.1f);
  camera.Zoom(1.f);
  camera.SetClippingRange(0.5f, 50.f);
  // Leave aspect implicit to exercise the image width/height fallback.
  auto rayCamera = camera.CreateRaytracingCamera(8, 4);
  viskores::rendering::raytracing::Ray<Precision> rays;
  rayCamera.CreateRays(rays, viskores::Bounds());
  const auto directions = rays.Dir.ReadPortal();
  const auto origins = rays.Origin.ReadPortal();
  const auto projection =
    viskores::MatrixMultiply(camera.CreateProjectionMatrix(8, 4), camera.CreateViewMatrix());
  for (viskores::Id i = 0; i < rays.NumRays; ++i)
  {
    VISKORES_TEST_ASSERT(test_equal(directions.Get(i), directions.Get(0)),
                         "Orthographic rays must be parallel");
    const auto point = origins.Get(i) + Precision{ 2 } * directions.Get(i);
    const auto ndc = viskores::Transform3DPoint(projection, viskores::Vec3f_32(point));
    VISKORES_TEST_ASSERT(test_equal(ndc[0], -1.f + 2.f * (i % 8) / 8.f) &&
                           test_equal(ndc[1], -1.f + 2.f * (i / 8) / 4.f),
                         "Orthographic rays must agree with pan/zoom projection");
    VISKORES_TEST_ASSERT(test_equal(rays.MinDistance.ReadPortal().Get(i), 0.5f) &&
                           test_equal(rays.MaxDistance.ReadPortal().Get(i), 50.f),
                         "Orthographic ray limits must match clipping planes");
  }
  camera.SetOrthographicHeight(0.f);
  VISKORES_TEST_ASSERT(camera.GetOrthographicHeight() == 0.f &&
                         camera.CreateProjectionMatrix(8, 4)(3, 3) == 0.f,
                       "Zero height restores perspective projection");
}

void RenderTests()
{
  OrthographicTests<viskores::Float32>();
  OrthographicTests<viskores::Float64>();
  // A 3D camera's clipping planes constrain rays along the view direction,
  // including rays away from the image center.
  viskores::rendering::Camera clippedCamera;
  clippedCamera.SetClippingRange(0.5f, 50.f);
  auto rayCamera = clippedCamera.CreateRaytracingCamera(8, 4);
  viskores::rendering::raytracing::Ray<viskores::Float32> clippedRays;
  rayCamera.CreateRays(clippedRays, viskores::Bounds());
  const auto directions = clippedRays.Dir.ReadPortal();
  const auto minimum = clippedRays.MinDistance.ReadPortal();
  const auto maximum = clippedRays.MaxDistance.ReadPortal();
  for (viskores::Id i = 0; i < clippedRays.NumRays; ++i)
  {
    const float cosine = -directions.Get(i)[2];
    VISKORES_TEST_ASSERT(test_equal(minimum.Get(i) * cosine, 0.5f) &&
                           test_equal(maximum.Get(i) * cosine, 50.f),
                         "Ray limits must agree with the camera's clipping planes");
  }

  DepthTests<viskores::Float32>();
  DepthTests<viskores::Float64>();
  viskores::rendering::Canvas canvas;
  canvas.SetBackgroundColor(viskores::rendering::Color::white);
  canvas.Clear();
  canvas.AddLine(-0.8, 0.8, 0.8, 0.8, 1.0f, viskores::rendering::Color::black);
  canvas.AddLine(0.8, 0.8, 0.8, -0.8, 1.0f, viskores::rendering::Color::black);
  canvas.AddLine(0.8, -0.8, -0.8, -0.8, 1.0f, viskores::rendering::Color::black);
  canvas.AddLine(-0.8, -0.8, -0.8, 0.8, 1.0f, viskores::rendering::Color::black);
  canvas.AddLine(-0.8, -0.8, 0.8, 0.8, 1.0f, viskores::rendering::Color::black);
  canvas.AddLine(-0.8, 0.8, 0.8, -0.8, 1.0f, viskores::rendering::Color::black);
  viskores::Bounds colorBarBounds(-0.8, -0.6, -0.8, 0.8, 0, 0);
  canvas.AddColorBar(colorBarBounds, viskores::cont::ColorTable("inferno"), false);
  canvas.BlendBackground();
  canvas.SaveAs("canvas.pnm");
}

} //namespace

int UnitTestCanvas(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RenderTests, argc, argv);
}
