//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "ANARITestCommon.h"
#include <cmath>
#include <iostream>
#include <vector>
#include <viskores/interop/anari/ANARIMapperTriangles.h>
#include <viskores/interop/anari/ANARIScene.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperRayTracer.h>

namespace
{
// Derived from Ascent cc9980b410af34998379bedc6a7fa11a4fc08533:
// src/tests/vtkh/t_vtk-h_raytracer.cpp, vtkh_raytracer.vtkh_serial_render;
// src/tests/vtkh/t_viskores_test_utils.hpp, CreateTestData/GetBlock and scalar
// field generators. Preserve base_size=32, num_blocks=2, shared x=32 boundary,
// point_data_Float64=|position|+1, and cell_data_Float64=i/Float32(numCells).
// Unused vector fields and ghosts from the source fixture are intentionally
// omitted. Cell values are replicated to each extracted triangle's vertices.
viskores::cont::DataSet MakeDomain(int block)
{
  auto data =
    viskores::cont::DataSetBuilderUniform::Create(viskores::Id3(33, 65, 65),
                                                  viskores::Vec3f_32(float(32 * block), 0.f, 0.f),
                                                  viskores::Vec3f_32(1.f));
  const auto points = data.GetCoordinateSystem().GetDataAsMultiplexer().ReadPortal();
  std::vector<double> pointValues(static_cast<std::size_t>(data.GetNumberOfPoints()));
  for (viskores::Id i = 0; i < data.GetNumberOfPoints(); ++i)
    pointValues[static_cast<std::size_t>(i)] =
      viskores::Magnitude(viskores::Vec3f_64(points.Get(i))) + 1.;
  std::vector<double> cellValues(static_cast<std::size_t>(data.GetNumberOfCells()));
  for (viskores::Id i = 0; i < data.GetNumberOfCells(); ++i)
    cellValues[static_cast<std::size_t>(i)] = float(i) / float(data.GetNumberOfCells());
  data.AddPointField("point_data_Float64", pointValues);
  data.AddCellField("cell_data_Float64", cellValues);
  VISKORES_TEST_ASSERT(data.GetNumberOfPoints() == 33 * 65 * 65 &&
                         data.GetNumberOfCells() == 32 * 64 * 64,
                       "Ascent fixture topology changed");
  VISKORES_TEST_ASSERT(data.GetCoordinateSystem().GetBounds().X.Min == 32 * block,
                       "Ascent fixture origin changed");
  return data;
}

void Save(const std::string& name,
          const std::vector<viskores::Vec4f_32>& colors,
          const std::vector<float>& depths)
{
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> pixels(512 * 512 * 4);
    for (unsigned int y = 0; y < 512; ++y)
      for (unsigned int x = 0; x < 512; ++x)
      {
        const auto i = y * 512 + x, j = ((511 - y) * 512 + x) * 4;
        auto color = colors[i];
        if (depth)
        {
          const float t =
            std::isfinite(depths[i]) ? viskores::Clamp((depths[i] - 60.f) / 130.f, 0.f, 1.f) : 0.f;
          color = std::isfinite(depths[i]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                           : viskores::Vec4f_32(0.04f, 0.06f, 0.09f, 1.f);
        }
        else
          color = color + viskores::Vec4f_32(0.2f, 0.2f, 0.2f, 0.f) * (1.f - color[3]);
        for (int c = 0; c < 3; ++c)
          pixels[j + c] =
            static_cast<unsigned char>(viskores::Clamp(color[c], 0.f, 1.f) * 255.f + 0.5f);
        pixels[j + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/ascent-fixtures/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, pixels, 512, 512) == 0,
                         "Cannot save fixture PNG");
  }
}

void CheckFixture(anari_cpp::Device device, bool cellField)
{
  const viskores::cont::DataSet domains[] = { MakeDomain(0), MakeDomain(1) };
  const std::string field = cellField ? "cell_data_Float64" : "point_data_Float64";
  viskores::Range range;
  for (const auto& data : domains)
    range.Include(data.GetField(field).GetRange().ReadPortal().Get(0));
  viskores::cont::ColorTable table("Cool to Warm");
  table.RescaleToRange(range);
  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_64(-16., -16., -16.));
  camera.ResetToBounds(viskores::Bounds(0., 64., 0., 64., 0., 64.));
  viskores::rendering::CanvasRayTracer canvas(512, 512);
  canvas.Clear();
  viskores::rendering::MapperRayTracer native;
  native.SetCanvas(&canvas);
  native.SetCompositeBackground(false);
  native.SetActiveColorTable(table);
  for (const auto& data : domains)
    native.RenderCells(
      data.GetCellSet(), data.GetCoordinateSystem(), data.GetField(field), table, camera, range);
  std::vector<viskores::Vec4f_32> reference(512 * 512);
  std::vector<float> referenceDepth(reference.size());
  const auto cp = canvas.GetColorBuffer().ReadPortal();
  const auto dp = canvas.GetDistancesToCamera().ReadPortal();
  for (std::size_t i = 0; i < reference.size(); ++i)
  {
    reference[i] = cp.Get(static_cast<viskores::Id>(i));
    referenceDepth[i] = dp.Get(static_cast<viskores::Id>(i));
  }
  viskores::interop::anari::ANARIScene scene(device);
  for (int i = 0; i < 2; ++i)
  {
    const auto& data = domains[i];
    auto& mapper = scene.AddMapper(viskores::interop::anari::ANARIMapperTriangles(
      device,
      { data.GetCellSet(), data.GetCoordinateSystem(), data.GetField(field) },
      "domain" + std::to_string(i),
      table));
    viskores::cont::ArrayHandle<viskores::Vec4ui_8> samples;
    table.Sample(1024, samples);
    auto colors = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC4, 1024);
    auto* output = anari_cpp::map<viskores::Vec4f_32>(device, colors);
    for (int j = 0; j < 1024; ++j)
      output[j] = viskores::Vec4f_32(samples.ReadPortal().Get(j)) / 255.f;
    anari_cpp::unmap(device, colors);
    const float one = 1.f;
    mapper.SetANARIColorMap(colors, anari_cpp::newArray1D(device, &one, 1), true);
    mapper.SetANARIColorMapValueRange(viskores::Vec2f_32(float(range.Min), float(range.Max)));
  }
  auto anariCamera = anari_cpp::newObject<anari_cpp::Camera>(device, "perspective");
  anari_cpp::setParameter(device, anariCamera, "position", camera.GetPosition());
  anari_cpp::setParameter(
    device, anariCamera, "direction", camera.GetLookAt() - camera.GetPosition());
  anari_cpp::setParameter(device, anariCamera, "up", camera.GetViewUp());
  anari_cpp::setParameter(device, anariCamera, "aspect", 1.f);
  anari_cpp::setParameter(
    device, anariCamera, "fovy", camera.GetFieldOfView() * viskores::Pi_180f());
  anari_cpp::setParameter(device, anariCamera, "near", float(camera.GetClippingRange().Min));
  anari_cpp::setParameter(device, anariCamera, "far", float(camera.GetClippingRange().Max));
  anari_cpp::commitParameters(device, anariCamera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(device, renderer, "background", viskores::Vec4f_32(0.f));
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(512, 512));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "world", scene.GetANARIWorld());
  anari_cpp::setAndReleaseParameter(device, frame, "camera", anariCamera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  VISKORES_TEST_ASSERT(color.data && depth.data, "Missing fixture frame");
  const std::vector<viskores::Vec4f_32> actual(color.data, color.data + reference.size());
  const std::vector<float> actualDepth(depth.data, depth.data + reference.size());
  const auto name = cellField ? "cell" : "point";
  Save(std::string(name) + "-native", reference, referenceDepth);
  Save(std::string(name) + "-anari", actual, actualDepth);
  double totalColorError = 0.;
  std::size_t hits = 0;
  for (std::size_t i = 0; i < reference.size(); ++i)
  {
    VISKORES_TEST_ASSERT(std::isfinite(referenceDepth[i]) == std::isfinite(actualDepth[i]),
                         "Ascent fixture hit mask differs at ",
                         i);
    if (std::isfinite(referenceDepth[i]))
    {
      ++hits;
      VISKORES_TEST_ASSERT(test_equal(referenceDepth[i], actualDepth[i], 1.e-4),
                           "Ascent fixture camera distance differs at ",
                           i);
    }
    for (int c = 0; c < 4; ++c)
      totalColorError += std::abs(reference[i][c] - actual[i][c]);
  }
  const auto mean = totalColorError / (reference.size() * 4);
  std::cout << "Ascent fixture " << name << ": hits=" << hits << ", color MAE=" << mean << '\n';
  VISKORES_TEST_ASSERT(hits > 100 && mean < 1.e-5,
                       "Ascent fixture colors differ from native renderer");
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  anari_cpp::release(device, frame);
}

void RunTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Ascent fixture regression targets ANARI-Viskores");
  auto device = loadANARIDevice();
  CheckFixture(device, false);
  CheckFixture(device, true);
  anari_cpp::release(device, device);
}
}

int UnitTestANARIAscentFixtures(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
