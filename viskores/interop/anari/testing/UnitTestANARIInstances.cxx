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
#include <vector>
#include <viskores/Matrix.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
using Matrix = viskores::Matrix<float, 4, 4>;
constexpr unsigned int Width = 192, Height = 144;
constexpr float CameraZ = 4.5f, CameraHeight = 3.2f;
struct Image
{
  std::vector<viskores::Vec4f_32> Color;
  std::vector<float> Depth;
};

viskores::Vec3f_32 Point(const Matrix& matrix, const viskores::Vec3f_32& p)
{
  const auto q = viskores::MatrixMultiply(matrix, viskores::Vec4f_32(p[0], p[1], p[2], 1.f));
  return { q[0], q[1], q[2] };
}

void SetTransform(anari_cpp::Device device, anari_cpp::Instance instance, const Matrix& matrix)
{
  float columnMajor[16];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      columnMajor[4 * c + r] = matrix(r, c);
  anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, columnMajor);
  anari_cpp::commitParameters(device, instance);
}

anari_cpp::Surface MakeSurface(anari_cpp::Device device, const char* type, const Matrix& matrix)
{
  const viskores::Vec3f_32 positions[] = { { -.63f, -.47f, -.1105f },
                                           { .58f, -.47f, .192f },
                                           { .58f, .61f, .084f },
                                           { -.63f, .61f, -.2185f } };
  viskores::Vec3f_32 points[4];
  for (int i = 0; i < 4; ++i)
    points[i] = Point(matrix, positions[i]);
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, type);
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", points, 4);
  if (std::string(type) == "cylinder")
  {
    const viskores::Vec3f_32 endpoints[] = { Point(matrix, { 0.f, -.375f, 0.f }),
                                             Point(matrix, { 0.f, .375f, 0.f }) };
    anari_cpp::setParameterArray1D(device, geometry, "vertex.position", endpoints, 2);
    const viskores::Vec2ui_32 indices(0, 1);
    anari_cpp::setParameterArray1D(device, geometry, "primitive.index", &indices, 1);
    // Baked cylinder references below use similarity transforms only.
    const float scale =
      viskores::Magnitude(viskores::Vec3f_32(matrix(0, 0), matrix(1, 0), matrix(2, 0)));
    anari_cpp::setParameter(device, geometry, "radius", .125f * scale);
    anari_cpp::setParameter(device, geometry, "caps", "both");
  }
  else if (std::string(type) == "triangle")
  {
    const viskores::Vec3ui_32 indices(0, 1, 2);
    anari_cpp::setParameterArray1D(device, geometry, "primitive.index", &indices, 1);
  }
  else
  {
    const viskores::Vec<viskores::UInt32, 4> indices(0, 1, 2, 3);
    anari_cpp::setParameterArray1D(device, geometry, "primitive.index", &indices, 1);
  }
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.25f, .65f, .95f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  return surface;
}

anari_cpp::Instance MakeInstance(anari_cpp::Device device, anari_cpp::Group group, const Matrix& m)
{
  auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
  anari_cpp::setParameter(device, instance, "group", group);
  SetTransform(device, instance, m);
  return instance;
}

Image Render(anari_cpp::Device device, anari_cpp::Frame frame)
{
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  VISKORES_TEST_ASSERT(color.data && depth.data && color.width == Width && color.height == Height,
                       "Missing instance frame channels");
  Image result{ { color.data, color.data + Width * Height },
                { depth.data, depth.data + Width * Height } };
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  return result;
}

void Save(const std::string& name, const Image& image)
{
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> pixels(Width * Height * 4);
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const auto i = y * Width + x, out = ((Height - 1 - y) * Width + x) * 4;
        auto color = image.Color[i];
        if (depth)
        {
          const auto t = viskores::Clamp((image.Depth[i] - 2.f) / 4.f, 0.f, 1.f);
          color = std::isfinite(image.Depth[i]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                                : viskores::Vec4f_32(.04f, .05f, .07f, 1.f);
        }
        else
          color += viskores::Vec4f_32(.12f, .14f, .18f, 0.f) * (1.f - color[3]);
        for (int c = 0; c < 3; ++c)
          pixels[out + c] =
            static_cast<unsigned char>(255.f * viskores::Clamp(color[c], 0.f, 1.f) + .5f);
        pixels[out + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/instances/" + name + (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, pixels, Width, Height) == 0,
                         "Cannot save instance image");
  }
}

