//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/Invoker.h>
#include <viskores/rendering/raytracing/RayOperations.h>
namespace viskores
{
namespace rendering
{
namespace raytracing
{

void RayOperations::MapCanvasToRays(
  Ray<viskores::Float32>& rays,
  const viskores::rendering::raytracing::Camera& camera,
  const viskores::cont::ArrayHandle<viskores::Float32>& depthBuffer)
{
  viskores::Id width = camera.GetWidth();
  viskores::Id height = camera.GetHeight();
  VISKORES_ASSERT(width * height == depthBuffer.GetNumberOfValues());
  viskores::Matrix<viskores::Float32, 4, 4> projview = camera.GetViewProjectionMatrix();
  viskores::cont::Invoker invoke;
  if (camera.GetIsOrthogonalProjection())
  {
    // The legacy 2D renderer uses a different ray-origin and depth convention.
    bool valid;
    const auto inverse = viskores::MatrixInverse(projview, valid);
    (void)valid;
    invoke(detail::RayMapCanvas2D(inverse, width, height, camera.GetPosition()),
           rays.PixelIdx,
           rays.MaxDistance,
           rays.Origin,
           depthBuffer);
  }
  else
    invoke(detail::RayMapCanvas(projview),
           rays.PixelIdx,
           rays.MaxDistance,
           rays.Origin,
           rays.Dir,
           depthBuffer);
}
}
}
} // viskores::rendering::raytacing
