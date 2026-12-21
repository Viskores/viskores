//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#include "ANARITestCommon.h"
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/rendering/raytracing/TriangleIntersections.h>
#include <viskores/rendering/raytracing/BVHTraverser.h>
#include <mpi.h>
#include <viskores/cont/Invoker.h>
#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/worklet/WorkletMapField.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numeric>
#include <vector>

namespace
{
constexpr unsigned int Width = 80, Height = 60;
constexpr float Opacity = .35f;
int WorldSize = 1;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};
struct CheckIntersectionPredicates : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, WholeArrayIn, FieldOut);
  using ExecutionSignature = void(_2, _3);
  template <typename Portal>
  VISKORES_EXEC void operator()(const Portal& bounds, viskores::UInt8& passed) const
  {
    const viskores::Vec3f_64 points[] = { { -1., -1., .25 }, { 1., 1., .25 }, { 1., 1., 1. } };
    const int orders[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 },
                               { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    bool ok = true;
    for (int permutation = 0; permutation < 6; ++permutation)
    {
      viskores::rendering::raytracing::WaterTight intersect;
      double distance = 42., u = 0., v = 0.;
      const auto& order = orders[permutation];
      intersect.IntersectTri(points[order[0]],
                             points[order[1]],
                             points[order[2]],
                             viskores::Vec3f_64(double(1.e-7f), double(1.e-7f), -1.),
                             distance,
                             u,
                             v,
                             viskores::Vec3f_64(0., 0., 4.));
      ok = ok && distance == -1.;
      intersect.IntersectTri(points[order[0]],
                             points[order[1]],
                             points[order[2]],
                             viskores::Vec3f_64(.2, -.2, 0.),
                             distance,
                             u,
                             v,
                             viskores::Vec3f_64(-.1, .1, .5));
      ok = ok && viskores::Abs(distance - .5) < 1.e-12;
      const viskores::Vec3f_64 edge[] = { { -1., -1., 1. }, { 1., -1., 1. }, { 1., 1., 1. } };
      intersect.IntersectTri(edge[order[0]],
                             edge[order[1]],
                             edge[order[2]],
                             viskores::Vec3f_64(double(1.e-7f), double(1.e-7f), -1.),
                             distance,
                             u,
                             v,
                             viskores::Vec3f_64(0., 0., 4.));
      ok = ok && viskores::Abs(distance - 3.) < 1.e-12;
    }
    bool left = false, right = false;
    viskores::rendering::raytracing::IntersectAABB(bounds,
                                                   0,
                                                   viskores::Vec3f_64(0., 0., -4.),
                                                   viskores::Vec3f_64(0., 0., -1.),
                                                   10.,
                                                   left,
                                                   right,
                                                   0.);
    ok = ok && left && right;
    viskores::rendering::raytracing::IntersectAABB(bounds,
                                                   0,
                                                   viskores::Vec3f_64(2., 0., -4.),
                                                   viskores::Vec3f_64(0., 0., -1.),
                                                   10.,
                                                   left,
                                                   right,
                                                   0.);
    passed = ok && !left && !right;
  }
};