void Compare(const Image& expected, const Image& actual, float depthTolerance = 2.e-5f)
{
  std::size_t hits = 0;
  double error = 0.;
  for (std::size_t i = 0; i < actual.Color.size(); ++i)
  {
    VISKORES_TEST_ASSERT(std::isfinite(expected.Depth[i]) == std::isfinite(actual.Depth[i]),
                         "Instance hit mask differs from baked geometry at pixel ",
                         i);
    if (std::isfinite(expected.Depth[i]))
    {
      ++hits;
      VISKORES_TEST_ASSERT(test_equal(expected.Depth[i], actual.Depth[i], depthTolerance),
                           "Instance world depth differs at pixel ",
                           i,
                           ": expected ",
                           expected.Depth[i],
                           ", actual ",
                           actual.Depth[i]);
    }
    for (int c = 0; c < 4; ++c)
      error += std::abs(expected.Color[i][c] - actual.Color[i][c]);
  }
  const auto mae = error / (actual.Color.size() * 4);
  VISKORES_TEST_ASSERT(
    hits > 30 && mae < 2.e-5, "Instance shading differs from baked geometry: MAE=", mae);
  std::cout << "Instance image: " << hits << " hits, RGBA MAE=" << mae << '\n';
}

Matrix Transform(float x, float angle, float sx = 1.f, float sy = 1.f, float sz = 1.f)
{
  auto m = viskores::MatrixIdentity<float, 4>();
  m(0, 0) = std::cos(angle) * sx;
  m(0, 1) = -std::sin(angle) * sy;
  m(1, 0) = std::sin(angle) * sx;
  m(1, 1) = std::cos(angle) * sy;
  m(2, 2) = sz;
  m(0, 3) = x;
  m(2, 3) = .3f;
  return m;
}

