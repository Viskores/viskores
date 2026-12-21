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
#include <mpi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numeric>
#include <vector>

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
  std::vector<std::array<unsigned int, 8>> Cells;
  std::vector<float> Values, VertexValues;
};
float TrilinearValue(const viskores::Vec3f_32& point)
{
  return .2f + .5f * (.5f * (point[0] + 1.f)) * (.5f * (point[1] + 1.f)) * (.5f * (point[2] + 1.f));
}
Mesh Grid(const std::vector<float>& xs, const std::vector<float>& ys, const std::vector<float>& zs)
{
  Mesh mesh;
  for (float z : zs)
    for (float y : ys)
      for (float x : xs)
      {
        mesh.Points.emplace_back(x, y, z);
        mesh.VertexValues.push_back(TrilinearValue(mesh.Points.back()));
      }
  const auto nx = static_cast<unsigned int>(xs.size()), ny = static_cast<unsigned int>(ys.size());
  const unsigned int order[] = { 0, 1, 3, 2, 4, 5, 7, 6 };
  for (unsigned int z = 0; z + 1 < zs.size(); ++z)
    for (unsigned int y = 0; y + 1 < ys.size(); ++y)
      for (unsigned int x = 0; x + 1 < xs.size(); ++x)
      {
        std::array<unsigned int, 8> cell;
        for (int v = 0; v < 8; ++v)
        {
          const auto bits = order[v];
          cell[v] =
            (x + (bits & 1)) + nx * ((y + ((bits >> 1) & 1)) + ny * (z + ((bits >> 2) & 1)));
        }
        mesh.Cells.push_back(cell);
        mesh.Values.push_back(
          mesh.Cells.size() % 3 == 0 ? 1.f : (mesh.Cells.size() % 3 == 1 ? .1f : .6f));
      }
  return mesh;
}
Mesh Grid(bool edge = false, bool transverse = false)
{
  const std::vector<float> cuts = { -1.f, 0.f, .25f, 1.f }, ends = { -1.f, 1.f },
                           center = { -1.f, 0.f, 1.f };
  return Grid(transverse ? cuts : center, edge ? center : ends, transverse ? ends : cuts);
}
Mesh FacePair()
{
  auto mesh = Grid({ -1.f, 0.f, 1.f }, { -1.f, 1.f }, { -1.f, 1.f });
  mesh.Values = { 0.f, 1.f };
  return mesh;
}
Mesh EdgeFan()
{
  auto mesh = Grid({ -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f }, { -1.f, 1.f });
  mesh.Values = { 0.f, 0.f, 0.f, 1.f };
  return mesh;
}
Mesh VertexFan()
{
  auto mesh = Grid({ -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f });
  mesh.Values.assign(8, 0.f);
  mesh.Values[3] = 1.f; // +x,+y,-z owns a clipped ray starting at the shared vertex.
  return mesh;
}
Mesh Tapered()
{
  auto mesh = Grid(true);
  for (auto& point : mesh.Points)
  {
    const float w = .5f * (point[2] + 1.f);
    point[0] *= 1.f - .5f * w;
    point[1] *= 1.f - .25f * w;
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
                             anari_cpp::SpatialField* retainedField = nullptr)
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
  std::vector<unsigned char> types(selection.size(), 12);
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
    for (int i = 0; i <= 64; ++i)
    {
      const float t = float(i) / 64.f;
      colors.emplace_back(t, 4.f * t * (1.f - t), 1.f - t);
    }
  anari_cpp::setParameterArray1D(device, volume, "color", colors.data(), colors.size());
  anari_cpp::setParameter(device, volume, "opacity", transparent ? 0.f : Opacity);
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  anari_cpp::setParameter(device,
                          volume,
                          "valueRange",
                          cellData ? viskores::Vec2f_32(0.f, 1.f)
                                   : viskores::Vec2f_32(.2f, .7f));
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
                         "Missing MPI hexahedral channels");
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
      "interop/anari/mpi-hex/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
