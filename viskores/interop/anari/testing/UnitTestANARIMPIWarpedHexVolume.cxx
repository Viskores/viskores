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
  std::vector<std::array<unsigned int, 8>> Cells;
  std::vector<float> Values, VertexValues;
};
float TrilinearValue(const viskores::Vec3f_32& point)
{
  return .2f + .5f * (.5f * (point[0] + 1.f)) * (.5f * (point[1] + 1.f)) * (.5f * (point[2] + 1.f));
}
Mesh ParametricGrid(const std::vector<float>& xs,
                    const std::vector<float>& ys,
                    const std::vector<float>& zs)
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
Mesh Grid(const std::vector<float>& xs, const std::vector<float>& ys, const std::vector<float>& zs)
{
  auto mesh = ParametricGrid(xs, ys, zs);
  for (auto& point : mesh.Points)
    point[2] += .5f * point[0] * point[1];
  return mesh;
}
Mesh Coupled(bool subdivided = true)
{
  const std::vector<float> cuts =
    subdivided ? std::vector<float>{ -1.f, 0.f, 1.f } : std::vector<float>{ -1.f, 1.f };
  auto mesh = ParametricGrid(cuts, cuts, cuts);
  for (auto& point : mesh.Points)
  {
    const auto p = point;
    point = { p[0] + .125f * p[1] * p[2], p[1] + .125f * p[0] * p[2], p[2] + .25f * p[0] * p[1] };
  }
  return mesh;
}
Mesh CurvedFace()
{
  auto mesh = Grid({ -1.f, 1.f }, { -1.f, 1.f }, { -1.f, 0.f, 1.f });
  mesh.Values = { 0.f, 1.f };
  return mesh;
}
Mesh TwoRoots(bool shared)
{
  auto mesh =
    ParametricGrid({ 0.f, 1.f },
                   { 0.f, 1.f },
                   shared ? std::vector<float>{ -1.f, 0.f, 1.f } : std::vector<float>{ -1.f, 0.f });
  for (auto& point : mesh.Points)
    point[2] += point[0] * point[1];
  mesh.Values = shared ? std::vector<float>{ 0.f, 1.f } : std::vector<float>{ 1.f };
  return mesh;
}
Mesh Grid(bool edge = false, bool transverse = false)
{
  const std::vector<float> cuts = { -1.f, 0.f, .25f, 1.f }, ends = { -1.f, 1.f },
                           center = { -1.f, 0.f, 1.f };
  return Grid(transverse ? cuts : center, edge ? center : ends, transverse ? ends : cuts);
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
                          cellData ? viskores::Vec2f_32(0.f, 1.f) : viskores::Vec2f_32(.2f, .7f));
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
  int Permutation = 0, View = 0, Analytic = 0;
  float Step = .125f, Near = .01f, Far = 1000.f;
  bool CustomCamera = false;
  viskores::Vec3f_32 Position{ 0.f, 0.f, 4.f }, Direction{ 0.f, 0.f, -1.f }, Up{ 0.f, 0.f, 1.f };
  const Mesh* ReferenceMesh = nullptr;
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
  anari_cpp::setParameter(device, camera, "height", 3.2f);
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
                         "Missing MPI warped-hexahedral channels");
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
          const float t = viskores::Clamp(image.Depths[i] / 7.f, 0.f, 1.f);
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
      "interop/anari/mpi-warped-hex/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
