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
  std::vector<std::array<unsigned int, 6>> Cells;
  std::vector<float> Values, VertexValues;
};
// Four triangular subcells of the reference triangle times unequal axial slabs.
// Vertex data is the native six-node field r*t, stored with a dyadic offset.
Mesh Prism(const std::vector<float>& zs, bool subdivided = true, int shape = 0)
{
  Mesh mesh;
  const viskores::Vec2f_32 xy[] = {
    { -1, -1 }, { 1, -1 }, { -1, 1 }, { 0, -1 }, { 0, 0 }, { -1, 0 }
  };
  for (float z : zs)
    for (const auto& p : xy)
    {
      const float t = .5f * (z + 1.f), r = .5f * (p[0] + 1.f);
      mesh.VertexValues.push_back(.125f + .5f * r * t);
      const float h = shape == 1 ? 1.f - .5f * t : 1.f;
      mesh.Points.emplace_back(
        h * p[0], h * p[1], shape == 2 ? -1.f + (z + 1.f) * (1.f + .125f * (p[0] + 1.f)) : z);
    }
  const unsigned int triangles[4][3] = { { 0, 3, 5 }, { 3, 1, 4 }, { 5, 4, 2 }, { 3, 4, 5 } };
  for (unsigned int layer = 0; layer + 1 < zs.size(); ++layer)
    for (int triangle = 0; triangle < (subdivided ? 4 : 1); ++triangle)
    {
      std::array<unsigned int, 6> cell;
      for (int v = 0; v < 3; ++v)
      {
        const auto vertex = subdivided ? triangles[triangle][v] : unsigned(v);
        cell[v] = 6 * layer + vertex;
        cell[v + 3] = 6 * (layer + 1) + vertex;
      }
      mesh.Cells.push_back(cell);
      mesh.Values.push_back(mesh.Cells.size() % 3 == 0 ? 1.f
                                                       : (mesh.Cells.size() % 3 == 1 ? 0.f : .5f));
    }
  return mesh;
}
Mesh Grid()
{
  return Prism({ -1.f, 0.f, .25f, 1.f });
}
Mesh TrianglePair()
{
  auto mesh = Prism({ -1.f, 0.f, 1.f }, false);
  mesh.Values = { 0.f, 1.f };
  return mesh;
}
Mesh Square(bool twoLayers = false)
{
  Mesh mesh;
  const std::vector<float> zs =
    twoLayers ? std::vector<float>{ -1.f, 0.f, 1.f } : std::vector<float>{ -1.f, 1.f };
  for (float z : zs)
    for (const auto& xy : { viskores::Vec2f_32(-1, -1),
                            viskores::Vec2f_32(1, -1),
                            viskores::Vec2f_32(-1, 1),
                            viskores::Vec2f_32(1, 1) })
    {
      mesh.Points.emplace_back(xy[0], xy[1], z);
      mesh.VertexValues.push_back(.125f + .5f * (.5f * (xy[0] + 1.f)) * (.5f * (z + 1.f)));
    }
  for (unsigned int layer = 0; layer + 1 < zs.size(); ++layer)
  {
    const auto b = 4 * layer;
    mesh.Cells.push_back({ b, b + 1, b + 2, b + 4, b + 5, b + 6 });
    mesh.Cells.push_back({ b + 3, b + 2, b + 1, b + 7, b + 6, b + 5 });
    mesh.Values.insert(mesh.Values.end(), { 0.f, 1.f });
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
  std::vector<unsigned char> types(selection.size(), 13);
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
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  const float range[] = { cellData ? 0.f : .125f, cellData ? 1.f : .625f };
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
                         "Missing MPI wedge channels");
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
      "interop/anari/mpi-wedge/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}
// Closed-form half-space intervals and native r*t interpolation, independent
// of the tracer's face intersections, inverse coordinates, and ownership code.
bool AnalyticPrism(const Image& actual, const Options& options, float& maxColor, float& maxDepth)
{
  const double step =
    options.Step > 0.f ? options.Step : float(std::sqrt(options.Shape == 2 ? 14.25 : 12.) / 200.);
  const double cameraZ = options.Position[2];
  std::size_t checked = 0;
  std::size_t worst = 0;
  viskores::Vec4f_64 worstExpected(0.);
  bool ok = true;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto i = y * Width + x;
      const double dx = (2. * x / Width - 1.) * 3.2 * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * 3.2 / 2.;
      const double px = options.Position[0] + dx, py = options.Position[1] + dy;
      const double top = options.Shape == 1 ? std::min({ 1., 3. + 4. * px, 3. + 4. * py })
                                            : (options.Shape == 2 ? 1. + .25 * (px + 1.) : 1.);
      const double entry = std::max(double(options.Near), cameraZ - top);
      const double exit = std::min(double(options.Far), cameraZ + 1.);
      const bool hit = px > -1. && py > -1. && px + py < 0. && entry < exit;
      ok = ok && (std::isfinite(actual.Depths[i]) == hit);
      if (!hit)
        continue;
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      maxDepth = std::max(maxDepth, float(std::abs(actual.Depths[i] - depth)));
      const double beginPhase = entry / step, endPhase = exit / step;
      bool ambiguous = (top != 1. && entry != options.Near &&
                        std::abs(beginPhase - std::round(beginPhase)) < 1.e-4) ||
        (options.Step == 0.f && std::abs(endPhase - std::round(endPhase)) < 1.e-4);
      viskores::Vec4f_64 expected(0.);
      for (int sample = int(std::ceil(beginPhase)); sample * step < exit; ++sample)
      {
        viskores::Vec3f_64 rgb(1., 0., 0.);
        if (!options.CellData)
        {
          const double z = cameraZ - sample * step;
          const double t = (z + 1.) / (options.Shape == 2 ? 2. + .25 * (px + 1.) : 2.);
          const double r = .5 * (px / (options.Shape == 1 ? 1. - .5 * t : 1.) + 1.);
          const double bin = 255. * r * t;
          ambiguous = ambiguous || std::abs(bin - std::round(bin)) < 2.e-4;
          const double red = std::clamp(int(bin), 0, 255) / 255.;
          rgb = { red, 1. - red, .2 };
        }
        const double alpha =
          (options.Transparent ? 0. : 1. - std::pow(1. - double(Opacity), step)) *
          (1. - expected[3]);
        for (int c = 0; c < 3; ++c)
          expected[c] += rgb[c] * alpha;
        expected[3] += alpha;
      }
      expected += viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - expected[3]);
      if (ambiguous)
        continue;
      for (int c = 0; c < 4; ++c)
        if (std::abs(actual.Colors[i][c] - expected[c]) > maxColor)
        {
          maxColor = float(std::abs(actual.Colors[i][c] - expected[c]));
          worst = i;
          worstExpected = expected;
        }
      ++checked;
    }
  std::cout << "wedge oracle rays=" << checked << " color=" << maxColor << " depth=" << maxDepth
            << '\n';
  if (maxColor >= 3.e-5f)
    std::cout << "worst pixel=" << worst << " expected=" << worstExpected
              << " actual=" << actual.Colors[worst] << '\n';
  return ok && checked > 500 && maxColor < 3.e-5f && maxDepth < 3.e-5f;
}
bool AnalyticBoundary(const Image& actual, const Options& options, float& maxColor, float& maxDepth)
{
  // Each case supplies an exact center ray and a discontinuous two-color field.
  double entry = 3., exit = 5.;
  if (options.Analytic == 3)
  {
    entry = options.Near;
    exit = 1.;
  }
  if (options.Analytic == 4)
  {
    entry = options.Near;
    exit = std::sqrt(3.);
  }
  if (options.Analytic == 5)
  {
    entry = 1.;
    exit = 3.;
  }
  if (options.Analytic == 7)
    entry = 4.;
  if (options.Analytic == 9)
  {
    entry = 3.375;
    exit = 4.375;
  }
  viskores::Vec4f_64 volume(0.);
  for (int sample = int(std::ceil(entry / options.Step)); sample * double(options.Step) < exit;
       ++sample)
  {
    const double distance = sample * double(options.Step);
    bool red = options.Analytic != 7 && options.Analytic != 8;
    if (options.Analytic == 2)
      red = distance < 4.;
    if (options.Analytic == 5)
      red = distance < 2.;
    const double alpha =
      (options.Transparent ? 0. : 1. - std::pow(1. - double(Opacity), options.Step)) *
      (1. - volume[3]);
    auto color =
      red ? viskores::Vec4f_64(alpha, 0., 0., alpha) : viskores::Vec4f_64(0., 0., alpha, alpha);
    if (options.Analytic == 11)
      color = distance < 3.75 ? viskores::Vec4f_64(alpha, 0., 0., alpha)
                              : (distance < 4. ? viskores::Vec4f_64(0., alpha, 0., alpha)
                                               : viskores::Vec4f_64(0., 0., alpha, alpha));
    volume += color;
  }
  const auto expected = volume + viskores::Vec4f_64(.02f, .025f, .04f, .2f) * (1. - volume[3]);
  const auto i = Height / 2 * Width + Width / 2;
  for (int c = 0; c < 4; ++c)
    maxColor = std::max(maxColor, float(std::abs(actual.Colors[i][c] - expected[c])));
  maxDepth = std::max(maxDepth, float(std::abs(actual.Depths[i] - entry)));
  if (maxColor >= 3.e-5f || maxDepth >= 3.e-5f)
    std::cout << "boundary " << options.Analytic << " expected " << expected << " got "
              << actual.Colors[i] << " depth " << actual.Depths[i] << " expected " << entry << '\n';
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
      if ((static_cast<int>(options.SlabOwnership ? id / 4 : id) + options.Permutation) % active ==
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
  CheckAll(comm, !error, "Native MPI wedge frame failed");
  const auto serial = Render(device, serialFrame, true);
  bool ok = true;
  float colorError = 0.f, depthError = 0.f, analyticColor = 0.f, analyticDepth = 0.f;
  std::size_t masks = 0;
  if (rank == 0)
  {
    ok = Equal(serial, actual, colorError, depthError, masks);
    if (options.Analytic == 10)
      ok = AnalyticPrism(actual, options, analyticColor, analyticDepth) && ok;
    else if (options.Analytic)
      ok = AnalyticBoundary(actual, options, analyticColor, analyticDepth) && ok;
    ok = Save(name + "-mpi", actual) && Save(name + "-serial", serial) && ok;
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-wedge/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << colorError << "\nmaxDepth " << depthError
            << "\nhitMaskDifference " << masks << "\nmaxAnalyticColor " << analyticColor
            << "\nmaxAnalyticDepth " << analyticDepth << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << colorError
              << ", maxDepth=" << depthError << ", masks=" << masks
              << ", analytic=" << options.Analytic << ", ok=" << ok << '\n';
  }
  CheckAll(comm, ok, "MPI wedge output differs from Serial or analytic ownership result");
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
  CheckAll(comm, ok, "Opacity updates must preserve MPI wedge depth");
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
  const auto mesh = TrianglePair();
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
  CheckAll(comm, error, "Overlapping wedge volumes must reject collectively");
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  const auto after = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI wedge frame must recover after overlap");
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
    CheckAll(comm, !error, "Persistent MPI wedge frame failed after an update");
    const auto expected = Render(device, serialFrame, true);
    bool ok = true;
    if (rank == 0)
    {
      float color = 0.f, depth = 0.f;
      std::size_t masks = 0;
      ok = Equal(expected, actual, color, depth, masks) && Save(name + "-mpi", actual) &&
        Save(name + "-serial", expected);
      const auto path = viskores::cont::testing::Testing::WriteDirPath(
        "interop/anari/mpi-wedge/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
      std::ofstream metrics(path);
      metrics << "ranks " << size << "\nmaxColor " << color << "\nmaxDepth " << depth
              << "\nhitMaskDifference " << masks << '\n';
      ok = ok && bool(metrics);
    }
    CheckAll(comm, ok, "Persistent wedge updates and redistribution must match Serial");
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
  const auto grid = Grid(), square = Square(), fan = Square(true), triangle = TrianglePair();
  const char* names[] = { "straight", "tapered", "sloped-cap" };
  for (int shape = 0; shape < 3; ++shape)
  {
    const auto mesh = Prism({ -1.f, 0.f, .25f, 1.f }, true, shape);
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
    RunCase(
      device, MPI_COMM_WORLD, mesh, std::string(names[shape]) + "-multiple-local-domains", options);
    options.MultipleDomains = false;
    options.Transformed = true;
    RunCase(device, MPI_COMM_WORLD, mesh, std::string(names[shape]) + "-transformed", options);
    const auto coarse = Prism({ -1.f, 1.f }, false, shape);
    for (bool cell : { false, true })
    {
      auto constant = mesh;
      constant.Values.assign(constant.Cells.size(), 1.f);
      auto coarseConstant = coarse;
      coarseConstant.Values.assign(1, 1.f);
      options = {};
      options.CellData = cell;
      options.ReferenceMesh = &coarseConstant;
      options.Step = 0.f;
      RunCase(device,
              MPI_COMM_WORLD,
              constant,
              std::string(names[shape]) + "-coarse-versus-subdivided-" + (cell ? "cell" : "vertex"),
              options);
      // Independent image oracle with a camera offset away from silhouette ties.
      for (bool automatic : { false, true })
      {
        options.ReferenceMesh = nullptr;
        options.Analytic = 10;
        options.Shape = shape;
        options.CustomCamera = true;
        options.Position = { -.231f, -.273f, 4.f };
        options.Direction = { 0.f, 0.f, -1.f };
        options.Up = { 0.f, 1.f, 0.f };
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
  RunCase(device, MPI_COMM_WORLD, grid, "empty-rank", options);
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
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    const auto suffix = "-partition-" + std::to_string(permutation);
    options = {};
    options.CellData = true;
    options.Permutation = permutation;
    options.Analytic = 1;
    RunCase(device, MPI_COMM_WORLD, square, "shared-quad" + suffix, options);
    options.CustomCamera = true;
    options.Position = { -.25f, -.25f, 4.f };
    options.Up = { 0.f, 1.f, 0.f };
    options.Analytic = 2;
    RunCase(device, MPI_COMM_WORLD, triangle, "shared-triangle" + suffix, options);
    options.Analytic = 7;
    options.Near = 4.f;
    RunCase(device, MPI_COMM_WORLD, triangle, "near-on-shared-triangle" + suffix, options);
    options.Near = .01f;
    options.Analytic = 3;
    options.Position = { 0.f, 0.f, 0.f };
    RunCase(device, MPI_COMM_WORLD, fan, "clipped-shared-edge" + suffix, options);
    options.Analytic = 4;
    options.Position = { -1.f, 1.f, 0.f };
    options.Direction = { 1.f, -1.f, -1.f };
    options.Up = { 0.f, 0.f, 1.f };
    RunCase(device, MPI_COMM_WORLD, fan, "clipped-shared-vertex" + suffix, options);
    options.Analytic = 5;
    options.Position = { 2.f, 0.f, 0.f };
    options.Direction = { -1.f, 0.f, 0.f };
    RunCase(device, MPI_COMM_WORLD, square, "crossing-shared-quad" + suffix, options);
    options.Analytic = 6;
    options.Position = { 0.f, 0.f, -4.f };
    options.Direction = { 0.f, 0.f, 1.f };
    options.Up = { 0.f, 1.f, 0.f };
    RunCase(device, MPI_COMM_WORLD, square, "reverse-view" + suffix, options);
    options.Analytic = 8;
    options.Position = { -1.f, -1.f, 4.f };
    options.Direction = { 0.f, 0.f, -1.f };
    RunCase(device, MPI_COMM_WORLD, square, "exterior-edge" + suffix, options);
    options.Analytic = 9;
    options.Position = { .125f, 0.f, 4.f };
    options.Transformed = true;
    RunCase(device, MPI_COMM_WORLD, square, "transformed-shared-quad" + suffix, options);
  }
  // At two ranks, one rank owns the front/back slabs while another owns
  // the middle. Their colors must remain separate until global depth ordering.
  auto layered = grid;
  for (std::size_t id = 0; id < layered.Cells.size(); ++id)
    layered.Values[id] = id < 4 ? 0.f : (id < 8 ? .5f : 1.f);
  for (int permutation = 0; permutation < 2; ++permutation)
  {
    options = {};
    options.CellData = true;
    options.SlabOwnership = true;
    options.Permutation = permutation;
    options.CustomCamera = true;
    options.Position = { -.25f, -.25f, 4.f };
    options.Up = { 0.f, 1.f, 0.f };
    options.Analytic = 11;
    RunCase(device,
            MPI_COMM_WORLD,
            layered,
            "interleaved-colored-slabs-partition-" + std::to_string(permutation),
            options);
  }
  auto constant = grid;
  constant.Values.assign(constant.Cells.size(), 1.f);
  options = {};
  options.CellData = true;
  options.CustomCamera = true;
  options.Position = { -.231f, -.273f, 4.f };
  options.Direction = { 0.f, 0.f, -1.f };
  options.Up = { 0.f, 1.f, 0.f };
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
int UnitTestANARIMPIWedgeVolume(int argc, char* argv[])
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
