//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "ANARITestCommon.h"
#include <cmath>
#include <cstring>
#include <mpi.h>
#include <thread>

namespace
{
void CheckAll(MPI_Comm communicator, bool valid, const char* message)
{
  int local = valid ? 1 : 0, global = 0;
  MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MIN, communicator);
  VISKORES_TEST_ASSERT(global, message);
}

// Last rank delays participation using bounded MPI polling, never a sleep.
// Test messages use the application's communicator, not device-owned contexts.
template <typename Operation>
void CheckCollective(MPI_Comm communicator, Operation operation, const char* message)
{
  int rank = 0, size = 1, token = 0;
  MPI_Comm_rank(communicator, &rank);
  MPI_Comm_size(communicator, &size);
  bool valid = true, early = false;
  if (size == 1)
    valid = operation();
  else if (rank == 0)
  {
    MPI_Ssend(&token, 1, MPI_INT, size - 1, 41, communicator);
    valid = operation();
    MPI_Send(&token, 1, MPI_INT, size - 1, 42, communicator);
  }
  else if (rank == size - 1)
  {
    MPI_Recv(&token, 1, MPI_INT, 0, 41, communicator, MPI_STATUS_IGNORE);
    const double deadline = MPI_Wtime() + .05;
    while (MPI_Wtime() < deadline)
    {
      int completed = 0;
      MPI_Iprobe(0, 42, communicator, &completed, MPI_STATUS_IGNORE);
      if (completed)
      {
        early = true;
        break;
      }
    }
    valid = operation();
    MPI_Recv(&token, 1, MPI_INT, 0, 42, communicator, MPI_STATUS_IGNORE);
  }
  else
    valid = operation();
  CheckAll(communicator, valid && !early, message);
}

ANARIDevice NewDevice(ANARILibrary library, MPI_Comm communicator)
{
  ANARIParameterValue parameters[] = {
    { "viskores.mpiCommunicator", ANARI_VOID_POINTER, &communicator },
    { nullptr, ANARI_UNKNOWN, nullptr }
  };
  auto device = anariNewInitializedDevice(library, "mpi", parameters);
  VISKORES_TEST_ASSERT(device);
  return device;
}

void SetTriangle(ANARIDevice device, ANARIGeometry geometry, float x)
{
  const viskores::Vec3f_32 positions[] = { { x, 0.f, 0.f },
                                           { x + 1.f, 0.f, 0.f },
                                           { x, 1.f, 0.f } };
  anari_cpp::setParameterArray1D(device, geometry, "vertex.position", positions, 3);
  anariCommitParameters(device, geometry);
}

ANARIWorld NewWorld(ANARIDevice device, bool populated, float x, ANARIGeometry& geometry)
{
  auto world = anariNewWorld(device);
  geometry = nullptr;
  if (populated)
  {
    geometry = anariNewGeometry(device, "triangle");
    SetTriangle(device, geometry, x);
    auto material = anariNewMaterial(device, "matte");
    anariCommitParameters(device, material);
    auto surface = anariNewSurface(device);
    anariSetParameter(device, surface, "geometry", ANARI_GEOMETRY, &geometry);
    anariSetParameter(device, surface, "material", ANARI_MATERIAL, &material);
    anariCommitParameters(device, surface);
    anari_cpp::setParameterArray1D(device, world, "surface", &surface, 1);
    anariRelease(device, material);
    anariRelease(device, surface);
  }
  anariCommitParameters(device, world);
  return world;
}

