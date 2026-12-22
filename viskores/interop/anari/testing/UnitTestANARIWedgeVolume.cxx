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
#include <vector>
#include <viskores/exec/CellInterpolate.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/rendering/internal/Wedge.h>

namespace
{
constexpr unsigned int Width = 96, Height = 72;
constexpr float Step = .125f, CameraX = -.23f, CameraY = -.271f, ViewHeight = 3.f;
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
Mesh Wedge(float lower = -1.f, float upper = 1.f, bool tapered = false)
{
  Mesh mesh;
  mesh.Points = { { -1.f, -1.f, lower },
                  { 1.f, -1.f, lower },
                  { -1.f, 1.f, lower },
                  { -1.f, -1.f, upper },
                  { tapered ? 0.f : 1.f, -1.f, upper },
                  { -1.f, tapered ? 0.f : 1.f, upper } };
  mesh.Indices = { 0, 1, 2, 3, 4, 5 };
  mesh.Starts = { 0 };
  mesh.Types = { 13 };
  mesh.Values.assign(6, .5f);
  mesh.CellValues = { .5f };
  return mesh;
}
Mesh Tetrahedra(const Mesh& wedge)
{
  auto mesh = wedge;
  mesh.Indices = { 0, 1, 2, 3, 1, 2, 4, 3, 2, 4, 5, 3 };
  mesh.Starts = { 0, 4, 8 };
  mesh.Types.assign(3, 10);
  mesh.CellValues.assign(3, wedge.CellValues[0]);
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
                         "Missing wedge image");
    Image image{ { color.data, color.data + Width * Height },
                 { depth.data, depth.data + Width * Height } };
    anari_cpp::unmap(Device, Frame, "channel.color");
    anari_cpp::unmap(Device, Frame, "channel.depth");
    return image;
  }
};
void Save(const std::string& name, const Image& image)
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
          const float t = viskores::Clamp(image.Depths[i] / 6.f, 0.f, 1.f);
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
      "interop/anari/wedge-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving wedge image");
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
                         "Wedge depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    if (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]))
      MaxDepthError = std::max(MaxDepthError, double(std::abs(a.Depths[i] - b.Depths[i])));
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]),
                           "Nonfinite wedge color");
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  MaxColorError = std::max(MaxColorError, double(error));
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Wedge color error ",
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
  anari_cpp::setParameter(scene.Device, scene.Volume, "valueRange", viskores::Vec2f_32(0.f, 1.f));
  anari_cpp::commitParameters(scene.Device, scene.Volume);
}
// Independent vertical-ray oracle. The tapered prism is bounded by x>=-1,
// y>=-1, -1<=z<=1, and x+y+(z+1)/2<=0. The six-node field is r*t,
// which is not the piecewise-linear field produced by tetrahedral subdivision.
Image Analytic(const Image& actual,
               bool tapered = false,
               bool varying = false,
               float cameraZ = 3.f,
               float nearPlane = .01f,
               float farPlane = 100.f,
               bool transparent = false,
               bool sloped = false)
{
  Image reference;
  reference.Colors.assign(Width * Height, viskores::Vec4f_32(0.f));
  reference.Depths.assign(Width * Height, viskores::Infinity32());
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const double dx = (2. * x / Width - 1.) * ViewHeight * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * ViewHeight / 2.;
      const double px = CameraX + dx, py = CameraY + dy;
      const double top =
        sloped ? 1. + .25 * (px + 1.) : (tapered ? std::min(1., -1. - 2. * (px + py)) : 1.);
      const double entry = std::max(double(nearPlane), double(cameraZ) - top);
      const double exit = std::min(double(farPlane), double(cameraZ) + 1.);
      const bool hit = px > -1. && py > -1. && px + py < 0. && exit > entry;
      const auto i = y * Width + x;
      VISKORES_TEST_ASSERT(
        std::isfinite(actual.Depths[i]) == hit, "Wedge silhouette mismatch at ", i);
      if (!hit)
        continue;
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, std::abs(actual.Depths[i] - depth));
      VISKORES_TEST_ASSERT(
        std::abs(actual.Depths[i] - depth) < 3.e-5, "Wedge entry depth mismatch at ", i);
      const double phase = entry / Step;
      bool ambiguous = (tapered || sloped) && top != 1. && entry != nearPlane &&
        std::abs(phase - std::round(phase)) < 1.e-4;
      reference.Depths[i] = float(depth);
      viskores::Vec4f_64 expected(0.);
      for (int sample = int(std::ceil(phase)); sample * double(Step) < exit; ++sample)
      {
        viskores::Vec3f_64 rgb(.8, .25, .1);
        if (varying)
        {
          const double t =
            (cameraZ - sample * double(Step) + 1.) / (sloped ? 2. + .25 * (px + 1.) : 2.);
          const double h = tapered ? 1. - .5 * t : 1.;
          const double r = (px + 1.) / (2. * h);
          const double bin = 255. * r * t;
          ambiguous = ambiguous || std::abs(bin - std::round(bin)) < 2.e-4;
          const double red = std::clamp(int(bin), 0, 255) / 255.;
          rgb = { red, 1. - red, .2 };
        }
        const double alpha = (transparent ? 0. : 1. - std::pow(.8, Step)) * (1. - expected[3]);
        for (int c = 0; c < 3; ++c)
          expected[c] += rgb[c] * alpha;
        expected[3] += alpha;
      }
      reference.Colors[i] = viskores::Vec4f_32(expected);
      if (ambiguous)
        continue;
      VISKORES_TEST_ASSERT(test_equal(actual.Colors[i], viskores::Vec4f_32(expected), 3.e-5f),
                           "Native wedge interpolation/absorption mismatch at ",
                           i,
                           " expected ",
                           expected,
                           " got ",
                           actual.Colors[i]);
      for (int c = 0; c < 4; ++c)
        MaxAnalyticColorError =
          std::max(MaxAnalyticColorError, std::abs(double(actual.Colors[i][c]) - expected[c]));
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 500, "Wedge oracle must check many interior rays");
  std::cout << "Wedge oracle tapered=" << tapered << " varying=" << varying << " rays=" << checked
            << '\n';
  return reference;
}
void CheckCoordinates()
{
  namespace wedge = viskores::rendering::internal::wedge;
  for (bool tapered : { false, true })
  {
    const auto mesh = Wedge(-1.f, 1.f, tapered);
    viskores::Vec<viskores::Vec3f_64, 6> points;
    for (int v = 0; v < 6; ++v)
      points[v] = viskores::Vec3f_64(mesh.Points[v]) + viskores::Vec3f_64(1024., -512., 256.);
    const viskores::Vec<double, 6> values{ 0., 0., 0., 0., 1., 0. };
    for (double r : { 0., .2, 1. })
      for (double u : { 0., .3, 1. })
        for (double t : { 0., .4, 1. })
        {
          if (r + u > 1.)
            continue;
          const double h = tapered ? 1. - .5 * t : 1.;
          const viskores::Vec3f_64 world(
            -1. + 2. * h * r + 1024., -1. + 2. * h * u - 512., -1. + 2. * t + 256.);
          viskores::Vec3f_64 pc;
          VISKORES_TEST_ASSERT(wedge::Coordinates(points, world, pc) &&
                                 test_equal(pc, viskores::Vec3f_64(r, u, t), 1.e-10),
                               "Wedge inverse must preserve triangular-prism coordinates");
          double scalar;
          VISKORES_TEST_ASSERT(
            viskores::exec::CellInterpolate(values, pc, viskores::CellShapeTagWedge{}, scalar) ==
                viskores::ErrorCode::Success &&
              std::abs(scalar - r * t) < 1.e-10,
            "Six-node wedge basis must be triangular-linear times axial-linear");
        }
  }
}
void CheckBasic(anari_cpp::Device device)
{
  for (bool tapered : { false, true })
    for (bool cell : { false, true })
    {
      Scene scene(device), reference(device);
      auto mesh = Wedge(-1.f, 1.f, tapered);
      SetMesh(device, scene.Field, mesh, cell);
      SetMesh(device, reference.Field, Tetrahedra(mesh), cell);
      for (bool perspective : { false, true })
      {
        scene.camera(perspective);
        reference.camera(perspective);
        const auto actual = scene.render();
        Equal(reference.render(), actual);
        if (!perspective)
          Analytic(actual, tapered);
        Save(std::string(tapered ? "tapered" : "straight") + (cell ? "-cell" : "-vertex") +
               (perspective ? "-perspective" : "-orthographic"),
             actual);
      }
      // Vertex data has precedence over cell data, consistently with other cells.
      SetMesh(device, scene.Field, mesh, false, true);
      Equal(reference.render(), scene.render());
      if (cell)
        continue;
      mesh.Values.assign(6, 0.f);
      mesh.Values[4] = 1.f;
      SetMesh(device, scene.Field, mesh);
      SetRamp(scene);
      scene.camera(false);
      const auto varying = scene.render();
      const auto exact = Analytic(varying, tapered, true);
      Save(tapered ? "tapered-native-analytic" : "straight-native-analytic", exact);
      Save(tapered ? "tapered-native-interpolation" : "straight-native-interpolation", varying);
      scene.camera(true);
      Save(tapered ? "tapered-native-perspective" : "straight-native-perspective", scene.render());
    }
  Scene scene(device);
  const auto mesh = Wedge();
  SetMesh(device, scene.Field, mesh);
  scene.camera(false, 3.f, 2.5f, 3.5f);
  const auto clipped = scene.render();
  Analytic(clipped, false, false, 3.f, 2.5f, 3.5f);
  Save("near-far-clipped", clipped);
  scene.camera(false, 0.f);
  const auto inside = scene.render();
  Analytic(inside, false, false, 0.f);
  Save("camera-inside", inside);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto transparent = scene.render();
  Analytic(transparent, false, false, 0.f, .01f, 100.f, true);
  VISKORES_TEST_ASSERT(transparent.Depths == inside.Depths,
                       "Zero opacity must preserve geometric wedge depth");
  Save("zero-opacity", transparent);
}
void CheckSlopedCap(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Wedge();
  mesh.Points[4][2] = 1.5f; // Nonparallel triangular caps; all quad sides remain planar.
  SetMesh(device, scene.Field, mesh);
  SetMesh(device, reference.Field, Tetrahedra(mesh));
  for (bool perspective : { false, true })
  {
    scene.camera(perspective);
    reference.camera(perspective);
    const auto actual = scene.render();
    Equal(reference.render(), actual);
    Save(perspective ? "sloped-cap-perspective" : "sloped-cap-orthographic", actual);
  }
  mesh.Values.assign(6, 0.f);
  mesh.Values[4] = 1.f;
  SetMesh(device, scene.Field, mesh);
  SetRamp(scene);
  scene.camera(false);
  const auto actual = scene.render();
  const auto exact = Analytic(actual, false, true, 3.f, .01f, 100.f, false, true);
  Save("sloped-cap-native-interpolation", actual);
  Save("sloped-cap-native-analytic", exact);
}
void CheckBoundaries(anari_cpp::Device device)
{
  Scene joined(device), split(device), second(device);
  auto mesh = Wedge(-1.f, 0.f), upper = Wedge(0.f, 1.f);
  mesh.Points.insert(mesh.Points.end(), upper.Points.begin() + 3, upper.Points.end());
  mesh.Indices.insert(mesh.Indices.end(), { 3, 4, 5, 6, 7, 8 });
  mesh.Starts = { 0, 6 };
  mesh.Types = { 13, 13 };
  mesh.Values.assign(9, .5f);
  mesh.CellValues = { 0.f, 1.f };
  auto low = Wedge(-1.f, 0.f), high = Wedge(0.f, 1.f);
  low.CellValues = { 0.f };
  high.CellValues = { 1.f };
  SetMesh(device, joined.Field, mesh, true);
  SetMesh(device, split.Field, low, true);
  SetMesh(device, second.Field, high, true);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { joined.Volume, split.Volume, second.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 2);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume volumes[] = { second.Volume, split.Volume };
  anari_cpp::setParameterArray1D(device, split.World, "volume", volumes, 2);
  anari_cpp::commitParameters(device, split.World);
  const auto actual = joined.render();
  Equal(split.render(), actual);
  Save("shared-triangular-face", actual);
  const auto center = Height / 2 * Width + Width / 2;
  const float a = .2f;
  VISKORES_TEST_ASSERT(test_equal(actual.Colors[center],
                                  viskores::Vec4f_32(a, 0.f, a * (1.f - a), 1.f - .8f * .8f),
                                  3.e-5f),
                       "Shared triangle must neither lose nor duplicate a lattice sample");
  std::reverse(mesh.Points.begin(), mesh.Points.end());
  for (auto& i : mesh.Indices)
    i = 8 - i;
  std::rotate(mesh.Indices.begin(), mesh.Indices.begin() + 6, mesh.Indices.end());
  std::reverse(mesh.CellValues.begin(), mesh.CellValues.end());
  SetMesh(device, joined.Field, mesh, true);
  Equal(actual, joined.render());
  // Two prisms fill a square and share x+y=0. A ray in this face belongs to
  // x+y>0 by the symbolic world+x rule, independent of IDs and object order.
  mesh.Points = { { -1, -1, -1 }, { 1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 },
                  { -1, -1, 1 },  { 1, -1, 1 },  { -1, 1, 1 },  { 1, 1, 1 } };
  mesh.Indices = { 0, 1, 2, 4, 5, 6, 3, 2, 1, 7, 6, 5 };
  mesh.Starts = { 0, 6 };
  mesh.Types = { 13, 13 };
  mesh.Values.assign(8, .5f);
  mesh.CellValues = { 0.f, 1.f };
  SetMesh(device, joined.Field, mesh, true);
  anari_cpp::setParameter(device, joined.Camera, "position", viskores::Vec3f_32(0.f, 0.f, 3.f));
  anari_cpp::commitParameters(device, joined.Camera);
  const auto boundary = joined.render();
  const float alpha = 1.f - .8f * .8f;
  VISKORES_TEST_ASSERT(
    test_equal(boundary.Colors[center], viskores::Vec4f_32(alpha, 0.f, 0.f, alpha), 3.e-5f) &&
      std::abs(boundary.Depths[center] - 2.f) < 3.e-5f,
    "Shared quad ownership mismatch");
  Save("shared-quadrilateral-face", boundary);
  // Reversed local triangle orientation is a valid reflected parameterization.
  std::swap(mesh.Indices[0], mesh.Indices[1]);
  std::swap(mesh.Indices[3], mesh.Indices[4]);
  std::swap(mesh.Indices[6], mesh.Indices[7]);
  std::swap(mesh.Indices[9], mesh.Indices[10]);
  SetMesh(device, joined.Field, mesh, true);
  Equal(boundary,
        joined.render()); // Four wedges around a shared quad/triangle edge, then start at an actual
  // shared vertex and move inward along the diagonal face into the lower layer.
  mesh.Points.clear();
  for (float z : { -1.f, 0.f, 1.f })
    for (const auto& xy : { viskores::Vec2f_32(-1.f, -1.f),
                            viskores::Vec2f_32(1.f, -1.f),
                            viskores::Vec2f_32(-1.f, 1.f),
                            viskores::Vec2f_32(1.f, 1.f) })
      mesh.Points.emplace_back(xy[0], xy[1], z);
  mesh.Indices = { 0, 1, 2, 4, 5, 6, 3, 2, 1, 7, 6, 5, 4, 5, 6, 8, 9, 10, 7, 6, 5, 11, 10, 9 };
  mesh.Starts = { 0, 6, 12, 18 };
  mesh.Types.assign(4, 13);
  mesh.Values.assign(12, .5f);
  mesh.CellValues = { 0.f, 1.f, 0.f, 1.f };
  SetMesh(device, joined.Field, mesh, true);
  anari_cpp::setParameter(device, joined.Camera, "position", viskores::Vec3f_32(0.f, 0.f, 0.f));
  anari_cpp::commitParameters(device, joined.Camera);
  const auto edge = joined.render();
  float expectedAlpha = 1.f - std::pow(.8f, 7.f * Step);
  VISKORES_TEST_ASSERT(test_equal(edge.Colors[center],
                                  viskores::Vec4f_32(expectedAlpha, 0.f, 0.f, expectedAlpha),
                                  3.e-5f) &&
                         std::abs(edge.Depths[center] - .01f) < 3.e-5f,
                       "Clipped wedge edge ownership mismatch");
  Save("clipped-shared-edge", edge);
  anari_cpp::setParameter(device, joined.Camera, "position", viskores::Vec3f_32(-1.f, 1.f, 0.f));
  anari_cpp::setParameter(device, joined.Camera, "direction", viskores::Vec3f_32(1.f, -1.f, -1.f));
  anari_cpp::setParameter(device, joined.Camera, "up", viskores::Vec3f_32(0.f, 0.f, 1.f));
  anari_cpp::commitParameters(device, joined.Camera);
  const auto vertex = joined.render();
  expectedAlpha = 1.f - std::pow(.8f, 13.f * Step);
  VISKORES_TEST_ASSERT(test_equal(vertex.Colors[center],
                                  viskores::Vec4f_32(expectedAlpha, 0.f, 0.f, expectedAlpha),
                                  3.e-5f) &&
                         std::abs(vertex.Depths[center] - .01f) < 3.e-5f,
                       "Clipped wedge vertex ownership mismatch");
  Save("clipped-shared-vertex", vertex);
}
void CheckInvalidAndUpdates(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto valid = Wedge();
  SetMesh(device, scene.Field, valid);
  const auto baseline = scene.render();
  auto invalid = [&](const Mesh& bad)
  {
    SetMesh(device, scene.Field, bad);
    bool ok = true;
    anari_cpp::getProperty(device, scene.Field, "valid", ok);
    VISKORES_TEST_ASSERT(!ok, "Invalid/unsupported wedge must be rejected");
    const auto image = scene.render();
    for (std::size_t i = 0; i < image.Depths.size(); ++i)
      VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() && image.Colors[i][3] == 0.f,
                           "Invalid wedge must clear stale frame data");
    SetMesh(device, scene.Field, valid);
    Equal(baseline, scene.render());
  };
  auto bad = valid;
  bad.Points[4][0] += .25f;
  invalid(bad); // Warped quad side.
  bad = valid;
  bad.Points[5] = bad.Points[0];
  invalid(bad);
  bad = valid;
  std::swap(bad.Indices[3], bad.Indices[4]);
  invalid(bad); // Twisted correspondence.
  bad = valid;
  for (auto& p : bad.Points)
    p[2] = 0.f;
  invalid(bad);
  bad = valid;
  bad.Indices.pop_back();
  invalid(bad);
  bad = valid;
  bad.Indices[0] = 99;
  invalid(bad);
  bad = valid;
  bad.Starts[0] = 1;
  invalid(bad);
  bad = valid;
  bad.Types[0] = 15;
  invalid(bad);
  bad = valid;
  bad.Types.push_back(10);
  bad.Starts.push_back(0);
  invalid(bad);
  bad = valid;
  bad.Values.pop_back();
  invalid(bad);
  bad = valid;
  bad.Points[0][0] = std::numeric_limits<float>::quiet_NaN();
  invalid(bad);
  bad = valid;
  bad.Values[0] = viskores::Infinity32();
  invalid(bad);
  auto positions = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 6);
  auto* p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  std::copy(valid.Points.begin(), valid.Points.end(), p);
  anari_cpp::unmap(device, positions);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", positions);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(baseline, scene.render());
  p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  for (int i = 0; i < 6; ++i)
    p[i][0] += .25f;
  anari_cpp::unmap(device, positions);
  for (auto& point : valid.Points)
    point[0] += .25f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  Save("coordinate-update", scene.render());
  anari_cpp::release(device, positions);
  auto values = anari_cpp::newArray1D(device, ANARI_FLOAT32, 6);
  auto* v = anari_cpp::map<float>(device, values);
  std::fill(v, v + 6, 0.f);
  anari_cpp::unmap(device, values);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", values);
  anari_cpp::commitParameters(device, scene.Field);
  SetRamp(scene);
  SetRamp(reference);
  scene.render();
  v = anari_cpp::map<float>(device, values);
  v[4] = 1.f;
  anari_cpp::unmap(device, values);
  valid.Values.assign(6, 0.f);
  valid.Values[4] = 1.f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  Save("scalar-update", scene.render());
  anari_cpp::release(device, values);
  SetMesh(device, scene.Field, Tetrahedra(Wedge()));
  SetMesh(device, reference.Field, Tetrahedra(Wedge()));
  Equal(reference.render(), scene.render());
  SetMesh(device, scene.Field, Wedge());
  SetMesh(device, reference.Field, Wedge());
  Equal(reference.render(), scene.render());
}
void CheckTransforms(anari_cpp::Device device)
{
  Scene instanced(device), baked(device);
  auto mesh = Wedge(-1.f, 1.f, true);
  mesh.Values.assign(6, 0.f);
  mesh.Values[4] = 1.f;
  SetMesh(device, instanced.Field, mesh);
  SetRamp(instanced);
  SetRamp(baked);
  // Negative quarter-turn, nonuniform scaling, and translation; all dyadic so
  // the baked planar-face reference has exactly representable coordinates.
  const float matrix[] = { 0.f, -.75f, 0.f, 0.f, 1.25f, 0.f, 0.f,   0.f,
                           0.f, 0.f,   .5f, 0.f, .125f, 0.f, .125f, 1.f };
  auto group = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, group, "volume", &instanced.Volume, 1);
  anari_cpp::commitParameters(device, group);
  auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
  anari_cpp::setAndReleaseParameter(device, instance, "group", group);
  anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
  anari_cpp::commitParameters(device, instance);
  anari_cpp::unsetParameter(device, instanced.World, "volume");
  anari_cpp::setParameterArray1D(device, instanced.World, "instance", &instance, 1);
  anari_cpp::commitParameters(device, instanced.World);
  anari_cpp::release(device, instance);
  for (auto& p : mesh.Points)
    p = { 1.25f * p[1] + .125f, -.75f * p[0], .5f * p[2] + .125f };
  SetMesh(device, baked.Field, mesh);
  for (bool perspective : { false, true })
  {
    instanced.camera(perspective);
    baked.camera(perspective);
    const auto actual = instanced.render();
    Equal(baked.render(), actual);
    Save(perspective ? "transformed-perspective" : "transformed-orthographic", actual);
  }
}
void CheckScalarFormats(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Wedge();
  mesh.Values.assign(6, .8f);
  SetMesh(device, scene.Field, mesh);
  SetMesh(device, reference.Field, mesh);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { scene.Volume, reference.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::commitParameters(device, volume);
  }
  const auto expected = reference.render();
  for (ANARIDataType type : { ANARI_FLOAT64, ANARI_UFIXED8, ANARI_FIXED16, ANARI_UFIXED16 })
  {
    auto data = anari_cpp::newArray1D(device, type, 6);
    void* raw = anariMapArray(device, data);
    for (int i = 0; i < 6; ++i)
    {
      if (type == ANARI_FLOAT64)
        static_cast<double*>(raw)[i] = .8;
      if (type == ANARI_UFIXED8)
        static_cast<unsigned char*>(raw)[i] = 204;
      if (type == ANARI_FIXED16)
        static_cast<short*>(raw)[i] = 26214;
      if (type == ANARI_UFIXED16)
        static_cast<unsigned short*>(raw)[i] = 52428;
    }
    anariUnmapArray(device, data);
    anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
    anari_cpp::commitParameters(device, scene.Field);
    Equal(expected, scene.render());
    anari_cpp::release(device, data);
  }
  // Array unmap must propagate data changes through the field and volume.
  auto data = anari_cpp::newArray1D(device, ANARI_FLOAT32, 6);
  auto* value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 6, .8f);
  anari_cpp::unmap(device, data);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(expected, scene.render());
  value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 6, .1f);
  anari_cpp::unmap(device, data);
  mesh.Values.assign(6, .1f);
  SetMesh(device, reference.Field, mesh);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, data);
}

