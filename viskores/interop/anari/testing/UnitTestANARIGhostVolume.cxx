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
                         "Missing ghost-cell image");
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
      "interop/anari/ghost-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving ghost-cell image");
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
                         "Ghost-cell depth mismatch at ",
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
                       "Ghost-cell color error ",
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
using Mask = std::vector<viskores::UInt8>;
std::size_t Comparisons = 0;
Mesh Filter(const Mesh& source, const Mask* mask)
{
  if (!mask || std::all_of(mask->begin(), mask->end(), [](auto v) { return v == 0; }))
    return source;
  Mesh result;
  std::vector<int> remap(source.Points.size(), -1);
  for (std::size_t cell = 0; cell < source.Types.size(); ++cell)
    if ((*mask)[cell] == 0)
    {
      result.Starts.push_back(unsigned(result.Indices.size()));
      result.Types.push_back(source.Types[cell]);
      result.CellValues.push_back(source.CellValues[cell]);
      for (int v = 0; v < viskores::rendering::internal::volume::Vertices(source.Types[cell]); ++v)
      {
        const auto old = source.Indices[source.Starts[cell] + v];
        if (remap[old] < 0)
        {
          remap[old] = int(result.Points.size());
          result.Points.push_back(source.Points[old]);
          result.Values.push_back(source.Values[old]);
        }
        result.Indices.push_back(unsigned(remap[old]));
      }
    }
  return result;
}
void MaskParameter(Scene& scene, const Mask* mask)
{
  if (mask)
    anari_cpp::setParameterArray1D(
      scene.Device, scene.Field, "viskores.cellGhost", mask->data(), mask->size());
  else
    anari_cpp::unsetParameter(scene.Device, scene.Field, "viskores.cellGhost");
}
void Valid(Scene& scene, bool expected = true)
{
  bool valid = !expected;
  anari_cpp::getProperty(scene.Device, scene.Field, "valid", valid);
  VISKORES_TEST_ASSERT(valid == expected, "Ghost-field validity mismatch");
}
void Empty(const Image& image)
{
  for (std::size_t i = 0; i < image.Depths.size(); ++i)
    VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() &&
                           image.Colors[i] == viskores::Vec4f_32(0.f),
                         "Excluded/invalid cells left stale color or depth");
}
void Companion(Scene& scene, const Options& options, bool includeSelf)
{
  Scene other(scene.Device);
  auto mesh = Extract(Connected(), 0);
  for (auto& p : mesh.Points)
    p[0] -= 2.5f;
  SetMesh(scene.Device, other.Field, mesh, options.CellData);
  Configure(other, options);
  const anari_cpp::Volume volumes[] = { scene.Volume, other.Volume };
  anari_cpp::setParameterArray1D(
    scene.Device, scene.World, "volume", volumes + (includeSelf ? 0 : 1), includeSelf ? 2 : 1);
  anari_cpp::commitParameters(scene.Device, scene.World);
}
Image Reference(anari_cpp::Device device,
                const Mesh& source,
                const Mask* mask,
                const Options& options,
                bool companion = false)
{
  Scene scene(device);
  const auto mesh = Filter(source, mask);
  Configure(scene, options);
  if (mesh.Types.empty())
  {
    anari_cpp::unsetParameter(device, scene.World, "volume");
    anari_cpp::commitParameters(device, scene.World);
  }
  else
  {
    SetMesh(device, scene.Field, mesh, options.CellData);
    Valid(scene);
    if (options.Transformed)
      Instance(scene);
  }
  if (companion)
    Companion(scene, options, !mesh.Types.empty());
  return scene.render();
}
Image Compare(Scene& scene,
              const Mesh& mesh,
              const Mask* mask,
              const Options& options,
              const std::string& name,
              bool companion = false)
{
  Valid(scene);
  const auto actual = scene.render(),
             expected = Reference(scene.Device, mesh, mask, options, companion);
  bool error = true;
  anari_cpp::getProperty(scene.Device, scene.Frame, "viskores.mpi.error", error);
  VISKORES_TEST_ASSERT(!error, "Valid ghost field must render without a local frame error");
  if (!companion)
  {
    viskores::Vec3f_32 bounds[2];
    VISKORES_TEST_ASSERT(anariGetProperty(scene.Device,
                                          scene.World,
                                          "bounds",
                                          ANARI_FLOAT32_BOX3,
                                          bounds,
                                          sizeof(bounds),
                                          ANARI_WAIT),
                         "Missing ghost world bounds");
    viskores::Bounds retained;
    for (const auto& point : Filter(mesh, mask).Points)
      retained.Include(options.Transformed ? Transform(point) : point);
    if (retained.IsNonEmpty())
      VISKORES_TEST_ASSERT(test_equal(bounds[0], viskores::Vec3f_32(retained.MinCorner())) &&
                             test_equal(bounds[1], viskores::Vec3f_32(retained.MaxCorner())),
                           "Ghost-only points expanded world bounds");
    else
      for (int axis = 0; axis < 3; ++axis)
        VISKORES_TEST_ASSERT(bounds[0][axis] > bounds[1][axis], "All-ghost bounds must be empty");
  }
  Equal(expected, actual);
  ++Comparisons;
  Save(name + "-masked", actual);
  Save(name + "-removed", expected);
  return actual;
}
Image RunCase(anari_cpp::Device device,
              const Mesh& mesh,
              const Mask* mask,
              const std::string& name,
              const Options& options,
              bool companion = false)
{
  Scene scene(device);
  MaskParameter(scene, mask);
  SetMesh(device, scene.Field, mesh, options.CellData);
  Configure(scene, options);
  if (options.Transformed)
    Instance(scene);
  if (companion)
    Companion(scene, options, true);
  const auto image = Compare(scene, mesh, mask, options, name, companion);
  if (!companion && Filter(mesh, mask).Types.empty())
    Empty(image);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  if (!companion)
  {
    const auto zero = scene.render();
    VISKORES_TEST_ASSERT(zero.Depths == image.Depths,
                         "Ghost exclusion must preserve geometric depth at zero opacity");
    for (const auto& c : zero.Colors)
      VISKORES_TEST_ASSERT(c[3] == 0.f, "Zero-opacity ghost field contributed alpha");
  }
  return image;
}
void Center(const Image& image, const viskores::Vec4f_32& color, double depth)
{
  const auto i = Height / 2 * Width + Width / 2;
  VISKORES_TEST_ASSERT(test_equal(image.Colors[i], color, 3.e-5f) &&
                         (std::isfinite(depth) ? std::abs(image.Depths[i] - depth) < 3.e-5
                                               : image.Depths[i] == viskores::Infinity32()),
                       "Ghost boundary expected ",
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
  if (std::isfinite(depth))
    MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, std::abs(image.Depths[i] - depth));
}
void Boundaries(anari_cpp::Device device)
{
  auto mesh = Connected();
  Options o;
  o.CellData = true;
  o.CustomCamera = true;
  o.Position = { 0, 0, 4 };
  o.Direction = { 0, 0, -1 };
  o.Up = { 0, 1, 0 };
  Mask mask = { 255, 0, 2, 1 };
  auto image = RunCase(device, mesh, &mask, "entry-pyramid-only", o);
  Center(image, { .2f, 0, 0, .2f }, 3.);
  mask = { 0, 1, 1, 1 };
  image = RunCase(device, mesh, &mask, "entry-hex-only", o);
  Center(image, { 0, 0, .2f, .2f }, 4.);
  o.Position = { 0, 3, 0 };
  o.Direction = { 0, -1, 0 };
  o.Up = { 0, 0, 1 };
  mask = { 1, 0, 1, 1 };
  image = RunCase(device, mesh, &mask, "shared-quad-owned", o);
  Center(image, { .36f, 0, 0, .36f }, 2.);
  auto pair = PyramidTetrahedron();
  o.Position = { .5f, 3, 0 };
  mask = { 255, 0 };
  image = RunCase(device, pair, &mask, "pyramid-tet-triangle-owned", o);
  Center(image, { .2f, 0, 0, .2f }, 2.5);
  mask = { 0, 255 };
  image = RunCase(device, pair, &mask, "pyramid-tet-triangle-excluded-owner", o);
  Center(image, { 0, 0, 0, 0 }, viskores::Infinity64());
  pair = WedgePyramid();
  o.Position = { .5f, 0, 3 };
  o.Direction = { 0, 0, -1 };
  o.Up = { 0, 1, 0 };
  mask = { 0, 255 };
  image = RunCase(device, pair, &mask, "wedge-pyramid-quad-owned", o);
  Center(image, { 0, 0, .36f, .36f }, 2.);
  mask = { 255, 0 };
  image = RunCase(device, pair, &mask, "wedge-pyramid-quad-excluded-owner", o);
  Center(image, { 0, 0, 0, 0 }, viskores::Infinity64());
  pair = TrapezoidInterface();
  o.Position = { .25f, 0, 2 };
  o.Direction = { .25f, 0, -1 };
  image = RunCase(device, pair, &mask, "trapezoid-quad-owned", o);
  Center(image, { 0, .36f, 0, .36f }, std::sqrt(1.0625));
  mask = { 0, 255 };
  image = RunCase(device, pair, &mask, "trapezoid-quad-excluded-owner", o);
  Center(image, { 0, 0, 0, 0 }, viskores::Infinity64());
  o.Position = { 0, 3, 0 };
  o.Direction = { 0, -1, 0 };
  o.Up = { 0, 0, 1 };
  mask = { 0, 1, 1, 1 };
  image = RunCase(device, mesh, &mask, "shared-quad-excluded-owner", o);
  Center(image, { 0, 0, 0, 0 }, viskores::Infinity64());
  o.Position = { 1, 0, 3 };
  o.Direction = { 0, 0, -1 };
  o.Up = { 0, 1, 0 };
  mask = { 1, 1, 0, 1 };
  image = RunCase(device, mesh, &mask, "hex-wedge-quad-owned", o);
  Center(image, { 0, .2f, 0, .2f }, 3.);
  mask = { 0, 1, 1, 1 };
  image = RunCase(device, mesh, &mask, "hex-wedge-quad-excluded-owner", o);
  Center(image, { 0, 0, 0, 0 }, viskores::Infinity64());
  o.Position = { 4, -.5f, 0 };
  o.Direction = { -1, 0, 0 };
  o.Up = { 0, 0, 1 };
  o.Far = 3.f;
  mask = { 1, 1, 1, 0 };
  image = RunCase(device, mesh, &mask, "wedge-tet-triangle-owned", o);
  const float a = 1.f - std::pow(.8f, .75f);
  Center(image, { a, 0, 0, a }, 2.25);
  o.Position = { 1, 3, 0 };
  o.Direction = { 0, -1, 0 };
  o.Far = 100.f;
  image = RunCase(device, mesh, &mask, "shared-edge-owned", o);
  Center(image, { .36f, 0, 0, .36f }, 2.);
  // All other cells disappear; a ghost duplicate must never shadow its owner.
  for (std::size_t cell = 0; cell < 4; ++cell)
  {
    auto duplicate = Extract(mesh, cell);
    duplicate.Starts.push_back(0);
    duplicate.Types.push_back(mesh.Types[cell]);
    duplicate.CellValues.push_back(1.f - mesh.CellValues[cell]);
    for (bool ghostFirst : { false, true })
    {
      const Mask ghosts = ghostFirst ? Mask{ 255, 0 } : Mask{ 0, 2 };
      Options d;
      d.CellData = true;
      RunCase(device,
              duplicate,
              &ghosts,
              "duplicate-type-" + std::to_string(mesh.Types[cell]) +
                (ghostFirst ? "-ghost-first" : "-ghost-last"),
              d);
    }
  }
}
void Updates(anari_cpp::Device device, bool cellData)
{
  auto mesh = Connected();
  Options o;
  o.CellData = cellData;
  o.Spacing = 0.f;
  Scene scene(device);
  Mask mask(4, 0);
  auto array = anari_cpp::newArray1D(device, ANARI_UINT8, 4);
  auto* values = anari_cpp::map<viskores::UInt8>(device, array);
  std::copy(mask.begin(), mask.end(), values);
  anari_cpp::unmap(device, array);
  anari_cpp::setParameter(device, scene.Field, "viskores.cellGhost", array);
  SetMesh(device, scene.Field, mesh, cellData);
  Configure(scene, o);
  const std::string prefix = cellData ? "update-cell-" : "update-vertex-";
  Compare(scene, mesh, &mask, o, prefix + "before");
  const std::vector<Mask> masks = {
    { 1, 0, 0, 1 }, { 255, 255, 255, 255 }, { 0, 1, 1, 1 }, { 0, 0, 0, 0 }
  };
  for (std::size_t step = 0; step < masks.size(); ++step)
  {
    mask = masks[step];
    values = anari_cpp::map<viskores::UInt8>(device, array);
    std::copy(mask.begin(), mask.end(), values);
    anari_cpp::unmap(device, array);
    // No field/volume/world/frame recommit: the array observer must rebuild it.
    const auto image = Compare(scene, mesh, &mask, o, prefix + std::to_string(step));
    if (step == 1)
      Empty(image);
  }
  mask = { 1, 0, 1, 0 };
  MaskParameter(scene, &mask);
  anari_cpp::commitParameters(device, scene.Field);
  Compare(scene, mesh, &mask, o, prefix + "replacement");
  anari_cpp::unsetParameter(device, scene.Field, "viskores.cellGhost");
  anari_cpp::commitParameters(device, scene.Field);
  Compare(scene, mesh, nullptr, o, prefix + "unset");
  // Wrong types and lengths invalidate the field, clear stale channels, and recover.
  for (int invalid = 0; invalid < 3; ++invalid)
  {
    if (invalid == 0)
    {
      const float bad[] = { 0, 0, 0, 0 };
      anari_cpp::setParameterArray1D(device, scene.Field, "viskores.cellGhost", bad, 4);
    }
    else
    {
      const Mask bad(invalid == 1 ? 3 : 5, 0);
      MaskParameter(scene, &bad);
    }
    anari_cpp::commitParameters(device, scene.Field);
    Valid(scene, false);
    Empty(scene.render());
    MaskParameter(scene, &mask);
    anari_cpp::commitParameters(device, scene.Field);
    Compare(scene, mesh, &mask, o, prefix + "recovery-" + std::to_string(invalid));
  }
  auto single = Extract(mesh, 0);
  SetMesh(device, scene.Field, single, cellData);
  Valid(scene, false);
  Empty(scene.render());
  mask = { 255 };
  MaskParameter(scene, &mask);
  anari_cpp::commitParameters(device, scene.Field);
  Empty(Compare(scene, single, &mask, o, prefix + "topology-all-ghost"));
  MaskParameter(scene, nullptr);
  anari_cpp::commitParameters(device, scene.Field);
  Compare(scene, single, nullptr, o, prefix + "topology-unset");
  anari_cpp::release(device, array);
}
void RunTests()
{
  requireViskoresTestDevice();
  auto device = loadANARIDevice();
  const auto mesh = Connected();
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
    {
      Options o;
      o.CellData = cell;
      o.Perspective = perspective;
      const auto prefix =
        std::string(cell ? "cell" : "vertex") + (perspective ? "-perspective" : "-orthographic");
      RunCase(device, mesh, nullptr, prefix + "-absent", o);
      for (unsigned int subset = 0; subset < 16; ++subset)
      {
        Mask mask(4, 0);
        for (unsigned int c = 0; c < 4; ++c)
          if (subset & (1u << c))
            mask[c] = c % 2 ? 255 : 2;
        o.Spacing = subset % 2 ? Step : 0.f;
        RunCase(device, mesh, &mask, prefix + "-mask-" + std::to_string(subset), o);
      }
      o.Transformed = true;
      Mask mask = { 1, 0, 0, 1 };
      RunCase(device, mesh, &mask, prefix + "-transformed", o);
    }
  for (std::size_t permutation = 0; permutation < 4; ++permutation)
  {
    auto reordered = Reordered(mesh, permutation, true);
    Mask mask = { 1, 0, 0, 1 };
    std::rotate(mask.begin(), mask.begin() + permutation, mask.end());
    Options o;
    o.CellData = true;
    RunCase(device, reordered, &mask, "reordered-" + std::to_string(permutation), o);
  }
  auto distant = mesh;
  auto points = Box();
  for (auto& p : points)
    p += viskores::Vec3f_32(200, 300, -500);
  Cell(distant, 12, points, 1.f);
  const Mask mask = { 0, 0, 0, 0, 255 };
  for (bool cell : { false, true })
  {
    Options o;
    o.CellData = cell;
    o.Spacing = 0.f;
    RunCase(device, distant, &mask, cell ? "distant-ghost-cell" : "distant-ghost-vertex", o);
    RunCase(device, distant, &mask, cell ? "companion-cell" : "companion-vertex", o, true);
    const Mask all(5, 255);
    RunCase(device,
            distant,
            &all,
            cell ? "empty-with-companion-cell" : "empty-with-companion-vertex",
            o,
            true);
    auto warped = WarpedDisconnected();
    const Mask wmask = { 0, 255 };
    RunCase(device, warped, &wmask, cell ? "warped-cell" : "warped-vertex", o);
  }
  auto duplicate = mesh;
  for (std::size_t cell = 0; cell < mesh.Types.size(); ++cell)
  {
    duplicate.Starts.push_back(mesh.Starts[cell]);
    duplicate.Types.push_back(mesh.Types[cell]);
    duplicate.CellValues.push_back(1.f - mesh.CellValues[cell]);
  }
  const Mask ghosts = { 255, 255, 255, 255, 0, 0, 0, 0 };
  Options o;
  o.CellData = true;
  RunCase(device, duplicate, &ghosts, "mixed-ghost-duplicates", o);
  Boundaries(device);
  Updates(device, false);
  Updates(device, true);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/ghost-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "comparisons " << Comparisons << "\nmaxRGBA " << MaxColorError << "\nmaxDepth "
          << MaxDepthError << "\nmaxAnalyticRGBA " << MaxAnalyticColorError << "\nmaxAnalyticDepth "
          << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save ghost regression metrics");
  anari_cpp::release(device, device);
}
}
int UnitTestANARIGhostVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
