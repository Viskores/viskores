//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include "Benchmarker.h"

#include <viskores/TypeTraits.h>

#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/Initialize.h>
#include <viskores/cont/Timer.h>

#include <viskores/source/Tangle.h>

#include <viskores/rendering/Camera.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperRayTracer.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayTracer.h>
#include <viskores/rendering/raytracing/TriangleExtractor.h>
#include <viskores/rendering/raytracing/TriangleIntersector.h>

#include <sstream>
#include <string>
#include <vector>

namespace
{

// Hold configuration state (e.g. active device)
viskores::cont::InitializeResult Config;

// Create a dataset before timing so dataset generation is excluded from each stage.
viskores::cont::DataSet MakeTangle(viskores::Id dimension)
{
  viskores::source::Tangle maker;
  maker.SetPointDimensions({ dimension, dimension, dimension });
  return maker.Execute();
}

// Measure cell-to-triangle conversion; dataset creation is outside the timed loop.
void BenchTriangleExtraction(::benchmark::State& state)
{
  auto dataset = MakeTangle(state.range(0));
  auto cellset = dataset.GetCellSet();
  viskores::rendering::raytracing::TriangleExtractor extractor;
  viskores::cont::Timer timer{ Config.Device };
  // Google Benchmark sets the iteration count; each loop body execution is one iteration.
  for (auto _ : state)
  {
    (void)_;
    timer.Start();
    extractor.ExtractCells(cellset);
    timer.Stop();
    state.SetIterationTime(timer.GetElapsedTime());
  }
  state.SetItemsProcessed(state.iterations() * extractor.GetNumberOfTriangles());
}

// Extract triangles once, then measure building a fresh intersector and BVH per iteration.
void BenchBVHBuild(::benchmark::State& state)
{
  auto dataset = MakeTangle(state.range(0));
  viskores::cont::CoordinateSystem coords = dataset.GetCoordinateSystem();
  viskores::rendering::raytracing::TriangleExtractor extractor;
  extractor.ExtractCells(dataset.GetCellSet());
  auto triangles = extractor.GetTriangles();
  viskores::cont::Timer timer{ Config.Device };
  // Google Benchmark sets the iteration count; each loop body execution is one iteration.
  for (auto _ : state)
  {
    (void)_;
    viskores::rendering::raytracing::TriangleIntersector intersector;
    timer.Start();
    intersector.SetData(coords, triangles);
    timer.Stop();
    state.SetIterationTime(timer.GetElapsedTime());
  }
  state.SetItemsProcessed(state.iterations() * extractor.GetNumberOfTriangles());
}

// Measure ray creation for the selected image size, excluding camera and canvas setup.
void BenchRayGeneration(::benchmark::State& state)
{
  auto dataset = MakeTangle(state.range(0));
  viskores::cont::CoordinateSystem coords = dataset.GetCoordinateSystem();

  viskores::rendering::Camera camera;
  viskores::Bounds bounds = coords.GetBounds();
  camera.ResetToBounds(bounds);
  viskores::rendering::CanvasRayTracer canvas(state.range(1), state.range(2));
  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(
    viskores::Int32(canvas.GetWidth()), viskores::Int32(canvas.GetHeight()));
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  viskores::cont::Timer timer{ Config.Device };
  // Google Benchmark sets the iteration count; each loop body execution is one iteration.
  for (auto _ : state)
  {
    (void)_;
    timer.Start();
    rayCamera.CreateRays(rays, bounds);
    timer.Stop();
    state.SetIterationTime(timer.GetElapsedTime());
  }
  state.SetItemsProcessed(state.iterations() * rays.NumRays);
}

// Prepare one tracer and intersector, then measure repeated rendering with that state reused.
void BenchReusedTracerRender(::benchmark::State& state)
{
  auto dataset = MakeTangle(state.range(0));
  viskores::cont::CoordinateSystem coords = dataset.GetCoordinateSystem();
  viskores::rendering::Camera camera;
  camera.ResetToBounds(coords.GetBounds());
  viskores::cont::UnknownCellSet cellset = dataset.GetCellSet();
  viskores::rendering::raytracing::TriangleExtractor extractor;
  extractor.ExtractCells(cellset);
  auto intersector = std::make_shared<viskores::rendering::raytracing::TriangleIntersector>();
  intersector->SetData(coords, extractor.GetTriangles());
  viskores::rendering::raytracing::RayTracer tracer;
  tracer.AddShapeIntersector(intersector);
  viskores::rendering::CanvasRayTracer canvas(state.range(1), state.range(2));
  auto rayCamera = camera.CreateRaytracingCamera(viskores::Int32(canvas.GetWidth()),
                                                 viskores::Int32(canvas.GetHeight()));
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(rays, coords.GetBounds());
  rays.Buffers.at(0).InitConst(0.f);
  viskores::cont::Field field = dataset.GetField("tangle");
  viskores::Range range = field.GetRange().ReadPortal().Get(0);
  tracer.SetField(field, range);
  viskores::cont::ArrayHandle<viskores::Vec4ui_8> temp;
  viskores::cont::ColorTable table("cool to warm");
  table.Sample(100, temp);
  viskores::cont::ArrayHandle<viskores::Vec4f_32> colors;
  colors.Allocate(100);
  auto portal = colors.WritePortal();
  auto colorPortal = temp.ReadPortal();
  constexpr viskores::Float32 conversionToFloatSpace = (1.0f / 255.0f);
  for (viskores::Id i = 0; i < 100; ++i)
  {
    auto color = colorPortal.Get(i);
    viskores::Vec4f_32 t(color[0] * conversionToFloatSpace,
                         color[1] * conversionToFloatSpace,
                         color[2] * conversionToFloatSpace,
                         color[3] * conversionToFloatSpace);
    portal.Set(i, t);
  }
  tracer.SetColorMap(colors);
  // Warm up once so the timed loop measures rendering with the existing tracer state.
  tracer.Render(rays);
  viskores::cont::Timer timer{ Config.Device };
  // Google Benchmark sets the iteration count; each loop body execution is one iteration.
  for (auto _ : state)
  {
    (void)_;
    // Refresh per-frame rays and output before timing only the tracer render.
    rayCamera.CreateRays(rays, coords.GetBounds());
    rays.Buffers.at(0).InitConst(0.f);
    timer.Start();
    tracer.Render(rays);
    timer.Stop();
    state.SetIterationTime(timer.GetElapsedTime());
  }
  state.SetItemsProcessed(state.iterations() * rays.NumRays);
}

// Measure a complete mapper frame, including clearing the canvas and preparing ray-tracing data.
void BenchMapperFrame(::benchmark::State& state)
{
  auto dataset = MakeTangle(state.range(0));
  auto cellset = dataset.GetCellSet();
  auto coords = dataset.GetCoordinateSystem();
  auto field = dataset.GetField("tangle");
  auto range = field.GetRange().ReadPortal().Get(0);
  viskores::rendering::Camera camera;
  camera.ResetToBounds(coords.GetBounds());
  viskores::rendering::CanvasRayTracer canvas(state.range(1), state.range(2));
  viskores::rendering::MapperRayTracer mapper;
  mapper.SetCanvas(&canvas);
  mapper.SetShadingOn(true);
  viskores::cont::ColorTable colorTable("cool to warm");
  mapper.SetActiveColorTable(colorTable);
  viskores::cont::Timer timer{ Config.Device };
  // Google Benchmark sets the iteration count; each loop body execution is one iteration.
  for (auto _ : state)
  {
    (void)_;
    timer.Start();
    // A clean canvas is part of rendering a frame, so include its cost.
    canvas.Clear();
    mapper.RenderCells(cellset, coords, field, colorTable, camera, range);
    timer.Stop();
    state.SetIterationTime(timer.GetElapsedTime());
  }
  state.SetItemsProcessed(state.iterations() * cellset.GetNumberOfCells());
}

// Geometry-only stages use the point dimension as their sole parameter.
void ConfigureGeometrySweep(::benchmark::internal::Benchmark* benchmark)
{
  benchmark->Arg(64)->Arg(128);
}

// Rendering stages sweep mesh dimension, canvas width, and canvas height.
void ConfigureImageSweep(::benchmark::internal::Benchmark* benchmark)
{
  benchmark->Args({ 64, 640, 360 })
    ->Args({ 64, 1920, 1080 })
    ->Args({ 128, 640, 360 })
    ->Args({ 128, 1920, 1080 });
}

VISKORES_BENCHMARK_APPLY(BenchTriangleExtraction, ConfigureGeometrySweep);
VISKORES_BENCHMARK_APPLY(BenchBVHBuild, ConfigureGeometrySweep);
VISKORES_BENCHMARK_APPLY(BenchRayGeneration, ConfigureImageSweep);
VISKORES_BENCHMARK_APPLY(BenchReusedTracerRender, ConfigureImageSweep);
VISKORES_BENCHMARK_APPLY(BenchMapperFrame, ConfigureImageSweep);

} // end namespace viskores::benchmarking

int main(int argc, char* argv[])
{
  auto opts = viskores::cont::InitializeOptions::RequireDevice;

  std::vector<char*> args(argv, argv + argc);
  viskores::bench::detail::InitializeArgs(&argc, args, opts);

  // Parse Viskores options:
  Config = viskores::cont::Initialize(argc, args.data(), opts);

  // This occurs when it is help
  if (opts == viskores::cont::InitializeOptions::None)
  {
    std::cout << Config.Usage << std::endl;
  }
  else
  {
    viskores::cont::GetRuntimeDeviceTracker().ForceDevice(Config.Device);
  }

  // handle benchmarking related args and run benchmarks:
  VISKORES_EXECUTE_BENCHMARKS(argc, args.data());
}
