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

#include "array/Array1D.h"
#include "array/Array2D.h"
#include "array/Array3D.h"
#include "array/ObjectArray.h"
#include "frame/Frame.h"
#include "scene/volume/spatial_field/SpatialField.h"

#include "anari_library_viskores_queries.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <vector>
#include <viskores/Version.h>

namespace viskores_device
{

///////////////////////////////////////////////////////////////////////////////
// Helper functions ///////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

template <typename HANDLE_T, typename OBJECT_T>
inline HANDLE_T getHandleForAPI(OBJECT_T* object)
{
  return (HANDLE_T)object;
}

template <typename OBJECT_T, typename HANDLE_T, typename... Args>
inline HANDLE_T createObjectForAPI(ViskoresDeviceGlobalState* s, Args&&... args)
{
  return getHandleForAPI<HANDLE_T>(new OBJECT_T(s, std::forward<Args>(args)...));
}

///////////////////////////////////////////////////////////////////////////////
// ViskoresDevice definitions
// /////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

bool ViskoresDevice::initializeMPI(const void* communicator)
{
#ifdef VISKORES_ENABLE_MPI
  if (!this->deviceState()->mpiCallsAllowed())
  {
    reportMessage(ANARI_SEVERITY_ERROR,
                  "MPI device creation requires active MPI on a permitted thread");
    return false;
  }
  MPI_Comm requested = communicator ? *static_cast<const MPI_Comm*>(communicator) : MPI_COMM_WORLD;
  if (requested == MPI_COMM_NULL)
  {
    reportMessage(ANARI_SEVERITY_ERROR, "MPI device requires a non-null communicator");
    return false;
  }
  int intercommunicator = 0;
  MPI_Comm_test_inter(requested, &intercommunicator);
  if (intercommunicator)
  {
    reportMessage(ANARI_SEVERITY_ERROR, "MPI devices require an intracommunicator");
    return false;
  }
  if (MPI_Comm_dup(requested, static_cast<MPI_Comm*>(this->deviceState()->mpiCommunicator())) !=
      MPI_SUCCESS)
    return false;
  this->deviceState()->mpiDevice = true;
  return true;
#else
  (void)communicator;
  reportMessage(ANARI_SEVERITY_ERROR, "MPI device requires an MPI-enabled Viskores build");
  return false;
#endif
}

void ViskoresDevice::setParameter(ANARIObject object,
                                  const char* name,
                                  ANARIDataType type,
                                  const void* value)
{
#ifdef VISKORES_ENABLE_MPI
  if (this->deviceState()->mpiDevice && object && !handleIsDevice(object) &&
      reinterpret_cast<helium::BaseObject*>(object)->type() == ANARI_FRAME &&
      std::string_view(name) == "mpiCommunicator" && type == ANARI_VOID_POINTER)
  {
    value = reinterpret_cast<Frame*>(object)->captureMPICommunicator(value);
  }
#endif
  if (this->deviceState()->mpiDevice && handleIsDevice(object) &&
      std::string_view(name) == "viskores.mpiCommunicator")
  {
    reportMessage(ANARI_SEVERITY_ERROR, "viskores.mpiCommunicator is a device initializer");
    return;
  }
  helium::BaseDevice::setParameter(object, name, type, value);
}

// Data Arrays ////////////////////////////////////////////////////////////////

void* ViskoresDevice::mapArray(ANARIArray a)
{
  deviceState()->renderingSemaphore.arrayMapAcquire();
  return helium::BaseDevice::mapArray(a);
}

void ViskoresDevice::unmapArray(ANARIArray a)
{
  helium::BaseDevice::unmapArray(a);
  deviceState()->renderingSemaphore.arrayMapRelease();
}

// API Objects ////////////////////////////////////////////////////////////////

ANARIArray1D ViskoresDevice::newArray1D(const void* appMemory,
                                        ANARIMemoryDeleter deleter,
                                        const void* userData,
                                        ANARIDataType type,
                                        uint64_t numItems)
{
  initDevice();

  Array1DMemoryDescriptor md;
  md.appMemory = appMemory;
  md.deleter = deleter;
  md.deleterPtr = userData;
  md.elementType = type;
  md.numItems = numItems;

  if (anari::isObject(type))
    return createObjectForAPI<ObjectArray, ANARIArray1D>(deviceState(), md);
  else
    return createObjectForAPI<Array1D, ANARIArray1D>(deviceState(), md);
}

ANARIArray2D ViskoresDevice::newArray2D(const void* appMemory,
                                        ANARIMemoryDeleter deleter,
                                        const void* userData,
                                        ANARIDataType type,
                                        uint64_t numItems1,
                                        uint64_t numItems2)
{
  initDevice();

  Array2DMemoryDescriptor md;
  md.appMemory = appMemory;
  md.deleter = deleter;
  md.deleterPtr = userData;
  md.elementType = type;
  md.numItems1 = numItems1;
  md.numItems2 = numItems2;

  return createObjectForAPI<Array2D, ANARIArray2D>(deviceState(), md);
}

ANARIArray3D ViskoresDevice::newArray3D(const void* appMemory,
                                        ANARIMemoryDeleter deleter,
                                        const void* userData,
                                        ANARIDataType type,
                                        uint64_t numItems1,
                                        uint64_t numItems2,
                                        uint64_t numItems3)
{
  initDevice();

  Array3DMemoryDescriptor md;
  md.appMemory = appMemory;
  md.deleter = deleter;
  md.deleterPtr = userData;
  md.elementType = type;
  md.numItems1 = numItems1;
  md.numItems2 = numItems2;
  md.numItems3 = numItems3;

  return createObjectForAPI<Array3D, ANARIArray3D>(deviceState(), md);
}

ANARICamera ViskoresDevice::newCamera(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARICamera>(Camera::createInstance(subtype, deviceState()));
}

ANARIFrame ViskoresDevice::newFrame()
{
#ifdef VISKORES_ENABLE_MPI
  if (this->deviceState()->mpiDevice && !this->deviceState()->mpiCallsAllowed())
  {
    reportMessage(ANARI_SEVERITY_ERROR,
                  "MPI frame creation requires active MPI on a permitted thread");
    return nullptr;
  }
#endif
  initDevice();
  return createObjectForAPI<Frame, ANARIFrame>(deviceState(), deviceState()->nextFrameId++);
}

ANARIGeometry ViskoresDevice::newGeometry(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARIGeometry>(Geometry::createInstance(subtype, deviceState()));
}

ANARIGroup ViskoresDevice::newGroup()
{
  initDevice();
  return createObjectForAPI<Group, ANARIGroup>(deviceState());
}

ANARIInstance ViskoresDevice::newInstance(const char* /*subtype*/)
{
  initDevice();
  return createObjectForAPI<Instance, ANARIInstance>(deviceState());
}

ANARILight ViskoresDevice::newLight(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARILight>(Light::createInstance(subtype, deviceState()));
}

ANARIMaterial ViskoresDevice::newMaterial(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARIMaterial>(Material::createInstance(subtype, deviceState()));
}

ANARIRenderer ViskoresDevice::newRenderer(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARIRenderer>(Renderer::createInstance(subtype, deviceState()));
}

ANARISampler ViskoresDevice::newSampler(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARISampler>(Sampler::createInstance(subtype, deviceState()));
}

ANARISpatialField ViskoresDevice::newSpatialField(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARISpatialField>(SpatialField::createInstance(subtype, deviceState()));
}

ANARISurface ViskoresDevice::newSurface()
{
  initDevice();
  return createObjectForAPI<Surface, ANARISurface>(deviceState());
}

ANARIVolume ViskoresDevice::newVolume(const char* subtype)
{
  initDevice();
  return getHandleForAPI<ANARIVolume>(Volume::createInstance(subtype, deviceState()));
}

ANARIWorld ViskoresDevice::newWorld()
{
#ifdef VISKORES_ENABLE_MPI
  if (this->deviceState()->mpiDevice && !this->deviceState()->mpiCallsAllowed())
  {
    reportMessage(ANARI_SEVERITY_ERROR,
                  "MPI world creation requires active MPI on a permitted thread");
    return nullptr;
  }
#endif
  initDevice();
  return createObjectForAPI<World, ANARIWorld>(deviceState(), deviceState()->nextWorldId++);
}

// Query functions ////////////////////////////////////////////////////////////

const char** ViskoresDevice::getObjectSubtypes(ANARIDataType objectType)
{
  // SDK query generators use subtype names as C++ identifiers without escaping
  // dots. Keep the identifier-safe metadata spelling private to these queries.
  if (objectType == ANARI_SPATIAL_FIELD)
  {
    static std::vector<const char*> fields = []
    {
      std::vector<const char*> names;
      for (auto p = viskores_device::query_object_types(ANARI_SPATIAL_FIELD); *p; ++p)
        names.push_back(std::string_view(*p) == "viskores_structuredRectilinear"
                          ? "viskores.structuredRectilinear"
                          : *p);
      names.push_back(nullptr);
      return names;
    }();
    return fields.data();
  }
  return viskores_device::query_object_types(objectType);
}

const void* ViskoresDevice::getObjectInfo(ANARIDataType objectType,
                                          const char* objectSubtype,
                                          const char* infoName,
                                          ANARIDataType infoType)
{
  if (this->deviceState()->mpiDevice && objectType == ANARI_DEVICE &&
      std::string_view(infoName) == "parameter" && infoType == ANARI_PARAMETER_LIST)
  {
    static const auto parameters = []
    {
      std::vector<ANARIParameter> result;
      auto original = static_cast<const ANARIParameter*>(viskores_device::query_object_info(
        ANARI_DEVICE, "default", "parameter", ANARI_PARAMETER_LIST));
      if (original)
        for (; original->name; ++original)
          result.push_back(*original);
      result.push_back({ "viskores.mpiCommunicator", ANARI_VOID_POINTER });
      result.push_back({ nullptr, ANARI_UNKNOWN });
      return result;
    }();
    return parameters.data();
  }
  if (objectType == ANARI_SPATIAL_FIELD && objectSubtype &&
      std::string_view(objectSubtype) == "viskores.structuredRectilinear")
    objectSubtype = "viskores_structuredRectilinear";
  return viskores_device::query_object_info(objectType, objectSubtype, infoName, infoType);
}

const void* ViskoresDevice::getParameterInfo(ANARIDataType objectType,
                                             const char* objectSubtype,
                                             const char* parameterName,
                                             ANARIDataType parameterType,
                                             const char* infoName,
                                             ANARIDataType infoType)
{
  if (objectType == ANARI_SPATIAL_FIELD && objectSubtype &&
      std::string_view(objectSubtype) == "viskores.structuredRectilinear")
    objectSubtype = "viskores_structuredRectilinear";
  if (this->deviceState()->mpiDevice && objectType == ANARI_DEVICE &&
      std::string_view(parameterName) == "viskores.mpiCommunicator" &&
      parameterType == ANARI_VOID_POINTER)
  {
    static const bool yes = true, no = false;
    if (std::string_view(infoName) == "initializer" && infoType == ANARI_BOOL)
      return &yes;
    if (std::string_view(infoName) == "required" && infoType == ANARI_BOOL)
      return &no;
    if (std::string_view(infoName) == "description" && infoType == ANARI_STRING)
      return "Pointer to an MPI_Comm, duplicated during collective MPI device creation. Defaults "
             "to MPI_COMM_WORLD.";
    return nullptr;
  }
  return viskores_device::query_param_info(
    objectType, objectSubtype, parameterName, parameterType, infoName, infoType);
}

// Object + Parameter Lifetime Management /////////////////////////////////////

int ViskoresDevice::getProperty(ANARIObject object,
                                const char* name,
                                ANARIDataType type,
                                void* mem,
                                uint64_t size,
                                uint32_t mask)
{
#ifdef VISKORES_ENABLE_MPI
  if (this->deviceState()->mpiDevice && object && !this->handleIsDevice(object))
  {
    const auto objectType = reinterpret_cast<helium::BaseObject*>(object)->type();
    if (objectType == ANARI_FRAME || objectType == ANARI_WORLD)
    {
      if ((mask & ANARI_WAIT) != 0)
        return this->getMPIProperty(object, name, type, mem, size);
      // Global bounds cannot be refreshed locally after remote updates.
      if (objectType == ANARI_WORLD && std::string_view(name) == "bounds")
        return 0;
      if (!mem || size < anari::sizeOf(type))
        return 0;
      return helium::BaseDevice::getProperty(object, name, type, mem, size, ANARI_NO_WAIT);
    }
  }
#endif
  if ((mask & ANARI_WAIT) != 0)
  {
    auto lock = this->scopeLockObject();
    this->deviceState()->waitOnCurrentFrame();
    mask = ANARI_WAIT;
  }

  return helium::BaseDevice::getProperty(object, name, type, mem, size, mask);
}


void ViskoresDevice::retain(ANARIObject object)
{
  if (this->deviceState()->mpiDevice && this->handleIsDevice(object))
    ++this->m_applicationReferences;
  helium::BaseDevice::retain(object);
}

void ViskoresDevice::release(ANARIObject object)
{
#ifdef VISKORES_ENABLE_MPI
  if (this->deviceState()->mpiDevice && object && this->handleIsDevice(object))
  {
    if (this->m_applicationReferences == 1)
    {
      if (!ViskoresDeviceGlobalState::mpiCallsAllowed())
      {
        this->reportMessage(ANARI_SEVERITY_ERROR,
                            "Final MPI device release requires active MPI on a permitted thread");
        return;
      }
      // Helium's private device counter is separate from child-object references.
      // Synchronize at the public release boundary, before delegation can delete us.
      this->deviceState()->waitOnCurrentFrame();
      this->deviceState()->commitBuffer.clear();
      MPI_Barrier(*static_cast<MPI_Comm*>(this->deviceState()->mpiCommunicator()));
    }
    --this->m_applicationReferences;
  }
#endif
  helium::BaseDevice::release(object);
}

#ifdef VISKORES_ENABLE_MPI
int ViskoresDevice::getMPIProperty(ANARIObject object,
                                   const char* name,
                                   ANARIDataType type,
                                   void* mem,
                                   uint64_t size)
{
  if (!ViskoresDeviceGlobalState::mpiCallsAllowed())
  {
    this->reportMessage(ANARI_SEVERITY_ERROR,
                        "MPI WAIT properties require active MPI on a permitted thread");
    return 0;
  }
  auto lock = this->scopeLockObject();
  bool prepared = true;
  try
  {
    this->deviceState()->waitOnCurrentFrame();
    this->deviceState()->commitBuffer.flush();
  }
  catch (const std::exception& error)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR, "MPI property preparation failed: %s", error.what());
    prepared = false;
  }
  catch (...)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR, "MPI property preparation failed");
    prepared = false;
  }

  const auto objectType = reinterpret_cast<helium::BaseObject*>(object)->type();
  const bool worldQuery = objectType == ANARI_WORLD;
  auto* world = worldQuery ? reinterpret_cast<World*>(object) : nullptr;
  MPI_Comm communicator = *static_cast<MPI_Comm*>(this->deviceState()->mpiCommunicator());
  std::uint64_t identity = 0;
  if (worldQuery)
    identity = world->distributedId();
  else
  {
    auto* frame = reinterpret_cast<Frame*>(object);
    if (!frame->prepareMPICommunicator())
      return 0;
    communicator = frame->mpiCommunicator();
    identity = frame->distributedId();
  }

  const bool boundsQuery =
    worldQuery && std::string_view(name) == "bounds" && type == ANARI_FLOAT32_BOX3;
  // Agree identity and which reductions are needed before property dispatch.
  // Names and output types may differ: an unavailable query still participates.
  const unsigned long long operation[] = { static_cast<unsigned long long>(objectType),
                                           identity,
                                           prepared ? 1ull : 0ull,
                                           boundsQuery ? 1ull : 0ull };
  unsigned long long low[4], high[4];
  MPI_Allreduce(operation, low, 4, MPI_UNSIGNED_LONG_LONG, MPI_MIN, communicator);
  MPI_Allreduce(operation, high, 4, MPI_UNSIGNED_LONG_LONG, MPI_MAX, communicator);
  if (low[0] != high[0] || low[1] != high[1] || low[2] == 0)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR,
                        "MPI property operation identity or preparation differs");
    return 0;
  }

  if (high[3] != 0)
  {
    double lower[3], upper[3], globalLower[3], globalUpper[3];
    std::fill(lower, lower + 3, std::numeric_limits<double>::infinity());
    std::fill(upper, upper + 3, -std::numeric_limits<double>::infinity());
    int valid = 1, allValid = 0;
    try
    {
      const auto bounds = world->bounds();
      if (bounds.IsNonEmpty())
      {
        const auto minimum = bounds.MinCorner();
        const auto maximum = bounds.MaxCorner();
        for (int axis = 0; axis < 3; ++axis)
        {
          lower[axis] = minimum[axis];
          upper[axis] = maximum[axis];
          valid = valid && std::isfinite(lower[axis]) && std::isfinite(upper[axis]);
        }
      }
    }
    catch (...)
    {
      valid = 0;
    }
    MPI_Allreduce(&valid, &allValid, 1, MPI_INT, MPI_MIN, communicator);
    if (!allValid)
    {
      this->reportMessage(ANARI_SEVERITY_ERROR, "MPI world bounds preparation failed");
      return 0;
    }
    MPI_Allreduce(lower, globalLower, 3, MPI_DOUBLE, MPI_MIN, communicator);
    MPI_Allreduce(upper, globalUpper, 3, MPI_DOUBLE, MPI_MAX, communicator);
    if (boundsQuery)
    {
      float output[6];
      for (int axis = 0; axis < 3; ++axis)
      {
        output[axis] = static_cast<float>(globalLower[axis]);
        output[axis + 3] = static_cast<float>(globalUpper[axis]);
      }
      if (!mem || size < sizeof(output))
        return 0;
      std::memcpy(mem, output, sizeof(output));
      return 1;
    }
  }
  if (!mem || size < anari::sizeOf(type))
    return 0;
  // Preparation and synchronization are complete; avoid Helium's second flush.
  return helium::BaseDevice::getProperty(object, name, type, mem, size, ANARI_NO_WAIT);
}
#endif

