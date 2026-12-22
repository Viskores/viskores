//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Triangle.h"
#include "scene/Instance.h"
#include "scene/surface/material/sampler/Image2DSampler.h"
// Viskores
#include <viskores/CellShape.h>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleCompositeVector.h>
#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/cont/ArrayHandleGroupVec.h>
#include <viskores/cont/ArrayHandleRuntimeVec.h>
#include <viskores/cont/CellSetSingleType.h>
#include <viskores/cont/Invoker.h>
#include <viskores/cont/UnknownArrayHandle.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/raytracing/RayOperations.h>
#include <viskores/rendering/raytracing/RayTracer.h>
#include <viskores/rendering/raytracing/TriangleExtractor.h>
#include <viskores/rendering/raytracing/TriangleIntersector.h>
// std
#include <array>
#include <numeric>

namespace viskores_device
{

namespace
{
struct ShadeAttributeColors : viskores::worklet::WorkletMapField
{
  bool PointColors;

  VISKORES_CONT
  explicit ShadeAttributeColors(bool pointColors)
    : PointColors(pointColors)
  {
  }

  using ControlSignature = void(FieldIn, FieldIn, FieldIn, WholeArrayIn, WholeArrayIn, FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6);

  template <typename TrianglePortal, typename ColorPortal>
  VISKORES_EXEC void operator()(viskores::Id hit,
                                viskores::Float32 u,
                                viskores::Float32 v,
                                const TrianglePortal& triangles,
                                const ColorPortal& colors,
                                viskores::Vec4f_32& shaded) const
  {
    if (hit < 0)
      return;
    const auto triangle = triangles.Get(hit);
    const auto color = this->PointColors ? colors.Get(triangle[1]) * (1.f - u - v) +
        colors.Get(triangle[2]) * u + colors.Get(triangle[3]) * v
                                         : colors.Get(triangle[0]);
    for (int c = 0; c < 3; ++c)
      shaded[c] *= viskores::Clamp(color[c], 0.f, 1.f);
    shaded[3] = 1.f;
  }
};
}

Triangle::Triangle(ViskoresDeviceGlobalState* s)
  : Geometry(s)
  , m_index(this)
  , m_vertexColor(this)
{
  this->m_vertexAttributes.setAttributes(this,
                                         { "position",
                                           "normal",
                                           "tangent",
                                           "color",
                                           "attribute0",
                                           "attribute1",
                                           "attribute2",
                                           "attribute3" });
  this->m_vertexAttributes.setAnariAssociation("vertex");
  this->m_vertexAttributes.setViskoresAssociation(viskores::cont::Field::Association::Points);

  this->m_faceVaryingAttributes.setAttributes(
    this, { "normal", "tangent", "color", "attribute0", "attribute1", "attribute2", "attribute3" });
  this->m_faceVaryingAttributes.setAnariAssociation("faceVarying");
  this->m_faceVaryingAttributes.setViskoresAssociation(viskores::cont::Field::Association::Cells);
}

void Triangle::commitParameters()
{
  this->Geometry::commitParameters();

  // Stashing these in a ChangeObserverPtr means that commit will be
  // called again if the array contents change.
  this->m_index = getParamObject<Array1D>("primitive.index");
  this->m_vertexAttributes.commitParameters();
  this->m_faceVaryingAttributes.commitParameters();

  box1 range = { 0, 1 };
  this->getParam("valueRange", ANARI_FLOAT32_BOX1, &range);
  this->m_colorTable.RescaleToRange({ range.lower, range.upper });
}

void Triangle::finalize()
{
  helium::ChangeObserverPtr<Array1D>& positionArray = this->m_vertexAttributes.getParam("position");
  if (!positionArray)
  {
    reportMessage(ANARI_SEVERITY_WARNING,
                  "'triangle' geometry missing 'vertex.position' parameter");
    return;
  }

  if (!this->m_index)
  {
    reportMessage(ANARI_SEVERITY_INFO, "generating 'triangle' index array");

    Array1DMemoryDescriptor md;
    md.appMemory = nullptr;
    md.deleter = nullptr;
    md.deleterPtr = nullptr;
    md.elementType = ANARI_UINT32_VEC3;
    md.numItems = positionArray->totalSize() / 3;

    this->m_index = new Array1D(this->deviceState(), md);
    this->m_index->refDec(helium::RefType::PUBLIC); // no public references

    auto* begin = (uint32_t*)this->m_index->map();
    auto* end = begin + this->m_index->totalSize() * 3;
    std::iota(begin, end, 0);
  }

  // Reset data
  this->m_dataSet = viskores::cont::DataSet{};

  // Get the connection array.
  // Note that ANARI provides the connection array as a series of triples
  // whereas Viskores wants a flat array of indices. The easiest way to do the
  // conversion (while sharing pointers) is to use ArrayHandleRuntimeVec.
  viskores::cont::ArrayHandleRuntimeVec<viskores::Id> connectionArray(3);
  viskores::cont::ArrayCopyShallowIfPossible(this->m_index->dataAsViskoresArray(), connectionArray);

  viskores::cont::CellSetSingleType<> cellSet;
  cellSet.Fill(static_cast<viskores::Id>(positionArray->size()),
               viskores::CELL_SHAPE_TRIANGLE,
               3,
               connectionArray.GetComponentsArray());
  this->m_dataSet.SetCellSet(cellSet);

  this->Geometry::finalize();
  this->m_vertexAttributes.setFields(this->m_dataSet);
  this->m_faceVaryingAttributes.setFields(this->m_dataSet);

  // We have already checked that the position array exists.
  this->m_dataSet.AddCoordinateSystem("position");
}

void Triangle::render(viskores::rendering::Canvas& canvas,
                      const viskores::rendering::Camera& camera,
                      const viskores::cont::Field& field,
                      const viskores::cont::ArrayHandle<viskores::Vec4f_32>& colorMap,
                      const viskores::IdComponent2& colorMapSize,
                      const viskores::cont::ArrayHandle<viskores::Range>& fieldRanges,
                      const Instance* instance,
                      const Image2DSampler* imageSampler) const
{
  viskores::rendering::raytracing::RayTracer tracer;
  viskores::rendering::raytracing::TriangleExtractor triExtractor;

  const viskores::cont::DataSet& data = this->getDataSet();
  viskores::cont::CoordinateSystem coords = data.GetCoordinateSystem();

  viskores::Bounds shapeBounds;

  triExtractor.ExtractCells(data.GetCellSet());

  if (triExtractor.GetNumberOfTriangles() > 0)
  {
    auto triIntersector = std::make_shared<viskores::rendering::raytracing::TriangleIntersector>();
    triIntersector->SetData(coords, triExtractor.GetTriangles());
    tracer.AddShapeIntersector(triIntersector);
    shapeBounds.Include(triIntersector->GetShapeBounds());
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
  tracer.GetCamera() = rayCamera;
  rays.Buffers.at(0).InitConst(0.f);
  viskores::rendering::raytracing::RayOperations::MapCanvasToRays(
    rays, camera.CreateRaytracingCamera(width, height), canvasRT->GetDepthBuffer());
  if (instance)
    instance->toObjectSpace(rays);

  const bool directColors = field.GetData().GetNumberOfComponentsFlat() >= 3;
  if (directColors)
  {
    const viskores::cont::Field whiteField(
      "opaqueColor",
      viskores::cont::Field::Association::Points,
      viskores::cont::make_ArrayHandleConstant(0.f, data.GetNumberOfPoints()));
    tracer.SetField(whiteField, fieldRanges);
  }
  else
    tracer.SetField(field, fieldRanges);

  if (imageSampler)
  {
    // Preserve the tracer's lighting while sampling the image at the hit UV below.
    viskores::cont::ArrayHandle<viskores::Vec4f_32> white;
    white.AllocateAndFill(1, viskores::Vec4f_32(1.f));
    tracer.SetColorMap(white);
  }
  else
    tracer.SetColorMap(colorMap, colorMapSize);
  tracer.SetShadingOn(true);
  if (instance && !instance->xfmIsIdentity())
    tracer.Render(rays, rayCamera.GetPosition(), instance->matrix());
  else
    tracer.Render(rays, rayCamera.GetPosition());
  if (instance)
    instance->toWorldSpace(rays);

  if (directColors)
  {
    const auto& array = field.GetData();
    const auto colors =
      viskores::cont::make_ArrayHandleCompositeVector(array.ExtractComponent<viskores::Float32>(0),
                                                      array.ExtractComponent<viskores::Float32>(1),
                                                      array.ExtractComponent<viskores::Float32>(2));
    auto shaded = viskores::cont::make_ArrayHandleGroupVec<4>(rays.Buffers.at(0).Buffer);
    viskores::cont::Invoker invoke;
    invoke(ShadeAttributeColors(field.IsPointField()),
           rays.HitIdx,
           rays.U,
           rays.V,
           triExtractor.GetTriangles(),
           colors,
           shaded);
  }

  if (imageSampler)
    imageSampler->shade(rays, colorMap, colorMapSize);

  canvasRT->WriteToCanvas(rays, rays.Buffers.at(0).Buffer, camera);
}

bool Triangle::isValid() const
{
  return this->m_vertexAttributes.getParam("position");
}

} // namespace viskores_device
