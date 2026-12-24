//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "ANARITestCommon.h"

#include <viskores/interop/anari/ANARIMapperVolume.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>
#include <viskores/source/Tangle.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <vector>

namespace
{
constexpr unsigned int Width = 640;
constexpr unsigned int Height = 480;
const viskores::Vec3f_32 CubeCenters[] = { { -1.8f, 0.f, 2.5f },
                                           { 0.f, 0.f, 0.f },
                                           { 1.8f, 0.f, -2.5f } };
const viskores::Vec3f_32 CubeColors[] = { { 0.12f, 0.5f, 0.95f },
                                          { 1.f, 0.45f, 0.12f },
                                          { 0.2f, 0.8f, 0.45f } };
const viskores::Vec4f_32 Background(0.035f, 0.05f, 0.08f, 1.f);

struct Image
{
  std::vector<viskores::Vec4f_32> Color;
  std::vector<float> Depth;
};

anari_cpp::Surface MakeCube(anari_cpp::Device device, int cube)
{
  const int faces[6][4] = { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 },
                            { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
  std::vector<viskores::Vec3f_32> vertices;
  for (const auto& face : faces)
    for (int index : { 0, 1, 2, 0, 2, 3 })
    {
      const int corner = face[index];
      vertices.push_back(CubeCenters[cube] +
                         viskores::Vec3f_32((corner & 1) ? 0.65f : -0.65f,
                                            (corner & 2) ? 0.65f : -0.65f,
                                            (corner & 4) ? 0.65f : -0.65f));
    }
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  anari_cpp::setParameterArray1D(
    device, geometry, "vertex.position", vertices.data(), vertices.size());
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", CubeColors[cube]);
  anari_cpp::setParameter(device, material, "opacity", 1.f);
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  return surface;
}

Image Render(anari_cpp::Device device,
             anari_cpp::World world,
             bool orthographic,
             bool cropped,
             const viskores::Vec3f_32& position,
             const viskores::Vec3f_32& direction,
             float imageHeight)
{
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, orthographic ? "orthographic" : "perspective");
  anari_cpp::setParameter(device, camera, "position", position);
  anari_cpp::setParameter(device, camera, "direction", direction);
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  if (orthographic)
    anari_cpp::setParameter(device, camera, "height", imageHeight);
  else
    anari_cpp::setParameter(device, camera, "fovy", 0.65f);
  if (cropped)
  {
    const viskores::Vec4f_32 region(0.25f, 0.25f, 0.75f, 0.75f);
    anariSetParameter(device, camera, "imageRegion", ANARI_FLOAT32_BOX2, &region);
  }
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(device, renderer, "background", Background);
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto colors = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depths = anari_cpp::map<float>(device, frame, "channel.depth");
  VISKORES_TEST_ASSERT(colors.data && depths.data && colors.width == Width &&
                         colors.height == Height && depths.width == Width &&
                         depths.height == Height,
                       "Expected float color and depth channels at the requested resolution");
  Image image{ { colors.data, colors.data + Width * Height },
               { depths.data, depths.data + Width * Height } };
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  anari_cpp::release(device, frame);
  return image;
}

unsigned char ToByte(float value)
{
  return static_cast<unsigned char>(255.f * std::max(0.f, std::min(1.f, value)) + 0.5f);
}

void SaveImages(const Image& image, const std::string& name, float nearDepth, float farDepth)
{
  std::vector<unsigned char> color(Width * Height * 4), depth(color.size());
  for (unsigned int y = 0; y < Height; ++y)
    for (unsigned int x = 0; x < Width; ++x)
    {
      const auto source = y * Width + x;
      const auto target = ((Height - 1 - y) * Width + x) * 4;
      for (int c = 0; c < 4; ++c)
        VISKORES_TEST_ASSERT(std::isfinite(image.Color[source][c]), "Nonfinite color output");
      for (int c = 0; c < 3; ++c)
      {
        const float linear = std::max(0.f, image.Color[source][c]);
        color[target + c] = ToByte(
          linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f);
      }
      color[target + 3] = 255;
      const float distance = image.Depth[source];
      VISKORES_TEST_ASSERT((std::isfinite(distance) && distance >= 0.f) ||
                             distance == viskores::Infinity32(),
                           "Depth must be nonnegative and finite, or positive infinity");
      if (std::isfinite(distance))
      {
        const float t =
          std::max(0.f, std::min(1.f, (distance - nearDepth) / (farDepth - nearDepth)));
        depth[target] = ToByte(t);
        depth[target + 1] = ToByte(0.9f * (1.f - std::abs(2.f * t - 1.f)));
        depth[target + 2] = ToByte(1.f - t);
      }
      else
      {
        depth[target] = 10;
        depth[target + 1] = 15;
        depth[target + 2] = 24;
      }
      depth[target + 3] = 255;
    }
  for (bool saveDepth : { false, true })
  {
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/render-images/" + name + (saveDepth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    VISKORES_TEST_ASSERT(viskores::io::SavePNG(path, saveDepth ? depth : color, Width, Height) == 0,
                         "PNG encoding failed: ",
                         path);
    // SavePNG reports encoding errors; also detect a failed file write.
    std::ifstream saved(path, std::ios::binary);
    VISKORES_TEST_ASSERT(saved.good() && saved.peek() == 137, "PNG was not written: ", path);
    std::cout << "Saved " << path << '\n';
  }
}

