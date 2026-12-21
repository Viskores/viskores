//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/rendering/CanvasRayTracer.h>

#include <viskores/cont/Invoker.h>
#include <viskores/cont/TryExecute.h>
#include <viskores/rendering/Canvas.h>
#include <viskores/rendering/Color.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/worklet/DispatcherMapField.h>
#include <viskores/worklet/WorkletMapField.h>

namespace viskores
{
namespace rendering
{
namespace internal
{

struct ClearDistancesToCamera : public viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldOut);
  using ExecutionSignature = void(_1);

  VISKORES_CONT
  ClearDistancesToCamera() {}

  VISKORES_EXEC
  void operator()(viskores::Float32& distance) const { distance = viskores::Infinity32(); }
}; // struct ClearDistancesToCamera

class SurfaceConverter : public viskores::worklet::WorkletMapField
{
  viskores::Matrix<viskores::Float32, 4, 4> ViewProjMat;
  bool WriteDepth;
  viskores::Vec3f_32 CameraPosition;

public:
  VISKORES_CONT
  SurfaceConverter(const viskores::Matrix<viskores::Float32, 4, 4> viewProjMat,
                   bool writeDepth,
                   const viskores::Vec3f_32& cameraPosition)
    : ViewProjMat(viewProjMat)
    , WriteDepth(writeDepth)
    , CameraPosition(cameraPosition)
  {
  }

  using ControlSignature = void(FieldIn,
                                WholeArrayInOut,
                                FieldIn,
                                FieldIn,
                                FieldIn,
                                WholeArrayInOut,
                                WholeArrayInOut,
                                WholeArrayInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, WorkIndex);
  template <typename Precision,
            typename ColorPortalType,
            typename DepthBufferPortalType,
            typename ColorBufferPortalType>
  VISKORES_EXEC void operator()(const viskores::Id& pixelIndex,
                                ColorPortalType& colorBufferIn,
                                const Precision& inDepth,
                                const viskores::Vec<Precision, 3>& origin,
                                const viskores::Vec<Precision, 3>& dir,
                                DepthBufferPortalType& depthBuffer,
                                DepthBufferPortalType& distancesToCamera,
                                ColorBufferPortalType& colorBuffer,
                                const viskores::Id& index) const
  {
    viskores::Float32 depth = viskores::NegativeInfinity32();
    viskores::Float32 distanceToCamera = viskores::Infinity32();

    // Misses can retain a finite ray limit. A transparent contribution must
    // not replace an existing hit or turn an untouched pixel into a hit.
    bool hasProjectedDepth = viskores::IsFinite(inDepth) && inDepth >= Precision{ 0 } &&
      colorBufferIn.Get(index * 4 + 3) > Precision{ 0 };
    if (hasProjectedDepth)
    {
      viskores::Vec<Precision, 3> intersection = origin + inDepth * dir;
      distanceToCamera = static_cast<viskores::Float32>(
        viskores::Magnitude(intersection - viskores::Vec<Precision, 3>(this->CameraPosition)));

      viskores::Vec4f_32 point;
      point[0] = static_cast<viskores::Float32>(intersection[0]);
      point[1] = static_cast<viskores::Float32>(intersection[1]);
      point[2] = static_cast<viskores::Float32>(intersection[2]);
      point[3] = 1.f;

      viskores::Vec4f_32 newpoint;
      newpoint = viskores::MatrixMultiply(this->ViewProjMat, point);
      if (newpoint[3] > 0)
      {
        depth = 0.5f * (newpoint[2] / newpoint[3]) + 0.5f;
      }
      else
      {
        hasProjectedDepth = false;
      }
      hasProjectedDepth =
        hasProjectedDepth && viskores::IsFinite(depth) && viskores::IsFinite(distanceToCamera);
    }

    viskores::Vec4f_32 color;
    color[0] = static_cast<viskores::Float32>(colorBufferIn.Get(index * 4 + 0));
    color[1] = static_cast<viskores::Float32>(colorBufferIn.Get(index * 4 + 1));
    color[2] = static_cast<viskores::Float32>(colorBufferIn.Get(index * 4 + 2));
    color[3] = static_cast<viskores::Float32>(colorBufferIn.Get(index * 4 + 3));
    // blend the mapped color with existing canvas color
    viskores::Vec4f_32 bufferColor = colorBuffer.Get(pixelIndex);
    viskores::Float32 currentDepth = depthBuffer.Get(pixelIndex);

    // if transparency exists, all alphas have been pre-multiplied
    viskores::Float32 alpha = (1.f - color[3]);
    color[0] = color[0] + bufferColor[0] * alpha;
    color[1] = color[1] + bufferColor[1] * alpha;
    color[2] = color[2] + bufferColor[2] * alpha;
    color[3] = color[3] + bufferColor[3] * alpha;

    // clamp
    for (viskores::Int32 i = 0; i < 4; ++i)
    {
      color[i] = viskores::Min(1.f, viskores::Max(color[i], 0.f));
    }

    // The existing depth should already been feed into the ray mapper
    // so no color contribution will exist past the existing depth.
    if (this->WriteDepth && hasProjectedDepth)
    {
      if (depth <= currentDepth)
      {
        depthBuffer.Set(pixelIndex, depth);
      }

      if (distanceToCamera <= distancesToCamera.Get(pixelIndex))
      {
        distancesToCamera.Set(pixelIndex, distanceToCamera);
      }
    }

    colorBuffer.Set(pixelIndex, color);
  }
}; //class SurfaceConverter

template <typename Precision>
VISKORES_CONT void WriteToCanvas(const viskores::rendering::raytracing::Ray<Precision>& rays,
                                 const viskores::cont::ArrayHandle<Precision>& colors,
                                 const viskores::rendering::Camera& camera,
                                 bool writeDepth,
                                 viskores::rendering::CanvasRayTracer* canvas)
{
  viskores::Matrix<viskores::Float32, 4, 4> viewProjMat =
    viskores::MatrixMultiply(camera.CreateProjectionMatrix(canvas->GetWidth(), canvas->GetHeight()),
                             camera.CreateViewMatrix());

  viskores::cont::Invoker invoke;
  invoke(SurfaceConverter(viewProjMat, writeDepth, camera.GetPosition()),
         rays.PixelIdx,
         colors,
         rays.Distance,
         rays.Origin,
         rays.Dir,
         canvas->GetDepthBuffer(),
         canvas->GetDistancesToCamera(),
         canvas->GetColorBuffer());

  //Force the transfer so the vectors contain data from device
  canvas->GetColorBuffer().WritePortal().Get(0);
  canvas->GetDepthBuffer().WritePortal().Get(0);
  canvas->GetDistancesToCamera().WritePortal().Get(0);
}

} // namespace internal