// Other ViskoresDevice definitions
// /////////////////////////////////////////////

ViskoresDevice::ViskoresDevice(ANARIStatusCallback cb, const void* ptr)
  : helium::BaseDevice(cb, ptr)
{
  m_state = std::make_unique<ViskoresDeviceGlobalState>(this_device());
  deviceCommitParameters();
}

ViskoresDevice::ViskoresDevice(ANARILibrary l)
  : helium::BaseDevice(l)
{
  m_state = std::make_unique<ViskoresDeviceGlobalState>(this_device());
  deviceCommitParameters();
}

ViskoresDevice::~ViskoresDevice()
{
  reportMessage(ANARI_SEVERITY_DEBUG, "destroying Viskores device (%p)", this);

  auto& state = *deviceState();
  state.commitBuffer.clear();
}

void ViskoresDevice::initDevice()
{
  if (m_initialized)
    return;

  reportMessage(ANARI_SEVERITY_DEBUG, "initializing Viskores device (%p)", this);

  m_initialized = true;
}

void ViskoresDevice::deviceCommitParameters()
{
  helium::BaseDevice::deviceCommitParameters();
}

int ViskoresDevice::deviceGetProperty(const char* name,
                                      ANARIDataType type,
                                      void* mem,
                                      uint64_t size,
                                      uint32_t mask)
{
  std::string_view prop = name;
  if (prop == "extension" && type == ANARI_STRING_LIST)
  {
    helium::writeToVoidP(mem, query_extensions());
    return 1;
  }
  else if (prop == "viskores" && type == ANARI_BOOL)
  {
    helium::writeToVoidP(mem, true);
    return 1;
  }
  else if (prop == "viskores.mpi" && type == ANARI_BOOL)
  {
#ifdef VISKORES_ENABLE_MPI
    helium::writeToVoidP(mem, true);
#else
    helium::writeToVoidP(mem, false);
#endif
    return 1;
  }
  else if ((prop == "version") && (type == ANARI_INT32))
  {
    viskores::Int32 version =
      (VISKORES_VERSION_MAJOR * 10000) + (VISKORES_VERSION_MINOR * 100) + VISKORES_VERSION_PATCH;
    helium::writeToVoidP(mem, version);
  }
  else if ((prop == "version.major") && (type == ANARI_INT32))
  {
    helium::writeToVoidP(mem, viskores::Int32(VISKORES_VERSION_MAJOR));
    return 1;
  }
  else if ((prop == "version.minor") && (type == ANARI_INT32))
  {
    helium::writeToVoidP(mem, viskores::Int32(VISKORES_VERSION_MINOR));
    return 1;
  }
  else if ((prop == "version.patch") && (type == ANARI_INT32))
  {
    helium::writeToVoidP(mem, viskores::Int32(VISKORES_VERSION_PATCH));
    return 1;
  }
  else if (prop == "version.name" && type == ANARI_STRING)
  {
    std::memset(mem, 0, size);
    std::memcpy(
      mem, VISKORES_VERSION_FULL, std::min(uint64_t(sizeof(VISKORES_VERSION_FULL)), size - 1));
    return 1;
  }

  return BaseDevice::deviceGetProperty(name, type, mem, size, mask);
}

ViskoresDeviceGlobalState* ViskoresDevice::deviceState() const
{
  return (ViskoresDeviceGlobalState*)helium::BaseDevice::m_state.get();
}

} // namespace viskores_device