ANARIFrame NewFrame(ANARIDevice device, ANARIWorld world, MPI_Comm communicator)
{
  auto frame = anariNewFrame(device);
  auto camera = anariNewCamera(device, "orthographic");
  const float position[] = { 0.f, 0.f, 2.f }, direction[] = { 0.f, 0.f, -1.f };
  const float cameraHeight = 8.f;
  anariSetParameter(device, camera, "position", ANARI_FLOAT32_VEC3, position);
  anariSetParameter(device, camera, "direction", ANARI_FLOAT32_VEC3, direction);
  anariSetParameter(device, camera, "height", ANARI_FLOAT32, &cameraHeight);
  anariCommitParameters(device, camera);
  auto renderer = anariNewRenderer(device, "default");
  anariCommitParameters(device, renderer);
  const uint32_t size[] = { 4, 3 };
  const ANARIDataType colorType = ANARI_FLOAT32_VEC4;
  anariSetParameter(device, frame, "world", ANARI_WORLD, &world);
  anariSetParameter(device, frame, "camera", ANARI_CAMERA, &camera);
  anariSetParameter(device, frame, "renderer", ANARI_RENDERER, &renderer);
  anariSetParameter(device, frame, "size", ANARI_UINT32_VEC2, size);
  anariSetParameter(device, frame, "channel.color", ANARI_DATA_TYPE, &colorType);
  anariSetParameter(device, frame, "mpiCommunicator", ANARI_VOID_POINTER, &communicator);
  anariCommitParameters(device, frame);
  anariRelease(device, camera);
  anariRelease(device, renderer);
  return frame;
}

void CheckBounds(ANARIDevice device,
                 ANARIWorld world,
                 MPI_Comm communicator,
                 float minimum,
                 float maximum,
                 bool mixedNames = false)
{
  int rank = 0;
  MPI_Comm_rank(communicator, &rank);
  float bounds[6] = { 17.f, 17.f, 17.f, 17.f, 17.f, 17.f };
  const bool requested = !mixedNames || rank == 0;
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              world,
                              requested ? "bounds" : "unsupported",
                              ANARI_FLOAT32_BOX3,
                              bounds,
                              sizeof(bounds),
                              ANARI_WAIT) == int(requested);
    },
    "World WAIT must synchronize even for mixed supported/unsupported requests");
  const bool valid = requested ? bounds[0] == minimum && bounds[1] == 0.f && bounds[2] == 0.f &&
      bounds[3] == maximum && bounds[4] == 1.f && bounds[5] == 0.f
                               : bounds[0] == 17.f && bounds[5] == 17.f;
  CheckAll(communicator, valid, "Global world bounds differ from the known triangle union");
}

