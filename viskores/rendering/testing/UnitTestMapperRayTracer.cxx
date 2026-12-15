//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/testing/MakeTestDataSet.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Actor.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperRayTracer.h>
#include <viskores/rendering/Scene.h>
#include <viskores/rendering/View3D.h>
#include <viskores/rendering/testing/RenderTest.h>

namespace
{

void RenderTests()
{
  viskores::cont::testing::MakeTestDataSet maker;

  viskores::rendering::testing::RenderTestOptions options;
  options.Mapper = viskores::rendering::testing::MapperType::RayTracer;
  options.AllowAnyDevice = false;
  options.ColorTable = viskores::cont::ColorTable::Preset::Inferno;

  viskores::rendering::testing::RenderTest(
    maker.Make3DRegularDataSet0(), "pointvar", "rendering/raytracer/regular3D.png", options);
  viskores::rendering::testing::RenderTest(maker.Make3DRectilinearDataSet0(),
                                           "pointvar",
                                           "rendering/raytracer/rectilinear3D.png",
                                           options);
  viskores::rendering::testing::RenderTest(
    maker.Make3DExplicitDataSet4(), "pointvar", "rendering/raytracer/explicit3D.png", options);

  // The result is blank. I don't think MapperRayTracer is actually supposed to render anything
  // for 0D (vertex) cells, but it shouldn't crash if it receives them
  viskores::rendering::testing::RenderTest(
    maker.Make3DExplicitDataSet7(), "cellvar", "rendering/raytracer/vertex-cells.png", options);

  options.ViewDimension = 2;
  viskores::rendering::testing::RenderTest(
    maker.Make2DUniformDataSet1(), "pointvar", "rendering/raytracer/uniform2D.png", options);
}

void TestMapperReuseAcrossDataSets()
{
  // Render two different datasets through one mapper to catch stale intersectors.
  viskores::cont::testing::MakeTestDataSet maker;
  const auto firstData = maker.Make3DRegularDataSet0();
  const auto secondData = maker.Make3DExplicitDataSet4();
  const viskores::cont::ColorTable colorTable(viskores::cont::ColorTable::Preset::Inferno);
  viskores::rendering::Actor firstActor(firstData, "pointvar", colorTable);
  viskores::rendering::Actor secondActor(secondData, "pointvar", colorTable);

  viskores::rendering::CanvasRayTracer canvas(32, 32);
  canvas.Clear();
  viskores::rendering::MapperRayTracer mapper;
  mapper.SetShadingOn(false);

  viskores::rendering::Camera camera;
  camera.ResetToBounds(firstActor.GetSpatialBounds());
  firstActor.Render(mapper, canvas, camera);

  canvas.Clear();
  camera.ResetToBounds(secondActor.GetSpatialBounds());
  secondActor.Render(mapper, canvas, camera);

  VISKORES_TEST_ASSERT(canvas.GetColorBuffer().GetNumberOfValues() == 32 * 32,
                       "Reused ray-tracer mapper must retain valid canvas buffers");
}

void RunTests()
{
  RenderTests();
  TestMapperReuseAcrossDataSets();
}

} //namespace

int UnitTestMapperRayTracer(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
