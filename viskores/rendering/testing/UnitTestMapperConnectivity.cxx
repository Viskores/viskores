//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/testing/MakeTestDataSet.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Actor.h>
#include <viskores/rendering/Canvas.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperConnectivity.h>
#include <viskores/rendering/Scene.h>
#include <viskores/rendering/View3D.h>
#include <viskores/rendering/raytracing/ConnectivityTracer.h>
#include <viskores/rendering/raytracing/Logger.h>
#include <viskores/rendering/testing/RenderTest.h>

namespace
{

void RenderTests()
{
  viskores::cont::testing::MakeTestDataSet maker;

  viskores::rendering::testing::RenderTestOptions testOptions;
  testOptions.Mapper = viskores::rendering::testing::MapperType::Connectivity;
  testOptions.AllowAnyDevice = false;
  testOptions.ColorTable = viskores::cont::ColorTable::Preset::Inferno;

  viskores::rendering::testing::RenderTest(
    maker.Make3DRegularDataSet0(), "pointvar", "rendering/connectivity/regular3D.png", testOptions);
  viskores::rendering::testing::RenderTest(maker.Make3DRectilinearDataSet0(),
                                           "pointvar",
                                           "rendering/connectivity/rectilinear3D.png",
                                           testOptions);
  viskores::rendering::testing::RenderTest(maker.Make3DExplicitDataSetZoo(),
                                           "pointvar",
                                           "rendering/connectivity/explicit3D.png",
                                           testOptions);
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

void TestConnectivityMapperReuseAcrossDataSets()
{
  // Reusing one mapper must replace its previous dataset and leave canvas buffers valid.
  viskores::cont::testing::MakeTestDataSet maker;
  const auto firstData = maker.Make3DRegularDataSet0();
  const auto secondData = maker.Make3DExplicitDataSetZoo();
  const viskores::cont::ColorTable colorTable(viskores::cont::ColorTable::Preset::Inferno);
  viskores::rendering::Actor firstActor(firstData, "pointvar", colorTable);
  viskores::rendering::Actor secondActor(secondData, "pointvar", colorTable);

  viskores::rendering::CanvasRayTracer canvas(24, 24);
  canvas.Clear();
  viskores::rendering::MapperConnectivity mapper;
  mapper.SetSampleDistance(0.1f);

  viskores::rendering::Camera camera;
  camera.ResetToBounds(firstActor.GetSpatialBounds());
  firstActor.Render(mapper, canvas, camera);

  canvas.Clear();
  camera.ResetToBounds(secondActor.GetSpatialBounds());
  secondActor.Render(mapper, canvas, camera);

  VISKORES_TEST_ASSERT(canvas.GetColorBuffer().GetNumberOfValues() == 24 * 24,
                       "Reused connectivity mapper must retain valid canvas buffers");
}

void TestConnectivityDataReplacementAndValidation()
{
  // Exercise mode changes on one tracer, then verify malformed inputs are rejected.
  viskores::cont::testing::MakeTestDataSet maker;
  const auto data = maker.Make3DRegularDataSet0();
  auto coords = data.GetCoordinateSystem();
  auto cellSet = data.GetCellSet();
  auto cellField = data.GetField("cellvar");
  const viskores::cont::Field noEmission;

  viskores::rendering::raytracing::ConnectivityTracer tracer;
  tracer.SetVolumeData(data.GetField("pointvar"),
                       data.GetField("pointvar").GetRange().ReadPortal().Get(0),
                       cellSet,
                       coords,
                       data.GetGhostCellField());
  tracer.SetEnergyData(cellField, 1, cellSet, coords, noEmission);
  tracer.SetVolumeData(data.GetField("pointvar"),
                       data.GetField("pointvar").GetRange().ReadPortal().Get(0),
                       cellSet,
                       coords,
                       data.GetGhostCellField());

  const viskores::Id badLength = cellSet.GetNumberOfCells() + 1;
  viskores::cont::ArrayHandle<viskores::Float32> badValues;
  badValues.Allocate(badLength);
  auto badValuesPortal = badValues.WritePortal();
  for (viskores::Id i = 0; i < badLength; ++i)
    badValuesPortal.Set(i, 1.0f);
  const viskores::cont::Field malformedAbsorption(
    "absorption", viskores::cont::Field::Association::Cells, badValues);
  ExpectBadValue([&]()
                 { tracer.SetEnergyData(malformedAbsorption, 1, cellSet, coords, noEmission); },
                 "Energy setup must reject packed arrays with trailing values");

  tracer.SetEnergyData(cellField, 1, cellSet, coords, noEmission);
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rays.Buffers[0].SetNumChannels(1);
  rays.AddBuffer(2, "path_lengths");
  ExpectBadValue([&]() { tracer.FullTrace(rays); },
                 "Connectivity trace must reject malformed named buffers before dispatch");
}

void RunTests()
{
  RenderTests();
  TestConnectivityMapperReuseAcrossDataSets();
  TestConnectivityDataReplacementAndValidation();
}

} //namespace

int UnitTestMapperConnectivity(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
