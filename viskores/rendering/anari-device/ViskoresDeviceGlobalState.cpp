//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "ViskoresDeviceGlobalState.h"
#include "frame/Frame.h"

namespace viskores_device
{

#ifdef VISKORES_ENABLE_MPI
struct ViskoresDeviceGlobalState::MPIState
{
  MPI_Comm communicator{ MPI_COMM_NULL };
};

void* ViskoresDeviceGlobalState::mpiCommunicator()
{
  return &this->mpiState->communicator;
}
#endif

ViskoresDeviceGlobalState::ViskoresDeviceGlobalState(ANARIDevice d)
  : helium::BaseGlobalDeviceState(d)
#ifdef VISKORES_ENABLE_MPI
  , mpiState(new MPIState)
#endif
{
}

ViskoresDeviceGlobalState::~ViskoresDeviceGlobalState()
{
#ifdef VISKORES_ENABLE_MPI
  if (this->mpiState->communicator != MPI_COMM_NULL && this->mpiCallsAllowed())
    MPI_Comm_free(&this->mpiState->communicator);
#endif
}

#ifdef VISKORES_ENABLE_MPI
bool ViskoresDeviceGlobalState::mpiCallsAllowed()
{
  int initialized = 0, finalized = 0;
  MPI_Initialized(&initialized);
  MPI_Finalized(&finalized);
  if (!initialized || finalized)
    return false;
  int level = MPI_THREAD_SINGLE, mainThread = 0;
  MPI_Query_thread(&level);
  MPI_Is_thread_main(&mainThread);
  // ANARI calls sharing a device are externally synchronized by the caller.
  return level >= MPI_THREAD_SERIALIZED || mainThread;
}
#endif

void ViskoresDeviceGlobalState::waitOnCurrentFrame() const
{
  if (currentFrame)
    currentFrame->wait();
}

} // namespace viskores_device