void CheckSurfaces(anari_cpp::Device device,
                   anari_cpp::Frame frame,
                   anari_cpp::World world,
                   const std::string& projection)
{
  const auto identity = viskores::MatrixIdentity<float, 4>();
  for (const char* type : { "triangle", "quad" })
  {
    auto surface = MakeSurface(device, type, identity);
    auto group = anari_cpp::newObject<anari_cpp::Group>(device);
    anari_cpp::setParameterArray1D(device, group, "surface", &surface, 1);
    anari_cpp::commitParameters(device, group);
    auto instance = MakeInstance(device, group, identity);
    auto shear = Transform(-.2f, .25f);
    shear(0, 2) = .6f;
    shear(1, 2) = -.3f;
    auto rotation3D = viskores::MatrixIdentity<float, 4>();
    rotation3D(0, 0) = std::cos(.8f);
    rotation3D(0, 2) = std::sin(.8f);
    rotation3D(2, 0) = -std::sin(.8f);
    rotation3D(2, 2) = std::cos(.8f);
    rotation3D = viskores::MatrixMultiply(rotation3D, Transform(0.f, .4f));
    const Matrix transforms[] = { identity,
                                  Transform(.7f, 0.f),
                                  Transform(0.f, .65f),
                                  Transform(-.2f, -.4f, 1.5f, .6f, 2.f),
                                  Transform(.2f, .25f, -1.f, 1.1f, .8f),
                                  shear,
                                  Transform(-.1f, .3f, .35f, 1.f, 2.5f),
                                  rotation3D };
    const char* names[] = { "identity",   "translation", "rotation",       "scaling",
                            "reflection", "shear",       "normal-scaling", "rotation-3d" };
    for (int i = 0; i < 8; ++i)
    {
      // Reuse the same local geometry/group throughout the transform sequence.
      SetTransform(device, instance, transforms[i]);
      anari_cpp::unsetParameter(device, world, "surface");
      anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
      anari_cpp::commitParameters(device, world);
      const auto actual = Render(device, frame);
      if (i == 6)
      {
        bool shaded = false;
        for (std::size_t p = 0; p < actual.Color.size(); ++p)
          shaded = shaded || (std::isfinite(actual.Depth[p]) && actual.Color[p][2] < .9f);
        VISKORES_TEST_ASSERT(shaded, "Normal-transform fixture must exercise unsaturated lighting");
      }
      Save(projection + "-" + type + "-" + names[i], actual);
      auto reference = MakeSurface(device, type, transforms[i]);
      anari_cpp::unsetParameter(device, world, "instance");
      anari_cpp::setParameterArray1D(device, world, "surface", &reference, 1);
      anari_cpp::commitParameters(device, world);
      Compare(Render(device, frame), actual);
      anari_cpp::release(device, reference);
    }

    anari_cpp::unsetParameter(device, world, "surface");
    anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
    SetTransform(device, instance, identity);
    anari_cpp::commitParameters(device, world);
    Render(device, frame);
    const auto updatedTransform = Transform(-.8f, -.45f, .7f, 1.1f, 1.4f);
    SetTransform(device, instance, updatedTransform);
    const auto updated = Render(device, frame); // No group/world/frame commit.
    Save(projection + "-" + type + "-updated", updated);
    auto updatedMesh = MakeSurface(device, type, updatedTransform);
    anari_cpp::unsetParameter(device, world, "instance");
    anari_cpp::setParameterArray1D(device, world, "surface", &updatedMesh, 1);
    anari_cpp::commitParameters(device, world);
    Compare(Render(device, frame), updated);
    anari_cpp::release(device, updatedMesh);

    // Multiple instances of the very same group/geometry must keep independent
    // transforms; compare against three independently baked meshes.
    std::vector<anari_cpp::Instance> instances;
    std::vector<anari_cpp::Surface> references;
    for (int i = 0; i < 3; ++i)
    {
      const auto transform = Transform((i - 1) * 1.25f, (i - 1) * .35f, .65f, .65f, 1.f);
      instances.push_back(MakeInstance(device, group, transform));
      references.push_back(MakeSurface(device, type, transform));
    }
    anari_cpp::unsetParameter(device, world, "surface");
    anari_cpp::setParameterArray1D(device, world, "instance", instances.data(), instances.size());
    anari_cpp::commitParameters(device, world);
    const auto shared = Render(device, frame);
    Save(projection + "-" + type + "-shared", shared);
    std::reverse(instances.begin(), instances.end());
    anari_cpp::setParameterArray1D(device, world, "instance", instances.data(), instances.size());
    anari_cpp::commitParameters(device, world);
    Compare(shared, Render(device, frame));
    anari_cpp::unsetParameter(device, world, "instance");
    anari_cpp::setParameterArray1D(device, world, "surface", references.data(), references.size());
    anari_cpp::commitParameters(device, world);
    Compare(Render(device, frame), shared);
    for (auto handle : instances)
      anari_cpp::release(device, handle);
    for (auto handle : references)
      anari_cpp::release(device, handle);
    anari_cpp::release(device, instance);
    anari_cpp::release(device, group);
    anari_cpp::release(device, surface);
  }
}

void CheckBounds(anari_cpp::Device device, anari_cpp::World world, const Matrix& matrix)
{
  viskores::Vec3f_32 bounds[2];
  VISKORES_TEST_ASSERT(
    anariGetProperty(
      device, world, "bounds", ANARI_FLOAT32_BOX3, bounds, sizeof(bounds), ANARI_WAIT),
    "Missing world bounds");
  viskores::Vec3f_32 low(viskores::Infinity32()), high(-viskores::Infinity32());
  for (int i = 0; i < 8; ++i)
  {
    const auto p = Point(
      matrix, viskores::Vec3f_32(i & 1 ? .5f : -.5f, i & 2 ? .45f : -.45f, i & 4 ? .4f : -.4f));
    for (int c = 0; c < 3; ++c)
    {
      low[c] = std::min(low[c], p[c]);
      high[c] = std::max(high[c], p[c]);
    }
  }
  VISKORES_TEST_ASSERT(test_equal(bounds[0], low, 1.e-5f) && test_equal(bounds[1], high, 1.e-5f),
                       "World bounds must include instance transforms and updates");
}

