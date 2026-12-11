//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/kokkos/internal/DeviceAdapterAlgorithmKokkos.h>

#include <string>

namespace
{

constexpr static viskores::Id ErrorMessageMaxLength = 1024;

using ErrorMessageView = viskores::cont::kokkos::internal::KokkosViewExec<char>;

// The view of a thread lives until that thread ends, which for the main thread is after `main` returns.
// An application that initializes Kokkos itself may have finalized it by then, and Kokkos aborts when a
// view is deallocated after `Kokkos::finalize`. The view is then left alone, as `Free` in KokkosAlloc.cxx
// leaves buffers alone: the device releases the memory with the process.
struct ErrorMessageViewHolder
{
  ErrorMessageView* View =
    new ErrorMessageView(std::string("ErrorMessageViewInstance"), ErrorMessageMaxLength);

  ErrorMessageViewHolder() = default;
  ErrorMessageViewHolder(const ErrorMessageViewHolder&) = delete;
  void operator=(const ErrorMessageViewHolder&) = delete;

  ~ErrorMessageViewHolder()
  {
    if (Kokkos::is_initialized())
    {
      delete this->View;
    }
  }
};

ErrorMessageView GetErrorMessageViewInstance()
{
  static thread_local ErrorMessageViewHolder local;
  return *local.View;
}

} // anonymous namespace

namespace viskores
{
namespace cont
{

viskores::exec::internal::ErrorMessageBuffer
DeviceAdapterAlgorithm<viskores::cont::DeviceAdapterTagKokkos>::GetErrorMessageBufferInstance()
{
  return viskores::exec::internal::ErrorMessageBuffer(GetErrorMessageViewInstance().data(),
                                                      ErrorMessageMaxLength);
}

void DeviceAdapterAlgorithm<viskores::cont::DeviceAdapterTagKokkos>::CheckForErrors()
{
  static thread_local char hostBuffer[ErrorMessageMaxLength] = "";

  auto deviceView = GetErrorMessageViewInstance();

  if (Kokkos::SpaceAccessibility<Kokkos::HostSpace, decltype(deviceView)::memory_space>::accessible)
  {
    viskores::cont::kokkos::internal::GetExecutionSpaceInstance().fence();
    if (deviceView(0) != '\0')
    {
      auto excep = viskores::cont::ErrorExecution(deviceView.data());
      deviceView(0) = '\0'; // clear
      viskores::cont::kokkos::internal::GetExecutionSpaceInstance().fence();
      throw excep;
    }
  }
  else
  {
    viskores::cont::kokkos::internal::KokkosViewCont<char> hostView(hostBuffer,
                                                                    ErrorMessageMaxLength);
    Kokkos::deep_copy(
      viskores::cont::kokkos::internal::GetExecutionSpaceInstance(), hostView, deviceView);
    viskores::cont::kokkos::internal::GetExecutionSpaceInstance().fence();

    if (hostView(0) != '\0')
    {
      auto excep = viskores::cont::ErrorExecution(hostView.data());
      hostView(0) = '\0'; // clear
      Kokkos::deep_copy(
        viskores::cont::kokkos::internal::GetExecutionSpaceInstance(), deviceView, hostView);
      throw excep;
    }
  }
}

}
} // viskores::cont
