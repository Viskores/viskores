//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#pragma once

#include "Group.h"
#include <viskores/Matrix.h>
#include <viskores/rendering/raytracing/Ray.h>

namespace viskores_device
{

struct Instance : public Object
{
  Instance(ViskoresDeviceGlobalState* s);
  ~Instance() override;

  void commitParameters() override;
  void finalize() override;

  uint32_t id() const;

  const mat4& xfm() const;
  const mat3& xfmInvRot() const;
  bool xfmIsIdentity() const;
  viskores::Bounds transformBounds(const viskores::Bounds& bounds) const;
  const viskores::Matrix<viskores::Float32, 4, 4>& matrix() const { return this->m_matrix; }
  void toObjectSpace(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
                     bool normalize = true) const;
  void toWorldSpace(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
                    bool normalize = true) const;

  const Group* group() const;
  Group* group();

  bool isValid() const override;

private:
  uint32_t m_id{ ~0u };
  mat4 m_xfm;
  mat3 m_xfmInvRot;
  viskores::Matrix<viskores::Float32, 4, 4> m_matrix, m_inverse;
  bool m_validTransform{ true };
  helium::IntrusivePtr<Group> m_group;
};

} // namespace viskores_device

VISKORES_ANARI_TYPEFOR_SPECIALIZATION(viskores_device::Instance*, ANARI_INSTANCE);