struct Options
{
  bool CellData = false, Perspective = false, EmptyRank = false, MultipleDomains = false;
  bool Transformed = false, Opaque = false, Transparent = false, AllEmpty = false, Renumber = true;
  int Permutation = 0, View = 0, Analytic = 0;
  float Step = .125f, Near = .01f;
};
void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const Mesh& mesh,
             const std::string& name,
             const Options& options)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  std::vector<anari_cpp::Volume> volumes;
  const int active = options.EmptyRank ? std::min(2, size) : size;
  for (int group = 0; group < (options.MultipleDomains ? 2 : 1); ++group)
  {
    std::vector<int> cells;
    for (std::size_t id = 0; id < mesh.Cells.size() && !options.AllEmpty; ++id)
      if ((static_cast<int>(id) + options.Permutation) % active == rank &&
          (!options.MultipleDomains || int(id / active) % 2 == group))
        cells.push_back(static_cast<int>(id));
    if (!cells.empty())
      volumes.push_back(MakeVolume(device,
                                   mesh,
                                   cells,
                                   options.CellData,
                                   options.Step,
                                   options.Renumber,
                                   false,
                                   options.Transparent));
  }
  if (options.MultipleDomains)
  {
    int count = static_cast<int>(volumes.size()), maximum = 0;
    MPI_Allreduce(&count, &maximum, 1, MPI_INT, MPI_MAX, comm);
    CheckAll(
      comm, maximum >= 2, "Multiple-domain fixture must exercise more than one local volume");
  }
  std::vector<int> all(options.AllEmpty ? 0 : mesh.Cells.size());
  std::iota(all.begin(), all.end(), 0);
  std::vector<anari_cpp::Volume> referenceVolumes;
  if (!all.empty())
    referenceVolumes.push_back(MakeVolume(device,
                                          mesh,
                                          all,
                                          options.CellData,
                                          options.Step,
                                          false,
                                          options.Transformed,
                                          options.Transparent));
  auto world = World(device, volumes, options.Transformed, options.Opaque && rank == size - 1);
  auto reference = World(device, referenceVolumes, false, options.Opaque);
  auto frame = Frame(device, world, &comm, options.Perspective, options.View, options.Near);
  auto serialFrame =
    Frame(device, reference, nullptr, options.Perspective, options.View, options.Near);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI hexahedral frame failed");
  const auto serial = Render(device, serialFrame, true);
  bool ok = true;
  float colorError = 0.f, depthError = 0.f;
  std::size_t masks = 0;
  if (rank == 0)
  {
    ok = Equal(serial, actual, colorError, depthError, masks);
    if (options.Analytic)
    {
      const auto i = (Height / 2) * Width + Width / 2;
      const float length = options.Analytic == 3 ? 1.f : 2.f;
      const float alpha = options.Transparent ? 0.f : 1.f - std::pow(1.f - Opacity, length);
      viskores::Vec4f_32 volume(alpha, 0.f, 0.f, alpha);
      if (options.Analytic == 4)
      {
        const float a = 1.f - std::pow(1.f - Opacity, 1.f);
        volume = { a, 0.f, a * (1.f - a), 1.f - (1.f - a) * (1.f - a) };
      }
      const auto expected = volume + actual.Colors[0] * (1.f - volume[3]);
      ok = ok && test_equal(expected, actual.Colors[i], 3.e-5f) &&
        std::abs(actual.Depths[i] - (options.Analytic == 3 ? 4.f : 3.f)) < 3.e-5f;
    }
    ok = Save(name + "-mpi", actual) && Save(name + "-serial", serial) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-hex/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << colorError << "\nmaxDepth " << depthError
            << "\nhitMaskDifference " << masks << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << colorError
              << ", maxDepth=" << depthError << ", masks=" << masks
              << ", analytic=" << options.Analytic << ", ok=" << ok << '\n';
  }
  CheckAll(comm, ok, "MPI hexahedral output differs from Serial or analytic ownership result");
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
        (options.Opaque || test_equal(zero.Colors[i], zero.Colors[0], 2.e-6f));
  CheckAll(comm, ok, "Opacity updates must preserve MPI hexahedral depth");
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
  CheckAll(comm, error, "Overlapping hexahedral volumes must reject collectively");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  const auto after = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI hexahedral frame must recover after overlap");
  float c = 0.f, d = 0.f;
  std::size_t mask = 0;
  CheckAll(comm,
           rank != 0 || Equal(before, after, c, d, mask),
           "Recovery must restore the original image");
  // A valid warped field on one rank, followed by a field-only planar update.
  anari_cpp::Volume warped{};
  anari_cpp::SpatialField warpedField{};
  bool valid = true;
  if (rank == 0)
  {
    auto curved = mesh;
    for (auto& point : curved.Points)
      point[2] += .125f * point[0] * point[1];
    warped = MakeVolume(device, curved, { 0, 1 }, true, .125f, false, false, false, &warpedField);
    anari_cpp::getProperty(device, warpedField, "valid", valid);
    anari_cpp::setParameterArray1D(device, world, "volume", &warped, 1);
  }
  else
    anari_cpp::unsetParameter(device, world, "volume");
  anari_cpp::commitParameters(device, world);
  CheckAll(comm, valid, "Warped fixture must pass field validation");
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "A valid warped hex on one rank must render collectively");
  if (rank == 0)
  {
    anari_cpp::setParameterArray1D(
      device, warpedField, "vertex.position", mesh.Points.data(), mesh.Points.size());
    anari_cpp::commitParameters(device, warpedField);
  }
  const auto planar = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm,
           !error && (rank != 0 || Equal(before, planar, c, d, mask)),
           "A field-only warped-to-planar update must recover native MPI rendering");
  // A valid wedge on one rank must render, then restore the distributed hex world.
  if (rank == 0)
  {
    const viskores::Vec3f_32 points[] = { { -1, -1, -1 }, { 1, -1, -1 }, { -1, 1, -1 },
                                          { -1, -1, 1 },  { 1, -1, 1 },  { -1, 1, 1 } };
    const unsigned int indices[] = { 0, 1, 2, 3, 4, 5 }, starts[] = { 0 };
    const unsigned char types[] = { 13 };
    const float values[] = { .5f };
    anari_cpp::setParameterArray1D(device, warpedField, "vertex.position", points, 6);
    anari_cpp::setParameterArray1D(device, warpedField, "index", indices, 6);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.index", starts, 1);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.type", types, 1);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.data", values, 1);
    anari_cpp::commitParameters(device, warpedField);
    anari_cpp::getProperty(device, warpedField, "valid", valid);
  }
  CheckAll(comm, valid, "Wedge fixture must be a valid field");
  const auto wedgeImage = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "A valid wedge on one rank must render collectively");
  bool same = true;
  if (rank == 0)
  {
    auto referenceWorld = World(device, { warped }, false, false);
    auto referenceFrame = Frame(device, referenceWorld, nullptr, false);
    same = Equal(Render(device, referenceFrame, true), wedgeImage, c, d, mask);
    anari_cpp::release(device, referenceFrame);
    anari_cpp::release(device, referenceWorld);
  }
  CheckAll(comm, same, "Single-rank wedge contribution must match Serial");
  // A pyramid on one rank must also render and match a complete Serial scene.
  if (rank == 0)
  {
    const viskores::Vec3f_32 points[] = {
      { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 }, { 0, 0, 1 }
    };
    const unsigned int indices[] = { 0, 1, 2, 3, 4 };
    const unsigned char types[] = { 14 };
    anari_cpp::setParameterArray1D(device, warpedField, "vertex.position", points, 5);
    anari_cpp::setParameterArray1D(device, warpedField, "index", indices, 5);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.type", types, 1);
    anari_cpp::commitParameters(device, warpedField);
    anari_cpp::getProperty(device, warpedField, "valid", valid);
  }
  CheckAll(comm, valid, "Pyramid fixture must pass field validation");
  const auto pyramidImage = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "A pyramid on one rank must render collectively");
  if (rank == 0)
  {
    auto referenceWorld = World(device, { warped }, false, false);
    auto referenceFrame = Frame(device, referenceWorld, nullptr, false);
    same = Equal(Render(device, referenceFrame, true), pyramidImage, c, d, mask);
    anari_cpp::release(device, referenceFrame);
    anari_cpp::release(device, referenceWorld);
  }
  CheckAll(comm, same, "Single-rank pyramid contribution must match Serial");
  // A mixed field on one rank must render, including with other ranks empty.
  if (rank == 0)
  {
    const viskores::Vec3f_32 points[] = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 },
                                          { -1, 1, -1 },  { -1, -1, 0 }, { 1, -1, 0 },
                                          { 1, 1, 0 },    { -1, 1, 0 },  { 2, 0, 0 },
                                          { 3, 0, 0 },    { 2, 1, 0 },   { 2, 0, 1 } };
    const unsigned int indices[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    const unsigned int starts[] = { 0, 8 };
    const unsigned char types[] = { 12, 10 };
    const float values[] = { .5f, .5f };
    anari_cpp::setParameterArray1D(device, warpedField, "vertex.position", points, 12);
    anari_cpp::setParameterArray1D(device, warpedField, "index", indices, 12);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.index", starts, 2);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.type", types, 2);
    anari_cpp::setParameterArray1D(device, warpedField, "cell.data", values, 2);
    anari_cpp::commitParameters(device, warpedField);
    anari_cpp::getProperty(device, warpedField, "valid", valid);
  }
  CheckAll(comm, valid, "Mixed fixture must pass field validation");
  const auto mixedImage = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Mixed-cell MPI frames must render collectively");
  if (rank == 0)
  {
    auto referenceWorld = World(device, { warped }, false, false);
    auto referenceFrame = Frame(device, referenceWorld, nullptr, false);
    same = Equal(Render(device, referenceFrame, true), mixedImage, c, d, mask);
    anari_cpp::release(device, referenceFrame);
    anari_cpp::release(device, referenceWorld);
  }
  CheckAll(comm, same, "Single-rank mixed contribution must match Serial");
  // Partial and all-ghost fields must render collectively with empty ranks.
  for (bool allGhost : { false, true })
  {
    if (rank == 0)
    {
      const unsigned char ghosts[] = { 255, static_cast<unsigned char>(allGhost ? 255 : 0) };
      anari_cpp::setParameterArray1D(device, warpedField, "viskores.cellGhost", ghosts, 2);
      anari_cpp::commitParameters(device, warpedField);
      anari_cpp::getProperty(device, warpedField, "valid", valid);
    }
    CheckAll(comm, valid, "Ghost fixture must pass field validation");
    const auto maskedImage = Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    same = true;
    if (rank == 0)
    {
      auto referenceWorld = World(device, { warped }, false, false);
      auto referenceFrame = Frame(device, referenceWorld, nullptr, false);
      same = Equal(Render(device, referenceFrame, true), maskedImage, c, d, mask);
      anari_cpp::release(device, referenceFrame);
      anari_cpp::release(device, referenceWorld);
    }
    CheckAll(comm, !error && same, "Ghost MPI image must match the retained Serial field");
  }
  if (rank == 0)
  {
    anari_cpp::unsetParameter(device, warpedField, "viskores.cellGhost");
    anari_cpp::commitParameters(device, warpedField);
  }
  const auto unmasked = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm,
           !error && (rank != 0 || Equal(mixedImage, unmasked, c, d, mask)),
           "MPI frame must restore full geometry after removing the ghost mask");
  // Rectilinear contributions, including all-ghost fields, match Serial.
  anari_cpp::SpatialField rectilinear{};
  if (rank == 0)
  {
    rectilinear =
      anari_cpp::newObject<anari_cpp::SpatialField>(device, "viskores.structuredRectilinear");
    const float axis[] = { -1, 1 }, values[] = { .5f };
    for (const char* name : { "axis.x", "axis.y", "axis.z" })
      anari_cpp::setParameterArray1D(device, rectilinear, name, axis, 2);
    anari_cpp::setParameterArray1D(device, rectilinear, "cell.data", values, 1);
    anari_cpp::commitParameters(device, rectilinear);
    anari_cpp::setParameter(device, warped, "value", rectilinear);
    anari_cpp::commitParameters(device, warped);
  }
  for (bool allGhost : { false, true })
  {
    if (rank == 0)
    {
      const unsigned char ghosts[] = { static_cast<unsigned char>(allGhost ? 255 : 0) };
      anari_cpp::setParameterArray1D(device, rectilinear, "viskores.cellGhost", ghosts, 1);
      anari_cpp::commitParameters(device, rectilinear);
      anari_cpp::getProperty(device, rectilinear, "valid", valid);
    }
    CheckAll(comm, valid, "Rectilinear fixture must pass validation");
    const auto rectilinearImage = Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    same = true;
    if (rank == 0)
    {
      auto referenceWorld = World(device, { warped }, false, false);
      auto referenceFrame = Frame(device, referenceWorld, nullptr, false);
      same = Equal(Render(device, referenceFrame, true), rectilinearImage, c, d, mask);
      anari_cpp::release(device, referenceFrame);
      anari_cpp::release(device, referenceWorld);
    }
    CheckAll(comm, !error && same, "Rectilinear MPI contribution must match Serial");
  }
  if (rank == 0)
  {
    anari_cpp::setParameter(device, warped, "value", warpedField);
    anari_cpp::commitParameters(device, warped);
    anari_cpp::release(device, rectilinear);
  }
  const auto restored = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm,
           !error && (rank != 0 || Equal(mixedImage, restored, c, d, mask)),
           "MPI frame must support rectilinear-to-unstructured spatial field updates");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  else
    anari_cpp::unsetParameter(device, world, "volume");
  anari_cpp::commitParameters(device, world);
  const auto recovered = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm,
           !error && (rank != 0 || Equal(before, recovered, c, d, mask)),
           "MPI frame must support mixed-to-distributed-hex world updates");
  if (rank == 0)
  {
    anari_cpp::release(device, warped);
    anari_cpp::release(device, warpedField);
  }
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
}
void CheckUpdates(anari_cpp::Device device)
{
  MPI_Comm comm = MPI_COMM_WORLD;
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto mesh = Grid(true);
  auto select = [&](int permutation)
  {
    std::vector<int> cells;
    for (std::size_t id = 0; id < mesh.Cells.size(); ++id)
      if ((static_cast<int>(id) + permutation) % size == rank)
        cells.push_back(static_cast<int>(id));
    return cells;
  };
  auto cells = select(0);
  std::vector<int> all(mesh.Cells.size());
  std::iota(all.begin(), all.end(), 0);
  anari_cpp::SpatialField localField{}, referenceField{};
  auto localVolume = MakeVolume(device, mesh, cells, true, .125f, true, false, false, &localField);
  auto referenceVolume =
    MakeVolume(device, mesh, all, true, .125f, false, false, false, &referenceField);
  auto world = World(device, { localVolume }, false, false),
       reference = World(device, { referenceVolume }, false, false);
  auto frame = Frame(device, world, &comm, true),
       serialFrame = Frame(device, reference, nullptr, true);
  auto check = [&](const std::string& name)
  {
    const auto actual = Render(device, frame, rank == 0);
    bool error = true;
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    CheckAll(comm, !error, "Persistent MPI hex frame failed after an update");
    const auto expected = Render(device, serialFrame, true);
    bool ok = true;
    if (rank == 0)
    {
      float color = 0.f, depth = 0.f;
      std::size_t masks = 0;
      ok = Equal(expected, actual, color, depth, masks) && Save(name + "-mpi", actual) &&
        Save(name + "-serial", expected);
      const auto path = viskores::cont::testing::Testing::WriteDirPath(
        "interop/anari/mpi-hex/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
      std::ofstream metrics(path);
      metrics << "ranks " << size << "\nmaxColor " << color << "\nmaxDepth " << depth
              << "\nhitMaskDifference " << masks << '\n';
      ok = ok && bool(metrics);
    }
    CheckAll(comm, ok, "Persistent hex updates and redistribution must match Serial");
  };
  check("before-updates");
  // Recommit just the field arrays; volumes, worlds, and frames stay in place.
  mesh.Values.assign(mesh.Cells.size(), .8f);
  std::vector<float> localValues(cells.size(), .8f);
  anari_cpp::setParameterArray1D(
    device, localField, "cell.data", localValues.data(), localValues.size());
  anari_cpp::setParameterArray1D(
    device, referenceField, "cell.data", mesh.Values.data(), mesh.Values.size());
  anari_cpp::commitParameters(device, localField);
  anari_cpp::commitParameters(device, referenceField);
  check("cell-data-update");
  // Move the geometry and reassign all cells while reusing the collective frame.
  for (auto& point : mesh.Points)
    point[2] += .125f;
  anari_cpp::setParameterArray1D(
    device, referenceField, "vertex.position", mesh.Points.data(), mesh.Points.size());
  anari_cpp::commitParameters(device, referenceField);
  cells = select(1);
  anari_cpp::SpatialField replacementField{};
  auto replacement =
    MakeVolume(device, mesh, cells, true, .125f, false, false, false, &replacementField);
  anari_cpp::setParameterArray1D(device, world, "volume", &replacement, 1);
  anari_cpp::commitParameters(device, world);
  anari_cpp::release(device, localVolume);
  anari_cpp::release(device, localField);
  localVolume = replacement;
  localField = replacementField;
  check("redistributed-updated-geometry");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, serialFrame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, reference);
  anari_cpp::release(device, localVolume);
  anari_cpp::release(device, referenceVolume);
  anari_cpp::release(device, localField);
  anari_cpp::release(device, referenceField);
}

