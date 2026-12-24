//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include "ANARITestCommon.h"
#include <viskores/io/FileUtils.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <vector>

namespace
{
constexpr unsigned int Width = 48, Height = 24;

struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};

// Owned ANARI storage avoids tying spatial-field lifetime to a mapper or a
// temporary host array. The scalar varies only with z, so x partitions must
// reproduce the same medium, including for a nonuniform transfer function.
anari_cpp::Volume MakeVolume(anari_cpp::Device device,
                             float lowerX,
                             float upperX,
                             bool varying = false,
                             float lowerZ = 0.f,
                             float upperZ = 1.f)
{
  auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(device, data);
  for (int i = 0; i < 8; ++i)
    values[i] = varying ? float(i / 4) : 0.5f;
  anari_cpp::unmap(device, data);
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "structuredRegular");
  anari_cpp::setAndReleaseParameter(device, field, "data", data);
  anari_cpp::setParameter(device, field, "origin", viskores::Vec3f_32(lowerX, -1.f, lowerZ));
  anari_cpp::setParameter(
    device, field, "spacing", viskores::Vec3f_32(upperX - lowerX, 2.f, upperZ - lowerZ));
  anari_cpp::commitParameters(device, field);
  auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  if (varying)
  {
    const viskores::Vec3f_32 colors[] = { { 0.f, 0.f, 1.f }, { 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f } };
    const float opacities[] = { 0.05f, 0.35f, 0.1f };
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::setParameterArray1D(device, volume, "opacity", opacities, 3);
  }
  else
  {
    anari_cpp::setParameter(device, volume, "color", viskores::Vec3f_32(1.f, 0.f, 0.f));
    anari_cpp::setParameter(device, volume, "opacity", 0.2f);
  }
  anari_cpp::commitParameters(device, volume);
  return volume;
}

Image Render(anari_cpp::Device device,
             anari_cpp::Frame frame,
             anari_cpp::World world,
             const std::vector<anari_cpp::Volume>& volumes)
{
  if (volumes.empty())
    anari_cpp::unsetParameter(device, world, "volume");
  else
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  anari_cpp::commitParameters(device, world);
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  VISKORES_TEST_ASSERT(color.data && depth.data && color.width == Width && color.height == Height &&
                         depth.width == Width && depth.height == Height,
                       "Missing volume sampling channels");
  Image image{ { color.data, color.data + Width * Height },
               { depth.data, depth.data + Width * Height } };
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  return image;
}

void CheckEqual(const Image& expected, const Image& actual)
{
  for (std::size_t i = 0; i < expected.Colors.size(); ++i)
  {
    VISKORES_TEST_ASSERT(test_equal(expected.Colors[i], actual.Colors[i], 2.e-5f),
                         "Volume color differs at pixel ",
                         i);
    VISKORES_TEST_ASSERT(expected.Depths[i] == actual.Depths[i] ||
                           (std::isfinite(expected.Depths[i]) &&
                            test_equal(expected.Depths[i], actual.Depths[i], 1.e-5f)),
                         "Volume hit mask or entry depth differs at pixel ",
                         i);
  }
}

void SetStep(anari_cpp::Device device, anari_cpp::Volume volume, float step)
{
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  anari_cpp::commitParameters(device, volume);
}

void CheckConstant(const Image& image, float expectedAlpha)
{
  std::size_t hits = 0, misses = 0;
  for (std::size_t i = 0; i < image.Colors.size(); ++i)
  {
    const auto color = image.Colors[i];
    if (std::isfinite(image.Depths[i]))
    {
      ++hits;
      VISKORES_TEST_ASSERT(std::abs(color[3] - expectedAlpha) < 2.e-5f,
                           "Wrong integrated opacity: expected ",
                           expectedAlpha,
                           ", got ",
                           color[3]);
      VISKORES_TEST_ASSERT(
        test_equal(color, viskores::Vec4f_32(expectedAlpha, 0.f, 0.f, expectedAlpha), 2.e-5f),
        "Expected premultiplied constant red medium");
    }
    else
    {
      ++misses;
      VISKORES_TEST_ASSERT(test_equal(color, viskores::Vec4f_32(0.f)),
                           "Miss must preserve transparent background");
    }
  }
  VISKORES_TEST_ASSERT(hits > 0 && misses > 0, "Fixture must contain hits and misses");
}

