//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/testing/Testing.h>
#include <viskores/interop/anari/ANARIMapperVolume.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "ANARITestCommon.h"

namespace
{

anari_cpp::Surface MakeDepthSurface(anari_cpp::Device d, float z)
{
  auto positions = anari_cpp::newArray1D(d, ANARI_FLOAT32_VEC3, 3);
  auto* vertices = anari_cpp::map<viskores::Vec3f_32>(d, positions);
  vertices[0] = { -1.f, -1.f, z };
  vertices[1] = { 1.f, -1.f, z };
  vertices[2] = { 0.f, 1.f, z };
  anari_cpp::unmap(d, positions);
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(d, "triangle");
  anari_cpp::setAndReleaseParameter(d, geometry, "vertex.position", positions);
  const viskores::Vec3ui_32 triangle(0, 1, 2);
  anari_cpp::setParameterArray1D(d, geometry, "primitive.index", &triangle, 1);
  anari_cpp::commitParameters(d, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(d, "matte");
  anari_cpp::setParameter(d, material, "color", viskores::Vec3f_32(0.8f));
  anari_cpp::setParameter(d, material, "opacity", 1.f);
  anari_cpp::commitParameters(d, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(d);
  anari_cpp::setAndReleaseParameter(d, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(d, surface, "material", material);
  anari_cpp::commitParameters(d, surface);
  return surface;
}

void DepthTests(anari_cpp::Device d, bool orthographic)
{
  constexpr unsigned int size = 32;
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(d, "default");
  // Opaque background must not turn a miss into a hit in the depth channel.
  anari_cpp::setParameter(d, renderer, "background", viskores::Vec4f_32(0.2f, 0.3f, 0.4f, 1.f));
  anari_cpp::commitParameters(d, renderer);
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(d, orthographic ? "orthographic" : "perspective");
  anari_cpp::setParameter(d, camera, "height", 2.f);
  anari_cpp::setParameter(d, camera, "position", viskores::Vec3f_32(0.f, 0.f, 3.f));
  anari_cpp::setParameter(d, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(d, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(d, camera, "aspect", 1.f);
  anari_cpp::setParameter(d, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::commitParameters(d, camera);
  auto world = anari_cpp::newObject<anari_cpp::World>(d);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(d);
  anari_cpp::setParameter(d, frame, "size", viskores::Vec2ui_32(size, size));
  anari_cpp::setParameter(d, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(d, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(d, frame, "world", world);
  anari_cpp::setAndReleaseParameter(d, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(d, frame, "renderer", renderer);
  anari_cpp::commitParameters(d, frame);
  auto farSurface = MakeDepthSurface(d, 0.f);
  auto nearSurface = MakeDepthSurface(d, 1.f);

  for (int scene = 0; scene < 4; ++scene)
  {
    if (scene == 0)
      anari_cpp::setParameterArray1D(d, world, "surface", &farSurface, 1);
    else if (scene < 3)
    {
      // Both orders must preserve the nearer hit when the farther surface misses
      // or is clipped by the existing projected depth.
      anari_cpp::Surface surfaces[2] = { scene == 1 ? farSurface : nearSurface,
                                         scene == 1 ? nearSurface : farSurface };
      anari_cpp::setParameterArray1D(d, world, "surface", surfaces, 2);
    }
    else
      anari_cpp::unsetParameter(d, world, "surface");
    anari_cpp::commitParameters(d, world);
    anari_cpp::render(d, frame);
    anari_cpp::wait(d, frame);
    const auto depths = anari_cpp::map<float>(d, frame, "channel.depth");
    VISKORES_TEST_ASSERT(depths.data && depths.width == size && depths.height == size,
                         "ANARI depth channel must have the requested dimensions");
    if (scene < 3)
    {
      const float distance = scene == 0 ? 3.f : 2.f;
      VISKORES_TEST_ASSERT(test_equal(depths.data[16 * size + 16], distance),
                           "Center pixel must report camera distance, not projected depth: scene ",
                           scene,
                           ", expected ",
                           distance,
                           ", got ",
                           depths.data[16 * size + 16]);
      const float slope = 0.25f * viskores::Tan(viskores::Pif() / 6.f);
      const float expected = orthographic ? viskores::Sqrt(distance * distance + 0.25f * 0.25f)
                                          : distance * viskores::Sqrt(1.f + slope * slope);
      VISKORES_TEST_ASSERT(test_equal(depths.data[16 * size + 20], expected),
                           "Off-axis depth must be Euclidean camera distance");
      // This ray passes through the projected bounds but misses the triangle.
      VISKORES_TEST_ASSERT(depths.data[22 * size + 22] == viskores::Infinity32(),
                           "A triangle miss must report positive infinity");
    }
    else
      for (unsigned int pixel = 0; pixel < size * size; ++pixel)
        VISKORES_TEST_ASSERT(depths.data[pixel] == viskores::Infinity32(),
                             "An empty world must clear previous hit distances");
    anari_cpp::unmap(d, frame, "channel.depth");
  }
  anari_cpp::release(d, farSurface);
  anari_cpp::release(d, nearSurface);
  anari_cpp::release(d, frame);
  anari_cpp::release(d, world);
}

viskores::cont::DataSet MakeDepthVolumeData(float lowerZ)
{
  auto data = viskores::cont::DataSetBuilderUniform::Create(
    viskores::Id3(2), viskores::Vec3f_32(-1.f, -1.f, lowerZ), viskores::Vec3f_32(2.f, 2.f, 1.f));
  data.AddPointField("density", std::vector<float>(8, 0.5f));
  return data;
}

anari_cpp::Surface MakeVolumeOccluder(anari_cpp::Device device, float z = 0.f)
{
  const viskores::Vec3f_32 vertices[] = {
    { -8.f, -8.f, z }, { 8.f, -8.f, z }, { 8.f, 8.f, z }, { -8.f, 8.f, z }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", vertices, 4);
  anari_cpp::setParameterArray1D(device, geometry, "primitive.index", indices, 2);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(0.8f));
  anari_cpp::setParameter(device, material, "opacity", 1.f);
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  return surface;
}

void VolumeDepthTests(anari_cpp::Device device, bool orthographic, bool cropped)
{
  constexpr unsigned int width = 32, height = 24;
  constexpr float aspect = float(width) / height;
  const auto nearData = MakeDepthVolumeData(0.f);
  const auto farData = MakeDepthVolumeData(-0.5f);
  viskores::interop::anari::ANARIMapperVolume nearMapper(
    device,
    { nearData.GetCellSet(), nearData.GetCoordinateSystem(), nearData.GetField("density") });
  viskores::interop::anari::ANARIMapperVolume farMapper(
    device, { farData.GetCellSet(), farData.GetCoordinateSystem(), farData.GetField("density") });
  const auto nearVolume = nearMapper.GetANARIVolume();
  const auto farVolume = farMapper.GetANARIVolume();
  anari_cpp::setParameter(device, farVolume, "opacity", 0.2f);
  anari_cpp::commitParameters(device, farVolume);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  const viskores::Vec4f_32 background(0.1f, 0.2f, 0.3f, 1.f);
  anari_cpp::setParameter(device, renderer, "background", background);
  anari_cpp::commitParameters(device, renderer);
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, orthographic ? "orthographic" : "perspective");
  anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, 3.f));
  anari_cpp::setParameter(device, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "aspect", aspect);
  anari_cpp::setParameter(device, camera, "height", 3.8f);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  if (cropped)
  {
    const viskores::Vec4f_32 region(0.25f, 0.25f, 0.75f, 0.75f);
    anariSetParameter(device, camera, "imageRegion", ANARI_FLOAT32_BOX2, &region);
  }
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(width, height));
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "camera", camera);
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);

  // Surface planes z=2, 0.5, -2 are respectively in front of, inside, and behind
  // the near volume. Keep their geometry in world coordinates.
  auto surface = MakeVolumeOccluder(device);
  viskores::Vec4f_32 singleVolumeColor;
  viskores::Vec4f_32 insideSurfaceColor;
  std::vector<viskores::Vec4f_32> mixedColors;
  for (int scene = 0; scene < 15; ++scene)
  {
    const float cameraZ = scene == 12 ? 0.5f : 3.f;
    anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, cameraZ));
    const bool nearEnabled = scene != 1 && scene != 11;
    const bool farEnabled = scene == 1 || scene == 2 || scene == 3 || scene >= 13;
    const float nearClip = scene == 5 ? 2.25f : (scene == 7 ? 4.f : 0.1f);
    const float farClip = scene == 6 ? 1.f : 10.f;
    anari_cpp::setParameter(device, camera, "near", nearClip);
    anari_cpp::setParameter(device, camera, "far", farClip);
    anari_cpp::commitParameters(device, camera);
    anari_cpp::setParameter(device, nearVolume, "opacity", scene == 4 ? 0.f : 0.2f);
    anari_cpp::commitParameters(device, nearVolume);
    std::vector<anari_cpp::Volume> volumes;
    if (scene == 3 || scene == 14)
      volumes = { farVolume, nearVolume };
    else
    {
      if (nearEnabled)
        volumes.push_back(nearVolume);
      if (farEnabled)
        volumes.push_back(farVolume);
    }
    if (volumes.empty())
      anari_cpp::unsetParameter(device, world, "volume");
    else
      anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
    const bool hasSurface = (scene >= 8 && scene <= 10) || scene >= 13;
    const float surfaceZ = scene >= 13 ? 0.25f : (scene == 8 ? 2.f : (scene == 9 ? 0.5f : -2.f));
    if (hasSurface)
    {
      // Recreate the simple plane at its requested z without relying on instance transforms.
      anari_cpp::release(device, surface);
      surface = MakeVolumeOccluder(device, surfaceZ);
      anari_cpp::setParameterArray1D(device, world, "surface", &surface, 1);
    }
    else
      anari_cpp::unsetParameter(device, world, "surface");
    anari_cpp::commitParameters(device, world);
    anari_cpp::render(device, frame);
    anari_cpp::wait(device, frame);
    const auto depths = anari_cpp::map<float>(device, frame, "channel.depth");
    const auto colors = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
    VISKORES_TEST_ASSERT(depths.data && colors.data, "Expected volume color/depth channels");
    const auto centerColor = colors.data[(height / 2) * width + width / 2];
    if (scene == 13)
      mixedColors.assign(colors.data, colors.data + width * height);
    if (scene == 14)
      for (unsigned int i = 0; i < width * height; ++i)
        VISKORES_TEST_ASSERT(test_equal(mixedColors[i], colors.data[i], 2.e-5f),
                             "Volume enumeration changed opaque-clipped composition");
    if (scene == 0)
      singleVolumeColor = centerColor;
    if (scene == 2)
      VISKORES_TEST_ASSERT(!test_equal(centerColor, singleVolumeColor),
                           "The first volume's entry depth must not clip later volume color");
    if (scene == 8)
      VISKORES_TEST_ASSERT(test_equal(centerColor, viskores::Vec4f_32(0.8f, 0.8f, 0.8f, 1.f)),
                           "A fully opaque front surface must hide the volume");
    if (scene == 9)
      insideSurfaceColor = centerColor;
    if (scene == 10)
      VISKORES_TEST_ASSERT(!test_equal(centerColor, insideSurfaceColor, 1.e-4f),
                           "Moving the opaque surface behind the volume must change composition");
    for (unsigned int y = 0; y < height; ++y)
      for (unsigned int x = 0; x < width; ++x)
      {
        const float u = (cropped ? 0.5f : 1.f) * (2.f * x / width - 1.f);
        const float v = (cropped ? 0.5f : 1.f) * (2.f * y / height - 1.f);
        const float px = u * aspect * (orthographic ? 1.9f : std::tan(viskores::Pif() / 6.f));
        const float py = v * (orthographic ? 1.9f : std::tan(viskores::Pif() / 6.f));
        const viskores::Vec3f_32 origin(orthographic ? px : 0.f, orthographic ? py : 0.f, cameraZ);
        const auto direction = orthographic ? viskores::Vec3f_32(0.f, 0.f, -1.f)
                                            : viskores::Normal(viskores::Vec3f_32(px, py, -1.f));
        float expected = viskores::Infinity32();
        if (hasSurface)
          expected =
            viskores::Magnitude(origin + ((surfaceZ - cameraZ) / direction[2]) * direction -
                                viskores::Vec3f_32(0.f, 0.f, cameraZ));
        for (int box = 0; box < 2; ++box)
        {
          if ((box == 0 && !nearEnabled) || (box == 1 && !farEnabled))
            continue;
          float entry = nearClip / -direction[2], exit = farClip / -direction[2];
          const viskores::Vec3f_32 lower(-1.f, -1.f, box == 0 ? 0.f : -0.5f);
          const auto upper = lower + viskores::Vec3f_32(2.f, 2.f, 1.f);
          for (int axis = 0; axis < 3; ++axis)
          {
            if (std::abs(direction[axis]) < 1.e-6f)
            {
              if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
                exit = -1.f;
            }
            else
            {
              const float a = (lower[axis] - origin[axis]) / direction[axis];
              const float b = (upper[axis] - origin[axis]) / direction[axis];
              entry = std::max(entry, std::min(a, b));
              exit = std::min(exit, std::max(a, b));
            }
          }
          if (entry <= exit)
            expected = std::min(expected,
                                viskores::Magnitude(origin + entry * direction -
                                                    viskores::Vec3f_32(0.f, 0.f, cameraZ)));
        }
        const auto pixel = y * width + x;
        VISKORES_TEST_ASSERT(
          (std::isfinite(expected) && test_equal(depths.data[pixel], expected, 1.e-4f)) ||
            depths.data[pixel] == expected,
          "Wrong volume-entry depth: scene ",
          scene,
          ", pixel ",
          pixel,
          ", expected ",
          expected,
          ", got ",
          depths.data[pixel]);
        if (scene == 4 || scene == 6 || scene == 7 || scene == 11)
          VISKORES_TEST_ASSERT(test_equal(colors.data[pixel], background),
                               "Transparent, clipped, or empty volume changed background color");
      }
    anari_cpp::unmap(device, frame, "channel.depth");
    anari_cpp::unmap(device, frame, "channel.color");
  }
  anari_cpp::release(device, surface);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, camera);
}

void RunDepthTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Numerical depth checks use the Viskores pixel sampling convention");

  auto device = loadANARIDevice();
  DepthTests(device, false);
  DepthTests(device, true);
  for (bool orthographic : { false, true })
    for (bool cropped : { false, true })
      VolumeDepthTests(device, orthographic, cropped);
  anari_cpp::release(device, device);
}

} // namespace

int UnitTestANARIDepth(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunDepthTests, argc, argv);
}
