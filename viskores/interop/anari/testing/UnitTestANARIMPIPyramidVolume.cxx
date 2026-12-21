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
  std::vector<std::array<unsigned int, 5>> Cells;
  std::vector<float> Values, VertexValues;
};
// Subdivide only the planar base; all subpyramids share the physical apex.
// Restriction of the native field q*r*s is exact under this subdivision.
Mesh Pyramid(bool subdivided = true, int shape = 0)
{
  Mesh mesh;
  const int n = subdivided ? 3 : 2;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x)
    {
      const float r = float(x) / (n - 1), s = float(y) / (n - 1);
      mesh.Points.emplace_back(
        (2.f * r - 1.f) * (shape == 1 ? 1.f - .5f * s : 1.f), 2.f * s - 1.f, -1.f);
      mesh.VertexValues.push_back(r * s);
    }
  const unsigned int apex = unsigned(mesh.Points.size());
  mesh.Points.emplace_back(shape == 2 ? .25f : 0.f, shape == 2 ? -.125f : 0.f, 1.f);
  mesh.VertexValues.push_back(0.f);
  for (int y = 0; y + 1 < n; ++y)
    for (int x = 0; x + 1 < n; ++x)
    {
      const auto a = unsigned(x + n * y);
      mesh.Cells.push_back({ a, a + 1, a + 1 + unsigned(n), a + unsigned(n), apex });
      mesh.Values.push_back(mesh.Cells.size() % 3 == 0 ? 1.f
                                                       : (mesh.Cells.size() % 3 == 1 ? 0.f : .5f));
    }
  return mesh;
}
// Six planar-base pyramids partition a cuboid, sharing side triangles and apex.
void CubeCells(Mesh& mesh, const std::array<unsigned int, 8>& corners, unsigned int center)
{
  const int faces[6][4] = { { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 },
                            { 0, 4, 7, 3 }, { 0, 3, 2, 1 }, { 4, 5, 6, 7 } };
  for (int f = 0; f < 6; ++f)
  {
    mesh.Cells.push_back({ corners[faces[f][0]],
                           corners[faces[f][1]],
                           corners[faces[f][2]],
                           corners[faces[f][3]],
                           center });
    mesh.Values.push_back(f == 1 || f == 2 || f == 5 ? 1.f : (f == 4 ? 0.f : .5f));
  }
}
Mesh Cube()
{
  Mesh mesh;
  mesh.Points = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 }, { -1, -1, 1 },
                  { 1, -1, 1 },   { 1, 1, 1 },   { -1, 1, 1 }, { 0, 0, 0 } };
  for (const auto& p : mesh.Points)
    mesh.VertexValues.push_back(.125f * (p[0] + p[1] + p[2] + 3.f));
  CubeCells(mesh, { 0, 1, 2, 3, 4, 5, 6, 7 }, 8);
  return mesh;
}
Mesh Grid()
{
  Mesh mesh;
  const float zs[] = { -1.f, 0.f, .25f, 1.f };
  for (float z : zs)
    for (float y : { -1.f, 1.f })
      for (float x : { -1.f, 0.f, 1.f })
      {
        mesh.Points.emplace_back(x, y, z);
        mesh.VertexValues.push_back(.125f * (x + y + z + 3.f));
      }
  for (unsigned int layer = 0; layer < 3; ++layer)
    for (unsigned int x = 0; x < 2; ++x)
    {
      const auto b = 6 * layer + x;
      const unsigned int center = unsigned(mesh.Points.size());
      mesh.Points.emplace_back(float(x) - .5f, 0.f, .5f * (zs[layer] + zs[layer + 1]));
      const auto p = mesh.Points.back();
      mesh.VertexValues.push_back(.125f * (p[0] + p[1] + p[2] + 3.f));
      CubeCells(mesh, { b, b + 1, b + 4, b + 3, b + 6, b + 7, b + 10, b + 9 }, center);
    }
  return mesh;
}
Mesh BasePair()
{
  auto mesh = Pyramid(false);
  for (auto& p : mesh.Points)
    if (p[2] < 0.f)
      p[2] = 0.f;
  mesh.Points.emplace_back(0.f, 0.f, -1.f);
  mesh.VertexValues.push_back(0.f);
  mesh.Cells.push_back({ 0, 2, 3, 1, 5 });
  mesh.Values = { 1.f, 0.f };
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
                             float rangeHigh = 1.f)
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
  std::vector<unsigned char> types(selection.size(), 14);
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
  bool SlabOwnership = false;
  int Permutation = 0, View = 0, Analytic = 0, Shape = 0;
  float Step = .125f, Near = .01f, Far = 1000.f;
  float UnitDistance = 1.f, RangeHigh = 1.f, ViewHeight = 3.2f, DepthLow = 0.f, DepthHigh = 7.f;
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
                         "Missing MPI pyramid channels");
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
      "interop/anari/mpi-pyramid/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
