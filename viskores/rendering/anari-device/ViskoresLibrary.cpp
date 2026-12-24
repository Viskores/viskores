//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "ViskoresDevice.h"
#include "anari/backend/LibraryImpl.h"
#include "anari_library_viskores_export.h"
#include "anari_library_viskores_queries.h"

#include <cstring>
#include <memory>
#include <viskores/cont/Initialize.h>

namespace viskores_device
{

struct ViskoresLibrary : public anari::LibraryImpl
{
  ViskoresLibrary(void* lib, ANARIStatusCallback defaultStatusCB, const void* statusCBPtr);

  ANARIDevice newDevice(const char* subtype) override;
  ANARIDevice newInitializedDevice(const char* subtype, ANARIParameterValue* parameters) override;
  const char** getDeviceSubtypes() override;
  const char** getDeviceExtensions(const char* deviceType) override;
};

// Definitions ////////////////////////////////////////////////////////////////

ViskoresLibrary::ViskoresLibrary(void* lib,
                                 ANARIStatusCallback defaultStatusCB,
                                 const void* statusCBPtr)
  : anari::LibraryImpl(lib, defaultStatusCB, statusCBPtr)
{
}

ANARIDevice ViskoresLibrary::newDevice(const char* subtype)
{
  return this->newInitializedDevice(subtype, nullptr);
}

ANARIDevice ViskoresLibrary::newInitializedDevice(const char* subtype,
                                                  ANARIParameterValue* parameters)
{
  const bool mpi = subtype && std::strcmp(subtype, "mpi") == 0;
  auto device = std::make_unique<ViskoresDevice>(this_library());
  if (!mpi)
  {
    if (!viskores::cont::IsInitialized())
      viskores::cont::Initialize();
    return reinterpret_cast<ANARIDevice>(device.release());
  }

  const void* communicator = nullptr;
  for (auto p = parameters; p && p->name; ++p)
    if (std::strcmp(p->name, "viskores.mpiCommunicator") == 0)
    {
      if (p->type != ANARI_VOID_POINTER)
      {
        if (this->defaultStatusCB())
          this->defaultStatusCB()(this->defaultStatusCBUserPtr(),
                                  reinterpret_cast<ANARIDevice>(device.get()),
                                  nullptr,
                                  ANARI_DEVICE,
                                  ANARI_SEVERITY_ERROR,
                                  ANARI_STATUS_INVALID_ARGUMENT,
                                  "viskores.mpiCommunicator requires ANARI_VOID_POINTER");
        return nullptr;
      }
      communicator = p->value;
    }
  if (!device->initializeMPI(communicator))
    return nullptr;
  // Initialize Viskores only after validating application-owned MPI state.
  if (!viskores::cont::IsInitialized())
    viskores::cont::Initialize();
  return reinterpret_cast<ANARIDevice>(device.release());
}

const char** ViskoresLibrary::getDeviceSubtypes()
{
  static const char* subtypes[] = { "default",
#ifdef VISKORES_ENABLE_MPI
                                    "mpi",
#endif
                                    nullptr };
  return subtypes;
}

const char** ViskoresLibrary::getDeviceExtensions(const char* /*deviceType*/)
{
  return query_extensions();
}

} // namespace viskores_device

// Define library entrypoint //////////////////////////////////////////////////

extern "C" VISKORES_LIBRARY_INTERFACE ANARI_DEFINE_LIBRARY_ENTRYPOINT(viskores, handle, scb, scbPtr)
{
  return (ANARILibrary) new viskores_device::ViskoresLibrary(handle, scb, scbPtr);
}
