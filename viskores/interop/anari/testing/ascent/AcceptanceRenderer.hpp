//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#pragma once

// Acceptance-only hook for Ascent cc9980b. Scene mapping follows the f5ed5a9
// ANARIRenderer prototype; this hook is Serial only and is not a public backend.
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <viskores/Matrix.h>
#include <viskores/interop/anari/ANARILoadDevice.h>
#include <viskores/interop/anari/ANARIMapperTriangles.h>
#include <viskores/interop/anari/ANARIMapperVolume.h>
#include <viskores/interop/anari/ANARIScene.h>
#include <viskores/io/FileUtils.h>
#include <vtkh/DataSet.hpp>
#include <vtkh/rendering/Render.hpp>

namespace vtkh_acceptance
{
inline bool UseANARI()
{
  const char* value = std::getenv("ASCENT_ACCEPTANCE_ANARI");
  return value && std::string(value) == "1";
}

inline void Capture(std::vector<vtkh::Render>& renders, const std::string& renderer)
{
  const char* directory = std::getenv("ASCENT_ACCEPTANCE_CAPTURE");
  if (!directory)
    return;
  for (auto& render : renders)
  {
    auto& canvas = render.GetCanvas();
    const auto prefix =
      viskores::io::MergePaths(directory, viskores::io::Filename(render.GetImageName()));
    viskores::io::CreateDirectoriesFromFilePath(prefix + ".json");
    std::ofstream metadata(prefix + ".json");
    metadata << "{\"width\":" << canvas.GetWidth() << ",\"height\":" << canvas.GetHeight()
             << ",\"renderer\":\"" << renderer << "\",\"backend\":\""
             << (UseANARI() ? "ANARI-viskores" : "VTKh-viskores") << "\"}\n";
    const auto color = canvas.GetColorBuffer().ReadPortal();
    const auto depth = canvas.GetDepthBuffer().ReadPortal();
    const auto distance = canvas.GetDistancesToCamera().ReadPortal();
    std::ofstream colors(prefix + ".color.f32", std::ios::binary);
    std::ofstream depths(prefix + ".projected.f32", std::ios::binary);
    std::ofstream distances(prefix + ".distance.f32", std::ios::binary);
    for (viskores::Id i = 0; i < color.GetNumberOfValues(); ++i)
    {
      const auto c = color.Get(i);
      const auto z = depth.Get(i);
      const auto d = distance.Get(i);
      colors.write(reinterpret_cast<const char*>(&c), sizeof(c));
      depths.write(reinterpret_cast<const char*>(&z), sizeof(z));
      distances.write(reinterpret_cast<const char*>(&d), sizeof(d));
    }
    if (!metadata || !colors || !depths || !distances)
      throw std::runtime_error("Cannot save acceptance frame");
  }
}

inline void Render(vtkh::DataSet* input,
                   const std::string& field,
                   const viskores::cont::ColorTable& sourceTable,
                   const viskores::Range& range,
                   std::vector<vtkh::Render>& renders,
                   bool volume)
{
#ifdef VTKH_PARALLEL
  throw std::runtime_error("The acceptance hook is Serial only");
#endif
  auto device = viskores::interop::anari::ANARILoadDevice("viskores");
  if (!device)
    throw std::runtime_error("ANARI-Viskores device not loaded");
  std::cout << "ASCENT_ACCEPTANCE backend=ANARI-viskores field=" << field
            << " domains=" << input->GetNumberOfDomains() << " volume=" << volume << '\n';
  {
    viskores::interop::anari::ANARIScene scene(device);
    auto table = sourceTable;
    table = table.MakeDeepCopy();
    table.RescaleToRange(range);
    viskores::cont::ArrayHandle<viskores::Vec4ui_8> samples;
    table.Sample(1024, samples);
    const auto sampled = samples.ReadPortal();
    const auto bounds = input->GetGlobalBounds();
    // The table passed by VTK-h has already been alpha-corrected for 100
    // samples. The device uses 200 intervals; this half-step unit distance
    // preserves total opacity across the denser sampling.
    const float unitDistance =
      static_cast<float>(viskores::Magnitude(bounds.MaxCorner() - bounds.MinCorner()) / 100.);
    for (int i = 0; i < input->GetNumberOfDomains(); ++i)
    {
      const auto& domain = input->GetDomain(i);
      if (!domain.HasField(field) || domain.GetNumberOfCells() == 0)
        continue;
      viskores::interop::anari::ANARIActor actor(
        domain.GetCellSet(), domain.GetCoordinateSystem(), domain.GetField(field));
      viskores::interop::anari::ANARIMapper* mapper;
      if (volume)
        mapper = &scene.AddMapper(viskores::interop::anari::ANARIMapperVolume(
          device, actor, "volume" + std::to_string(i), table));
      else
        mapper = &scene.AddMapper(viskores::interop::anari::ANARIMapperTriangles(
          device, actor, "surface" + std::to_string(i), table));
      auto colors = anari_cpp::newArray1D(device, ANARI_FLOAT32_VEC4, 1024);
      auto* values = anari_cpp::map<viskores::Vec4f_32>(device, colors);
      for (int j = 0; j < 1024; ++j)
        values[j] = viskores::Vec4f_32(sampled.Get(j)) / 255.f;
      anari_cpp::unmap(device, colors);
      const float one = 1.f;
      auto opacity = anari_cpp::newArray1D(device, &one, 1);
      mapper->SetANARIColorMap(colors, opacity, true);
      // Mapper attributes retain raw scalar values. All domains use the same
      // explicit scene range, including when their local ranges differ.
      mapper->SetANARIColorMapValueRange(
        viskores::Vec2f_32(static_cast<float>(range.Min), static_cast<float>(range.Max)));
      if (volume)
      {
        auto object = mapper->GetANARIVolume();
        anari_cpp::setParameter(device, object, "unitDistance", unitDistance);
        anari_cpp::setParameter(device, object, "viskores.sampleDistance", unitDistance);
        anari_cpp::commitParameters(device, object);
      }
    }
    for (auto& render : renders)
    {
      auto& canvas = render.GetCanvas();
      const auto& original = render.GetCamera();
      const int fullWidth = static_cast<int>(canvas.GetWidth());
      const int fullHeight = static_cast<int>(canvas.GetHeight());
      int width = fullWidth, height = fullHeight, offsetX = 0, offsetY = 0;
      auto mapped = original;
      if (original.GetMode() == viskores::rendering::Camera::Mode::TwoD)
      {
        auto native = original.CreateRaytracingCamera(width, height);
        viskores::rendering::raytracing::Ray<viskores::Float32> rays;
        native.CreateRays(rays, viskores::Bounds());
        width = native.GetSubsetWidth();
        height = native.GetSubsetHeight();
        offsetX = native.GetSubsetMinX();
        offsetY = native.GetSubsetMinY();
        if (width < 1 || height < 1)
          continue;
        const auto first = rays.Origin.ReadPortal().Get(0);
        const auto view = original.GetViewRange2D();
        float l, r, b, t;
        native.GetViewport(l, r, b, t);
        const float spanX = float(view.X.Length()) * width / (fullWidth * (r - l) / 2.f);
        const float spanY = float(view.Y.Length()) * height / (fullHeight * (t - b) / 2.f);
        mapped.SetPosition(viskores::Vec3f_32(first[0] + spanX / 2.f, first[1] + spanY / 2.f, 1.f));
        mapped.SetLookAt(mapped.GetPosition() + viskores::Vec3f_32(0.f, 0.f, -1.f));
        mapped.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));
        mapped.SetOrthographicHeight(spanY);
        mapped.SetAspectRatio(spanX / spanY);
        mapped.SetViewport(-1.f, 1.f, -1.f, 1.f);
        mapped.SetClippingRange(0.01f, 1000.f);
      }
      else
      {
        const float zoom = original.GetZoom();
        if (original.GetOrthographicHeight() > 0.f)
          mapped.SetOrthographicHeight(original.GetOrthographicHeight() / zoom);
        else
          mapped.SetFieldOfView(
            2.f *
            std::atan(std::tan(original.GetFieldOfView() * viskores::Pi_180f() / 2.f) / zoom) /
            viskores::Pi_180f());
        float l, r, b, t;
        original.GetViewport(l, r, b, t);
        mapped.SetViewport(l - zoom * original.GetPan()[0],
                           r - zoom * original.GetPan()[0],
                           b - zoom * original.GetPan()[1],
                           t - zoom * original.GetPan()[1]);
      }
      mapped.Pan(-mapped.GetPan());
      mapped.Zoom(std::log(1.f / mapped.GetZoom()) / std::log(4.f));
      auto camera = anari_cpp::newObject<anari_cpp::Camera>(
        device, mapped.GetOrthographicHeight() > 0.f ? "orthographic" : "perspective");
      anari_cpp::setParameter(device, camera, "position", mapped.GetPosition());
      anari_cpp::setParameter(
        device, camera, "direction", mapped.GetLookAt() - mapped.GetPosition());
      anari_cpp::setParameter(device, camera, "up", mapped.GetViewUp());
      anari_cpp::setParameter(device,
                              camera,
                              "aspect",
                              mapped.GetAspectRatio() > 0.f ? mapped.GetAspectRatio()
                                                            : float(width) / height);
      anari_cpp::setParameter(
        device, camera, "fovy", mapped.GetFieldOfView() * viskores::Pi_180f());
      anari_cpp::setParameter(device, camera, "height", mapped.GetOrthographicHeight());
      float l, r, b, t;
      mapped.GetViewport(l, r, b, t);
      const viskores::Vec4f_32 region(
        (l + 1.f) / 2.f, (b + 1.f) / 2.f, (r + 1.f) / 2.f, (t + 1.f) / 2.f);
      anariSetParameter(device, camera, "imageRegion", ANARI_FLOAT32_BOX2, &region);
      const auto clipping = mapped.GetClippingRange();
      anari_cpp::setParameter(device, camera, "near", float(clipping.Min));
      anari_cpp::setParameter(device, camera, "far", float(clipping.Max));
      anari_cpp::commitParameters(device, camera);
      auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
      anari_cpp::setParameter(device, renderer, "background", viskores::Vec4f_32(0.f));
      anari_cpp::commitParameters(device, renderer);
      auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
      anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(width, height));
      anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
      anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
      anari_cpp::setParameter(device, frame, "world", scene.GetANARIWorld());
      anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
      anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
      anari_cpp::commitParameters(device, frame);
      anari_cpp::render(device, frame);
      anari_cpp::wait(device, frame);
      const auto colors = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
      const auto depths = anari_cpp::map<float>(device, frame, "channel.depth");
      if (!colors.data || !depths.data)
        throw std::runtime_error("ANARI frame channels are missing");
      auto rayCamera = mapped.CreateRaytracingCamera(width, height);
      viskores::rendering::raytracing::Ray<viskores::Float32> rays;
      rayCamera.CreateRays(rays, viskores::Bounds());
      const auto origins = rays.Origin.ReadPortal(), directions = rays.Dir.ReadPortal();
      const auto matrix = viskores::MatrixMultiply(
        original.CreateProjectionMatrix(fullWidth, fullHeight), original.CreateViewMatrix());
      auto color = canvas.GetColorBuffer().WritePortal();
      auto projected = canvas.GetDepthBuffer().WritePortal();
      auto distance = canvas.GetDistancesToCamera().WritePortal();
      for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
          const int pixel = y * width + x, target = (y + offsetY) * fullWidth + x + offsetX;
          const float d = depths.data[pixel];
          if (!std::isfinite(d))
            continue;
          const auto direction = directions.Get(pixel), origin = origins.Get(pixel);
          const auto delta = origin - mapped.GetPosition();
          const float dot = viskores::Dot(delta, direction);
          const float rayT =
            -dot + std::sqrt(std::max(0.f, dot * dot + d * d - viskores::Dot(delta, delta)));
          const auto point = origin + direction * rayT;
          const auto clip =
            viskores::MatrixMultiply(matrix, viskores::Vec4f_32(point[0], point[1], point[2], 1.f));
          const float z = 0.5f * (clip[2] / clip[3]) + 0.5f;
          if (!volume && z > projected.Get(target))
            continue;
          color.Set(target, colors.data[pixel] + color.Get(target) * (1.f - colors.data[pixel][3]));
          projected.Set(target, std::min(projected.Get(target), z));
          distance.Set(target, std::min(distance.Get(target), d));
        }
      anari_cpp::unmap(device, frame, "channel.color");
      anari_cpp::unmap(device, frame, "channel.depth");
      anari_cpp::release(device, frame);
    }
  }
  anari_cpp::release(device, device);
}
}