// Orthographic rays travel along -z through a unit-thick slab. The scalar
// s = (x + 1) / 2 varies across the image and is constant along each ray.
bool CheckTransferFunctionRamp(anari_cpp::Device device,
                               anari_cpp::Frame frame,
                               anari_cpp::World world)
{
  auto volume = MakeVolume(device, -1.f, 1.f);
  auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(device, data);
  for (int i = 0; i < 8; ++i)
    values[i] = float(i % 2);
  anari_cpp::unmap(device, data);
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "structuredRegular");
  anari_cpp::setAndReleaseParameter(device, field, "data", data);
  anari_cpp::setParameter(device, field, "origin", viskores::Vec3f_32(-1.f, -1.f, 0.f));
  anari_cpp::setParameter(device, field, "spacing", viskores::Vec3f_32(2.f, 2.f, 1.f));
  anari_cpp::commitParameters(device, field);
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);

  constexpr float tolerance = 2.e-5f;
  bool ok = true;
  for (int entries : { 2, 17 })
  {
    // The dense table represents the same linear functions and puts a knot at
    // every test scalar, providing a control for lookup between table entries.
    std::vector<viskores::Vec3f_32> colors;
    std::vector<float> opacities;
    for (int i = 0; i < entries; ++i)
    {
      const float scalar = float(i) / float(entries - 1);
      colors.emplace_back(scalar, 0.f, 1.f - scalar);
      opacities.push_back(0.2f + 0.6f * scalar);
    }
    for (bool opacityRamp : { false, true })
    {
      if (opacityRamp)
      {
        anari_cpp::setParameter(device, volume, "color", viskores::Vec3f_32(1.f, 0.f, 0.f));
        anari_cpp::setParameterArray1D(device, volume, "opacity", opacities.data(), entries);
      }
      else
      {
        anari_cpp::setParameterArray1D(device, volume, "color", colors.data(), entries);
        anari_cpp::setParameter(device, volume, "opacity", 0.36f);
      }
      for (float unitDistance : { 0.5f, 2.f })
      {
        anari_cpp::setParameter(device, volume, "unitDistance", unitDistance);
        for (float step : { 0.25f, 0.125f })
        {
          SetStep(device, volume, step);
          const auto image = Render(device, frame, world, { volume });
          float maxColorError = 0.f, maxAlphaError = 0.f;
          for (unsigned int column : { 15u, 18u, 24u, 30u, 33u })
          {
            // The probe camera spans [-2, 2] with 48 rays at integer pixel coordinates.
            const float scalar = float(column - 12u) / 24.f;
            const auto pixel = (Height / 2) * Width + column;
            const auto actual = image.Colors[pixel];
            VISKORES_TEST_ASSERT(std::isfinite(image.Depths[pixel]) && actual[3] > 0.f,
                                 "Ramp probe must hit the slab at column ",
                                 column);
            const auto expectedColor = opacityRamp ? viskores::Vec3f_32(1.f, 0.f, 0.f)
                                                   : viskores::Vec3f_32(scalar, 0.f, 1.f - scalar);
            const float unitOpacity = opacityRamp ? 0.2f + 0.6f * scalar : 0.36f;
            // Composing 1 / step equal samples leaves transmittance
            // (1 - unitOpacity)^(1 / unitDistance) through the unit slab.
            const float expectedAlpha = 1.f - std::pow(1.f - unitOpacity, 1.f / unitDistance);
            for (int c = 0; c < 3; ++c)
              maxColorError =
                std::max(maxColorError, std::abs(actual[c] / actual[3] - expectedColor[c]));
            maxAlphaError = std::max(maxAlphaError, std::abs(actual[3] - expectedAlpha));
            if (scalar == 0.5f)
              std::cout << "Ramp midpoint: " << (opacityRamp ? "opacity" : "color")
                        << ", entries=" << entries << ", step=" << step
                        << ", unitDistance=" << unitDistance << ", measured=" << actual
                        << ", expected="
                        << viskores::Vec4f_32(expectedColor[0] * expectedAlpha,
                                              expectedColor[1] * expectedAlpha,
                                              expectedColor[2] * expectedAlpha,
                                              expectedAlpha)
                        << '\n';
          }
          std::cout << "Ramp errors: " << (opacityRamp ? "opacity" : "color")
                    << ", entries=" << entries << ", step=" << step
                    << ", unitDistance=" << unitDistance << ", max RGB=" << maxColorError
                    << ", max alpha=" << maxAlphaError << '\n';
          ok = ok && maxColorError < tolerance && maxAlphaError < tolerance;
        }
      }
    }
  }
  // The tables have different knot positions. At s = 1/4 the RGBA
  // lookup gives (0.5, 0, 0.5, 0.4), and the opacity table gives 0.35.
  const viskores::Vec4f_32 rgba[] = { { 0.f, 0.f, 1.f, 0.2f },
                                      { 1.f, 0.f, 0.f, 0.6f },
                                      { 0.f, 1.f, 0.f, 0.4f } };
  const float opacity[] = { 0.2f, 0.8f };
  anari_cpp::setParameterArray1D(device, volume, "color", rgba, 3);
  anari_cpp::setParameterArray1D(device, volume, "opacity", opacity, 2);
  anari_cpp::setParameter(device, volume, "unitDistance", 0.5f);
  SetStep(device, volume, 0.125f);
  const auto mixed = Render(device, frame, world, { volume });
  const auto actual = mixed.Colors[(Height / 2) * Width + 18u];
  const float alpha = 1.f - std::pow(1.f - 0.4f * 0.35f, 2.f);
  const viskores::Vec4f_32 expected(0.5f * alpha, 0.f, 0.5f * alpha, alpha);
  std::cout << "RGBA with independent opacity table: measured=" << actual
            << ", expected=" << expected << '\n';
  ok = ok && test_equal(actual, expected, tolerance);
  anari_cpp::release(device, volume);
  return ok;
}

