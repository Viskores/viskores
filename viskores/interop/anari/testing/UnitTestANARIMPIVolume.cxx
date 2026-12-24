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
#include <mpi.h>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
// Viskores samples at integer pixel coordinates. Even dimensions place the
// center ray exactly on the x=0 shared partition face and the camera axis.
constexpr unsigned int Width = 96, Height = 72;
int WorldSize = 1;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};

void CheckAll(MPI_Comm comm, bool ok, const char* message)
{
  int local = ok ? 1 : 0, global = 0;
  MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(global != 0, message);
}

anari_cpp::Volume MakeVolume(anari_cpp::Device device,
                             int piece,
                             int axis,
                             float step,
                             bool constant = false)
{
  const float boundaries[] = { -1.f, 0.f, .25f, 1.f };
  viskores::Vec3f_32 lower(-1.f), upper(1.f);
  if (piece >= 0)
  {
    lower[axis] = boundaries[piece];
    upper[axis] = boundaries[piece + 1];
  }
  auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
  auto* values = anari_cpp::map<float>(device, data);
  for (int z = 0; z < 2; ++z)
    for (int y = 0; y < 2; ++y)
      for (int x = 0; x < 2; ++x)
      {
        const auto p = lower + (upper - lower) * viskores::Vec3f_32(float(x), float(y), float(z));
        values[4 * z + 2 * y + x] = constant ? .5f : .47f + .09f * p[0] + .04f * p[1] + .17f * p[2];
      }
  anari_cpp::unmap(device, data);
  auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "structuredRegular");
  anari_cpp::setAndReleaseParameter(device, field, "data", data);
  anari_cpp::setParameter(device, field, "origin", lower);
  anari_cpp::setParameter(device, field, "spacing", upper - lower);
  anari_cpp::commitParameters(device, field);
  auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
  anari_cpp::setAndReleaseParameter(device, volume, "value", field);
  anari_cpp::setParameter(device, volume, "unitDistance", 1.f);
  anari_cpp::setParameter(device, volume, "viskores.sampleDistance", step);
  anari_cpp::setParameter(device, volume, "valueRange", viskores::Vec2f_32(-.2f, 1.4f));
  if (constant)
  {
    anari_cpp::setParameter(device, volume, "color", viskores::Vec3f_32(.8f, .3f, .1f));
    anari_cpp::setParameter(device, volume, "opacity", .2f);
  }
  else
  {
    const viskores::Vec3f_32 colors[] = { { .1f, .2f, 1.f },
                                          { .1f, 1.f, .15f },
                                          { 1.f, .15f, .05f } };
    const float opacity[] = { .12f, .35f, .18f };
    anari_cpp::setParameterArray1D(device, volume, "color", colors, 3);
    anari_cpp::setParameterArray1D(device, volume, "opacity", opacity, 3);
  }
  anari_cpp::commitParameters(device, volume);
  return volume;
}

anari_cpp::Surface MakeSurface(anari_cpp::Device device)
{
  const viskores::Vec3f_32 points[] = {
    { -.65f, -.8f, .1f }, { .65f, -.8f, .1f }, { .65f, .8f, .1f }, { -.65f, .8f, .1f }
  };
  const viskores::Vec3ui_32 triangles[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", points, 4);
  anari_cpp::setParameterArray1D(device, geometry, "primitive.index", triangles, 2);
  anari_cpp::commitParameters(device, geometry);
  auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
  anari_cpp::setParameter(device, material, "color", viskores::Vec3f_32(.85f, .15f, .5f));
  anari_cpp::commitParameters(device, material);
  auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
  anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
  anari_cpp::setAndReleaseParameter(device, surface, "material", material);
  anari_cpp::commitParameters(device, surface);
  return surface;
}

anari_cpp::World MakeWorld(anari_cpp::Device device,
                           const std::vector<int>& pieces,
                           int axis,
                           float step,
                           bool constant,
                           bool surface)
{
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  std::vector<anari_cpp::Volume> volumes;
  for (int piece : pieces)
    volumes.push_back(MakeVolume(device, piece, axis, step, constant));
  if (!volumes.empty())
    anari_cpp::setParameterArray1D(device, world, "volume", volumes.data(), volumes.size());
  for (auto volume : volumes)
    anari_cpp::release(device, volume);
  if (surface)
  {
    auto object = MakeSurface(device);
    anari_cpp::setParameterArray1D(device, world, "surface", &object, 1);
    anari_cpp::release(device, object);
  }
  anari_cpp::commitParameters(device, world);
  return world;
}

anari_cpp::Frame MakeFrame(anari_cpp::Device device,
                           anari_cpp::World world,
                           MPI_Comm* comm,
                           bool orthographic,
                           bool reverse,
                           bool constant)
{
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, orthographic ? "orthographic" : "perspective");
  const float sign = reverse ? -1.f : 1.f;
  const viskores::Vec3f_32 position(constant ? 0.f : .45f, constant ? 0.f : .2f, 4.f * sign);
  anari_cpp::setParameter(device, camera, "position", position);
  anari_cpp::setParameter(device, camera, "direction", -position);
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", 3.2f);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(
    device, renderer, "background", viskores::Vec4f_32(.1f, .12f, .2f, constant ? 0.f : .25f));
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "viskores.mpi", comm != nullptr);
  if (comm)
  {
    void* pointer = comm;
    anari_cpp::setParameter(device, frame, "mpiCommunicator", pointer);
  }
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  return frame;
}

