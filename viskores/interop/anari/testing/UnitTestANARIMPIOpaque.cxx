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
#include <mpi.h>
#include <vector>
#include <viskores/io/EncodePNG.h>
#include <viskores/io/FileUtils.h>

namespace
{
// An odd pixel count exercises uneven image ownership at 2 and 3 ranks.
constexpr unsigned int Width = 161, Height = 121;
int WorldSize = 1;
struct Image
{
  std::vector<viskores::Vec4f_32> Colors;
  std::vector<float> Depths;
};

void CheckAll(MPI_Comm comm, bool success, const char* message)
{
  int local = success ? 1 : 0, global = 0;
  MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(global != 0, message);
}

anari_cpp::World MakeWorld(anari_cpp::Device device, const std::vector<int>& objects, bool tie)
{
  auto world = anari_cpp::newObject<anari_cpp::World>(device);
  std::vector<anari_cpp::Instance> instances;
  const viskores::Vec3f_32 points[] = {
    { -1.f, -1.f, 0.f }, { 1.f, -1.f, 0.f }, { 1.f, 1.f, 0.f }, { -1.f, 1.f, 0.f }
  };
  const viskores::Vec3ui_32 indices[] = { { 0, 1, 2 }, { 0, 2, 3 } };
  for (int id : objects)
  {
    auto geometry = anari_cpp::newObject<anari_cpp::Geometry>(device, "triangle");
    anari_cpp::setParameterArray1D(device, geometry, "vertex.position", points, 4);
    anari_cpp::setParameterArray1D(device, geometry, "primitive.index", indices, 2);
    anari_cpp::commitParameters(device, geometry);
    auto material = anari_cpp::newObject<anari_cpp::Material>(device, "matte");
    viskores::Vec3f_32 color(0.f);
    color[id] = 1.f;
    anari_cpp::setParameter(device, material, "color", color);
    anari_cpp::commitParameters(device, material);
    auto surface = anari_cpp::newObject<anari_cpp::Surface>(device);
    anari_cpp::setAndReleaseParameter(device, surface, "geometry", geometry);
    anari_cpp::setAndReleaseParameter(device, surface, "material", material);
    anari_cpp::commitParameters(device, surface);
    auto group = anari_cpp::newObject<anari_cpp::Group>(device);
    anari_cpp::setParameterArray1D(device, group, "surface", &surface, 1);
    anari_cpp::commitParameters(device, group);
    anari_cpp::release(device, surface);
    auto instance = anari_cpp::newObject<anari_cpp::Instance>(device, "transform");
    anari_cpp::setAndReleaseParameter(device, instance, "group", group);
    const float angle = tie ? 0.f : (id - 1) * .15f;
    const float sx = id == 2 ? .35f : .85f, sy = id == 2 ? .3f : .7f;
    const float x = tie ? 0.f : (id == 2 ? -.15f : (id == 0 ? -.5f : .5f));
    const float y = tie ? 0.f : (id == 2 ? .65f : -.2f);
    const float z = tie ? .5f : (id == 2 ? 1.f : (id == 0 ? -.1f : .5f));
    const float transform[] = { sx * std::cos(angle),
                                sx * std::sin(angle),
                                0.f,
                                0.f,
                                -sy * std::sin(angle),
                                sy * std::cos(angle),
                                0.f,
                                0.f,
                                0.f,
                                0.f,
                                1.f,
                                0.f,
                                x,
                                y,
                                z,
                                1.f };
    anariSetParameter(device, instance, "transform", ANARI_FLOAT32_MAT4, transform);
    anari_cpp::commitParameters(device, instance);
    instances.push_back(instance);
  }
  if (!instances.empty())
    anari_cpp::setParameterArray1D(device, world, "instance", instances.data(), instances.size());
  anari_cpp::commitParameters(device, world);
  for (auto instance : instances)
    anari_cpp::release(device, instance);
  return world;
}

anari_cpp::Frame MakeFrame(anari_cpp::Device device,
                           anari_cpp::World world,
                           bool distributed,
                           MPI_Comm* communicator,
                           bool orthographic)
{
  auto camera =
    anari_cpp::newObject<anari_cpp::Camera>(device, orthographic ? "orthographic" : "perspective");
  anari_cpp::setParameter(device, camera, "position", viskores::Vec3f_32(0.f, 0.f, 4.f));
  anari_cpp::setParameter(device, camera, "direction", viskores::Vec3f_32(0.f, 0.f, -1.f));
  anari_cpp::setParameter(device, camera, "up", viskores::Vec3f_32(0.f, 1.f, 0.f));
  anari_cpp::setParameter(device, camera, "height", 3.f);
  anari_cpp::setParameter(device, camera, "aspect", float(Width) / Height);
  anari_cpp::setParameter(device, camera, "fovy", viskores::Pif() / 3.f);
  anari_cpp::commitParameters(device, camera);
  auto renderer = anari_cpp::newObject<anari_cpp::Renderer>(device, "default");
  anari_cpp::setParameter(
    device, renderer, "background", viskores::Vec4f_32(.12f, .16f, .22f, .35f));
  anari_cpp::commitParameters(device, renderer);
  auto frame = anari_cpp::newObject<anari_cpp::Frame>(device);
  anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
  anari_cpp::setParameter(device, frame, "channel.color", ANARI_FLOAT32_VEC4);
  anari_cpp::setParameter(device, frame, "channel.depth", ANARI_FLOAT32);
  anari_cpp::setParameter(device, frame, "viskores.mpi", distributed);
  if (communicator)
  {
    void* pointer = communicator;
    anari_cpp::setParameter(device, frame, "mpiCommunicator", pointer);
  }
  anari_cpp::setParameter(device, frame, "world", world);
  anari_cpp::setAndReleaseParameter(device, frame, "camera", camera);
  anari_cpp::setAndReleaseParameter(device, frame, "renderer", renderer);
  anari_cpp::commitParameters(device, frame);
  return frame;
}

Image Render(anari_cpp::Device device, anari_cpp::Frame frame, bool root, bool submit = true)
{
  if (submit)
    anari_cpp::render(device, frame);
  anari_cpp::wait(device, frame);
  const auto colors = anari_cpp::map<viskores::Vec4f_32>(device, frame, "channel.color");
  const auto depths = anari_cpp::map<float>(device, frame, "channel.depth");
  Image image;
  if (root && colors.data && depths.data && colors.width == Width && colors.height == Height &&
      depths.width == Width && depths.height == Height)
  {
    if (colors.pixelType == ANARI_FLOAT32_VEC4)
      image.Colors.assign(colors.data, colors.data + Width * Height);
    else if (colors.pixelType == ANARI_UFIXED8_VEC4 || colors.pixelType == ANARI_UFIXED8_RGBA_SRGB)
    {
      const auto* bytes = reinterpret_cast<const unsigned char*>(colors.data);
      image.Colors.resize(Width * Height);
      for (std::size_t i = 0; i < image.Colors.size(); ++i)
        for (int c = 0; c < 4; ++c)
          image.Colors[i][c] = bytes[4 * i + c] / 255.f;
    }
    image.Depths.assign(depths.data, depths.data + Width * Height);
  }
  if (!root)
    VISKORES_TEST_ASSERT(!colors.data && !depths.data && colors.width == 0 && depths.width == 0,
                         "Nonroot MPI frame must not expose a local image as the global result");
  anari_cpp::unmap(device, frame, "channel.color");
  anari_cpp::unmap(device, frame, "channel.depth");
  return image;
}

bool Matches(const Image& a, const Image& b)
{
  if (a.Colors.size() != Width * Height || b.Colors.size() != a.Colors.size())
    return false;
  for (std::size_t i = 0; i < a.Colors.size(); ++i)
    if (!test_equal(a.Colors[i], b.Colors[i], 1.e-5f) ||
        !(a.Depths[i] == b.Depths[i] ||
          (std::isfinite(a.Depths[i]) && test_equal(a.Depths[i], b.Depths[i], 1.e-5f))))
      return false;
  return true;
}

bool Save(const std::string& name, const Image& image)
{
  for (bool depth : { false, true })
  {
    std::vector<unsigned char> pixels(Width * Height * 4);
    for (unsigned int y = 0; y < Height; ++y)
      for (unsigned int x = 0; x < Width; ++x)
      {
        const auto i = y * Width + x, out = ((Height - y - 1) * Width + x) * 4;
        auto color = image.Colors[i];
        if (depth)
        {
          const float t = viskores::Clamp((image.Depths[i] - 2.f) / 4.f, 0.f, 1.f);
          color = std::isfinite(image.Depths[i]) ? viskores::Vec4f_32(t, 1.f - t, 1.f - t, 1.f)
                                                 : viskores::Vec4f_32(.02f, .03f, .05f, 1.f);
        }
        else
          color += viskores::Vec4f_32(.18f, .18f, .18f, 0.f) * (1.f - color[3]);
        for (int c = 0; c < 3; ++c)
          pixels[out + c] =
            static_cast<unsigned char>(255.f * viskores::Clamp(color[c], 0.f, 1.f) + .5f);
        pixels[out + 3] = 255;
      }
    const auto path = viskores::cont::testing::Testing::WriteDirPath(
      "interop/anari/mpi-opaque/n" + std::to_string(WorldSize) + "/" + name +
      (depth ? "-depth.png" : "-color.png"));
    viskores::io::CreateDirectoriesFromFilePath(path);
    if (viskores::io::SavePNG(path, pixels, Width, Height) != 0)
      return false;
  }
  return true;
}

void RunCase(anari_cpp::Device device,
             MPI_Comm comm,
             const std::string& name,
             bool orthographic,
             int permutation,
             bool tie = false,
             bool empty = false,
             bool lifetime = false,
             bool defaultCommunicator = false,
             ANARIDataType colorType = ANARI_FLOAT32_VEC4)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  std::vector<int> local, reference;
  if (!empty)
  {
    if (tie)
    {
      if (size == 1)
        local = reference = { 0 };
      else
      {
        if (rank < 2)
          local = { (rank + permutation) % 2 };
        reference = { permutation % 2 }; // Lowest communicator rank wins.
      }
    }
    else
    {
      reference = { 0, 1, 2 };
      for (int id : reference)
        if ((id + permutation) % std::min(size, 2) == rank)
          local.push_back(id); // Rank 2 is deliberately empty in 3-rank runs.
    }
  }
  MPI_Comm borrowed = comm;
  if (lifetime)
    MPI_Comm_dup(comm, &borrowed);
  auto world = MakeWorld(device, local, tie);
  auto referenceWorld = MakeWorld(device, reference, tie);
  auto frame =
    MakeFrame(device, world, true, defaultCommunicator ? nullptr : &borrowed, orthographic);
  auto referenceFrame = MakeFrame(device, referenceWorld, false, nullptr, orthographic);
  if (colorType != ANARI_FLOAT32_VEC4)
    for (auto target : { frame, referenceFrame })
    {
      anari_cpp::setParameter(device, target, "channel.color", colorType);
      anari_cpp::commitParameters(device, target);
    }
  const auto distributed = Render(device, frame, rank == 0);
  bool error = true;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "Native MPI frame failed");
  if (lifetime)
  {
    MPI_Comm_free(&borrowed);
    const auto repeated = Render(device, frame, rank == 0);
    CheckAll(comm,
             rank != 0 || Matches(distributed, repeated),
             "Frame must retain its duplicated communicator after caller frees the original");
  }
  const auto serial = Render(device, referenceFrame, true);
  bool success = rank != 0 || Matches(serial, distributed);
  if (rank == 0 && success)
  {
    std::size_t misses = 0, red = 0, green = 0, blue = 0;
    for (std::size_t i = 0; i < distributed.Depths.size(); ++i)
    {
      if (!std::isfinite(distributed.Depths[i]))
      {
        ++misses;
        const float tolerance = colorType == ANARI_FLOAT32_VEC4 ? 1.e-6f : 1.f / 255.f;
        success = success && std::abs(distributed.Colors[i][3] - .35f) <= tolerance;
      }
      else
      {
        const auto color = distributed.Colors[i];
        red += color[0] > .5f;
        green += color[1] > .5f;
        blue += color[2] > .5f;
      }
    }
    success =
      success && misses > 0 && (empty ? misses == Width * Height : (red + green + blue) > 0);
    if (!empty && !tie)
      success = success && red > 10 && green > 10 && blue > 10;
    if (success)
      success = Save(name + "-mpi", distributed) && Save(name + "-serial", serial);
    std::cout << "Native MPI " << name << ": ranks=" << size << ", misses=" << misses
              << ", color/depth match=" << success << '\n';
  }
  CheckAll(comm, success, "Native MPI image differs from Serial reference or failed to save");
  anari_cpp::release(device, referenceFrame);
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, referenceWorld);
}