void CheckFullOpacity(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  auto volume = MakeVolume(device, -1.f, 1.f);
  const float opacity[] = { 0.f, 1.f };
  const float range[] = { 0.f, 0.5f };
  anari_cpp::setParameterArray1D(device, volume, "opacity", opacity, 2);
  anari_cpp::setParameter(device, volume, "valueRange", ANARI_FLOAT32_BOX1, range);
  // The slab's constant scalar 0.5 selects the opaque endpoint. A nonzero
  // sample interval must give alpha 1 even when it is shorter than unitDistance.
  for (float unitDistance : { 0.5f, 2.f })
  {
    anari_cpp::setParameter(device, volume, "unitDistance", unitDistance);
    for (float step : { 0.25f, 0.125f })
    {
      SetStep(device, volume, step);
      CheckConstant(Render(device, frame, world, { volume }), 1.f);
    }
  }
  anari_cpp::release(device, volume);
  std::cout << "Full opacity: transfer-function endpoint produces opaque red for all hits\n";
}

void CheckParameter(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  auto volume = MakeVolume(device, -1.f, 1.f);
  const auto defaultImage = Render(device, frame, world, { volume });
  // Bounds are 2x2x1, so the historical diagonal/200 interval is exactly 0.015.
  SetStep(device, volume, 3.f / 200.f);
  CheckEqual(defaultImage, Render(device, frame, world, { volume }));

  // Four samples, each representing 0.3 units, integrate this constant medium
  // over 1.2 units. This independently observes both stepping and opacity
  // correction; a silently ignored parameter would instead yield alpha ~0.2.
  SetStep(device, volume, 0.3f);
  const auto coarse = Render(device, frame, world, { volume });
  CheckConstant(coarse, 1.f - std::pow(0.8f, 1.2f));
  SetStep(device, volume, 0.25f);
  const auto fine = Render(device, frame, world, { volume });
  CheckConstant(fine, 0.2f);
  for (std::size_t i = 0; i < fine.Depths.size(); ++i)
    VISKORES_TEST_ASSERT(fine.Depths[i] == coarse.Depths[i],
                         "Sample distance must not change geometric entry depth");
  anari_cpp::unsetParameter(device, volume, "viskores.sampleDistance");
  anari_cpp::commitParameters(device, volume);
  CheckEqual(defaultImage, Render(device, frame, world, { volume }));
  for (float fallback : { 0.f, -0.1f })
  {
    SetStep(device, volume, fallback);
    CheckEqual(defaultImage, Render(device, frame, world, { volume }));
  }
  anari_cpp::release(device, volume);
  std::cout << "Sample distance: default, explicit, updates, reset and nonpositive fallback pass\n";
}

