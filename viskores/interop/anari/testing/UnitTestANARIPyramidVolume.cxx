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
#include <viskores/rendering/internal/Pyramid.h>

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
Mesh Pyramid(float base = -1.f, float apex = 1.f, bool trapezoid = false)
{
  Mesh mesh;
  mesh.Points = { { -1, -1, base },
                  { 1, -1, base },
                  { trapezoid ? .5f : 1.f, 1, base },
                  { trapezoid ? -.5f : -1.f, 1, base },
                  { 0, 0, apex } };
  mesh.Indices = { 0, 1, 2, 3, 4 };
  mesh.Starts = { 0 };
  mesh.Types = { 14 };
  mesh.Values.assign(5, .5f);
  mesh.CellValues = { .5f };
  return mesh;
}
Mesh Tetrahedra(const Mesh& pyramid)
{
  auto mesh = pyramid;
  mesh.Indices = { 0, 1, 2, 4, 0, 2, 3, 4 };
  mesh.Starts = { 0, 4 };
  mesh.Types = { 10, 10 };
  mesh.CellValues.assign(2, pyramid.CellValues[0]);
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
                         "Missing pyramid image");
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
      "interop/anari/pyramid-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving pyramid image");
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
                         "Pyramid depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    if (std::isfinite(a.Depths[i]) && std::isfinite(b.Depths[i]))
      MaxDepthError = std::max(MaxDepthError, double(std::abs(a.Depths[i] - b.Depths[i])));
    for (int c = 0; c < 4; ++c)
      VISKORES_TEST_ASSERT(std::isfinite(a.Colors[i][c]) && std::isfinite(b.Colors[i][c]),
                           "Nonfinite pyramid color");
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  MaxColorError = std::max(MaxColorError, double(error));
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Pyramid color error ",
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
struct Config
{
  bool Trapezoid = false, Varying = false, ApexField = false, Reverse = false, Transparent = false;
  float CameraZ = 3.f, X = CameraX, Y = CameraY, Height = ViewHeight;
  float Near = .01f, Far = 100.f, Spacing = Step, UnitDistance = 1.f, RangeHigh = 1.f;
};
void Configure(Scene& scene, const Config& cfg)
{
  scene.camera(false, cfg.CameraZ, cfg.Near, cfg.Far);
  anari_cpp::setParameter(
    scene.Device, scene.Camera, "position", viskores::Vec3f_32(cfg.X, cfg.Y, cfg.CameraZ));
  anari_cpp::setParameter(scene.Device,
                          scene.Camera,
                          "direction",
                          viskores::Vec3f_32(0.f, 0.f, cfg.Reverse ? 1.f : -1.f));
  anari_cpp::setParameter(scene.Device, scene.Camera, "height", cfg.Height);
  anari_cpp::commitParameters(scene.Device, scene.Camera);
  if (cfg.Varying)
    SetRamp(scene);
  const float range[] = { 0.f, cfg.RangeHigh };
  anariSetParameter(scene.Device, scene.Volume, "valueRange", ANARI_FLOAT32_BOX1, range);
  anari_cpp::setParameter(scene.Device, scene.Volume, "viskores.sampleDistance", cfg.Spacing);
  anari_cpp::setParameter(scene.Device, scene.Volume, "unitDistance", cfg.UnitDistance);
  anari_cpp::setParameter(scene.Device, scene.Volume, "opacity", cfg.Transparent ? 0.f : .2f);
  anari_cpp::commitParameters(scene.Device, scene.Volume);
}
// Independent vertical-ray oracle. Square sections have half-width q=(1-z)/2.
// Trapezoidal sections instead have y in [-q,q], |x| <= .75q-.25y.
// Native base-corner field is q*r*s, rather than a piecewise tetrahedral field.
Image Analytic(const Image& actual, const Config& cfg)
{
  Image reference;
  reference.Colors.assign(Width * Height, viskores::Vec4f_32(0.f));
  reference.Depths.assign(Width * Height, viskores::Infinity32());
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const auto i = y * Width + x;
      const double dx = (2. * x / Width - 1.) * cfg.Height * double(Width) / Height / 2.;
      const double dy = (2. * y / Height - 1.) * cfg.Height / 2.;
      const double px = cfg.X + (cfg.Reverse ? -dx : dx), py = cfg.Y + dy;
      const double minQ = cfg.Trapezoid ? std::max(std::abs(py), (std::abs(px) + .25 * py) / .75)
                                        : std::max(std::abs(px), std::abs(py));
      const double top = 1. - 2. * minQ;
      const double entry =
        std::max(double(cfg.Near), cfg.Reverse ? -1. - cfg.CameraZ : cfg.CameraZ - top);
      const double exit =
        std::min(double(cfg.Far), cfg.Reverse ? top - cfg.CameraZ : cfg.CameraZ + 1.);
      const bool hit = minQ < 1. && exit > entry;
      VISKORES_TEST_ASSERT(
        std::isfinite(actual.Depths[i]) == hit, "Pyramid silhouette mismatch at ", i);
      if (!hit)
        continue;
      const double depth = std::sqrt(dx * dx + dy * dy + entry * entry);
      reference.Depths[i] = float(depth);
      MaxAnalyticDepthError = std::max(MaxAnalyticDepthError, std::abs(actual.Depths[i] - depth));
      VISKORES_TEST_ASSERT(
        std::abs(actual.Depths[i] - depth) < 3.e-5, "Pyramid entry depth mismatch at ", i);
      const double phase = entry / cfg.Spacing, exitPhase = exit / cfg.Spacing;
      bool ambiguous = (entry != cfg.Near && !cfg.Reverse && minQ != 0. &&
                        std::abs(phase - std::round(phase)) < 1.e-4) ||
        (cfg.Reverse && exit != cfg.Far && std::abs(exitPhase - std::round(exitPhase)) < 1.e-4);
      viskores::Vec4f_64 color(0.);
      for (int sample = int(std::ceil(phase)); sample * double(cfg.Spacing) < exit; ++sample)
      {
        viskores::Vec3f_64 rgb(.8, .25, .1);
        if (cfg.Varying)
        {
          const double z = cfg.CameraZ + (cfg.Reverse ? 1. : -1.) * sample * double(cfg.Spacing);
          const double q = .5 * (1. - z);
          double value = cfg.ApexField ? 1. - q : 0.;
          if (!cfg.ApexField && q > 0.)
          {
            const double v = .5 * (py / q + 1.);
            const double u = .5 * (px / (q * (cfg.Trapezoid ? 1. - .5 * v : 1.)) + 1.);
            value = q * u * v;
          }
          const double bin = 255. * value / cfg.RangeHigh;
          ambiguous = ambiguous || std::abs(bin - std::round(bin)) < 2.e-4;
          const double red = std::clamp(int(bin), 0, 255) / 255.;
          rgb = { red, 1. - red, .2 };
        }
        const double weight =
          (cfg.Transparent
             ? 0.
             : 1. - std::pow(1. - double(.2f), double(cfg.Spacing) / cfg.UnitDistance)) *
          (1. - color[3]);
        for (int c = 0; c < 3; ++c)
          color[c] += rgb[c] * weight;
        color[3] += weight;
      }
      reference.Colors[i] = viskores::Vec4f_32(color);
      if (ambiguous)
        continue;
      VISKORES_TEST_ASSERT(test_equal(actual.Colors[i], reference.Colors[i], 3.e-5f),
                           "Pyramid native interpolation/absorption mismatch at ",
                           i,
                           " expected ",
                           color,
                           " got ",
                           actual.Colors[i]);
      for (int c = 0; c < 4; ++c)
        MaxAnalyticColorError =
          std::max(MaxAnalyticColorError, std::abs(double(actual.Colors[i][c]) - color[c]));
      ++checked;
    }
  VISKORES_TEST_ASSERT(
    checked > 500, "Pyramid oracle must check many interior rays, got ", checked);
  std::cout << "Pyramid analytic: trapezoid=" << cfg.Trapezoid << " varying=" << cfg.Varying
            << " step=" << cfg.Spacing << " rays=" << checked << '\n';
  return reference;
}
void CheckCoordinates()
{
  namespace pyramid = viskores::rendering::internal::pyramid;
  for (bool trapezoid : { false, true })
    for (bool translated : { false, true })
    {
      auto mesh = Pyramid(-1.f, 1.f, trapezoid);
      mesh.Points[4] = { .25f, -.125f, translated ? -3.f : 1.f };
      const viskores::Vec3f_64 shift =
        translated ? viskores::Vec3f_64(1024., -512., 256.) : viskores::Vec3f_64(0.);
      viskores::Vec<viskores::Vec3f_64, 5> points;
      for (int v = 0; v < 5; ++v)
        points[v] = viskores::Vec3f_64(mesh.Points[v]) + shift;
      for (double q : { 1., .5, .001, 1.e-6, 1.e-9, 1.e-12, 0. })
        for (double u : { 0., .2, .5, .8, 1. })
          for (double v : { 0., .3, .5, .7, 1. })
          {
            const viskores::Vec3f_64 base(
              (2. * u - 1.) * (trapezoid ? 1. - .5 * v : 1.), 2. * v - 1., -1.);
            const auto world = shift + viskores::Vec3f_64(mesh.Points[4]) +
              q * (base - viskores::Vec3f_64(mesh.Points[4]));
            viskores::Vec3f_64 pc;
            double fraction;
            VISKORES_TEST_ASSERT(pyramid::Coordinates(points, world, pc, fraction),
                                 "Pyramid inverse failed near apex");
            VISKORES_TEST_ASSERT(std::abs(fraction - q) < 2.e-12,
                                 "Pyramid height fraction changed near apex");
            double value;
            const viskores::Vec<double, 4> baseValues(0., 0., 1., 0.);
            viskores::exec::CellInterpolate(baseValues, pc, viskores::CellShapeTagQuad{}, value);
            VISKORES_TEST_ASSERT(std::abs(fraction * value - q * u * v) < 2.e-12,
                                 "Near-apex values must retain the bilinear base contribution");
            if (q >= .001)
              VISKORES_TEST_ASSERT(test_equal(pc, viskores::Vec3f_64(u, v, 1. - q), 1.e-8),
                                   "Pyramid base coordinates changed");
            if (q == 0.)
              VISKORES_TEST_ASSERT(fraction == 0. && pc[2] == 1.,
                                   "Exact apex must have zero base fraction");
          }
    }
}
void CheckBasic(anari_cpp::Device device)
{
  for (bool trapezoid : { false, true })
    for (bool cell : { false, true })
    {
      Scene scene(device), reference(device);
      auto mesh = Pyramid(-1.f, 1.f, trapezoid);
      SetMesh(device, scene.Field, mesh, cell);
      SetMesh(device, reference.Field, Tetrahedra(mesh), cell);
      for (bool perspective : { false, true })
      {
        scene.camera(perspective);
        reference.camera(perspective);
        const auto actual = scene.render();
        Equal(reference.render(), actual);
        if (!perspective)
        {
          Config cfg;
          cfg.Trapezoid = trapezoid;
          Analytic(actual, cfg);
        }
        Save(std::string(trapezoid ? "trapezoid" : "square") + (cell ? "-cell" : "-vertex") +
               (perspective ? "-perspective" : "-orthographic"),
             actual);
      }
      // Vertex association wins when both arrays are present.
      SetMesh(device, scene.Field, mesh, false, true);
      Equal(reference.render(), scene.render());
      if (cell)
        continue;
      mesh.Values.assign(5, 0.f);
      mesh.Values[2] = 1.f;
      SetMesh(device, scene.Field, mesh);
      Config cfg;
      cfg.Trapezoid = trapezoid;
      cfg.Varying = true;
      Configure(scene, cfg);
      const auto actual = scene.render(), exact = Analytic(actual, cfg);
      Save(trapezoid ? "trapezoid-native-interpolation" : "square-native-interpolation", actual);
      Save(trapezoid ? "trapezoid-native-analytic" : "square-native-analytic", exact);
      auto reordered = mesh;
      std::reverse(reordered.Points.begin(), reordered.Points.end());
      std::reverse(reordered.Values.begin(), reordered.Values.end());
      for (auto& index : reordered.Indices)
        index = 4 - index;
      SetMesh(device, scene.Field, reordered);
      Equal(actual, scene.render());
      std::swap(reordered.Indices[1], reordered.Indices[3]);
      SetMesh(device, scene.Field, reordered);
      Equal(actual, scene.render());
      SetMesh(device, scene.Field, mesh);
      scene.camera(true);
      Save(trapezoid ? "trapezoid-native-perspective" : "square-native-perspective",
           scene.render());
      cfg.Near = 2.5f;
      cfg.Far = 3.5f;
      Configure(scene, cfg);
      const auto clipped = scene.render();
      Analytic(clipped, cfg);
      Save(trapezoid ? "trapezoid-clipped" : "square-clipped", clipped);
      cfg.Near = .01f;
      cfg.Far = 100.f;
      cfg.CameraZ = 0.f;
      Configure(scene, cfg);
      const auto inside = scene.render();
      Analytic(inside, cfg);
      Save(trapezoid ? "trapezoid-camera-inside" : "square-camera-inside", inside);
      cfg.Transparent = true;
      Configure(scene, cfg);
      const auto zero = scene.render();
      Analytic(zero, cfg);
      VISKORES_TEST_ASSERT(zero.Depths == inside.Depths,
                           "Zero opacity must preserve pyramid geometric depth");
      Save(trapezoid ? "trapezoid-zero-opacity" : "square-zero-opacity", zero);
      cfg.Transparent = false;
      cfg.Reverse = true;
      cfg.CameraZ = -3.f;
      Configure(scene, cfg);
      const auto reverse = scene.render();
      Analytic(reverse, cfg);
      Save(trapezoid ? "trapezoid-reverse" : "square-reverse", reverse);
    }
}
// Regression for a lattice-rounded perspective entry on the apex plane.
// The ray generator's tiny nonzero x/y direction moves its true geometric
// entry just past distance 3, while the established lattice rule still owns
// the sample at 3. The inverse must stay strict, but rendering must be finite.
void CheckRoundedPerspectiveEntry(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Pyramid();
  SetMesh(device, scene.Field, mesh);
  SetMesh(device, reference.Field, Tetrahedra(mesh));
  for (auto* item : { &scene, &reference })
  {
    item->camera(true, 4.f);
    anari_cpp::setParameter(device, item->Camera, "position", viskores::Vec3f_32(0.f, 0.f, 4.f));
    anari_cpp::setParameter(device, item->Camera, "height", 3.2f);
    anari_cpp::commitParameters(device, item->Camera);
  }
  const auto actual = scene.render();
  Equal(reference.render(), actual);
  const auto i = Height / 2 * Width + Width / 2;
  const float alpha = 1.f - std::pow(.8f, 2.f);
  VISKORES_TEST_ASSERT(test_equal(actual.Colors[i],
                                  viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha),
                                  3.e-5f) &&
                         std::abs(actual.Depths[i] - 3.f) < 3.e-5f,
                       "Rounded perspective entry must preserve its sample count and depth");
  viskores::Vec<viskores::Vec3f_64, 5> points;
  for (int v = 0; v < 5; ++v)
    points[v] = viskores::Vec3f_64(mesh.Points[v]);
  viskores::Vec3f_64 pc;
  double fraction;
  VISKORES_TEST_ASSERT(
    !viskores::rendering::internal::pyramid::Coordinates(
      points, viskores::Vec3f_64(3.e-7, 3.e-7, 1.), pc, fraction),
    "A point on the apex plane away from the apex must not acquire fake coordinates");
}

