//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/ArrayHandleGroupVec.h>
#include <viskores/cont/CellSetSingleType.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/io/ImageReaderPNG.h>
#include <viskores/io/VTKDataSetReader.h>

#include "ANARITestCommon.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace
{

bool PixelsOnly = false;

void NoopANARIDeleter(const void*, const void*) {}

template <typename T>
anari_cpp::Array1D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::ArrayHandle<T>& viskoresArray,
                                       viskores::cont::Token& token)
{
  viskores::cont::ArrayHandleBasic<T> basicArray = viskoresArray;
  // It would be possible to set up a better deleter that would manage the Viskores array with a
  // token, but for now just assume the token will be around just long enough.
  return anari_cpp::newArray1D(
    d, basicArray.GetReadPointer(token), NoopANARIDeleter, nullptr, basicArray.GetNumberOfValues());
}

template <typename T>
anari_cpp::Array1D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::UnknownArrayHandle& viskoresArray,
                                       viskores::cont::Token& token)
{
  viskores::cont::ArrayHandle<T> concreteArray;
  viskores::cont::ArrayCopyShallowIfPossible(viskoresArray, concreteArray);
  return ViskoresArray2Anari(d, concreteArray, token);
}

template <typename T>
anari_cpp::Array1D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::Field& viskoresField,
                                       viskores::cont::Token& token)
{
  return ViskoresArray2Anari<T>(d, viskoresField.GetData(), token);
}

template <typename T>
anari_cpp::Array2D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::ArrayHandle<T>& viskoresArray,
                                       viskores::Id2 size,
                                       viskores::cont::Token& token)
{
  viskores::cont::ArrayHandleBasic<T> basicArray = viskoresArray;
  VISKORES_ASSERT(size[0] * size[1] == basicArray.GetNumberOfValues());
  // It would be possible to set up a better deleter that would manage the Viskores array with a
  // token, but for now just assume the token will be around just long enough.
  return anari_cpp::newArray2D(
    d, basicArray.GetReadPointer(token), NoopANARIDeleter, nullptr, size[0], size[1]);
}

template <typename T>
anari_cpp::Array2D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::UnknownArrayHandle& viskoresArray,
                                       viskores::Id2 size,
                                       viskores::cont::Token& token)
{
  viskores::cont::ArrayHandle<T> concreteArray;
  viskores::cont::ArrayCopyShallowIfPossible(viskoresArray, concreteArray);
  return ViskoresArray2Anari(d, concreteArray, size, token);
}

template <typename T>
anari_cpp::Array2D ViskoresArray2Anari(anari_cpp::Device d,
                                       const viskores::cont::Field& viskoresField,
                                       viskores::Id2 size,
                                       viskores::cont::Token& token)
{
  return ViskoresArray2Anari<T>(d, viskoresField.GetData(), size, token);
}

bool HasImage2DSamplerExtension(anari_cpp::Device d)
{
  const char** extensions = nullptr;
  anariGetProperty(d, d, "extension", ANARI_STRING_LIST, &extensions, sizeof(char**), ANARI_WAIT);
  for (int i = 0; extensions != nullptr && extensions[i] != nullptr; ++i)
  {
    if (std::string(extensions[i]) == "KHR_SAMPLER_IMAGE2D" ||
        std::string(extensions[i]) == "ANARI_KHR_SAMPLER_IMAGE2D")
      return true;
  }
  return false;
}

viskores::Vec4f_32 RenderCenter(anari_cpp::Device device, anari_cpp::Frame frame)
{
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto pixels = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  VISKORES_TEST_ASSERT(pixels.data && pixels.width == 2 && pixels.height == 2,
                       "Sampler pixel fixture did not produce a 2x2 frame");
  const auto result = pixels.data[3];
  anari_cpp::unmap(device, frame, "channel.color");
  return result;
}