void CheckRejection(anari_cpp::Device device, MPI_Comm comm)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  auto world = MakeWorld(device, {}, false);
  auto frame = MakeFrame(device, world, true, &comm, true);
  // Reject an unsupported channel on just one rank; all ranks must report the
  // error, finish the collective, and recover on the next render.
  if (rank == size - 1)
    anari_cpp::setParameter(device, frame, "channel.objectId", ANARI_UINT32);
  anari_cpp::commitParameters(device, frame);
  Render(device, frame, rank == 0);
  bool error = false;
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, error, "All ranks must reject an unsupported channel");
  anari_cpp::unsetParameter(device, frame, "channel.objectId");
  anari_cpp::commitParameters(device, frame);
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI frame must recover after collective rejection");
  if (size > 1)
  {
    if (rank == size - 1)
      anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width + 1, Height));
    anari_cpp::commitParameters(device, frame);
    anari_cpp::render(device, frame);
    anari_cpp::wait(device, frame);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    CheckAll(comm, error, "Mismatched frame sizes must fail collectively before image gather");
    anari_cpp::setParameter(device, frame, "size", viskores::Vec2ui_32(Width, Height));
    anari_cpp::commitParameters(device, frame);
    Render(device, frame, rank == 0);
    anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
    CheckAll(comm, !error, "MPI frame must recover after size mismatch");
  }
  if (rank == size - 1)
  {
    auto data = anari_cpp::newArray3D(device, ANARI_FLOAT32, 2, 2, 2);
    auto* values = anari_cpp::map<float>(device, data);
    std::fill(values, values + 8, .5f);
    anari_cpp::unmap(device, data);
    auto field = anari_cpp::newObject<anari_cpp::SpatialField>(device, "structuredRegular");
    anari_cpp::setAndReleaseParameter(device, field, "data", data);
    anari_cpp::commitParameters(device, field);
    auto volume = anari_cpp::newObject<anari_cpp::Volume>(device, "transferFunction1D");
    anari_cpp::setAndReleaseParameter(device, volume, "value", field);
    anari_cpp::commitParameters(device, volume);
    const anari_cpp::Volume overlapping[] = { volume, volume };
    anari_cpp::setParameterArray1D(device, world, "volume", overlapping, 2);
    anari_cpp::release(device, volume);
  }
  anari_cpp::commitParameters(device, world);
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, error, "Overlapping volume intervals must be rejected collectively");
  anari_cpp::unsetParameter(device, world, "volume");
  anari_cpp::commitParameters(device, world);
  Render(device, frame, rank == 0);
  anari_cpp::getProperty(device, frame, "viskores.mpi.error", error);
  CheckAll(comm, !error, "MPI frame must recover after unsupported content");
  anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
}

