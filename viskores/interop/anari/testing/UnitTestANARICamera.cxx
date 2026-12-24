//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "ANARITestCommon.h"

#include <algorithm>
#include <vector>

namespace
{

struct Image
{
  std::vector<float> Depth;
  std::vector<viskores::Vec4f_32> Color;
};

anari_cpp::Surface MakePlane(anari_cpp::Device device, float offset = 0.f, bool rotated = false)
{
  // z = x/4. A tilted plane makes camera position and ray direction observable.
  viskores::Vec3f_32 vertices[] = { { -10.f + offset, -10.f, -2.5f },
                                    { 10.f + offset, -10.f, 2.5f },
                                    { 10.f + offset, 10.f, 2.5f },
                                    { -10.f + offset, 10.f, -2.5f } };
  if (rotated)
    for (auto& vertex : vertices)
      vertex = { vertex[2], vertex[0], vertex[1] };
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

Image Render(anari_cpp::Device device,
             anari_cpp::Frame frame,
             unsigned int width,
             unsigned int height)
{
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto depths = anari_cpp::map<float>(device, frame, "channel.depth");
  const auto colors = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  VISKORES_TEST_ASSERT(depths.data && colors.data && depths.width == width &&
                         depths.height == height && colors.width == width &&
                         colors.height == height,
                       "Camera output must have the requested size");
  Image result{ std::vector<float>(depths.data, depths.data + width * height),
                std::vector<viskores::Vec4f_32>(colors.data, colors.data + width * height) };
  anari_cpp::unmap(device, frame, "channel.depth");
  anari_cpp::unmap(device, frame, "channel.color");
  return result;
}

void CheckCamera(anari_cpp::Device device, bool orthographic, bool rotated = false)
{
  constexpr unsigned int width = 40;
  constexpr unsigned int height = 20;
  constexpr float aspect = 1.5f; // Deliberately different from the frame's aspect.
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, orthographic ? "orthographic" : "perspective");
  anari_cpp::setParameter(device,
                          camera,
                          "position",
                          rotated ? viskores::Vec3f_32(3.f, 0.f, 0.f)
                                  : viskores::Vec3f_32(0.f, 0.f, 3.f));
  anari_cpp::setParameter(device,
                          camera,
                          "direction",
                          rotated ? viskores::Vec3f_32(-1.f, 0.f, 0.f)
                                  : viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device,
                          camera,
                          "up",
                          rotated ? viskores::Vec3f_32(0.f, 0.f, 1.f)
                                  : viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "aspect", aspect);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::setParameter(device, camera, "height", 4.f);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(device, renderer, "background", viskores::Vec4f_32(0.f));
  anari_cpp::commitParameters(device, renderer);
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  anari_cpp::commitParameters(device, world);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(width, height));
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "camera", camera);
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);

  auto empty = Render(device, frame, width, height);
  for (auto distance : empty.Depth)
    VISKORES_TEST_ASSERT(distance == viskores::Infinity32(),
                         "Empty world must contain only misses");

  auto plane = MakePlane(device, 0.f, rotated);
  auto remote = MakePlane(device, 1.e6f, rotated);
  for (bool cropped : { false, true })
  {
    const viskores::Vec4f_32 region = cropped ? viskores::Vec4f_32(0.25f, 0.f, 0.75f, 0.5f)
                                              : viskores::Vec4f_32(0.f, 0.f, 1.f, 1.f);
    anariSetParameter(device, camera, "imageRegion", ANARI_FLOAT32_BOX2, &region);
    anari_cpp::commitParameters(device, camera);
    anari_cpp::setParameterArray1D(device, world, "surface", &plane, 1);
    anari_cpp::commitParameters(device, world);
    const auto reference = Render(device, frame, width, height);
    for (unsigned int y = 0; y < height; ++y)
      for (unsigned int x = 0; x < width; ++x)
      {
        const float u = 2.f * (region[0] + (region[2] - region[0]) * x / width) - 1.f;
        const float v = 2.f * (region[1] + (region[3] - region[1]) * y / height) - 1.f;
        const float px = u * aspect * (orthographic ? 2.f : viskores::Tan(viskores::Pif() / 6.f));
        const float py = v * (orthographic ? 2.f : viskores::Tan(viskores::Pif() / 6.f));
        const float expected = orthographic
          ? viskores::Sqrt(px * px + py * py + (3.f - 0.25f * px) * (3.f - 0.25f * px))
          : 3.f * viskores::Sqrt(1.f + px * px + py * py) / (1.f + 0.25f * px);
        VISKORES_TEST_ASSERT(test_equal(reference.Depth[y * width + x], expected, 1.e-4f),
                             "Camera rays must match the analytic plane intersection");
      }

    // Unrelated geometry changes local bounds by orders of magnitude.
    const anari_cpp::Surface surfaces[] = { plane, remote };
    anari_cpp::setParameterArray1D(device, world, "surface", surfaces, 2);
    anari_cpp::commitParameters(device, world);
    const auto expanded = Render(device, frame, width, height);
    for (unsigned int pixel = 0; pixel < width * height; ++pixel)
      VISKORES_TEST_ASSERT(test_equal(reference.Depth[pixel], expanded.Depth[pixel]) &&
                             test_equal(reference.Color[pixel], expanded.Color[pixel]),
                           "Unrelated local bounds must not change camera output");
  }
  const viskores::Vec4f_32 fullRegion(0.f, 0.f, 1.f, 1.f);
  anariSetParameter(device, camera, "imageRegion", ANARI_FLOAT32_BOX2, &fullRegion);
  anari_cpp::setParameterArray1D(device, world, "surface", &plane, 1);
  anari_cpp::commitParameters(device, world);
  for (bool nearClip : { false, true })
  {
    anari_cpp::setParameter(device, camera, "near", nearClip ? 3.5f : 0.1f);
    anari_cpp::setParameter(device, camera, "far", nearClip ? 10.f : 2.5f);
    anari_cpp::commitParameters(device, camera);
    const auto clipped = Render(device, frame, width, height);
    VISKORES_TEST_ASSERT(clipped.Depth[(height / 2) * width + width / 2] == viskores::Infinity32(),
                         "Explicit near/far planes must clip the center intersection");
  }
  anari_cpp::unsetParameter(device, world, "surface");
  anari_cpp::commitParameters(device, world);
  const auto cleared = Render(device, frame, width, height);
  for (auto distance : cleared.Depth)
    VISKORES_TEST_ASSERT(distance == viskores::Infinity32(), "Empty world must clear prior depths");
  anari_cpp::release(device, plane);
  anari_cpp::release(device, remote);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, camera);
  anari_cpp::release(device, world);
}

void RunTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Numerical camera tests use the Viskores pixel sampling convention");
  auto device = loadANARIDevice();
  CheckCamera(device, false);
  CheckCamera(device, false, true);
  CheckCamera(device, true);
  CheckCamera(device, true, true);
  anari_cpp::release(device, device);
}

} // namespace

int UnitTestANARICamera(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
