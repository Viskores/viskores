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
#include <memory>
#include <vector>
#include <viskores/exec/CellInterpolate.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/rendering/internal/VolumeCell.h>

namespace
{
constexpr unsigned int Width = 96, Height = 72;
constexpr float Step = .125f, CameraX = .37f, CameraY = .13f, ViewHeight = 3.2f;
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
viskores::UInt32 Point(Mesh& mesh, const viskores::Vec3f_32& p)
{
  for (std::size_t i = 0; i < mesh.Points.size(); ++i)
    if (mesh.Points[i] == p)
      return viskores::UInt32(i);
  mesh.Points.push_back(p);
  mesh.Values.push_back(viskores::Clamp(.125f * (p[0] + 1.f) * (p[1] + 1.f), 0.f, 1.f));
  return viskores::UInt32(mesh.Points.size() - 1);
}
void Cell(Mesh& mesh,
          unsigned char shape,
          const std::vector<viskores::Vec3f_32>& points,
          float value)
{
  mesh.Starts.push_back(viskores::UInt32(mesh.Indices.size()));
  mesh.Types.push_back(shape);
  mesh.CellValues.push_back(value);
  for (const auto& p : points)
    mesh.Indices.push_back(Point(mesh, p));
}
std::vector<viskores::Vec3f_32> Box(float low = -1.f, float high = 1.f)
{
  return { { -1, -1, low },  { 1, -1, low },  { 1, 1, low },  { -1, 1, low },
           { -1, -1, high }, { 1, -1, high }, { 1, 1, high }, { -1, 1, high } };
}
Mesh Connected()
{
  Mesh mesh;
  Cell(mesh, 12, Box(-1.f, 0.f), 0.f);
  Cell(mesh, 14, { { -1, -1, 0 }, { 1, -1, 0 }, { 1, 1, 0 }, { -1, 1, 0 }, { 0, 0, 1 } }, 1.f);
  Cell(mesh,
       13,
       { { 1, -1, -1 }, { 2, -1, -1 }, { 1, 1, -1 }, { 1, -1, 0 }, { 2, -1, 0 }, { 1, 1, 0 } },
       .5f);
  Cell(mesh, 10, { { 1, -1, 0 }, { 2, -1, 0 }, { 1, 1, 0 }, { 1.25f, -.5f, 1 } }, 1.f);
  return mesh;
}
Mesh PyramidTetrahedron()
{
  Mesh mesh;
  Cell(mesh, 14, { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 }, { 0, 0, 1 } }, 0.f);
  Cell(mesh, 10, { { 1, -1, -1 }, { 1, 1, -1 }, { 0, 0, 1 }, { 1.5f, 0, 0 } }, 1.f);
  return mesh;
}
Mesh WedgePyramid()
{
  Mesh mesh;
  Cell(mesh,
       13,
       { { 0, 0, -1 }, { 1, 0, -1 }, { 0, 1, -1 }, { 0, 0, 1 }, { 1, 0, 1 }, { 0, 1, 1 } },
       0.f);
  Cell(mesh, 14, { { 0, 0, -1 }, { 1, 0, -1 }, { 1, 0, 1 }, { 0, 0, 1 }, { .5f, -1, 0 } }, 1.f);
  return mesh;
}
Mesh TrapezoidInterface()
{
  Mesh mesh;
  auto hex = Box();
  for (int v = 4; v < 8; ++v)
  {
    hex[v][0] *= .5f;
    hex[v][1] *= .5f;
  }
  Cell(mesh, 12, hex, 0.f);
  Cell(mesh,
       13,
       { { 1, -1, -1 },
         { 2, -1, -1 },
         { 1, 1, -1 },
         { .5f, -.5f, 1 },
         { 1, -.5f, 1 },
         { .5f, .5f, 1 } },
       .5f);
  return mesh;
}
Mesh WarpedDisconnected()
{
  Mesh mesh;
  std::vector<viskores::Vec3f_32> points = {
    { 0, 0, -1 }, { 1, 0, -1 }, { 1, 1, -1 }, { 0, 1, -1 },
    { 0, 0, 0 },  { 1, 0, 0 },  { 1, 1, 0 },  { 0, 1, 0 }
  };
  for (auto& p : points)
    p[2] += p[0] * p[1];
  Cell(mesh, 12, points, 1.f);
  Cell(mesh,
       10,
       { { -1.8f, -.5f, -.5f }, { -1.2f, -.5f, -.5f }, { -1.8f, .5f, -.5f }, { -1.6f, 0, .5f } },
       0.f);
  return mesh;
}
Mesh Extract(const Mesh& source, std::size_t cell)
{
  Mesh mesh;
  mesh.Types = { source.Types[cell] };
  mesh.Starts = { 0 };
  mesh.CellValues = { source.CellValues[cell] };
  for (int v = 0; v < viskores::rendering::internal::volume::Vertices(source.Types[cell]); ++v)
  {
    const auto id = source.Indices[source.Starts[cell] + v];
    mesh.Indices.push_back(viskores::UInt32(v));
    mesh.Points.push_back(source.Points[id]);
    mesh.Values.push_back(source.Values[id]);
  }
  return mesh;
}
Mesh Reordered(Mesh mesh, std::size_t permutation, bool reversePoints = false)
{
  std::rotate(
    mesh.Starts.begin(), mesh.Starts.begin() + permutation % mesh.Starts.size(), mesh.Starts.end());
  std::rotate(
    mesh.Types.begin(), mesh.Types.begin() + permutation % mesh.Types.size(), mesh.Types.end());
  std::rotate(mesh.CellValues.begin(),
              mesh.CellValues.begin() + permutation % mesh.CellValues.size(),
              mesh.CellValues.end());
  if (reversePoints)
  {
    std::reverse(mesh.Points.begin(), mesh.Points.end());
    std::reverse(mesh.Values.begin(), mesh.Values.end());
    for (auto& id : mesh.Indices)
      id = viskores::UInt32(mesh.Points.size() - 1) - id;
  }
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
  Scene(anari_cpp::Device device)
    : Device(device)
  {
    Field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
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
                         "Missing mixed-cell image");
    Image image{ { color.data, color.data + Width * Height },
                 { depth.data, depth.data + Width * Height } };
    anari_cpp::unmap(Device, Frame, "channel.color");
    anari_cpp::unmap(Device, Frame, "channel.depth");
    return image;
  }
};
void Save(const std::string& name, const Image& image, float depthLow = 0.f, float depthHigh = 6.f)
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
          const float t =
            viskores::Clamp((image.Depths[i] - depthLow) / (depthHigh - depthLow), 0.f, 1.f);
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
      "interop/anari/mixed-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving mixed-cell image");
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
                         "Mixed-cell depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    if (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]))
      MaxDepthError = std::max(MaxDepthError, double(std::abs(a.Depths[i] - b.Depths[i])));
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]),
                           "Nonfinite mixed-cell color");
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  MaxColorError = std::max(MaxColorError, double(error));
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Mixed-cell color error ",
                       error,
                       " at pixel ",
                       worst,
                       " expected ",
                       a.Colors[worst],
                       " got ",
                       b.Colors[worst]);
}
void SetRamp(Scene& scene)
{
  std::vector<viskores::Vec3f_32> colors;
  for (int i = 0; i < 256; ++i)
    colors.emplace_back(float(i) / 255.f, 1.f - float(i) / 255.f, .2f);
  anari_cpp::setParameterArray1D(scene.Device, scene.Volume, "color", colors.data(), colors.size());
  const float range[] = { 0.f, 1.f };
  anariSetParameter(scene.Device, scene.Volume, "valueRange", ANARI_FLOAT32_BOX1, range);
  anari_cpp::commitParameters(scene.Device, scene.Volume);
}
struct Options
{
  bool CellData = false, Perspective = false, Transformed = false, CustomCamera = false;
  float Spacing = Step, Near = .01f, Far = 100.f, RangeHigh = 1.f;
  viskores::Vec3f_32 Position{ CameraX, CameraY, 4.f }, Direction{ 0.f, 0.f, -1.f },
    Up{ 0.f, 1.f, 0.f };
};
viskores::Vec3f_32 Transform(const viskores::Vec3f_32& p)
{
  return { 1.25f * p[1] + .125f, -.75f * p[0], .5f * p[2] + .125f };
}
void Configure(Scene& scene, const Options& options)
{
  scene.camera(options.Perspective, 4.f, options.Near, options.Far);
  if (options.CustomCamera)
  {
    anari_cpp::setParameter(scene.Device, scene.Camera, "position", options.Position);
    anari_cpp::setParameter(scene.Device, scene.Camera, "direction", options.Direction);
    anari_cpp::setParameter(scene.Device, scene.Camera, "up", options.Up);
    anari_cpp::commitParameters(scene.Device, scene.Camera);
  }
  if (options.CellData)
  {
    const viskores::Vec3f_32 colors[] = { { 0, 0, 1 }, { 0, 1, 0 }, { 1, 0, 0 } };
    anari_cpp::setParameterArray1D(scene.Device, scene.Volume, "color", colors, 3);
  }
  else
    SetRamp(scene);
  const float range[] = { 0.f, options.RangeHigh };
  anariSetParameter(scene.Device, scene.Volume, "valueRange", ANARI_FLOAT32_BOX1, range);
  anari_cpp::setParameter(scene.Device, scene.Volume, "viskores.sampleDistance", options.Spacing);
  anari_cpp::commitParameters(scene.Device, scene.Volume);
}
void Instance(Scene& scene)
{
  const float matrix[] = { 0.f, -.75f, 0.f, 0.f, 1.25f, 0.f, 0.f,   0.f,
                           0.f, 0.f,   .5f, 0.f, .125f, 0.f, .125f, 1.f };
  auto group = anari_cpp::newObject<anari_cpp::Group>(scene.Device);
  anari_cpp::setParameterArray1D(scene.Device, group, "volume", &scene.Volume, 1);
  anari_cpp::commitParameters(scene.Device, group);
  auto instance = anari_cpp::newObject<anari_cpp::Instance>(scene.Device, "transform");
  anari_cpp::setAndReleaseParameter(scene.Device, instance, "group", group);
  anariSetParameter(scene.Device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
  anari_cpp::commitParameters(scene.Device, instance);
  anari_cpp::unsetParameter(scene.Device, scene.World, "volume");
  anari_cpp::setParameterArray1D(scene.Device, scene.World, "instance", &instance, 1);
  anari_cpp::commitParameters(scene.Device, scene.World);
  anari_cpp::release(scene.Device, instance);
}
Image Reference(anari_cpp::Device device, Mesh mesh, const Options& options)
{
  if (options.Transformed)
    for (auto& p : mesh.Points)
      p = Transform(p);
  std::vector<std::unique_ptr<Scene>> parts;
  std::vector<anari_cpp::Volume> volumes;
  for (std::size_t cell = 0; cell < mesh.Types.size(); ++cell)
  {
    parts.emplace_back(new Scene(device));
    SetMesh(device, parts.back()->Field, Extract(mesh, cell), options.CellData);
    Configure(*parts.back(), options);
    volumes.push_back(parts.back()->Volume);
  }
  // Reference object order deliberately differs from cell order.
  std::reverse(volumes.begin(), volumes.end());
  anari_cpp::setParameterArray1D(
    device, parts.front()->World, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, parts.front()->World);
  return parts.front()->render();
}
Image RunCase(anari_cpp::Device device,
              const Mesh& mesh,
              const std::string& name,
              const Options& options)
{
  Scene scene(device);
  SetMesh(device, scene.Field, mesh, options.CellData);
  Configure(scene, options);
  bool valid = false;
  anari_cpp::getProperty(device, scene.Field, "valid", valid);
  VISKORES_TEST_ASSERT(valid, "Mixed fixture must pass validation: ", name);
  if (options.Transformed)
    Instance(scene);
  const auto actual = scene.render(), expected = Reference(device, mesh, options);
  Equal(expected, actual);
  Save(name + "-mixed", actual);
  Save(name + "-separate", expected);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto zero = scene.render();
  VISKORES_TEST_ASSERT(zero.Depths == actual.Depths,
                       "Zero opacity must preserve mixed geometric depth");
  for (const auto& color : zero.Colors)
    VISKORES_TEST_ASSERT(color[3] == 0.f, "Zero-opacity mixed volume must be transparent");
  return actual;
}
void Center(const Image& image, const viskores::Vec4f_32& color, double depth)
{
  const auto i = Height / 2 * Width + Width / 2;
  VISKORES_TEST_ASSERT(test_equal(image.Colors[i], color, 3.e-5f) &&
                         std::abs(image.Depths[i] - depth) < 3.e-5,
                       "Mixed analytic boundary mismatch expected ",
                       color,
                       " / ",
                       depth,
                       " got ",
                       image.Colors[i],
                       " / ",
                       image.Depths[i]);
  for (int c = 0; c < 4; ++c)
    MaxAnalyticColorError =
      std::max(MaxAnalyticColorError, double(std::abs(image.Colors[i][c] - color[c])));
  MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, std::abs(image.Depths[i] - depth));
}
void CheckInterfaces(anari_cpp::Device device)
{
  Options options;
  options.CellData = true;
  options.CustomCamera = true;
  options.Position = { 0, 0, 4 };
  auto actual = RunCase(device, Connected(), "crossing-hex-pyramid", options);
  Center(actual, viskores::Vec4f_32(.2f, 0.f, .16f, .36f), 3.);
  options.Near = 3.5f;
  options.Far = 4.5f;
  actual = RunCase(device, Connected(), "clipped-cross-type-intervals", options);
  const float halfAlpha = 1.f - std::sqrt(.8f);
  Center(actual, viskores::Vec4f_32(halfAlpha, 0.f, (1.f - halfAlpha) * halfAlpha, .2f), 3.5);
  options.Near = .01f;
  options.Far = 100.f;
  options.Position = { 1, 3, 0 };
  options.Direction = { 0, -1, 0 };
  options.Up = { 0, 0, 1 };
  actual = RunCase(device, Connected(), "shared-cross-type-edge", options);
  Center(actual, viskores::Vec4f_32(.36f, 0.f, 0.f, .36f), 2.);
  const auto edge = actual;
  for (std::size_t permutation = 1; permutation < 4; ++permutation)
  {
    actual = RunCase(device,
                     Reordered(Connected(), permutation, true),
                     "shared-cross-type-edge-order-" + std::to_string(permutation),
                     options);
    Equal(edge, actual);
    Center(actual, viskores::Vec4f_32(.36f, 0.f, 0.f, .36f), 2.);
  }
  options.Position = { 0, 3, 0 };
  options.Direction = { 0, -1, 0 };
  options.Up = { 0, 0, 1 };
  actual = RunCase(device, Connected(), "coplanar-hex-pyramid", options);
  Center(actual, viskores::Vec4f_32(.36f, 0.f, 0.f, .36f), 2.);
  options.Position = { 1, 0, 3 };
  options.Direction = { 0, 0, -1 };
  options.Up = { 0, 1, 0 };
  actual = RunCase(device, Connected(), "coplanar-hex-wedge", options);
  Center(actual, viskores::Vec4f_32(0.f, .2f, 0.f, .2f), 3.);
  options.Position = { 4, -.5f, 0 };
  options.Direction = { -1, 0, 0 };
  options.Up = { 0, 0, 1 };
  options.Far = 3.f;
  actual = RunCase(device, Connected(), "coplanar-wedge-tet", options);
  const float alpha = 1.f - std::pow(.8f, .75f);
  Center(actual, viskores::Vec4f_32(alpha, 0.f, 0.f, alpha), 2.25);
  options.Far = 100.f;
  options.Position = { .5f, 3, 0 };
  options.Direction = { 0, -1, 0 };
  actual = RunCase(device, PyramidTetrahedron(), "coplanar-pyramid-tet", options);
  Center(actual, viskores::Vec4f_32(.2f, 0.f, 0.f, .2f), 2.5);
  options.Position = { .5f, 0, 3 };
  options.Direction = { 0, 0, -1 };
  options.Up = { 0, 1, 0 };
  actual = RunCase(device, WedgePyramid(), "coplanar-wedge-pyramid", options);
  Center(actual, viskores::Vec4f_32(0.f, 0.f, .36f, .36f), 2.);
  options.Position = { .25f, 0, 2 };
  options.Direction = { .25f, 0, -1 };
  actual = RunCase(device, TrapezoidInterface(), "trapezoid-quad-interface", options);
  Center(actual, viskores::Vec4f_32(0.f, .36f, 0.f, .36f), std::sqrt(1.0625));
  options.Position = { 0, 0, -.16f };
  options.Direction = { 1, 1, 1 };
  options.Up = { 0, 0, 1 };
  actual = RunCase(device, WarpedDisconnected(), "warped-two-intervals", options);
  const float a = 1.f - std::pow(.8f, .5f);
  Center(actual, viskores::Vec4f_32(a, 0.f, 0.f, a), .01);
}
void CheckInvalidAndUpdates(anari_cpp::Device device)
{
  Scene scene(device);
  auto mesh = Connected();
  SetMesh(device, scene.Field, mesh);
  Options options;
  Configure(scene, options);
  const auto before = scene.render();
  auto invalid = [&](const Mesh& bad)
  {
    SetMesh(device, scene.Field, bad);
    bool valid = true;
    anari_cpp::getProperty(device, scene.Field, "valid", valid);
    VISKORES_TEST_ASSERT(!valid, "Malformed/unsupported mixed interface must reject");
    const auto image = scene.render();
    for (std::size_t i = 0; i < image.Depths.size(); ++i)
      VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() && image.Colors[i][3] == 0.f,
                           "Invalid mixed mesh left stale channels");
    SetMesh(device, scene.Field, mesh);
    Equal(before, scene.render());
  };
  auto bad = mesh;
  bad.Types[2] = 15;
  invalid(bad);
  bad = mesh;
  bad.Indices[bad.Starts[3]] = 999;
  invalid(bad);
  bad = mesh;
  bad.Indices.pop_back();
  invalid(bad);
  bad = mesh;
  bad.Starts[1] = 999;
  invalid(bad);
  bad = mesh;
  bad.Points[0][0] = std::numeric_limits<float>::quiet_NaN();
  invalid(bad);
  bad = mesh;
  bad.Values.pop_back();
  invalid(bad);
  // A planar quad split into triangles on the other side is outside this milestone.
  bad = {};
  Cell(bad, 12, Box(-1, 0), 0.f);
  Cell(bad, 10, { { -1, -1, 0 }, { 1, -1, 0 }, { 1, 1, 0 }, { 0, 0, 1 } }, 1.f);
  Cell(bad, 10, { { -1, -1, 0 }, { 1, 1, 0 }, { -1, 1, 0 }, { 0, 0, 1 } }, 1.f);
  invalid(bad);
  // A face shared by three cells is nonmanifold.
  bad = mesh;
  bad.Starts.push_back(mesh.Starts[1]);
  bad.Types.push_back(14);
  bad.CellValues.push_back(1.f);
  invalid(bad);
  // Live coordinate and vertex arrays, followed by topology/type-order replacement.
  auto positions = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, mesh.Points.size());
  auto* p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  std::copy(mesh.Points.begin(), mesh.Points.end(), p);
  anari_cpp::unmap(device, positions);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", positions);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(before, scene.render());
  p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  for (std::size_t i = 0; i < mesh.Points.size(); ++i)
  {
    p[i][0] += .125f;
    mesh.Points[i][0] += .125f;
  }
  anari_cpp::unmap(device, positions);
  Equal(Reference(device, mesh, options), scene.render());
  Save("coordinate-update", scene.render());
  anari_cpp::release(device, positions);
  auto values = anari_cpp::newArray1D(device, ANARI_FLOAT32, mesh.Values.size());
  auto* v = anari_cpp::map<float>(device, values);
  std::copy(mesh.Values.begin(), mesh.Values.end(), v);
  anari_cpp::unmap(device, values);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", values);
  anari_cpp::commitParameters(device, scene.Field);
  v = anari_cpp::map<float>(device, values);
  for (std::size_t i = 0; i < mesh.Values.size(); ++i)
  {
    v[i] = .75f;
    mesh.Values[i] = .75f;
  }
  anari_cpp::unmap(device, values);
  Equal(Reference(device, mesh, options), scene.render());
  Save("scalar-update", scene.render());
  anari_cpp::release(device, values);
  SetMesh(device, scene.Field, Reordered(mesh, 2, true));
  Equal(Reference(device, mesh, options), scene.render());
  auto single = Extract(mesh, 0);
  SetMesh(device, scene.Field, single);
  Equal(Reference(device, single, options), scene.render());
  SetMesh(device, scene.Field, mesh);
  Equal(Reference(device, mesh, options), scene.render());
}
void RunTests()
{
  requireViskoresTestDevice();
  auto device = loadANARIDevice();
  const auto mesh = Connected();
  for (bool cell : { false, true })
  {
    Options centered;
    centered.CellData = cell;
    centered.Perspective = true;
    centered.CustomCamera = true;
    centered.Position = { 0, 0, 4 };
    centered.Direction = { 0, 0, -1 };
    centered.Up = { 0, 1, 0 };
    RunCase(
      device, mesh, cell ? "centered-cell-perspective" : "centered-vertex-perspective", centered);
  }
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
      for (std::size_t permutation = 0; permutation < 4; ++permutation)
      {
        Options options;
        options.CellData = cell;
        options.Perspective = perspective;
        RunCase(device,
                Reordered(mesh, permutation, permutation % 2 == 1),
                std::string(cell ? "cell" : "vertex") +
                  (perspective ? "-perspective" : "-orthographic") + "-first-" +
                  std::to_string(permutation),
                options);
      }
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
    {
      Options options;
      options.CellData = cell;
      options.Perspective = perspective;
      options.Transformed = true;
      RunCase(device,
              mesh,
              std::string("transformed-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              options);
      options.Transformed = false;
      options.Spacing = 0.f;
      RunCase(device,
              mesh,
              std::string("automatic-spacing-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              options);
    }
  for (bool cell : { false, true })
  {
    Options options;
    options.CellData = cell;
    options.Perspective = true;
    RunCase(device, WarpedDisconnected(), cell ? "warped-cell" : "warped-vertex", options);
    RunCase(device, TrapezoidInterface(), cell ? "trapezoid-cell" : "trapezoid-vertex", options);
    if (!cell)
    {
      options.RangeHigh = .5f;
      RunCase(device, mesh, "nondefault-transfer-range", options);
    }
  }
  // Duplicate interface point IDs still carry identical physical faces.
  Mesh duplicate;
  for (std::size_t cell = 0; cell < mesh.Types.size(); ++cell)
  {
    const auto part = Extract(mesh, cell);
    duplicate.Starts.push_back(viskores::UInt32(duplicate.Indices.size()));
    duplicate.Types.push_back(part.Types[0]);
    duplicate.CellValues.push_back(part.CellValues[0]);
    for (std::size_t v = 0; v < part.Points.size(); ++v)
    {
      duplicate.Indices.push_back(viskores::UInt32(duplicate.Points.size()));
      duplicate.Points.push_back(part.Points[v]);
      duplicate.Values.push_back(part.Values[v]);
    }
  }
  Options options;
  options.CellData = true;
  RunCase(device, duplicate, "duplicate-interface-points", options);
  CheckInterfaces(device);
  CheckInvalidAndUpdates(device);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/mixed-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "maxRGBA " << MaxColorError << "\nmaxDepth " << MaxDepthError << "\nmaxAnalyticRGBA "
          << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save mixed-cell metrics");
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMixedVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
