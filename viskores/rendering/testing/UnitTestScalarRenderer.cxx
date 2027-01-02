//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/DataSetBuilderExplicit.h>
#include <viskores/cont/ErrorBadValue.h>
#include <viskores/io/VTKDataSetWriter.h>
#include <viskores/rendering/ScalarRenderer.h>
#include <viskores/rendering/raytracing/Logger.h>
#include <viskores/rendering/raytracing/ScalarRenderer.h>
#include <viskores/rendering/testing/RenderTest.h>

#include <algorithm>
#include <iterator>
#include <string>

namespace
{

void RenderTests()
{
  viskores::cont::testing::MakeTestDataSet maker;
  viskores::cont::DataSet dataset = maker.Make3DRegularDataSet0();
  viskores::Bounds bounds = dataset.GetCoordinateSystem().GetBounds();

  viskores::rendering::Camera camera;
  camera.ResetToBounds(bounds);
  camera.Azimuth(-40.f);
  camera.Elevation(15.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataset);

  viskores::rendering::ScalarRenderer::Result res = renderer.Render(camera);
  viskores::cont::DataSet result = res.ToDataSet();
  viskores::io::VTKDataSetWriter writer("scalar.vtk");
  writer.WriteDataSet(result);
}

viskores::cont::DataSet MakeTriangleDataSet()
{
  // The triangle lies in the xy plane and faces the camera, which is on the
  // positive z axis. It is deliberately large enough to contain the center
  // ray without placing the intersection near an edge.
  const std::vector<viskores::Vec3f_32> coordinates = { { -2.f, -2.f, 0.f },
                                                        { 2.f, -2.f, 0.f },
                                                        { 0.f, 2.f, 0.f } };
  const std::vector<viskores::Id> connectivity = { 0, 1, 2 };

  viskores::cont::DataSetBuilderExplicit builder;
  viskores::cont::DataSet dataSet =
    builder.Create(coordinates, viskores::CellShapeTagTriangle{}, 3, connectivity, "coordinates");
  dataSet.AddPointField("scalar", std::vector<viskores::Float32>{ 1.f, 1.f, 1.f });
  return dataSet;
}

viskores::Float32 RenderCenterShading(viskores::cont::DataSet& dataSet,
                                      const viskores::rendering::Camera& camera,
                                      bool setLightPosition,
                                      const viskores::Vec3f_32& lightPosition)
{
  // A 2x2 image has a ray at (1, 1) that passes through the camera's look-at
  // point. Sampling that ray gives an analytically predictable intersection
  // at the origin for the triangle used by this test.
  constexpr viskores::Int32 width = 2;
  constexpr viskores::Int32 height = 2;
  constexpr viskores::Id centerPixel = 3;

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(width);
  renderer.SetHeight(height);
  if (setLightPosition)
    renderer.SetLightPosition(lightPosition);

  const viskores::rendering::ScalarRenderer::Result result = renderer.Render(camera);
  for (std::size_t index = 0; index < result.ScalarNames.size(); ++index)
  {
    if (result.ScalarNames[index] == "shading")
      return result.Scalars[index].ReadPortal().Get(centerPixel);
  }

  throw viskores::cont::ErrorBadValue("ScalarRenderer did not produce a shading field");
}

void ScalarRendererLightPositionTests()
{
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  // With no explicit light, ScalarRenderer should use the camera position.
  // A light explicitly placed at the camera must therefore produce the same
  // shading. Both cases illuminate the front-facing triangle fully.
  const viskores::Float32 defaultShading =
    RenderCenterShading(dataSet, camera, false, viskores::Vec3f_32{});
  const viskores::Float32 cameraLightShading =
    RenderCenterShading(dataSet, camera, true, camera.GetPosition());
  VISKORES_TEST_ASSERT(test_equal(defaultShading, cameraLightShading),
                       "The default light position should be the camera position");
  VISKORES_TEST_ASSERT(test_equal(defaultShading, 1.f),
                       "A front light should fully illuminate the triangle");

  // A light directly behind the triangle contributes neither diffuse nor
  // specular illumination. The remaining value is the renderer's 0.5 ambient
  // term. This assertion verifies that SetLightPosition affects rendering, not
  // just the value returned by GetLightPosition.
  const viskores::Float32 rearLightShading =
    RenderCenterShading(dataSet, camera, true, viskores::Vec3f_32(0.f, 0.f, -3.f));
  VISKORES_TEST_ASSERT(test_equal(rearLightShading, 0.5f),
                       "A rear light should leave only ambient illumination");
}

void ScalarRendererWholeDataSetFieldTests()
{
  // A scalar field of the whole data set, e.g., the time, has no values at the surface:
  // the renderer skips it instead of failing.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();
  dataSet.AddField(
    viskores::cont::Field("time",
                          viskores::cont::Field::Association::WholeDataSet,
                          viskores::cont::make_ArrayHandle<viskores::Float32>({ 1.5f })));

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(2);
  renderer.SetHeight(2);

  const viskores::rendering::ScalarRenderer::Result result = renderer.Render(camera);
  const auto& names = result.ScalarNames;
  VISKORES_TEST_ASSERT(std::find(names.begin(), names.end(), "scalar") != names.end(),
                       "The point field should be rendered");
  VISKORES_TEST_ASSERT(std::find(names.begin(), names.end(), "time") == names.end(),
                       "A field of the whole data set should not be rendered");
}

void ScalarRendererInputWithoutTrianglesTests()
{
  // A new input without triangles does not render the triangles of an earlier input.
  viskores::cont::DataSet triangles = MakeTriangleDataSet();

  const std::vector<viskores::Vec3f_32> coordinates = { { -2.f, -2.f, 0.f },
                                                        { 2.f, -2.f, 0.f },
                                                        { 0.f, 2.f, 0.f } };
  const std::vector<viskores::Id> connectivity = { 0, 1, 2 };
  viskores::cont::DataSetBuilderExplicit builder;
  viskores::cont::DataSet vertices =
    builder.Create(coordinates, viskores::CellShapeTagVertex{}, 1, connectivity, "coordinates");
  vertices.AddPointField("scalar", std::vector<viskores::Float32>{ 1.f, 1.f, 1.f });

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(triangles);
  renderer.SetWidth(2);
  renderer.SetHeight(2);
  renderer.Render(camera);

  renderer.SetInput(vertices);
  viskores::rendering::raytracing::Logger* logger =
    viskores::rendering::raytracing::Logger::GetInstance();
  logger->Clear();
  bool threw = false;
  try
  {
    renderer.Render(camera);
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    threw = true;
  }
  VISKORES_TEST_ASSERT(threw,
                       "An input without triangles should not render the triangles of an "
                       "earlier input");

  const std::string log = logger->GetStream().str();
  const std::string closedEntry = "scalar_render >\n";
  VISKORES_TEST_ASSERT(
    log.size() >= closedEntry.size() &&
      log.compare(log.size() - closedEntry.size(), closedEntry.size(), closedEntry) == 0,
    "A failed render should close its log entry");
}

void ScalarRendererRaysTests()
{
  // Rays that the caller creates from a camera give the same fields and depths as
  // rendering with the camera, but no surface shading, which needs the camera.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  constexpr viskores::Int32 width = 8;
  constexpr viskores::Int32 height = 8;
  // a finite value for rays that miss, so that the images compare equal
  constexpr viskores::Float32 missValue = -1.f;

  viskores::rendering::ScalarRenderer withCamera;
  withCamera.SetInput(dataSet);
  withCamera.SetWidth(width);
  withCamera.SetHeight(height);
  withCamera.SetDefaultValue(missValue);
  const viskores::rendering::ScalarRenderer::Result expected = withCamera.Render(camera);

  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(width, height);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, dataSet.GetCoordinateSystem().GetBounds());
  rays.Buffers.at(0).InitConst(0.f);

