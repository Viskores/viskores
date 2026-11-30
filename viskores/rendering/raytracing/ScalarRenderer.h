//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#ifndef viskores_rendering_raytracing_ScalarRenderer_h
#define viskores_rendering_raytracing_ScalarRenderer_h

#include <memory>
#include <optional>
#include <vector>

#include <viskores/cont/DataSet.h>

#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/TriangleIntersector.h>

namespace viskores
{
namespace rendering
{
namespace raytracing
{

class VISKORES_RENDERING_RAYTRACING_EXPORT ScalarRenderer
{
private:
  viskores::cont::Invoker Invoke;

protected:
  std::unique_ptr<ShapeIntersector> Intersector;
  std::vector<viskores::cont::Field> Fields;
  /// The camera of the last render, if that render had a camera.
  std::optional<viskores::rendering::raytracing::Camera> CurrentCamera;
  viskores::Vec3f_32 LightPosition;
  bool LightPositionSet;

  template <typename Precision>
  void RenderOnDevice(Ray<Precision>& rays,
                      Precision missScalar,
                      viskores::rendering::raytracing::Camera* cam);

  template <typename Precision>
  void AddBuffer(Ray<Precision>& rays, Precision missScalar, const std::string& name);

  template <typename Precision>
  void AddDepthBuffer(Ray<Precision>& rays);

public:
  VISKORES_CONT
  ScalarRenderer();

  VISKORES_CONT
  void SetShapeIntersector(std::unique_ptr<ShapeIntersector>&& intersector);

  VISKORES_CONT
  void AddField(const viskores::cont::Field& scalarField);

  /// Remove all fields that `AddField` added, e.g., to add the fields again before
  /// the next render.
  VISKORES_CONT
  void ClearFields();

  VISKORES_CONT
  void SetLightPosition(const viskores::Vec3f_32& lightPosition);

  /// The light position from `SetLightPosition`. Without one, the position of the
  /// camera of the last render. Throws `viskores::cont::ErrorBadValue` if neither is
  /// set, e.g., before the first render or after a render without a camera.
  VISKORES_CONT
  viskores::Vec3f_32 GetLightPosition() const;

  VISKORES_CONT
  void Render(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
              viskores::Float32 missScalar,
              viskores::rendering::raytracing::Camera& cam);

  VISKORES_CONT
  void Render(viskores::rendering::raytracing::Ray<viskores::Float64>& rays,
              viskores::Float64 missScalar,
              viskores::rendering::raytracing::Camera& cam);

  /// Render rays without a camera, e.g., rays that the caller created for a subset
  /// of the pixels. The rays get the fields and the depth, but no surface shading,
  /// which needs a camera.
  VISKORES_CONT
  void Render(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
              viskores::Float32 missScalar);

  VISKORES_CONT
  void Render(viskores::rendering::raytracing::Ray<viskores::Float64>& rays,
              viskores::Float64 missScalar);

}; //class RayTracer
}
}
} // namespace viskores::rendering::raytracing
#endif //viskores_rendering_raytracing_ScalarRenderer_h