void CheckVolumes(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(device, data);
  std::fill(values, values + 8, .5f);
  anari_cpp::unmap(device, data);
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "structuredRegular");
  anari_cpp::setAndReleaseParameter(device, field, "data", data);
  anari_cpp::setParameter(device, field, "origin", viskores::Vec3f_32(-.5f, -.45f, -.4f));
  anari_cpp::setParameter(device, field, "spacing", viskores::Vec3f_32(1.f, .9f, .8f));
  anari_cpp::commitParameters(device, field);
  auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);
  anari_cpp::setParameter(device, volume, "color", viskores::Vec3f_32(1.f, .2f, .05f));
  anari_cpp::setParameter(device, volume, "opacity", .2f);
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", .01f);
  anari_cpp::commitParameters(device, volume);
  auto group = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, group, "volume", &volume, 1);
  anari_cpp::commitParameters(device, group);
  auto instance = MakeInstance(device, group, Transform(0.f, 0.f));
  anari_cpp::unsetParameter(device, world, "surface");
  anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
  anari_cpp::commitParameters(device, world);
  auto tilt = viskores::MatrixIdentity<float, 4>();
  tilt(0, 0) = std::cos(.53f);
  tilt(0, 2) = std::sin(.53f);
  tilt(2, 0) = -std::sin(.53f);
  tilt(2, 2) = std::cos(.53f);
  const Matrix transforms[] = { Transform(.75f, 0.f),
                                Transform(0.f, .5f, 1.4f, .6f, 1.7f),
                                viskores::MatrixMultiply(tilt,
                                                         Transform(-.4f, .3f, 1.2f, .8f, 1.5f)) };
  for (int test = 0; test < 3; ++test)
  {
    const auto& transform = transforms[test];
    SetTransform(device, instance, transform);
    const auto image = Render(device, frame);
    Save("volume-transform-" + std::to_string(test), image);
    CheckBounds(device, world, transform);
    bool invertible;
    const auto inverse = viskores::MatrixInverse(transform, invertible);
    VISKORES_TEST_ASSERT(invertible, "Analytic test transform must be invertible");
    const auto d4 = viskores::MatrixMultiply(inverse, viskores::Vec4f_32(0.f, 0.f, -1.f, 0.f));
    std::size_t hits = 0;
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const float px = (2.f * x / Width - 1.f) * .5f * CameraHeight * Width / Height;
        const float py = (2.f * y / Height - 1.f) * .5f * CameraHeight;
        const auto origin = Point(inverse, { px, py, CameraZ });
        float entry = 0.f, exit = 100.f;
        const float half[] = { .5f, .45f, .4f };
        for (int axis = 0; axis < 3; ++axis)
        {
          if (std::abs(d4[axis]) < 1.e-7f)
          {
            if (std::abs(origin[axis]) > half[axis])
              exit = -1.f;
          }
          else
          {
            const float a = (-half[axis] - origin[axis]) / d4[axis];
            const float b = (half[axis] - origin[axis]) / d4[axis];
            entry = std::max(entry, std::min(a, b));
            exit = std::min(exit, std::max(a, b));
          }
        }
        const auto i = y * Width + x;
        VISKORES_TEST_ASSERT(std::isfinite(image.Depth[i]) == (entry < exit),
                             "Transformed volume analytic hit mask differs");
        if (entry < exit)
        {
          ++hits;
          const float expectedDepth = std::sqrt(px * px + py * py + entry * entry);
          VISKORES_TEST_ASSERT(test_equal(image.Depth[i], expectedDepth, 2.e-5f),
                               "Volume depth must remain in world units");
          const float alpha = 1.f - std::pow(.8f, exit - entry);
          VISKORES_TEST_ASSERT(std::abs(image.Color[i][3] - alpha) < .0025f,
                               "Scaled volume sampling/opacity must remain in world units");
        }
      }
    VISKORES_TEST_ASSERT(hits > 100, "Transformed volume must be visible");
  }
  SetTransform(device, instance, Transform(-.8f, .3f, .7f, .9f, 1.3f));
  const auto left = Render(device, frame);
  auto other = MakeInstance(device, group, Transform(.8f, -.3f, .7f, 1.1f, .8f));
  anari_cpp::setParameterArray1D(device, world, "instance", &other, 1);
  anari_cpp::commitParameters(device, world);
  const auto right = Render(device, frame);
  auto expected = left;
  for (std::size_t i = 0; i < expected.Color.size(); ++i)
  {
    VISKORES_TEST_ASSERT(!std::isfinite(left.Depth[i]) || !std::isfinite(right.Depth[i]),
                         "Shared-volume reference regions must not overlap");
    expected.Color[i] += right.Color[i];
    expected.Depth[i] = std::min(expected.Depth[i], right.Depth[i]);
  }
  anari_cpp::Instance both[] = { instance, other };
  anari_cpp::setParameterArray1D(device, world, "instance", both, 2);
  anari_cpp::commitParameters(device, world);
  const auto sharedVolumes = Render(device, frame);
  Compare(expected, sharedVolumes);
  Save("volume-shared", sharedVolumes);
  std::swap(both[0], both[1]);
  anari_cpp::setParameterArray1D(device, world, "instance", both, 2);
  anari_cpp::commitParameters(device, world);
  Compare(expected, Render(device, frame));
  anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
  anari_cpp::commitParameters(device, world);
  anari_cpp::release(device, other);
  auto singular = Transform(0.f, 0.f, 0.f, 1.f, 1.f);
  SetTransform(device, instance, singular);
  const auto empty = Render(device, frame);
  for (auto depth : empty.Depth)
    VISKORES_TEST_ASSERT(depth == viskores::Infinity32(), "Singular instance must be ignored");
  SetTransform(device, instance, transforms[0]);
  Render(device, frame);
  CheckBounds(device, world, transforms[0]);
  anari_cpp::release(device, instance);
  anari_cpp::release(device, group);
  anari_cpp::release(device, volume);
}