Image Render(anari_cpp::Device device, anari_cpp::Frame frame, bool root)
{
  anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto color = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depth = anari_cpp::map<float>(device, frame, "channel.depth");
  Image result;
  if (root)
  {
    VISKORES_TEST_ASSERT(color.data && depth.data && color.width == Width && depth.height == Height,
                         "Missing MPI volume color/depth image");
    result.Colors.assign(color.data, color.data + Width * Height);
    result.Depths.assign(depth.data, depth.data + Width * Height);
  }
  else
    VISKORES_TEST_ASSERT(!color.data && !depth.data && color.width == 0 && depth.width == 0,
                         "Only communicator root may map MPI output");
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  return result;
}

bool Save(const std::string& name, const Image& image)
{
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> bytes(Width * Height * 4);
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const auto at = y * Width + x, out = ((Height - y - 1) * Width + x) * 4;
        auto color = image.Colors[at];
        if (depth)
        {
          const float t = viskores::Clamp((image.Depths[at] - 2.f) / 5.f, 0.f, 1.f);
          color = std::isfinite(image.Depths[at]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                                  : viskores::Vec4f_32(.02f, .03f, .05f, 1.f);
        }
        else
          color += viskores::Vec4f_32(.18f, .18f, .18f, 0.f) * (1.f - color[3]);
        for (int c = 0; c < 3; ++c)
          bytes[out + c] =
            static_cast<unsigned char>(255.f * viskores::Clamp(color[c], 0.f, 1.f) + .5f);
        bytes[out + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-volume/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, bytes, Width, Height) != 0)
      return false;
  }
  return true;
}

void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const std::string& name,
             int axis,
             float step,
             bool orthographic,
             int permutation,
             bool emptyRank = false,
             bool reverse = false,
             bool mixed = false,
             bool constant = false,
             bool empty = false,
             bool gap = false)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  std::vector<int> pieces;
  for (int piece = 0; piece < 3 && !empty; ++piece)
    if ((!gap || piece != 1) &&
        (piece + permutation) % (emptyRank ? std::min(size, 2) : size) == rank)
      pieces.push_back(piece);
  std::reverse(pieces.begin(), pieces.end()); // Local order opposes interval order too.
  auto world = MakeWorld(device, pieces, axis, step, constant, mixed && rank == size - 1);
  const auto referencePieces =
    empty ? std::vector<int>{} : (gap ? std::vector<int>{ 0, 2 } : std::vector<int>{ -1 });
  auto reference = MakeWorld(device, referencePieces, axis, step, constant, mixed);
  auto frame = MakeFrame(device, world, &comm, orthographic, reverse, constant);
  auto referenceFrame = MakeFrame(device, reference, nullptr, orthographic, reverse, constant);
  const auto actual = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Distributed structured-volume frame failed");
  const auto expected = Render(device, referenceFrame, true);
  bool ok = true;
  float maxColor = 0.f, maxDepth = 0.f;
  std::size_t hits = 0, misses = 0, maskDifference = 0;
  if (rank == 0)
  {
    for (std::size_t i = 0; i < expected.Depths.size(); ++i)
    {
      const bool hit = std::isfinite(expected.Depths[i]),
                 actualHit = std::isfinite(actual.Depths[i]);
      maskDifference += hit != actualHit;
      if (hit && actualHit)
        maxDepth = std::max(maxDepth, std::abs(expected.Depths[i] - actual.Depths[i]));
      hits += hit;
      misses += !hit;
      ok = ok && (actualHit || actual.Depths[i] == viskores::Infinity32());
      for (int c = 0; c < 4; ++c)
      {
        ok = ok && std::isfinite(actual.Colors[i][c]) && std::isfinite(expected.Colors[i][c]);
        maxColor = std::max(maxColor, std::abs(expected.Colors[i][c] - actual.Colors[i][c]));
      }
      if (constant && hit)
        ok = ok && std::abs(actual.Colors[i][3] - (1.f - std::pow(.8f, 2.f))) < 2.e-5f;
    }
    ok = ok && maskDifference == 0 && maxColor < 5.e-5f && maxDepth < 2.e-5f && misses > 0 &&
      (empty || hits > 100);
    if (constant)
      ok = ok && std::abs(actual.Depths[(Height / 2) * Width + Width / 2] - 3.f) < 1.e-5f;
    ok = ok && Save(name + "-mpi", actual) && Save(name + "-serial", expected);
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-volume/n" + std::to_string(WorldSize) + "/" + name + "-metrics.txt");
    std::ofstream metrics(path);
    metrics << "ranks " << size << "\nmaxColor " << maxColor << "\nmaxDepth " << maxDepth
            << "\nhitMaskDifference " << maskDifference << '\n';
    ok = ok && bool(metrics);
    std::cout << name << ": ranks=" << size << ", maxColor=" << maxColor
              << ", maxDepth=" << maxDepth << ", maskDiff=" << maskDifference << '\n';
  }
  CheckAll(
    comm, ok, "Partitioned volume differs from the complete Serial medium or analytic opacity");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, referenceFrame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, reference);
}