// Independent planar-cone geometry and q*r*s interpolation, without the
// tracer's inverse coordinates, triangle intersections, or ownership predicates.
bool AnalyticPyramid(const Image& actual, const Options& options, float& maxColor, float& maxDepth)
{
  const double spacing = options.Step > 0.f ? options.Step : float(std::sqrt(12.) / 200.);
  std::size_t checked = 0;
  bool ok = true;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto i = y * Width + x;
      const double dx = (2. * x / Width - 1.) * options.ViewHeight * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * options.ViewHeight / 2.;
      const double px = options.Position[0] + dx, py = options.Position[1] + dy;
      const double ax = options.Shape == 2 ? .25 : 0., ay = options.Shape == 2 ? -.125 : 0.;
      const double minQ = options.Shape == 1
        ? std::max(std::abs(py), (std::abs(px) + .25 * py) / .75)
        : std::max({ (px - ax) / (1. - ax),
                     (ax - px) / (1. + ax),
                     (py - ay) / (1. - ay),
                     (ay - py) / (1. + ay),
                     0. });
      const double entry = std::max(double(options.Near), options.Position[2] - (1. - 2. * minQ));
      const double exit = std::min(double(options.Far), options.Position[2] + 1.);
      const bool hit = minQ < 1. && entry < exit;
      ok = ok && (std::isfinite(actual.Depths[i]) == hit);
      if (!hit)
        continue;
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      maxDepth = std::max(maxDepth, float(std::abs(actual.Depths[i] - depth)));
      const double phase = entry / spacing;
      bool ambiguous =
        entry != options.Near && minQ != 0. && std::abs(phase - std::round(phase)) < 1.e-4;
      viskores::Vec4f_64 color(0.);
      for (int sample = int(std::ceil(phase)); sample * spacing < exit; ++sample)
      {
        viskores::Vec3f_64 rgb(1., 0., 0.);
        if (!options.CellData)
        {
          const double z = options.Position[2] - sample * spacing, q = .5 * (1. - z);
          double value = 0.;
          if (q > 0.)
          {
            const double v = .5 * ((py - (1. - q) * ay) / q + 1.);
            const double u =
              .5 * ((px - (1. - q) * ax) / (q * (options.Shape == 1 ? 1. - .5 * v : 1.)) + 1.);
            value = q * u * v;
          }
          const double bin = 255. * value / options.RangeHigh;
          ambiguous = ambiguous || std::abs(bin - std::round(bin)) < 2.e-4;
          const double red = std::clamp(int(bin), 0, 255) / 255.;
          rgb = { red, 1. - red, .2 };
        }
        const double weight = (options.Transparent ? 0.
                                                   : 1. -
                                   std::pow(1. - double(Opacity), spacing / options.UnitDistance)) *
          (1. - color[3]);
        for (int c = 0; c < 3; ++c)
          color[c] += rgb[c] * weight;
        color[3] += weight;
      }
      color += viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - color[3]);
      if (ambiguous)
        continue;
      for (int c = 0; c < 4; ++c)
        maxColor = std::max(maxColor, float(std::abs(actual.Colors[i][c] - color[c])));
      ++checked;
    }
  std::cout << "pyramid oracle rays=" << checked << " RGBA=" << maxColor << " depth=" << maxDepth
            << '\n';
  return ok && checked > 500 && maxColor < 3.e-5f && maxDepth < 3.e-5f;
}
bool AnalyticBoundary(const Image& actual, const Options& options, float& maxColor, float& maxDepth)
{
  const auto i = Height / 2 * Width + Width / 2;
  const viskores::Vec4f_64 background(.02f, .025f, .04f, .2f);
  if (options.Analytic == 7 || options.Analytic == 8)
  {
    for (int c = 0; c < 4; ++c)
      maxColor = std::max(maxColor, float(std::abs(actual.Colors[i][c] - background[c])));
    return actual.Depths[i] == viskores::Infinity32() && maxColor < 3.e-5f;
  }
  double entry = 3., middle = 4., exit = 5.;
  if (options.Analytic == 2)
  {
    entry = 2. * std::sqrt(2.);
    middle = 3. * std::sqrt(2.);
    exit = 4. * std::sqrt(2.);
  }
  if (options.Analytic == 3 || options.Analytic == 13)
  {
    entry = 2. * std::sqrt(3.);
    middle = 3. * std::sqrt(3.);
    exit = 4. * std::sqrt(3.);
  }
  if (options.Analytic == 4)
  {
    entry = options.Near;
    middle = 0.;
    exit = 1.;
  }
  if (options.Analytic == 11)
  {
    entry = 4.;
    middle = 0.;
    exit = 5.;
  }
  if (options.Analytic == 12)
  {
    entry = 3.375;
    middle = 3.875;
    exit = 4.375;
  }
  if (options.Analytic == 14)
  {
    entry = std::sqrt(1.5);
    middle = 0.;
    exit = 3. * std::sqrt(1.5);
  }
  viskores::Vec4f_64 volume(0.);
  for (int sample = int(std::ceil(entry / options.Step));
       sample * double(options.Step) < std::min(exit, double(options.Far));
       ++sample)
  {
    const double distance = sample * double(options.Step);
    viskores::Vec3f_64 rgb =
      distance < middle ? viskores::Vec3f_64(1., 0., 0.) : viskores::Vec3f_64(0., 0., 1.);
    if (options.Analytic == 5 || options.Analytic == 9)
      rgb = { 1., 0., 0. };
    if (options.Analytic == 6)
      rgb = { 1., 0., .2 }; // Only the exact-apex first sample is included.
    if (options.Analytic == 13 && distance < middle)
      rgb = { 0., 1., 0. };
    if (options.Analytic == 15)
      rgb = distance < 3.75
        ? viskores::Vec3f_64(1., 0., 0.)
        : (distance < 4. ? viskores::Vec3f_64(0., 1., 0.) : viskores::Vec3f_64(0., 0., 1.));
    const double a =
      (options.Transparent
         ? 0.
         : 1. - std::pow(1. - double(Opacity), double(options.Step) / options.UnitDistance)) *
      (1. - volume[3]);
    for (int c = 0; c < 3; ++c)
      volume[c] += a * rgb[c];
    volume[3] += a;
  }
  const auto expected = volume + background * (1. - volume[3]);
  for (int c = 0; c < 4; ++c)
    maxColor = std::max(maxColor, float(std::abs(actual.Colors[i][c] - expected[c])));
  maxDepth = std::max(maxDepth, float(std::abs(actual.Depths[i] - entry)));
  if (maxColor >= 3.e-5f || maxDepth >= 3.e-5f)
    std::cout << "boundary " << options.Analytic << " expected=" << expected
              << " got=" << actual.Colors[i] << " depth=" << actual.Depths[i]
              << " expected=" << entry << '\n';
  return maxColor < 3.e-5f && maxDepth < 3.e-5f;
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
      if ((static_cast<int>(options.SlabOwnership ? id / 12 : id) + options.Permutation) % active ==
            rank &&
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
                                   options.Transparent,
                                   nullptr,
                                   options.UnitDistance,
                                   options.RangeHigh));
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
                                          options.Transparent,
                                          nullptr,
                                          options.UnitDistance,
                                          options.RangeHigh));
  bool valid = true;
  for (auto volume : volumes)
  {
    bool objectValid = false;
    anari_cpp::getProperty(device, volume, "valid", objectValid);
    valid = valid && objectValid;
  }
  for (auto volume : referenceVolumes)
  {
    bool objectValid = false;
    anari_cpp::getProperty(device, volume, "valid", objectValid);
    valid = valid && objectValid;
  }
  CheckAll(comm, valid, "Pyramid fixtures and Serial references must pass validation");
  auto world = World(device, volumes, options.Transformed, options.Opaque && rank == size - 1);
  auto reference = World(device, referenceVolumes, false, options.Opaque);
  auto frame =
    Frame(device, world, &comm, options.Perspective, options.View, options.Near, &options);
  auto serialFrame =
    Frame(device, reference, nullptr, options.Perspective, options.View, options.Near, &options);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI pyramid frame failed");
  const auto serial = Render(device, serialFrame, true);
  bool ok = true;
  float colorError = 0.f, depthError = 0.f, analyticColor = 0.f, analyticDepth = 0.f;
  std::size_t masks = 0;
  if (rank == 0)
  {
    ok = Equal(serial, actual, colorError, depthError, masks);
    if (options.Analytic == 10)
      ok = AnalyticPyramid(actual, options, analyticColor, analyticDepth) && ok;
    else if (options.Analytic)
      ok = AnalyticBoundary(actual, options, analyticColor, analyticDepth) && ok;
    ok = Save(name + "-mpi", actual, options.DepthLow, options.DepthHigh) &&
      Save(name + "-serial", serial, options.DepthLow, options.DepthHigh) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-pyramid/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << colorError << "\nmaxDepth " << depthError
            << "\nhitMaskDifference " << masks << "\nmaxAnalyticColor " << analyticColor
            << "\nmaxAnalyticDepth " << analyticDepth << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << colorError
              << ", maxDepth=" << depthError << ", masks=" << masks
              << ", analytic=" << options.Analytic << ", ok=" << ok << '\n';
  }
  CheckAll(comm, ok, "MPI pyramid output differs from Serial or analytic ownership result");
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
  CheckAll(comm, ok, "Opacity updates must preserve MPI pyramid depth");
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
  const auto mesh = BasePair();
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
  CheckAll(comm, error, "Overlapping pyramid volumes must reject collectively");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  const auto after = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI pyramid frame must recover after overlap");
  float c = 0.f, d = 0.f;
  std::size_t mask = 0;
  CheckAll(comm,
           rank != 0 || Equal(before, after, c, d, mask),
           "Recovery must restore the original image");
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
  auto mesh = Grid();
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
    CheckAll(comm, !error, "Persistent MPI pyramid frame failed after an update");
    const auto expected = Render(device, serialFrame, true);
    bool ok = true;
    if (rank == 0)
    {
      float color = 0.f, depth = 0.f;
      std::size_t masks = 0;
      ok = Equal(expected, actual, color, depth, masks) && Save(name + "-mpi", actual) &&
        Save(name + "-serial", expected);
      const auto path = viskores::cont::testing::Testing::WriteDirPath(
        "interop/anari/mpi-pyramid/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
      std::ofstream metrics(path);
      metrics << "ranks " << size << "\nmaxColor " << color << "\nmaxDepth " << depth
              << "\nhitMaskDifference " << masks << '\n';
      ok = ok && bool(metrics);
    }
    CheckAll(comm, ok, "Persistent pyramid updates and redistribution must match Serial");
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
  const auto grid = Grid(), cube = Cube(), pair = BasePair();
  const char* names[] = { "square", "trapezoid", "skew-apex" };
  for (int shape = 0; shape < 3; ++shape)
  {
    const auto mesh = Pyramid(true, shape);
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
                  mesh,
                  std::string(names[shape]) + (cell ? "-cell" : "-vertex") +
                    (perspective ? "-perspective" : "-orthographic") + "-partition-" +
                    std::to_string(permutation),
                  options);
        }
    Options options;
    options.MultipleDomains = true;
    options.CellData = true;
    options.Perspective = true;
    options.Permutation = 1;
    RunCase(device, MPI_COMM_WORLD, mesh, std::string(names[shape]) + "-multiple-domains", options);
    options.MultipleDomains = false;
    options.Transformed = true;
    RunCase(device, MPI_COMM_WORLD, mesh, std::string(names[shape]) + "-transformed", options);
    auto coarse = Pyramid(false, shape);
    coarse.Values.assign(1, 1.f);
    auto constant = mesh;
    constant.Values.assign(constant.Cells.size(), 1.f);
    for (bool cell : { false, true })
    {
      options = {};
      options.CellData = cell;
      options.ReferenceMesh = &coarse;
      options.Step = 0.f;
      RunCase(device,
              MPI_COMM_WORLD,
              constant,
              std::string(names[shape]) + "-coarse-versus-subdivided-" + (cell ? "cell" : "vertex"),
              options);
      for (bool automatic : { false, true })
      {
        options.ReferenceMesh = nullptr;
        options.Analytic = 10;
        options.Shape = shape;
        options.CustomCamera = true;
        options.Position = { -.231f, -.273f, 4.f };
        options.Direction = { 0, 0, -1 };
        options.Up = { 0, 1, 0 };
        options.Step = automatic ? 0.f : .125f;
        RunCase(device,
                MPI_COMM_WORLD,
                constant,
                std::string(names[shape]) + "-analytic-" + (cell ? "cell" : "vertex") +
                  (automatic ? "-auto" : "-explicit"),
                options);
      }
    }
  }
  Options options;
  options.EmptyRank = true;
  RunCase(device, MPI_COMM_WORLD, Pyramid(), "empty-rank", options);
  options.AllEmpty = true;
  RunCase(device, MPI_COMM_WORLD, grid, "all-empty", options);
  options = {};
  options.Opaque = true;
  options.CellData = true;
  options.EmptyRank = true;
  RunCase(device, MPI_COMM_WORLD, grid, "mixed-opaque", options);
  options.Transformed = true;
  RunCase(device, MPI_COMM_WORLD, grid, "mixed-opaque-transformed", options);
  auto reflected = grid;
  for (auto& p : reflected.Points)
    p[0] = -p[0];
  for (bool cell : { false, true })
    for (bool perspective : { false, true })
    {
      options = {};
      options.CellData = cell;
      options.Perspective = perspective;
      options.Permutation = 1;
      RunCase(device,
              MPI_COMM_WORLD,
              reflected,
              std::string("reflected-") + (cell ? "cell" : "vertex") +
                (perspective ? "-perspective" : "-orthographic"),
              options);
    }
  auto quadrants = Pyramid();
  quadrants.Values.assign(4, 0.f);
  quadrants.Values[3] = 1.f;
  auto apexField = quadrants;
  apexField.VertexValues.assign(apexField.Points.size(), 0.f);
  apexField.VertexValues.back() = 1.f;
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    const auto suffix = "-partition-" + std::to_string(permutation);
    options = {};
    options.CellData = true;
    options.Permutation = permutation;
    options.Analytic = 1;
    RunCase(device, MPI_COMM_WORLD, cube, "cube-axis-shared-apex" + suffix, options);
    options.CustomCamera = true;
    options.Position = { 0, 3, 3 };
    options.Direction = { 0, -1, -1 };
    options.Up = { 0, 1, 0 };
    options.Analytic = 2;
    RunCase(device, MPI_COMM_WORLD, cube, "shared-side" + suffix, options);
    options.Position = { 3, 3, 3 };
    options.Direction = { -1, -1, -1 };
    options.Analytic = 3;
    RunCase(device, MPI_COMM_WORLD, cube, "shared-edge" + suffix, options);
    options.Position = { 0, 0, 0 };
    options.Direction = { 0, 0, -1 };
    options.Analytic = 4;
    RunCase(device, MPI_COMM_WORLD, cube, "clipped-shared-apex" + suffix, options);
    options.Position = { 0, 0, 4 };
    options.Analytic = 5;
    RunCase(device, MPI_COMM_WORLD, quadrants, "apex-quadrant-owner" + suffix, options);
    options.CellData = false;
    options.Analytic = 6;
    options.Far = 3.1f;
    RunCase(device, MPI_COMM_WORLD, apexField, "exact-apex-first-sample" + suffix, options);
    options.CellData = true;
    options.Analytic = 7;
    options.Far = 1000.f;
    options.Position = { -2, 0, 1 };
    options.Direction = { 1, 0, 0 };
    RunCase(device, MPI_COMM_WORLD, quadrants, "apex-only-contact" + suffix, options);
    options.Analytic = 8;
    options.Position = { 0, 0, 4 };
    options.Direction = { 0, 0, -1 };
    options.Far = 2.9f;
    RunCase(device, MPI_COMM_WORLD, quadrants, "far-before-apex" + suffix, options);
    options.Analytic = 9;
    options.Position = { 0, 0, -4 };
    options.Direction = { 0, 0, 1 };
    options.Far = 1000.f;
    RunCase(device, MPI_COMM_WORLD, quadrants, "reverse-exit-apex" + suffix, options);
    options.Analytic = 11;
    options.Position = { 0, 0, 4 };
    options.Direction = { 0, 0, -1 };
    options.Near = 4.f;
    RunCase(device, MPI_COMM_WORLD, pair, "near-on-shared-base" + suffix, options);
    options.Analytic = 1;
    options.Near = .01f;
    RunCase(device, MPI_COMM_WORLD, pair, "crossing-shared-base" + suffix, options);
    options.Analytic = 12;
    options.Position = { .125f, 0, 4 };
    options.Transformed = true;
    RunCase(device, MPI_COMM_WORLD, cube, "transformed-shared-apex" + suffix, options);
    options.Transformed = false;
    options.Analytic = 13;
    options.Position = { 3, 3, 3 };
    options.Direction = { -1, -1, -1 };
    auto mirrorCube = cube;
    for (auto& p : mirrorCube.Points)
      p[0] = -p[0];
    RunCase(device, MPI_COMM_WORLD, mirrorCube, "reflected-shared-edge" + suffix, options);
    options.Analytic = 14;
    options.Position = { .5f, .5f, 2 };
    options.Direction = { -.5f, -.5f, -1 };
    RunCase(device, MPI_COMM_WORLD, quadrants, "exterior-edge" + suffix, options);
  }
  auto layered = grid;
  for (std::size_t id = 0; id < layered.Cells.size(); ++id)
    layered.Values[id] = id < 12 ? 0.f : (id < 24 ? .5f : 1.f);
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    options = {};
    options.CellData = true;
    options.SlabOwnership = true;
    options.Permutation = permutation;
    options.CustomCamera = true;
    options.Position = { -.25f, -.25f, 4.f };
    options.Direction = { 0, 0, -1 };
    options.Up = { 0, 1, 0 };
    options.Analytic = 15;
    RunCase(device,
            MPI_COMM_WORLD,
            layered,
            "interleaved-colored-slabs-partition-" + std::to_string(permutation),
            options);
  }
  auto constant = Pyramid();
  constant.Values.assign(4, 1.f);
  options = {};
  options.CellData = true;
  options.CustomCamera = true;
  options.Position = { -.231f, -.273f, 4.f };
  options.Direction = { 0, 0, -1 };
  options.Up = { 0, 1, 0 };
  options.Analytic = 10;
  options.Near = 3.5f;
  options.Far = 4.5f;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-near-far", options);
  options.Near = .01f;
  options.Far = 1000.f;
  options.Position[2] = 0.f;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-camera-inside", options);
  options.Transparent = true;
  RunCase(device, MPI_COMM_WORLD, constant, "analytic-zero-opacity", options);
  options = {};
  options.CustomCamera = true;
  options.Position = { -.0000031f, .0000027f, 1.001f };
  options.Direction = { 0, 0, -1 };
  options.Up = { 0, 1, 0 };
  options.Analytic = 10;
  options.Near = .00001f;
  options.Far = .00147f;
  options.Step = .0001f;
  options.UnitDistance = .0001f;
  options.RangeHigh = .001f;
  options.ViewHeight = .0004f;
  options.DepthLow = .001f;
  options.DepthHigh = .0015f;
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    options.Permutation = permutation;
    RunCase(device,
            MPI_COMM_WORLD,
            Pyramid(),
            "near-apex-zoom-partition-" + std::to_string(permutation),
            options);
  }
  CheckUpdates(device);
  RejectionRecovery(device);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm reversed;
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &reversed);
  options = {};
  options.CellData = true;
  options.Permutation = 1;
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
int UnitTestANARIMPIPyramidVolume(int argc, char* argv[])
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