bool AnalyticSaddle(const Image& actual, const Options& options, float& maxColor, float& maxDepth)
{
  const double step = options.Step > 0.f ? options.Step : float(std::sqrt(17.) / 200.);
  const double cameraZ = options.CustomCamera ? options.Position[2] : 4.;
  std::size_t checked = 0;
  bool ok = true;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto i = y * Width + x;
      const double px = (2. * x / Width - 1.) * 3.2 * double(Width) / Height / 2.;
      const double py = (2. * y / Height - 1.) * 3.2 / 2.;
      const double entry = std::max(double(options.Near), cameraZ - (1. + .5 * px * py));
      const double exit = std::min(double(options.Far), cameraZ - (-1. + .5 * px * py));
      const bool hit = std::abs(px) < 1. && std::abs(py) < 1. && entry < exit;
      ok = ok && std::isfinite(actual.Depths[i]) == hit;
      if (!hit)
        continue;
      const double depth = std::sqrt(px * px + py * py + entry * entry);
      maxDepth = std::max(maxDepth, float(std::abs(actual.Depths[i] - depth)));
      // Exact sample-plane cases have dedicated boundary tests. Avoid roundoff
      // ambiguity between the independent double oracle and Float32 camera rays.
      const double beginPhase = entry / step, endPhase = exit / step;
      if ((entry != options.Near && std::abs(beginPhase - std::round(beginPhase)) < 1.e-4) ||
          (exit != options.Far && std::abs(endPhase - std::round(endPhase)) < 1.e-4))
        continue;
      const auto count = int(std::ceil(endPhase)) - int(std::ceil(beginPhase));
      const float alpha =
        options.Transparent ? 0.f : float(1. - std::pow(1. - double(Opacity), count * step));
      const auto expected = viskores::Vec4f_32(alpha, 0.f, 0.f, alpha) +
        viskores::Vec4f_32(.02f, .025f, .04f, .2f) * (1.f - alpha);
      for (int c = 0; c < 4; ++c)
        maxColor = std::max(maxColor, std::abs(expected[c] - actual.Colors[i][c]));
      ++checked;
    }
  std::cout << "saddle oracle: rays=" << checked << ", color=" << maxColor << ", depth=" << maxDepth
            << '\n';
  return ok && checked > 500 && maxColor < 3.e-5f && maxDepth < 3.e-5f;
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
  const auto& referenceMesh = options.ReferenceMesh ? *options.ReferenceMesh : mesh;
  std::vector<int> all(options.AllEmpty ? 0 : referenceMesh.Cells.size());
  std::iota(all.begin(), all.end(), 0);
  std::vector<anari_cpp::Volume> referenceVolumes;
  if (!all.empty())
    referenceVolumes.push_back(MakeVolume(device,
                                          referenceMesh,
                                          all,
                                          options.CellData,
                                          options.Step,
                                          false,
                                          options.Transformed,
                                          options.Transparent));
  auto world = World(device, volumes, options.Transformed, options.Opaque && rank == size - 1);
  auto reference = World(device, referenceVolumes, false, options.Opaque);
  auto frame =
    Frame(device, world, &comm, options.Perspective, options.View, options.Near, &options);
  auto serialFrame =
    Frame(device, reference, nullptr, options.Perspective, options.View, options.Near, &options);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI warped-hexahedral frame failed");
  const auto serial = Render(device, serialFrame, true);
  bool ok = true;
  float colorError = 0.f, depthError = 0.f, analyticColor = 0.f, analyticDepth = 0.f;
  std::size_t masks = 0;
  if (rank == 0)
  {
    ok = Equal(serial, actual, colorError, depthError, masks);
    if (options.Analytic == 10)
      ok = AnalyticSaddle(actual, options, analyticColor, analyticDepth) && ok;
    else if (options.Analytic)
    {
      // Independent center-ray lattice oracle. Geometry and ownership are explicit
      // polynomials here, not calls to the tracer's intersection/containment code.
      viskores::Vec4f_32 volume(0.f);
      double end = std::sqrt(2.);
      switch (options.Analytic)
      {
        case 1:
          end = 2.;
          break;
        case 2:
          end = 2. * std::sqrt(1.0625);
          break;
        case 3:
        case 4:
        case 7:
          end = std::sqrt(3.);
          break;
        case 8:
        case 9:
          end = 5.;
          break;
      }
      const double limit = std::min(end, double(options.Far));
      for (int sample =
             int(std::ceil(double(options.Analytic == 9 ? 3.f : options.Near) / options.Step));
           sample * double(options.Step) < limit;
           ++sample)
      {
        const double distance = sample * double(options.Step);
        bool inside = true, red = true;
        if (options.Analytic == 9)
          red = distance < 4.;
        else if (options.Analytic == 1)
          red = distance < 1.; // Curved edge: owner changes at y=0.
        else if (options.Analytic == 2 || options.Analytic == 5)
          red = false; // Ruling or tangent into the lower curved cell.
        else if (options.Analytic == 3 || options.Analytic == 4)
        {
          const double x = distance / std::sqrt(3.);
          const double h = x - .16 - x * x;
          inside = options.Analytic == 4 || h < 0.;
          red = options.Analytic == 3 || h >= 0.;
        }
        if (inside)
        {
          const float alpha =
            options.Transparent ? 0.f : 1.f - std::pow(1.f - Opacity, options.Step);
          const viskores::Vec4f_32 color = red ? viskores::Vec4f_32(alpha, 0.f, 0.f, alpha)
                                               : viskores::Vec4f_32(0.f, 0.f, alpha, alpha);
          volume += color * (1.f - volume[3]);
        }
      }
      const auto i = (Height / 2) * Width + Width / 2;
      const auto expected = volume + viskores::Vec4f_32(.02f, .025f, .04f, .2f) * (1.f - volume[3]);
      const double expectedDepth = options.Analytic == 9
        ? 3.
        : (options.Analytic == 3 && options.Near == 1.f ? .8 * std::sqrt(3.) : options.Near);
      ok = ok && test_equal(expected, actual.Colors[i], 3.e-5f) &&
        std::abs(actual.Depths[i] - expectedDepth) < 3.e-5f;
      if (!ok)
        std::cout << "oracle expected " << expected << " got " << actual.Colors[i] << " depth "
                  << actual.Depths[i] << " expected " << options.Near << '\n';
    }
    ok = Save(name + "-mpi", actual) && Save(name + "-serial", serial) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-warped-hex/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << colorError << "\nmaxDepth " << depthError
            << "\nhitMaskDifference " << masks << "\nmaxAnalyticColor " << analyticColor
            << "\nmaxAnalyticDepth " << analyticDepth << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << colorError
              << ", maxDepth=" << depthError << ", masks=" << masks
              << ", analytic=" << options.Analytic << ", ok=" << ok << '\n';
  }
  CheckAll(
    comm, ok, "MPI warped-hexahedral output differs from Serial or analytic ownership result");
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
  CheckAll(comm, ok, "Opacity updates must preserve MPI warped-hexahedral depth");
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
  const auto mesh = ParametricGrid({ -1.f, 0.f, 1.f }, { -1.f, 1.f }, { -1.f, 1.f });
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
  CheckAll(comm, error, "Overlapping warped-hexahedral volumes must reject collectively");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  const auto after = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI warped-hexahedral frame must recover after overlap");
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
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  else
    anari_cpp::unsetParameter(device, world, "volume");
  anari_cpp::commitParameters(device, world);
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
        "interop/anari/mpi-warped-hex/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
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
  const auto grid = Grid(true), coupled = Coupled();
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
        const auto name = std::string(cell ? "cell" : "vertex") +
          (perspective ? "-perspective" : "-orthographic") + "-partition-" +
          std::to_string(permutation);
        RunCase(device, MPI_COMM_WORLD, grid, "saddle-" + name, options);
        RunCase(device, MPI_COMM_WORLD, coupled, "coupled-" + name, options);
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
  options.AllEmpty = true;
  RunCase(device, MPI_COMM_WORLD, grid, "all-empty", options);
  options = {};
  options.CellData = true;
  options.Transformed = true;
  options.Permutation = 1;
  RunCase(device, MPI_COMM_WORLD, grid, "transformed-saddle", options);
  options.Perspective = true;
  RunCase(device, MPI_COMM_WORLD, coupled, "transformed-coupled", options);
  options = {};
  options.Opaque = true;
  options.EmptyRank = true;
  options.CellData = true;
  RunCase(device, MPI_COMM_WORLD, grid, "mixed-opaque", options);
  auto edge = Grid({ -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f });
  edge.Values.assign(8, .5f);
  edge.Values[5] = 1.f;
  edge.Values[3] = 0.f;
  const auto face = CurvedFace(), roots = TwoRoots(false), shared = TwoRoots(true);
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    options = {};
    options.CellData = true;
    options.CustomCamera = true;
    options.Permutation = permutation;
    options.Position = { 0.f, -1.f, 0.f };
    options.Direction = { 0.f, 1.f, 0.f };
    options.Analytic = 1;
    const auto suffix = "-partition-" + std::to_string(permutation);
    RunCase(device, MPI_COMM_WORLD, edge, "curved-shared-edge" + suffix, options);
    options.Position = { -1.f, .5f, -.25f };
    options.Direction = { 1.f, 0.f, .25f };
    options.Up = { 0.f, 1.f, 0.f };
    options.Analytic = 2;
    RunCase(device, MPI_COMM_WORLD, face, "curved-shared-ruling" + suffix, options);
    options.Position = { 0.f, 0.f, 0.f };
    options.Direction = { 1.f, 1.f, 0.f };
    options.Up = { 0.f, 0.f, 1.f };
    options.Analytic = 5;
    RunCase(device, MPI_COMM_WORLD, face, "curved-tangent-lower" + suffix, options);
    options.Direction = { 1.f, -1.f, 0.f };
    options.Analytic = 6;
    RunCase(device, MPI_COMM_WORLD, face, "curved-tangent-upper" + suffix, options);
    options.Position = { 0.f, 0.f, -.16f };
    options.Direction = { 1.f, 1.f, 1.f };
    options.Analytic = 3;
    RunCase(device, MPI_COMM_WORLD, roots, "same-cell-two-intervals" + suffix, options);
    options.Near = 1.f;
    RunCase(device, MPI_COMM_WORLD, roots, "near-in-gap" + suffix, options);
    options.Near = .01f;
    options.Far = .8f;
    RunCase(device, MPI_COMM_WORLD, roots, "far-before-reentry" + suffix, options);
    options.Far = 1000.f;
    options.Analytic = 4;
    RunCase(device, MPI_COMM_WORLD, shared, "interleaved-curved-intervals" + suffix, options);
  }
  options = {};
  options.CellData = true;
  options.CustomCamera = true;
  options.Position = { 0.f, 0.f, -.25f };
  options.Direction = { 1.f, 1.f, 1.f };
  options.Analytic = 7;
  RunCase(device, MPI_COMM_WORLD, roots, "repeated-tangent-root", options);
  auto vertex = Grid({ -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f }, { -1.f, 0.f, 1.f });
  vertex.Values.assign(8, 0.f);
  vertex.Values[3] = 1.f;
  options = {};
  options.CellData = true;
  options.Near = 4.f;
  options.Analytic = 8;
  RunCase(device, MPI_COMM_WORLD, vertex, "clipped-curved-vertex", options);
  auto coupledEdge = coupled;
  coupledEdge.Values.assign(8, .5f);
  coupledEdge.Values[5] = 1.f;
  coupledEdge.Values[3] = 0.f;
  options = {};
  options.CellData = true;
  options.Analytic = 9;
  RunCase(device, MPI_COMM_WORLD, coupledEdge, "coupled-curved-edge", options);
  // Independent representations: distributed subdivision versus one coarse cell.
  auto coarse = Grid({ -1.f, 1.f }, { -1.f, 1.f }, { -1.f, 1.f });
  coarse.Values.assign(1, 1.f);
  auto constant = grid;
  constant.Values.assign(constant.Cells.size(), 1.f);
  options = {};
  options.CellData = true;
  options.ReferenceMesh = &coarse;
  options.Step = 0.f;
  RunCase(device, MPI_COMM_WORLD, constant, "coarse-versus-subdivided", options);
  const auto coarseCoupled = Coupled(false);
  options.CellData = false;
  options.ReferenceMesh = &coarseCoupled;
  RunCase(device, MPI_COMM_WORLD, coupled, "coarse-coupled-versus-subdivided", options);
  options.CellData = true;
  // Thousands of rays checked against closed-form bilinear entry/exit and
  // an independent global lattice count, including clipped/inside/zero-opacity.
  options.ReferenceMesh = nullptr;
  options.Analytic = 10;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-saddle-auto", options);
  options.Step = .125f;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-saddle-explicit", options);
  options.Near = 3.5f;
  options.Far = 4.5f;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-near-far", options);
  options.Near = .01f;
  options.Far = 1000.f;
  options.CustomCamera = true;
  options.Position = { 0.f, 0.f, 0.f };
  options.Direction = { 0.f, 0.f, -1.f };
  options.Up = { 0.f, 1.f, 0.f };
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-camera-inside", options);
  options.Transparent = true;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-zero-opacity", options);
  CheckUpdates(device);
  RejectionRecovery(device);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm reversed;
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &reversed);
  options = {};
  options.CellData = true;
  RunCase(device, reversed, grid, "reversed-communicator", options);
  MPI_Comm_free(&reversed);
  MPI_Comm split;
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, -rank, &split);
  RunCase(device, split, grid, "split-" + std::to_string(rank % 2), options);
  MPI_Comm_free(&split);
  MPI_Barrier(MPI_COMM_WORLD);
  anari_cpp::release(device, device);
}
}
int UnitTestANARIMPIWarpedHexVolume(int argc, char* argv[])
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