  viskores::rendering::ScalarRenderer withRays;
  withRays.SetInput(dataSet);
  withRays.SetWidth(width);
  withRays.SetHeight(height);
  withRays.SetDefaultValue(missValue);
  const viskores::rendering::ScalarRenderer::Result result = withRays.Render(rays);

  VISKORES_TEST_ASSERT(result.Width == width && result.Height == height, "Wrong image size");
  VISKORES_TEST_ASSERT(result.ScalarNames.size() + 1 == expected.ScalarNames.size(),
                       "Rays without a camera should give every field of the camera but the "
                       "shading");
  VISKORES_TEST_ASSERT(test_equal_ArrayHandles(result.Depths, expected.Depths),
                       "Depth results from rendering with explicit rays generated from the camera "
                       "should match the depth results of rendering directly with the camera");

  bool foundScalar = false;
  for (std::size_t index = 0; index < result.ScalarNames.size(); ++index)
  {
    const std::string& name = result.ScalarNames[index];
    VISKORES_TEST_ASSERT(name != "shading", "Rays without a camera should not be shaded");
    foundScalar = foundScalar || name == "scalar";

    const auto match = std::find(expected.ScalarNames.begin(), expected.ScalarNames.end(), name);
    VISKORES_TEST_ASSERT(match != expected.ScalarNames.end(), "Unexpected field ", name);
    const std::size_t expectedIndex =
      static_cast<std::size_t>(std::distance(expected.ScalarNames.begin(), match));
    VISKORES_TEST_ASSERT(
      test_equal_ArrayHandles(result.Scalars[index], expected.Scalars[expectedIndex]),
      "Rays without a camera should give the field ",
      name,
      " of the camera");
  }
  VISKORES_TEST_ASSERT(foundScalar, "The point field should be rendered");
}

