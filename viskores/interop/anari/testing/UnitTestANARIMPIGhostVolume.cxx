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
#include <mpi.h>
#include <numeric>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
constexpr unsigned int Width = 96, Height = 72;
constexpr float Opacity = .35f;
int WorldSize = 1;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};
struct Mesh
{
  std::vector<viskores::Vec3f_32> Points;
  std::vector<std::vector<unsigned int>> Cells;
  std::vector<unsigned char> Types;
  std::vector<float> Values, VertexValues;
};
viskores::UInt32 Point(Mesh& mesh, const viskores::Vec3f_32& p)
{
  for (std::size_t i = 0; i < mesh.Points.size(); ++i)
    if (mesh.Points[i] == p)
      return viskores::UInt32(i);
  mesh.Points.push_back(p);
  mesh.VertexValues.push_back(viskores::Clamp(.125f * (p[0] + 1.f) * (p[1] + 1.f), 0.f, 1.f));
  return viskores::UInt32(mesh.Points.size() - 1);
}
void Cell(Mesh& mesh,
          unsigned char shape,
          const std::vector<viskores::Vec3f_32>& points,
          float value)
{
  mesh.Types.push_back(shape);
  mesh.Values.push_back(value);
  std::vector<unsigned int> cell;
  for (const auto& p : points)
    cell.push_back(Point(mesh, p));
  mesh.Cells.push_back(std::move(cell));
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
Mesh Grid()
{
  auto mesh = Connected();
  const auto copy = Connected();
  for (std::size_t cell = 0; cell < copy.Cells.size(); ++cell)
  {
    std::vector<viskores::Vec3f_32> points;
    for (auto id : copy.Cells[cell])
      points.push_back(copy.Points[id] + viskores::Vec3f_32(0.f, 0.f, -3.f));
    Cell(mesh, copy.Types[cell], points, copy.Values[cell]);
  }
  return mesh;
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
anari_cpp::Volume MakeVolume(anari_cpp::Device device,
                             const Mesh& mesh,
                             std::vector<int> selection,
                             bool cellData,
                             float step,
                             bool renumber,
                             bool bake = false,
                             bool transparent = false,
                             anari_cpp::SpatialField* retainedField = nullptr,
                             float unitDistance = 1.f,
                             float rangeHigh = 1.f,
                             const std::vector<unsigned char>* ghostMask = nullptr)
{
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
  std::vector<unsigned int> pointIds;
  for (int cell : selection)
    for (auto point : mesh.Cells[cell])
      pointIds.push_back(point);
  std::sort(pointIds.begin(), pointIds.end());
  pointIds.erase(std::unique(pointIds.begin(), pointIds.end()), pointIds.end());
  if (renumber)
    std::reverse(pointIds.begin(), pointIds.end());
  std::vector<unsigned int> remap(mesh.Points.size());
  std::vector<viskores::Vec3f_32> positions;
  std::vector<float> vertexValues, cellValues;
  for (unsigned int i = 0; i < pointIds.size(); ++i)
  {
    const auto p = mesh.Points[pointIds[i]];
    remap[pointIds[i]] = i;
    positions.push_back(bake ? TransformPoint(p) : p);
    vertexValues.push_back(mesh.VertexValues[pointIds[i]]);
  }
  if (renumber)
    std::reverse(selection.begin(), selection.end());
  std::vector<unsigned int> indices, starts;
  std::vector<unsigned char> types, ghosts;
  for (int id : selection)
  {
    types.push_back(mesh.Types[id]);
    if (ghostMask)
      ghosts.push_back((*ghostMask)[id]);
    starts.push_back(static_cast<unsigned int>(indices.size()));
    for (auto point : mesh.Cells[id])
      indices.push_back(remap[point]);
    cellValues.push_back(mesh.Values[id]);
  }
  anari_cpp::setParameterArray1D(
    device, field, "vertex.position", positions.data(), positions.size());
  anari_cpp::setParameterArray1D(device, field, "index", indices.data(), indices.size());
  anari_cpp::setParameterArray1D(device, field, "cell.index", starts.data(), starts.size());
  anari_cpp::setParameterArray1D(device, field, "cell.type", types.data(), types.size());
  if (cellData)
    anari_cpp::setParameterArray1D(
      device, field, "cell.data", cellValues.data(), cellValues.size());
  else
    anari_cpp::setParameterArray1D(
      device, field, "vertex.data", vertexValues.data(), vertexValues.size());
  if (ghostMask)
    anari_cpp::setParameterArray1D(
      device, field, "viskores.cellGhost", ghosts.data(), ghosts.size());
  anari_cpp::commitParameters(device, field);
  if (retainedField)
  {
    *retainedField = field;
    anariRetain(device, field);
  }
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
  bool CellData = false, Perspective = false, EmptyRank = false, MultipleDomains = false;
  bool Transformed = false, Opaque = false, Transparent = false, AllEmpty = false, Renumber = true;
  bool Analytic = false, RootOnly = false;
  viskores::Vec4f_64 ExpectedColor{ 0. };
  double ExpectedDepth = 0.;
  int Permutation = 0, View = 0;
  float Step = .125f, Near = .01f, Far = 1000.f;
  float UnitDistance = 1.f, RangeHigh = 1.f, ViewHeight = 3.2f, DepthLow = 0.f, DepthHigh = 7.f;
  bool CustomCamera = false;
  viskores::Vec3f_32 Position{ 0.f, 0.f, 4.f }, Direction{ 0.f, 0.f, -1.f }, Up{ 0.f, 0.f, 1.f };
  bool LocalDuplicates = true, DistantGhost = true, EmptyDomain = false;
  float GhostOnlyStep = -1.f;
  int OwnerRank = -1;
  const std::vector<unsigned char>* Excluded = nullptr;
};
anari_cpp::Frame Frame(anari_cpp::Device device,
                       anari_cpp::World world,
                       MPI_Comm* comm,
                       bool perspective,
                       int view = 0,
                       float nearPlane = .01f,
                       const Options* options = nullptr)
{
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
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  anari_cpp::setParameter(device, camera, "near", nearPlane);
  anari_cpp::setParameter(device, camera, "far", options ? options->Far : 1000.f);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(
    device, renderer, "background", viskores::Vec4f_32(.02f, .025f, .04f, .2f));
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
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
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  Image image;
  if (root)
  {
    VISKORES_TEST_ASSERT(color.data && depth.data && color.width == Width && depth.height == Height,
                         "Missing MPI ghost channels");
    image.Colors.assign(color.data, color.data + Width * Height);
    image.Depths.assign(depth.data, depth.data + Width * Height);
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
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> bytes(Width * Height * 4);
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const auto i = y * Width + x, out = ((Height - y - 1) * Width + x) * 4;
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
      "interop/anari/mpi-ghost/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
// Closed-form center-ray expectations do not use the native inverse or ownership predicates.
bool AnalyticBoundary(const Image& image, const Options& options, float& color, float& depth)
{
  const auto i = Height / 2 * Width + Width / 2;
  const viskores::Vec4f_64 background(.02f, .025f, .04f, .2f);
  const auto expected = options.ExpectedColor + background * (1. - options.ExpectedColor[3]);
  for (int c = 0; c < 4; ++c)
    color = std::max(color, float(std::abs(image.Colors[i][c] - expected[c])));
  if (std::isfinite(options.ExpectedDepth))
    depth = float(std::abs(image.Depths[i] - options.ExpectedDepth));
  else if (image.Depths[i] != viskores::Infinity32())
    return false;
  if (color >= 3.e-5f || depth >= 3.e-5f)
    std::cout << "boundary expected=" << expected << " got=" << image.Colors[i]
              << " depth=" << image.Depths[i] << " expected=" << options.ExpectedDepth << '\n';
  return color < 3.e-5f && depth < 3.e-5f;
}
using Mask = std::vector<unsigned char>;
Mesh LocalInput(const Mesh& mesh, const Options& options)
{
  auto input = mesh;
  if (options.LocalDuplicates)
    for (std::size_t cell = 0; cell < mesh.Cells.size(); ++cell)
    {
      input.Cells.push_back(mesh.Cells[cell]);
      input.Types.push_back(mesh.Types[cell]);
      input.Values.push_back(1.f - mesh.Values[cell]);
    }
  if (options.DistantGhost)
  {
    auto points = Box();
    for (auto& p : points)
      p += viskores::Vec3f_32(200, 300, -500);
    Cell(input, 12, points, 1.f);
  }
  return input;
}
Mask Ownership(const Mesh& input, std::size_t physical, int rank, int size, const Options& options)
{
  Mask mask(input.Cells.size(), 255);
  const int active = options.RootOnly ? 1 : (options.EmptyRank ? std::min(2, size) : size);
  for (std::size_t cell = 0; cell < physical; ++cell)
  {
    const int owner = options.OwnerRank >= 0 ? options.OwnerRank % size
                                             : (int(cell) + options.Permutation) % active;
    if (!options.AllEmpty && (!options.Excluded || (*options.Excluded)[cell] == 0) && owner == rank)
      mask[cell] = 0;
  }
  return mask;
}
Image Reference(anari_cpp::Device device, const Mesh& mesh, const Options& options)
{
  std::vector<int> cells;
  for (std::size_t id = 0; id < mesh.Cells.size(); ++id)
    if (!options.AllEmpty && (!options.Excluded || (*options.Excluded)[id] == 0))
      cells.push_back(int(id));
  std::vector<anari_cpp::Volume> volumes;
  if (!cells.empty())
    volumes.push_back(MakeVolume(device,
                                 mesh,
                                 cells,
                                 options.CellData,
                                 options.Step,
                                 false,
                                 options.Transformed,
                                 options.Transparent,
                                 nullptr,
                                 options.UnitDistance,
                                 options.RangeHigh));
  auto world = World(device, volumes, false, options.Opaque);
  auto frame =
    Frame(device, world, nullptr, options.Perspective, options.View, options.Near, &options);
  const auto result = Render(device, frame, true);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
  return result;
}
void CheckImage(anari_cpp::Device device,
                MPI_Comm comm,
                anari_cpp::Frame frame,
                const Mesh& mesh,
                const Options& options,
                const std::string& name)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI ghost frame failed");
  bool ok = true;
  if (rank == 0)
  {
    const auto expected = Reference(device, mesh, options);
    float color = 0.f, depth = 0.f, analyticColor = 0.f, analyticDepth = 0.f;
    std::size_t masks = 0;
    ok = Equal(expected, actual, color, depth, masks);
    if (options.Analytic)
      ok = AnalyticBoundary(actual, options, analyticColor, analyticDepth) && ok;
    ok = Save(name + "-mpi", actual, options.DepthLow, options.DepthHigh) &&
      Save(name + "-serial", expected, options.DepthLow, options.DepthHigh) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-ghost/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << color << "\nmaxDepth " << depth
            << "\nhitMaskDifference " << masks << "\nmaxAnalyticColor " << analyticColor
            << "\nmaxAnalyticDepth " << analyticDepth << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", color=" << color << ", depth=" << depth
              << ", masks=" << masks << ", ok=" << ok << '\n';
  }
  CheckAll(comm, ok, "Ghost-layer output differs from unique-cell Serial or analytic result");
}
void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const Mesh& mesh,
             const std::string& name,
             const Options& options)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto input = LocalInput(mesh, options);
  const auto mask = Ownership(input, mesh.Cells.size(), rank, size, options);
  // Wrong but finite ghost-only cell values make accidental ghost contribution visible.
  for (std::size_t id = 0; id < mesh.Cells.size(); ++id)
    if (mask[id] != 0)
      input.Values[id] = 1.f - input.Values[id];
  std::vector<anari_cpp::Volume> volumes;
  for (int domain = 0; domain < (options.MultipleDomains ? 2 : 1); ++domain)
  {
    std::vector<int> cells;
    bool retained = false;
    for (std::size_t id = 0; id < input.Cells.size(); ++id)
      if (!options.MultipleDomains || int(id % 2) == domain)
      {
        cells.push_back(int(id));
        retained = retained || mask[id] == 0;
      }
    const float spacing =
      !retained && options.GhostOnlyStep >= 0.f ? options.GhostOnlyStep : options.Step;
    volumes.push_back(MakeVolume(device,
                                 input,
                                 cells,
                                 options.CellData,
                                 spacing,
                                 options.Renumber,
                                 false,
                                 options.Transparent,
                                 nullptr,
                                 options.UnitDistance,
                                 options.RangeHigh,
                                 &mask));
  }
  if (options.EmptyDomain)
  {
    std::vector<int> cells(input.Cells.size());
    std::iota(cells.begin(), cells.end(), 0);
    const Mask empty(input.Cells.size(), 255);
    volumes.push_back(MakeVolume(device,
                                 input,
                                 cells,
                                 options.CellData,
                                 .03125f,
                                 false,
                                 false,
                                 options.Transparent,
                                 nullptr,
                                 options.UnitDistance,
                                 options.RangeHigh,
                                 &empty));
  }
  bool valid = true;
  for (auto volume : volumes)
  {
    bool v = false;
    anari_cpp::getProperty(device, volume, "valid", v);
    valid = valid && v;
  }
  CheckAll(comm, valid, "Local ghost source must pass field validation");
  auto world = World(device, volumes, options.Transformed, options.Opaque && rank == size - 1);
  auto frame =
    Frame(device, world, &comm, options.Perspective, options.View, options.Near, &options);
  CheckImage(device, comm, frame, mesh, options, name);
  const auto before = Render(device, frame, rank == 0);
  for (auto volume : volumes)
  {
    anari_cpp::setParameter(device, volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, volume);
  }
  const auto zero = Render(device, frame, rank == 0);
  bool same = true;
  if (rank == 0)
    for (std::size_t i = 0; i < before.Depths.size(); ++i)
      same = same && zero.Depths[i] == before.Depths[i] &&
        (options.Opaque || test_equal(zero.Colors[i], zero.Colors[0], 2.e-6f));
  CheckAll(comm, same, "Ghost-mask opacity updates must preserve retained geometric depth");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
}
void Updates(anari_cpp::Device device)
{
  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto mesh = Grid();
  Options options;
  options.CellData = true;
  options.Step = 0.f;
  auto input = LocalInput(mesh, options);
  auto mask = Ownership(input, mesh.Cells.size(), rank, size, options);
  std::vector<int> cells(input.Cells.size());
  std::iota(cells.begin(), cells.end(), 0);
  anari_cpp::SpatialField field{};
  auto volume = MakeVolume(
    device, input, cells, true, options.Step, false, false, false, &field, 1.f, 1.f, &mask);
  auto array = anari_cpp::newArray1D(device, ANARI_UINT8, mask.size());
  auto update = [&]()
  {
    mask = Ownership(input, mesh.Cells.size(), rank, size, options);
    auto* p = anari_cpp::map<unsigned char>(device, array);
    std::copy(mask.begin(), mask.end(), p);
    anari_cpp::unmap(device, array);
  };
  update();
  anari_cpp::setParameter(device, field, "viskores.cellGhost", array);
  anari_cpp::commitParameters(device, field);
  auto world = World(device, { volume }, false, false);
  auto frame = Frame(device, world, &comm, true, 0, .01f, &options);
  options.Perspective = true;
  CheckImage(device, comm, frame, mesh, options, "updates-initial");
  options.Permutation = 1;
  update();
  CheckImage(device, comm, frame, mesh, options, "updates-migrated-mask");
  options.OwnerRank = size - 1;
  update();
  CheckImage(device, comm, frame, mesh, options, "updates-root-ghost-only");
  options.AllEmpty = true;
  update();
  CheckImage(device, comm, frame, mesh, options, "updates-all-ghost");
  options.AllEmpty = false;
  options.OwnerRank = -1;
  options.Permutation = 0;
  update();
  CheckImage(device, comm, frame, mesh, options, "updates-restored");
  const Mask excluded = { 0, 255, 0, 0, 0, 0, 0, 0 };
  options.Excluded = &excluded;
  update();
  CheckImage(device, comm, frame, mesh, options, "updates-front-cell-excluded");
  options.Excluded = nullptr;
  update();
  mesh.Values.assign(mesh.Cells.size(), .8f);
  input.Values.assign(input.Cells.size(), .8f);
  anari_cpp::setParameterArray1D(
    device, field, "cell.data", input.Values.data(), input.Values.size());
  anari_cpp::commitParameters(device, field);
  CheckImage(device, comm, frame, mesh, options, "updates-cell-data");
  for (auto& p : mesh.Points)
    p[2] += .125f;
  for (auto& p : input.Points)
    p[2] += .125f;
  anari_cpp::setParameterArray1D(
    device, field, "vertex.position", input.Points.data(), input.Points.size());
  anari_cpp::commitParameters(device, field);
  CheckImage(device, comm, frame, mesh, options, "updates-coordinates");
  // A duplicated retained volume remains an error; explicit ghost exclusion
  // must not silently introduce a rank-priority overlap policy.
  if (rank == 0)
  {
    const anari_cpp::Volume duplicate[] = { volume, volume };
    anari_cpp::setParameterArray1D(device, world, "volume", duplicate, 2);
  }
  anari_cpp::commitParameters(device, world);
  const auto rejected = Render(device, frame, rank == 0);
  bool error = false;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  bool cleared = true;
  if (rank == 0)
    for (auto depth : rejected.Depths)
      cleared = cleared && depth == viskores::Infinity32();
  CheckAll(
    comm, error && cleared, "Duplicate retained owner must reject collectively and clear depth");
  anari_cpp::setParameterArray1D(device, world, "volume", &volume, 1);
  anari_cpp::commitParameters(device, world);
  CheckImage(device, comm, frame, mesh, options, "updates-overlap-recovery");
  if (size > 1)
  {
    // Unmask the same physical cell on every rank. Each local field remains
    // valid, but the distributed ownership contract is violated.
    mask[0] = 0;
    auto* p = anari_cpp::map<unsigned char>(device, array);
    std::copy(mask.begin(), mask.end(), p);
    anari_cpp::unmap(device, array);
    const auto duplicateOwner = Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    cleared = true;
    if (rank == 0)
      for (auto depth : duplicateOwner.Depths)
        cleared = cleared && depth == viskores::Infinity32();
    CheckAll(comm, error && cleared, "Duplicate cross-rank owner must reject collectively");
    update();
    CheckImage(device, comm, frame, mesh, options, "updates-owner-recovery");
  }
  // Ghost-only local domains may disagree in spacing; retained domains may not.
  if (size > 1)
  {
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", rank == 0 ? .125f : 0.f);
    anari_cpp::commitParameters(device, volume);
    Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    CheckAll(comm, error, "Inconsistent retained-domain sampling must still reject");
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", 0.f);
    anari_cpp::commitParameters(device, volume);
    CheckImage(device, comm, frame, mesh, options, "updates-sampling-recovery");
  }
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, volume);
  anari_cpp::release(device, field);
  anari_cpp::release(device, array);
}
void RunTests()
{
  auto device = loadANARIDevice();
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  const auto mesh = Connected(), grid = Grid();
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
      for (int partition = 0; partition < 3; ++partition)
      {
        Options o;
        o.CellData = cell;
        o.Perspective = perspective;
        o.Permutation = partition;
        o.Renumber = partition != 1;
        o.Step = partition == 0 ? 0.f : .125f;
        RunCase(device,
                MPI_COMM_WORLD,
                mesh,
                std::string("connected-") + (cell ? "cell" : "vertex") +
                  (perspective ? "-perspective" : "-orthographic") + "-partition-" +
                  std::to_string(partition),
                o);
      }
  for (bool cell : { false, true })
  {
    Options o;
    o.CellData = cell;
    o.Perspective = true;
    o.Transformed = true;
    RunCase(device, MPI_COMM_WORLD, mesh, cell ? "transformed-cell" : "transformed-vertex", o);
    o.Transformed = false;
    o.EmptyDomain = true;
    RunCase(device, MPI_COMM_WORLD, mesh, cell ? "separate-cell" : "separate-vertex", o);
    o.EmptyDomain = false;
    RunCase(
      device, MPI_COMM_WORLD, WarpedDisconnected(), cell ? "warped-cell" : "warped-vertex", o);
    RunCase(device,
            MPI_COMM_WORLD,
            TrapezoidInterface(),
            cell ? "trapezoid-cell" : "trapezoid-vertex",
            o);
  }
  Options o;
  o.EmptyRank = true;
  RunCase(device, MPI_COMM_WORLD, mesh, "empty-rank", o);
  o.AllEmpty = true;
  RunCase(device, MPI_COMM_WORLD, mesh, "all-empty", o);
  o = {};
  o.RootOnly = true;
  RunCase(device, MPI_COMM_WORLD, mesh, "mixed-on-root-only", o);
  o = {};
  o.MultipleDomains = true;
  o.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, "multiple-local-domains", o);
  o = {};
  o.Opaque = true;
  o.EmptyRank = true;
  o.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, "remote-opaque-clipping", o);
  o.Transformed = true;
  RunCase(device, MPI_COMM_WORLD, grid, "transformed-opaque-clipping", o);
  o = {};
  o.Transparent = true;
  RunCase(device, MPI_COMM_WORLD, mesh, "transparent-entry-depth", o);
  o = {};
  o.CustomCamera = true;
  o.Position = { 0, 0, .5f };
  o.Direction = { 0, 0, -1 };
  o.Up = { 0, 1, 0 };
  RunCase(device, MPI_COMM_WORLD, mesh, "camera-inside", o);
  auto reflected = mesh;
  for (auto& p : reflected.Points)
    p[0] = -p[0];
  o = {};
  o.CellData = true;
  RunCase(device, MPI_COMM_WORLD, reflected, "reflected", o);
  o = {};
  o.OwnerRank = WorldSize - 1;
  o.CellData = true;
  o.GhostOnlyStep = .03125f;
  RunCase(device, MPI_COMM_WORLD, mesh, "root-ghost-only-auto", o);
  o.Step = .125f;
  RunCase(device, MPI_COMM_WORLD, mesh, "root-ghost-only-explicit", o);
  o = {};
  o.AllEmpty = true;
  o.Analytic = true;
  o.ExpectedDepth = viskores::Infinity64();
  RunCase(device, MPI_COMM_WORLD, mesh, "analytic-all-ghost", o);
  o = {};
  o.EmptyDomain = true;
  RunCase(device, MPI_COMM_WORLD, mesh, "ghost-only-local-domain-auto", o);
  o.Step = .125f;
  RunCase(device, MPI_COMM_WORLD, mesh, "ghost-only-local-domain-explicit", o);
  // Exact face/edge rays require an owner even when its neighbors are remote.
  // Reassign cells to ranks and reverse local point/cell enumeration each time.
  const double a1 = 1. - std::pow(1. - double(Opacity), 1.);
  const double a2 = 1. - std::pow(1. - double(Opacity), 2.);
  auto boundary = [&](const Mesh& m,
                      const char* name,
                      viskores::Vec3f_32 position,
                      viskores::Vec3f_32 direction,
                      viskores::Vec3f_32 up,
                      viskores::Vec4f_64 expected,
                      double depth,
                      float nearPlane = .01f,
                      float farPlane = 1000.f,
                      bool transformed = false)
  {
    for (int partition = 0; partition < 3; ++partition)
    {
      Options b;
      b.CellData = true;
      b.CustomCamera = true;
      b.Position = position;
      b.Direction = direction;
      b.Up = up;
      b.Analytic = true;
      b.ExpectedColor = expected;
      b.ExpectedDepth = depth;
      b.Permutation = partition;
      b.Renumber = partition != 1;
      b.Near = nearPlane;
      b.Far = farPlane;
      b.Transformed = transformed;
      RunCase(device,
              MPI_COMM_WORLD,
              m,
              std::string(name) + "-partition-" + std::to_string(partition),
              b);
    }
  };
  boundary(mesh,
           "crossing-hex-pyramid",
           { 0, 0, 4 },
           { 0, 0, -1 },
           { 0, 1, 0 },
           { a1, 0, (1. - a1) * a1, 1. - (1. - a1) * (1. - a1) },
           3.);
  const double ah = 1. - std::sqrt(1. - double(Opacity));
  boundary(mesh,
           "near-far-cross-type",
           { 0, 0, 4 },
           { 0, 0, -1 },
           { 0, 1, 0 },
           { ah, 0, (1. - ah) * ah, a1 },
           3.5,
           3.5f,
           4.5f);
  boundary(
    mesh, "shared-cross-type-edge", { 1, 3, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { a2, 0, 0, a2 }, 2.);
  boundary(
    mesh, "coplanar-hex-pyramid", { 0, 3, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { a2, 0, 0, a2 }, 2.);
  boundary(
    mesh, "coplanar-hex-wedge", { 1, 0, 3 }, { 0, 0, -1 }, { 0, 1, 0 }, { 0, a1, 0, a1 }, 3.);
  const double at = 1. - std::pow(1. - double(Opacity), .75);
  boundary(mesh,
           "coplanar-wedge-tet",
           { 4, -.5f, 0 },
           { -1, 0, 0 },
           { 0, 0, 1 },
           { at, 0, 0, at },
           2.25,
           .01f,
           3.f);
  boundary(PyramidTetrahedron(),
           "coplanar-pyramid-tet",
           { .5f, 3, 0 },
           { 0, -1, 0 },
           { 0, 0, 1 },
           { a1, 0, 0, a1 },
           2.5);
  boundary(WedgePyramid(),
           "coplanar-wedge-pyramid",
           { .5f, 0, 3 },
           { 0, 0, -1 },
           { 0, 1, 0 },
           { 0, 0, a2, a2 },
           2.);
  boundary(TrapezoidInterface(),
           "trapezoid-shared-quad",
           { .25f, 0, 2 },
           { .25f, 0, -1 },
           { 0, 1, 0 },
           { 0, a2, 0, a2 },
           std::sqrt(1.0625));
  boundary(WarpedDisconnected(),
           "warped-two-intervals",
           { 0, 0, -.16f },
           { 1, 1, 1 },
           { 0, 0, 1 },
           { ah, 0, 0, ah },
           .01);
  const double transmission = 1. - a1;
  boundary(grid,
           "interleaved-mixed-fields",
           { 0, 0, 4 },
           { 0, 0, -1 },
           { 0, 1, 0 },
           { a1 * (1. + transmission * transmission),
             0.,
             a1 * transmission * (1. + transmission * transmission),
             1. - std::pow(transmission, 4) },
           3.);
  // Rotation changes the world-axis tie breaker: the hex now owns this
  // coplanar quad ray, whereas the untransformed wedge owns it above.
  boundary(mesh,
           "transformed-shared-quad",
           { .125f, -.75f, 1.625f },
           { 0, 0, -1 },
           { 0, 1, 0 },
           { 0, 0, ah, ah },
           1.5,
           .01f,
           1000.f,
           true);
  const Mask excluded = { 0, 255, 0, 0 };
  o = {};
  o.CellData = true;
  o.CustomCamera = true;
  o.Up = { 0, 1, 0 };
  o.Excluded = &excluded;
  o.Analytic = true;
  o.ExpectedColor = { 0, 0, a1, a1 };
  o.ExpectedDepth = 4.;
  RunCase(device, MPI_COMM_WORLD, mesh, "front-pyramid-globally-excluded", o);
  Updates(device);
  MPI_Comm subcomm = MPI_COMM_NULL;
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, rank, &subcomm);
  o = {};
  o.CellData = true;
  RunCase(device, subcomm, mesh, "subcommunicator-" + std::to_string(rank % 2), o);
  MPI_Comm_free(&subcomm);
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &subcomm);
  RunCase(device, subcomm, mesh, "reversed-communicator", o);
  MPI_Comm_free(&subcomm);
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMPIGhostVolume(int argc, char* argv[])
{
  int provided = 0;
  MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
  int result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
  MPI_Finalize();
  return result;
}
