//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "TransferFunction1D.h"
#include "array/ArrayConversion.h"
#include "scene/Instance.h"
// Viskores
#include <limits>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayExtractComponent.h>
#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/cont/ArrayHandlePermutation.h>
#include <viskores/cont/ArrayHandleStride.h>
#include <viskores/cont/ArrayHandleUniformPointCoordinates.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/ConnectivityTracer.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>
#include <viskores/rendering/raytracing/VolumeRendererStructured.h>
#include <viskores/worklet/WorkletMapField.h>

namespace
{

struct ScatterWorldRays : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldIn, FieldIn, WholeArrayInOut, WholeArrayInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);
  template <typename Portal>
  VISKORES_EXEC void operator()(viskores::Id pixel,
                                const viskores::Vec3f_64& origin,
                                const viskores::Vec3f_64& direction,
                                const Portal& origins,
                                const Portal& directions) const
  {
    origins.Set(pixel, origin);
    directions.Set(pixel, direction);
  }
};

// Keep boundary ownership in world coordinates without extending the tracer API.
struct TransformVolumePoints : viskores::worklet::WorkletMapField
{
  viskores::Matrix<viskores::Float64, 4, 4> Transform;
  explicit TransformVolumePoints(const viskores::Matrix<viskores::Float64, 4, 4>& transform)
    : Transform(transform)
  {
  }
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(_1, _2);
  template <typename T>
  VISKORES_EXEC void operator()(const viskores::Vec<T, 3>& point, viskores::Vec3f_64& output) const
  {
    const auto world = viskores::MatrixMultiply(
      this->Transform, viskores::Vec4f_64(point[0], point[1], point[2], 1.));
    output = { world[0], world[1], world[2] };
  }
};

struct WorldIntervalDepth : viskores::worklet::WorkletMapField
{
  viskores::Vec3f_64 Camera;
  explicit WorldIntervalDepth(const viskores::Vec3f_32& camera)
    : Camera(camera)
  {
  }
  using ControlSignature =
    void(FieldIn, FieldIn, FieldIn, WholeArrayIn, WholeArrayIn, FieldOut, FieldOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7);
  template <typename Portal>
  VISKORES_EXEC void operator()(viskores::Id pixel,
                                double entry,
                                double exit,
                                const Portal& origins,
                                const Portal& directions,
                                float& outputEntry,
                                float& outputExit) const
  {
    outputEntry = outputExit = viskores::Infinity32();
    if (!viskores::IsFinite(entry) || !viskores::IsFinite(exit) || entry < 0. || exit < entry)
      return;
    const auto offset = origins.Get(pixel) - Camera, direction = directions.Get(pixel);
    outputEntry = static_cast<float>(viskores::Magnitude(offset + entry * direction));
    outputExit = static_cast<float>(viskores::Magnitude(offset + exit * direction));
  }
};

struct WriteVolumeEntryDepth : viskores::worklet::WorkletMapField
{
  viskores::Vec3f_32 CameraPosition;

  VISKORES_CONT
  explicit WriteVolumeEntryDepth(const viskores::Vec3f_32& position)
    : CameraPosition(position)
  {
  }

  using ControlSignature = void(FieldIn, FieldIn, FieldIn, FieldIn, FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);

  VISKORES_EXEC void operator()(const viskores::Vec3f_32& origin,
                                const viskores::Vec3f_32& direction,
                                viskores::Float32 entry,
                                viskores::Float32 exit,
                                viskores::Float32& depth) const
  {
    // CalcRayStart sets entry to -1 for a miss. Its interval already respects
    // the camera clipping planes and the nearest opaque surface.
    if (!viskores::IsFinite(entry) || entry < 0.f || !(exit >= entry))
      return;
    const auto distance = viskores::Magnitude(origin + entry * direction - this->CameraPosition);
    if (viskores::IsFinite(distance))
      depth = viskores::Min(depth, distance);
  }
};

template <typename Tracer>
class ANARIVolumeTracer : public Tracer
{
public:
  ANARIVolumeTracer(const viskores::cont::ArrayHandle<viskores::Vec4f_32>& colors,
                    const viskores::cont::ArrayHandle<viskores::Float32>& opacities,
                    float sampleDistance,
                    float unitDistance)
  {
    this->SetColorMap(colors);
    this->TransferOpacity = opacities;
    this->SampleToUnitDistance = sampleDistance / unitDistance;
  }
};

} // namespace

