//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#include "ANARITestCommon.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <viskores/rendering/raytracing/Logger.h>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <mpi.h>
#include <numeric>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
bool RegularFields = false;
bool AMRBenchmark = false, AMRCacheChecks = false;
bool AmrOnly = false, AmrSerial = false, AutomaticAMR = false;
constexpr unsigned int Width = 96, Height = 72;
constexpr float Opacity = .2f, CameraX = .37f, CameraY = .13f, ViewHeight = 3.2f;
int WorldSize = 1;
bool ProfileRectilinear = false;
void ProfileStage(MPI_Comm comm,
                  const std::string& name,
                  const char* stage,
                  std::chrono::steady_clock::time_point& start)
{
  if (!ProfileRectilinear)
    return;
  const auto now = std::chrono::steady_clock::now();
  int rank = 0;
  MPI_Comm_rank(comm, &rank);
  if (rank == 0)
    std::cerr << "rectilinear case=" << name << " stage=" << stage
              << " seconds=" << std::chrono::duration<double>(now - start).count() << std::endl;
  start = now;
}
double MaxAnalyticColorError = 0., MaxAnalyticDepthError = 0.;
std::size_t AnalyticRays = 0;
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
        grid.Cell.push_back(float((k + 2 * i + j) % 3) * .5f);
}
Grid Fixture(bool uniform = false)
{
  Grid grid;
  grid.Axes[0] =
    uniform ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.875f, .25f, 1 };
  grid.Axes[1] =
    uniform ? std::vector<float>{ -1, 0, 1 } : std::vector<float>{ -1, -.5f, .625f, 1 };
  grid.Axes[2] = { -1, -.875f, -.5f, -.125f, .25f, .625f, 1 };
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
void CheckAll(MPI_Comm comm, bool ok, const char* message)
{
  int local = ok ? 1 : 0, global = 0;
  MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(global != 0, message);
}
viskores::Vec3f_32 TransformPoint(const viskores::Vec3f_32& point)
{
  return { 1.25f * point[1] + .125f, -.75f * point[0], .5f * point[2] + .125f };
}
anari_cpp::Volume Transfer(anari_cpp::Device device,
                           anari_cpp::SpatialField field,
                           bool cellData,
                           float step,
                           bool transparent = false,
                           float unitDistance = 1.f,
                           float rangeHigh = 1.f)
{
  auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);
  std::vector<viskores::Vec3f_32> colors;
  if (cellData)
    colors = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  else
    for (int i = 0; i < 256; ++i)
    {
      const float t = float(i) / 255.f;
      colors.emplace_back(t, 1.f - t, .2f);
    }
  anari_cpp::setParameterArray1D(device, volume, "color", colors.data(), colors.size());
  anari_cpp::setParameter(device, volume, "opacity", transparent ? 0.f : Opacity);
  anari_cpp::setParameter(device, volume, "unitDistance", unitDistance);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  const float range[] = { 0.f, cellData ? 1.f : rangeHigh };
  anariSetParameter(device, volume, "valueRange", ANARI_FLOAT32_BOX1, range);
  anari_cpp::commitParameters(device, volume);
  return volume;
}
anari_cpp::Volume MakeVolume(anari_cpp::Device device,
                             const Grid& grid,
                             bool cell,
                             float step,
                             bool transparent = false,
                             anari_cpp::SpatialField* retained = nullptr)
{
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(
    device, RegularFields ? "structuredRegular" : "viskores.structuredRectilinear");
  SetGrid(device, field, grid, cell);
  if (retained)
  {
    *retained = field;
    anariRetain(device, field);
  }
  return Transfer(device, field, cell, step, transparent);
}
anari_cpp::Volume MakeHexVolume(anari_cpp::Device device,
                                const Grid& grid,
                                bool cell,
                                float step,
                                bool transformed,
                                bool transparent)
{
  auto mesh = Hexes(grid);
  if (transformed)
    for (auto& p : mesh.Points)
      p = TransformPoint(p);
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
  SetMesh(device, field, mesh, cell);
  return Transfer(device, field, cell, step, transparent);
}
anari_cpp::Surface Surface(anari_cpp::Device device)
{
  const viskores::Vec3f_32 p[] = {
    { -.7f, -.8f, 0.f }, { .7f, -.8f, 0.f }, { .7f, .8f, 0.f }, { -.7f, .8f, 0.f }
  };
  const viskores::Vec3ui_32 t[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", p, 4);
  anari_cpp::setParameterArray1D(device, geometry, "primitive.index", t, 2);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.8f, .2f, .6f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  return surface;
}
anari_cpp::World World(anari_cpp::Device device,
                       const std::vector<anari_cpp::Volume>& volumes,
                       bool transformed,
                       bool surface)
{
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  if (!volumes.empty())
  {
    if (transformed)
    {
      auto group = anari_cpp::newObject<anari_cpp::Group>(device);
      anari_cpp::setParameterArray1D(device, group, "volume", volumes.data(), volumes.size());
      anari_cpp::commitParameters(device, group);
      auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
      anari_cpp::setAndReleaseParameter(device, instance, "group", group);
      const float matrix[] = { 0.f, -.75f, 0.f, 0.f, 1.25f, 0.f, 0.f,   0.f,
                               0.f, 0.f,   .5f, 0.f, .125f, 0.f, .125f, 1.f };
      anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
      anari_cpp::commitParameters(device, instance);
      anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
      anari_cpp::release(device, instance);
    }
    else
      anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  }
  if (surface)
  {
    auto object = Surface(device);
    anari_cpp::setParameterArray1D(device, world, "surface", &object, 1);
    anari_cpp::release(device, object);
  }
  anari_cpp::commitParameters(device, world);
  return world;
}
struct Options
{
  bool CellData = false, Perspective = false, Transformed = false, Opaque = false,
       Transparent = false;
  bool AllGhost = false, GhostOnlyRank = false, MultipleDomains = false, EmptyDomain = false,
       DistantGhost = false;
  bool CustomCamera = true, ImageOracle = false, BoundaryOracle = false;
  int Mode = 0, PartitionAxis = 2, Halo = 1, Shift = 0, OwnerRank = -1, View = 0;
  float Step = .125f, Near = .01f, Far = 1000.f, ViewHeight = 3.2f, DepthLow = 0.f, DepthHigh = 7.f,
        GhostOnlyStep = -1.f;
  viskores::Vec3f_32 Position{ CameraX, CameraY, 4 }, Direction{ 0, 0, -1 }, Up{ 0, 1, 0 };
  viskores::Vec4f_64 ExpectedColor{ 0. };
  double ExpectedDepth = 0.;
};
anari_cpp::Frame Frame(anari_cpp::Device device,
                       anari_cpp::World world,
                       MPI_Comm* comm,
                       bool perspective,
                       int view = 0,
                       float nearPlane = .01f,
                       const Options* options = nullptr)
{
  const unsigned int imageWidth = AMRBenchmark ? 16 : Width;
  const unsigned int imageHeight = AMRBenchmark ? 12 : Height;

  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, perspective ? "perspective" : "orthographic");
  const viskores::Vec3f_32 position = view == 1
    ? viskores::Vec3f_32(0.f, 0.f, -4.f)
    : (view == 2 ? viskores::Vec3f_32(4.f, 0.f, 0.f) : viskores::Vec3f_32(0.f, 0.f, 4.f));
  anari_cpp::setParameter(
    device, camera, "position", options && options->CustomCamera ? options->Position : position);
  anari_cpp::setParameter(
    device, camera, "direction", options && options->CustomCamera ? options->Direction : -position);
  anari_cpp::setParameter(device,
                          camera,
                          "up",
                          options && options->CustomCamera ? options->Up
                                                           : viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", options ? options->ViewHeight : 3.2f);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::setParameter(device, camera, "aspect", float(imageWidth) / imageHeight);
  anari_cpp::setParameter(device, camera, "near", nearPlane);
  anari_cpp::setParameter(device, camera, "far", options ? options->Far : 1000.f);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(
    device, renderer, "background", viskores::Vec4f_32(.02f, .025f, .04f, .2f));
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(imageWidth, imageHeight));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "viskores.mpi", comm != nullptr);
  if (comm)
  {
    void* pointer = comm;
    anari_cpp::setParameter(device, frame, "mpiCommunicator", pointer);
  }
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  return frame;
}
Image Render(anari_cpp::Device device, anari_cpp::Frame frame, bool root)
{
  const unsigned int imageWidth = AMRBenchmark ? 16 : Width;
  const unsigned int imageHeight = AMRBenchmark ? 12 : Height;

  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  Image image;
  if (root)
  {
    VISKORES_TEST_ASSERT(color.data && depth.data && color.width == imageWidth &&
                           depth.height == imageHeight,
                         "Missing MPI rectilinear channels");
    image.Colors.assign(color.data, color.data + imageWidth * imageHeight);
    image.Depths.assign(depth.data, depth.data + imageWidth * imageHeight);
  }
  else
    VISKORES_TEST_ASSERT(!color.data && !depth.data && color.width == 0 && depth.width == 0,
                         "Non-root must not map a local image as global output");
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  return image;
}
bool Equal(const Image& a, const Image& b, float& maxColor, float& maxDepth, std::size_t& masks)
{
  bool ok = a.Colors.size() == b.Colors.size() && a.Depths.size() == b.Depths.size();
  if (!ok)
    return false;
  for (std::size_t i = 0; i < a.Depths.size(); ++i)
  {
    const bool hit = std::isfinite(a.Depths[i]), other = std::isfinite(b.Depths[i]);
    masks += hit != other;
    if (hit && other)
      maxDepth = std::max(maxDepth, std::abs(a.Depths[i] - b.Depths[i]));
    ok = ok && (other || b.Depths[i] == viskores::Infinity32());
    for (int c = 0; c < 4; ++c)
    {
      ok = ok && std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]);
      maxColor = std::max(maxColor, std::abs(a.Colors[i][c] - b.Colors[i][c]));
    }
  }
  return ok && masks == 0 && maxColor < 3.e-5f && maxDepth < 3.e-5f;
}
bool Save(const std::string& name, const Image& image, float depthLow = 0.f, float depthHigh = 7.f)
{
  const unsigned int imageWidth = AMRBenchmark ? 16 : Width;
  const unsigned int imageHeight = AMRBenchmark ? 12 : Height;

  for (bool depth : { false, true })
  {
    std::vector<unsigned char> bytes(imageWidth * imageHeight * 4);
    for (unsigned int y = 0; y < imageHeight; ++y)
      for (unsigned int x = 0; x < imageWidth; ++x)
      {
        const auto i = y * imageWidth + x, out = ((imageHeight - y - 1) * imageWidth + x) * 4;
        auto color = image.Colors[i];
        if (depth)
        {
          const float t =
            viskores::Clamp((image.Depths[i] - depthLow) / (depthHigh - depthLow), 0.f, 1.f);
          color = std::isfinite(image.Depths[i]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                                 : viskores::Vec4f_32(.02f, .03f, .05f, 1.f);
        }
        else
        {
          color += viskores::Vec4f_32(.02f, .02f, .02f, 0.f) * (1.f - color[3]);
          for (int c = 0; c < 3; ++c)
            color[c] = color[c] <= .0031308f ? 12.92f * color[c]
                                             : 1.055f * std::pow(color[c], 1.f / 2.4f) - .055f;
        }
        for (int c = 0; c < 3; ++c)
          bytes[out + c] =
            static_cast<unsigned char>(255.f * viskores::Clamp(color[c], 0.f, 1.f) + .5f);
        bytes[out + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      std::string(AMRBenchmark      ? "interop/anari/amr-scalability/n"
                    : RegularFields ? "interop/anari/mpi-structured-ghost/n"
                                    : "interop/anari/mpi-rectilinear/n") +
      std::to_string(WorldSize) + "/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, imageWidth, imageHeight) != 0)
      return false;
  }
  return true;
}
// Independent physical-coordinate trilinear/ray/lattice oracle. It does not
// invoke a cell inverse, connectivity traversal, or the renderer's ownership code.
void Analytic(const Grid& grid, const Options& options, const Image& image)
{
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
  const double step = options.Step > 0.f ? options.Step : float(std::sqrt(diagonal) / 200.);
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
            const double scaled = std::clamp(value, 0., 1.) * (options.CellData ? 2. : 255.);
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
      color += viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - color[3]);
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
Grid Visible(Grid grid, const Options& options)
{
  if (options.AllGhost)
    grid.Ghosts.assign(grid.Cell.size(), 255);
  return grid;
}
// Crop along one axis for contiguous ownership. Mode 1 retains a full source
// grid and assigns cyclic cells through masks, exercising disconnected owners.
Grid Local(const Grid& global, int rank, int size, const Options& options, int domain = 0)
{
  const int active = options.GhostOnlyRank ? std::min(2, size) : size;
  const int axis = options.PartitionAxis, n = int(global.Axes[axis].size()) - 1;
  const bool participant = rank < active;
  const int core = participant ? (rank + options.Shift) % active : 0;
  const int lo = n * core / active, hi = n * (core + 1) / active;
  int begin = 0, end = n;
  if (options.Mode == 0 && participant && options.OwnerRank < 0)
  {
    begin = std::max(0, lo - options.Halo);
    end = std::min(n, hi + options.Halo);
  }
  Grid local;
  for (int a = 0; a < 3; ++a)
    local.Axes[a] = global.Axes[a];
  local.Axes[axis] =
    std::vector<float>(global.Axes[axis].begin() + begin, global.Axes[axis].begin() + end + 1);
  const auto gx = global.Axes[0].size(), gy = global.Axes[1].size();
  const auto nx = local.Axes[0].size(), ny = local.Axes[1].size();
  for (std::size_t k = 0; k < local.Axes[2].size(); ++k)
    for (std::size_t j = 0; j < ny; ++j)
      for (std::size_t i = 0; i < nx; ++i)
      {
        std::size_t at[] = { i, j, k };
        at[axis] += std::size_t(begin);
        local.Vertex.push_back(global.Vertex[at[0] + gx * (at[1] + gy * at[2])]);
      }
  for (std::size_t k = 0; k + 1 < local.Axes[2].size(); ++k)
    for (std::size_t j = 0; j + 1 < ny; ++j)
      for (std::size_t i = 0; i + 1 < nx; ++i)
      {
        std::size_t at[] = { i, j, k };
        at[axis] += std::size_t(begin);
        const auto id = at[0] + (gx - 1) * (at[1] + (gy - 1) * at[2]);
        bool owned = participant && !options.AllGhost;
        if (options.OwnerRank >= 0)
          owned = !options.AllGhost && rank == options.OwnerRank % size;
        else if (options.Mode == 0)
          owned = owned && int(at[axis]) >= lo && int(at[axis]) < hi;
        else
          owned = owned && (int(id) + options.Shift) % active == rank;
        owned = owned && (global.Ghosts.empty() || global.Ghosts[id] == 0);
        if (options.MultipleDomains)
          owned = owned && int(at[2] % 2) == domain;
        local.Cell.push_back(global.Cell[id]);
        local.Ghosts.push_back(owned ? 0 : 255);
      }
  if (options.DistantGhost)
  {
    // Append a ghost-only z layer far beyond the physical data. It must not
    // expand global active bounds or change the automatic sampling phase.
    local.Axes[2].push_back(local.Axes[2].back() + 300.f);
    for (std::size_t j = 0; j < ny; ++j)
      for (std::size_t i = 0; i < nx; ++i)
        local.Vertex.push_back(
          NativeValue(local.Axes[0][i], local.Axes[1][j], local.Axes[2].back()));
    for (std::size_t j = 0; j + 1 < ny; ++j)
      for (std::size_t i = 0; i + 1 < nx; ++i)
      {
        local.Cell.push_back(1.f);
        local.Ghosts.push_back(255);
      }
  }
  if (options.Halo == 0 && options.Mode == 0 && !options.MultipleDomains && !options.DistantGhost &&
      std::all_of(local.Ghosts.begin(), local.Ghosts.end(), [](auto g) { return g == 0; }))
    local.Ghosts.clear();
  return local;
}
Image Reference(anari_cpp::Device device, const Grid& source, const Options& options, bool hex)
{
  const auto grid = Visible(source, options);
  std::vector<anari_cpp::Volume> volumes;
  if (!hex || !Hexes(grid).Types.empty())
    volumes.push_back(
      hex
        ? MakeHexVolume(
            device, grid, options.CellData, options.Step, options.Transformed, options.Transparent)
        : MakeVolume(device, grid, options.CellData, options.Step, options.Transparent));
  auto world = World(device, volumes, !hex && options.Transformed, options.Opaque);
  auto frame =
    Frame(device, world, nullptr, options.Perspective, options.View, options.Near, &options);
  const auto image = Render(device, frame, true);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
  return image;
}
Image CheckImage(anari_cpp::Device device,
                 MPI_Comm comm,
                 anari_cpp::Frame frame,
                 const Grid& global,
                 const Options& options,
                 const std::string& name)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto phase = std::chrono::steady_clock::now();
  ProfileStage(comm, name, "begin-check", phase);
  auto actual = Render(device, frame, rank == 0);
  ProfileStage(comm, name, "mpi-render", phase);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI rectilinear frame failed");
  bool ok = true;
  if (rank == 0)
  {
    const auto serial = Reference(device, global, options, false);
    ProfileStage(comm, name, "serial-reference", phase);
    const auto hex = Reference(device, global, options, true);
    ProfileStage(comm, name, "hex-reference", phase);
    float color = 0.f, depth = 0.f, hcolor = 0.f, hdepth = 0.f;
    std::size_t masks = 0, hmasks = 0;
    ok = Equal(serial, actual, color, depth, masks) && Equal(hex, actual, hcolor, hdepth, hmasks);
    MaxAnalyticColorError = MaxAnalyticDepthError = 0.;
    AnalyticRays = 0;
    if (options.ImageOracle)
      try
      {
        Analytic(Visible(global, options), options, actual);
      }
      catch (...)
      {
        ok = false;
      }
    if (options.BoundaryOracle)
    {
      const auto at = Height / 2 * Width + Width / 2;
      const auto expected = options.ExpectedColor +
        viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - options.ExpectedColor[3]);
      for (int c = 0; c < 4; ++c)
        MaxAnalyticColorError =
          std::max(MaxAnalyticColorError, std::abs(actual.Colors[at][c] - expected[c]));
      if (std::isfinite(options.ExpectedDepth))
        MaxAnalyticDepthError = std::abs(actual.Depths[at] - options.ExpectedDepth);
      else
        ok = ok && actual.Depths[at] == viskores::Infinity32();
      ok = ok && MaxAnalyticColorError < 3.e-5 && MaxAnalyticDepthError < 3.e-5;
    }
    ProfileStage(comm, name, "compare-and-oracle", phase);
    ok = Save(name + "-mpi", actual) && Save(name + "-serial", serial) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      std::string(AMRBenchmark      ? "interop/anari/amr-scalability/n"
                    : RegularFields ? "interop/anari/mpi-structured-ghost/n"
                                    : "interop/anari/mpi-rectilinear/n") +
      std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << color << "\nmaxDepth " << depth
            << "\nhitMaskDifference " << masks << "\nmaxHexColor " << hcolor << "\nmaxHexDepth "
            << hdepth << "\nhexMaskDifference " << hmasks << "\nmaxAnalyticColor "
            << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError
            << "\nanalyticRays " << AnalyticRays << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", color=" << color << ", depth=" << depth
              << ", hex=" << hcolor << ", masks=" << masks << ", ok=" << ok << '\n';
    ProfileStage(comm, name, "write-images-and-metrics", phase);
  }
  CheckAll(comm, ok, "MPI rectilinear output differs from Serial/hex/analytic reference");
  return actual;
}
void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const Grid& global,
             const Options& options,
             const std::string& name)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto phase = std::chrono::steady_clock::now();
  ProfileStage(comm, name, "begin-case", phase);
  std::vector<anari_cpp::Volume> volumes;
  bool valid = true;
  for (int domain = 0; domain < (options.MultipleDomains ? 2 : 1); ++domain)
  {
    const auto local = Local(global, rank, size, options, domain);
    const bool ghostOnly = !local.Ghosts.empty() &&
      std::all_of(local.Ghosts.begin(), local.Ghosts.end(), [](auto g) { return g != 0; });
    auto volume =
      MakeVolume(device,
                 local,
                 options.CellData,
                 ghostOnly && options.GhostOnlyStep >= 0.f ? options.GhostOnlyStep : options.Step,
                 options.Transparent);
    bool v = false;
    anari_cpp::getProperty(device, volume, "valid", v);
    valid = valid && v;
    volumes.push_back(volume);
  }
  if (options.EmptyDomain)
  {
    auto local = global;
    local.Ghosts.assign(local.Cell.size(), 255);
    volumes.push_back(MakeVolume(device, local, options.CellData, .03125f, options.Transparent));
  }
  CheckAll(comm, valid, "Local rectilinear partition must validate");
  auto world = World(device, volumes, options.Transformed, options.Opaque && rank == size - 1);
  auto frame =
    Frame(device, world, &comm, options.Perspective, options.View, options.Near, &options);
  ProfileStage(comm, name, "prepare", phase);
  const auto before = CheckImage(device, comm, frame, global, options, name);
  phase = std::chrono::steady_clock::now();
  for (auto volume : volumes)
  {
    anari_cpp::setParameter(device, volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, volume);
  }
  const auto zero = Render(device, frame, rank == 0);
  bool same = true;
  if (rank == 0)
  {
    same = before.Depths.size() == zero.Depths.size();
    for (std::size_t i = 0; same && i < zero.Depths.size(); ++i)
      same = before.Depths[i] == zero.Depths[i] &&
        (options.Opaque || test_equal(zero.Colors[i], zero.Colors[0], 2.e-6f));
  }
  ProfileStage(comm, name, "zero-opacity", phase);
  CheckAll(comm, same, "Zero opacity must preserve MPI rectilinear geometric entry depth");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
}
viskores::Vec3f_64 CellColor(int i, int j, int k)
{
  const int at = (k + 2 * i + j) % 3;
  return at == 0 ? viskores::Vec3f_64(0, 0, 1)
                 : (at == 1 ? viskores::Vec3f_64(0, 1, 0) : viskores::Vec3f_64(1, 0, 0));
}
viskores::Vec4f_64 Expected(const std::vector<std::pair<double, viskores::Vec3f_64>>& segments,
                            double entry,
                            float spacing)
{
  viskores::Vec4f_64 color(0.);
  double begin = entry;
  for (const auto& segment : segments)
  {
    const double end = begin + segment.first;
    for (int at = int(std::ceil(begin / spacing)); at * double(spacing) < end; ++at)
    {
      const double alpha = (1. - std::pow(.8, double(spacing))) * (1. - color[3]);
      for (int c = 0; c < 3; ++c)
        color[c] += alpha * segment.second[c];
      color[3] += alpha;
    }
    begin = end;
  }
  return color;
}
void Boundaries(anari_cpp::Device device, const Grid& grid)
{
  for (int mode = 0; mode < 3; ++mode)
  {
    Options o;
    o.CellData = true;
    o.PartitionAxis = mode == 2 ? 0 : 2;
    o.Mode = mode == 1 ? 1 : 0;
    o.Position = { 0, 0, 4 };
    o.BoundaryOracle = true;
    o.ExpectedDepth = 3.;
    std::vector<std::pair<double, viskores::Vec3f_64>> z;
    for (int k = 5; k >= 0; --k)
      z.push_back({ grid.Axes[2][k + 1] - grid.Axes[2][k], CellColor(1, 1, k) });
    o.ExpectedColor = Expected(z, 3., o.Step);
    RunCase(device, MPI_COMM_WORLD, grid, o, "crossing-layers-mode-" + std::to_string(mode));
    for (int face : { 2, 3, 4 })
    {
      o.Position = { 0, 3, grid.Axes[2][face] };
      o.Direction = { 0, -1, 0 };
      o.Up = { 0, 0, 1 };
      o.ExpectedDepth = 2.;
      std::vector<std::pair<double, viskores::Vec3f_64>> y;
      for (int j = 2; j >= 0; --j)
        y.push_back({ grid.Axes[1][j + 1] - grid.Axes[1][j], CellColor(1, j, face) });
      o.ExpectedColor = Expected(y, 2., o.Step);
      RunCase(device,
              MPI_COMM_WORLD,
              grid,
              o,
              "coplanar-z-" + std::to_string(face) + "-mode-" + std::to_string(mode));
    }
    for (int face : { 1, 2 })
    {
      o.Position = { grid.Axes[0][face], 3, 0 };
      o.ExpectedDepth = 2.;
      std::vector<std::pair<double, viskores::Vec3f_64>> y;
      for (int j = 2; j >= 0; --j)
        y.push_back({ grid.Axes[1][j + 1] - grid.Axes[1][j], CellColor(face, j, 3) });
      o.ExpectedColor = Expected(y, 2., o.Step);
      RunCase(device,
              MPI_COMM_WORLD,
              grid,
              o,
              "coplanar-x-" + std::to_string(face) + "-mode-" + std::to_string(mode));
    }
    o.Position = { .25f, 3, .25f };
    o.ExpectedDepth = 2.;
    std::vector<std::pair<double, viskores::Vec3f_64>> edge;
    for (int j = 2; j >= 0; --j)
      edge.push_back({ grid.Axes[1][j + 1] - grid.Axes[1][j], CellColor(2, j, 4) });
    o.ExpectedColor = Expected(edge, 2., o.Step);
    RunCase(device, MPI_COMM_WORLD, grid, o, "shared-edge-mode-" + std::to_string(mode));
    o.Transformed = true;
    o.Position = { 3.875f, -.1875f, .25f };
    o.Direction = { -1, 0, 0 };
    o.Up = { 0, 0, 1 };
    o.ExpectedDepth = 2.5;
    edge.clear();
    for (int j = 2; j >= 0; --j)
      edge.push_back({ 1.25 * (grid.Axes[1][j + 1] - grid.Axes[1][j]), CellColor(1, j, 4) });
    o.ExpectedColor = Expected(edge, 2.5, o.Step);
    RunCase(device, MPI_COMM_WORLD, grid, o, "transformed-edge-mode-" + std::to_string(mode));
  }
}
void Updates(anari_cpp::Device device, const Grid& original, bool cellData)
{
  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto grid = original;
  Options o;
  o.CellData = cellData;
  o.Mode = 1;
  o.Perspective = true;
  o.Step = 0.f;
  auto local = Local(grid, rank, size, o);
  anari_cpp::SpatialField field{};
  auto volume = MakeVolume(device, local, cellData, o.Step, false, &field);
  auto mask = anari_cpp::newArray1D(device, ANARI_UINT8, local.Ghosts.size());
  auto update = [&]()
  {
    local = Local(grid, rank, size, o);
    auto* values = anari_cpp::map<unsigned char>(device, mask);
    std::copy(local.Ghosts.begin(), local.Ghosts.end(), values);
    anari_cpp::unmap(device, mask);
  };
  update();
  anari_cpp::setParameter(device, field, "viskores.cellGhost", mask);
  anari_cpp::commitParameters(device, field);
  auto world = World(device, { volume }, false, false);
  auto frame = Frame(device, world, &comm, true, 0, o.Near, &o);
  const std::string prefix = cellData ? "updates-cell-" : "updates-vertex-";
  CheckImage(device, comm, frame, grid, o, prefix + "initial");
  o.Shift = 1;
  update();
  CheckImage(device, comm, frame, grid, o, prefix + "migrated");
  o.OwnerRank = size - 1;
  update();
  CheckImage(device, comm, frame, grid, o, prefix + "root-ghost-only");
  o.AllGhost = true;
  update();
  CheckImage(device, comm, frame, grid, o, prefix + "all-ghost");
  o.AllGhost = false;
  o.OwnerRank = -1;
  o.Shift = 0;
  update();
  CheckImage(device, comm, frame, grid, o, prefix + "restored");
  auto& data = cellData ? grid.Cell : grid.Vertex;
  std::fill(data.begin(), data.end(), .75f);
  if (RegularFields)
  {
    SetGrid(device, field, grid);
    anari_cpp::setParameter(device, field, "viskores.cellGhost", mask);
  }
  else
    anari_cpp::setParameterArray1D(
      device, field, cellData ? "cell.data" : "vertex.data", data.data(), data.size());
  anari_cpp::commitParameters(device, field);
  CheckImage(device, comm, frame, grid, o, prefix + "scalars");
  if (RegularFields)
  {
    auto array = anari_cpp::newArray3D(
      device, ANARI_FLOAT32, grid.Axes[0].size(), grid.Axes[1].size(), grid.Axes[2].size());
    auto* values = anari_cpp::map<float>(device, array);
    std::fill(values, values + grid.Vertex.size(), .25f);
    anari_cpp::unmap(device, array);
    anari_cpp::setParameter(device, field, "data", array);
    anari_cpp::commitParameters(device, field);
    std::fill(grid.Vertex.begin(), grid.Vertex.end(), .25f);
    CheckImage(device, comm, frame, grid, o, prefix + "array-replaced");
    values = anari_cpp::map<float>(device, array);
    std::fill(values, values + grid.Vertex.size(), .625f);
    anari_cpp::unmap(device, array);
    std::fill(grid.Vertex.begin(), grid.Vertex.end(), .625f);
    CheckImage(device, comm, frame, grid, o, prefix + "array-unmap");
    anari_cpp::release(device, array);
  }
  if (RegularFields)
  {
    for (auto& x : grid.Axes[0])
      x = x * .5f + .125f;
    anari_cpp::setParameter(device,
                            field,
                            "origin",
                            viskores::Vec3f_32(grid.Axes[0][0], grid.Axes[1][0], grid.Axes[2][0]));
    anari_cpp::setParameter(device, field, "spacing", viskores::Vec3f_32(.25f, .5f, .25f));
  }
  else
  {
    grid.Axes[0][1] = -.625f;
    anari_cpp::setParameterArray1D(
      device, field, "axis.x", grid.Axes[0].data(), grid.Axes[0].size());
  }
  anari_cpp::commitParameters(device, field);
  CheckImage(device, comm, frame, grid, o, prefix + "axes");
  if (size > 1)
  {
    auto* values = anari_cpp::map<unsigned char>(device, mask);
    std::fill(values, values + local.Ghosts.size(), 0);
    anari_cpp::unmap(device, mask);
  }
  else
  {
    const anari_cpp::Volume duplicates[] = { volume, volume };
    anari_cpp::setParameterArray1D(device, world, "volume", duplicates, 2);
    anari_cpp::commitParameters(device, world);
  }
  const auto rejected = Render(device, frame, rank == 0);
  bool error = false;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  bool cleared = true;
  if (rank == 0)
    for (auto depth : rejected.Depths)
      cleared = cleared && depth == viskores::Infinity32();
  CheckAll(comm,
           error && cleared,
           "Duplicate rectilinear owner must reject collectively and clear stale depth");
  update();
  anari_cpp::setParameterArray1D(device, world, "volume", &volume, 1);
  anari_cpp::commitParameters(device, world);
  CheckImage(device, comm, frame, grid, o, prefix + "owner-recovery");
  if (size > 1)
  {
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", rank == 0 ? .125f : 0.f);
    anari_cpp::commitParameters(device, volume);
    Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    CheckAll(comm, error, "Retained rectilinear sampling mismatch must reject");
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", 0.f);
    anari_cpp::commitParameters(device, volume);
    CheckImage(device, comm, frame, grid, o, prefix + "sampling-recovery");
  }
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, volume);
  anari_cpp::release(device, field);
  anari_cpp::release(device, mask);
}
void RegularTests(anari_cpp::Device device)
{
  Grid grid;
  grid.Axes[0] = grid.Axes[1] = { -1.f, -.5f, 0.f, .5f, 1.f };
  grid.Axes[2] = { -.75f, -.5f, -.25f, 0.f, .25f, .5f, .75f };
  Values(grid);
  for (int mode = 0; mode < 3; ++mode)
    for (bool perspective : { false, true })
      for (bool automatic : { false, true })
      {
        Options o;
        o.Mode = mode == 1 ? 1 : 0;
        o.PartitionAxis = mode == 2 ? 0 : 2;
        o.Perspective = perspective;
        o.Step = automatic ? 0.f : .07f;
        o.ImageOracle = !perspective;
        RunCase(device,
                MPI_COMM_WORLD,
                grid,
                o,
                "uniform-mode-" + std::to_string(mode) +
                  (perspective ? "-perspective" : "-orthographic") +
                  (automatic ? "-auto" : "-explicit"));
      }
  for (int axis = 0; axis < 3; ++axis)
  {
    Options o;
    o.PartitionAxis = axis;
    o.Halo = 0;
    RunCase(device, MPI_COMM_WORLD, grid, o, "unmasked-axis-" + std::to_string(axis));
    o.Halo = 2;
    RunCase(device, MPI_COMM_WORLD, grid, o, "two-ghost-layers-axis-" + std::to_string(axis));
  }
  auto holes = grid;
  holes.Ghosts.assign(holes.Cell.size(), 0);
  for (std::size_t i = 0; i < holes.Cell.size(); ++i)
    if (i % 7 == 0 || (i >= 32 && i < 48))
      holes.Ghosts[i] = 2;
  for (bool perspective : { false, true })
  {
    Options o;
    o.Perspective = perspective;
    o.Mode = 1;
    o.Step = 0.f;
    o.ImageOracle = !perspective;
    RunCase(
      device, MPI_COMM_WORLD, holes, o, perspective ? "holes-perspective" : "holes-orthographic");
    o.ImageOracle = false;
    o.Transformed = true;
    RunCase(device,
            MPI_COMM_WORLD,
            holes,
            o,
            perspective ? "transformed-perspective" : "transformed-orthographic");
  }
  Options o;
  o.GhostOnlyRank = true;
  o.GhostOnlyStep = .03125f;
  o.EmptyDomain = true;
  o.Step = 0.f;
  RunCase(device, MPI_COMM_WORLD, grid, o, "ghost-only-rank-and-domain");
  o.OwnerRank = WorldSize - 1;
  RunCase(device, MPI_COMM_WORLD, grid, o, "root-ghost-only");
  o.AllGhost = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "all-ghost");
  o = {};
  o.Opaque = true;
  RunCase(device, MPI_COMM_WORLD, holes, o, "remote-opaque");
  o = {};
  o.Mode = 1;
  o.MultipleDomains = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "multiple-domains");
  o = {};
  o.Near = 3.5f;
  o.Far = 4.25f;
  RunCase(device, MPI_COMM_WORLD, holes, o, "near-far-clipped");
  o = {};
  o.Position = { CameraX, CameraY, 0.f };
  RunCase(device, MPI_COMM_WORLD, holes, o, "camera-inside");
  // Exact coplanar rays at the X cut and the Z cuts of 2/3-rank decompositions.
  for (int axis : { 0, 2 })
    for (float cut : { -.25f, 0.f, .25f })
    {
      Options b;
      b.Mode = 1;
      b.PartitionAxis = axis;
      b.Position = { 0.f, 0.f, 4.f };
      if (axis == 0)
        b.Position[0] = cut * 2.f;
      else
      {
        b.Position = { -4.f, 0.f, cut };
        b.Direction = { 1.f, 0.f, 0.f };
      }
      RunCase(device,
              MPI_COMM_WORLD,
              holes,
              b,
              "shared-boundary-" + std::to_string(axis) + "-" + std::to_string(cut));
    }
  Updates(device, grid, false);
  MPI_Comm sub = MPI_COMM_NULL;
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &sub);
  o = {};
  RunCase(device, sub, holes, o, "reversed-comm");
  MPI_Comm_free(&sub);
}
// Explicit coverage: a 2:1 refined patch replaces the central coarse cell.
// The reference physically omits that cell and combines both levels into one mesh.
void AmrTests(anari_cpp::Device device)
{
  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  Grid coarse, fine;
  for (int a = 0; a < 3; ++a)
  {
    coarse.Axes[a] = { -1.f, -.5f, .5f, 1.f };
    fine.Axes[a] = { -.5f, 0.f, .5f };
  }
  Values(coarse);
  Values(fine);
  coarse.Ghosts.assign(27, 0);
  coarse.Ghosts[13] = 255;
  std::fill(coarse.Cell.begin(), coarse.Cell.end(), 0.f);
  std::fill(fine.Cell.begin(), fine.Cell.end(), 1.f);
  const auto baseCoarse = coarse, baseFine = fine;
  for (int hierarchy = 0; hierarchy < (AutomaticAMR ? 3 : 1); ++hierarchy)
  {
    coarse = baseCoarse;
    fine = baseFine;
    Grid finest;
    for (int axis = 0; axis < 3; ++axis)
      finest.Axes[axis] = { -.5f, -.25f, 0.f };
    Values(finest);
    std::fill(finest.Cell.begin(), finest.Cell.end(), .5f);
    if (hierarchy == 1)
    {
      fine.Ghosts.assign(8, 0);
      fine.Ghosts[0] = 255;
    }
    if (hierarchy == 2)
    {
      coarse.Ghosts[13] = 0;
      fine.Ghosts.assign(8, 255);
    }
    for (bool cell : { false, true })
      for (bool perspective : { false, true })
        for (bool automatic : { false, true })
          for (int ownership = 0; ownership < 3; ++ownership)
          {
            Options o;
            o.Transformed = AutomaticAMR && ownership == 1;
            o.CellData = cell;
            o.Perspective = perspective;
            o.Step = automatic ? 0.f : .07f;
            if (ownership == 2)
              o.Position = { .5f, CameraY, 4.f };
            std::vector<anari_cpp::Volume> volumes;
            for (int level = 0; level < (hierarchy == 1 ? 3 : 2); ++level)
            {
              auto local = level == 2 ? finest : (level ? fine : coarse);
              if (AutomaticAMR)
              {
                if (level == 0)
                  local.Ghosts[13] = 0;
                if (level == 1 && hierarchy == 1)
                  local.Ghosts[0] = 0;
              }
              if (local.Ghosts.empty())
                local.Ghosts.assign(local.Cell.size(), 0);
              for (std::size_t id = 0; id < local.Cell.size(); ++id)
              {
                const int owner =
                  ownership == 0 ? (int(id) + level) % size : (level + size - 1) % size;
                if (rank != owner)
                  local.Ghosts[id] = 255;
              }
              auto volume = MakeVolume(device, local, cell, o.Step);
              if (AutomaticAMR)
              {
                anari_cpp::setParameter(device, volume, "viskores.amr.group", uint32_t(42));
                anari_cpp::setParameter(device, volume, "viskores.amr.level", uint32_t(level));
                anari_cpp::commitParameters(device, volume);
              }
              volumes.push_back(volume);
            }
            if (ownership)
              std::reverse(volumes.begin(), volumes.end());
            auto world = World(device, volumes, o.Transformed, false);
            auto frame =
              Frame(device, world, AmrSerial ? nullptr : &comm, perspective, 0, o.Near, &o);
            const auto actual = Render(device, frame, rank == 0);
            bool error = true;
            anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
            CheckAll(comm, !error, "Explicit AMR frame failed");
            bool ok = true;
            if (rank == 0)
            {
              auto mesh = Hexes(coarse);
              for (const auto& grid :
                   (hierarchy == 1 ? std::vector<Grid>{ fine, finest } : std::vector<Grid>{ fine }))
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
                  mesh.Indices.push_back(id + offset);
                for (auto id : patch.Starts)
                  mesh.Starts.push_back(id + start);
              }
              VISKORES_TEST_ASSERT(mesh.Types.size() ==
                                     std::size_t(hierarchy == 1 ? 41 : (hierarchy == 2 ? 27 : 34)),
                                   "AMR reference must contain 26 coarse and eight fine cells");
              auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
              if (o.Transformed)
                for (auto& point : mesh.Points)
                  point = TransformPoint(point);
              SetMesh(device, field, mesh, cell);
              auto volume = Transfer(device, field, cell, o.Step);
              auto referenceWorld = World(device, { volume }, false, false);
              auto referenceFrame =
                Frame(device, referenceWorld, nullptr, perspective, 0, o.Near, &o);
              const auto expected = Render(device, referenceFrame, true);
              float color = 0.f, depth = 0.f;
              std::size_t masks = 0;
              ok = Equal(expected, actual, color, depth, masks);
              if (cell && !perspective && !o.Transformed)
              {
                const float step = automatic ? float(std::sqrt(12.) / 200.) : o.Step;
                const auto integrated = (ownership == 2 || hierarchy == 2)
                  ? Expected({ { 2., { 0., 0., 1. } } }, 3., step)
                  : Expected(
                      { { .5, { 0., 0., 1. } }, { 1., { 1., 0., 0. } }, { .5, { 0., 0., 1. } } },
                      3.,
                      step);
                const auto oracle =
                  integrated + viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - integrated[3]);
                const auto center = Height / 2 * Width + Width / 2;
                for (int c = 0; c < 4; ++c)
                  ok = ok && std::abs(actual.Colors[center][c] - oracle[c]) < 3.e-5;
              }
              const std::string name =
                std::string(AutomaticAMR ? "auto-amr-h" + std::to_string(hierarchy) + "-"
                                         : "amr-") +
                (AmrSerial ? "serial-" : "mpi-") + (cell ? "cell-" : "vertex-") +
                (perspective ? "perspective-" : "orthographic-") +
                (automatic ? "auto-" : "explicit-") + std::to_string(ownership);
              ok = Save(name + "-actual", actual) && Save(name + "-reference", expected) && ok;
              const auto path = viskores::cont::testing::Testing::WriteDirPath(
                "interop/anari/mpi-rectilinear/n" + std::to_string(WorldSize) + "/" + name +
                "-metrics.txt");
              std::ofstream metrics(path);
              metrics << "maxColor " << color << "\nmaxDepth " << depth << "\nhitMaskDifference "
                      << masks << '\n';
              ok = ok && bool(metrics);
              std::cout << name << " color=" << color << " depth=" << depth << " masks=" << masks
                        << '\n';
              anari_cpp::release(device, referenceFrame);
              anari_cpp::release(device, referenceWorld);
              anari_cpp::release(device, volume);
            }
            CheckAll(comm, ok, "Two-level AMR differs from visible-cell Serial reference");
            anari_cpp::release(device, frame);
            anari_cpp::release(device, world);
            for (auto volume : volumes)
              anari_cpp::release(device, volume);
          }
  }
}
void AutomaticAMRUpdates(anari_cpp::Device device)
{
  const auto* parameters = static_cast<const ANARIParameter*>(anariGetObjectInfo(
    device, ANARI_VOLUME, "transferFunction1D", "parameter", ANARI_PARAMETER_LIST));
  bool groupParameter = false, levelParameter = false;
  if (parameters)
    for (auto p = parameters; p->name; ++p)
    {
      groupParameter = groupParameter ||
        (std::strcmp(p->name, "viskores.amr.group") == 0 && p->type == ANARI_UINT32);
      levelParameter = levelParameter ||
        (std::strcmp(p->name, "viskores.amr.level") == 0 && p->type == ANARI_UINT32);
    }
  VISKORES_TEST_ASSERT(groupParameter && levelParameter,
                       "AMR schema must expose both UInt32 parameters");

  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  Grid coarse, fine;
  for (int a = 0; a < 3; ++a)
  {
    coarse.Axes[a] = { -1.f, 1.f };
    fine.Axes[a] = { -1.f, 0.f, 1.f };
  }
  Values(coarse);
  Values(fine);
  coarse.Cell.assign(1, 0.f);
  fine.Cell.assign(8, 1.f);
  auto localCoarse = coarse, localFine = fine;
  localCoarse.Ghosts.assign(1, rank == 0 ? 0 : 255);
  localFine.Ghosts.assign(8, rank == size - 1 ? 0 : 255);
  anari_cpp::SpatialField fineField{}, coarseField{};
  auto parent = MakeVolume(device, localCoarse, true, .125f, false, &coarseField);
  auto child = MakeVolume(device, localFine, true, .125f, false, &fineField);
  for (auto volume : { parent, child })
    anari_cpp::setParameter(device, volume, "viskores.amr.group", uint32_t(4));
  anari_cpp::setParameter(device, parent, "viskores.amr.level", uint32_t(0));
  anari_cpp::setParameter(device, child, "viskores.amr.level", uint32_t(1));
  anari_cpp::commitParameters(device, parent);
  anari_cpp::commitParameters(device, child);
  auto world = World(device, { parent, child }, false, false);
  Options options;
  options.CellData = true;
  auto frame = Frame(device, world, AmrSerial ? nullptr : &comm, false, 0, options.Near, &options);
  auto check = [&](const char* name, const Grid* reference)
  {
    if (std::strcmp(name, "missing-level-rejection") == 0 ||
        std::strcmp(name, "wrong-type-rejection") == 0)
    {
      bool valid = true;
      anari_cpp::getProperty(device, child, "valid", valid);
      CheckAll(comm, !valid, "Malformed AMR metadata must make the volume invalid");
    }
    const auto actual = Render(device, frame, rank == 0);
    bool error = false, ok = true;
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    ok = error == (reference == nullptr);
    if (rank == 0)
    {
      if (reference)
      {
        const auto expected = Reference(device, *reference, options, true);
        float color = 0.f, depth = 0.f;
        std::size_t masks = 0;
        ok = Equal(expected, actual, color, depth, masks) && ok;
        const auto prefix =
          std::string("auto-amr-updates-") + (AmrSerial ? "serial-" : "mpi-") + name;
        ok = Save(prefix + "-actual", actual) && Save(prefix + "-reference", expected) && ok;
      }
      else
        for (auto depth : actual.Depths)
          ok = ok && depth == viskores::Infinity32();
    }
    CheckAll(comm, ok, name);
  };
  check("fine-priority", &fine);
  anari_cpp::setParameter(device, child, "viskores.amr.level", uint32_t(0));
  anari_cpp::commitParameters(device, child);
  check("same-level-rejection", nullptr);
  anari_cpp::setParameter(device, child, "viskores.amr.level", uint32_t(2));
  anari_cpp::commitParameters(device, child);
  check("level-update-recovery", &fine);
  anari_cpp::unsetParameter(device, child, "viskores.amr.level");
  anari_cpp::commitParameters(device, child);
  check("missing-level-rejection", nullptr);
  anari_cpp::setParameter(device, child, "viskores.amr.level", int32_t(2));
  anari_cpp::commitParameters(device, child);
  check("wrong-type-rejection", nullptr);
  anari_cpp::setParameter(device, child, "viskores.amr.level", uint32_t(2));
  anari_cpp::commitParameters(device, child);
  localFine.Ghosts.assign(8, 255);
  if (rank == size - 1)
    localFine.Ghosts[0] = 0;
  SetGrid(device, fineField, localFine, true);
  check("partial-coverage-rejection", nullptr);
  localFine.Ghosts.assign(8, 255);
  SetGrid(device, fineField, localFine, true);
  check("ghost-only-fine-parent-fallback", &coarse);
  localCoarse.Ghosts.assign(1, 255);
  SetGrid(device, coarseField, localCoarse, true);
  auto empty = coarse;
  empty.Ghosts.assign(1, 255);
  check("all-ghost-hierarchy", &empty);
  localCoarse.Ghosts.assign(1, rank == 0 ? 0 : 255);
  SetGrid(device, coarseField, localCoarse, true);
  localFine.Ghosts.assign(8, rank == size - 1 ? 0 : 255);
  SetGrid(device, fineField, localFine, true);
  check("mask-update-recovery", &fine);
  for (auto& x : localFine.Axes[0])
    x += .25f;
  SetGrid(device, fineField, localFine, true);
  check("coordinate-partial-coverage-rejection", nullptr);
  for (auto& x : localFine.Axes[0])
    x -= .25f;
  SetGrid(device, fineField, localFine, true);
  check("coordinate-recovery", &fine);
  anari_cpp::setParameter(device, parent, "viskores.amr.level", uint32_t(3));
  anari_cpp::commitParameters(device, parent);
  check("reversed-priority", &coarse);
  anari_cpp::setParameter(device, parent, "viskores.amr.level", uint32_t(0));
  anari_cpp::commitParameters(device, parent);
  check("priority-restored", &fine);
  auto unsupported = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
  SetMesh(device, unsupported, Hexes(fine), true);
  anari_cpp::setParameter(device, child, "value", unsupported);
  anari_cpp::commitParameters(device, child);
  check("unsupported-field-rejection", nullptr);
  anari_cpp::setParameter(device, child, "value", fineField);
  anari_cpp::commitParameters(device, child);
  anari_cpp::release(device, unsupported);
  check("field-recovery", &fine);
  anari_cpp::setParameter(device, child, "viskores.amr.group", uint32_t(5));
  anari_cpp::commitParameters(device, child);
  if (AmrSerial)
  {
    const auto actual = Render(device, frame, true);
    bool error = true;
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    auto ordinaryParent = MakeVolume(device, coarse, true, .125f);
    auto ordinaryChild = MakeVolume(device, fine, true, .125f);
    auto ordinaryWorld = World(device, { ordinaryParent, ordinaryChild }, false, false);
    auto ordinaryFrame = Frame(device, ordinaryWorld, nullptr, false, 0, options.Near, &options);
    const auto expected = Render(device, ordinaryFrame, true);
    float color = 0.f, depth = 0.f;
    std::size_t masks = 0;
    CheckAll(comm,
             !error && Equal(expected, actual, color, depth, masks),
             "Independent AMR groups must preserve ordinary overlapping-medium behavior");
    anari_cpp::release(device, ordinaryFrame);
    anari_cpp::release(device, ordinaryWorld);
    anari_cpp::release(device, ordinaryParent);
    anari_cpp::release(device, ordinaryChild);
  }
  else
    check("independent-overlapping-groups-use-existing-MPI-rejection", nullptr);
  anari_cpp::setParameter(device, child, "viskores.amr.group", uint32_t(4));
  anari_cpp::commitParameters(device, child);
  check("group-update-recovery", &fine);

  // Isolated groups do not cover each other. Move the parent out of the image,
  // give it a greater level, and put both disjoint domains in separate groups.
  for (auto& x : localCoarse.Axes[0])
    x += 10.f;
  anari_cpp::SpatialField parentField{};
  auto isolated = MakeVolume(device, localCoarse, true, .125f, false, &parentField);
  anari_cpp::setParameter(device, isolated, "viskores.amr.group", uint32_t(5));
  anari_cpp::setParameter(device, isolated, "viskores.amr.level", uint32_t(9));
  anari_cpp::commitParameters(device, isolated);
  const anari_cpp::Volume independent[] = { isolated, child };
  anari_cpp::setParameterArray1D(device, world, "volume", independent, 2);
  anari_cpp::commitParameters(device, world);
  check("independent-groups", &fine);
  anari_cpp::release(device, isolated);
  anari_cpp::release(device, parentField);

  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, parent);
  anari_cpp::release(device, child);
  anari_cpp::release(device, fineField);
  anari_cpp::release(device, coarseField);
}