void CheckProperties(ANARILibrary library, MPI_Comm communicator)
{
  int rank = 0, size = 1;
  MPI_Comm_rank(communicator, &rank);
  MPI_Comm_size(communicator, &size);
  auto device = NewDevice(library, communicator);
  ANARIGeometry geometry = nullptr, unused = nullptr;
  auto world = NewWorld(device, size == 1 || rank != size - 1, float(2 * rank), geometry);
  auto empty = NewWorld(device, false, 0.f, unused);
  auto frame = NewFrame(device, world, communicator);
  auto secondFrame = NewFrame(device, world, communicator);
  const float maximum = size == 1 ? 1.f : float(2 * (size - 2) + 1);
  CheckBounds(device, world, communicator, 0.f, maximum);
  CheckBounds(device, world, communicator, 0.f, maximum, true);

  float mixedBounds[6] = { 29.f, 29.f, 29.f, 29.f, 29.f, 29.f };
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              world,
                              "bounds",
                              rank == 0 ? ANARI_FLOAT32_BOX3 : ANARI_UINT32,
                              mixedBounds,
                              sizeof(mixedBounds),
                              ANARI_WAIT) == int(rank == 0);
    },
    "Mixed output types must agree on the bounds reduction before dispatch");
  CheckAll(communicator,
           rank == 0 ? mixedBounds[3] == maximum : mixedBounds[0] == 29.f,
           "Wrong-type property must not write output while peers query bounds");

  float emptyBounds[6] = {};
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              empty,
                              "bounds",
                              ANARI_FLOAT32_BOX3,
                              emptyBounds,
                              sizeof(emptyBounds),
                              ANARI_WAIT) == 1;
    },
    "All-empty world WAIT must synchronize");
  CheckAll(communicator,
           std::isinf(emptyBounds[0]) && emptyBounds[0] > 0.f && std::isinf(emptyBounds[3]) &&
             emptyBounds[3] < 0.f,
           "All-empty bounds must retain the neutral empty-box representation");

  for (ANARIObject object :
       { reinterpret_cast<ANARIObject>(world), reinterpret_cast<ANARIObject>(frame) })
  {
    bool marker = true;
    CheckCollective(
      communicator,
      [&]
      {
        return !anariGetProperty(
                 device, object, "unsupported", ANARI_BOOL, &marker, sizeof(marker), ANARI_WAIT) &&
          marker;
      },
      "Unsupported WAIT property must synchronize and preserve output");
    CheckCollective(
      communicator,
      [&]
      {
        return !anariGetProperty(device,
                                 object,
                                 object == world ? "bounds" : "duration",
                                 ANARI_BOOL,
                                 &marker,
                                 sizeof(marker),
                                 ANARI_WAIT) &&
          marker;
      },
      "Wrong-type WAIT property must synchronize and preserve output");
  }

  float duration = -1.f;
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(
               device, frame, "duration", ANARI_FLOAT32, &duration, sizeof(duration), ANARI_WAIT) &&
        duration == 0.f;
    },
    "Frame WAIT before first render must set up its communicator");
  CheckCollective(
    communicator,
    [&] {
      return !anariGetProperty(device, frame, "duration", ANARI_FLOAT32, &duration, 1, ANARI_WAIT);
    },
    "Undersized WAIT output must still synchronize");
  CheckCollective(
    communicator,
    [&] {
      return !anariGetProperty(device, world, "bounds", ANARI_FLOAT32_BOX3, nullptr, 0, ANARI_WAIT);
    },
    "Null-output WAIT query must still synchronize");
  CheckCollective(
    communicator,
    [&]
    {
      const bool requested = rank == 0;
      return anariGetProperty(device,
                              frame,
                              requested ? "duration" : "unsupported",
                              ANARI_FLOAT32,
                              &duration,
                              sizeof(duration),
                              ANARI_WAIT) == int(requested);
    },
    "Mixed frame property names must not strand peers");

  bool local = true;
  if (rank == 0)
  {
    float marker[6] = { 31.f, 31.f, 31.f, 31.f, 31.f, 31.f };
    local = !anariGetProperty(
              device, world, "bounds", ANARI_FLOAT32_BOX3, marker, sizeof(marker), ANARI_NO_WAIT) &&
      marker[0] == 31.f;
    local = local &&
      anariGetProperty(
              device, frame, "duration", ANARI_FLOAT32, &duration, sizeof(duration), ANARI_NO_WAIT);
  }
  CheckAll(communicator, local, "NO_WAIT must work when only one rank queries");

  MPI_Comm reversed;
  MPI_Comm_split(communicator, 0, -rank, &reversed);
  anariSetParameter(device, secondFrame, "mpiCommunicator", ANARI_VOID_POINTER, &reversed);
  anariCommitParameters(device, secondFrame);
  CheckCollective(
    reversed,
    [&]
    {
      return anariGetProperty(device,
                              secondFrame,
                              "duration",
                              ANARI_FLOAT32,
                              &duration,
                              sizeof(duration),
                              ANARI_WAIT) == 1;
    },
    "WAIT must resolve a replacement communicator before first render");
  MPI_Comm_free(&reversed);
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              secondFrame,
                              "duration",
                              ANARI_FLOAT32,
                              &duration,
                              sizeof(duration),
                              ANARI_WAIT) == 1;
    },
    "Repeated WAIT must reuse the owned duplicate after the caller frees its communicator");

  // Each frame subgroup operates independently; world bounds retain device scope.
  MPI_Comm subgroup;
  MPI_Comm_split(communicator, rank % 2, -rank, &subgroup);
  anariSetParameter(device, secondFrame, "mpiCommunicator", ANARI_VOID_POINTER, &subgroup);
  anariCommitParameters(device, secondFrame);
  CheckCollective(
    subgroup,
    [&]
    {
      return anariGetProperty(device,
                              secondFrame,
                              "duration",
                              ANARI_FLOAT32,
                              &duration,
                              sizeof(duration),
                              ANARI_WAIT) == 1;
    },
    "Frame WAIT must use its subgroup");
  anariRenderFrame(device, secondFrame);
  CheckBounds(device, world, communicator, 0.f, maximum);
  MPI_Comm_free(&subgroup);

  if (rank == 0)
    SetTriangle(device, geometry, -3.f);
  local = true;
  if (rank == size - 1)
  {
    float marker[6] = { 37.f, 37.f, 37.f, 37.f, 37.f, 37.f };
    local = !anariGetProperty(
              device, world, "bounds", ANARI_FLOAT32_BOX3, marker, sizeof(marker), ANARI_NO_WAIT) &&
      marker[0] == 37.f;
  }
  CheckAll(
    communicator, local, "NO_WAIT bounds must not return a stale result after remote updates");
  CheckBounds(device, world, communicator, -3.f, size > 2 ? maximum : -2.f);

  // A rank-local metadata error preserves the collective frame/camera contract.
  if (rank == 0)
  {
    auto volume = anariNewVolume(device, "transferFunction1D");
    const uint32_t group = 1;
    anariSetParameter(device, volume, "viskores.amr.group", ANARI_UINT32, &group);
    anariCommitParameters(device, volume);
    anari_cpp::setParameterArray1D(device, world, "volume", &volume, 1);
    anariCommitParameters(device, world);
    anariRelease(device, volume);
  }
  anariRenderFrame(device, frame);
  bool error = false;
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              frame,
                              "viskores.mpi.error",
                              ANARI_BOOL,
                              &error,
                              sizeof(error),
                              ANARI_WAIT) &&
        error;
    },
    "WAIT must synchronize after a one-rank render rejection");
  CheckBounds(device, world, communicator, -3.f, size > 2 ? maximum : -2.f);
  if (rank == 0)
  {
    anariUnsetParameter(device, world, "volume");
    anariCommitParameters(device, world);
  }
  anariRenderFrame(device, frame);
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(device,
                              frame,
                              "viskores.mpi.error",
                              ANARI_BOOL,
                              &error,
                              sizeof(error),
                              ANARI_WAIT) &&
        !error;
    },
    "A successful render and WAIT must recover after rejection");

  anariRelease(device, frame);
  anariRelease(device, secondFrame);
  anariRelease(device, world);
  anariRelease(device, empty);
  if (geometry)
    anariRelease(device, geometry);
  anariRelease(device, device);
}