void CheckDisconnected(anari_cpp::Device device)
{
  Scene merged(device), front(device), back(device), middle(device);
  auto a = Wedge(.5f, 1.f), b = Wedge(-1.f, -.5f), c = Wedge(-.25f, .25f);
  a.Values.assign(6, 1.f);
  b.Values.assign(6, 0.f);
  c.Values.assign(6, .5f);
  Mesh both = a;
  both.Points.insert(both.Points.end(), b.Points.begin(), b.Points.end());
  both.Values.insert(both.Values.end(), b.Values.begin(), b.Values.end());
  for (auto index : b.Indices)
    both.Indices.push_back(index + 6);
  for (auto start : b.Starts)
    both.Starts.push_back(start + 6);
  both.Types.insert(both.Types.end(), b.Types.begin(), b.Types.end());
  both.CellValues.insert(both.CellValues.end(), b.CellValues.begin(), b.CellValues.end());
  SetMesh(device, merged.Field, both);
  SetMesh(device, front.Field, a);
  SetMesh(device, back.Field, b);
  SetMesh(device, middle.Field, c);
  const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
  for (auto volume : { merged.Volume, front.Volume, back.Volume, middle.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume separate[] = { front.Volume, middle.Volume, back.Volume };
  anari_cpp::setParameterArray1D(device, front.World, "volume", separate, 3);
  anari_cpp::commitParameters(device, front.World);
  const auto reference = front.render();
  const anari_cpp::Volume combined[] = { merged.Volume, middle.Volume };
  anari_cpp::setParameterArray1D(device, merged.World, "volume", combined, 2);
  anari_cpp::commitParameters(device, merged.World);
  const auto actual = merged.render();
  Equal(reference, actual);
  const float alpha = 1.f - std::pow(.8f, .5f);
  const viskores::Vec4f_32 expected(
    alpha, alpha * (1.f - alpha), alpha * (1.f - alpha) * (1.f - alpha), 1.f - std::pow(.8f, 1.5f));
  for (std::size_t i = 0; i < actual.Depths.size(); ++i)
    if (std::isfinite(actual.Depths[i]))
      VISKORES_TEST_ASSERT(
        test_equal(actual.Colors[i], expected, 2.e-5f),
        "Constant layered fields must match analytic color without transfer-bin speckles");
  Save("disconnected-interleaved", actual);
  const anari_cpp::Volume reversed[] = { middle.Volume, merged.Volume };
  anari_cpp::setParameterArray1D(device, merged.World, "volume", reversed, 2);
  anari_cpp::commitParameters(device, merged.World);
  Equal(reference, merged.render());
}

void CheckOpaque(anari_cpp::Device device)
{
  Scene scene(device);
  SetMesh(device, scene.Field, Wedge());
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  const viskores::Vec3f_32 points[] = {
    { -10.f, -10.f, .25f }, { 10.f, -10.f, .25f }, { 10.f, 10.f, .25f }, { -10.f, 10.f, .25f }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", points, 4);
  anari_cpp::setParameterArray1D(device, geometry, "primitive.index", indices, 2);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.2f, .3f, .8f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  anari_cpp::setParameterArray1D(device, scene.World, "surface", &surface, 1);
  anari_cpp::commitParameters(device, scene.World);
  anari_cpp::release(device, surface);
  const auto mixed = scene.render();
  Save("wedge-opaque-clipping", mixed);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto base = scene.render();
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const float px = CameraX + (2.f * x / Width - 1.f) * ViewHeight * float(Width) / Height / 2.f;
      const float py = CameraY + (2.f * y / Height - 1.f) * ViewHeight / 2.f;
      if (px <= -.99f || py <= -.99f || px + py >= -.01f)
        continue;
      const float entry = 2.f;
      const int count = std::max(0, 22 - int(std::ceil(entry / Step))); // global opaque hit at 2.75
      const float alpha = 1.f - std::pow(.8f, count * Step);
      const auto i = y * Width + x;
      const auto expected = viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha) +
        base.Colors[i] * (1.f - alpha);
      VISKORES_TEST_ASSERT(
        test_equal(expected, mixed.Colors[i], 3.e-5f) && mixed.Depths[i] == base.Depths[i],
        "Opaque surface must clip volume samples while preserving nearest entry depth");
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 50, "Mixed scene must exercise clipped volume intervals");
}


void RunTests()
{
  requireViskoresTestDevice();
  CheckCoordinates();
  auto device = loadANARIDevice();
  CheckBasic(device);
  CheckSlopedCap(device);
  CheckScalarFormats(device);
  CheckDisconnected(device);
  CheckOpaque(device);
  CheckBoundaries(device);
  CheckInvalidAndUpdates(device);
  CheckTransforms(device);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/wedge-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "maxRGBA " << MaxColorError << "\nmaxDepth " << MaxDepthError << "\nmaxAnalyticRGBA "
          << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save wedge metrics");
  std::cout << "Wedge max RGBA=" << MaxColorError << " depth=" << MaxDepthError
            << " analytic RGBA=" << MaxAnalyticColorError << " depth=" << MaxAnalyticDepthError
            << '\n';
  anari_cpp::release(device, device);
}
}
int UnitTestANARIWedgeVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