void TestSamplerPixels(anari_cpp::Device device)
{
  // An asymmetric texture distinguishes the two image axes and both texel rows.
  const viskores::Vec4f_32 texels[] = {
    { 1.f, 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f, 1.f }, { 0.f, 0.f, 1.f, 1.f }, { 1.f, 1.f, 1.f, 1.f }
  };
  auto image = anari_cpp::newArray2D(device, ANARI_FLOAT32_VEC4, 2, 2);
  auto* mapped = anari_cpp::map<viskores::Vec4f_32>(device, image);
  std::copy(std::begin(texels), std::end(texels), mapped);
  anari_cpp::unmap(device, image);
  auto sampler = anari_cpp::newObject<anari_cpp::Sampler>(device, "image2D");
  anari_cpp::setParameter(device, sampler, "image", image);
  anari_cpp::setParameter(device, sampler, "inAttribute", "attribute1");
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  const viskores::Vec3f_32 positions[] = { { -1.f, -1.f, 0.f },
                                           { 3.f, -1.f, 0.f },
                                           { -1.f, 3.f, 0.f } };
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", positions, 3);
  // Leave attribute0 different to detect accidentally ignoring inAttribute.
  const viskores::Vec2f_32 decoy[] = { { 0.f, 0.f }, { 0.f, 0.f }, { 0.f, 0.f } };
  anari_cpp::setParameterArray1D(device, geometry, "vertex.attribute0", decoy, 3);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setParameter(device, surface, "geometry", geometry);
  anari_cpp::setParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  anari_cpp::setParameterArray1D(device, world, "surface", &surface, 1);
  if (!isViskoresTestDevice())
  {
    auto light = anari_cpp::newObject<anari_cpp::Light>(device, "ambient");
    anari_cpp::setParameter(device, light, "intensity", 1.f);
    anari_cpp::commitParameters(device, light);
    anari_cpp::setParameterArray1D(device, world, "light", &light, 1);
    anari_cpp::release(device, light);
  }
  anari_cpp::commitParameters(device, world);
  auto camera = anari_cpp::newObject<anari_cpp::Camera>(device, "orthographic");
  anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, 3.f));
  anari_cpp::setParameter(device, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", 1.f);
  anari_cpp::setParameter(device, camera, "aspect", 1.f);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(2, 2));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);

  struct Case
  {
    const char* Name;
    viskores::Vec2f_32 UV;
    const char* Filter;
    const char* Wrap1;
    const char* Wrap2;
    viskores::Vec3f_32 Expected;
    int InputTransform = 0;
    bool OutputTransform = false;
    bool Interpolated = false;
  };
  const Case cases[] = {
    { "lower-left", { .25f, .25f }, "linear", "clampToEdge", "clampToEdge", { 1, 0, 0 } },
    { "lower-right", { .75f, .25f }, "linear", "clampToEdge", "clampToEdge", { 0, 1, 0 } },
    { "upper-left", { .25f, .75f }, "linear", "clampToEdge", "clampToEdge", { 0, 0, 1 } },
    { "upper-right", { .75f, .75f }, "linear", "clampToEdge", "clampToEdge", { 1, 1, 1 } },
    { "linear-center", { .5f, .5f }, "linear", "clampToEdge", "clampToEdge", { .5f, .5f, .5f } },
    { "linear-edge", { .5f, .25f }, "linear", "clampToEdge", "clampToEdge", { .5f, .5f, 0 } },
    { "nearest", { .6f, .2f }, "nearest", "clampToEdge", "clampToEdge", { 0, 1, 0 } },
    { "clamp", { -.5f, 1.5f }, "linear", "clampToEdge", "clampToEdge", { 0, 0, 1 } },
    { "repeat-x", { 1.25f, .25f }, "linear", "repeat", "clampToEdge", { 1, 0, 0 } },
    { "repeat-y", { .25f, 1.25f }, "linear", "clampToEdge", "repeat", { 1, 0, 0 } },
    { "mirror-x", { 1.25f, .25f }, "linear", "mirrorRepeat", "clampToEdge", { 0, 1, 0 } },
    { "repeat-seam", { 1.f, .25f }, "linear", "repeat", "clampToEdge", { .5f, .5f, 0 } },
    { "mirror-negative", { -.75f, .25f }, "linear", "mirrorRepeat", "clampToEdge", { 0, 1, 0 } },
    { "independent-wrap", { -.25f, 1.25f }, "linear", "clampToEdge", "repeat", { 1, 0, 0 } },
    { "default-filter", { .5f, .5f }, nullptr, "clampToEdge", "clampToEdge", { .5f, .5f, .5f } },
    { "uv-scale-offset",
      { .25f, .5f },
      "linear",
      "clampToEdge",
      "clampToEdge",
      { .5f, 1, .5f },
      1 },
    { "uv-rotation", { .25f, .25f }, "linear", "clampToEdge", "clampToEdge", { 0, 1, 0 }, 2 },
    { "output-transform",
      { .75f, .25f },
      "linear",
      "clampToEdge",
      "clampToEdge",
      { .1f, .45f, .3f },
      0,
      true },
    { "interpolated-uv",
      { .25f, .25f },
      "linear",
      "clampToEdge",
      "clampToEdge",
      { 1, 0, 0 },
      0,
      false,
      true }
  };
  for (const auto& sample : cases)
  {
    // Native pixel (1,1) hits the origin with barycentrics (0.25,0.25).
    // Other renderers can use different subpixel sampling locations.
    if (sample.Interpolated && !isViskoresTestDevice())
      continue;
    viskores::Vec2f_32 coordinates[] = { sample.UV, sample.UV, sample.UV };
    if (sample.Interpolated)
    {
      coordinates[0] = { 0, 0 };
      coordinates[1] = { 1, 0 };
      coordinates[2] = { 0, 1 };
    }
    float input[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    float output[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    viskores::Vec4f_32 inOffset(0.f), outOffset(0.f);
    if (sample.InputTransform == 1)
    {
      input[0] = 2.f;
      input[5] = .5f;
      inOffset = { .25f, .25f, 0, 0 };
    }
    if (sample.InputTransform == 2)
    {
      input[0] = input[5] = 0.f;
      input[1] = 1.f;
      input[4] = -1.f;
      input[12] = 1.f;
    }
    if (sample.OutputTransform)
    {
      output[0] = .5f;
      output[5] = .25f;
      outOffset = { .1f, .2f, .3f, 0 };
    }
    anariSetParameter(device, sampler, "inTransform", ANARI_FLOAT32_MAT4, input);
    anari_cpp::setParameter(device, sampler, "inOffset", inOffset);
    anariSetParameter(device, sampler, "outTransform", ANARI_FLOAT32_MAT4, output);
    anari_cpp::setParameter(device, sampler, "outOffset", outOffset);
    anari_cpp::setParameterArray1D(device, geometry, "vertex.attribute1", coordinates, 3);
    anari_cpp::commitParameters(device, geometry);
    if (sample.Filter)
      anari_cpp::setParameter(device, sampler, "filter", sample.Filter);
    else
      anariUnsetParameter(device, sampler, "filter");
    anari_cpp::setParameter(device, sampler, "wrapMode1", sample.Wrap1);
    anari_cpp::setParameter(device, sampler, "wrapMode2", sample.Wrap2);
    anari_cpp::commitParameters(device, sampler);
    anari_cpp::setParameter(device, material, "color", sampler);
    anari_cpp::commitParameters(device, material);
    const auto actual = RenderCenter(device, frame);
    // A constant-material reference keeps lighting identical without making it the oracle.
    anari_cpp::setParameter(device, material, "color", sample.Expected);
    anari_cpp::commitParameters(device, material);
    const auto expected = RenderCenter(device, frame);
    std::cout << "image2D " << sample.Name << ": actual=" << actual << ", expected=" << expected
              << std::endl;
    VISKORES_TEST_ASSERT(
      test_equal(actual, expected, 2.e-4f), "image2D sampling mismatch: ", sample.Name);
    VISKORES_TEST_ASSERT(expected[0] + expected[1] + expected[2] > .1f,
                         "Sampler reference must be visible");
  }
  if (isViskoresTestDevice())
  {
    const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    anariSetParameter(device, sampler, "inTransform", ANARI_FLOAT32_MAT4, identity);
    anariSetParameter(device, sampler, "outTransform", ANARI_FLOAT32_MAT4, identity);
    anari_cpp::setParameter(device, sampler, "inOffset", viskores::Vec4f_32(0.f));
    anari_cpp::setParameter(device, sampler, "outOffset", viskores::Vec4f_32(0.f));
    anari_cpp::commitParameters(device, sampler);
    const viskores::Vec2f_32 updateUV[] = { { .75f, .25f }, { .75f, .25f }, { .75f, .25f } };
    anari_cpp::setParameterArray1D(device, geometry, "vertex.attribute1", updateUV, 3);
    anari_cpp::commitParameters(device, geometry);
    for (int update = 0; update < 2; ++update)
    {
      anari_cpp::setParameter(device, material, "color", sampler);
      anari_cpp::commitParameters(device, material);
      RenderCenter(device, frame); // Populate the surface's cached sampler state.
      const viskores::Vec3f_32 expectedColor =
        update == 0 ? viskores::Vec3f_32(0, 0, 1) : viskores::Vec3f_32(1, 1, 0);
      if (update == 0)
      {
        auto* data = anari_cpp::map<viskores::Vec4f_32>(device, image);
        data[1] = { 0, 0, 1, 1 };
        anari_cpp::unmap(device, image);
      }
      else
      {
        auto resized = anari_cpp::newArray2D(device, ANARI_FLOAT32_VEC4, 1, 1);
        auto* data = anari_cpp::map<viskores::Vec4f_32>(device, resized);
        data[0] = { 1, 1, 0, 1 };
        anari_cpp::unmap(device, resized);
        anari_cpp::setAndReleaseParameter(device, sampler, "image", resized);
        anari_cpp::commitParameters(device, sampler);
      }
      // Child changes must invalidate cached colors without a material recommit.
      const auto actual = RenderCenter(device, frame);
      anari_cpp::setParameter(device, material, "color", expectedColor);
      anari_cpp::commitParameters(device, material);
      const auto expected = RenderCenter(device, frame);
      std::cout << "image2D " << (update == 0 ? "array-unmap" : "image-resize")
                << ": actual=" << actual << ", expected=" << expected << std::endl;
      VISKORES_TEST_ASSERT(test_equal(actual, expected, 2.e-4f),
                           "image2D child update left stale sampler data");
    }
  }
  anari_cpp::release(device, image);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, surface);
  anari_cpp::release(device, material);
  anari_cpp::release(device, geometry);
  anari_cpp::release(device, sampler);
}

