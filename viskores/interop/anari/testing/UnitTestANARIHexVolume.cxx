//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#include "ANARITestCommon.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
constexpr unsigned int Width = 96, Height = 72;
constexpr float Step = .125f, CameraX = .23f, CameraY = .27f, ViewHeight = 3.f;
double MaxColorError = 0., MaxDepthError = 0., MaxAnalyticColorError = 0.,
       MaxAnalyticDepthError = 0.;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};
struct Mesh
{
  std::vector<viskores::Vec3f_32> Points;
  std::vector<viskores::UInt32> Indices, Starts;
  std::vector<viskores::UInt8> Types;
  std::vector<float> Values, CellValues;
};
Mesh Cube(float lower = -1.f, float upper = 1.f)
{
  Mesh mesh;
  mesh.Points.clear();
  for (int z = 0; z < 2; ++z)
    for (int y = 0; y < 2; ++y)
      for (int x = 0; x < 2; ++x)
        mesh.Points.emplace_back(x ? 1.f : -1.f, y ? 1.f : -1.f, z ? upper : lower);
  mesh.Indices = { 0, 1, 3, 2, 4, 5, 7, 6 };
  mesh.Starts = { 0 };
  mesh.Types = { 12 };
  mesh.Values.assign(8, .5f);
  mesh.CellValues.assign(1, .5f);
  return mesh;
}
void SetMesh(anari_cpp::Device device,
             anari_cpp::SpatialField field,
             const Mesh& mesh,
             bool cell = false,
             bool both = false)
{
  anari_cpp::setParameterArray1D(
    device, field, "vertex.position", mesh.Points.data(), mesh.Points.size());
  anari_cpp::setParameterArray1D(device, field, "index", mesh.Indices.data(), mesh.Indices.size());
  anari_cpp::setParameterArray1D(
    device, field, "cell.index", mesh.Starts.data(), mesh.Starts.size());
  anari_cpp::setParameterArray1D(device, field, "cell.type", mesh.Types.data(), mesh.Types.size());
  if (cell || both)
    anari_cpp::setParameterArray1D(
      device, field, "cell.data", mesh.CellValues.data(), mesh.CellValues.size());
  else
    anari_cpp::unsetParameter(device, field, "cell.data");
  if (!cell || both)
    anari_cpp::setParameterArray1D(
      device, field, "vertex.data", mesh.Values.data(), mesh.Values.size());
  else
    anari_cpp::unsetParameter(device, field, "vertex.data");
  anari_cpp::commitParameters(device, field);
}
struct Scene
{
  anari_cpp::Device Device;
  anari_cpp::SpatialField Field;
  anari_cpp::Volume Volume;
  anari_cpp::World World;
  anari_cpp::Camera Camera;
  anari_cpp::Frame Frame{};
  Scene(anari_cpp::Device device, bool structured = false)
    : Device(device)
  {
    Field = anari_cpp::newObject<anari_cpp::SpatialField>(
      device, structured ? "structuredRegular" : "unstructured");
    Volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
    anari_cpp::setParameter(device, Volume, "value", Field);
    anari_cpp::setParameter(device, Volume, "color", viskores::Vec3f_32(.8f, .25f, .1f));
    anari_cpp::setParameter(device, Volume, "opacity", .2f);
    anari_cpp::setParameter(device, Volume, "unitDistance", 1.f);
    anari_cpp::setParameter(device, Volume, "viskores.sampleDistance", Step);
    anari_cpp::commitParameters(device, Volume);
    World = anari_cpp::newObject<anari_cpp::World>(device);
    anari_cpp::setParameterArray1D(device, World, "volume", &Volume, 1);
    anari_cpp::commitParameters(device, World);
    Camera = anari_cpp::newObject<anari_cpp::Camera>(device, "orthographic");
    this->camera(false);
    auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
    anari_cpp::setParameter(device, renderer, "background", viskores::Vec4f_32(0.f));
    anari_cpp::commitParameters(device, renderer);
    Frame = anari_cpp::newObject<anari_cpp::Frame>(device);
    anari_cpp::setParameter(device, Frame, "size", viskores::Vec2ui_32(Width, Height));
    anari_cpp::setParameter(device, Frame, "channel.color", ANARI_FLOAT32_VEC4);
    anari_cpp::setParameter(device, Frame, "channel.depth", ANARI_FLOAT32);
    anari_cpp::setParameter(device, Frame, "camera", Camera);
    anari_cpp::setParameter(device, Frame, "world", World);
    anari_cpp::setAndReleaseParameter(device, Frame, "renderer", renderer);
    anari_cpp::commitParameters(device, Frame);
  }
  ~Scene()
  {
    for (auto object : { static_cast<ANARIObject>(Frame),
                         static_cast<ANARIObject>(Camera),
                         static_cast<ANARIObject>(World),
                         static_cast<ANARIObject>(Volume),
                         static_cast<ANARIObject>(Field) })
      anariRelease(Device, object);
  }
  void camera(bool perspective, float z = 3.f, float nearPlane = .01f, float farPlane = 100.f)
  {
    anari_cpp::release(Device, Camera);
    Camera =
      anari_cpp::newObject<anari_cpp::Camera>(Device, perspective ? "perspective" : "orthographic");
    anari_cpp::setParameter(Device, Camera, "position", viskores::Vec3f_32(CameraX, CameraY, z));
    anari_cpp::setParameter(Device, Camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
    anari_cpp::setParameter(Device, Camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
    anari_cpp::setParameter(Device, Camera, "aspect", float(Width) / Height);
    anari_cpp::setParameter(Device, Camera, "height", ViewHeight);
    anari_cpp::setParameter(Device, Camera, "fovy", viskores::Pif() / 3.f);
    anari_cpp::setParameter(Device, Camera, "near", nearPlane);
    anari_cpp::setParameter(Device, Camera, "far", farPlane);
    anari_cpp::commitParameters(Device, Camera);
    if (Frame)
    {
      anari_cpp::setParameter(Device, Frame, "camera", Camera);
      anari_cpp::commitParameters(Device, Frame);
    }
  }
  Image render()
  {
    anari_cpp::render(Device, Frame);
    anari_cpp::wait(Device, Frame);
    const auto color = anari_cpp::map<viskores::Vec4f_32>(Device, Frame, "channel.color");
    const auto depth = anari_cpp::map<float>(Device, Frame, "channel.depth");
    VISKORES_TEST_ASSERT(color.data && depth.data && color.width == Width && depth.height == Height,
                         "Missing hexahedral image");
    Image image{ { color.data, color.data + Width * Height },
                 { depth.data, depth.data + Width * Height } };
    anari_cpp::unmap(Device, Frame, "channel.color");
    anari_cpp::unmap(Device, Frame, "channel.depth");
    return image;
  }
};
void Save(const std::string& name, const Image& image)
{
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> bytes(Width * Height * 4);
    for (unsigned y = 0; y < Height; ++y)
      for (unsigned x = 0; x < Width; ++x)
      {
        const auto i = y * Width + x, out = ((Height - y - 1) * Width + x) * 4;
        auto c = image.Colors[i];
        if (depth)
        {
          const float t = viskores::Clamp(image.Depths[i] / 6.f, 0.f, 1.f);
          c = std::isfinite(image.Depths[i]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                             : viskores::Vec4f_32(.02f, .03f, .05f, 1.f);
        }
        else
        {
          // Float32 ANARI colors are linear. Encode the PNG preview for a
          // normal sRGB display after compositing over a dark viewing backdrop.
          c += viskores::Vec4f_32(.02f, .02f, .02f, 0.f) * (1.f - c[3]);
          for (int k = 0; k < 3; ++k)
            c[k] = c[k] <= .0031308f ? 12.92f * c[k] : 1.055f * std::pow(c[k], 1.f / 2.4f) - .055f;
        }
        for (int k = 0; k < 3; ++k)
          bytes[out + k] =
            static_cast<unsigned char>(255.f * viskores::Clamp(c[k], 0.f, 1.f) + .5f);
        bytes[out + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/hex-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving hexahedral image");
  }
}
void Equal(const Image& a, const Image& b, float tolerance = 2.e-5f)
{
  float error = 0.f;
  std::size_t worst = 0;
  for (std::size_t i = 0; i < a.Depths.size(); ++i)
  {
    VISKORES_TEST_ASSERT(a.Depths[i] == b.Depths[i] ||
                           (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]) &&
                            std::abs(a.Depths[i] - b.Depths[i]) < tolerance),
                         "Hexahedral depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    if (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]))
      MaxDepthError = std::max(MaxDepthError, double(std::abs(a.Depths[i] - b.Depths[i])));
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]),
                           "Nonfinite hex color");
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  MaxColorError = std::max(MaxColorError, double(error));
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Hexahedral color error ",
                       error,
                       " at pixel ",
                       worst,
                       " expected ",
                       a.Colors[worst],
                       " got ",
                       b.Colors[worst]);
}
void Structured(Scene& scene, const Mesh& mesh)
{
  auto data = anari_cpp::newArray3D(scene.Device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(scene.Device, data);
  std::copy(mesh.Values.begin(), mesh.Values.end(), values);
  anari_cpp::unmap(scene.Device, data);
  anari_cpp::setAndReleaseParameter(scene.Device, scene.Field, "data", data);
  anari_cpp::setParameter(scene.Device, scene.Field, "origin", viskores::Vec3f_32(-1.f));
  anari_cpp::setParameter(scene.Device, scene.Field, "spacing", viskores::Vec3f_32(2.f));
  anari_cpp::commitParameters(scene.Device, scene.Field);
}
Mesh Tapered()
{
  auto mesh = Cube();
  for (auto& point : mesh.Points)
    if (point[2] > 0.f)
    {
      point[0] *= .5f;
      point[1] *= .75f;
    }
  return mesh;
}
void SetRamp(Scene& scene)
{
  std::vector<viskores::Vec3f_32> colors;
  for (int i = 0; i < 256; ++i)
    colors.emplace_back(float(i) / 255.f, 1.f - float(i) / 255.f, .2f);
  anari_cpp::setParameterArray1D(scene.Device, scene.Volume, "color", colors.data(), colors.size());
  anari_cpp::setParameter(scene.Device, scene.Volume, "valueRange", viskores::Vec2f_32(0.f, 1.f));
  anari_cpp::commitParameters(scene.Device, scene.Volume);
}
// Independent vertical-ray oracle: the tapered cell has half-widths
// hx(z)=.75-.25z, hy(z)=.875-.125z, and z in [-1,1]. This also exercises a
// non-affine trilinear map while keeping its six boundary quads exactly planar.
void Analytic(const Image& image,
              bool tapered = false,
              bool q1 = false,
              float z = 3.f,
              float nearPlane = .01f,
              float farPlane = 100.f,
              bool transparent = false)
{
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const double dx = (2. * x / Width - 1.) * ViewHeight * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * ViewHeight / 2.;
      const double px = CameraX + dx, py = CameraY + dy;
      if (std::abs(px) >= .99 || std::abs(py) >= .99)
        continue;
      const double top =
        tapered ? std::min({ 1., 3. - 4. * std::abs(px), 7. - 8. * std::abs(py) }) : 1.;
      const double entry = std::max(double(nearPlane), double(z) - top);
      const double exit = std::min(double(farPlane), double(z) + 1.);
      if (exit - entry < 1.e-4)
        continue;
      const double phase = entry / Step;
      if (tapered && entry != nearPlane && std::abs(phase - std::round(phase)) < 1.e-4)
        continue;
      const int begin = int(std::ceil(phase)), end = int(std::ceil(exit / Step));
      const double alpha = transparent ? 0. : 1. - std::pow(.8, Step);
      viskores::Vec4f_64 expected(0.);
      bool nearBin = false;
      for (int sample = begin; sample < end; ++sample)
      {
        viskores::Vec3f_64 color(.8, .25, .1);
        if (q1)
        {
          const double pz = z - sample * Step, w = (pz + 1.) * .5;
          const double hx = tapered ? 1. - .5 * w : 1.;
          const double hy = tapered ? 1. - .25 * w : 1.;
          const double u = (px / hx + 1.) * .5, v = (py / hy + 1.) * .5;
          const double index = u * v * w * 255.;
          nearBin = nearBin || std::abs(index - std::round(index)) < 2.e-4;
          const double red = std::clamp(int(index), 0, 255) / 255.;
          color = { red, 1. - red, .2 };
        }
        const double weight = alpha * (1. - expected[3]);
        for (int c = 0; c < 3; ++c)
          expected[c] += color[c] * weight;
        expected[3] += weight;
      }
      if (q1 && nearBin)
        continue;
      const auto i = y * Width + x;
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      VISKORES_TEST_ASSERT(
        std::abs(image.Depths[i] - depth) < 3.e-5,
        "Hex geometric entry depth differs from analytic ray/plane intersection at ",
        i);
      VISKORES_TEST_ASSERT(
        test_equal(image.Colors[i], viskores::Vec4f_32(expected), 3.e-5f),
        "Hex trilinear interpolation/absorption differs from analytic result at ",
        i,
        " expected ",
        expected,
        " got ",
        image.Colors[i]);
      MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, std::abs(image.Depths[i] - depth));
      for (int c = 0; c < 4; ++c)
        MaxAnalyticColorError =
          std::max(MaxAnalyticColorError, std::abs(double(image.Colors[i][c]) - expected[c]));
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 500, "Analytic hex oracle must cover many interior rays");
  std::cout << "Analytic hex tapered=" << tapered << " q1=" << q1 << ": " << checked << " rays\n";
}
void CheckInvalidAndUpdates(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto valid = Cube();
  SetMesh(device, scene.Field, valid);
  const auto baseline = scene.render();
  auto invalid = [&](const Mesh& mesh)
  {
    SetMesh(device, scene.Field, mesh);
    const auto image = scene.render();
    bool ok = true;
    anari_cpp::getProperty(device, scene.Field, "valid", ok);
    VISKORES_TEST_ASSERT(!ok, "Malformed/unsupported hex field must be invalid");
    for (std::size_t i = 0; i < image.Depths.size(); ++i)
      VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() && image.Colors[i][3] == 0.f,
                           "Invalid hex must clear stale color/depth");
    SetMesh(device, scene.Field, valid);
    Equal(baseline, scene.render());
  };
  auto bad = valid;
  bad.Points[7][2] = -2.f;
  invalid(bad); // Folded top/side faces.
  bad = valid;
  bad.Points[7] = { 0.f, 0.f, 0.f };
  invalid(bad); // Folded/concave cell.
  bad = valid;
  bad.Points[7] = bad.Points[0];
  invalid(bad);
  bad = valid;
  std::swap(bad.Indices[1], bad.Indices[2]);
  invalid(bad); // Crossed face.
  bad = valid;
  bad.Indices.pop_back();
  invalid(bad);
  bad = valid;
  bad.Indices[0] = 99;
  invalid(bad);
  bad = valid;
  bad.Starts[0] = 1;
  invalid(bad);
  bad = valid;
  bad.Types[0] = 15;
  invalid(bad);
  bad = valid;
  bad.Types.push_back(10);
  bad.Starts.push_back(0);
  invalid(bad);
  bad = valid;
  bad.Values.pop_back();
  invalid(bad);
  bad = valid;
  bad.Points[0][0] = std::numeric_limits<float>::quiet_NaN();
  invalid(bad);
  bad = valid;
  bad.Values[0] = std::numeric_limits<float>::infinity();
  invalid(bad);
  // Live scalar and coordinate array notifications must rebuild the field/tracer.
  auto positions = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 8);
  auto* p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  std::copy(valid.Points.begin(), valid.Points.end(), p);
  anari_cpp::unmap(device, positions);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", positions);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(baseline, scene.render());
  p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  for (int i = 0; i < 8; ++i)
    p[i][0] += .25f;
  anari_cpp::unmap(device, positions);
  for (auto& point : valid.Points)
    point[0] += .25f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, positions);
  auto values = anari_cpp::newArray1D(device, ANARI_FLOAT32, 8);
  auto* v = anari_cpp::map<float>(device, values);
  std::fill(v, v + 8, 0.f);
  anari_cpp::unmap(device, values);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", values);
  anari_cpp::commitParameters(device, scene.Field);
  SetRamp(scene);
  SetRamp(reference);
  scene.render();
  v = anari_cpp::map<float>(device, values);
  v[7] = 1.f;
  anari_cpp::unmap(device, values);
  valid.Values.assign(8, 0.f);
  valid.Values[7] = 1.f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, values);
  SetMesh(device, scene.Field, Tapered());
  scene.render();
  // Change both topology size and cell shape, then restore the original hex.
  Mesh tetra;
  tetra.Points = { { 0.f, 0.f, 0.f }, { 1.f, 0.f, 0.f }, { 0.f, 1.f, 0.f }, { 0.f, 0.f, 1.f } };
  tetra.Indices = { 0, 1, 2, 3 };
  tetra.Starts = { 0 };
  tetra.Types = { 10 };
  tetra.Values.assign(4, .5f);
  tetra.CellValues = { .5f };
  SetMesh(device, scene.Field, tetra);
  SetMesh(device, reference.Field, tetra);
  Equal(reference.render(), scene.render());
  SetMesh(device, scene.Field, Cube());
  SetMesh(device, reference.Field, Cube());
  Equal(reference.render(), scene.render());
}
void CheckConnected(anari_cpp::Device device)
{
  Scene joined(device), front(device), back(device);
  auto mesh = Cube(-1.f, 0.f), upper = Cube(0.f, 1.f);
  mesh.Points.insert(mesh.Points.end(), upper.Points.begin() + 4, upper.Points.end());
  mesh.Indices.insert(mesh.Indices.end(), { 4, 5, 7, 6, 8, 9, 11, 10 });
  mesh.Starts = { 0, 8 };
  mesh.Types = { 12, 12 };
  mesh.Values.assign(12, .5f);
  mesh.CellValues = { 0.f, 1.f };
  SetMesh(device, joined.Field, mesh, true);
  auto low = Cube(-1.f, 0.f), high = Cube(0.f, 1.f);
  low.CellValues = { 0.f };
  high.CellValues = { 1.f };
  SetMesh(device, back.Field, low, true);
  SetMesh(device, front.Field, high, true);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { joined.Volume, front.Volume, back.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 2);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume volumes[] = { back.Volume, front.Volume };
  anari_cpp::setParameterArray1D(device, front.World, "volume", volumes, 2);
  anari_cpp::commitParameters(device, front.World);
  const auto actual = joined.render();
  Equal(front.render(), actual);
  Save("connected-cell-fields", actual);
  const auto center = (Height / 2) * Width + Width / 2;
  const float a = .2f;
  VISKORES_TEST_ASSERT(test_equal(actual.Colors[center],
                                  viskores::Vec4f_32(a, 0.f, a * (1.f - a), 1.f - .8f * .8f),
                                  3.e-5f),
                       "Shared face must not duplicate or lose a cell sample");
  // Reverse global point IDs and cell enumeration, retaining each cell's vertex order.
  std::reverse(mesh.Points.begin(), mesh.Points.end());
  for (auto& index : mesh.Indices)
    index = 11 - index;
  std::rotate(mesh.Indices.begin(), mesh.Indices.begin() + 8, mesh.Indices.end());
  std::reverse(mesh.CellValues.begin(), mesh.CellValues.end());
  SetMesh(device, joined.Field, mesh, true);
  Equal(actual, joined.render());
}
void CheckTransforms(anari_cpp::Device device)
{
  Scene instanced(device), baked(device);
  auto mesh = Tapered();
  mesh.Values.assign(8, 0.f);
  mesh.Values[7] = 1.f;
  SetMesh(device, instanced.Field, mesh);
  SetRamp(instanced);
  SetRamp(baked);
  // Negative quarter-turn, nonuniform scaling, and translation; all dyadic so
  // the baked planar-face reference has exactly representable coordinates.
  const float matrix[] = { 0.f, -.75f, 0.f, 0.f, 1.25f, 0.f, 0.f,   0.f,
                           0.f, 0.f,   .5f, 0.f, .125f, 0.f, .125f, 1.f };
  auto group = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, group, "volume", &instanced.Volume, 1);
  anari_cpp::commitParameters(device, group);
  auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
  anari_cpp::setAndReleaseParameter(device, instance, "group", group);
  anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
  anari_cpp::commitParameters(device, instance);
  anari_cpp::unsetParameter(device, instanced.World, "volume");
  anari_cpp::setParameterArray1D(device, instanced.World, "instance", &instance, 1);
  anari_cpp::commitParameters(device, instanced.World);
  anari_cpp::release(device, instance);
  for (auto& p : mesh.Points)
    p = { 1.25f * p[1] + .125f, -.75f * p[0], .5f * p[2] + .125f };
  SetMesh(device, baked.Field, mesh);
  for (bool perspective : { false, true })
  {
    instanced.camera(perspective);
    baked.camera(perspective);
    const auto actual = instanced.render();
    Equal(baked.render(), actual);
    Save(perspective ? "transformed-perspective" : "transformed-orthographic", actual);
  }
}
void CheckScalarFormats(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Cube();
  mesh.Values.assign(8, .8f);
  SetMesh(device, scene.Field, mesh);
  SetMesh(device, reference.Field, mesh);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { scene.Volume, reference.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::commitParameters(device, volume);
  }
  const auto expected = reference.render();
  for (ANARIDataType type : { ANARI_FLOAT64, ANARI_UFIXED8, ANARI_FIXED16, ANARI_UFIXED16 })
  {
    auto data = anari_cpp::newArray1D(device, type, 8);
    void* raw = anariMapArray(device, data);
    for (int i = 0; i < 8; ++i)
    {
      if (type == ANARI_FLOAT64)
        static_cast<double*>(raw)[i] = .8;
      if (type == ANARI_UFIXED8)
        static_cast<unsigned char*>(raw)[i] = 204;
      if (type == ANARI_FIXED16)
        static_cast<short*>(raw)[i] = 26214;
      if (type == ANARI_UFIXED16)
        static_cast<unsigned short*>(raw)[i] = 52428;
    }
    anariUnmapArray(device, data);
    anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
    anari_cpp::commitParameters(device, scene.Field);
    Equal(expected, scene.render());
    anari_cpp::release(device, data);
  }
  // Array unmap must propagate data changes through the field and volume.
  auto data = anari_cpp::newArray1D(device, ANARI_FLOAT32, 8);
  auto* value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 8, .8f);
  anari_cpp::unmap(device, data);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(expected, scene.render());
  value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 8, .1f);
  anari_cpp::unmap(device, data);
  mesh.Values.assign(8, .1f);
  SetMesh(device, reference.Field, mesh);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, data);
}