CanvasRayTracer::CanvasRayTracer(viskores::Id width, viskores::Id height)
  : Canvas(width, height)
{
  this->ResizeBuffers(width, height);
}

CanvasRayTracer::~CanvasRayTracer() {}

void CanvasRayTracer::Clear()
{
  this->Canvas::Clear();

  internal::ClearDistancesToCamera worklet;
  viskores::worklet::DispatcherMapField<internal::ClearDistancesToCamera> dispatcher(worklet);
  dispatcher.Invoke(this->GetDistancesToCamera());
}

void CanvasRayTracer::WriteToCanvas(
  const viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
  const viskores::cont::ArrayHandle<viskores::Float32>& colors,
  const viskores::rendering::Camera& camera,
  bool writeDepth)
{
  internal::WriteToCanvas(rays, colors, camera, writeDepth, this);
}

void CanvasRayTracer::WriteToCanvas(
  const viskores::rendering::raytracing::Ray<viskores::Float64>& rays,
  const viskores::cont::ArrayHandle<viskores::Float64>& colors,
  const viskores::rendering::Camera& camera,
  bool writeDepth)
{
  internal::WriteToCanvas(rays, colors, camera, writeDepth, this);
}

viskores::rendering::Canvas* CanvasRayTracer::NewCopy() const
{
  return new viskores::rendering::CanvasRayTracer(*this);
}

const Canvas::DepthBufferType& CanvasRayTracer::GetDistancesToCamera() const
{
  return this->DistancesToCamera;
}

Canvas::DepthBufferType& CanvasRayTracer::GetDistancesToCamera()
{
  return this->DistancesToCamera;
}

void CanvasRayTracer::ResizeBuffers(viskores::Id width, viskores::Id height)
{
  this->Canvas::ResizeBuffers(width, height);

  viskores::Id numPixels = width * height;
  if (this->DistancesToCamera.GetNumberOfValues() != numPixels)
  {
    this->DistancesToCamera.Allocate(numPixels);
  }
}

}
}