template <typename RendererType>
bool GetLightPositionThrows(const RendererType& renderer)
{
  try
  {
    renderer.GetLightPosition();
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    return true;
  }
  return false;
}

void ScalarRendererFailedRenderTests()
{
  // A render that fails its input checks changes neither the camera, which
  // GetLightPosition returns, nor the log.
  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(2, 2);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, MakeTriangleDataSet().GetCoordinateSystem().GetBounds());

  viskores::rendering::raytracing::Logger* logger =
    viskores::rendering::raytracing::Logger::GetInstance();
  logger->Clear();

  // no fields and no intersector
  viskores::rendering::raytracing::ScalarRenderer renderer;
  bool threw = false;
  try
  {
    renderer.Render(rays, -1.f, rayCamera);
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    threw = true;
  }
  VISKORES_TEST_ASSERT(threw, "A render without fields should throw");
  VISKORES_TEST_ASSERT(GetLightPositionThrows(renderer),
                       "A failed render should not set the camera");
  VISKORES_TEST_ASSERT(logger->GetStream().str().empty(),
                       "A failed render should not leave an open log entry");
}

void ScalarRendererLightPositionWithoutCameraTests()
{
  // Without a light position, GetLightPosition returns the position of the camera
  // of the last render, if that render had a camera.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  constexpr viskores::Int32 width = 2;
  constexpr viskores::Int32 height = 2;

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(width);
  renderer.SetHeight(height);
  VISKORES_TEST_ASSERT(GetLightPositionThrows(renderer),
                       "Without a light position, there is no camera before the first render");

  renderer.Render(camera);
  VISKORES_TEST_ASSERT(test_equal(renderer.GetLightPosition(), camera.GetPosition()),
                       "Without a light position, the light should be at the camera");

  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(width, height);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, dataSet.GetCoordinateSystem().GetBounds());
  rays.Buffers.at(0).InitConst(0.f);
  renderer.Render(rays);
  VISKORES_TEST_ASSERT(GetLightPositionThrows(renderer),
                       "A render without a camera should not keep the camera of an earlier one");

  const viskores::Vec3f_32 lightPosition(1.f, 2.f, 3.f);
  renderer.SetLightPosition(lightPosition);
  VISKORES_TEST_ASSERT(test_equal(renderer.GetLightPosition(), lightPosition),
                       "A light position should not need a camera");
}

void ScalarRendererRenderAgainTests()
{
  // Rendering again with the same renderer gives the same fields, each field once.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(2);
  renderer.SetHeight(2);
  // a finite value for rays that miss, so that the images compare equal
  renderer.SetDefaultValue(-1.f);

  const viskores::rendering::ScalarRenderer::Result first = renderer.Render(camera);
  const viskores::rendering::ScalarRenderer::Result second = renderer.Render(camera);

  VISKORES_TEST_ASSERT(second.ScalarNames == first.ScalarNames,
                       "Rendering again with the same renderer should give the same fields");
  VISKORES_TEST_ASSERT(second.Scalars.size() == first.Scalars.size(),
                       "Rendering again with the same renderer should give the same images");
  for (std::size_t index = 0; index < first.Scalars.size(); ++index)
  {
    VISKORES_TEST_ASSERT(test_equal_ArrayHandles(second.Scalars[index], first.Scalars[index]),
                         "Rendering again with the same renderer should give the same field ",
                         first.ScalarNames[index]);
  }
}