void CheckPartitions(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  for (bool varying : { false, true })
  {
    auto whole = MakeVolume(device, -1.75f, 0.875f, varying);
    // Unequal local bounds give different diagonal/200 defaults. The shared
    // x boundary avoids pixel centers, so no ray is owned by both domains.
    auto left = MakeVolume(device, -1.75f, -0.1875f, varying);
    auto right = MakeVolume(device, -0.1875f, 0.875f, varying);
    for (float step : { 0.3f, 0.125f })
    {
      for (auto volume : { whole, left, right })
        SetStep(device, volume, step);
      const auto reference = Render(device, frame, world, { whole });
      CheckEqual(reference, Render(device, frame, world, { left, right }));
      CheckEqual(reference, Render(device, frame, world, { right, left }));
      if (!varying)
        CheckConstant(reference, 1.f - std::pow(0.8f, step == 0.3f ? 1.2f : 1.f));
    }
    for (auto volume : { whole, left, right })
      anari_cpp::release(device, volume);
  }

  // Disconnected intervals use one ray-origin sampling lattice. At spacing
  // 0.25 these intervals contain six samples in total, representing 1.5 units;
  // restarting at each domain entry would incorrectly count seven samples.
  auto front = MakeVolume(device, -1.f, 1.f, false, 0.6f, 1.4f);
  auto back = MakeVolume(device, -1.f, 1.f, false, -0.8f, -0.2f);
  SetStep(device, front, 0.25f);
  SetStep(device, back, 0.25f);
  const auto segments = Render(device, frame, world, { front, back });
  CheckConstant(segments, 1.f - std::pow(0.8f, 1.5f));
  CheckEqual(segments, Render(device, frame, world, { back, front }));

  // Colored segments must match analytic front-over-back composition in both
  // enumerations. This promotes the former ordering diagnostic to a regression.
  anari_cpp::setParameter(device, back, "color", viskores::Vec3f_32(0.f, 0.f, 1.f));
  anari_cpp::commitParameters(device, back);
  const auto frontOnly = Render(device, frame, world, { front });
  const auto backOnly = Render(device, frame, world, { back });
  const auto frontFirst = Render(device, frame, world, { front, back });
  const auto backFirst = Render(device, frame, world, { back, front });
  float orderError = 0.f, frontFirstError = 0.f, backFirstError = 0.f;
  for (std::size_t i = 0; i < frontFirst.Colors.size(); ++i)
  {
    const auto expected = frontOnly.Colors[i] + backOnly.Colors[i] * (1.f - frontOnly.Colors[i][3]);
    VISKORES_TEST_ASSERT(frontFirst.Depths[i] == backFirst.Depths[i],
                         "Enumeration must preserve nearest volume-entry depth");
    VISKORES_TEST_ASSERT(test_equal(frontFirst.Colors[i][3], backFirst.Colors[i][3], 2.e-5f),
                         "Enumeration must preserve total constant-medium opacity");
    for (int c = 0; c < 3; ++c)
    {
      orderError = std::max(orderError, std::abs(frontFirst.Colors[i][c] - backFirst.Colors[i][c]));
      frontFirstError = std::max(frontFirstError, std::abs(frontFirst.Colors[i][c] - expected[c]));
      backFirstError = std::max(backFirstError, std::abs(backFirst.Colors[i][c] - expected[c]));
    }
  }
  CheckEqual(frontFirst, backFirst);
  VISKORES_TEST_ASSERT(frontFirstError < 2.e-5f && backFirstError < 2.e-5f,
                       "Colored volumes must composite front to back");

  // Enumerating groups/instances must not reintroduce object-order dependence.
  anari_cpp::Instance instances[2];
  const anari_cpp::Volume volumes[] = { front, back };
  for (int i = 0; i < 2; ++i)
  {
    auto group = anari_cpp::newObject<anari_cpp::Group>(device);
    anari_cpp::setParameterArray1D(device, group, "volume", &volumes[i], 1);
    anari_cpp::commitParameters(device, group);
    instances[i] = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
    anari_cpp::setAndReleaseParameter(device, instances[i], "group", group);
    anari_cpp::commitParameters(device, instances[i]);
  }
  for (int order = 0; order < 2; ++order)
  {
    anari_cpp::setParameterArray1D(device, world, "instance", instances, 2);
    CheckEqual(frontFirst, Render(device, frame, world, {}));
    std::swap(instances[0], instances[1]);
  }
  anari_cpp::unsetParameter(device, world, "instance");
  anari_cpp::commitParameters(device, world);
  for (auto instance : instances)
    anari_cpp::release(device, instance);
  const auto path =
    viskores::cont::testing::Testing::WriteDirPath("interop/anari/volume-sampling-review.json");
  viskores::io::CreateDirectoriesFromFilePath(path);
  std::ofstream report(path);
  report << "{\n  \"colored_segment_order_max_rgb_difference\": " << orderError
         << ",\n  \"front_first_max_rgb_error\": " << frontFirstError
         << ",\n  \"back_first_max_rgb_error\": " << backFirstError
         << ",\n  \"requires_review\": " << (orderError > 2.e-5f ? "true" : "false") << "\n}\n";
  VISKORES_TEST_ASSERT(report.good(), "Cannot save volume ordering review measurements");
  std::cout << "Volume ordering regression: max RGB difference=" << orderError
            << ", front-first error=" << frontFirstError << ", back-first error=" << backFirstError
            << '\n';
  anari_cpp::release(device, front);
  anari_cpp::release(device, back);
  std::cout << "Volume domains: unequal x partitions, nonuniform transfer function, "
               "shared step and disconnected constant-medium segments pass\n";
}