void CheckSamplingRecovery(anari_cpp::Device device)
{
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm comm = MPI_COMM_WORLD;
  auto a = MakeVolume(device, 0, 2, .05f);
  auto b = MakeVolume(device, 1, 2, .1f);
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  if (rank == 0)
  {
    const anari_cpp::Volume volumes[] = { a, b };
    anari_cpp::setParameterArray1D(device, world, "volume", volumes, 2);
  }
  anari_cpp::commitParameters(device, world);
  auto frame = MakeFrame(device, world, &comm, true, false, false);
  Render(device, frame, rank == 0);
  bool error = false;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, error, "Mismatched sampling must reject collectively");
  anari_cpp::setParameter(device, b, "viskores.sampleDistance", .05f);
  anari_cpp::commitParameters(device, b);
  const auto corrected = Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Frame must recover after sampling is corrected");
  // Transfer-function updates must not leave stale opacity or erase geometric
  // entry depth. A fully transparent volume still supplies ANARI entry depth.
  for (auto volume : { a, b })
  {
    anari_cpp::setParameter(device, volume, "opacity", 0.f);
    anari_cpp::commitParameters(device, volume);
  }
  const auto transparent = Render(device, frame, rank == 0);
  bool ok = true;
  if (rank == 0)
  {
    float change = 0.f;
    for (std::size_t i = 0; i < corrected.Depths.size(); ++i)
    {
      ok = ok && transparent.Depths[i] == corrected.Depths[i] &&
        test_equal(transparent.Colors[i], transparent.Colors[0], 1.e-6f);
      change = std::max(change, std::abs(transparent.Colors[i][3] - corrected.Colors[i][3]));
    }
    ok = ok && change > .01f;
  }
  CheckAll(comm, ok, "Opacity updates must preserve entry depth and expose only background");
  // Guard the float lattice's index range rather than hanging when incrementing
  // an index can no longer advance to the next representable sample.
  for (auto volume : { a, b })
  {
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", 1.e-10f);
    anari_cpp::commitParameters(device, volume);
  }
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, error, "Unrepresentable sampling lattice must fail collectively");
  for (auto volume : { a, b })
  {
    anari_cpp::setParameter(device, volume, "viskores.sampleDistance", .05f);
    anari_cpp::commitParameters(device, volume);
  }
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Frame must recover after an unrepresentable sampling lattice");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, a);
  anari_cpp::release(device, b);
}

void RunTests()
{
  auto device = loadANARIDevice();
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  for (bool ortho : { true, false })
    for (int permutation = 0; permutation < 2; ++permutation)
      for (float step : { 0.f, .037f, .125f })
      {
        const std::string name = std::string(ortho ? "orthographic" : "perspective") +
          (step == 0.f ? "-automatic" : (step < .1f ? "-fine" : "-coarse")) + "-partition-" +
          std::to_string(permutation);
        RunCase(device, MPI_COMM_WORLD, name, 2, step, ortho, permutation);
      }
  RunCase(device, MPI_COMM_WORLD, "transverse-partitions", 0, 0.f, true, 0);
  RunCase(device, MPI_COMM_WORLD, "empty-rank", 2, 0.f, true, 0, true);
  RunCase(device, MPI_COMM_WORLD, "reverse-view", 2, .037f, false, 1, false, true);
  RunCase(device, MPI_COMM_WORLD, "mixed", 2, .037f, true, 0, true, false, true);
  RunCase(
    device, MPI_COMM_WORLD, "analytic-opacity", 2, .0625f, true, 0, false, false, false, true);
  RunCase(
    device, MPI_COMM_WORLD, "parallel-shared-face", 0, .0625f, true, 0, false, false, false, true);
  RunCase(device,
          MPI_COMM_WORLD,
          "disconnected",
          2,
          .037f,
          false,
          1,
          false,
          false,
          false,
          false,
          false,
          true);
  RunCase(device, MPI_COMM_WORLD, "all-empty", 2, 0.f, true, 0, false, false, false, false, true);
  CheckSamplingRecovery(device);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm split;
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, -rank, &split);
  RunCase(device, split, "split-" + std::to_string(rank % 2), 2, .037f, true, 1);
  MPI_Comm_free(&split);
  MPI_Barrier(MPI_COMM_WORLD);
  anari_cpp::release(device, device);
}
}

int UnitTestANARIMPIVolume(int argc, char* argv[])
{
  int initialized = 0, provided = MPI_THREAD_SINGLE;
  MPI_Initialized(&initialized);
  if (!initialized)
    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
  const int result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
  if (!initialized)
    MPI_Finalize();
  return result;
}