void ScalarRendererRenderRaysAgainTests()
{
  // Rendering the same rays again gives the same fields, each field once, and the rays
  // keep only the buffers that the caller created.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  constexpr viskores::Int32 width = 2;
  constexpr viskores::Int32 height = 2;

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(width);
  renderer.SetHeight(height);
  // a finite value for rays that miss, so that the images compare equal
  renderer.SetDefaultValue(-1.f);

  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(width, height);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, dataSet.GetCoordinateSystem().GetBounds());
  rays.Buffers.at(0).InitConst(0.f);
  const std::size_t numCallerBuffers = rays.Buffers.size();

  const viskores::rendering::ScalarRenderer::Result first = renderer.Render(rays);
  VISKORES_TEST_ASSERT(rays.Buffers.size() == numCallerBuffers,
                       "A render should not leave its buffers in the rays of the caller");
  const viskores::rendering::ScalarRenderer::Result second = renderer.Render(rays);

  VISKORES_TEST_ASSERT(first.ScalarNames == std::vector<std::string>{ "scalar" },
                       "Rendering rays should give each field once");
  VISKORES_TEST_ASSERT(second.ScalarNames == first.ScalarNames,
                       "Rendering the same rays again should give the same fields");
  VISKORES_TEST_ASSERT(second.Scalars.size() == first.Scalars.size(),
                       "Rendering the same rays again should give the same images");
  for (std::size_t index = 0; index < first.Scalars.size(); ++index)
  {
    VISKORES_TEST_ASSERT(test_equal_ArrayHandles(second.Scalars[index], first.Scalars[index]),
                         "Rendering the same rays again should give the same field ",
                         first.ScalarNames[index]);
  }
  VISKORES_TEST_ASSERT(test_equal_ArrayHandles(second.Depths, first.Depths),
                       "Rendering the same rays again should give the same depths");
}

void ScalarRendererRaysOutsideImageTests()
{
  // Rays with pixels outside the image of the renderer are an error, instead of a write
  // past the end of the image.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(2);
  renderer.SetHeight(2);

  // rays for a larger image than the one of the renderer
  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(4, 4);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, dataSet.GetCoordinateSystem().GetBounds());
  rays.Buffers.at(0).InitConst(0.f);

  bool threw = false;
  try
  {
    renderer.Render(rays);
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    threw = true;
  }
  VISKORES_TEST_ASSERT(threw, "Rays with pixels outside the image of the renderer should throw");
}

void ScalarRendererFieldNamedDefaultTests()
{
  // A field named "default", like the unused buffer of the rays, is rendered too.
  viskores::cont::DataSet dataSet = MakeTriangleDataSet();
  dataSet.AddPointField("default", std::vector<viskores::Float32>{ 2.f, 2.f, 2.f });

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 3.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
  camera.SetClippingRange(0.1f, 10.f);

  viskores::rendering::ScalarRenderer renderer;
  renderer.SetInput(dataSet);
  renderer.SetWidth(2);
  renderer.SetHeight(2);

  const viskores::rendering::ScalarRenderer::Result result = renderer.Render(camera);
  const auto& names = result.ScalarNames;
  VISKORES_TEST_ASSERT(std::count(names.begin(), names.end(), "default") == 1,
                       "A field named default should be rendered once");
}

void RunTests()
{
  RenderTests();
  ScalarRendererLightPositionTests();
  ScalarRendererWholeDataSetFieldTests();
  ScalarRendererInputWithoutTrianglesTests();
  ScalarRendererRaysTests();
  ScalarRendererFailedRenderTests();
  ScalarRendererLightPositionWithoutCameraTests();
  ScalarRendererRenderAgainTests();
  ScalarRendererRenderRaysAgainTests();
  ScalarRendererRaysOutsideImageTests();
  ScalarRendererFieldNamedDefaultTests();
}

} //namespace

int UnitTestScalarRenderer(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
