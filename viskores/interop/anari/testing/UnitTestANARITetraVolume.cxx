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
#include <iostream>
#include <limits>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
constexpr unsigned int Width = 96, Height = 72;
constexpr float Step = .125f, CameraX = .23f, CameraY = .27f, ViewHeight = 2.4f;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};
struct Mesh
{
  std::vector<viskores::Vec3f_32> Points{ { 0.f, 0.f, 0.f },
                                          { 1.f, 0.f, 0.f },
                                          { 0.f, 1.f, 0.f },
                                          { 0.f, 0.f, 1.f } };
  std::vector<viskores::UInt32> Indices{ 0, 1, 2, 3 }, Starts{ 0 };
  std::vector<viskores::UInt8> Types{ 10 };
  std::vector<float> Values{ .5f, .5f, .5f, .5f }, CellValues{ .5f };
};
Mesh Cube(float lower = -1.f, float upper = 1.f)
{
  Mesh mesh;
  mesh.Points.clear();
  for (int z = 0; z < 2; ++z)
    for (int y = 0; y < 2; ++y)
      for (int x = 0; x < 2; ++x)
        mesh.Points.emplace_back(x ? 1.f : -1.f, y ? 1.f : -1.f, z ? upper : lower);
  mesh.Indices = { 0, 1, 3, 7, 0, 3, 2, 7, 0, 2, 6, 7, 0, 6, 4, 7, 0, 4, 5, 7, 0, 5, 1, 7 };
  mesh.Starts = { 0, 4, 8, 12, 16, 20 };
  mesh.Types.assign(6, 10);
  mesh.Values.assign(8, .5f);
  mesh.CellValues.assign(6, .5f);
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
  Scene(anari_cpp::Device device, bool structured = false)
    : Device(device)
  {
    Field = anari_cpp::newObject<anari_cpp::SpatialField>(
      device, structured ? "structuredRegular" : "unstructured");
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
                         "Missing tetrahedral image");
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
      "interop/anari/tetra-volume/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, bytes, Width, Height) == 0,
                         "Failed saving tetrahedral image");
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
                         "Tetrahedral depth mismatch at ",
                         i,
                         " expected ",
                         a.Depths[i],
                         " got ",
                         b.Depths[i]);
    for (int c = 0; c < 4; ++c)
      if (std::abs(a.Colors[i][c] - b.Colors[i][c]) > error)
      {
        error = std::abs(a.Colors[i][c] - b.Colors[i][c]);
        worst = i;
      }
  }
  VISKORES_TEST_ASSERT(error < tolerance,
                       "Tetrahedral color error ",
                       error,
                       " at pixel ",
                       worst,
                       " expected ",
                       a.Colors[worst],
                       " got ",
                       b.Colors[worst]);
}
void Analytic(const Image& image,
              float cameraZ = 3.f,
              float nearPlane = .01f,
              float farPlane = 100.f,
              bool transparent = false)
{
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const float dx = (2.f * x / Width - 1.f) * ViewHeight * float(Width) / Height / 2.f;
      const float dy = (2.f * y / Height - 1.f) * ViewHeight / 2.f;
      const float px = CameraX + dx, py = CameraY + dy;
      // Avoid tangent faces: the oracle is about actual positive-length intervals.
      if (px < 1.e-4f || py < 1.e-4f || px + py > 1.f - 1.e-4f)
        continue;
      const float entry = std::max(nearPlane, cameraZ - (1.f - px - py));
      const float exit = std::min(farPlane, cameraZ);
      if (exit - entry < 1.e-4f)
        continue;
      // Intersections within float roundoff of a sample plane are canonicalized
      // by the tracer. Keep the analytic count away from that ambiguity, while
      // retaining the exactly known center ray and exact near-plane clips.
      const float phase = entry / Step;
      if (entry != nearPlane && std::abs(phase - std::round(phase)) < 1.e-4f &&
          (x != Width / 2 || y != Height / 2))
        continue;
      const auto i = y * Width + x;
      const float expectedDepth = std::sqrt(dx * dx + dy * dy + entry * entry);
      const int count = std::max(0, int(std::ceil(exit / Step)) - int(std::ceil(entry / Step)));
      const float alpha = transparent ? 0.f : 1.f - std::pow(.8f, count * Step);
      VISKORES_TEST_ASSERT(std::isfinite(image.Depths[i]) &&
                             std::abs(image.Depths[i] - expectedDepth) < 2.e-5f,
                           "Wrong tetrahedral entry depth at ",
                           i,
                           " expected ",
                           expectedDepth,
                           " got ",
                           image.Depths[i]);
      VISKORES_TEST_ASSERT(
        test_equal(image.Colors[i],
                   viskores::Vec4f_32(.8f * alpha, .25f * alpha, .1f * alpha, alpha),
                   3.e-5f),
        "Wrong tetrahedral absorption at ",
        i,
        " expected alpha ",
        alpha,
        " got ",
        image.Colors[i][3]);
      ++checked;
    }
  VISKORES_TEST_ASSERT(checked > 20, "Analytic scene must exercise many interior rays");
  std::cout << "Analytic tetrahedron: " << checked << " interior rays checked\n";
}
void Structured(Scene& scene)
{
  auto data = anari_cpp::newArray3D(scene.Device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(scene.Device, data);
  std::fill(values, values + 8, .5f);
  anari_cpp::unmap(scene.Device, data);
  anari_cpp::setAndReleaseParameter(scene.Device, scene.Field, "data", data);
  anari_cpp::setParameter(scene.Device, scene.Field, "origin", viskores::Vec3f_32(-1.f));
  anari_cpp::setParameter(scene.Device, scene.Field, "spacing", viskores::Vec3f_32(2.f));
  anari_cpp::commitParameters(scene.Device, scene.Field);
}
void CheckInvalidAndUpdates(anari_cpp::Device device)
{
  Scene scene(device);
  const Mesh valid;
  SetMesh(device, scene.Field, valid);
  const auto baseline = scene.render();
  auto expectInvalid = [&](const Mesh& mesh)
  {
    SetMesh(device, scene.Field, mesh);
    const auto image = scene.render();
    bool ok = true;
    anari_cpp::getProperty(device, scene.Field, "valid", ok);
    VISKORES_TEST_ASSERT(!ok, "Malformed tetrahedral field must be invalid");
    for (std::size_t i = 0; i < image.Depths.size(); ++i)
      VISKORES_TEST_ASSERT(image.Depths[i] == viskores::Infinity32() && image.Colors[i][3] == 0.f,
                           "Invalid field must not retain a stale image");
    SetMesh(device, scene.Field, valid);
    Equal(baseline, scene.render());
  };
  auto bad = valid;
  bad.Indices[0] = 99;
  expectInvalid(bad);
  bad = valid;
  bad.Starts[0] = 2;
  expectInvalid(bad);
  bad = valid;
  bad.Types[0] = 12;
  expectInvalid(bad);
  bad = valid;
  bad.Values.pop_back();
  expectInvalid(bad);
  bad = valid;
  bad.Points[3] = bad.Points[0];
  expectInvalid(bad);
  bad = valid;
  bad.Points[0][0] = std::numeric_limits<float>::quiet_NaN();
  expectInvalid(bad);
  bad = valid;
  bad.Values[0] = std::numeric_limits<float>::infinity();
  expectInvalid(bad);
  anari_cpp::unsetParameter(device, scene.Field, "index");
  anari_cpp::commitParameters(device, scene.Field);
  scene.render();
  bool ok = true;
  anari_cpp::getProperty(device, scene.Field, "valid", ok);
  VISKORES_TEST_ASSERT(!ok, "Missing topology must be rejected");
  SetMesh(device, scene.Field, valid);
  Equal(baseline, scene.render());
  // Exercise live coordinate-array unmap notifications, without recommitting
  // the field, volume, world or frame. The dataset and acceleration structure
  // must be rebuilt and world-space entry depths must change accordingly.
  auto positions = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 4);
  auto* p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  std::copy(valid.Points.begin(), valid.Points.end(), p);
  anari_cpp::unmap(device, positions);
  anari_cpp::setParameter(device, scene.Field, "vertex.position", positions);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(baseline, scene.render());
  p = anari_cpp::map<viskores::Vec3f_32>(device, positions);
  for (int i = 0; i < 4; ++i)
    p[i][0] += .2f;
  anari_cpp::unmap(device, positions);
  const auto updated = scene.render();
  Scene reference(device);
  auto shifted = valid;
  for (auto& point : shifted.Points)
    point[0] += .2f;
  SetMesh(device, reference.Field, shifted);
  Equal(reference.render(), updated);
  anari_cpp::release(device, positions);
  // A topology update invalidates the old mesh and recovers on replacement.
  SetMesh(device, scene.Field, Cube());
  scene.render();
  SetMesh(device, scene.Field, valid);
  Equal(baseline, scene.render());
}

