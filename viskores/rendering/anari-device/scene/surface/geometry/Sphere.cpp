//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Sphere.h"
#include "scene/Instance.h"
#include "scene/surface/material/sampler/Image2DSampler.h"

#include <viskores/BinaryOperators.h>
#include <viskores/cont/Algorithm.h>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/cont/ArrayHandleIndex.h>
#include <viskores/cont/Invoker.h>
#include <viskores/filter/MapFieldPermutation.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>
#include <viskores/rendering/raytracing/RayTracer.h>
#include <viskores/rendering/raytracing/SphereExtractor.h>
#include <viskores/rendering/raytracing/SphereIntersector.h>
#include <viskores/worklet/WorkletMapField.h>

#include <numeric>

namespace viskores_device
{

namespace
{

// The lower and upper corners of the box around one sphere.
struct SphereBoxCorners : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn center, FieldIn radius, FieldOut corners);

  template <typename CenterType>
  VISKORES_EXEC void operator()(const CenterType& center,
                                viskores::Float32 radius,
                                viskores::Vec<viskores::Vec3f_64, 2>& corners) const
  {
    const viskores::Float64 r = viskores::Abs(static_cast<viskores::Float64>(radius));
    corners[0] = viskores::Vec3f_64(center) - viskores::Vec3f_64(r);
    corners[1] = viskores::Vec3f_64(center) + viskores::Vec3f_64(r);
  }
};

// The bounds of spheres around the coordinates, with a radius per coordinate.
template <typename RadiusArrayType>
viskores::Bounds SphereBounds(const viskores::cont::CoordinateSystem& coords,
                              const RadiusArrayType& radii)
{
  viskores::cont::ArrayHandle<viskores::Vec<viskores::Vec3f_64, 2>> corners;
  viskores::cont::Invoker invoke;
  invoke(SphereBoxCorners{}, coords.GetDataAsMultiplexer(), radii, corners);

  // MinAndMax applies viskores::Min and viskores::Max, which work per component
  // on Vecs. (viskores::Minimum and viskores::Maximum compare Vecs with
  // operator<, which is lexicographic.)
  const viskores::Vec<viskores::Vec3f_64, 2> bounds = viskores::cont::Algorithm::Reduce(
    corners,
    viskores::make_Vec(viskores::Vec3f_64(viskores::Infinity64()),
                       viskores::Vec3f_64(viskores::NegativeInfinity64())),
    viskores::MinAndMax<viskores::Vec3f_64>{});
  return viskores::Bounds(bounds[0], bounds[1]);
}

} // namespace

Sphere::Sphere(ViskoresDeviceGlobalState* s)
  : Geometry(s)
  , m_index(this)
{
  this->m_vertexAttributes.setAttributes(
    this,
    { "position", "radius", "color", "attribute0", "attribute1", "attribute2", "attribute3" });
  this->m_vertexAttributes.setAnariAssociation("vertex");
  this->m_vertexAttributes.setViskoresAssociation(viskores::cont::Field::Association::Points);
}

void Sphere::commitParameters()
{
  this->Geometry::commitParameters();

  m_index = getParamObject<Array1D>("primitive.index");
  this->m_vertexAttributes.commitParameters();
}

void Sphere::finalize()
{
  this->Geometry::finalize();
  this->m_bounds = viskores::Bounds{};

  helium::ChangeObserverPtr<Array1D>& positionArray = this->m_vertexAttributes.getParam("position");
  if (!positionArray)
  {
    reportMessage(ANARI_SEVERITY_WARNING,
                  "missing required parameter 'vertex.position' on sphere geometry");
    return;
  }

  m_globalRadius = getParam<float>("radius", 0.01f);
  const auto numSpheres = m_index ? m_index->size() : positionArray->size();

  this->m_dataSet = viskores::cont::DataSet{};

  if (m_index)
  {
    this->SetupIndexBased();
  }
  else
  {
    this->m_vertexAttributes.setFields(this->m_dataSet);
  }
  this->m_dataSet.AddCoordinateSystem("position");
  // At this point, this->m_dataSet should have fields for all vertex arrays
  // passed through ANARI properties.

  if (this->m_dataSet.HasField("radius"))
  {
    this->m_radiusRange = this->m_dataSet.GetField("radius").GetRange().ReadPortal().Get(0);
    viskores::cont::ArrayHandle<viskores::Float32> radii;
    viskores::cont::ArrayCopyShallowIfPossible(this->m_dataSet.GetField("radius").GetData(), radii);
    this->m_bounds = SphereBounds(this->m_dataSet.GetCoordinateSystem(), radii);
  }
  else
  {
    this->m_bounds = SphereBounds(
      this->m_dataSet.GetCoordinateSystem(),
      viskores::cont::make_ArrayHandleConstant(
        this->m_globalRadius, this->m_dataSet.GetCoordinateSystem().GetNumberOfValues()));
  }

  auto connIdx = viskores::cont::make_ArrayHandleIndex(numSpheres);
  viskores::cont::ArrayHandle<viskores::Id> conn;
  viskores::cont::ArrayCopy(connIdx, conn);

  viskores::cont::CellSetSingleType<> cellSet;
  cellSet.Fill(static_cast<viskores::Id>(numSpheres), viskores::CELL_SHAPE_VERTEX, 1, conn);
  this->m_dataSet.SetCellSet(cellSet);
}

