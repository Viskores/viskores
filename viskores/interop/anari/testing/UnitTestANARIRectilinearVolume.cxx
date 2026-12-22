//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#include "ANARITestCommon.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
bool RegularFields = false, AutomaticAMRSerial = false;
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
struct Grid
{
  std::vector<float> Axes[3], Vertex, Cell;
  std::vector<unsigned char> Ghosts;
};
float NativeValue(double x, double y, double z)
{
  return float(.0625 * (x + 1.) * (y + 1.) * (z + 1.));
}
void Values(Grid& grid)
{
  grid.Vertex.clear();
  grid.Cell.clear();
  for (float z : grid.Axes[2])
    for (float y : grid.Axes[1])
      for (float x : grid.Axes[0])
        grid.Vertex.push_back(NativeValue(x, y, z));
  for (std::size_t k = 0; k + 1 < grid.Axes[2].size(); ++k)
    for (std::size_t j = 0; j + 1 < grid.Axes[1].size(); ++j)
      for (std::size_t i = 0; i + 1 < grid.Axes[0].size(); ++i)
        grid.Cell.push_back(float(grid.Cell.size() % 3) * .5f);
}
Grid Fixture(bool uniform = false)
{
  Grid grid;
  grid.Axes[0] =
    uniform ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.875f, .25f, 1 };
  grid.Axes[1] =
    uniform ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.5f, .625f, 1 };
  grid.Axes[2] =
    uniform ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.75f, .125f, 1 };
  Values(grid);
  return grid;
}
Mesh Hexes(const Grid& grid)
{
  Mesh mesh;
  const auto nx = grid.Axes[0].size(), ny = grid.Axes[1].size();
  std::vector<int> remap(grid.Vertex.size(), -1);
  std::size_t cell = 0;
  for (std::size_t k = 0; k + 1 < grid.Axes[2].size(); ++k)
    for (std::size_t j = 0; j + 1 < ny; ++j)
      for (std::size_t i = 0; i + 1 < nx; ++i, ++cell)
      {
        if (!grid.Ghosts.empty() && grid.Ghosts[cell] != 0)
          continue;
        mesh.Starts.push_back(unsigned(mesh.Indices.size()));
        mesh.Types.push_back(12);
        mesh.CellValues.push_back(grid.Cell[cell]);
        const auto b = i + nx * (j + ny * k), plane = nx * ny;
        const std::size_t corners[] = {
          b, b + 1, b + nx + 1, b + nx, b + plane, b + plane + 1, b + plane + nx + 1, b + plane + nx
        };
        for (auto old : corners)
        {
          if (remap[old] < 0)
          {
            remap[old] = int(mesh.Points.size());
            mesh.Points.emplace_back(
              grid.Axes[0][old % nx], grid.Axes[1][old / nx % ny], grid.Axes[2][old / (nx * ny)]);
            mesh.Values.push_back(grid.Vertex[old]);
          }
          mesh.Indices.push_back(unsigned(remap[old]));
        }
      }
  return mesh;
}
void SetGrid(anari_cpp::Device device,
             anari_cpp::SpatialField field,
             const Grid& grid,
             bool cell = false,
             bool both = false)
{
  if (RegularFields)
  {
    VISKORES_TEST_ASSERT(!cell && !both, "structuredRegular data is vertex centered");
    const auto nx = grid.Axes[0].size(), ny = grid.Axes[1].size(), nz = grid.Axes[2].size();
    auto array = anari_cpp::newArray3D(device, ANARI_FLOAT32, nx, ny, nz);
    auto* values = anari_cpp::map<float>(device, array);
    std::copy(grid.Vertex.begin(), grid.Vertex.end(), values);
    anari_cpp::unmap(device, array);
    anari_cpp::setAndReleaseParameter(device, field, "data", array);
    viskores::Vec3f_32 origin, spacing;
    for (int a = 0; a < 3; ++a)
    {
      origin[a] = grid.Axes[a][0];
      spacing[a] = grid.Axes[a][1] - origin[a];
      for (std::size_t i = 0; i < grid.Axes[a].size(); ++i)
        VISKORES_TEST_ASSERT(grid.Axes[a][i] == origin[a] + float(i) * spacing[a],
                             "Regular fixture must have uniform axes");
    }
    anari_cpp::setParameter(device, field, "origin", origin);
    anari_cpp::setParameter(device, field, "spacing", spacing);
    if (grid.Ghosts.empty())
      anari_cpp::unsetParameter(device, field, "viskores.cellGhost");
    else
      anari_cpp::setParameterArray1D(
        device, field, "viskores.cellGhost", grid.Ghosts.data(), grid.Ghosts.size());
    anari_cpp::commitParameters(device, field);
    return;
  }
  const char* names[] = { "axis.x", "axis.y", "axis.z" };
  for (int axis = 0; axis < 3; ++axis)
    anari_cpp::setParameterArray1D(
      device, field, names[axis], grid.Axes[axis].data(), grid.Axes[axis].size());
  if (!cell || both)
    anari_cpp::setParameterArray1D(
      device, field, "vertex.data", grid.Vertex.data(), grid.Vertex.size());
  else
    anari_cpp::unsetParameter(device, field, "vertex.data");
  if (cell || both)
    anari_cpp::setParameterArray1D(device, field, "cell.data", grid.Cell.data(), grid.Cell.size());
  else
    anari_cpp::unsetParameter(device, field, "cell.data");
  if (grid.Ghosts.empty())
    anari_cpp::unsetParameter(device, field, "viskores.cellGhost");
  else
    anari_cpp::setParameterArray1D(
      device, field, "viskores.cellGhost", grid.Ghosts.data(), grid.Ghosts.size());
  anari_cpp::commitParameters(device, field);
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
  Scene(anari_cpp::Device device, bool rectilinear = true)
    : Device(device)
  {
    Field = anari_cpp::newObject<anari_cpp::SpatialField>(
      device,
      rectilinear ? (RegularFields ? "structuredRegular" : "viskores.structuredRectilinear")
                  : "unstructured");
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
                         "Missing rectilinear image");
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
      std::string(RegularFields ? "interop/anari/structured-ghost/"
                                : "interop/anari/rectilinear-volume/") +
      name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving rectilinear image");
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
                         "Rectilinear depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    if (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]))
      MaxDepthError = std::max(MaxDepthError, double(std::abs(a.Depths[i] - b.Depths[i])));
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]),
                           "Nonfinite rectilinear color");
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  MaxColorError = std::max(MaxColorError, double(error));
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Rectilinear color error ",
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
  bool CellData = false, Perspective = false, Transformed = false, CustomCamera = false,
       Opaque = false;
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
std::size_t Comparisons = 0, AnalyticRays = 0;
void Valid(Scene& scene, bool expected = true)
{
  bool valid = !expected;
  anari_cpp::getProperty(scene.Device, scene.Field, "valid", valid);
  VISKORES_TEST_ASSERT(valid == expected, "Rectilinear validity mismatch");
}
void Empty(const Image& image)
{
  for (std::size_t i = 0; i < image.Depths.size(); ++i)
    VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() &&
                           image.Colors[i] == viskores::Vec4f_32(0.f),
                         "Stale rectilinear channels");
}
void Opaque(Scene& scene)
{
  const viskores::Vec3f_32 p[] = {
    { -.7f, -.8f, 0 }, { .7f, -.8f, 0 }, { .7f, .8f, 0 }, { -.7f, .8f, 0 }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(scene.Device, "triangle");
  anari_cpp::setParameterArray1D(scene.Device, geometry, "vertex.position", p, 4);
  anari_cpp::setParameterArray1D(scene.Device, geometry, "primitive.index", indices, 2);
  anari_cpp::commitParameters(scene.Device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(scene.Device, "matte");
  anari_cpp::setParameter(scene.Device, material, "color", viskores::Vec3f_32(.8f, .2f, .6f));
  anari_cpp::commitParameters(scene.Device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(scene.Device);
  anari_cpp::setAndReleaseParameter(scene.Device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(scene.Device, surface, "material", material);
  anari_cpp::commitParameters(scene.Device, surface);
  anari_cpp::setParameterArray1D(scene.Device, scene.World, "surface", &surface, 1);
  anari_cpp::commitParameters(scene.Device, scene.World);
  anari_cpp::release(scene.Device, surface);
}
Image Reference(anari_cpp::Device device, const Grid& grid, const Options& options)
{
  Scene scene(device, false);
  auto mesh = Hexes(grid);
  Configure(scene, options);
  if (mesh.Types.empty())
  {
    anari_cpp::unsetParameter(device, scene.World, "volume");
    anari_cpp::commitParameters(device, scene.World);
  }
  else
  {
    if (options.Transformed)
      for (auto& p : mesh.Points)
        p = Transform(p);
    SetMesh(device, scene.Field, mesh, options.CellData);
    Valid(scene);
  }
  if (options.Opaque)
    Opaque(scene);
  return scene.render();
}
Image Compare(Scene& scene, const Grid& grid, const Options& options, const std::string& name)
{
  Valid(scene);
  const auto actual = scene.render(), expected = Reference(scene.Device, grid, options);
  bool error = true;
  anari_cpp::getProperty(scene.Device, scene.Frame, "viskores.mpi.error", error);
  VISKORES_TEST_ASSERT(!error, "Valid rectilinear frame failed");
  Equal(expected, actual);
  ++Comparisons;
  Save(name + "-rectilinear", actual);
  Save(name + "-hex", expected);
  return actual;
}
Image RunCase(anari_cpp::Device device,
              const Grid& grid,
              const std::string& name,
              const Options& options)
{
  Scene scene(device);
  SetGrid(device, scene.Field, grid, options.CellData);
  Configure(scene, options);
  if (options.Transformed)
    Instance(scene);
  if (options.Opaque)
    Opaque(scene);
  const auto actual = Compare(scene, grid, options, name);
  if (Hexes(grid).Types.empty() && !options.Opaque)
    Empty(actual);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto zero = scene.render();
  VISKORES_TEST_ASSERT(zero.Depths == actual.Depths, "Zero opacity lost rectilinear entry depth");
  return actual;
}
// Independent physical-coordinate trilinear/ray/lattice oracle. It does not
// invoke a cell inverse, connectivity traversal, or the renderer's ownership code.
void Analytic(const Grid& grid, const Options& options, const Image& image)
{
  VISKORES_TEST_ASSERT(!options.Perspective && !options.Transformed && !options.CustomCamera &&
                         !options.Opaque,
                       "Invalid analytic camera");
  const auto nx = grid.Axes[0].size(), ny = grid.Axes[1].size();
  double low[3] = { INFINITY, INFINITY, INFINITY }, high[3] = { -INFINITY, -INFINITY, -INFINITY };
  std::size_t id = 0;
  for (std::size_t k = 0; k + 1 < grid.Axes[2].size(); ++k)
    for (std::size_t j = 0; j + 1 < ny; ++j)
      for (std::size_t i = 0; i + 1 < nx; ++i, ++id)
        if (grid.Ghosts.empty() || grid.Ghosts[id] == 0)
        {
          const std::size_t at[] = { i, j, k };
          for (int a = 0; a < 3; ++a)
          {
            low[a] = std::min(low[a], double(grid.Axes[a][at[a]]));
            high[a] = std::max(high[a], double(grid.Axes[a][at[a] + 1]));
          }
        }
  double diagonal = 0.;
  for (int a = 0; a < 3; ++a)
    diagonal += (high[a] - low[a]) * (high[a] - low[a]);
  const double step = options.Spacing > 0.f ? options.Spacing : float(std::sqrt(diagonal) / 200.);
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto pixel = y * Width + x;
      const double dx = (2. * x / Width - 1.) * double(ViewHeight) * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * double(ViewHeight) / 2.;
      const double px = CameraX + dx, py = CameraY + dy;
      const auto ix =
        std::upper_bound(grid.Axes[0].begin(), grid.Axes[0].end(), px) - grid.Axes[0].begin() - 1;
      const auto iy =
        std::upper_bound(grid.Axes[1].begin(), grid.Axes[1].end(), py) - grid.Axes[1].begin() - 1;
      double entry = INFINITY;
      viskores::Vec4f_64 color(0.);
      bool ambiguous = false;
      if (ix >= 0 && iy >= 0 && ix < long(nx) - 1 && iy < long(ny) - 1)
        for (int k = int(grid.Axes[2].size()) - 2; k >= 0; --k)
        {
          const auto cell =
            std::size_t(ix) + (nx - 1) * (std::size_t(iy) + (ny - 1) * std::size_t(k));
          if (!grid.Ghosts.empty() && grid.Ghosts[cell] != 0)
            continue;
          const double begin = std::max(double(options.Near), 4. - grid.Axes[2][k + 1]);
          const double end = std::min(double(options.Far), 4. - grid.Axes[2][k]);
          if (!(begin < end))
            continue;
          entry = std::min(entry, begin);
          const double phase = begin / step, exitPhase = end / step;
          ambiguous = ambiguous ||
            (std::abs(phase - std::round(phase)) < 1.e-4 &&
             std::abs(phase - std::round(phase)) > 1.e-10) ||
            (std::abs(exitPhase - std::round(exitPhase)) < 1.e-4 &&
             std::abs(exitPhase - std::round(exitPhase)) > 1.e-10);
          for (int sample = int(std::ceil(phase)); sample * step < end; ++sample)
          {
            double value =
              options.CellData ? grid.Cell[cell] : NativeValue(px, py, 4. - sample * step);
            const double scaled =
              std::clamp(value / options.RangeHigh, 0., 1.) * (options.CellData ? 2. : 255.);
            if (!options.CellData && std::abs(scaled - std::round(scaled)) < 2.e-5)
              ambiguous = true;
            const int bin = int(scaled);
            viskores::Vec3f_64 rgb;
            if (options.CellData)
              rgb = bin == 0
                ? viskores::Vec3f_64(0, 0, 1)
                : (bin == 1 ? viskores::Vec3f_64(0, 1, 0) : viskores::Vec3f_64(1, 0, 0));
            else
            {
              const double t = double(bin) / 255.;
              rgb = { t, 1. - t, .2 };
            }
            const double alpha = (1. - std::pow(.8, step)) * (1. - color[3]);
            for (int c = 0; c < 3; ++c)
              color[c] += alpha * rgb[c];
            color[3] += alpha;
          }
        }
      const bool hit = std::isfinite(entry);
      VISKORES_TEST_ASSERT(std::isfinite(image.Depths[pixel]) == hit,
                           "Rectilinear analytic hit mask mismatch at ",
                           pixel);
      if (hit)
      {
        const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
        const double error = std::abs(image.Depths[pixel] - depth);
        MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, error);
        VISKORES_TEST_ASSERT(error < 3.e-5, "Rectilinear analytic depth mismatch");
      }
      if (!ambiguous)
        for (int c = 0; c < 4; ++c)
        {
          const double error = std::abs(image.Colors[pixel][c] - color[c]);
          MaxAnalyticColorError = std::max(MaxAnalyticColorError, error);
          VISKORES_TEST_ASSERT(error < 3.e-5,
                               "Rectilinear physical-interpolation oracle mismatch pixel ",
                               pixel,
                               " expected ",
                               color,
                               " got ",
                               image.Colors[pixel]);
        }
      ++AnalyticRays;
    }
}
void UpdatesAndInvalid(anari_cpp::Device device, bool cellData)
{
  auto grid = Fixture();
  Options o;
  o.CellData = cellData;
  o.Spacing = 0.f;
  Scene scene(device);
  SetGrid(device, scene.Field, grid, cellData);
  Configure(scene, o);
  const std::string prefix = cellData ? "updates-cell-" : "updates-vertex-";
  Compare(scene, grid, o, prefix + "initial");
  auto axis = anari_cpp::newArray1D(device, ANARI_FLOAT32, grid.Axes[0].size());
  auto* p = anari_cpp::map<float>(device, axis);
  std::copy(grid.Axes[0].begin(), grid.Axes[0].end(), p);
  anari_cpp::unmap(device, axis);
  anari_cpp::setParameter(device, scene.Field, "axis.x", axis);
  anari_cpp::commitParameters(device, scene.Field);
  grid.Axes[0][1] = -.625f;
  p = anari_cpp::map<float>(device, axis);
  p[1] = grid.Axes[0][1];
  anari_cpp::unmap(device, axis);
  Compare(scene, grid, o, prefix + "axis-unmap");
  auto& values = cellData ? grid.Cell : grid.Vertex;
  auto data = anari_cpp::newArray1D(device, ANARI_FLOAT32, values.size());
  p = anari_cpp::map<float>(device, data);
  std::copy(values.begin(), values.end(), p);
  anari_cpp::unmap(device, data);
  anari_cpp::setParameter(device, scene.Field, cellData ? "cell.data" : "vertex.data", data);
  anari_cpp::commitParameters(device, scene.Field);
  p = anari_cpp::map<float>(device, data);
  for (std::size_t i = 0; i < values.size(); ++i)
    p[i] = values[i] = .75f;
  anari_cpp::unmap(device, data);
  Compare(scene, grid, o, prefix + "data-unmap");
  grid.Ghosts.assign(grid.Cell.size(), 0);
  auto mask = anari_cpp::newArray1D(device, ANARI_UINT8, grid.Ghosts.size());
  auto* m = anari_cpp::map<unsigned char>(device, mask);
  std::fill(m, m + grid.Ghosts.size(), 0);
  anari_cpp::unmap(device, mask);
  anari_cpp::setParameter(device, scene.Field, "viskores.cellGhost", mask);
  anari_cpp::commitParameters(device, scene.Field);
  for (int stage = 0; stage < 3; ++stage)
  {
    m = anari_cpp::map<unsigned char>(device, mask);
    for (std::size_t i = 0; i < grid.Ghosts.size(); ++i)
      m[i] = grid.Ghosts[i] = stage == 0 ? (i % 3 == 1 ? 255 : 0) : (stage == 1 ? 255 : 0);
    anari_cpp::unmap(device, mask);
    Compare(scene, grid, o, prefix + "mask-unmap-" + std::to_string(stage));
  }
  anari_cpp::unsetParameter(device, scene.Field, "viskores.cellGhost");
  anari_cpp::commitParameters(device, scene.Field);
  grid.Ghosts.clear();
  Compare(scene, grid, o, prefix + "mask-unset");
  auto invalid = [&](const Grid& bad)
  {
    SetGrid(device, scene.Field, bad, cellData);
    Valid(scene, false);
    Empty(scene.render());
    SetGrid(device, scene.Field, grid, cellData);
    Compare(scene, grid, o, prefix + "recovery");
  };
  auto bad = grid;
  bad.Axes[0][1] = bad.Axes[0][0];
  invalid(bad);
  bad = grid;
  std::reverse(bad.Axes[1].begin(), bad.Axes[1].end());
  invalid(bad);
  bad = grid;
  bad.Axes[2] = { 0.f };
  invalid(bad);
  bad = grid;
  bad.Axes[2][1] = std::numeric_limits<float>::quiet_NaN();
  invalid(bad);
  bad = grid;
  (cellData ? bad.Cell : bad.Vertex).pop_back();
  invalid(bad);
  bad = grid;
  (cellData ? bad.Cell : bad.Vertex)[0] = std::numeric_limits<float>::infinity();
  invalid(bad);
  bad = grid;
  bad.Ghosts.assign(grid.Cell.size() - 1, 0);
  invalid(bad);
  bad = grid;
  bad.Ghosts.assign(grid.Cell.size() + 1, 0);
  invalid(bad);
  const std::vector<double> wrongAxis(grid.Axes[0].begin(), grid.Axes[0].end());
  anari_cpp::setParameterArray1D(device, scene.Field, "axis.x", wrongAxis.data(), wrongAxis.size());
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  SetGrid(device, scene.Field, grid, cellData);
  const std::vector<float> wrongMask(grid.Cell.size(), 0.f);
  anari_cpp::setParameterArray1D(
    device, scene.Field, "viskores.cellGhost", wrongMask.data(), wrongMask.size());
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  SetGrid(device, scene.Field, grid, cellData);
  const std::vector<unsigned int> wrongScalars(values.size(), 0);
  anari_cpp::setParameterArray1D(device,
                                 scene.Field,
                                 cellData ? "cell.data" : "vertex.data",
                                 wrongScalars.data(),
                                 wrongScalars.size());
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  SetGrid(device, scene.Field, grid, cellData);
  anari_cpp::unsetParameter(device, scene.Field, "axis.y");
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  SetGrid(device, scene.Field, grid, cellData);
  anari_cpp::unsetParameter(device, scene.Field, "vertex.data");
  anari_cpp::unsetParameter(device, scene.Field, "cell.data");
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  SetGrid(device, scene.Field, grid, cellData);
  grid.Axes[0].insert(grid.Axes[0].begin() + 2, -.25f);
  Values(grid);
  SetGrid(device, scene.Field, grid, cellData);
  Compare(scene, grid, o, prefix + "dimensions-replaced");
  anari_cpp::release(device, axis);
  anari_cpp::release(device, data);
  anari_cpp::release(device, mask);
}
void Formats(anari_cpp::Device device)
{
  for (bool cell : { false, true })
    for (int type = 0; type < 4; ++type)
    {
      auto grid = Fixture();
      grid.Ghosts.assign(grid.Cell.size(), 0);
      grid.Ghosts[4] = 2;
      Scene scene(device);
      SetGrid(device, scene.Field, grid, cell);
      Options o;
      o.CellData = cell;
      Configure(scene, o);
      auto& values = cell ? grid.Cell : grid.Vertex;
      const char* name = cell ? "cell.data" : "vertex.data";
      if (type == 0)
      {
        const std::vector<double> data(values.begin(), values.end());
        anari_cpp::setParameterArray1D(device, scene.Field, name, data.data(), data.size());
      }
      else if (type == 1)
      {
        std::vector<unsigned char> data;
        for (auto& v : values)
        {
          data.push_back(static_cast<unsigned char>(std::round(v * 255.f)));
          v = float(data.back()) / 255.f;
        }
        auto array = anari_cpp::newArray1D(device, ANARI_UFIXED8, data.size());
        auto* p = anari_cpp::map<unsigned char>(device, array);
        std::copy(data.begin(), data.end(), p);
        anari_cpp::unmap(device, array);
        anari_cpp::setAndReleaseParameter(device, scene.Field, name, array);
      }
      else
      {
        const float scale = type == 2 ? 32767.f : 65535.f;
        if (type == 2)
        {
          std::vector<short> data;
          for (auto& v : values)
          {
            v -= .25f;
            data.push_back(short(std::round(v * scale)));
            v = std::max(-1.f, float(data.back()) / scale);
          }
          auto array = anari_cpp::newArray1D(device, ANARI_FIXED16, data.size());
          auto* p = anari_cpp::map<short>(device, array);
          std::copy(data.begin(), data.end(), p);
          anari_cpp::unmap(device, array);
          anari_cpp::setAndReleaseParameter(device, scene.Field, name, array);
        }
        else
        {
          std::vector<unsigned short> data;
          for (auto& v : values)
          {
            data.push_back(static_cast<unsigned short>(std::round(v * scale)));
            v = float(data.back()) / scale;
          }
          auto array = anari_cpp::newArray1D(device, ANARI_UFIXED16, data.size());
          auto* p = anari_cpp::map<unsigned short>(device, array);
          std::copy(data.begin(), data.end(), p);
          anari_cpp::unmap(device, array);
          anari_cpp::setAndReleaseParameter(device, scene.Field, name, array);
        }
      }
      anari_cpp::commitParameters(device, scene.Field);
      Compare(scene,
              grid,
              o,
              std::string("format-") + (cell ? "cell-" : "vertex-") + std::to_string(type));
    }
}
void RegularTests(anari_cpp::Device device)
{
  for (bool perspective : { false, true })
    for (bool automatic : { false, true })
      for (int mask = 0; mask < 5; ++mask)
      {
        auto grid = Fixture(true);
        if (mask)
          grid.Ghosts.assign(grid.Cell.size(), 0);
        if (mask == 2)
          grid.Ghosts[3] = 255;
        if (mask == 3)
          for (std::size_t i = grid.Cell.size() / 2; i < grid.Cell.size(); ++i)
            grid.Ghosts[i] = 2;
        if (mask == 4)
          std::fill(grid.Ghosts.begin(), grid.Ghosts.end(), 255);
        Options o;
        o.Perspective = perspective;
        o.Spacing = automatic ? 0.f : .07f;
        const auto image =
          RunCase(device,
                  grid,
                  std::string(perspective ? "perspective" : "orthographic") +
                    (automatic ? "-auto" : "-explicit") + "-mask-" + std::to_string(mask),
                  o);
        if (!perspective)
          Analytic(grid, o, image);
        if (perspective && !automatic && mask < 2)
        {
          // For this camera, pixel (57,36) exits the +x face at lattice
          // index 63 and enters at index 44: exactly 19 samples, not 20.
          const auto alpha = 1. - std::pow(.8, 19. * double(o.Spacing));
          VISKORES_TEST_ASSERT(std::abs(image.Colors[36 * Width + 57][3] - alpha) < 3.e-5,
                               "Uniform outer face must exclude the endpoint sample");
        }
      }
  const auto* ghostTypes =
    static_cast<const ANARIDataType*>(anariGetParameterInfo(device,
                                                            ANARI_SPATIAL_FIELD,
                                                            "structuredRegular",
                                                            "viskores.cellGhost",
                                                            ANARI_ARRAY1D,
                                                            "elementType",
                                                            ANARI_DATA_TYPE_LIST));
  VISKORES_TEST_ASSERT(ghostTypes && ghostTypes[0] == ANARI_UINT8,
                       "Uniform ghost schema must expose UInt8 masks");
  const auto* dataTypes =
    static_cast<const ANARIDataType*>(anariGetParameterInfo(device,
                                                            ANARI_SPATIAL_FIELD,
                                                            "structuredRegular",
                                                            "data",
                                                            ANARI_ARRAY3D,
                                                            "elementType",
                                                            ANARI_DATA_TYPE_LIST));
  VISKORES_TEST_ASSERT(dataTypes, "Uniform field schema must retain its standard data parameter");
  auto grid = Fixture(true);
  grid.Ghosts.assign(grid.Cell.size(), 0);
  grid.Ghosts[3] = 255;
  for (bool perspective : { false, true })
  {
    Options o;
    o.Perspective = perspective;
    o.Transformed = true;
    RunCase(device, grid, perspective ? "transformed-perspective" : "transformed-orthographic", o);
    o.Transformed = false;
    o.Opaque = true;
    RunCase(device, grid, perspective ? "opaque-perspective" : "opaque-orthographic", o);
    o.Opaque = false;
    o.Near = 3.5f;
    o.Far = 4.5f;
    RunCase(device, grid, perspective ? "clipped-perspective" : "clipped-orthographic", o);
  }
  Scene scene(device);
  Options o;
  o.Spacing = 0.f;
  SetGrid(device, scene.Field, grid);
  Configure(scene, o);
  Compare(scene, grid, o, "updates-initial");
  auto mask = anari_cpp::newArray1D(device, ANARI_UINT8, grid.Ghosts.size());
  anari_cpp::setParameter(device, scene.Field, "viskores.cellGhost", mask);
  auto update = [&]()
  {
    auto* values = anari_cpp::map<unsigned char>(device, mask);
    std::copy(grid.Ghosts.begin(), grid.Ghosts.end(), values);
    anari_cpp::unmap(device, mask);
  };
  update();
  anari_cpp::commitParameters(device, scene.Field);
  std::fill(grid.Ghosts.begin(), grid.Ghosts.end(), 255);
  update();
  Empty(Compare(scene, grid, o, "updates-all-ghost"));
  std::fill(grid.Ghosts.begin(), grid.Ghosts.end(), 0);
  update();
  Compare(scene, grid, o, "updates-fast-path-restored");
  grid.Ghosts[0] = 2;
  update();
  Compare(scene, grid, o, "updates-mask-restored");
  auto array = anari_cpp::newArray3D(device, ANARI_FLOAT32, 3, 3, 3);
  auto* values = anari_cpp::map<float>(device, array);
  std::fill(values, values + grid.Vertex.size(), .75f);
  anari_cpp::unmap(device, array);
  anari_cpp::setParameter(device, scene.Field, "data", array);
  anari_cpp::commitParameters(device, scene.Field);
  std::fill(grid.Vertex.begin(), grid.Vertex.end(), .75f);
  Compare(scene, grid, o, "updates-scalars");
  values = anari_cpp::map<float>(device, array);
  std::fill(values, values + grid.Vertex.size(), .25f);
  anari_cpp::unmap(device, array);
  std::fill(grid.Vertex.begin(), grid.Vertex.end(), .25f);
  Compare(scene, grid, o, "updates-array-unmap");
  // Validate bad masks, including after an all-zero mask and on a populated frame.
  const std::vector<float> wrongType(grid.Ghosts.size(), 0.f);
  anari_cpp::setParameterArray1D(
    device, scene.Field, "viskores.cellGhost", wrongType.data(), wrongType.size());
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  anari_cpp::setParameterArray1D(
    device, scene.Field, "viskores.cellGhost", grid.Ghosts.data(), grid.Ghosts.size() - 1);
  anari_cpp::commitParameters(device, scene.Field);
  Valid(scene, false);
  Empty(scene.render());
  anari_cpp::setParameter(device, scene.Field, "viskores.cellGhost", mask);
  anari_cpp::commitParameters(device, scene.Field);
  Compare(scene, grid, o, "updates-invalid-recovery");
  grid.Ghosts.clear();
  anari_cpp::unsetParameter(device, scene.Field, "viskores.cellGhost");
  anari_cpp::commitParameters(device, scene.Field);
  Compare(scene, grid, o, "updates-mask-removed");
  // Source coordinates belonging only to excluded layers cannot expand sampling bounds.
  grid = Fixture(true);
  grid.Axes[2] = { -1.f, 0.f, 1.f, 2.f, 3.f, 4.f, 5.f, 6.f };
  Values(grid);
  grid.Ghosts.assign(grid.Cell.size(), 255);
  std::fill(grid.Ghosts.begin(), grid.Ghosts.begin() + 8, 0);
  RunCase(device, grid, "exterior-ghost-layers", o);
  anari_cpp::release(device, array);
  anari_cpp::release(device, mask);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/structured-ghost/metrics.txt");
  std::ofstream metrics(path);
  metrics << "comparisons " << Comparisons << "\nanalyticRays " << AnalyticRays << "\nmaxRGBA "
          << MaxColorError << "\nmaxDepth " << MaxDepthError << "\nmaxAnalyticRGBA "
          << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save structured ghost metrics");
}
void AutomaticAMRSerialTests(anari_cpp::Device device)
{
  for (bool regular : { false, true })
    for (bool cell : { false, true })
      for (bool perspective : { false, true })
        for (bool automatic : { false, true })
          for (bool thirdLevel : { false, true })
          {
            if (regular && cell)
              continue;
            RegularFields = regular;
            Grid coarse, fine, finest;
            for (int a = 0; a < 3; ++a)
            {
              coarse.Axes[a] =
                regular ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.5f, .5f, 1 };
              fine.Axes[a] =
                regular ? std::vector<float>{ -1, -.5f, 0 } : std::vector<float>{ -.5f, 0, .5f };
              finest.Axes[a] = regular ? std::vector<float>{ -1, -.75f, -.5f }
                                       : std::vector<float>{ -.5f, -.25f, 0 };
            }
            Values(coarse);
            Values(fine);
            Values(finest);
            std::fill(coarse.Cell.begin(), coarse.Cell.end(), 0.f);
            std::fill(fine.Cell.begin(), fine.Cell.end(), 1.f);
            std::fill(finest.Cell.begin(), finest.Cell.end(), .5f);
            Scene parent(device), child(device), leaf(device), reference(device, false);
            Options options;
            options.CellData = cell;
            options.Perspective = perspective;
            options.Spacing = automatic ? 0.f : .07f;
            SetGrid(device, parent.Field, coarse, cell);
            SetGrid(device, child.Field, fine, cell);
            SetGrid(device, leaf.Field, finest, cell);
            Configure(parent, options);
            Configure(child, options);
            Configure(leaf, options);
            const anari_cpp::Volume volumes[] = { parent.Volume, child.Volume, leaf.Volume };
            for (uint32_t level = 0; level < (thirdLevel ? 3u : 2u); ++level)
            {
              anari_cpp::setParameter(device, volumes[level], "viskores.amr.group", uint32_t(6));
              anari_cpp::setParameter(device, volumes[level], "viskores.amr.level", level);
              anari_cpp::commitParameters(device, volumes[level]);
            }
            anari_cpp::setParameterArray1D(
              device, parent.World, "volume", volumes, thirdLevel ? 3 : 2);
            anari_cpp::commitParameters(device, parent.World);
            // The source above has no covered-cell masks. Only the reference
            // removes the known coarse cells before constructing native hexes.
            coarse.Ghosts.assign(coarse.Cell.size(), 0);
            coarse.Ghosts[regular ? 0 : 13] = 255;
            if (thirdLevel)
            {
              fine.Ghosts.assign(8, 0);
              fine.Ghosts[0] = 255;
            }
            auto mesh = Hexes(coarse);
            for (const auto& grid :
                 (thirdLevel ? std::vector<Grid>{ fine, finest } : std::vector<Grid>{ fine }))
            {
              const auto patch = Hexes(grid);
              const auto offset = unsigned(mesh.Points.size()),
                         start = unsigned(mesh.Indices.size());
              mesh.Points.insert(mesh.Points.end(), patch.Points.begin(), patch.Points.end());
              mesh.Values.insert(mesh.Values.end(), patch.Values.begin(), patch.Values.end());
              mesh.CellValues.insert(
                mesh.CellValues.end(), patch.CellValues.begin(), patch.CellValues.end());
              mesh.Types.insert(mesh.Types.end(), patch.Types.begin(), patch.Types.end());
              for (auto id : patch.Indices)
                mesh.Indices.push_back(offset + id);
              for (auto id : patch.Starts)
                mesh.Starts.push_back(start + id);
            }
            SetMesh(device, reference.Field, mesh, cell);
            Configure(reference, options);
            // Use the MPI harness backdrop and depth scale for cross-build previews.
            auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
            anari_cpp::setParameter(
              device, renderer, "background", viskores::Vec4f_32(.02f, .025f, .04f, .2f));
            anari_cpp::commitParameters(device, renderer);
            for (auto frame : { parent.Frame, reference.Frame })
            {
              anari_cpp::setParameter(device, frame, "renderer", renderer);
              anari_cpp::commitParameters(device, frame);
            }
            anari_cpp::release(device, renderer);
            const auto actual = parent.render(), expected = reference.render();
            bool error = true;
            anari_cpp::getProperty(device, parent.Frame, "viskores.mpi.error", error);
            VISKORES_TEST_ASSERT(!error, "Automatic AMR Serial frame failed");
            Equal(expected, actual);
            ++Comparisons;
            const auto name = std::string("auto-amr-") + (regular ? "regular-" : "rectilinear-") +
              (cell ? "cell-" : "vertex-") + (perspective ? "perspective-" : "orthographic-") +
              (automatic ? "auto-" : "explicit-") + (thirdLevel ? "three" : "two");
            Save(name + "-actual", actual, 0.f, 7.f);
            Save(name + "-reference", expected, 0.f, 7.f);
            anari_cpp::setParameter(device, child.Volume, "viskores.amr.level", uint32_t(0));
            anari_cpp::commitParameters(device, child.Volume);
            const auto rejected = parent.render();
            anari_cpp::getProperty(device, parent.Frame, "viskores.mpi.error", error);
            VISKORES_TEST_ASSERT(error, "Same-level overlap must reject in a non-MPI build");
            for (std::size_t i = 0; i < rejected.Depths.size(); ++i)
              VISKORES_TEST_ASSERT(
                rejected.Depths[i] == viskores::Infinity32() &&
                  rejected.Colors[i] == rejected.Colors[0],
                "Rejected AMR frame must clear geometry and preserve only the backdrop");
            anari_cpp::setParameter(device, child.Volume, "viskores.amr.level", uint32_t(1));
            anari_cpp::commitParameters(device, child.Volume);
            Equal(expected, parent.render());
          }
  RegularFields = false;
  const auto path = viskores::cont::testing::Testing::WriteDirPath(
    "interop/anari/rectilinear-volume/auto-amr-serial-metrics.txt");
  std::ofstream metrics(path);
  metrics << "comparisons " << Comparisons << "\nmaxRGBA " << MaxColorError << "\nmaxDepth "
          << MaxDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save Serial AMR metrics");
}

void RunTests()
{
  requireViskoresTestDevice();
  auto device = loadANARIDevice();
  if (AutomaticAMRSerial)
  {
    AutomaticAMRSerialTests(device);
    anari_cpp::release(device, device);
    return;
  }
  if (RegularFields)
  {
    RegularTests(device);
    anari_cpp::release(device, device);
    return;
  }
  bool found = false;
  for (auto types = anariGetObjectSubtypes(device, ANARI_SPATIAL_FIELD); *types; ++types)
  {
    found = found || std::string(*types) == "viskores.structuredRectilinear";
    VISKORES_TEST_ASSERT(std::string(*types) != "viskores_structuredRectilinear",
                         "Private query identifier leaked through public subtype enumeration");
  }
  VISKORES_TEST_ASSERT(found, "Approved rectilinear subtype is missing from metadata");
  const auto* parameters =
    static_cast<const ANARIParameter*>(anariGetObjectInfo(device,
                                                          ANARI_SPATIAL_FIELD,
                                                          "viskores.structuredRectilinear",
                                                          "parameter",
                                                          ANARI_PARAMETER_LIST));
  VISKORES_TEST_ASSERT(parameters, "Missing public rectilinear parameter metadata");
  const auto* elementTypes =
    static_cast<const ANARIDataType*>(anariGetParameterInfo(device,
                                                            ANARI_SPATIAL_FIELD,
                                                            "viskores.structuredRectilinear",
                                                            "axis.x",
                                                            ANARI_ARRAY1D,
                                                            "elementType",
                                                            ANARI_DATA_TYPE_LIST));
  VISKORES_TEST_ASSERT(elementTypes && elementTypes[0] == ANARI_FLOAT32,
                       "Public rectilinear axis metadata must expose Float32");
  for (bool uniform : { false, true })
    for (bool cell : { false, true })
      for (bool perspective : { false, true })
        for (bool automatic : { false, true })
          for (int mask = 0; mask < 5; ++mask)
          {
            auto grid = Fixture(uniform);
            Options o;
            o.CellData = cell;
            o.Perspective = perspective;
            o.Spacing = automatic ? 0.f : Step;
            if (mask > 0)
              grid.Ghosts.assign(grid.Cell.size(), 0);
            if (mask == 2)
              grid.Ghosts[grid.Cell.size() / 2] = 255;
            if (mask == 3)
              for (std::size_t i = grid.Cell.size() * 2 / 3; i < grid.Cell.size(); ++i)
                grid.Ghosts[i] = 2;
            if (mask == 4)
              std::fill(grid.Ghosts.begin(), grid.Ghosts.end(), 255);
            const auto name = std::string(uniform ? "uniform" : "nonuniform") +
              (cell ? "-cell" : "-vertex") + (perspective ? "-perspective" : "-orthographic") +
              (automatic ? "-auto" : "-explicit") + "-mask-" + std::to_string(mask);
            const auto image = RunCase(device, grid, name, o);
            if (!perspective)
              Analytic(grid, o, image);
          }
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
    {
      auto grid = Fixture();
      grid.Ghosts.assign(grid.Cell.size(), 0);
      grid.Ghosts[4] = 255;
      Options o;
      o.CellData = cell;
      o.Perspective = perspective;
      o.Transformed = true;
      RunCase(device,
              grid,
              std::string("transformed-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              o);
      o.Transformed = false;
      o.Opaque = true;
      RunCase(device,
              grid,
              std::string("opaque-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              o);
      o.Opaque = false;
      o.Near = 3.5f;
      o.Far = 4.5f;
      RunCase(device,
              grid,
              std::string("clipped-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              o);
      o.CustomCamera = true;
      o.Position = { 0, 0, 0 };
      o.Near = .01f;
      o.Far = 100.f;
      RunCase(device,
              grid,
              std::string("inside-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              o);
    }
  auto distant = Fixture();
  distant.Axes[2].back() = 300.f;
  Values(distant);
  distant.Ghosts.assign(distant.Cell.size(), 0);
  for (std::size_t i = distant.Cell.size() * 2 / 3; i < distant.Cell.size(); ++i)
    distant.Ghosts[i] = 255;
  Options automatic;
  automatic.Spacing = 0.f;
  const auto far = RunCase(device, distant, "ghost-only-outlier", automatic);
  Analytic(distant, automatic, far);
  // Exactly on internal x/y faces: canonical world +x/+y selects the higher-index cell.
  auto boundary = Fixture();
  Options b;
  b.CellData = true;
  b.CustomCamera = true;
  b.Position = { .25f, .625f, 4 };
  const auto edge = RunCase(device, boundary, "internal-shared-edge", b);
  const auto center = Height / 2 * Width + Width / 2;
  VISKORES_TEST_ASSERT(
    test_equal(edge.Colors[center], viskores::Vec4f_32(.36f, 0, 0, .36f), 3.e-5f) &&
      edge.Depths[center] == 3.f,
    "World +x/+y must select the red higher-index column on this shared edge");
  boundary.Ghosts.assign(boundary.Cell.size(), 0);
  for (std::size_t i = 0; i < boundary.Cell.size(); ++i)
    if (i % 3 == 2)
      boundary.Ghosts[i] = 255;
  const auto excluded = RunCase(device, boundary, "internal-shared-edge-masked-owner", b);
  VISKORES_TEST_ASSERT(excluded.Colors[center] == viskores::Vec4f_32(0.f) &&
                         excluded.Depths[center] == viskores::Infinity32(),
                       "Masking the edge owner must preserve exterior half-open grazing semantics");
  {
    Scene precedence(device);
    auto both = Fixture();
    SetGrid(device, precedence.Field, both, false, true);
    Configure(precedence, automatic);
    Compare(precedence, both, automatic, "vertex-precedence");
  }
  Formats(device);
  UpdatesAndInvalid(device, false);
  UpdatesAndInvalid(device, true);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/rectilinear-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "comparisons " << Comparisons << "\nanalyticRays " << AnalyticRays << "\nmaxRGBA "
          << MaxColorError << "\nmaxDepth " << MaxDepthError << "\nmaxAnalyticRGBA "
          << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save rectilinear metrics");
  anari_cpp::release(device, device);
}
}
int UnitTestANARIRectilinearVolume(int argc, char* argv[])
{
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--structured-ghosts") == 0 || std::strcmp(argv[i], "--auto-amr") == 0)
    {
      AutomaticAMRSerial = std::strcmp(argv[i], "--auto-amr") == 0;
      RegularFields = !AutomaticAMRSerial;
      for (int j = i; j < argc; ++j)
        argv[j] = argv[j + 1];
      --argc;
      --i;
    }
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
