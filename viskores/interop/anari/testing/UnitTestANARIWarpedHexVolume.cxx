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
#include <viskores/cont/ArrayHandleCounting.h>
#include <viskores/cont/Invoker.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/rendering/internal/Hexahedron.h>
#include <viskores/worklet/WorkletMapField.h>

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
  std::size_t hits = 0;
  for (float depth : image.Depths)
    hits += std::isfinite(depth) ? 1 : 0;
  VISKORES_TEST_ASSERT(hits > 0, "Expected visible warped geometry in image ", name);
  for (const auto& color : image.Colors)
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(color[c]), "Nonfinite warped image color");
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
      "interop/anari/warped-hex-volume/" + name + (depth ? "-depth.png" : "-color.png"));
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
namespace hex = viskores::rendering::internal::hex;
struct CheckGeometry : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(_1, _2);
  VISKORES_EXEC void operator()(int permutation, viskores::UInt8& passed) const
  {
    const hex::Patch base{ { 0., 0., 0. }, { 1., 0., 0. }, { 1., 1., 1. }, { 0., 1., 0. } };
    hex::Patch patch;
    for (int i = 0; i < 4; ++i)
      patch[i] = base[(permutation % 4 + i * (permutation < 4 ? 1 : 3)) % 4];
    double distances[2];
    bool ok = true;
    int hits = hex::Intersections(patch, { 0., 0., -.16 }, { 1., 1., 1. }, distances);
    if (hits == 2 && distances[1] < distances[0])
    {
      const double swap = distances[0];
      distances[0] = distances[1];
      distances[1] = swap;
    }
    ok = ok && hits == 2 && viskores::Abs(distances[0] - .2) < 1.e-12 &&
      viskores::Abs(distances[1] - .8) < 1.e-12;
    hits = hex::Intersections(patch, { 0., 0., -.25 }, { 1., 1., 1. }, distances);
    ok = ok && hits == 1 && viskores::Abs(distances[0] - .5) < 1.e-12;
    const viskores::Vec3f_64 location(.5, .5, .25), below(0., 0., -1.), above(0., 0., 1.);
    ok = ok && hex::Owns(patch, location, { 1., 1., 1. }, below) &&
      !hex::Owns(patch, location, { 1., 1., 1. }, above);
    ok = ok && !hex::Owns(patch, location, { 1., -1., 0. }, below) &&
      hex::Owns(patch, location, { 1., -1., 0. }, above);
    ok = ok && hex::Owns(patch, location, { 1., 0., .5 }, below) &&
      !hex::Owns(patch, location, { 1., 0., .5 }, above);
    const hex::Patch flat{ { 0., 0., 0. }, { 1., 0., 0. }, { 1., 1., 0. }, { 0., 1., 0. } };
    ok = ok && hex::Intersections(flat, { .25, .75, 0. }, { 1., 0., 0. }, distances) == 0;
    hits = hex::Intersections(flat, { 0., .5, 1. }, { 0., 0., -1. }, distances);
    ok = ok && hits == 1 && viskores::Abs(distances[0] - 1.) < 1.e-12;
    viskores::Vec<viskores::Vec3f_64, 8> points;
    const int order[8] = { 0, 1, 3, 2, 4, 5, 7, 6 };
    for (int v = 0; v < 8; ++v)
    {
      const double x = 2. * double(order[v] & 1) - 1., y = 2. * double((order[v] >> 1) & 1) - 1.,
                   z = 2. * double((order[v] >> 2) & 1) - 1.;
      points[v] = { x + .125 * y * z, y + .125 * x * z, z + .25 * x * y };
    }
    for (int i = 0; i < 7; ++i)
    {
      const viskores::Vec3f_64 expected(.07 + .13 * i, .81 - .09 * i, .18 + .08 * i);
      viskores::Vec3f_64 world, j[3], actual;
      hex::Evaluate(points, expected, world, j);
      world += points[0];
      ok = ok && hex::Coordinates(points, world, actual) &&
        viskores::Magnitude(actual - expected) < 1.e-12;
    }
    passed = ok ? 1 : 0;
  }
};
Mesh Saddle(float lower = -1.f, float upper = 1.f, float warp = .5f)
{
  auto mesh = Cube(lower, upper);
  for (auto& p : mesh.Points)
    p[2] += warp * p[0] * p[1];
  return mesh;
}
Mesh Coupled()
{
  auto mesh = Cube();
  for (auto& p : mesh.Points)
  {
    const auto q = p;
    p = { q[0] + .125f * q[1] * q[2], q[1] + .125f * q[0] * q[2], q[2] + .25f * q[0] * q[1] };
  }
  mesh.Values.assign(8, 0.f);
  mesh.Values[7] = 1.f;
  return mesh;
}
void Aim(Scene& scene,
         const viskores::Vec3f_32& position,
         const viskores::Vec3f_32& direction,
         const viskores::Vec3f_32& up,
         float nearPlane = .01f,
         float farPlane = 100.f)
{
  anari_cpp::setParameter(scene.Device, scene.Camera, "position", position);
  anari_cpp::setParameter(scene.Device, scene.Camera, "direction", direction);
  anari_cpp::setParameter(scene.Device, scene.Camera, "up", up);
  anari_cpp::setParameter(scene.Device, scene.Camera, "near", nearPlane);
  anari_cpp::setParameter(scene.Device, scene.Camera, "far", farPlane);
  anari_cpp::commitParameters(scene.Device, scene.Camera);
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
Image AnalyticSaddle(const Image& actual,
                     float warp = .5f,
                     bool varying = false,
                     float cameraZ = 3.f,
                     float nearPlane = .01f,
                     float farPlane = 100.f,
                     bool transparent = false,
                     const Image* opaque = nullptr)
{
  Image reference;
  reference.Colors.assign(Width * Height, viskores::Vec4f_32(0.f));
  reference.Depths.assign(Width * Height, viskores::Infinity32());
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto i = y * Width + x;
      const double dx = (2. * x / Width - 1.) * ViewHeight * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * ViewHeight / 2.;
      const double px = CameraX + dx, py = CameraY + dy;
      if (std::abs(px) >= 1. || std::abs(py) >= 1.)
      {
        if (!opaque)
          VISKORES_TEST_ASSERT(actual.Depths[i] == viskores::Infinity32(),
                               "Warped hex silhouette mismatch");
        continue;
      }
      const double entry = std::max(double(nearPlane), cameraZ - (1. + warp * px * py));
      const double exit = std::min(double(farPlane), cameraZ - (-1. + warp * px * py));
      if (!(exit > entry))
        continue;
      const int begin = int(std::ceil(entry / Step)), end = int(std::ceil(exit / Step));
      viskores::Vec4f_64 color(0.);
      bool ambiguous = false;
      for (int sample = begin; sample < end; ++sample)
      {
        viskores::Vec3f_64 rgb(.8, .25, .1);
        if (varying)
        {
          const double u = .5 * (px + 1.), v = .5 * (py + 1.);
          const double w = .5 * (cameraZ - sample * Step + 1. - warp * px * py);
          const double bin = 255. * u * v * w;
          ambiguous = ambiguous || std::abs(bin - std::round(bin)) < 2.e-4;
          const double red = std::clamp(int(bin), 0, 255) / 255.;
          rgb = { red, 1. - red, .2 };
        }
        const double weight = (transparent ? 0. : 1. - std::pow(.8, Step)) * (1. - color[3]);
        for (int c = 0; c < 3; ++c)
          color[c] += rgb[c] * weight;
        color[3] += weight;
      }
      if (opaque)
        color += viskores::Vec4f_64(opaque->Colors[i]) * (1. - color[3]);
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      reference.Depths[i] = float(depth);
      reference.Colors[i] = viskores::Vec4f_32(color);
      // Avoid sample-plane/bin rounding ambiguity in the independent oracle.
      const double phase = entry / Step;
      ambiguous = ambiguous || (entry != nearPlane && std::abs(phase - std::round(phase)) < 1.e-4);
      if (ambiguous)
        continue;
      const double depthError = std::abs(actual.Depths[i] - depth);
      VISKORES_TEST_ASSERT(depthError < 3.e-5,
                           "Bilinear entry depth mismatch at ",
                           i,
                           " expected ",
                           depth,
                           " got ",
                           actual.Depths[i]);
      VISKORES_TEST_ASSERT(test_equal(actual.Colors[i], viskores::Vec4f_32(color), 3.e-5f),
                           "Warped absorption/trilinear interpolation mismatch at ",
                           i,
                           " expected ",
                           color,
                           " got ",
                           actual.Colors[i]);
      MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, depthError);
      for (int c = 0; c < 4; ++c)
        MaxAnalyticColorError =
          std::max(MaxAnalyticColorError, std::abs(double(actual.Colors[i][c]) - color[c]));
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 500,
                       "Independent warped-cell oracle must cover many interior rays");
  std::cout << "Analytic saddle warp=" << warp << " varying=" << varying << ": " << checked
            << " rays\n";
  return reference;
}
void CheckTwoRoots(anari_cpp::Device device)
{
  Scene scene(device);
  auto mesh = Cube(-1.f, 0.f);
  for (auto& p : mesh.Points)
  {
    p[0] = .5f * (p[0] + 1.f);
    p[1] = .5f * (p[1] + 1.f);
    p[2] += p[0] * p[1];
  }
  SetMesh(device, scene.Field, mesh);
  for (float nearPlane : { .01f, 1.f })
    for (float farPlane : { .8f, 100.f })
    {
      if (nearPlane >= farPlane)
        continue;
      Aim(scene, { 0.f, 0.f, -.16f }, { 1.f, 1.f, 1.f }, { 0.f, 0.f, 1.f }, nearPlane, farPlane);
      const auto image = scene.render();
      const auto center = (Height / 2) * Width + Width / 2;
      const double disc = std::sqrt(1. + 4. * double(-.16f));
      const double first = .5 * (1. - disc) * std::sqrt(3.),
                   second = .5 * (1. + disc) * std::sqrt(3.);
      const double end = std::min(double(farPlane), std::sqrt(3.));
      const double entry = nearPlane < first ? nearPlane : std::max(double(nearPlane), second);
      int count = 0;
      for (int sample = int(std::ceil(double(nearPlane) / Step)); sample * Step < end; ++sample)
      {
        const double t = sample * Step;
        if (t < first || t >= second)
          ++count;
      }
      const float alpha = 1.f - std::pow(.8f, float(count) * Step);
      VISKORES_TEST_ASSERT(
        test_equal(image.Colors[center],
                   viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha),
                   3.e-5f) &&
          std::abs(image.Depths[center] - entry) < 3.e-5,
        "Both isolated roots of the same face must delimit disconnected intervals");
      if (nearPlane < .1f && farPlane > 1.f)
        Save("same-cell-two-intervals", image);
    }
}
Mesh JoinedSaddle()
{
  auto mesh = Saddle(-1.f, 0.f), upper = Saddle(0.f, 1.f);
  mesh.Points.insert(mesh.Points.end(), upper.Points.begin() + 4, upper.Points.end());
  mesh.Indices.insert(mesh.Indices.end(), { 4, 5, 7, 6, 8, 9, 11, 10 });
  mesh.Starts = { 0, 8 };
  mesh.Types = { 12, 12 };
  mesh.Values.assign(12, .5f);
  mesh.CellValues = { 0.f, 1.f };
  return mesh;
}
void CheckSharedFace(anari_cpp::Device device)
{
  Scene joined(device), below(device), above(device);
  auto mesh = JoinedSaddle();
  SetMesh(device, joined.Field, mesh, true);
  auto lower = Saddle(-1.f, 0.f), upper = Saddle(0.f, 1.f);
  lower.CellValues = { 0.f };
  upper.CellValues = { 1.f };
  SetMesh(device, below.Field, lower, true);
  SetMesh(device, above.Field, upper, true);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { joined.Volume, below.Volume, above.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 2);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume objects[] = { below.Volume, above.Volume };
  anari_cpp::setParameterArray1D(device, below.World, "volume", objects, 2);
  anari_cpp::commitParameters(device, below.World);
  for (bool perspective : { false, true })
  {
    joined.camera(perspective, perspective ? 4.f : 3.f);
    below.camera(perspective, perspective ? 4.f : 3.f);
    const auto actual = joined.render();
    Equal(below.render(), actual);
    Save(perspective ? "shared-warped-perspective" : "shared-warped-orthographic", actual);
  }
  joined.camera(false);
  below.camera(false);
  for (auto* scene : { &joined, &below })
    Aim(*scene, { -1.f, .5f, -.25f }, { 1.f, 0.f, .25f }, { 0.f, 1.f, 0.f });
  const auto owned = joined.render();
  Equal(below.render(), owned);
  const auto center = (Height / 2) * Width + Width / 2;
  const float alpha = 1.f - std::pow(.8f, 2.f);
  VISKORES_TEST_ASSERT(
    test_equal(owned.Colors[center], viskores::Vec4f_32(0.f, 0.f, alpha, alpha), 3.e-5f) &&
      std::abs(owned.Depths[center] - .01f) < 3.e-5f,
    "A ruling ray must have one curved-face owner selected by world axes");
  Save("shared-warped-ruling-owner", owned);
  // Reverse cell IDs, global point IDs, and the local parametric x-axis.
  std::reverse(mesh.Points.begin(), mesh.Points.end());
  for (auto& index : mesh.Indices)
    index = 11 - index;
  for (int cell = 0; cell < 2; ++cell)
  {
    const int start = cell * 8;
    std::swap(mesh.Indices[start], mesh.Indices[start + 1]);
    std::swap(mesh.Indices[start + 2], mesh.Indices[start + 3]);
    std::swap(mesh.Indices[start + 4], mesh.Indices[start + 5]);
    std::swap(mesh.Indices[start + 6], mesh.Indices[start + 7]);
  }
  std::rotate(mesh.Indices.begin(), mesh.Indices.begin() + 8, mesh.Indices.end());
  std::reverse(mesh.CellValues.begin(), mesh.CellValues.end());
  SetMesh(device, joined.Field, mesh, true);
  Equal(owned, joined.render());
  const anari_cpp::Volume reverse[] = { above.Volume, below.Volume };
  anari_cpp::setParameterArray1D(device, below.World, "volume", reverse, 2);
  anari_cpp::commitParameters(device, below.World);
  Equal(owned, below.render());
}
void CheckUpdatesAndInvalid(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Saddle();
  SetMesh(device, scene.Field, mesh);
  const auto baseline = scene.render();
  auto array = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 8);
  auto* points = anari_cpp::map<viskores::Vec3f_32>(device, array);
  std::copy(mesh.Points.begin(), mesh.Points.end(), points);
  anari_cpp::unmap(device, array);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", array);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(baseline, scene.render());
  mesh = Saddle(-1.f, 1.f, -.25f);
  points = anari_cpp::map<viskores::Vec3f_32>(device, array);
  std::copy(mesh.Points.begin(), mesh.Points.end(), points);
  anari_cpp::unmap(device, array);
  SetMesh(device, reference.Field, mesh);
  Equal(reference.render(), scene.render());
  points = anari_cpp::map<viskores::Vec3f_32>(device, array);
  points[7] = points[0];
  anari_cpp::unmap(device, array);
  const auto invalid = scene.render();
  bool valid = true;
  anari_cpp::getProperty(device, scene.Field, "valid", valid);
  VISKORES_TEST_ASSERT(!valid, "Collapsed/folded warped input must be rejected");
  for (std::size_t i = 0; i < invalid.Depths.size(); ++i)
    VISKORES_TEST_ASSERT(invalid.Depths[i] == viskores::Infinity32() && invalid.Colors[i][3] == 0.f,
                         "Invalid warped data must clear stale output");
  points = anari_cpp::map<viskores::Vec3f_32>(device, array);
  std::copy(mesh.Points.begin(), mesh.Points.end(), points);
  anari_cpp::unmap(device, array);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, array);
  SetMesh(device, scene.Field, Cube());
  scene.render();
  SetMesh(device, scene.Field, Saddle());
  Equal(baseline, scene.render());
}
void CheckTransforms(anari_cpp::Device device)
{
  Scene instanced(device), baked(device);
  const auto original = Coupled();
  SetMesh(device, instanced.Field, original);
  SetRamp(instanced);
  SetRamp(baked);
  auto group = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, group, "volume", &instanced.Volume, 1);
  anari_cpp::commitParameters(device, group);
  auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
  anari_cpp::setAndReleaseParameter(device, instance, "group", group);
  anari_cpp::unsetParameter(device, instanced.World, "volume");
  anari_cpp::setParameterArray1D(device, instanced.World, "instance", &instance, 1);
  anari_cpp::commitParameters(device, instanced.World);
  for (bool mirror : { false, true })
  {
    const float sx = mirror ? -1.25f : 1.25f;
    const float matrix[] = { 0.f, -.75f, 0.f, 0.f, sx,    0.f, 0.f,   0.f,
                             0.f, 0.f,   .5f, 0.f, .125f, 0.f, .125f, 1.f };
    anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
    anari_cpp::commitParameters(device, instance);
    auto mesh = original;
    for (auto& p : mesh.Points)
      p = { sx * p[1] + .125f, -.75f * p[0], .5f * p[2] + .125f };
    SetMesh(device, baked.Field, mesh);
    for (bool perspective : { false, true })
    {
      instanced.camera(perspective, perspective ? 4.f : 3.f);
      baked.camera(perspective, perspective ? 4.f : 3.f);
      const auto actual = instanced.render();
      Equal(baked.render(), actual);
      Save(std::string(mirror ? "mirrored" : "transformed") +
             (perspective ? "-perspective" : "-orthographic"),
           actual);
    }
  }
  anari_cpp::release(device, instance);
}
void CheckOpaque(anari_cpp::Device device)
{
  Scene scene(device);
  SetMesh(device, scene.Field, Saddle());
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  const viskores::Vec3f_32 points[] = {
    { -10.f, -10.f, 0.f }, { 10.f, -10.f, 0.f }, { 10.f, 10.f, 0.f }, { -10.f, 10.f, 0.f }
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
  const auto actual = scene.render();
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto base = scene.render();
  AnalyticSaddle(actual, .5f, false, 3.f, .01f, 3.f, false, &base);
  Save("warped-opaque-clipping", actual);
}
void RunTests()
{
  requireViskoresTestDevice();
  {
    viskores::cont::Invoker invoke;
    viskores::cont::ArrayHandle<viskores::UInt8> passed;
    invoke(CheckGeometry{}, viskores::cont::ArrayHandleCounting<int>(0, 1, 8), passed);
    const auto portal = passed.ReadPortal();
    for (int i = 0; i < 8; ++i)
      VISKORES_TEST_ASSERT(portal.Get(i) != 0,
                           "Bilinear roots, tangency, ownership, or trilinear inverse predicate "
                           "failed for cyclic ordering ",
                           i);
  }
  auto device = loadANARIDevice();
  {
    Scene scene(device);
    auto mesh = Saddle();
    SetMesh(device, scene.Field, mesh);
    const auto actual = scene.render();
    const auto reference = AnalyticSaddle(actual);
    Save("saddle-constant", actual);
    Save("saddle-analytic", reference);
    SetMesh(device, scene.Field, mesh, true);
    AnalyticSaddle(scene.render());
    mesh.Values.assign(8, 0.f);
    mesh.Values[7] = 1.f;
    SetMesh(device, scene.Field, mesh);
    SetRamp(scene);
    const auto varying = scene.render();
    const auto exact = AnalyticSaddle(varying, .5f, true);
    Save("saddle-trilinear", varying);
    Save("saddle-trilinear-analytic", exact);
    scene.camera(true, 4.f);
    Save("saddle-perspective", scene.render());
  }
  {
    Scene scene(device);
    SetMesh(device, scene.Field, Saddle());
    scene.camera(false, 3.f, 2.5f, 3.5f);
    const auto clipped = scene.render();
    AnalyticSaddle(clipped, .5f, false, 3.f, 2.5f, 3.5f);
    Save("saddle-clipped", clipped);
    scene.camera(false, 0.f);
    const auto inside = scene.render();
    AnalyticSaddle(inside, .5f, false, 0.f);
    Save("saddle-inside", inside);
    anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, scene.Volume);
    const auto transparent = scene.render();
    AnalyticSaddle(transparent, .5f, false, 0.f, .01f, 100.f, true);
    Save("saddle-zero-opacity", transparent);
  }
  {
    Scene scene(device);
    SetMesh(device, scene.Field, Coupled());
    SetRamp(scene);
    for (bool perspective : { false, true })
    {
      scene.camera(perspective, perspective ? 4.f : 3.f);
      Save(perspective ? "coupled-perspective" : "coupled-orthographic", scene.render());
    }
  }
  {
    Scene scene(device);
    SetMesh(device, scene.Field, Saddle(-1.f, 1.f, 1.5f));
    const auto actual = scene.render();
    AnalyticSaddle(actual, 1.5f);
    Save("steep-saddle", actual);
  }
  CheckOpaque(device);
  CheckTwoRoots(device);
  CheckSharedFace(device);
  CheckUpdatesAndInvalid(device);
  CheckTransforms(device);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/warped-hex-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "maxReferenceRGBA " << MaxColorError << "\nmaxReferenceDepth " << MaxDepthError
          << "\nmaxAnalyticRGBA " << MaxAnalyticColorError << "\nmaxAnalyticDepth "
          << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Failed saving warped hex metrics");
  anari_cpp::release(device, device);
}
}
int UnitTestANARIWarpedHexVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