// Peak RSS includes the complete process, not only the AMR preparation buffers.
std::size_t PeakRSSBytes()
{
#if defined(__APPLE__) || defined(__linux__)
  struct rusage usage
  {
  };
  if (getrusage(RUSAGE_SELF, &usage) == 0)
    return static_cast<std::size_t>(usage.ru_maxrss)
#ifdef __linux__
      * 1024
#endif
      ;
#endif
  return 0;
}

void BenchmarkAMR(anari_cpp::Device device)
{
  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  for (int count : { 8, 16, 24 })
  {
    std::vector<Grid> grids(3), local(3);
    std::vector<anari_cpp::Volume> volumes;
    std::vector<anari_cpp::SpatialField> fields(3);
    Options options;
    options.CellData = true;
    options.Perspective = true;
    options.Step = .07f;
    for (int level = 0; level < 3; ++level)
    {
      const float extent = std::ldexp(1.f, -level);
      for (int axis = 0; axis < 3; ++axis)
        for (int i = 0; i <= count; ++i)
          grids[level].Axes[axis].push_back(
            float(double(extent) * (2. * double(i) / double(count) - 1.)));
      Values(grids[level]);
      std::fill(grids[level].Cell.begin(),
                grids[level].Cell.end(),
                level == 0 ? 0.f : (level == 1 ? 1.f : .5f));
      local[level] = Local(grids[level], rank, size, options);
      auto volume = MakeVolume(device, local[level], true, options.Step, false, &fields[level]);
      anari_cpp::setParameter(device, volume, "viskores.amr.group", uint32_t(91));
      anari_cpp::setParameter(device, volume, "viskores.amr.level", uint32_t(level));
      anari_cpp::commitParameters(device, volume);
      volumes.push_back(volume);
    }
    const auto originalParent = local[0];
    auto world = World(device, volumes, false, false);
    auto frame = Frame(device, world, &comm, true, 0, options.Near, &options);
    Image cold;
    auto referenceImage = [&](int phase, bool transformed)
    {
      std::vector<anari_cpp::Volume> referenceVolumes;
      for (int level = 0; level < 3; ++level)
      {
        auto grid = grids[level];
        grid.Ghosts.assign(grid.Cell.size(), 0);
        for (int k = 0; k < count; ++k)
          for (int j = 0; j < count; ++j)
            for (int i = 0; i < count; ++i)
            {
              const auto id = std::size_t(i + count * (j + count * k));
              if ((level < 2 && i >= count / 4 && i < count * 3 / 4 && j >= count / 4 &&
                   j < count * 3 / 4 && k >= count / 4 && k < count * 3 / 4) ||
                  (phase == 3 && level == 0 && k >= count * (size - 1) / size))
                grid.Ghosts[id] = 255;
            }
        if (!Hexes(grid).Types.empty())
          referenceVolumes.push_back(
            MakeHexVolume(device, grid, true, options.Step, transformed, false));
      }
      auto referenceWorld = World(device, referenceVolumes, false, false);
      auto referenceFrame = Frame(device, referenceWorld, nullptr, true, 0, options.Near, &options);
      const auto expected = Render(device, referenceFrame, true);
      anari_cpp::release(device, referenceFrame);
      anari_cpp::release(device, referenceWorld);
      for (auto volume : referenceVolumes)
        anari_cpp::release(device, volume);
      return expected;
    };

    for (int phase = 0; phase < (count == 8 ? 5 : 3); ++phase)
    {
      const char* names[] = { "cold", "warm", "scalar", "remote-mask", "restore" };
      if (phase == 2)
      {
        std::fill(grids[0].Cell.begin(), grids[0].Cell.end(), .75f);
        std::fill(local[0].Cell.begin(), local[0].Cell.end(), .75f);
        SetGrid(device, fields[0], local[0], true);
      }
      if (phase == 3 && rank == size - 1)
      {
        local[0].Ghosts.assign(local[0].Cell.size(), 255);
        SetGrid(device, fields[0], local[0], true);
      }
      if (phase == 4 && rank == size - 1)
      {
        local[0].Ghosts = originalParent.Ghosts;
        SetGrid(device, fields[0], local[0], true);
      }
      auto* logger = viskores::rendering::raytracing::Logger::GetInstance();
      logger->Clear();
      MPI_Barrier(comm);
      const auto begin = std::chrono::steady_clock::now();
      const auto actual = Render(device, frame, rank == 0);
      const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
      std::map<std::string, double> profile;
      std::istringstream lines(logger->GetStream().str());
      std::string line;
      while (std::getline(lines, line))
      {
        std::istringstream entry(line);
        std::string key;
        double value = 0.;
        if (entry >> key >> value && (key.find("amr_") == 0 || key.find("frame_volume_") == 0))
          profile[key] = value;
      }
      bool error = true;
      anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
      CheckAll(comm,
               !error && profile.count("amr_prepare_seconds"),
               "AMR benchmark must render and provide coverage measurements");
      if (AMRCacheChecks)
      {
        const bool hit = phase == 1 || phase == 2;
        CheckAll(
          comm,
          profile["amr_cache_hit"] == (hit ? 1. : 0.),
          "AMR cache must reuse unchanged/scalar-only data and invalidate on a remote mask update");
        if (hit)
          CheckAll(comm,
                   profile["amr_candidate_tests"] == 0. && profile["amr_received_records"] == 0. &&
                     (phase != 2 || profile["amr_scalar_refresh"] == 1.),
                   "A cache hit must skip geometry exchange/selection and refresh changed scalars");
      }
      profile["frame_seconds"] = elapsed;
      profile["process_peak_rss_bytes"] = double(PeakRSSBytes());
      // All profiles have the same ordered keys on all ranks. Report slowest
      // rank time and largest per-rank storage, plus total candidate work.
      std::vector<double> values;
      for (const auto& metric : profile)
        values.push_back(metric.second);
      std::vector<double> maxima(values.size());
      MPI_Reduce(values.data(),
                 maxima.data(),
                 static_cast<int>(values.size()),
                 MPI_DOUBLE,
                 MPI_MAX,
                 0,
                 comm);
      double candidateWork = profile["amr_candidate_tests"], totalCandidates = 0.;
      MPI_Reduce(&candidateWork, &totalCandidates, 1, MPI_DOUBLE, MPI_SUM, 0, comm);
      bool same = true;
      if (rank == 0)
      {
        const auto expected = referenceImage(phase, false);
        float color = 0.f, depth = 0.f;
        std::size_t masks = 0;
        same = Equal(expected, actual, color, depth, masks);
        if (phase == 0)
          cold = actual;
        if (phase == 1)
          same = Equal(cold, actual, color, depth, masks) && same;
        const auto name = "n" + std::to_string(count) + "-" + names[phase];
        same = Save(name + "-actual", actual) && Save(name + "-reference", expected) && same;
        const auto path = viskores::cont::testing::Testing::WriteDirPath(
          "interop/anari/amr-scalability/n" + std::to_string(size) + "/" + name);
        std::ofstream metrics(path + "-metrics.txt");
        std::size_t at = 0;
        for (const auto& metric : profile)
          metrics << metric.first << ' ' << maxima[at++] << '\n';
        metrics << "total_candidate_tests " << totalCandidates << "\nmaxColor " << color
                << "\nmaxDepth " << depth << "\nhitMaskDifference " << masks << '\n';
        std::ofstream rgba(path + ".rgba32f", std::ios::binary),
          depths(path + ".depth32f", std::ios::binary);
        rgba.write(reinterpret_cast<const char*>(actual.Colors.data()),
                   static_cast<std::streamsize>(actual.Colors.size() * sizeof(viskores::Vec4f_32)));
        depths.write(reinterpret_cast<const char*>(actual.Depths.data()),
                     static_cast<std::streamsize>(actual.Depths.size() * sizeof(float)));
        same = same && bool(metrics) && bool(rgba) && bool(depths);
        std::cout << name << " ranks=" << size << " candidates=" << totalCandidates
                  << " color=" << color << " depth=" << depth << '\n';
      }
      CheckAll(comm, same, "AMR benchmark differs from the visible-cell Serial reference");
    }
    if (AMRCacheChecks && count == 8)
    {
      auto group = anari_cpp::newObject<anari_cpp::Group>(device);
      anari_cpp::setParameterArray1D(device, group, "volume", volumes.data(), volumes.size());
      anari_cpp::commitParameters(device, group);
      auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
      anari_cpp::setAndReleaseParameter(device, instance, "group", group);
      const float identity[] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
      const float transformed[] = {
        0, -.75f, 0, 0, 1.25f, 0, 0, 0, 0, 0, .5f, 0, .125f, 0, .125f, 1
      };
      anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, identity);
      anari_cpp::commitParameters(device, instance);
      anari_cpp::unsetParameter(device, world, "volume");
      anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
      anari_cpp::commitParameters(device, world);
      for (int step = 0; step < 4; ++step)
      {
        if (step == 1 || step == 3)
        {
          anariSetParameter(
            device, instance, "transform", ANARI_FLOAT32_MAT4, step == 1 ? transformed : identity);
          anari_cpp::commitParameters(device, instance);
        }
        auto* logger = viskores::rendering::raytracing::Logger::GetInstance();
        logger->Clear();
        const auto actual = Render(device, frame, rank == 0);
        std::istringstream lines(logger->GetStream().str());
        std::string key;
        double hit = -1., value = 0.;
        while (std::getline(lines, key))
        {
          std::istringstream entry(key);
          if (entry >> key >> value && key == "amr_cache_hit")
            hit = value;
        }
        CheckAll(comm,
                 hit == (step == 0 || step == 2 ? 1. : 0.),
                 "AMR cache must use transform values and invalidate after transform updates");
        bool ok = true;
        if (rank == 0)
        {
          const auto expected = referenceImage(4, step == 1 || step == 2);
          float color = 0.f, depth = 0.f;
          std::size_t masks = 0;
          ok = Equal(expected, actual, color, depth, masks);
        }
        CheckAll(comm, ok, "Cached AMR transformed image differs from the explicit reference");
      }
      anari_cpp::release(device, instance);
    }
    anari_cpp::release(device, frame);
    anari_cpp::release(device, world);
    for (auto volume : volumes)
      anari_cpp::release(device, volume);
    for (auto field : fields)
      anari_cpp::release(device, field);
  }
}