void CheckMultipleFrames(anari_cpp::Device device, MPI_Comm comm)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm_size(comm, &size);
  std::vector<int> local;
  for (int id = 0; id < 3; ++id)
    if (id % std::min(size, 2) == rank)
      local.push_back(id);
  auto world = MakeWorld(device, local, false);
  auto referenceWorld = MakeWorld(device, { 0, 1, 2 }, false);
  auto a = MakeFrame(device, world, true, &comm, true);
  auto b = MakeFrame(device, world, true, &comm, false);
  auto ra = MakeFrame(device, referenceWorld, false, nullptr, true);
  auto rb = MakeFrame(device, referenceWorld, false, nullptr, false);
  anari_cpp::render(device, a);
  anari_cpp::render(device, b);
  const auto actualA = Render(device, a, rank == 0, false);
  const auto actualB = Render(device, b, rank == 0, false);
  const auto expectedA = Render(device, ra, true), expectedB = Render(device, rb, true);
  CheckAll(comm,
           rank != 0 || (Matches(actualA, expectedA) && Matches(actualB, expectedB)),
           "Collective frames must keep independent output buffers and communicators");
  for (auto frame : { a, b, ra, rb })
    anari_cpp::release(device, frame);
  anari_cpp::release(device, world);
  anari_cpp::release(device, referenceWorld);
}

