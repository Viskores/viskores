//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/DataSetBuilderExplicit.h>
#include <viskores/cont/EnvironmentTracker.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Actor.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/Color.h>
#include <viskores/rendering/MapperRayTracer.h>

#include <viskores/thirdparty/diy/diy.h>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#ifdef VISKORES_TEST_RAW_MPI
#include <mpi.h>
#endif
#include <vector>

namespace
{

constexpr viskores::Id ImageSize = 32;

viskores::cont::DataSet MakeTriangle(viskores::Float32 z)
{
  const std::vector<viskores::Float32> x{ -1.f, 1.f, 0.f };
  const std::vector<viskores::Float32> y{ -1.f, -1.f, 1.f };
  const std::vector<viskores::Float32> zValues(3, z);
  const std::vector<viskores::UInt8> shapes{ viskores::CELL_SHAPE_TRIANGLE };
  const std::vector<viskores::IdComponent> pointsPerCell{ 3 };
  const std::vector<viskores::Id> connectivity{ 0, 1, 2 };
  auto dataSet = viskores::cont::DataSetBuilderExplicit::Create(
    x, y, zValues, shapes, pointsPerCell, connectivity, "coords");
  dataSet.AddPointField("value", std::vector<viskores::Float32>(3, 1.f));
  return dataSet;
}

void RenderLocalPartition(viskores::Id rank,
                          viskores::rendering::CanvasRayTracer& canvas,
                          const viskores::rendering::Camera& camera)
{
  // Rank zero owns the farther triangle, rank one the nearer triangle, and
  // remaining ranks deliberately have no geometry.
  if (rank > 1)
    return;

  const viskores::Float32 z = rank == 0 ? 0.f : 1.f;
  const viskores::rendering::Color color = rank == 0 ? viskores::rendering::Color(1.f, 0.f, 0.f)
                                                     : viskores::rendering::Color(0.f, 1.f, 0.f);
  viskores::rendering::Actor actor(MakeTriangle(z), "coords", "value", color);
  viskores::rendering::MapperRayTracer mapper;
  mapper.SetShadingOn(false);
  mapper.SetCompositeBackground(false);
  actor.Render(mapper, canvas, camera);
}

void DistributedSurfaceCompositorTest()
{
#ifdef VISKORES_TEST_RAW_MPI
  int initialized = 0;
  MPI_Initialized(&initialized);
  VISKORES_TEST_ASSERT(initialized, "Test framework did not initialize raw MPI");
#endif
  const viskoresdiy::mpi::communicator world;
  const auto& tracked = viskores::cont::EnvironmentTracker::GetCommunicator();
#ifdef VISKORES_TEST_RAW_MPI
  int worldRank = 0, worldSize = 1;
  MPI_Comm_rank(MPI_COMM_WORLD, &worldRank);
  MPI_Comm_size(MPI_COMM_WORLD, &worldSize);
  std::cout << "Compositor communicator: raw=" << worldRank << '/' << worldSize
            << ", DIY=" << world.rank() << '/' << world.size() << ", tracked=" << tracked.rank()
            << '/' << tracked.size() << std::endl;
  if (worldSize < 2)
  {
    char version[MPI_MAX_LIBRARY_VERSION_STRING];
    int length = 0;
    MPI_Get_library_version(version, &length);
    std::cerr << "MPI runtime: " << std::string(version, static_cast<std::size_t>(length))
              << std::endl;
    for (const char* name : { "PMI_RANK", "PMI_SIZE", "PMIX_RANK", "OMPI_COMM_WORLD_SIZE" })
      if (const char* value = std::getenv(name))
        std::cerr << name << '=' << value << std::endl;
  }
  VISKORES_TEST_ASSERT(worldSize >= 2, "MPI launcher/library provided a singleton world");
  VISKORES_TEST_ASSERT(world.size() == worldSize && world.rank() == worldRank,
                       "DIY world differs from raw MPI; check MPI/nompi linkage");
#else
  std::cout << "Compositor communicator: DIY=" << world.rank() << '/' << world.size()
            << ", tracked=" << tracked.rank() << '/' << tracked.size() << std::endl;
#endif
  // Bind the application's communicator explicitly, as in the distributed-systems guide.
  viskores::cont::EnvironmentTracker::SetCommunicator(world);
  const auto& comm = viskores::cont::EnvironmentTracker::GetCommunicator();
  VISKORES_TEST_ASSERT(comm.size() == world.size() && comm.rank() == world.rank(),
                       "EnvironmentTracker did not retain the supplied MPI communicator");
  VISKORES_TEST_ASSERT(comm.size() >= 2, "Distributed compositor needs at least two ranks");

  viskores::rendering::Camera camera;
  camera.SetPosition(viskores::Vec3f_32(0.f, 0.f, 4.f));
  camera.SetLookAt(viskores::Vec3f_32(0.f, 0.f, 0.f));
  camera.SetViewUp(viskores::Vec3f_32(0.f, 1.f, 0.f));

  viskores::rendering::CanvasRayTracer localCanvas(ImageSize, ImageSize);
  localCanvas.Clear();
  RenderLocalPartition(comm.rank(), localCanvas, camera);

  // This all-gather is intentionally image-sized: it provides a simple
  // correctness prototype before choosing a scalable communication scheme.
  std::vector<viskores::Float32> localDistances(static_cast<std::size_t>(ImageSize * ImageSize));
  std::vector<viskores::Float32> localDepths(static_cast<std::size_t>(ImageSize * ImageSize));
  std::vector<viskores::Float32> localColors(static_cast<std::size_t>(ImageSize * ImageSize * 4));
  const auto distancePortal = localCanvas.GetDistancesToCamera().ReadPortal();
  const auto depthPortal = localCanvas.GetDepthBuffer().ReadPortal();
  const auto colorPortal = localCanvas.GetColorBuffer().ReadPortal();
  for (viskores::Id pixel = 0; pixel < ImageSize * ImageSize; ++pixel)
  {
    localDistances[static_cast<std::size_t>(pixel)] = distancePortal.Get(pixel);
    localDepths[static_cast<std::size_t>(pixel)] = depthPortal.Get(pixel);
    const auto color = colorPortal.Get(pixel);
    for (viskores::IdComponent channel = 0; channel < 4; ++channel)
      localColors[static_cast<std::size_t>(pixel * 4 + channel)] = color[channel];
  }

  std::vector<std::vector<viskores::Float32>> gatheredDistances;
  std::vector<std::vector<viskores::Float32>> gatheredDepths;
  std::vector<std::vector<viskores::Float32>> gatheredColors;
  viskoresdiy::mpi::all_gather(comm, localDistances, gatheredDistances);
  viskoresdiy::mpi::all_gather(comm, localDepths, gatheredDepths);
  viskoresdiy::mpi::all_gather(comm, localColors, gatheredColors);

  viskores::rendering::CanvasRayTracer distributedCanvas(ImageSize, ImageSize);
  distributedCanvas.Clear();
  auto outputDepth = distributedCanvas.GetDistancesToCamera().WritePortal();
  auto outputProjectedDepth = distributedCanvas.GetDepthBuffer().WritePortal();
  auto outputColor = distributedCanvas.GetColorBuffer().WritePortal();
  for (viskores::Id pixel = 0; pixel < ImageSize * ImageSize; ++pixel)
  {
    viskores::Float32 nearest = viskores::Infinity32();
    viskores::Id winner = -1;
    for (viskores::Id rank = 0; rank < comm.size(); ++rank)
    {
      const auto distance =
        gatheredDistances[static_cast<std::size_t>(rank)][static_cast<std::size_t>(pixel)];
      // Strict comparison makes equal-distance ties deterministic: the
      // lowest rank wins because ranks are visited in ascending order.
      if (std::isfinite(distance) && distance < nearest)
      {
        nearest = distance;
        winner = rank;
      }
    }

    if (winner >= 0)
    {
      const auto rank = static_cast<std::size_t>(winner);
      viskores::Vec4f_32 color;
      for (viskores::IdComponent channel = 0; channel < 4; ++channel)
        color[channel] = gatheredColors[rank][static_cast<std::size_t>(pixel * 4 + channel)];
      outputDepth.Set(pixel, nearest);
      outputProjectedDepth.Set(pixel, gatheredDepths[rank][static_cast<std::size_t>(pixel)]);
      outputColor.Set(pixel, color);
    }
  }

  // Reference: render the same two partitions in front-to-back order into a
  // single canvas. The farther partition is clipped by the nearer depth.
  viskores::rendering::CanvasRayTracer serialCanvas(ImageSize, ImageSize);
  serialCanvas.Clear();
  RenderLocalPartition(1, serialCanvas, camera);
  RenderLocalPartition(0, serialCanvas, camera);

  const auto expectedDepth = serialCanvas.GetDistancesToCamera().ReadPortal();
  const auto expectedProjectedDepth = serialCanvas.GetDepthBuffer().ReadPortal();
  const auto expectedColor = serialCanvas.GetColorBuffer().ReadPortal();
  const auto actualDepth = distributedCanvas.GetDistancesToCamera().ReadPortal();
  const auto actualProjectedDepth = distributedCanvas.GetDepthBuffer().ReadPortal();
  const auto actualColor = distributedCanvas.GetColorBuffer().ReadPortal();
  for (viskores::Id pixel = 0; pixel < ImageSize * ImageSize; ++pixel)
  {
    const auto expectedDistance = expectedDepth.Get(pixel);
    const auto actualDistance = actualDepth.Get(pixel);
    VISKORES_TEST_ASSERT((!std::isfinite(expectedDistance) && !std::isfinite(actualDistance)) ||
                           viskores::Abs(expectedDistance - actualDistance) < 1.e-4f,
                         "Distributed depth differs from serial reference");
    VISKORES_TEST_ASSERT(
      viskores::Abs(expectedProjectedDepth.Get(pixel) - actualProjectedDepth.Get(pixel)) < 1.e-4f,
      "Distributed projected depth differs from serial reference");
    const auto expected = expectedColor.Get(pixel);
    const auto actual = actualColor.Get(pixel);
    for (viskores::IdComponent channel = 0; channel < 4; ++channel)
      VISKORES_TEST_ASSERT(viskores::Abs(expected[channel] - actual[channel]) < 1.e-4f,
                           "Distributed color differs from serial reference");
  }
}

} // namespace

int UnitTestDistributedSurfaceCompositor(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(DistributedSurfaceCompositorTest, argc, argv);
}