void CheckDisconnected(anari_cpp::Device device)
{
  Scene merged(device), front(device), back(device), middle(device);
  auto a = Cube(.5f, 1.f), b = Cube(-1.f, -.5f), c = Cube(-.25f, .25f);
  a.Values.assign(8, 1.f);
  b.Values.assign(8, 0.f);
  c.Values.assign(8, .5f);
  Mesh both = a;
  both.Points.insert(both.Points.end(), b.Points.begin(), b.Points.end());
  both.Values.insert(both.Values.end(), b.Values.begin(), b.Values.end());
  for (auto index : b.Indices)
    both.Indices.push_back(index + 8);
  for (auto start : b.Starts)
    both.Starts.push_back(start + 8);
  both.Types.insert(both.Types.end(), b.Types.begin(), b.Types.end());
  SetMesh(device, merged.Field, both);
  SetMesh(device, front.Field, a);
  SetMesh(device, back.Field, b);
  SetMesh(device, middle.Field, c);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { merged.Volume, front.Volume, back.Volume, middle.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume separate[] = { front.Volume, middle.Volume, back.Volume };
  anari_cpp::setParameterArray1D(device, front.World, "volume", separate, 3);
  anari_cpp::commitParameters(device, front.World);
  const auto reference = front.render();
  const anari_cpp::Volume combined[] = { merged.Volume, middle.Volume };
  anari_cpp::setParameterArray1D(device, merged.World, "volume", combined, 2);
  anari_cpp::commitParameters(device, merged.World);
  const auto actual = merged.render();
  Equal(reference, actual);
  const float alpha = 1.f - std::pow(.8f, .5f);
  const viskores::Vec4f_32 expected(
    alpha, alpha * (1.f - alpha), alpha * (1.f - alpha) * (1.f - alpha), 1.f - std::pow(.8f, 1.5f));
  for (std::size_t i = 0; i < actual.Depths.size(); ++i)
    if (std::isfinite(actual.Depths[i]))
      VISKORES_TEST_ASSERT(
        test_equal(actual.Colors[i], expected, 2.e-5f),
        "Constant layered fields must match analytic color without transfer-bin speckles");
  Save("disconnected-interleaved", actual);
  const anari_cpp::Volume reversed[] = { middle.Volume, merged.Volume };
  anari_cpp::setParameterArray1D(device, merged.World, "volume", reversed, 2);
  anari_cpp::commitParameters(device, merged.World);
  Equal(reference, merged.render());
}

void CheckOpaque(anari_cpp::Device device)
{
  Scene scene(device);
  SetMesh(device, scene.Field, Cube());
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  const viskores::Vec3f_32 points[] = {
    { -10.f, -10.f, .25f }, { 10.f, -10.f, .25f }, { 10.f, 10.f, .25f }, { -10.f, 10.f, .25f }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", points, 4);
  anari_cpp::setParameterArray1D(device, geometry, "primitive.index", indices, 2);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.2f, .3f, .8f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  anari_cpp::setParameterArray1D(device, scene.World, "surface", &surface, 1);
  anari_cpp::commitParameters(device, scene.World);
  anari_cpp::release(device, surface);
  const auto mixed = scene.render();
  Save("hex-opaque-clipping", mixed);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto base = scene.render();
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const float px = CameraX + (2.f * x / Width - 1.f) * ViewHeight * float(Width) / Height / 2.f;
      const float py = CameraY + (2.f * y / Height - 1.f) * ViewHeight / 2.f;
      if (std::abs(px) >= .99f || std::abs(py) >= .99f)
        continue;
      const float entry = 2.f;
      const int count = std::max(0, 22 - int(std::ceil(entry / Step))); // global opaque hit at 2.75
      const float alpha = 1.f - std::pow(.8f, count * Step);
      const auto i = y * Width + x;
      const auto expected = viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha) +
        base.Colors[i] * (1.f - alpha);
      VISKORES_TEST_ASSERT(
        test_equal(expected, mixed.Colors[i], 3.e-5f) && mixed.Depths[i] == base.Depths[i],
        "Opaque surface must clip volume samples while preserving nearest entry depth");
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 50, "Mixed scene must exercise clipped volume intervals");
}