void RunTests()
{
  auto device = loadANARIDevice();
  bool available = false;
  anari_cpp::getProperty(device, device, "viskores.mpi", available);
  CheckAll(MPI_COMM_WORLD, available, "MPI-enabled device must expose native MPI capability");
  MPI_Comm_size(MPI_COMM_WORLD, &WorldSize);
  for (bool orthographic : { true, false })
    for (int permutation = 0; permutation < 2; ++permutation)
      RunCase(device,
              MPI_COMM_WORLD,
              std::string(orthographic ? "orthographic" : "perspective") + "-partition-" +
                std::to_string(permutation),
              orthographic,
              permutation,
              false,
              false,
              orthographic && permutation == 0);
  RunCase(device, MPI_COMM_WORLD, "all-empty", true, 0, false, true);
  RunCase(device, MPI_COMM_WORLD, "tie-red", true, 0, true);
  RunCase(device, MPI_COMM_WORLD, "tie-green", true, 1, true);
  RunCase(device, MPI_COMM_WORLD, "default-communicator", true, 0, false, false, false, true);
  RunCase(device, MPI_COMM_WORLD, "rgba8", true, 0, false, false, false, false, ANARI_UFIXED8_VEC4);
  RunCase(
    device, MPI_COMM_WORLD, "srgb8", true, 0, false, false, false, false, ANARI_UFIXED8_RGBA_SRGB);
  CheckMultipleFrames(device, MPI_COMM_WORLD);
  CheckRejection(device, MPI_COMM_WORLD);
  int rank = 0;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm reversed;
  MPI_Comm_split(MPI_COMM_WORLD, 0, -rank, &reversed);
  RunCase(device, reversed, "reversed-communicator", true, 0);
  MPI_Comm_free(&reversed);
  MPI_Comm split;
  MPI_Comm_split(MPI_COMM_WORLD, rank % 2, -rank, &split);
  RunCase(device, split, "split-" + std::to_string(rank % 2), true, 1);
  MPI_Comm_free(&split);
  MPI_Barrier(MPI_COMM_WORLD);
  anari_cpp::release(device, device);
}
}

int UnitTestANARIMPIOpaque(int argc, char* argv[])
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