viskores::Bounds Sphere::bounds() const
{
  return this->m_bounds;
}

void Sphere::SetupIndexBased()
{
  viskores::cont::ArrayHandle<viskores::Id> indexArray;
  viskores::cont::ArrayHandle<viskores::Vec3f> vertices;

  auto viskoresArray = this->m_index->dataAsViskoresArray();
  viskores::cont::ArrayCopyShallowIfPossible(viskoresArray, indexArray);

  // KEN: Instead of permuting arrays, why not build a set of vertex cells and use
  // that to permute the values? The underlying raycaster already supports that.

  // Fill a temporary dataset with unpermuted arrays.
  viskores::cont::DataSet unpermutedData;
  this->m_vertexAttributes.setFields(unpermutedData);

  for (viskores::IdComponent fieldI = 0; fieldI < unpermutedData.GetNumberOfFields(); ++fieldI)
  {
    viskores::cont::Field unpermutedField = unpermutedData.GetField(fieldI);
    viskores::filter::MapFieldPermutation(unpermutedField, indexArray, this->m_dataSet);
  }
}

void Sphere::render(viskores::rendering::Canvas& canvas,
                    const viskores::rendering::Camera& camera,
                    const viskores::cont::Field& field,
                    const viskores::cont::ArrayHandle<viskores::Vec4f_32>& colorMap,
                    const viskores::IdComponent2& colorMapSize,
                    const viskores::cont::ArrayHandle<viskores::Range>& fieldRanges,
                    const Instance* instance,
                    const Image2DSampler* imageSampler) const
{
  viskores::rendering::raytracing::RayTracer tracer;
  viskores::rendering::raytracing::SphereExtractor sphereExtractor;

  const viskores::cont::DataSet& data = this->getDataSet();
  viskores::cont::CoordinateSystem coords = data.GetCoordinateSystem();

  viskores::Bounds shapeBounds;

  if (this->m_dataSet.HasField("radius"))
  {
    // This builds the radius array using an adjustment of the radius based on the desired
    // min and max radius. However, we want to take the radius at face value, so insert values
    // that compute back to the original value. This is silly, so we should implement a simple
    // version that just takes the array.
    sphereExtractor.ExtractCoordinates(coords,
                                       this->m_dataSet.GetField("radius"),
                                       static_cast<viskores::Float32>(this->m_radiusRange.Min),
                                       static_cast<viskores::Float32>(this->m_radiusRange.Max));
  }
  else
  {
    sphereExtractor.ExtractCoordinates(coords, this->m_globalRadius);
  }

  if (sphereExtractor.GetNumberOfSpheres() > 0)
  {
    auto sphereIntersector = std::make_shared<viskores::rendering::raytracing::SphereIntersector>();
    sphereIntersector->SetData(coords, sphereExtractor.GetPointIds(), sphereExtractor.GetRadii());
    tracer.AddShapeIntersector(sphereIntersector);
    shapeBounds.Include(sphereIntersector->GetShapeBounds());
  }

  //
  // Create rays
  //
  viskores::Int32 width = (viskores::Int32)canvas.GetWidth();
  viskores::Int32 height = (viskores::Int32)canvas.GetHeight();

  viskores::rendering::raytracing::Camera rayCamera = camera.CreateRaytracingCamera(width, height);

  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  viskores::rendering::CanvasRayTracer* canvasRT =
    dynamic_cast<viskores::rendering::CanvasRayTracer*>(&canvas);
  VISKORES_ASSERT(canvasRT != nullptr);

  rayCamera.CreateRays(rays, instance ? instance->transformBounds(shapeBounds) : shapeBounds);
  rays.Buffers.at(0).InitConst(0.f);
  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(
    rays, camera.CreateRaytracingCamera(width, height), canvasRT->GetDepthBuffer());
  if (instance)
    instance->toObjectSpace(rays);

  tracer.SetField(field, fieldRanges);
  tracer.GetCamera() = rayCamera;
  if (imageSampler)
  {
    // Preserve the tracer's lighting while sampling the image at the hit UV below.
    viskores::cont::ArrayHandle<viskores::Vec4f_32> white;
    white.AllocateAndFill(1, viskores::Vec4f_32(1.f));
    tracer.SetColorMap(white);
  }
  else
    tracer.SetColorMap(colorMap, colorMapSize);
  if (instance && !instance->xfmIsIdentity())
    tracer.Render(rays, rayCamera.GetPosition(), instance->matrix());
  else
    tracer.Render(rays, rayCamera.GetPosition());
  if (instance)
    instance->toWorldSpace(rays);

  if (imageSampler)
    imageSampler->shade(rays, colorMap, colorMapSize);

  canvasRT->WriteToCanvas(rays, rays.Buffers.at(0).Buffer, camera);
}

} // namespace viskores_device