void CheckApex(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto mesh = Pyramid();
  mesh.Values.assign(5, 0.f);
  mesh.Values[4] = 1.f;
  SetMesh(device, scene.Field, mesh);
  SetMesh(device, reference.Field, Tetrahedra(mesh));
  SetRamp(scene);
  SetRamp(reference);
  for (bool perspective : { false, true })
  {
    scene.camera(perspective);
    reference.camera(perspective);
    Equal(reference.render(), scene.render());
  }
  Config cfg;
  cfg.X = 0.f;
  cfg.Y = 0.f;
  cfg.Varying = true;
  cfg.ApexField = true;
  cfg.Near = 2.f;
  cfg.Far = 2.1f;
  Configure(scene, cfg);
  const auto apex = scene.render();
  const auto i = Height / 2 * Width + Width / 2;
  const float alpha = 1.f - std::pow(.8f, Step);
  VISKORES_TEST_ASSERT(
    test_equal(apex.Colors[i], viskores::Vec4f_32(alpha, 0.f, .2f * alpha, alpha), 3.e-6f) &&
      std::abs(apex.Depths[i] - 2.f) < 3.e-6f,
    "First sample at the exact apex must use its vertex value");
  Save("exact-apex-first-sample", apex);
  // A high-contrast microscopic view tests the former near-apex snap region.
  // Scale unitDistance with spacing so interpolation errors remain measurable.
  mesh.Values.assign(5, 0.f);
  mesh.Values[2] = 1.f;
  SetMesh(device, scene.Field, mesh);
  cfg.ApexField = false;
  cfg.CameraZ = 1.001f;
  cfg.Near = .00001f;
  cfg.Far = .00147f;
  cfg.Height = .0004f;
  cfg.Spacing = .0001f;
  cfg.UnitDistance = .0001f;
  cfg.RangeHigh = .001f;
  Configure(scene, cfg);
  const auto near = scene.render(), exact = Analytic(near, cfg);
  Save("near-apex-native-interpolation", near, .001f, .0015f);
  Save("near-apex-native-analytic", exact, .001f, .0015f);
  Configure(scene, Config{});
  anari_cpp::setParameter(device, scene.Camera, "position", viskores::Vec3f_32(-2.f, 0.f, 1.f));
  anari_cpp::setParameter(device, scene.Camera, "direction", viskores::Vec3f_32(1.f, 0.f, 0.f));
  anari_cpp::commitParameters(device, scene.Camera);
  const auto tangent = scene.render();
  VISKORES_TEST_ASSERT(tangent.Depths[i] == viskores::Infinity32() && tangent.Colors[i][3] == 0.f,
                       "A ray touching only the apex must not create a positive-length interval");
  Save("apex-tangent", tangent);
}
void CheckBoundaries(anari_cpp::Device device)
{
  Scene joined(device), front(device), back(device);
  auto mesh = Pyramid();
  mesh.Points.push_back({ 0, 0, -3 });
  mesh.Indices = { 0, 1, 2, 3, 4, 0, 3, 2, 1, 5 };
  mesh.Starts = { 0, 5 };
  mesh.Types = { 14, 14 };
  mesh.Values.assign(6, .5f);
  mesh.CellValues = { 1.f, 0.f };
  auto upper = Pyramid(), lower = Pyramid(-1.f, -3.f);
  upper.CellValues = { 1.f };
  lower.CellValues = { 0.f };
  SetMesh(device, joined.Field, mesh, true);
  SetMesh(device, front.Field, upper, true);
  SetMesh(device, back.Field, lower, true);
  const viskores::Vec3f_32 colors[] = { { 0, 0, 1 }, { 0, 1, 0 }, { 1, 0, 0 } };
  for (auto volume : { joined.Volume, front.Volume, back.Volume })
  {
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::commitParameters(device, volume);
  }
  const anari_cpp::Volume objects[] = { back.Volume, front.Volume };
  anari_cpp::setParameterArray1D(device, front.World, "volume", objects, 2);
  anari_cpp::commitParameters(device, front.World);
  auto image = joined.render();
  Equal(front.render(), image);
  Save("shared-base", image);
  std::reverse(mesh.Points.begin(), mesh.Points.end());
  for (auto& v : mesh.Indices)
    v = 5 - v;
  std::rotate(mesh.Indices.begin(), mesh.Indices.begin() + 5, mesh.Indices.end());
  std::reverse(mesh.CellValues.begin(), mesh.CellValues.end());
  SetMesh(device, joined.Field, mesh, true);
  Equal(image, joined.render());
  // Six pyramids partition a cube, sharing side triangles, edges, and the apex.
  mesh.Points = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 }, { -1, -1, 1 },
                  { 1, -1, 1 },   { 1, 1, 1 },   { -1, 1, 1 }, { 0, 0, 0 } };
  mesh.Indices.clear();
  mesh.Starts.clear();
  mesh.Types.assign(6, 14);
  mesh.Values.assign(9, .5f);
  const unsigned int faces[6][4] = { { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 },
                                     { 0, 4, 7, 3 }, { 0, 3, 2, 1 }, { 4, 5, 6, 7 } };
  for (int f = 0; f < 6; ++f)
  {
    mesh.Starts.push_back(unsigned(mesh.Indices.size()));
    for (int v = 0; v < 4; ++v)
      mesh.Indices.push_back(faces[f][v]);
    mesh.Indices.push_back(8);
  }
  mesh.CellValues = { .5f, .5f, 1.f, .5f, 0.f, .5f }; // +y red, -z blue, other faces green.
  SetMesh(device, joined.Field, mesh, true);
  joined.camera(false);
  anari_cpp::setParameter(device, joined.Camera, "position", viskores::Vec3f_32(0.f, 3.f, 3.f));
  anari_cpp::setParameter(device, joined.Camera, "direction", viskores::Vec3f_32(0.f, -1.f, -1.f));
  anari_cpp::commitParameters(device, joined.Camera);
  image = joined.render();
  Save("shared-side-and-apex", image);
  const auto center = Height / 2 * Width + Width / 2;
  viskores::Vec4f_64 expected(0.);
  const double entry = 2. * std::sqrt(2.), middle = 3. * std::sqrt(2.), exit = 4. * std::sqrt(2.);
  for (int sample = int(std::ceil(entry / Step)); sample * Step < exit; ++sample)
  {
    const double a = (1. - std::pow(.8, Step)) * (1. - expected[3]);
    expected +=
      sample * Step < middle ? viskores::Vec4f_64(a, 0., 0., a) : viskores::Vec4f_64(0., 0., a, a);
  }
  VISKORES_TEST_ASSERT(test_equal(image.Colors[center], viskores::Vec4f_32(expected), 3.e-5f) &&
                         std::abs(image.Depths[center] - entry) < 3.e-5,
                       "Canonical shared-side/apex ownership mismatch");
  anari_cpp::setParameter(device, joined.Camera, "position", viskores::Vec3f_32(0.f));
  anari_cpp::setParameter(device, joined.Camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::commitParameters(device, joined.Camera);
  image = joined.render();
  Save("clipped-shared-apex", image);
  const float a = 1.f - std::pow(.8f, 7.f * Step);
  VISKORES_TEST_ASSERT(
    test_equal(image.Colors[center], viskores::Vec4f_32(0.f, 0.f, a, a), 3.e-5f) &&
      std::abs(image.Depths[center] - .01f) < 3.e-5,
    "Clipped shared apex must select the forward cell");
}
void CheckInvalidAndUpdates(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  auto valid = Pyramid();
  SetMesh(device, scene.Field, valid);
  const auto baseline = scene.render();
  auto invalid = [&](const Mesh& bad)
  {
    SetMesh(device, scene.Field, bad);
    bool ok = true;
    anari_cpp::getProperty(device, scene.Field, "valid", ok);
    VISKORES_TEST_ASSERT(!ok, "Invalid/unsupported pyramid must reject");
    const auto image = scene.render();
    for (std::size_t i = 0; i < image.Depths.size(); ++i)
      VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() && image.Colors[i][3] == 0.f,
                           "Invalid pyramid left stale frame data");
    SetMesh(device, scene.Field, valid);
    Equal(baseline, scene.render());
  };
  auto bad = valid;
  bad.Points[2][2] += .25f;
  invalid(bad);
  bad = valid;
  bad.Points[2] = { 0.f, -.5f, -1.f };
  invalid(bad);
  bad = valid;
  std::swap(bad.Indices[1], bad.Indices[2]);
  invalid(bad);
  bad = valid;
  bad.Points[4] = { 0.f, 0.f, -1.f };
  invalid(bad);
  bad = valid;
  bad.Points[4] = bad.Points[0];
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
  auto positions = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 5);
  auto* p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  std::copy(valid.Points.begin(), valid.Points.end(), p);
  anari_cpp::unmap(device, positions);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", positions);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(baseline, scene.render());
  p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  for (int i = 0; i < 5; ++i)
    p[i][0] += .25f;
  anari_cpp::unmap(device, positions);
  for (auto& pnt : valid.Points)
    pnt[0] += .25f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  Save("coordinate-update", scene.render());
  anari_cpp::release(device, positions);
  auto values = anari_cpp::newArray1D(device, ANARI_FLOAT32, 5);
  auto* v = anari_cpp::map<float>(device, values);
  std::fill(v, v + 5, 0.f);
  anari_cpp::unmap(device, values);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", values);
  anari_cpp::commitParameters(device, scene.Field);
  SetRamp(scene);
  SetRamp(reference);
  scene.render();
  v = anari_cpp::map<float>(device, values);
  v[2] = 1.f;
  anari_cpp::unmap(device, values);
  valid.Values.assign(5, 0.f);
  valid.Values[2] = 1.f;
  SetMesh(device, reference.Field, valid);
  Equal(reference.render(), scene.render());
  Save("scalar-update", scene.render());
  anari_cpp::release(device, values);
  SetMesh(device, scene.Field, Tetrahedra(Pyramid()));
  SetMesh(device, reference.Field, Tetrahedra(Pyramid()));
  Equal(reference.render(), scene.render());
  SetMesh(device, scene.Field, Pyramid());
  SetMesh(device, reference.Field, Pyramid());
  Equal(reference.render(), scene.render());
}
void CheckTransforms(anari_cpp::Device device)
{
  Scene instanced(device), baked(device);
  auto mesh = Pyramid(-1.f, 1.f, true);
  mesh.Values.assign(5, 0.f);
  mesh.Values[2] = 1.f;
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
  auto mesh = Pyramid();
  mesh.Values.assign(5, .8f);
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
    auto data = anari_cpp::newArray1D(device, type, 5);
    void* raw = anariMapArray(device, data);
    for (int i = 0; i < 5; ++i)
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
  auto data = anari_cpp::newArray1D(device, ANARI_FLOAT32, 5);
  auto* value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 5, .8f);
  anari_cpp::unmap(device, data);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(expected, scene.render());
  value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 5, .1f);
  anari_cpp::unmap(device, data);
  mesh.Values.assign(5, .1f);
  SetMesh(device, reference.Field, mesh);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, data);
}