void CheckCrop(const Image& full, const Image& crop, float colorTolerance = 1.e-3f)
{
  float maxColorError = 0.f;
  double totalColorError = 0.;
  unsigned int colorMismatches = 0;
  // Integer-edge sampling: every other cropped pixel coincides with a full-image pixel.
  for (unsigned int y = 0; y < Height; y += 2)
    for (unsigned int x = 0; x < Width; x += 2)
    {
      const auto a = (Height / 4 + y / 2) * Width + Width / 4 + x / 2;
      const auto b = y * Width + x;
      VISKORES_TEST_ASSERT(std::isfinite(full.Depth[a]) == std::isfinite(crop.Depth[b]),
                           "Cropped image changed hit validity");
      if (std::isfinite(full.Depth[a]))
        VISKORES_TEST_ASSERT(test_equal(full.Depth[a], crop.Depth[b], 1.e-4f),
                             "Cropped image changed camera distance");
      for (int c = 0; c < 4; ++c)
      {
        maxColorError = std::max(maxColorError, std::abs(full.Color[a][c] - crop.Color[b][c]));
        totalColorError += std::abs(full.Color[a][c] - crop.Color[b][c]);
      }
      if (!test_equal(full.Color[a], crop.Color[b], colorTolerance))
        ++colorMismatches;
    }
  std::cout << "Crop comparison: " << colorMismatches << " color mismatches; maximum error "
            << maxColorError << '\n';
  VISKORES_TEST_ASSERT(colorMismatches == 0, "Cropped image changed color");
  VISKORES_TEST_ASSERT(totalColorError / (Width * Height) < 1.e-4,
                       "Cropped image has a systematic color difference");
}

void CheckCubes(const Image& image, bool orthographic)
{
  const viskores::Vec3f_32 position(5.f, 4.f, 9.f);
  const auto forward = viskores::Normal(-position);
  const auto right = viskores::Normal(viskores::Cross(forward, viskores::Vec3f_32(0.f, 1.f, 0.f)));
  const auto up = viskores::Cross(right, forward);
  unsigned int hits[3] = {};
  unsigned int misses = 0;
  for (unsigned int y = 0; y < Height; ++y)
    for (unsigned int x = 0; x < Width; ++x)
    {
      const float u = 2.f * x / Width - 1.f, v = 2.f * y / Height - 1.f;
      const float scale = orthographic ? 3.6f : std::tan(0.65f / 2.f);
      const auto offset = right * (u * scale * Width / Height) + up * (v * scale);
      const auto origin = orthographic ? position + offset : position;
      const auto direction = orthographic ? forward : viskores::Normal(forward + offset);
      float nearest = viskores::Infinity32();
      int winner = -1;
      // Independent slab intersection against analytic boxes, not the triangle tracer.
      for (int cube = 0; cube < 3; ++cube)
      {
        float entry = 0.f, exit = viskores::Infinity32();
        for (int axis = 0; axis < 3; ++axis)
        {
          const float lower = CubeCenters[cube][axis] - 0.65f;
          const float upper = CubeCenters[cube][axis] + 0.65f;
          if (std::abs(direction[axis]) < 1.e-8f)
          {
            if (origin[axis] < lower || origin[axis] > upper)
              exit = -1.f;
          }
          else
          {
            const float a = (lower - origin[axis]) / direction[axis];
            const float b = (upper - origin[axis]) / direction[axis];
            entry = std::max(entry, std::min(a, b));
            exit = std::min(exit, std::max(a, b));
          }
        }
        if (entry <= exit)
        {
          const float distance = viskores::Magnitude(origin + entry * direction - position);
          if (distance < nearest)
          {
            nearest = distance;
            winner = cube;
          }
        }
      }
      const auto pixel = y * Width + x;
      if (winner < 0)
      {
        ++misses;
        VISKORES_TEST_ASSERT(image.Depth[pixel] == viskores::Infinity32(), "Expected box miss");
        VISKORES_TEST_ASSERT(test_equal(image.Color[pixel], Background), "Wrong background color");
      }
      else
      {
        ++hits[winner];
        VISKORES_TEST_ASSERT(test_equal(image.Depth[pixel], nearest, 1.e-4f),
                             "Rendered box depth differs from analytic intersection");
        const int channel = winner == 0 ? 2 : (winner == 1 ? 0 : 1);
        for (int c = 0; c < 3; ++c)
          if (c != channel)
            VISKORES_TEST_ASSERT(image.Color[pixel][channel] > image.Color[pixel][c],
                                 "Expected the winning cube's material color");
      }
    }
  VISKORES_TEST_ASSERT(hits[0] > 100 && hits[1] > 100 && hits[2] > 100 && misses > 100,
                       "Expected three visible cubes and background");
}