void RunTests()
{
  auto device = loadANARIDevice();
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  const auto grid = Grid(), face = FacePair(), edge = EdgeFan(), vertex = VertexFan(),
             taper = Tapered();
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
      for (int permutation = 0; permutation < 2; ++permutation)
      {
        Options options;
        options.CellData = cell;
        options.Perspective = perspective;
        options.Permutation = permutation;
        options.Renumber = permutation == 0;
        options.Step = permutation ? .125f : 0.f;
        RunCase(device,
                MPI_COMM_WORLD,
                grid,
                std::string(cell ? "cell" : "vertex") +
                  (perspective ? "-perspective" : "-orthographic") + "-partition-" +
                  std::to_string(permutation),
                options);
      }
  Options options;
  options.CellData = true;
  options.MultipleDomains = true;
  options.Permutation = 1;
  options.Perspective = true;
  RunCase(device, MPI_COMM_WORLD, grid, "multiple-local-domains", options);
  options = {};
  options.EmptyRank = true;
  RunCase(device, MPI_COMM_WORLD, grid, "empty-rank", options);
  options = {};
  options.AllEmpty = true;
  RunCase(device, MPI_COMM_WORLD, grid, "all-empty", options);
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    options = {};
    options.CellData = true;
    options.Permutation = permutation;
    options.Analytic = 1;
    RunCase(device, MPI_COMM_WORLD, face, "shared-face-" + std::to_string(permutation), options);
    options.Analytic = 2;
    RunCase(device, MPI_COMM_WORLD, edge, "shared-edge-" + std::to_string(permutation), options);
  }
  options = {};
  options.CellData = true;
  options.Permutation = 1;
  options.Near = 4.f;
  options.Analytic = 3;
  RunCase(device, MPI_COMM_WORLD, vertex, "clipped-shared-vertex", options);
  options = {};
  options.CellData = true;
  options.Permutation = 1;
  options.View = 2;
  options.Analytic = 4;
  RunCase(device, MPI_COMM_WORLD, face, "crossing-shared-face", options);
  options.View = 1;
  options.Analytic = 1;
  RunCase(device, MPI_COMM_WORLD, face, "reverse-view", options);
  options.View = 0;
  options.Transparent = true;
  RunCase(device, MPI_COMM_WORLD, face, "zero-opacity", options);
  options = {};
  options.CellData = true;
  options.Transformed = true;
  options.Permutation = 1;
  RunCase(device, MPI_COMM_WORLD, Grid(false, true), "transformed-shared-face", options);
  options = {};
  options.CellData = true;
  options.Permutation = 1;
  RunCase(device, MPI_COMM_WORLD, grid, "interleaved-cell-partitions", options);
  options = {};
  options.Opaque = true;
  options.EmptyRank = true;
  options.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, "mixed-opaque", options);
  for (bool perspective : { false, true })
    for (bool cell : { false, true })
    {
      options = {};
      options.Perspective = perspective;
      options.CellData = cell;
      options.Permutation = 1;
      options.Step = cell ? .125f : 0.f;
      RunCase(device,
              MPI_COMM_WORLD,
              taper,
              std::string("tapered-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              options);
    }
  options = {};
  options.Transformed = true;
  options.Permutation = 1;
  options.Perspective = true;
  RunCase(device, MPI_COMM_WORLD, taper, "transformed-tapered", options);
  CheckUpdates(device);
  RejectionRecovery(device);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm reversed;
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &reversed);
  options = {};
  options.CellData = true;
  options.Permutation = 1;
  options.Analytic = 2;
  RunCase(device, reversed, edge, "reversed-communicator", options);
  MPI_Comm_free(&reversed);
  MPI_Comm split;
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, -rank, &split);
  options.Analytic = 1;
  RunCase(device, split, face, "split-" + std::to_string(rank % 2), options);
  MPI_Comm_free(&split);
  MPI_Barrier(MPI_COMM_WORLD);
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMPIHexVolume(int argc, char* argv[])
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