namespace viskores_device
{

TransferFunction1D::TransferFunction1D(ViskoresDeviceGlobalState* d)
  : Volume(d)
  , m_spatialField(this)
  , m_colorArray(this)
  , m_opacityArray(this)
{
}

void TransferFunction1D::commitParameters()
{
  this->Volume::commitParameters();

  this->m_spatialField = getParamObject<SpatialField>("value");

  this->m_unitDistance = getParam("unitDistance", 1.0f);
  this->m_sampleDistanceOverride = getParam("viskores.sampleDistance", 0.f);

  this->m_colorArray = this->getParamObject<Array1D>("color");
  this->m_color = { 1, 1, 1, 1 };
  this->getParam("color", ANARI_FLOAT32_VEC4, &this->m_color);
  this->getParam("color", ANARI_FLOAT32_VEC3, &this->m_color);

  this->m_opacityArray = this->getParamObject<Array1D>("opacity");
  this->m_alpha = 1.0f;
  this->getParam("opacity", ANARI_FLOAT32, &this->m_alpha);

  box1 range = { 0, 1 };
  this->getParam("valueRange", ANARI_FLOAT32_BOX1, &range);
  this->m_valueRange = { range.lower, range.upper };
}

void TransferFunction1D::finalize()
{
  Volume::finalize();

  if (!this->m_spatialField || !this->m_spatialField->isValid())
  {
    reportMessage(ANARI_SEVERITY_WARNING, "'transferFunction1D' volume missing 'value' parameter");
    return;
  }

  // Determine sample distance (which also affects colors).
  viskores::cont::DataSet dataSet = this->m_spatialField->getDataSet();
  viskores::Bounds bounds = dataSet.GetCoordinateSystem().GetBounds();
  viskores::Float32 diagonalLength = bounds.IsNonEmpty()
    ? static_cast<viskores::Float32>(viskores::Magnitude(bounds.MaxCorner() - bounds.MinCorner()))
    : 1.f;
  constexpr viskores::IdComponent numberOfSamples = 200;
  this->m_sampleDistance = this->m_sampleDistanceOverride > 0.f
    ? this->m_sampleDistanceOverride
    : static_cast<viskores::Float32>(diagonalLength / numberOfSamples);
  if (this->m_unitDistance <= 0.f)
  {
    this->reportMessage(ANARI_SEVERITY_WARNING,
                        "'unitDistance' must be positive; using a small positive value");
    this->m_unitDistance = 1e-6f;
  }

  if (this->m_colorArray)
  {
    // Convert to Viskores colors
    this->m_colorMap = ANARIColorsToViskoresColors(*this->m_colorArray);
  }
  else
  {
    this->m_colorMap.AllocateAndFill(1, this->m_color);
  }

  if (this->m_opacityArray)
  {
    this->m_opacityArray->dataAsViskoresArray().AsArrayHandle(this->m_opacityMap);
  }
  else
  {
    this->m_opacityMap = viskores::cont::make_ArrayHandle({ this->m_alpha });
  }
  // An empty ANARI table must not be treated as a legacy color map.
  if (this->m_colorMap.GetNumberOfValues() == 0)
    this->m_colorMap = viskores::cont::make_ArrayHandle({ this->m_color });
  if (this->m_opacityMap.GetNumberOfValues() == 0)
    this->m_opacityMap = viskores::cont::make_ArrayHandle({ this->m_alpha });
}

void TransferFunction1D::render(viskores::rendering::Canvas& canvas,
                                const viskores::rendering::Camera& camera,
                                const Instance* instance) const
{
  this->renderImpl(canvas, camera, instance, this->m_sampleDistance, nullptr);
}

void TransferFunction1D::renderSegment(viskores::rendering::Canvas& canvas,
                                       const viskores::rendering::Camera& camera,
                                       const Instance* instance,
                                       float sampleDistance,
                                       viskores::cont::ArrayHandle<float>& exits) const
{
  this->renderImpl(canvas, camera, instance, sampleDistance, &exits);
}

void TransferFunction1D::renderImpl(viskores::rendering::Canvas& canvas,
                                    const viskores::rendering::Camera& camera,
                                    const Instance* instance,
                                    float sampleDistance,
                                    viskores::cont::ArrayHandle<float>* exits) const
{
  viskores::cont::DataSet dataSet = this->m_spatialField->getDataSet();
  const viskores::cont::Field& field = dataSet.GetField("data");
  viskores::cont::CoordinateSystem coords = dataSet.GetCoordinateSystem();

  viskores::cont::CellSetStructured<3> cellSet;
  try
  {
    dataSet.GetCellSet().AsCellSet(cellSet);
  }
  catch (viskores::cont::ErrorBadType)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR,
                        "Transfer function 1D volume has bad cell set type from spatial field");
    return;
  }

  viskores::rendering::CanvasRayTracer* canvasRT =
    dynamic_cast<viskores::rendering::CanvasRayTracer*>(&canvas);
  if (canvasRT == nullptr)
  {
    this->reportMessage(ANARI_SEVERITY_ERROR, "Bad canvas detected for TransferFunction1D.");
    return;
  }

  ANARIVolumeTracer<viskores::rendering::raytracing::VolumeRendererStructured> tracer(
    this->m_colorMap, this->m_opacityMap, sampleDistance, this->m_unitDistance);

  viskores::Int32 width = (viskores::Int32)canvas.GetWidth();
  viskores::Int32 height = (viskores::Int32)canvas.GetHeight();
  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(width, height);

  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  rayCamera.CreateRays(
    rays, instance ? instance->transformBounds(coords.GetBounds()) : coords.GetBounds());
  rays.Buffers.at(0).InitConst(0.f);
  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(
    rays, camera.CreateRaytracingCamera(width, height), canvasRT->GetDepthBuffer());
  // Unnormalized local directions retain world-space ray parameters, so
  // sampleDistance and unitDistance stay in world units even under scaling.
  if (instance)
    instance->toObjectSpace(rays, false);

  tracer.SetSampleDistance(sampleDistance);
  tracer.SetUseRayAlignedSampling(exits != nullptr);

  tracer.SetData(coords, field, cellSet, this->m_valueRange);

  tracer.Render(rays);
  if (instance)
    instance->toWorldSpace(rays, false);

  canvasRT->WriteToCanvas(rays, rays.Buffers.at(0).Buffer, camera, false);

  if (exits)
  {
    exits->AllocateAndFill(canvasRT->GetDistancesToCamera().GetNumberOfValues(),
                           viskores::Infinity32());
    auto output = viskores::cont::make_ArrayHandlePermutation(rays.PixelIdx, *exits);
    viskores::cont::Invoker write;
    write(WriteVolumeEntryDepth(camera.GetPosition()),
          rays.Origin,
          rays.Dir,
          rays.MaxDistance,
          rays.MaxDistance,
          output);
  }

  // ANARI observes the nearest surface/volume entry in camera-distance units,
  // independently of transfer-function opacity. Do not change the opaque
  // projected depth buffer: a translucent volume must not clip later volumes.
  auto depths =
    viskores::cont::make_ArrayHandlePermutation(rays.PixelIdx, canvasRT->GetDistancesToCamera());
  viskores::cont::Invoker invoke;
  invoke(WriteVolumeEntryDepth(camera.GetPosition()),
         rays.Origin,
         rays.Dir,
         rays.MinDistance,
         rays.MaxDistance,
         depths);
}