void CheckOrderingViews(anari_cpp::Device device, anari_cpp::Frame frame, anari_cpp::World world)
{
  const anari_cpp::Volume volumes[] = { MakeVolume(device, -1.f, 1.f, false, 0.6f, 1.4f),
                                        MakeVolume(device, -1.5f, 0.5f, false, -0.3f, 0.2f),
                                        MakeVolume(device, -0.5f, 1.5f, false, -1.4f, -0.6f) };
  for (int i = 0; i < 3; ++i)
  {
    viskores::Vec3f_32 color(0.f);
    color[i] = 1.f;
    anari_cpp::setParameter(device, volumes[i], "color", color);
    SetStep(device, volumes[i], 0.125f);
  }
  for (bool orthographic : { false, true })
    for (int view = 0; view < 3; ++view)
    {
      auto camera = anari_cpp::newObject<anari_cpp::Camera>(
        device, orthographic ? "orthographic" : "perspective");
      const viskores::Vec3f_32 position = view == 0
        ? viskores::Vec3f_32(0.f, 0.f, 4.f)
        : (view == 1 ? viskores::Vec3f_32(0.f, 0.f, -4.f) : viskores::Vec3f_32(3.f, 0.f, 4.f));
      anari_cpp::setParameter(device, camera, "position", position);
      anari_cpp::setParameter(device, camera, "direction", -position);
      anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
      anari_cpp::setParameter(device, camera, "height", 3.f);
      anari_cpp::setParameter(device, camera, "aspect", 2.f);
      anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
      anari_cpp::commitParameters(device, camera);
      anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
      anari_cpp::commitParameters(device, frame);
      const std::array<Image, 3> isolated = { Render(device, frame, world, { volumes[0] }),
                                              Render(device, frame, world, { volumes[1] }),
                                              Render(device, frame, world, { volumes[2] }) };
      auto expected = isolated[0];
      std::size_t hits = 0;
      for (std::size_t pixel = 0; pixel < expected.Colors.size(); ++pixel)
      {
        std::array<int, 3> nearToFar = { 0, 1, 2 };
        std::sort(nearToFar.begin(),
                  nearToFar.end(),
                  [&](int a, int b)
                  { return isolated[a].Depths[pixel] < isolated[b].Depths[pixel]; });
        expected.Depths[pixel] = isolated[nearToFar[0]].Depths[pixel];
        expected.Colors[pixel] = viskores::Vec4f_32(0.f);
        for (int index : nearToFar)
          expected.Colors[pixel] +=
            isolated[index].Colors[pixel] * (1.f - expected.Colors[pixel][3]);
        hits += std::isfinite(expected.Depths[pixel]);
      }
      VISKORES_TEST_ASSERT(hits > 0, "Ordering view must see the test volumes");
      std::array<int, 3> order = { 0, 1, 2 };
      do
      {
        CheckEqual(
          expected,
          Render(
            device, frame, world, { volumes[order[0]], volumes[order[1]], volumes[order[2]] }));
      } while (std::next_permutation(order.begin(), order.end()));
    }

  // Coincident entries have no unique whole-segment physical ordering. Their
  // tie policy must nevertheless be canonical and independent of enumeration.
  auto red = MakeVolume(device, -1.f, 1.f);
  auto blue = MakeVolume(device, -1.f, 1.f);
  anari_cpp::setParameter(device, blue, "color", viskores::Vec3f_32(0.f, 0.f, 1.f));
  SetStep(device, red, 0.125f);
  SetStep(device, blue, 0.125f);
  CheckEqual(Render(device, frame, world, { red, blue }),
             Render(device, frame, world, { blue, red }));
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
  anari_cpp::release(device, red);
  anari_cpp::release(device, blue);
  std::cout << "Volume ordering: all 6 permutations in 6 camera views and equal-entry ties pass\n";
}