void CheckSharedBoundary(anari_cpp::Device device)
{
  Scene left(device), right(device);
  auto a = Cube(), b = Cube();
  for (auto& point : a.Points)
    if (point[0] > 0.f)
      point[0] = CameraX;
  for (auto& point : b.Points)
    if (point[0] < 0.f)
      point[0] = CameraX;
  a.CellValues = { 0.f };
  b.CellValues = { 1.f };
  SetMesh(device, left.Field, a, true);
  SetMesh(device, right.Field, b, true);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { left.Volume, right.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 2);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume objects[] = { left.Volume, right.Volume };
  anari_cpp::setParameterArray1D(device, left.World, "volume", objects, 2);
  anari_cpp::commitParameters(device, left.World);
  const auto actual = left.render();
  const auto center = (Height / 2) * Width + Width / 2;
  const float alpha = 1.f - .8f * .8f;
  VISKORES_TEST_ASSERT(
    test_equal(actual.Colors[center], viskores::Vec4f_32(alpha, 0.f, 0.f, alpha), 3.e-5f) &&
      std::abs(actual.Depths[center] - 2.f) < 3.e-5f,
    "A coplanar shared hex face must have one geometric owner, independent of object order");
  Save("shared-face-ownership", actual);
  const anari_cpp::Volume reversed[] = { right.Volume, left.Volume };
  anari_cpp::setParameterArray1D(device, left.World, "volume", reversed, 2);
  anari_cpp::commitParameters(device, left.World);
  Equal(actual, left.render());
}