bool TransferFunction1D::isStructured() const
{
  const auto data = this->m_spatialField->getDataSet();
  // Rectilinear fields use owned native-hex intervals, including ghost holes.
  return data.GetCellSet().IsType<viskores::cont::CellSetStructured<3>>() &&
    data.GetCoordinateSystem()
      .GetData()
      .IsType<viskores::cont::ArrayHandleUniformPointCoordinates>();
}

std::vector<viskores::rendering::raytracing::PartialComposite<float>>
TransferFunction1D::renderUnstructuredSegments(viskores::rendering::CanvasRayTracer& canvas,
                                               const viskores::rendering::Camera& camera,
                                               const Instance* instance,
                                               float sampleDistance,
                                               const viskores::cont::DataSet* prepared) const
{
  const auto data = prepared ? *prepared : this->m_spatialField->getDataSet();
  if (data.GetNumberOfCells() == 0)
    return {};
  auto coords = data.GetCoordinateSystem();
  const auto bounds = instance ? instance->transformBounds(coords.GetBounds()) : coords.GetBounds();
  const auto pixels = static_cast<viskores::Id>(canvas.GetWidth()) * canvas.GetHeight();
  auto rayCamera = camera.CreateRaytracingCamera(canvas.GetWidth(), canvas.GetHeight());
  viskores::rendering::raytracing::Ray<viskores::Float32> cameraRays;
  rayCamera.CreateRays(cameraRays, bounds);
  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(
    cameraRays, rayCamera, canvas.GetDepthBuffer());
  // Preserve the existing camera/opaque-clip rays, but discover and classify
  // unstructured face events in double precision before converting ANARI output.
  viskores::rendering::raytracing::Ray<viskores::Float64> rays;
  if (cameraRays.NumRays > std::numeric_limits<viskores::Int32>::max())
    throw viskores::cont::ErrorBadValue("Unstructured ray count exceeds the tracer limit");
  viskores::rendering::raytracing::RayOperations::Resize(
    rays, static_cast<viskores::Int32>(cameraRays.NumRays));
  viskores::cont::ArrayCopy(cameraRays.Origin, rays.Origin);
  viskores::cont::ArrayCopy(cameraRays.Dir, rays.Dir);
  viskores::cont::ArrayCopy(cameraRays.MinDistance, rays.MinDistance);
  viskores::cont::ArrayCopy(cameraRays.MaxDistance, rays.MaxDistance);
  viskores::cont::ArrayCopy(cameraRays.PixelIdx, rays.PixelIdx);
  rays.Buffers.at(0).InitConst(0.);
  // Keep world-space rays indexed by output pixel while the tracer compacts
  // its own ray arrays across disconnected mesh components.
  viskores::cont::ArrayHandle<viskores::Vec3f_64> origins, directions;
  origins.Allocate(pixels);
  directions.Allocate(pixels);
  viskores::cont::Invoker invoke;
  invoke(ScatterWorldRays{}, rays.PixelIdx, rays.Origin, rays.Dir, origins, directions);
  ANARIVolumeTracer<viskores::rendering::raytracing::ConnectivityTracer> tracer(
    this->m_colorMap, this->m_opacityMap, sampleDistance, this->m_unitDistance);
  const viskores::cont::Field ghosts(
    "ghosts",
    viskores::cont::Field::Association::Cells,
    viskores::cont::make_ArrayHandleConstant(viskores::UInt8(0), data.GetNumberOfCells()));
  if (instance)
  {
    viskores::Matrix<viskores::Float64, 4, 4> transform;
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
        transform(r, c) = instance->matrix()(r, c);
    viskores::cont::ArrayHandle<viskores::Vec3f_64> worldPoints;
    invoke(TransformVolumePoints(transform), coords, worldPoints);
    coords = viskores::cont::CoordinateSystem("world", worldPoints);
  }
  tracer.SetVolumeData(
    data.GetField("data"), this->m_valueRange, data.GetCellSet(), coords, ghosts);
  tracer.SetSampleDistance(sampleDistance);
  tracer.SetUseRayAlignedSampling(true);
  tracer.ResetTimers();
  const auto traced = tracer.PartialTrace(rays);
  std::vector<viskores::rendering::raytracing::PartialComposite<float>> partials;
  for (const auto& input : traced)
  {
    viskores::rendering::raytracing::PartialComposite<float> output;
    output.PixelIds = input.PixelIds;
    output.Buffer =
      viskores::rendering::raytracing::ChannelBuffer<float>(4, input.Buffer.GetSize());
    viskores::cont::ArrayCopy(input.Buffer.Buffer, output.Buffer.Buffer);
    invoke(WorldIntervalDepth(camera.GetPosition()),
           input.PixelIds,
           input.EntryDistances,
           input.Distances,
           origins,
           directions,
           output.EntryDistances,
           output.Distances);
    partials.push_back(output);
  }
  return partials;
}

const SpatialField* TransferFunction1D::spatialField() const
{
  return this->m_spatialField.get();
}

viskores::Bounds TransferFunction1D::bounds() const
{
  return isValid() ? this->m_spatialField->getDataSet().GetCoordinateSystem().GetBounds()
                   : viskores::Bounds();
}

bool TransferFunction1D::isValid() const
{
  return this->amrValid() && this->m_spatialField && this->m_spatialField->isValid();
}

} // namespace viskores_device