void RenderTests()
{
  auto d = loadANARIDevice();
  if (!HasImage2DSamplerExtension(d))
  {
    VISKORES_TEST_SKIP("ANARI KHR_SAMPLER_IMAGE2D extension not supported by ANARI device.");
  }

  TestSamplerPixels(d);
  if (PixelsOnly)
  {
    anari_cpp::release(d, d);
    return;
  }

  viskores::io::VTKDataSetReader sphereReader(
    viskores::testing::Testing::DataPath("unstructured/sphere.vtk"));
  const auto& sphere = sphereReader.ReadDataSet();
  const auto cells = sphere.GetCellSet().AsCellSet<viskores::cont::CellSetSingleType<>>();
  const auto connectivity = cells.GetConnectivityArray(viskores::TopologyElementTagCell{},
                                                       viskores::TopologyElementTagPoint{});

  viskores::cont::Token token;
  auto vertexPositions =
    ViskoresArray2Anari<viskores::Vec3f_32>(d, sphere.GetCoordinateSystem(), token);
  auto vertexTextureCoordinates =
    ViskoresArray2Anari<viskores::Vec2f_32>(d, sphere.GetPointField("TextureCoordinates"), token);

  viskores::cont::ArrayHandle<viskores::Vec3ui_32> triangleConnections;
  viskores::cont::ArrayCopy(viskores::cont::make_ArrayHandleGroupVec<3>(connectivity),
                            triangleConnections);
  auto triangleIndices = ViskoresArray2Anari(d, triangleConnections, token);

  viskores::io::ImageReaderPNG imageReader(
    viskores::testing::Testing::DataPath("uniform/viskores-icon.png"));
  const auto& image = imageReader.ReadDataSet();

  auto imageArray = ViskoresArray2Anari<viskores::Vec4f_32>(
    d, image.GetPointField(imageReader.GetPointFieldName()), viskores::Id2{ 1024, 1024 }, token);

  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(d, "triangle");
  anari_cpp::setAndReleaseParameter(d, geometry, "vertex.position", vertexPositions);
  anari_cpp::setAndReleaseParameter(d, geometry, "vertex.attribute0", vertexTextureCoordinates);
  anari_cpp::setAndReleaseParameter(d, geometry, "primitive.index", triangleIndices);
  anari_cpp::commitParameters(d, geometry);

  auto sampler = anari_cpp::newObject<anari_cpp::Sampler>(d, "image2D");
  anari_cpp::setAndReleaseParameter(d, sampler, "image", imageArray);
  anari_cpp::setParameter(d, sampler, "filter", "linear");
  anari_cpp::setParameter(d, sampler, "wrapMode", "clampToEdge");
  anari_cpp::setParameter(d, sampler, "inAttribute", "attribute0");
  anari_cpp::commitParameters(d, sampler);

  auto material = anari_cpp::newObject<anari_cpp::Material>(d, "matte");
  anari_cpp::setParameter(d, material, "color", sampler);
  anari_cpp::commitParameters(d, material);
  anari_cpp::release(d, sampler);

  auto surface = anari_cpp::newObject<anari_cpp::Surface>(d);
  anari_cpp::setParameter(d, surface, "geometry", geometry);
  anari_cpp::setParameter(d, surface, "material", material);
  anari_cpp::commitParameters(d, surface);
  anari_cpp::release(d, geometry);
  anari_cpp::release(d, material);

  auto world = anari_cpp::newObject<anari_cpp::World>(d);
  anari_cpp::setParameterArray1D(d, world, "surface", &surface, 1);
  anari_cpp::commitParameters(d, world);
  anari_cpp::release(d, surface);

  renderTestANARIImage(d,
                       world,
                       viskores::Vec3f_32(0.f, -1.1f, 0.f),
                       viskores::Vec3f_32(0.f, 1.f, 0.f),
                       viskores::Vec3f_32(0.f, 0.f, -1.f),
                       "interop/anari/sampler-image2d.png",
                       viskores::Vec2ui_32(512, 512));

  anari_cpp::release(d, world);
  anari_cpp::release(d, d);
}

} // namespace

int UnitTestANARISamplerImage2D(int argc, char* argv[])
{
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--sampler-pixels-only") == 0)
    {
      PixelsOnly = true;
      for (int j = i; j < argc; ++j)
        argv[j] = argv[j + 1];
      --argc;
      --i;
    }
  return viskores::cont::testing::Testing::Run(RenderTests, argc, argv);
}