struct Mesh
{
  std::vector<viskores::Vec3f_32> Points;
  std::vector<std::array<unsigned int, 4>> Cells;
  std::vector<float> Values;
};
void CheckAll(MPI_Comm comm, bool ok, const char* message)
{
  int local = ok ? 1 : 0, global = 0;
  MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(global != 0, message);
}
Mesh Grid(bool edge = false, bool transverse = false)
{
  Mesh mesh;
  const std::vector<float> cuts = { -1.f, 0.f, .25f, 1.f }, ends = { -1.f, 1.f },
                           center = { -1.f, 0.f, 1.f };
  const auto& xs = transverse ? cuts : (edge ? center : ends);
  const auto& ys = edge ? center : ends;
  const auto& zs = transverse ? ends : cuts;
  const unsigned int nx = static_cast<unsigned int>(xs.size()),
                     ny = static_cast<unsigned int>(ys.size());
  for (float z : zs)
    for (float y : ys)
      for (float x : xs)
        mesh.Points.emplace_back(x, y, z);
  const unsigned int tetra[6][4] = { { 0, 1, 3, 7 }, { 0, 3, 2, 7 }, { 0, 2, 6, 7 },
                                     { 0, 6, 4, 7 }, { 0, 4, 5, 7 }, { 0, 5, 1, 7 } };
  for (unsigned int z = 0; z + 1 < zs.size(); ++z)
    for (unsigned int y = 0; y + 1 < ys.size(); ++y)
      for (unsigned int x = 0; x + 1 < xs.size(); ++x)
      {
        unsigned int vertices[8];
        for (unsigned int k = 0; k < 8; ++k)
          vertices[k] = (x + (k & 1)) + nx * ((y + ((k >> 1) & 1)) + ny * (z + ((k >> 2) & 1)));
        for (const auto& cell : tetra)
        {
          mesh.Cells.push_back(
            { vertices[cell[0]], vertices[cell[1]], vertices[cell[2]], vertices[cell[3]] });
          mesh.Values.push_back(
            mesh.Cells.size() % 3 == 0 ? 1.f : (mesh.Cells.size() % 3 == 1 ? .1f : .6f));
        }
      }
  return mesh;
}
Mesh FacePair()
{
  return { { { 0.f, -1.f, -1.f },
             { 0.f, 1.f, -1.f },
             { 0.f, 0.f, 1.f },
             { -1.f, 0.f, 0.f },
             { 1.f, 0.f, 0.f } },
           { { 0, 1, 2, 3 }, { 0, 1, 2, 4 } },
           { 0.f, 1.f } };
}
Mesh EdgeFan()
{
  return { { { 0.f, 0.f, -1.f },
             { 0.f, 0.f, 1.f },
             { 1.f, 0.f, 0.f },
             { 0.f, 1.f, 0.f },
             { -1.f, 0.f, 0.f },
             { 0.f, -1.f, 0.f } },
           { { 0, 1, 2, 3 }, { 0, 1, 3, 4 }, { 0, 1, 4, 5 }, { 0, 1, 5, 2 } },
           { 1.f, 0.f, 0.f, 0.f } };
}
Mesh VertexFan()
{
  Mesh mesh;
  mesh.Points = { { 0.f, 0.f, 0.f },  { 1.f, 0.f, 0.f }, { -1.f, 0.f, 0.f }, { 0.f, 1.f, 0.f },
                  { 0.f, -1.f, 0.f }, { 0.f, 0.f, 1.f }, { 0.f, 0.f, -1.f } };
  for (unsigned int z = 0; z < 2; ++z)
    for (unsigned int y = 0; y < 2; ++y)
      for (unsigned int x = 0; x < 2; ++x)
      {
        mesh.Cells.push_back({ 0, 1 + x, 3 + y, 5 + z });
        mesh.Values.push_back(z == 1 && x == 0 && y == 0 ? 1.f : 0.f);
      }
  return mesh;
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
                             bool transparent = false)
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
    vertexValues.push_back(.47f + .07f * p[0] + .03f * p[1] + .17f * p[2]);
  }
  if (renumber)
    std::reverse(selection.begin(), selection.end());
  std::vector<unsigned int> indices, starts;
  std::vector<unsigned char> types(selection.size(), 10);
  for (int id : selection)
  {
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
  anari_cpp::commitParameters(device, field);
  auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
  anari_cpp::setParameter(device, volume, "opacity", transparent ? 0.f : Opacity);
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  anari_cpp::setParameter(device,
                          volume,
                          "valueRange",
                          cellData ? viskores::Vec2f_32(0.f, 1.f)
                                   : viskores::Vec2f_32(-.13f, 1.17f));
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
anari_cpp::Frame Frame(anari_cpp::Device device,
                       anari_cpp::World world,
                       MPI_Comm* comm,
                       bool perspective,
                       int view = 0,
                       float nearPlane = .01f)
{
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, perspective ? "perspective" : "orthographic");
  const viskores::Vec3f_32 position = view == 1
    ? viskores::Vec3f_32(0.f, 0.f, -4.f)
    : (view == 2 ? viskores::Vec3f_32(4.f, 0.f, 0.f) : viskores::Vec3f_32(0.f, 0.f, 4.f));
  anari_cpp::setParameter(device, camera, "position", position);
  anari_cpp::setParameter(device, camera, "direction", -position);
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", 3.2f);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  anari_cpp::setParameter(device, camera, "near", nearPlane);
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
                         "Missing MPI tetrahedral channels");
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
bool Save(const std::string& name, const Image& image)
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
          const float t = viskores::Clamp((image.Depths[i] - 2.f) / 5.f, 0.f, 1.f);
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
      "interop/anari/mpi-tetra/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const Mesh& mesh,
             const std::string& name,
             bool cellData,
             float step,
             bool perspective,
             int permutation = 0,
             bool emptyRank = false,
             bool multiple = false,
             int view = 0,
             bool transformed = false,
             bool mixed = false,
             bool transparent = false,
             int analytic = 0,
             float nearPlane = .01f,
             bool empty = false)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  std::vector<anari_cpp::Volume> volumes;
  const int active = emptyRank ? std::min(2, size) : size;
  for (int group = 0; group < (multiple ? 2 : 1); ++group)
  {
    std::vector<int> cells;
    for (std::size_t id = 0; id < mesh.Cells.size() && !empty; ++id)
      if ((static_cast<int>(id) + permutation) % active == rank &&
          (!multiple || int(id % 2) == group))
        cells.push_back(static_cast<int>(id));
    if (!cells.empty())
      volumes.push_back(MakeVolume(device, mesh, cells, cellData, step, true, false, transparent));
  }
  std::vector<int> all(empty ? 0 : mesh.Cells.size());
  std::iota(all.begin(), all.end(), 0);
  std::vector<anari_cpp::Volume> referenceVolumes;
  if (!all.empty())
    referenceVolumes.push_back(
      MakeVolume(device, mesh, all, cellData, step, false, transformed, transparent));
  auto world = World(device, volumes, transformed, mixed && rank == size - 1);
  auto reference = World(device, referenceVolumes, false, mixed);
  auto frame = Frame(device, world, &comm, perspective, view, nearPlane);
  auto serialFrame = Frame(device, reference, nullptr, perspective, view, nearPlane);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI tetrahedral frame failed");
  const auto serial = Render(device, serialFrame, true);
  bool ok = true;
  float colorError = 0.f, depthError = 0.f;
  std::size_t masks = 0;
  if (rank == 0)
  {
    ok = Equal(serial, actual, colorError, depthError, masks);
    if (analytic)
    {
      const auto i = (Height / 2) * Width + Width / 2;
      const float length = analytic == 3 ? 1.f : 2.f;
      const float alpha = transparent ? 0.f : 1.f - std::pow(1.f - Opacity, length);
      viskores::Vec4f_32 volume(alpha, 0.f, 0.f, alpha);
      if (analytic == 4)
      {
        const float a = 1.f - std::pow(1.f - Opacity, 1.f);
        volume = { a, 0.f, a * (1.f - a), 1.f - (1.f - a) * (1.f - a) };
      }
      const auto expected = volume + actual.Colors[0] * (1.f - volume[3]);
      ok = ok && test_equal(expected, actual.Colors[i], 3.e-5f) &&
        std::abs(actual.Depths[i] - (analytic == 3 ? 4.f : 3.f)) < 3.e-5f;
    }
    ok = Save(name + "-mpi", actual) && Save(name + "-serial", serial) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-tetra/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << colorError << "\nmaxDepth " << depthError
            << "\nhitMaskDifference " << masks << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << colorError
              << ", maxDepth=" << depthError << ", masks=" << masks << ", analytic=" << analytic
              << ", ok=" << ok << '\n';
  }
  CheckAll(comm, ok, "MPI tetrahedral output differs from Serial or analytic ownership result");
  // Repeated frames and opacity updates must preserve owned geometric entry depths.
  for (auto volume : volumes)
  {
    anari_cpp::setParameter(device, volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, volume);
  }
  const auto zero = Render(device, frame, rank == 0);
  if (rank == 0)
    for (std::size_t i = 0; i < zero.Depths.size(); ++i)
      ok = ok && zero.Depths[i] == actual.Depths[i] &&
        (mixed || test_equal(zero.Colors[i], zero.Colors[0], 2.e-6f));
  CheckAll(comm, ok, "Opacity updates must preserve MPI tetrahedral depth");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, serialFrame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, reference);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
  for (auto volume : referenceVolumes)
    anari_cpp::release(device, volume);
}
void RejectionRecovery(anari_cpp::Device device)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &size);
  MPI_Comm comm = MPI_COMM_WORLD;
  const auto mesh = FacePair();
  std::vector<int> cells;
  for (int id = 0; id < 2; ++id)
    if (id % size == rank)
      cells.push_back(id);
  std::vector<anari_cpp::Volume> volumes;
  if (!cells.empty())
    volumes.push_back(MakeVolume(device, mesh, cells, true, .125f, true));
  auto world = World(device, volumes, false, false);
  auto frame = Frame(device, world, &comm, false);
  const auto before = Render(device, frame, rank == 0);
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(
      device, world, "volume", std::vector<anari_cpp::Volume>{ volumes[0], volumes[0] }.data(), 2);
  anari_cpp::commitParameters(device, world);
  Render(device, frame, rank == 0);
  bool error = false;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, error, "Overlapping tetrahedral volumes must reject collectively");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  const auto after = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI tetrahedral frame must recover after overlap");
  float c = 0.f, d = 0.f;
  std::size_t mask = 0;
  CheckAll(comm,
           rank != 0 || Equal(before, after, c, d, mask),
           "Recovery must restore the original image");
  // A disjoint hex on one rank must compose with distributed tetrahedra and
  // match a Serial mixed-shape world. Removing it restores the original frame.
  anari_cpp::Volume hex{};
  bool validHex = true;
  if (rank == 0)
  {
    auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "unstructured");
    const viskores::Vec3f_32 points[] = { { -1.f, -1.f, -4.f }, { 1.f, -1.f, -4.f },
                                          { 1.f, 1.f, -4.f },   { -1.f, 1.f, -4.f },
                                          { -1.f, -1.f, -2.f },  { 1.f, -1.f, -2.f },
                                          { 1.f, 1.f, -2.f },    { -1.f, 1.f, -2.f } };
    const unsigned int indices[] = { 0, 1, 2, 3, 4, 5, 6, 7 }, starts[] = { 0 };
    const unsigned char types[] = { 12 };
    const float values[] = { .5f };
    anari_cpp::setParameterArray1D(device, field, "vertex.position", points, 8);
    anari_cpp::setParameterArray1D(device, field, "index", indices, 8);
    anari_cpp::setParameterArray1D(device, field, "cell.index", starts, 1);
    anari_cpp::setParameterArray1D(device, field, "cell.type", types, 1);
    anari_cpp::setParameterArray1D(device, field, "cell.data", values, 1);
    anari_cpp::commitParameters(device, field);
    anari_cpp::getProperty(device, field, "valid", validHex);
    hex = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
    anari_cpp::setAndReleaseParameter(device, hex, "value", field);
    anari_cpp::setParameter(device, hex, "viskores.sampleDistance", .125f);
    anari_cpp::commitParameters(device, hex);
    auto withHex = volumes;
    withHex.push_back(hex);
    anari_cpp::setParameterArray1D(device, world, "volume", withHex.data(), withHex.size());
    anari_cpp::commitParameters(device, world);
  }
  CheckAll(comm, validHex, "Hex must be valid before exercising mixed-shape MPI rendering");
  const auto mixed = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI frames must accept distributed tetrahedra and a disjoint hex");
  bool matches = true;
  if (rank == 0)
  {
    auto complete = MakeVolume(device, mesh, { 0, 1 }, true, .125f, false);
    auto reference = World(device, { complete, hex }, false, false);
    auto referenceFrame = Frame(device, reference, nullptr, false);
    const auto expected = Render(device, referenceFrame, true);
    matches = Equal(expected, mixed, c, d, mask) && Save("mixed-tetra-hex-mpi", mixed) &&
      Save("mixed-tetra-hex-serial", expected);
    anari_cpp::release(device, referenceFrame);
    anari_cpp::release(device, reference);
    anari_cpp::release(device, complete);
  }
  CheckAll(comm, matches, "Mixed tetrahedral/hexahedral MPI frame must match Serial");
  if (rank == 0)
  {
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
    anari_cpp::commitParameters(device, world);
    anari_cpp::release(device, hex);
  }
  const auto recovered = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm,
           !error && (rank != 0 || Equal(before, recovered, c, d, mask)),
           "MPI frame must restore its image after removing a hex volume");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
}
void RunTests()
{
  auto device = loadANARIDevice();
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  {
    const std::vector<viskores::Vec4f_32> nodes = { { -1.f, -1.f, -1.f, 0.f },
                                                    { 1.f, 1.f, 0.f, -1.f },
                                                    { -1.f, 1.f, 1.f, 1.f } };
    viskores::cont::ArrayHandle<viskores::UInt8> passed;
    viskores::cont::Invoker invoke;
    invoke(CheckIntersectionPredicates{},
           viskores::cont::make_ArrayHandleConstant(0, 1),
           viskores::cont::make_ArrayHandle(nodes, viskores::CopyFlag::On),
           passed);
    CheckAll(MPI_COMM_WORLD,
             passed.ReadPortal().Get(0) != 0,
             "Coplanar triangle events and exact parallel slabs must be handled correctly");
  }
  const auto grid = Grid(), face = FacePair(), edge = EdgeFan(), vertex = VertexFan();
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
      for (int permutation = 0; permutation < 2; ++permutation)
        RunCase(device,
                MPI_COMM_WORLD,
                grid,
                std::string(cell ? "cell" : "vertex") +
                  (perspective ? "-perspective" : "-orthographic") + "-partition-" +
                  std::to_string(permutation),
                cell,
                permutation ? .125f : 0.f,
                perspective,
                permutation);
  RunCase(
    device, MPI_COMM_WORLD, grid, "multiple-local-domains", true, .125f, true, 1, false, true);
  RunCase(device, MPI_COMM_WORLD, grid, "empty-rank", false, .125f, false, 0, true);
  RunCase(device,
          MPI_COMM_WORLD,
          grid,
          "all-empty",
          true,
          .125f,
          false,
          0,
          false,
          false,
          0,
          false,
          false,
          false,
          0,
          .01f,
          true);
  RunCase(device,
          MPI_COMM_WORLD,
          face,
          "shared-face",
          true,
          .125f,
          false,
          0,
          false,
          false,
          0,
          false,
          false,
          false,
          1);
  RunCase(device,
          MPI_COMM_WORLD,
          face,
          "shared-face-swapped",
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          false,
          false,
          false,
          1);
  RunCase(device,
          MPI_COMM_WORLD,
          edge,
          "shared-edge",
          true,
          .125f,
          false,
          0,
          false,
          false,
          0,
          false,
          false,
          false,
          2);
  RunCase(device,
          MPI_COMM_WORLD,
          edge,
          "shared-edge-swapped",
          true,
          .125f,
          false,
          1,
          false,
          true,
          0,
          false,
          false,
          false,
          2);
  RunCase(device,
          MPI_COMM_WORLD,
          vertex,
          "clipped-shared-vertex",
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          false,
          false,
          false,
          3,
          4.f);
  RunCase(device,
          MPI_COMM_WORLD,
          face,
          "crossing-shared-face",
          true,
          .125f,
          false,
          1,
          false,
          false,
          2,
          false,
          false,
          false,
          4);
  RunCase(device,
          MPI_COMM_WORLD,
          face,
          "reverse-view",
          true,
          .125f,
          false,
          1,
          false,
          false,
          1,
          false,
          false,
          false,
          1);
  RunCase(device,
          MPI_COMM_WORLD,
          face,
          "zero-opacity",
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          false,
          false,
          true,
          1);
  RunCase(device,
          MPI_COMM_WORLD,
          Grid(false, true),
          "transformed-shared-face",
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          true);
  RunCase(device, MPI_COMM_WORLD, Grid(true), "fine-edge-partitions", true, .125f, false, 1);
  RunCase(device,
          MPI_COMM_WORLD,
          grid,
          "mixed-opaque",
          true,
          .125f,
          false,
          1,
          true,
          false,
          0,
          false,
          true);
  RejectionRecovery(device);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm reversed;
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &reversed);
  RunCase(device,
          reversed,
          edge,
          "reversed-communicator",
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          false,
          false,
          false,
          2);
  MPI_Comm_free(&reversed);
  MPI_Comm split;
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, -rank, &split);
  RunCase(device,
          split,
          face,
          "split-" + std::to_string(rank % 2),
          true,
          .125f,
          false,
          1,
          false,
          false,
          0,
          false,
          false,
          false,
          1);
  MPI_Comm_free(&split);
  MPI_Barrier(MPI_COMM_WORLD);
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMPITetraVolume(int argc, char* argv[])
{
  int initialized = 0, provided = MPI_THREAD_SINGLE;
  MPI_Initialized(&initialized);
  if (!initialized)
    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
  const int result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
  if (!initialized)
    MPI_Finalize();
  return result;
}
