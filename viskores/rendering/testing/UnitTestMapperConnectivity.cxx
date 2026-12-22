//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleCartesianProduct.h>
#include <viskores/cont/ArrayHandleSOAStride.h>
#include <viskores/cont/CellSetStructured.h>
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

#include <vector>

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

template <typename T>
void TestAlignedVolumeStorage(T shift)
{
  // Float64 coordinates above 2^24 must not pass through FloatDefault in a
  // Float32 build. Exercise the same geometry through each supported storage.
  viskores::cont::ArrayHandle<viskores::Vec<T, 3>> points;
  points.Allocate(8);
  for (viskores::Id i = 0; i < 8; ++i)
    points.WritePortal().Set(i, { shift + T(i % 2), T((i / 2) % 2), T(i / 4) });
  viskores::cont::ArrayHandleSOAStride<viskores::Vec<T, 3>> soaPoints;
  viskores::cont::ArrayCopy(points, soaPoints);
  const auto x = viskores::cont::make_ArrayHandle<T>({ shift, shift + T(1) });
  const auto yz = viskores::cont::make_ArrayHandle<T>({ T(0), T(1) });
  std::vector<viskores::cont::CoordinateSystem> coordinates{
    { "basic", points },
    { "soa", soaPoints },
    { "rectilinear", viskores::cont::make_ArrayHandleCartesianProduct(x, yz, yz) }
  };
  if (shift == T(0))
    coordinates.emplace_back("uniform", viskores::Id3(2));

  viskores::cont::CellSetStructured<3> cells;
  cells.SetPointDimensions(viskores::Id3(2));
  const auto ghostValues = viskores::cont::make_ArrayHandle<viskores::UInt8>({ 0 });
  const viskores::cont::Field ghosts(
    "ghosts", viskores::cont::Field::Association::Cells, ghostValues);
  const auto colors = viskores::cont::make_ArrayHandle<viskores::Vec4f_32>(
    { { 0.f, 0.f, 1.f, .25f }, { 1.f, 0.f, 0.f, .25f } });
  for (bool pointField : { false, true })
  {
    viskores::cont::ArrayHandle<T> values;
    values.AllocateAndFill(pointField ? 8 : 1, T(1));
    viskores::cont::ArrayHandleSOAStride<T> soaValues;
    viskores::cont::ArrayCopy(values, soaValues);
    const auto association = pointField ? viskores::cont::Field::Association::Points
                                        : viskores::cont::Field::Association::Cells;
    const viskores::cont::Field fields[] = { { "basic", association, values },
                                             { "soa", association, soaValues } };
    for (const auto& coords : coordinates)
      for (const auto& field : fields)
      {
        viskores::rendering::raytracing::ConnectivityTracer tracer;
        tracer.SetVolumeData(field, viskores::Range(0., 1.), cells, coords, ghosts);
        tracer.SetUseRayAlignedSampling(true);
        tracer.SetSampleDistance(.25f);
        tracer.SetColorMap(colors);
        viskores::rendering::raytracing::Ray<T> rays;
        rays.NumRays = 1;
        rays.Origin.Allocate(1);
        rays.Dir.Allocate(1);
        rays.MinDistance.AllocateAndFill(1, T(0));
        rays.MaxDistance.AllocateAndFill(1, T(10));
        rays.Distance.AllocateAndFill(1, T(10));
        rays.Status.AllocateAndFill(1, 0);
        rays.HitIdx.AllocateAndFill(1, -1);
        rays.PixelIdx.AllocateAndFill(1, 0);
        rays.Buffers[0].SetNumChannels(4);
        rays.Buffers[0].Resize(1);
        rays.Origin.WritePortal().Set(0, { shift + T(.5), T(.5), T(4) });
        rays.Dir.WritePortal().Set(0, { T(0), T(0), T(-1) });
        rays.Buffers[0].Buffer.Fill(T(0));
        const auto partials = tracer.PartialTrace(rays);
        viskores::Id hits = 0;
        for (const auto& partial : partials)
          for (viskores::Id i = 0; i < partial.PixelIds.GetNumberOfValues(); ++i)
          {
            if (!viskores::IsFinite(partial.EntryDistances.ReadPortal().Get(i)))
              continue;
            ++hits;
            VISKORES_TEST_ASSERT(partial.EntryDistances.ReadPortal().Get(i) == T(3) &&
                                   partial.Distances.ReadPortal().Get(i) == T(4),
                                 "Storage dispatch changed geometric volume intervals");
            const auto buffer = partial.Buffer.Buffer.ReadPortal();
            // Four samples of opacity 1/4 yield 1 - (3/4)^4, exactly representable.
            for (int c = 0; c < 4; ++c)
              VISKORES_TEST_ASSERT(buffer.Get(4 * i + c) ==
                                     (c == 0 || c == 3 ? T(.68359375) : T(0)),
                                   "Storage dispatch changed integrated volume color");
          }
        VISKORES_TEST_ASSERT(hits == 1, "Expected one owned volume interval");
      }
  }
}

void RunTests()
{
  RenderTests();
  TestConnectivityMapperReuseAcrossDataSets();
  TestConnectivityDataReplacementAndValidation();
  TestAlignedVolumeStorage<viskores::Float32>(0.f);
  TestAlignedVolumeStorage<viskores::Float64>(16777216.);
}

} //namespace

int UnitTestMapperConnectivity(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