void RunTests()
{
  requireViskoresTestDevice();
  auto device = loadANARIDevice();
  {
    Scene hex(device), regular(device, true);
    auto mesh = Cube();
    SetMesh(device, hex.Field, mesh);
    Structured(regular, mesh);
    Analytic(hex.render());
    SetMesh(device, hex.Field, mesh, true);
    Analytic(hex.render());
    mesh.Values.assign(8, 0.f);
    mesh.Values[7] = 1.f;
    SetMesh(device, hex.Field, mesh);
    Structured(regular, mesh);
    SetRamp(hex);
    SetRamp(regular);
    for (float spacing : { Step, 0.f })
      for (bool perspective : { false, true })
      {
        for (auto volume : { hex.Volume, regular.Volume })
        {
          anari_cpp::setParameter(device, volume, "viskores.sampleDistance", spacing);
          anari_cpp::commitParameters(device, volume);
        }
        hex.camera(perspective);
        regular.camera(perspective);
        const auto actual = hex.render(), reference = regular.render();
        Equal(reference, actual);
        const std::string name = std::string(spacing > 0.f ? "explicit" : "automatic") +
          (perspective ? "-perspective" : "-orthographic");
        Save(name + "-q1-hex", actual);
        Save(name + "-q1-structured", reference);
        if (!perspective && spacing > 0.f)
          Analytic(actual, false, true);
      }
  }
  {
    Scene hex(device);
    auto mesh = Tapered();
    SetMesh(device, hex.Field, mesh);
    const auto constant = hex.render();
    Analytic(constant, true);
    Save("tapered-constant", constant);
    SetMesh(device, hex.Field, mesh, true);
    Analytic(hex.render(), true);
    // Vertex values override conflicting cell values.
    mesh.Values.assign(8, 0.f);
    mesh.Values[7] = 1.f;
    mesh.CellValues = { 1.f };
    SetMesh(device, hex.Field, mesh, false, true);
    SetRamp(hex);
    const auto q1 = hex.render();
    Analytic(q1, true, true);
    Save("tapered-q1-orthographic", q1);
    hex.camera(true);
    Save("tapered-q1-perspective", hex.render());
    SetMesh(device, hex.Field, Tapered());
    anari_cpp::setParameter(device, hex.Volume, "color", viskores::Vec3f_32(.8f, .25f, .1f));
    anari_cpp::commitParameters(device, hex.Volume);
    hex.camera(false, 3.f, 2.5f, 3.5f);
    const auto clipped = hex.render();
    Analytic(clipped, true, false, 3.f, 2.5f, 3.5f);
    Save("tapered-clipped", clipped);
    hex.camera(false, 0.f);
    const auto inside = hex.render();
    Analytic(inside, true, false, 0.f);
    Save("tapered-camera-inside", inside);
    anari_cpp::setParameter(device, hex.Volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, hex.Volume);
    const auto transparent = hex.render();
    Analytic(transparent, true, false, 0.f, .01f, 100.f, true);
    Save("tapered-zero-opacity", transparent);
  }
  CheckSharedBoundary(device);
  CheckConnected(device);
  CheckTransforms(device);
  CheckInvalidAndUpdates(device);
  CheckDisconnected(device);
  CheckOpaque(device);
  CheckScalarFormats(device);
  const auto metricsPath =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/hex-volume/metrics.txt");
  std::ofstream metrics(metricsPath);
  metrics << "maxReferenceRGBA " << MaxColorError << "\nmaxReferenceDepth " << MaxDepthError
          << "\nmaxAnalyticRGBA " << MaxAnalyticColorError << "\nmaxAnalyticDepth "
          << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Failed saving hex regression metrics");
  std::cout << "Hex reference errors: RGBA=" << MaxColorError << " depth=" << MaxDepthError
            << "; analytic RGBA=" << MaxAnalyticColorError << " depth=" << MaxAnalyticDepthError
            << '\n';
  anari_cpp::release(device, device);
}
}
int UnitTestANARIHexVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