void CheckScalarFormats(anari_cpp::Device device)
{
  Scene scene(device), reference(device);
  Mesh mesh;
  mesh.Values.assign(4, .8f);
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
    auto data = anari_cpp::newArray1D(device, type, 4);
    void* raw = anariMapArray(device, data);
    for (int i = 0; i < 4; ++i)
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
  auto data = anari_cpp::newArray1D(device, ANARI_FLOAT32, 4);
  auto* value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 4, .8f);
  anari_cpp::unmap(device, data);
  anari_cpp::setParameter(device, scene.Field, "vertex.data", data);
  anari_cpp::commitParameters(device, scene.Field);
  Equal(expected, scene.render());
  value = anari_cpp::map<float>(device, data);
  std::fill(value, value + 4, .1f);
  anari_cpp::unmap(device, data);
  mesh.Values.assign(4, .1f);
  SetMesh(device, reference.Field, mesh);
  Equal(reference.render(), scene.render());
  anari_cpp::release(device, data);
}

void CheckDisconnected(anari_cpp::Device device)
{
  Scene merged(device), front(device), back(device), middle(device);
  auto a = Cube(.5f, 1.f), b = Cube(-1.f, -.5f), c = Cube(-.25f, .25f);
  a.Values.assign(8, 1.f);
  b.Values.assign(8, 0.f);
  c.Values.assign(8, .5f);
  Mesh both = a;
  both.Points.insert(both.Points.end(), b.Points.begin(), b.Points.end());
  both.Values.insert(both.Values.end(), b.Values.begin(), b.Values.end());
  for (auto index : b.Indices)
    both.Indices.push_back(index + 8);
  for (auto start : b.Starts)
    both.Starts.push_back(start + 24);
  both.Types.insert(both.Types.end(), b.Types.begin(), b.Types.end());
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
  SetMesh(device, scene.Field, Mesh{});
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
  Save("tetra-opaque-clipping", mixed);
  anari_cpp::setParameter(device, scene.Volume, "opacity", 0.f);
  anari_cpp::commitParameters(device, scene.Volume);
  const auto base = scene.render();
  std::size_t checked = 0;
  for (unsigned y = 0; y < Height; ++y)
    for (unsigned x = 0; x < Width; ++x)
    {
      const float px = CameraX + (2.f * x / Width - 1.f) * ViewHeight * float(Width) / Height / 2.f;
      const float py = CameraY + (2.f * y / Height - 1.f) * ViewHeight / 2.f;
      if (px < .001f || py < .001f || px + py > .74f)
        continue;
      const float entry = 3.f - (1.f - px - py);
      if (std::abs(entry / Step - std::round(entry / Step)) < 1.e-4f)
        continue;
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
  auto device = loadANARIDevice();
  {
    Scene tetra(device);
    SetMesh(device, tetra.Field, Mesh{});
    const auto constant = tetra.render();
    Analytic(constant);
    Save("tetra-orthographic", constant);
    anari_cpp::setParameter(device, tetra.Volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, tetra.Volume);
    Analytic(tetra.render(), 3.f, .01f, 100.f, true);
    anari_cpp::setParameter(device, tetra.Volume, "opacity", .2f);
    anari_cpp::commitParameters(device, tetra.Volume);
    tetra.camera(false, 3.f, 2.75f, 2.9f);
    const auto clipped = tetra.render();
    Analytic(clipped, 3.f, 2.75f, 2.9f);
    Save("tetra-clipped", clipped);
    tetra.camera(false, .2f);
    const auto inside = tetra.render();
    Analytic(inside, .2f);
    Save("tetra-inside", inside);
    tetra.camera(true);
    Save("tetra-perspective", tetra.render());
    tetra.camera(false);
    Mesh varying;
    varying.Values = { .05f, .9f, .35f, 1.f };
    SetMesh(device, tetra.Field, varying);
    const viskores::Vec3f_32 colors[] = { { .1f, .1f, 1.f }, { .1f, 1.f, .1f }, { 1.f, .1f, .1f } };
    anari_cpp::setParameterArray1D(device, tetra.Volume, "color", colors, 3);
    anari_cpp::commitParameters(device, tetra.Volume);
    const auto gradient = tetra.render();
    Save("tetra-varying", gradient);
    varying.Values.assign(4, .8f);
    varying.CellValues = { .1f };
    SetMesh(device, tetra.Field, varying, false, true);
    const auto priority = tetra.render();
    SetMesh(device, tetra.Field, varying);
    std::cout << "Vertex precedence comparison\n";
    Equal(priority, tetra.render());
    SetMesh(device, tetra.Field, varying, true);
    const auto cell = tetra.render();
    Save("tetra-cell", cell);
    bool different = false;
    for (std::size_t i = 0; i < cell.Colors.size(); ++i)
      different = different || !test_equal(cell.Colors[i], priority.Colors[i], .01f);
    VISKORES_TEST_ASSERT(different,
                         "Vertex data must take precedence and cell data must affect color");
  }
  {
    Scene tetra(device), regular(device, true);
    SetMesh(device, tetra.Field, Cube());
    Structured(regular);
    for (bool perspective : { false, true })
    {
      tetra.camera(perspective);
      regular.camera(perspective);
      const auto actual = tetra.render(), expected = regular.render();
      std::cout << "Cube comparison perspective=" << perspective << '\n';
      Equal(expected, actual);
      Save(perspective ? "cube-perspective-tetra" : "cube-orthographic-tetra", actual);
      Save(perspective ? "cube-perspective-structured" : "cube-orthographic-structured", expected);
    }
  }
  {
    Scene tetra(device), regular(device, true);
    auto mesh = Cube();
    for (std::size_t i = 0; i < mesh.Values.size(); ++i)
      mesh.Values[i] = .47f + .17f * mesh.Points[i][2];
    SetMesh(device, tetra.Field, mesh);
    Structured(regular);
    auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
    auto* values = anari_cpp::map<float>(device, data);
    std::copy(mesh.Values.begin(), mesh.Values.end(), values);
    anari_cpp::unmap(device, data);
    anari_cpp::setAndReleaseParameter(device, regular.Field, "data", data);
    anari_cpp::commitParameters(device, regular.Field);
    const viskores::Vec3f_32 colors[] = { { .1f, .1f, 1.f }, { .1f, 1.f, .1f }, { 1.f, .1f, .1f } };
    for (auto volume : { tetra.Volume, regular.Volume })
    {
      anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
      anari_cpp::setParameter(device, volume, "valueRange", viskores::Vec2f_32(-.13f, 1.17f));
      anari_cpp::commitParameters(device, volume);
    }
    for (bool perspective : { false, true })
    {
      tetra.camera(perspective);
      regular.camera(perspective);
      const auto actual = tetra.render(), reference = regular.render();
      Equal(reference, actual);
      Save(perspective ? "varying-cube-perspective-tetra" : "varying-cube-orthographic-tetra",
           actual);
      Save(perspective ? "varying-cube-perspective-structured"
                       : "varying-cube-orthographic-structured",
           reference);
    }
    for (auto* scene : { &tetra, &regular })
    {
      auto group = anari_cpp::newObject<anari_cpp::Group>(device);
      anari_cpp::setParameterArray1D(device, group, "volume", &scene->Volume, 1);
      anari_cpp::commitParameters(device, group);
      auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
      anari_cpp::setAndReleaseParameter(device, instance, "group", group);
      const float matrix[] = { .75f, 0.f, 0.f, 0.f, 0.f,  1.1f, 0.f, 0.f,
                               0.f,  0.f, .6f, 0.f, .15f, -.1f, .1f, 1.f };
      anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, matrix);
      anari_cpp::commitParameters(device, instance);
      anari_cpp::unsetParameter(device, scene->World, "volume");
      anari_cpp::setParameterArray1D(device, scene->World, "instance", &instance, 1);
      anari_cpp::commitParameters(device, scene->World);
      anari_cpp::release(device, instance);
    }
    const auto actual = tetra.render(), reference = regular.render();
    Equal(reference, actual);
    Save("transformed-cube-tetra", actual);
    Save("transformed-cube-structured", reference);
  }
  CheckInvalidAndUpdates(device);
  CheckScalarFormats(device);
  CheckDisconnected(device);
  CheckOpaque(device);
  anari_cpp::release(device, device);
}
}
int UnitTestANARITetraVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
