//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Orthographic.h"

namespace viskores_device
{

Orthographic::Orthographic(ViskoresDeviceGlobalState* s)
  : Camera(s)
{
}

void Orthographic::commitParameters()
{
  Camera::commitParameters();

  this->m_aspect = this->getParam("aspect", viskores::Float32(1));
  this->m_height = this->getParam("height", viskores::Float32(1));
  this->m_near = this->getParam("near", viskores::Float32(-1));
  this->m_far = this->getParam("far", viskores::Float32(-1));
}

void Orthographic::finalize()
{
  Camera::finalize();
}

viskores::rendering::Camera Orthographic::camera(const viskores::Bounds&) const
{
  viskores::rendering::Camera camera;

  camera.SetPosition(this->m_position);
  camera.SetLookAt(this->m_position + this->m_direction);
  camera.SetViewUp(this->m_up);
  camera.SetOrthographicHeight(this->m_height);
  camera.SetAspectRatio(this->m_aspect);
  camera.SetClippingRange((this->m_near > 0) ? this->m_near : 0.01f,
                          (this->m_far > 0) ? this->m_far : 1000.f);
  camera.SetViewport(imageRegionToViewport(this->m_imageRegion[0]),
                     imageRegionToViewport(this->m_imageRegion[2]),
                     imageRegionToViewport(this->m_imageRegion[1]),
                     imageRegionToViewport(this->m_imageRegion[3]));

  return camera;
}

} // namespace viskores_device