void CheckSphere(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "sphere");
  const viskores::Vec3f_32 center(0.f);
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", &center, 1);
  anari_cpp::setParameter(device, geometry, "radius", .55f);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.95f, .65f, .2f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  auto group = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, group, "surface", &surface, 1);
  anari_cpp::commitParameters(device, group);
  const auto transform = Transform(.2f, .6f, 1.7f, .7f, 1.3f);
  auto instance = MakeInstance(device, group, transform);
  anari_cpp::setParameterArray1D(device, world, "instance", &instance, 1);
  anari_cpp::unsetParameter(device, world, "surface");
  anari_cpp::commitParameters(device, world);
  const auto image = Render(device, frame);
  Save("sphere-ellipsoid", image);
  bool valid;
  const auto inverse = viskores::MatrixInverse(transform, valid);
  const auto d4 = viskores::MatrixMultiply(inverse, viskores::Vec4f_32(0.f, 0.f, -1.f, 0.f));
  const viskores::Vec3f_32 direction(d4[0], d4[1], d4[2]);
  std::size_t hits = 0;
  for (unsigned int y = 0; y < Height; ++y)
    for (unsigned int x = 0; x < Width; ++x)
    {
      const float px = (2.f * x / Width - 1.f) * CameraHeight * .5f * Width / Height;
      const float py = (2.f * y / Height - 1.f) * CameraHeight * .5f;
      const auto origin = Point(inverse, { px, py, CameraZ });
      const float a = viskores::Dot(direction, direction);
      const float b = viskores::Dot(origin, direction);
      const float c = viskores::Dot(origin, origin) - .55f * .55f;
      const float discriminant = b * b - a * c;
      const auto i = y * Width + x;
      VISKORES_TEST_ASSERT(std::isfinite(image.Depth[i]) == (discriminant >= 0.f),
                           "Nonuniform scale must produce the analytic ellipsoid silhouette");
      if (discriminant >= 0.f)
      {
        ++hits;
        const float t = (-b - std::sqrt(discriminant)) / a;
        const float expected = std::sqrt(px * px + py * py + t * t);
        VISKORES_TEST_ASSERT(test_equal(image.Depth[i], expected, 5.e-5f),
                             "Ellipsoid depth must be in world units");
      }
    }
  VISKORES_TEST_ASSERT(hits > 100, "Ellipsoid must be visible");
  anari_cpp::release(device, instance);
  anari_cpp::release(device, group);
  anari_cpp::release(device, surface);
}

void RunTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Instance regression targets Viskores shading and pixel sampling");
  auto device = loadANARIDevice();
  auto camera = anari_cpp::newObject<anari_cpp::Camera>(device, "orthographic");
  anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, CameraZ));
  anari_cpp::setParameter(device, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", CameraHeight);
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(device, renderer, "background", viskores::Vec4f_32(0.f));
  anari_cpp::commitParameters(device, renderer);
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  CheckSurfaces(device, frame, world, "orthographic");
  CheckVolumes(device, frame, world);
  CheckSphere(device, frame, world);
  auto cylinder = MakeSurface(device, "cylinder", viskores::MatrixIdentity<float, 4>());
  auto cylinderGroup = anari_cpp::newObject<anari_cpp::Group>(device);
  anari_cpp::setParameterArray1D(device, cylinderGroup, "surface", &cylinder, 1);
  anari_cpp::commitParameters(device, cylinderGroup);
  auto cylinderTransform = viskores::MatrixIdentity<float, 4>();
  cylinderTransform(0, 0) = 0.f;
  cylinderTransform(0, 1) = -2.f;
  cylinderTransform(1, 0) = 2.f;
  cylinderTransform(1, 1) = 0.f;
  cylinderTransform(2, 2) = 2.f;
  cylinderTransform(0, 3) = .125f;
  cylinderTransform(2, 3) = .25f;
  auto cylinderInstance = MakeInstance(device, cylinderGroup, cylinderTransform);
  anari_cpp::setParameterArray1D(device, world, "instance", &cylinderInstance, 1);
  anari_cpp::commitParameters(device, world);
  const auto cylinderImage = Render(device, frame);
  Save("cylinder-transformed", cylinderImage);
  auto cylinderReference = MakeSurface(device, "cylinder", cylinderTransform);
  anari_cpp::unsetParameter(device, world, "instance");
  anari_cpp::setParameterArray1D(device, world, "surface", &cylinderReference, 1);
  anari_cpp::commitParameters(device, world);
  Compare(Render(device, frame), cylinderImage);
  anari_cpp::release(device, cylinderReference);
  anari_cpp::release(device, cylinderInstance);
  anari_cpp::release(device, cylinderGroup);
  anari_cpp::release(device, cylinder);
  auto perspective = anari_cpp::newObject<anari_cpp::Camera>(device, "perspective");
  anari_cpp::setParameter(device, perspective, "position", viskores::Vec3f_32(0.f, 0.f, CameraZ));
  anari_cpp::setParameter(device, perspective, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, perspective, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, perspective, "aspect", float(Width) / Height);
  anari_cpp::setParameter(device, perspective, "fovy", viskores::Pif() / 4.f);
  anari_cpp::commitParameters(device, perspective);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", perspective);
  anari_cpp::commitParameters(device, frame);
  CheckSurfaces(device, frame, world, "perspective");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, device);
}
}

int UnitTestANARIInstances(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