void RunTests()
{
  const char* library = std::getenv("VISKORES_TEST_ANARI_LIBRARY");
  if (library && std::string(library) != "viskores")
    VISKORES_TEST_SKIP("Volume sampling regression targets the Viskores device extension");
  const bool probe = std::getenv("VISKORES_TEST_VOLUME_RAMP") != nullptr;
  auto device = loadANARIDevice();
  auto camera = anari_cpp::newObject<anari_cpp::Camera>(device, "orthographic");
  anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, 4.f));
  anari_cpp::setParameter(device, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", 2.f);
  anari_cpp::setParameter(device, camera, "aspect", 2.f);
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
  anari_cpp::setParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  const bool rampMatches = CheckTransferFunctionRamp(device, frame, world);
  if (!probe)
  {
    anari_cpp::setParameter(device, camera, "height", 3.f);
    anari_cpp::commitParameters(device, camera);
    CheckFullOpacity(device, frame, world);
    CheckParameter(device, frame, world);
    CheckPartitions(device, frame, world);
    CheckOrderingViews(device, frame, world);
  }
  anari_cpp::release(device, camera);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, device);
  VISKORES_TEST_ASSERT(rampMatches, "Analytic transfer-function ramp does not match");
}
}

int UnitTestANARIVolumeSampling(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