void RunTests()
{
  ProfileRectilinear = std::getenv("VISKORES_TEST_PROFILE_RECTILINEAR") != nullptr;
  auto device = loadANARIDevice();
  if (AMRBenchmark)
  {
    MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
    BenchmarkAMR(device);
    anari_cpp::release(device, device);
    return;
  }
  if (AmrOnly)
  {
    MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
    AmrTests(device);
    if (AutomaticAMR)
      AutomaticAMRUpdates(device);
    anari_cpp::release(device, device);
    return;
  }
  if (RegularFields)
  {
    MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
    RegularTests(device);
    anari_cpp::release(device, device);
    return;
  }
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  const auto grid = Fixture(false);
  for (int mode = 0; mode < 3; ++mode)
    for (bool cell : { false, true })
      for (bool perspective : { false, true })
        for (bool automatic : { false, true })
        {
          Options o;
          o.CellData = cell;
          o.Perspective = perspective;
          o.Mode = mode == 1 ? 1 : 0;
          o.PartitionAxis = mode == 2 ? 0 : 2;
          o.Shift = mode == 1 ? 1 : 0;
          o.Step = automatic ? 0.f : .07f;
          o.ImageOracle = !perspective;
          RunCase(device,
                  MPI_COMM_WORLD,
                  grid,
                  o,
                  "nonuniform-mode-" + std::to_string(mode) + (cell ? "-cell" : "-vertex") +
                    (perspective ? "-perspective" : "-orthographic") +
                    (automatic ? "-auto" : "-explicit"));
        }
  for (int axis = 0; axis < 3; ++axis)
  {
    Options o;
    o.CellData = true;
    o.PartitionAxis = axis;
    o.Halo = 0;
    RunCase(device, MPI_COMM_WORLD, grid, o, "compact-no-ghost-axis-" + std::to_string(axis));
    o.Halo = 2;
    RunCase(device, MPI_COMM_WORLD, grid, o, "two-ghost-layers-axis-" + std::to_string(axis));
  }
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
    {
      Options o;
      o.CellData = cell;
      o.Perspective = perspective;
      o.Transformed = true;
      RunCase(device,
              MPI_COMM_WORLD,
              grid,
              o,
              std::string("transformed-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"));
    }
  Options o;
  o.CellData = true;
  o.Mode = 1;
  o.MultipleDomains = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "multiple-local-domains");
  o = {};
  o.EmptyDomain = true;
  o.DistantGhost = true;
  o.Step = 0.f;
  o.ImageOracle = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "distant-ghost-and-empty-domain");
  o = {};
  o.GhostOnlyRank = true;
  o.GhostOnlyStep = .03125f;
  o.Step = 0.f;
  RunCase(device, MPI_COMM_WORLD, grid, o, "ghost-only-rank");
  o.OwnerRank = WorldSize - 1;
  RunCase(device, MPI_COMM_WORLD, grid, o, "root-ghost-only");
  o.AllGhost = true;
  o.ImageOracle = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "all-ghost");
  o = {};
  o.Opaque = true;
  o.GhostOnlyRank = true;
  o.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "remote-opaque");
  o.Transformed = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "transformed-opaque");
  o = {};
  o.Near = 3.25f;
  o.Far = 4.25f;
  o.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "near-far-clipped");
  o = {};
  o.Position = { CameraX, CameraY, 0 };
  RunCase(device, MPI_COMM_WORLD, grid, o, "camera-inside");
  o = {};
  o.Transparent = true;
  RunCase(device, MPI_COMM_WORLD, grid, o, "transparent-depth");
  Boundaries(device, grid);
  Updates(device, grid, false);
  Updates(device, grid, true);
  MPI_Comm sub = MPI_COMM_NULL;
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, rank, &sub);
  o = {};
  o.CellData = true;
  RunCase(device, sub, grid, o, "split-comm-" + std::to_string(rank % 2));
  MPI_Comm_free(&sub);
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &sub);
  RunCase(device, sub, grid, o, "reversed-comm");
  MPI_Comm_free(&sub);
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMPIRectilinearVolume(int argc, char* argv[])
{
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--structured-ghosts") == 0 || std::strcmp(argv[i], "--amr") == 0 ||
        std::strcmp(argv[i], "--amr-serial") == 0 || std::strcmp(argv[i], "--auto-amr") == 0 ||
        std::strcmp(argv[i], "--auto-amr-serial") == 0 ||
        std::strcmp(argv[i], "--amr-benchmark") == 0 ||
        std::strcmp(argv[i], "--amr-cache-checks") == 0)
    {
      AMRCacheChecks = std::strcmp(argv[i], "--amr-cache-checks") == 0;
      AMRBenchmark = AMRCacheChecks || std::strcmp(argv[i], "--amr-benchmark") == 0;
      AutomaticAMR =
        std::strcmp(argv[i], "--auto-amr") == 0 || std::strcmp(argv[i], "--auto-amr-serial") == 0;
      AmrSerial =
        std::strcmp(argv[i], "--amr-serial") == 0 || std::strcmp(argv[i], "--auto-amr-serial") == 0;
      AmrOnly = AutomaticAMR || AmrSerial || std::strcmp(argv[i], "--amr") == 0;
      RegularFields = !AmrOnly && !AMRBenchmark;
      for (int j = i; j < argc; ++j)
        argv[j] = argv[j + 1];
      --argc;
      --i;
    }
  int provided = 0;
  MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
  const int result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
  MPI_Finalize();
  return result;
}