struct LifetimeCounters
{
  int Deleted = 0;
  int Leaks = 0;
};

void CountDeletion(const void* user, const void*)
{
  ++static_cast<LifetimeCounters*>(const_cast<void*>(user))->Deleted;
}

void CountLeaks(const void* user,
                ANARIDevice,
                ANARIObject,
                ANARIDataType,
                ANARIStatusSeverity,
                ANARIStatusCode,
                const char* message)
{
  if (std::strstr(message, "leaked"))
    ++static_cast<LifetimeCounters*>(const_cast<void*>(user))->Leaks;
}

void CheckLifetime(ANARILibrary library, MPI_Comm communicator)
{
  int rank = 0;
  MPI_Comm_rank(communicator, &rank);
  auto device = NewDevice(library, communicator);
  auto other = NewDevice(library, communicator);
  LifetimeCounters counters;
  const ANARIStatusCallback callback = CountLeaks;
  anariSetParameter(device, device, "statusCallback", ANARI_STATUS_CALLBACK, &callback);
  anariSetParameter(device, device, "statusCallbackUserData", ANARI_VOID_POINTER, &counters);
  anariCommitParameters(device, device);
  ANARIGeometry unused = nullptr;
  auto world = NewWorld(device, false, 0.f, unused);
  auto frame = NewFrame(device, world, communicator);
  if (rank == 0)
  {
    // These releases are local even while child handles remain public.
    anariRetain(device, device);
    anariRetain(device, device);
    anariRelease(device, device);
    anariRelease(device, device);
  }
  CheckAll(communicator, true, "Nonfinal device release must not synchronize");

  anariRenderFrame(device, frame);
  // Release without frameReady: the completed future still owns an internal ref.
  anariRelease(device, frame);
  anariRelease(device, world);

  // Also leave a never-rendered frame and captured array alive through internal
  // commit-buffer references. No application handle is used after device release.
  auto pendingWorld = NewWorld(device, false, 0.f, unused);
  auto pendingFrame = NewFrame(device, pendingWorld, communicator);
  anariRelease(device, pendingFrame);
  anariRelease(device, pendingWorld);
  const viskores::Vec3f_32 positions[] = { { 0.f, 0.f, 0.f },
                                           { 1.f, 0.f, 0.f },
                                           { 0.f, 1.f, 0.f } };
  auto array = anariNewArray1D(device, positions, CountDeletion, &counters, ANARI_FLOAT32_VEC3, 3);
  auto geometry = anariNewGeometry(device, "triangle");
  anariSetParameter(device, geometry, "vertex.position", ANARI_ARRAY1D, &array);
  anariCommitParameters(device, geometry);
  anariRelease(device, array);
  anariRelease(device, geometry);
  CheckAll(
    communicator, counters.Deleted == 0, "Captured array should remain internally referenced");
  CheckCollective(
    communicator,
    [&]
    {
      anariRelease(device, device);
      return counters.Deleted == 1 && counters.Leaks == 0;
    },
    "Final application device release must drain children and synchronize");

  auto otherWorld = NewWorld(other, false, 0.f, unused);
  bool valid = false;
  CheckCollective(
    communicator,
    [&]
    {
      return anariGetProperty(
               other, otherWorld, "valid", ANARI_BOOL, &valid, sizeof(valid), ANARI_WAIT) &&
        valid;
    },
    "Releasing one device must not invalidate another device's context");
  anariRelease(other, otherWorld);
  CheckCollective(
    communicator,
    [&]
    {
      anariRelease(other, other);
      return true;
    },
    "An MPI device with no rendered frames still releases collectively");
}

