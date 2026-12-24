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
#include <cstring>
#ifdef VISKORES_ENABLE_MPI
#include <mpi.h>
#endif

namespace
{
bool CheckLifecycle = false;

bool Contains(const char** values, const char* expected)
{
  for (auto p = values; p && *p; ++p)
    if (std::strcmp(*p, expected) == 0)
      return true;
  return false;
}

void CheckDiscovery(ANARILibrary library)
{
  const auto subtypes = anariGetDeviceSubtypes(library);
  VISKORES_TEST_ASSERT(subtypes && std::strcmp(subtypes[0], "default") == 0);
#ifdef VISKORES_ENABLE_MPI
  VISKORES_TEST_ASSERT(Contains(subtypes, "mpi"));
#else
  VISKORES_TEST_ASSERT(!Contains(subtypes, "mpi"));
#endif
  for (const char* subtype : { "default", "mpi" })
    VISKORES_TEST_ASSERT(
      !Contains(anariGetDeviceExtensions(library, subtype), "ANARI_KHR_DATA_PARALLEL_MPI"));
}

void CheckDefaultDevice(ANARILibrary library)
{
  auto device = anariNewDevice(library, "default");
  VISKORES_TEST_ASSERT(device);
  auto world = anariNewWorld(device);
  auto frame = anariNewFrame(device);
  anariRelease(device, frame);
  anariRelease(device, world);
  anariRelease(device, device);
}

#ifdef VISKORES_ENABLE_MPI
void CheckFrame(ANARIDevice device, ANARIFrame frame, MPI_Comm comm, bool expectedError = false)
{
  anariRenderFrame(device, frame);
  anariFrameReady(device, frame, ANARI_WAIT);
  bool error = false;
  VISKORES_TEST_ASSERT(anariGetProperty(
    device, frame, "viskores.mpi.error", ANARI_BOOL, &error, sizeof(error), ANARI_NO_WAIT));
  int success = error == expectedError, allSuccess = 0;
  MPI_Allreduce(&success, &allSuccess, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(allSuccess, "MPI device frame unexpectedly succeeded or failed");
  if (expectedError)
    return;
  int rank = 0;
  MPI_Comm_rank(comm, &rank);
  uint32_t width = 0, height = 0;
  ANARIDataType type = ANARI_UNKNOWN;
  const auto* color = static_cast<const float*>(
    anariMapFrame(device, frame, "channel.color", &width, &height, &type));
  success =
    rank == 0 ? color && width == 4 && height == 3 && type == ANARI_FLOAT32_VEC4 : color == nullptr;
  if (rank == 0 && success)
    for (unsigned int i = 0; i < width * height; ++i)
      success = success && test_equal(color[4 * i], .25f) && test_equal(color[4 * i + 1], .5f) &&
        test_equal(color[4 * i + 2], .75f) && test_equal(color[4 * i + 3], 1.f);
  MPI_Allreduce(&success, &allSuccess, 1, MPI_INT, MPI_MIN, comm);
  VISKORES_TEST_ASSERT(allSuccess, "Incorrect image or communicator-local root ownership");
  anariUnmapFrame(device, frame, "channel.color");
}

void SetCommunicator(ANARIDevice device, ANARIFrame frame, MPI_Comm comm)
{
  // This stack pointer expires before the deferred frame commit is flushed.
  anariSetParameter(device, frame, "mpiCommunicator", ANARI_VOID_POINTER, &comm);
  anariCommitParameters(device, frame);
}

void CheckDevice(ANARILibrary library, MPI_Comm comm, bool subgroup)
{
  int rank = 0;
  MPI_Comm_rank(comm, &rank);
  MPI_Comm bootstrap;
  MPI_Comm_dup(comm, &bootstrap);
  ANARIParameterValue parameters[] = {
    { "viskores.mpiCommunicator", ANARI_VOID_POINTER, &bootstrap },
    { nullptr, ANARI_UNKNOWN, nullptr }
  };
  auto device = anariNewInitializedDevice(library, "mpi", parameters);
  VISKORES_TEST_ASSERT(device);
  MPI_Comm_free(&bootstrap); // The device must already own its duplicate.
  const auto* initializer =
    static_cast<const bool*>(anariGetParameterInfo(device,
                                                   ANARI_DEVICE,
                                                   nullptr,
                                                   "viskores.mpiCommunicator",
                                                   ANARI_VOID_POINTER,
                                                   "initializer",
                                                   ANARI_BOOL));
  VISKORES_TEST_ASSERT(initializer && *initializer);
  const char** extensions = nullptr;
  VISKORES_TEST_ASSERT(anariGetProperty(device,
                                        device,
                                        "extension",
                                        ANARI_STRING_LIST,
                                        &extensions,
                                        sizeof(extensions),
                                        ANARI_NO_WAIT));
  VISKORES_TEST_ASSERT(!Contains(extensions, "ANARI_KHR_DATA_PARALLEL_MPI"));

  auto camera = anariNewCamera(device, "orthographic");
  const float position[] = { 0.f, 0.f, 2.f }, direction[] = { 0.f, 0.f, -1.f };
  anariSetParameter(device, camera, "position", ANARI_FLOAT32_VEC3, position);
  anariSetParameter(device, camera, "direction", ANARI_FLOAT32_VEC3, direction);
  anariCommitParameters(device, camera);
  auto renderer = anariNewRenderer(device, "default");
  const float background[] = { .25f, .5f, .75f, 1.f };
  anariSetParameter(device, renderer, "background", ANARI_FLOAT32_VEC4, background);
  anariCommitParameters(device, renderer);

  ANARIWorld worlds[2];
  ANARIFrame frames[2];
  for (int i = 0; i < 2; ++i)
  {
    // Local object counts and internal World helper objects must not affect IDs.
    for (int j = 0; j < rank + i; ++j)
    {
      const float value = float(j);
      auto array = anariNewArray1D(device, &value, nullptr, nullptr, ANARI_FLOAT32, 1);
      auto geometry = anariNewGeometry(device, "triangle");
      anariRelease(device, geometry);
      anariRelease(device, array);
    }
    worlds[i] = anariNewWorld(device);
    anariCommitParameters(device, worlds[i]);
    frames[i] = anariNewFrame(device);
    const uint32_t size[] = { 4, 3 };
    const ANARIDataType colorType = ANARI_FLOAT32_VEC4;
    anariSetParameter(device, frames[i], "size", ANARI_UINT32_VEC2, size);
    anariSetParameter(device, frames[i], "channel.color", ANARI_DATA_TYPE, &colorType);
    anariSetParameter(device, frames[i], "world", ANARI_WORLD, &worlds[i]);
    anariSetParameter(device, frames[i], "camera", ANARI_CAMERA, &camera);
    anariSetParameter(device, frames[i], "renderer", ANARI_RENDERER, &renderer);
    if (subgroup)
    {
      int worldSize = 0, commSize = 0;
      MPI_Comm_size(MPI_COMM_WORLD, &worldSize);
      MPI_Comm_size(comm, &commSize);
      if (commSize < worldSize && i == 0)
      {
        anariCommitParameters(device, frames[i]);
        CheckFrame(device, frames[i], comm, true);
      }
      SetCommunicator(device, frames[i], comm);
    }
    anariCommitParameters(device, frames[i]);
  }
  CheckFrame(device, frames[1], comm);
  CheckFrame(device, frames[0], comm);
  CheckFrame(device, frames[1], comm);

  MPI_Comm reversed;
  MPI_Comm_split(comm, 0, -rank, &reversed);
  SetCommunicator(device, frames[0], reversed);
  CheckFrame(device, frames[0], reversed);
  MPI_Comm_free(&reversed); // Repeated rendering uses the owned frame duplicate.
  // Restore using a fresh communicator, including reuse of a freed handle value.
  MPI_Comm replacement;
  MPI_Comm_dup(comm, &replacement);
  SetCommunicator(device, frames[0], replacement);
  CheckFrame(device, frames[0], replacement);
  MPI_Comm_free(&replacement);
  CheckFrame(device, frames[0], comm);
  if (!subgroup)
  {
    anariUnsetParameter(device, frames[0], "mpiCommunicator");
    anariCommitParameters(device, frames[0]);
    CheckFrame(device, frames[0], comm);
  }
  bool enable = false;
  anariSetParameter(device, frames[0], "viskores.mpi", ANARI_BOOL, &enable);
  anariCommitParameters(device, frames[0]);
  CheckFrame(device, frames[0], comm, true);
  anariUnsetParameter(device, frames[0], "viskores.mpi");
  anariCommitParameters(device, frames[0]);
  CheckFrame(device, frames[0], comm);

  for (int i = 0; i < 2; ++i)
  {
    anariRelease(device, frames[i]);
    anariRelease(device, worlds[i]);
  }
  anariRelease(device, camera);
  anariRelease(device, renderer);
  anariRelease(device, device);
}

#endif

void RunTests()
{
  viskores::testing::FloatingPointExceptionTrapDisable();
  auto library = loadViskoresTestLibrary();
  VISKORES_TEST_ASSERT(library);
  CheckDiscovery(library);
  CheckDefaultDevice(library);
#ifdef VISKORES_ENABLE_MPI
  int initialized = 0, finalized = 0;
  MPI_Initialized(&initialized);
  MPI_Finalized(&finalized);
  if (initialized && !finalized)
  {
    MPI_Comm invalid = MPI_COMM_NULL;
    ANARIParameterValue parameters[] = {
      { "viskores.mpiCommunicator", ANARI_VOID_POINTER, &invalid },
      { nullptr, ANARI_UNKNOWN, nullptr }
    };
    VISKORES_TEST_ASSERT(!anariNewInitializedDevice(library, "mpi", parameters));
    parameters[0].type = ANARI_UINT64;
    VISKORES_TEST_ASSERT(!anariNewInitializedDevice(library, "mpi", parameters));
    auto device = anariNewDevice(library, "mpi");
    VISKORES_TEST_ASSERT(device);
    anariRelease(device, device);
    CheckDevice(library, MPI_COMM_WORLD, false);
    int rank = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm subgroup;
    // Only even ranks create this device; others do independent Serial work.
    MPI_Comm_split(MPI_COMM_WORLD, rank % 2 == 0 ? 0 : MPI_UNDEFINED, -rank, &subgroup);
    if (subgroup != MPI_COMM_NULL)
    {
      CheckDevice(library, subgroup, true);
      MPI_Comm_free(&subgroup);
    }
    else
    {
      CheckDiscovery(library);
      CheckDefaultDevice(library);
    }
    MPI_Barrier(MPI_COMM_WORLD);
  }
  else
#endif
    VISKORES_TEST_ASSERT(!anariNewDevice(library, "mpi"));
  anariUnloadLibrary(library);
}
} // namespace

int UnitTestANARIMPIDevice(int argc, char* argv[])
{
  // This entry point checks loading before Testing::Run can initialize MPI.
  if (!isViskoresTestDevice())
  {
    // Initialize and shut down the selected backend even when this test is skipped.
    return viskores::cont::testing::Testing::Run(requireViskoresTestDevice, argc, argv);
  }
  for (int i = 1; i < argc; ++i)
    CheckLifecycle = CheckLifecycle || std::strcmp(argv[i], "--mpi-lifecycle") == 0;
#ifdef VISKORES_ENABLE_MPI
  int initialized = 0, provided = MPI_THREAD_SINGLE;
  MPI_Initialized(&initialized);
  if (!initialized)
  {
    // Testing::Run initializes MPI, so verify the fresh-process path first.
    auto library = loadViskoresTestLibrary();
    if (!library)
      return 1;
    const bool advertised = Contains(anariGetDeviceSubtypes(library), "mpi");
    const bool extension =
      Contains(anariGetDeviceExtensions(library, "mpi"), "ANARI_KHR_DATA_PARALLEL_MPI");
    auto rejected = anariNewDevice(library, "mpi");
    MPI_Initialized(&initialized);
    if (!advertised || extension || rejected || initialized)
      return 1;
    anariUnloadLibrary(library);
    if (CheckLifecycle)
      MPI_Init(&argc, &argv); // Explicitly exercise MPI_THREAD_SINGLE.
    else
      MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
  }
#endif
  const int result = viskores::cont::testing::Testing::Run(RunTests, argc, argv);
#ifdef VISKORES_ENABLE_MPI
  if (!initialized)
  {
    MPI_Finalize();
    auto library = loadViskoresTestLibrary();
    if (!library || anariNewDevice(library, "mpi"))
      return 1;
    anariUnloadLibrary(library);
  }
#endif
  return result;
}