void OpaqueMaterialTests(anari_cpp::Device device)
{
  const viskores::Vec3f_32 vertices[] = {
    { -1.f, -1.f, 0.f }, { 1.f, -1.f, 0.f }, { 1.f, 1.f, 0.f }, { -1.f, 1.f, 0.f }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  const viskores::Vec3f_32 vertexColors[] = {
    { 1.f, 0.1f, 0.1f }, { 0.1f, 1.f, 0.1f }, { 0.1f, 0.1f, 1.f }, { 1.f, 1.f, 0.1f }
  };
  const viskores::Vec3f_32 cellColors[] = { { 0.9f, 0.2f, 0.1f }, { 0.1f, 0.6f, 0.9f } };
  viskores::Vec4f_32 vertexRGBA[4], cellRGBA[2];
  for (int i = 0; i < 4; ++i)
    vertexRGBA[i] = { vertexColors[i][0], vertexColors[i][1], vertexColors[i][2], i / 3.f };
  for (int i = 0; i < 2; ++i)
    cellRGBA[i] = { cellColors[i][0], cellColors[i][1], cellColors[i][2], 0.f };
  const char* names[] = { "white-reference",      "default",           "constant-opaque",
                          "vertex-rgb",           "cell-rgb",          "vertex-rgba-opaque",
                          "cell-rgba-opaque",     "missing-attribute", "named-vertex-attribute",
                          "named-cell-attribute", "sampler-opaque",    "opacity-attribute-opaque",
                          "short-attribute" };
  Image reference;
  for (int scene = 0; scene < 13; ++scene)
  {
    auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
    anari_cpp::setParameterArray1D(device, geometry, "vertex.position", vertices, 4);
    anari_cpp::setParameterArray1D(device, geometry, "primitive.index", indices, 2);
    auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
    if (scene == 0)
      anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(1.f));
    else if (scene == 2 || scene == 11)
      anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(0.2f, 0.6f, 0.4f));
    if (scene == 2 || scene == 5 || scene == 6)
      anari_cpp::setParameter(device, material, "opacity", 0.f);
    if (scene == 3 || scene == 4 || scene == 5 || scene == 6 || scene == 12)
      anari_cpp::setParameter(device, material, "color", "color");
    if (scene == 3)
    {
      // Vertex attributes take precedence when the primitive color is also present.
      anari_cpp::setParameterArray1D(device, geometry, "vertex.color", vertexColors, 4);
      anari_cpp::setParameterArray1D(device, geometry, "primitive.color", cellColors, 2);
    }
    if (scene == 4)
      anari_cpp::setParameterArray1D(device, geometry, "primitive.color", cellColors, 2);
    if (scene == 5)
      anari_cpp::setParameterArray1D(device, geometry, "vertex.color", vertexRGBA, 4);
    if (scene == 6)
      anari_cpp::setParameterArray1D(device, geometry, "primitive.color", cellRGBA, 2);
    if (scene == 7)
      anari_cpp::setParameter(device, material, "color", "attribute3");
    if (scene == 8)
    {
      anari_cpp::setParameter(device, material, "color", "attribute0");
      anari_cpp::setParameterArray1D(device, geometry, "vertex.attribute0", vertexColors, 4);
    }
    if (scene == 9)
    {
      anari_cpp::setParameter(device, material, "color", "attribute1");
      anari_cpp::setParameterArray1D(device, geometry, "primitive.attribute1", cellRGBA, 2);
    }
    if (scene == 10)
    {
      const float coordinates[] = { 0.5f, 0.5f, 0.5f, 0.5f };
      anari_cpp::setParameterArray1D(device, geometry, "vertex.attribute2", coordinates, 4);
      const viskores::Vec4f_32 texels[] = { { 0.25f, 0.5f, 0.75f, 0.f },
                                            { 0.25f, 0.5f, 0.75f, 0.f } };
      auto image = anari_cpp::newArray1D(device, texels, 2);
      auto sampler = anari_cpp::newObject<anari_cpp::Sampler>(device, "image1D");
      anari_cpp::setParameter(device, sampler, "inAttribute", "attribute2");
      anari_cpp::setAndReleaseParameter(device, sampler, "image", image);
      anari_cpp::commitParameters(device, sampler);
      anari_cpp::setAndReleaseParameter(device, material, "color", sampler);
      anari_cpp::setParameter(device, material, "opacity", 0.f);
    }
    if (scene == 11)
    {
      anari_cpp::setParameter(device, material, "alphaMode", "opaque");
      const float opacity[] = { 0.f, 0.f };
      anari_cpp::setParameterArray1D(device, geometry, "primitive.attribute1", opacity, 2);
      anari_cpp::setParameter(device, material, "opacity", "attribute1");
    }
    if (scene == 12)
      anari_cpp::setParameterArray1D(device, geometry, "vertex.color", vertexColors, 3);
    anari_cpp::commitParameters(device, geometry);
    anari_cpp::commitParameters(device, material);
    auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
    anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
    anari_cpp::setAndReleaseParameter(device, surface, "material", material);
    anari_cpp::commitParameters(device, surface);
    auto world = anari_cpp::newObject<anari_cpp::World>(device);
    anari_cpp::setParameterArray1D(device, world, "surface", &surface, 1);
    anari_cpp::commitParameters(device, world);
    const auto image =
      Render(device, world, true, false, { 0.f, 0.f, 3.f }, { 0.f, 0.f, -1.f }, 3.f);
    SaveImages(image, std::string("material-") + names[scene], 2.5f, 4.f);
    if (scene == 0)
      reference = image;
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const auto pixel = y * Width + x;
        const float depth = reference.Depth[pixel];
        VISKORES_TEST_ASSERT(image.Depth[pixel] == depth ||
                               (std::isfinite(depth) && test_equal(image.Depth[pixel], depth)),
                             "Opaque material coloring changed hit validity or depth: ",
                             names[scene]);
        if (!std::isfinite(depth))
          continue;
        const float px = (2.f * x / Width - 1.f) * 2.f;
        const float py = (2.f * y / Height - 1.f) * 1.5f;
        // The diagonal belongs to either primitive; vertex interpolation is continuous there.
        if ((scene == 4 || scene == 6 || scene == 9) && std::abs(px - py) < 1.e-5f)
          continue;
        viskores::Vec3f_32 expected(0.8f);
        if (scene == 0)
          expected = viskores::Vec3f_32(1.f);
        else if (scene == 2 || scene == 11)
          expected = { 0.2f, 0.6f, 0.4f };
        else if (scene == 3 || scene == 5 || scene == 8)
        {
          if (py <= px)
            expected = vertexColors[0] * ((1.f - px) / 2.f) + vertexColors[1] * ((px - py) / 2.f) +
              vertexColors[2] * ((py + 1.f) / 2.f);
          else
            expected = vertexColors[0] * ((1.f - py) / 2.f) + vertexColors[2] * ((px + 1.f) / 2.f) +
              vertexColors[3] * ((py - px) / 2.f);
        }
        else if (scene == 4 || scene == 6 || scene == 9)
          expected = cellColors[py <= px ? 0 : 1];
        else if (scene == 10)
          expected = { 0.25f, 0.5f, 0.75f };
        for (int c = 0; c < 3; ++c)
          VISKORES_TEST_ASSERT(
            test_equal(image.Color[pixel][c], reference.Color[pixel][c] * expected[c], 1.e-4f),
            "Wrong opaque color: ",
            names[scene],
            ", pixel ",
            pixel);
        VISKORES_TEST_ASSERT(image.Color[pixel][3] == 1.f, "Opaque alpha must remain one");
      }
    anari_cpp::release(device, world);
    anari_cpp::release(device, surface);
  }
}

void RunTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Image regressions use the Viskores pixel sampling convention");
  auto device = loadANARIDevice();
  {
    auto world = anari_cpp::newObject<anari_cpp::World>(device);
    const anari_cpp::Surface cubes[] = { MakeCube(device, 0),
                                         MakeCube(device, 1),
                                         MakeCube(device, 2) };
    anari_cpp::setParameterArray1D(device, world, "surface", cubes, 3);
    anari_cpp::commitParameters(device, world);
    const viskores::Vec3f_32 position(5.f, 4.f, 9.f);
    for (bool orthographic : { false, true })
    {
      const std::string name = orthographic ? "orthographic" : "perspective";
      const auto image = Render(device, world, orthographic, false, position, -position, 7.2f);
      SaveImages(image, name, 8.5f, 14.f);
      CheckCubes(image, orthographic);
      if (orthographic)
      {
        const auto crop = Render(device, world, true, true, position, -position, 7.2f);
        SaveImages(crop, name + "-crop", 8.5f, 14.f);
        CheckCrop(image, crop);
      }
    }
    for (auto cube : cubes)
      anari_cpp::release(device, cube);
    anari_cpp::release(device, world);
  }
  {
    viskores::source::Tangle source;
    source.SetPointDimensions({ 32 });
    const auto data = source.Execute();
    viskores::interop::anari::ANARIMapperVolume mapper(
      device, { data.GetCellSet(), data.GetCoordinateSystem(), data.GetField("tangle") });
    // Resolve the Tangle's interior with a smooth 256-entry transfer function.
    // Values outside [0,5] have zero opacity, exposing the internal structure.
    auto colorArray = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC3, 256);
    auto opacityArray = anari_cpp::newArray1D(device, ANARI_FLOAT32, 256);
    auto* colors = anari_cpp::map<viskores::Vec3f_32>(device, colorArray);
    auto* opacities = anari_cpp::map<float>(device, opacityArray);
    for (int i = 0; i < 256; ++i)
    {
      const float t = i / 255.f;
      colors[i] = viskores::Vec3f_32(0.1f + 0.9f * t, 0.7f, 1.f - 0.8f * t);
      const float offset = (5.f * t - 1.f) / 0.5f;
      opacities[i] = (i == 0 || i == 255) ? 0.f : 0.9f * std::exp(-offset * offset);
    }
    anari_cpp::unmap(device, colorArray);
    anari_cpp::unmap(device, opacityArray);
    mapper.SetANARIColorMap(colorArray, opacityArray, true);
    mapper.SetANARIColorMapValueRange(viskores::Vec2f_32(0.f, 5.f));
    auto volume = mapper.GetANARIVolume();
    anari_cpp::setParameter(device, volume, "unitDistance", 0.1f);
    anari_cpp::commitParameters(device, volume);
    auto world = anari_cpp::newObject<anari_cpp::World>(device);
    anari_cpp::setParameterArray1D(device, world, "volume", &volume, 1);
    anari_cpp::commitParameters(device, world);
    const viskores::Vec3f_32 position(2.f, 1.7f, 2.3f);
    const auto direction = viskores::Vec3f_32(0.5f) - position;
    const auto image = Render(device, world, true, false, position, direction, 1.8f);
    SaveImages(image, "orthographic-volume", 1.5f, 4.5f);
    const auto crop = Render(device, world, true, true, position, direction, 1.8f);
    SaveImages(crop, "orthographic-volume-crop", 1.5f, 4.5f);
    // Integration and discrete transfer-function lookup can amplify small
    // floating-point ray differences. Also bound the mean error in CheckCrop.
    CheckCrop(image, crop, 1.e-2f);
    unsigned int visible = 0, background = 0, hits = 0, misses = 0;
    for (std::size_t i = 0; i < image.Depth.size(); ++i)
    {
      if (std::isfinite(image.Depth[i]))
        ++hits;
      else
        ++misses;
      if (!test_equal(image.Color[i], Background, 1.e-3f))
        ++visible;
      else
        ++background;
    }
    VISKORES_TEST_ASSERT(visible > 100 && background > 100 && hits > 100 && misses > 100,
                         "Expected visible volume, finite entry depths, and background misses");
    anari_cpp::release(device, world);
  }
  OpaqueMaterialTests(device);
  anari_cpp::release(device, device);
}
} // namespace

int UnitTestANARIRenderImages(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