void RunTests()
{
  requireViskoresTestDevice();
  viskores::testing::FloatingPointExceptionTrapDisable();
  auto library = loadViskoresTestLibrary();
  VISKORES_TEST_ASSERT(library);
  MPI_Comm communicator;
  MPI_Comm_dup(MPI_COMM_WORLD, &communicator);
  CheckProperties(library, communicator);
  CheckLifetime(library, communicator);
  int rank = 0;
  MPI_Comm_rank(communicator, &rank);
  MPI_Comm subgroup;
  MPI_Comm_split(communicator, rank % 2 == 0 ? 0 : MPI_UNDEFINED, -rank, &subgroup);
  if (subgroup != MPI_COMM_NULL)
  {
    CheckProperties(library, subgroup);
    CheckLifetime(library, subgroup);
    MPI_Comm_free(&subgroup);
  }
  MPI_Barrier(communicator);
  MPI_Comm_free(&communicator);
  anariUnloadLibrary(library);
}
} // namespace

int UnitTestANARIMPIExtension(int argc, char* argv[])
{
  int initialized = 0, requested = MPI_THREAD_FUNNELED, provided = MPI_THREAD_SINGLE;
  MPI_Initialized(&initialized);
  for (int i = 1; i < argc; ++i)
  {
    if (std::strcmp(argv[i], "--mpi-single") == 0)
      requested = MPI_THREAD_SINGLE;
    if (std::strcmp(argv[i], "--mpi-serialized") == 0)
      requested = MPI_THREAD_SERIALIZED;
    if (std::strcmp(argv[i], "--mpi-multiple") == 0)
      requested = MPI_THREAD_MULTIPLE;
  }
  if (!initialized)
    MPI_Init_thread(&argc, &argv, requested, &provided);
  else
    MPI_Query_thread(&provided);
  int result = 255;
  if (provided >= requested)
  {
    if (requested >= MPI_THREAD_SERIALIZED)
    {
      std::thread worker([&]
                         { result = viskores::cont::testing::Testing::Run(RunTests, argc, argv); });
      worker.join();
    }
    else
      result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
  }
  if (!initialized)
    MPI_Finalize();
  return result;
}
