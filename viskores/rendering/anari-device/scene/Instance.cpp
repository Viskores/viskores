//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Instance.h"
#include <viskores/cont/Invoker.h>
#include <viskores/worklet/WorkletMapField.h>

namespace
{
struct TransformRays : viskores::worklet::WorkletMapField
{
  viskores::Matrix<viskores::Float32, 4, 4> Matrix;
  bool Normalize;
  VISKORES_CONT TransformRays(const viskores::Matrix<viskores::Float32, 4, 4>& matrix,
                              bool normalize)
    : Matrix(matrix)
    , Normalize(normalize)
  {
  }
  using ControlSignature = void(FieldInOut, FieldInOut, FieldInOut, FieldInOut, FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);
  VISKORES_EXEC void operator()(viskores::Vec3f_32& origin,
                                viskores::Vec3f_32& direction,
                                viskores::Float32& distance,
                                viskores::Float32& minimum,
                                viskores::Float32& maximum) const
  {
    const auto o = viskores::MatrixMultiply(
      this->Matrix, viskores::Vec4f_32(origin[0], origin[1], origin[2], 1.f));
    const auto d = viskores::MatrixMultiply(
      this->Matrix, viskores::Vec4f_32(direction[0], direction[1], direction[2], 0.f));
    origin = { o[0], o[1], o[2] };
    direction = { d[0], d[1], d[2] };
    if (this->Normalize)
    {
      const auto scale = viskores::Magnitude(direction);
      direction = direction / scale;
      distance *= scale;
      minimum *= scale;
      maximum *= scale;
    }
  }
};
}

namespace viskores_device
{

Instance::Instance(ViskoresDeviceGlobalState* s)
  : Object(ANARI_INSTANCE, s)
{
}

Instance::~Instance() = default;

void Instance::commitParameters()
{
  m_id = getParam<uint32_t>("id", ~0u);
  m_xfm = getParam<mat4>("transform", mat4(linalg::identity));
  m_group = getParamObject<Group>("group");
  if (!m_group)
    reportMessage(ANARI_SEVERITY_WARNING, "missing 'group' on ANARIInstance");
}

void Instance::finalize()
{
  this->m_validTransform = true;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
    {
      this->m_matrix(r, c) = this->m_xfm[c][r];
      this->m_validTransform = this->m_validTransform && viskores::IsFinite(this->m_matrix(r, c));
    }
  this->m_validTransform = this->m_validTransform && this->m_matrix(3, 0) == 0.f &&
    this->m_matrix(3, 1) == 0.f && this->m_matrix(3, 2) == 0.f && this->m_matrix(3, 3) == 1.f;
  this->m_inverse = viskores::MatrixIdentity<viskores::Float32, 4>();
  if (this->m_validTransform)
  {
    bool invertible;
    this->m_inverse = viskores::MatrixInverse(this->m_matrix, invertible);
    this->m_validTransform = invertible;
  }
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      this->m_validTransform = this->m_validTransform && viskores::IsFinite(this->m_inverse(r, c));
  this->m_xfmInvRot =
    this->m_validTransform ? linalg::inverse(extractRotation(this->m_xfm)) : mat3(linalg::identity);
  if (!this->m_validTransform)
    this->reportMessage(ANARI_SEVERITY_WARNING,
                        "Ignoring singular, nonfinite or nonaffine instance transform");
}

viskores::Bounds Instance::transformBounds(const viskores::Bounds& bounds) const
{
  if (this->xfmIsIdentity())
    return bounds;
  viskores::Bounds transformed;
  if (!bounds.IsNonEmpty())
    return transformed;
  const auto low = bounds.MinCorner(), high = bounds.MaxCorner();
  for (int i = 0; i < 8; ++i)
  {
    const auto point = viskores::MatrixMultiply(
      this->m_matrix,
      viskores::Vec4f_32(
        i & 1 ? high[0] : low[0], i & 2 ? high[1] : low[1], i & 4 ? high[2] : low[2], 1.f));
    transformed.Include(viskores::Vec3f_32(point[0], point[1], point[2]));
  }
  return transformed;
}

void Instance::toObjectSpace(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
                             bool normalize) const
{
  if (this->xfmIsIdentity())
    return;
  viskores::cont::Invoker invoke;
  invoke(TransformRays(this->m_inverse, normalize),
         rays.Origin,
         rays.Dir,
         rays.Distance,
         rays.MinDistance,
         rays.MaxDistance);
}

void Instance::toWorldSpace(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
                            bool normalize) const
{
  if (this->xfmIsIdentity())
    return;
  viskores::cont::Invoker invoke;
  invoke(TransformRays(this->m_matrix, normalize),
         rays.Origin,
         rays.Dir,
         rays.Distance,
         rays.MinDistance,
         rays.MaxDistance);
}

uint32_t Instance::id() const
{
  return m_id;
}

const mat4& Instance::xfm() const
{
  return m_xfm;
}

const mat3& Instance::xfmInvRot() const
{
  return m_xfmInvRot;
}

bool Instance::xfmIsIdentity() const
{
  return xfm() == mat4(linalg::identity);
}

const Group* Instance::group() const
{
  return m_group.ptr;
}

Group* Instance::group()
{
  return m_group.ptr;
}

bool Instance::isValid() const
{
  return m_group && this->m_validTransform;
}

} // namespace viskores_device

VISKORES_ANARI_TYPEFOR_DEFINITION(viskores_device::Instance*);