void CheckOpaque(anari_cpp::Device device)
{
  Scene scene(device);
  SetMesh(device, scene.Field, Pyramid());
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  const viskores::Vec3f_32 points[] = {
    { -10, -10, .25f }, { 10, -10, .25f }, { 10, 10, .25f }, { -10, 10, .25f }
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
  Save("opaque-clipping", mixed);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto base = scene.render();
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const double px = CameraX + (2. * x / Width - 1.) * ViewHeight * double(Width) / Height / 2.;
      const double py = CameraY + (2. * y / Height - 1.) * ViewHeight / 2.;
      const double q = std::max(std::abs(px), std::abs(py));
      if (q >= .35)
        continue;
      const double entry = 2. + 2. * q;
      const int count = 22 - int(std::ceil(entry / Step));
      const float alpha = 1.f - std::pow(.8f, count * Step);
      const auto i = y * Width + x;
      const auto expected = viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha) +
        base.Colors[i] * (1.f - alpha);
      VISKORES_TEST_ASSERT(test_equal(mixed.Colors[i], expected, 3.e-5f) &&
                             mixed.Depths[i] == base.Depths[i],
                           "Pyramid integration must clip to the opaque hit");
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 100, "Opaque clipping must exercise many pyramid rays");
}
void RunTests()
{
  requireViskoresTestDevice();
  CheckCoordinates();
  auto device = loadANARIDevice();
  CheckBasic(device);
  CheckApex(device);
  CheckRoundedPerspectiveEntry(device);
  CheckBoundaries(device);
  CheckInvalidAndUpdates(device);
  CheckTransforms(device);
  CheckScalarFormats(device);
  CheckOpaque(device);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/pyramid-volume/metrics.txt");
  std::ofstream metrics(path);
  metrics << "maxRGBA " << MaxColorError << "\nmaxDepth " << MaxDepthError << "\nmaxAnalyticRGBA "
          << MaxAnalyticColorError << "\nmaxAnalyticDepth " << MaxAnalyticDepthError << '\n';
  VISKORES_TEST_ASSERT(bool(metrics), "Could not save pyramid metrics");
  std::cout << "Pyramid RGBA=" << MaxColorError << " depth=" << MaxDepthError
            << " analytic RGBA=" << MaxAnalyticColorError << " depth=" << MaxAnalyticDepthError
            << '\n';
  anari_cpp::release(device, device);
}
}
int UnitTestANARIPyramidVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
