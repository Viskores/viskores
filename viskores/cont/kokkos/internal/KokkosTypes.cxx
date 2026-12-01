//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/kokkos/internal/KokkosTypes.h>

#if defined(VISKORES_KOKKOS_CUDA)
#include <cuda_runtime_api.h>
#endif

namespace viskores
{
namespace cont
{
namespace kokkos
{
namespace internal
{

const ExecutionSpace& GetExecutionSpaceInstance()
{
  // We use per-thread execution spaces so that the threads can execute independently without
  // requiring global synchronizations.
#if defined(VISKORES_KOKKOS_CUDA)
  static thread_local ExecutionSpace space = []()
  {
    // Kokkos finds the device of a stream it is given through the CUDA driver API (cuStreamGetCtx),
    // which needs a CUDA context current on the calling thread. A thread other than the one that
    // initialized Kokkos has none until it makes a runtime call that binds one. Without this call,
    // the first use of Viskores from such a thread fails with "invalid device context".
    cudaSetDevice(Kokkos::Cuda().cuda_device());
    return ExecutionSpace(cudaStreamPerThread);
  }();
#else
  static thread_local ExecutionSpace space;
#endif
  return space;
}

}
}
}
} // viskores::cont::kokkos::internal
