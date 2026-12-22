//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Image2DSampler.h"
#include "array/ArrayConversion.h"
// Viskores
#include <viskores/TypeTraits.h>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayExtractComponent.h>
#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/cont/ArrayHandleGroupVec.h>
#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/Invoker.h>
#include <viskores/worklet/WorkletMapField.h>
// std
#include <limits>
namespace viskores_device
{

namespace
{
struct TransformTexels : viskores::worklet::WorkletMapField
{
  Mat4f_32 Transform;
  viskores::Vec4f_32 Offset;
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(_1, _2);

  VISKORES_CONT TransformTexels(const Mat4f_32& transform, const viskores::Vec4f_32& offset)
    : Transform(transform)
    , Offset(offset)
  {
  }

  VISKORES_EXEC void operator()(const viskores::Vec4f_32& input, viskores::Vec4f_32& output) const
  {
    output = viskores::MatrixMultiply(this->Transform, input) + this->Offset;
  }
};

struct SampleImage : viskores::worklet::WorkletMapField
{
  viskores::IdComponent2 Size;
  Mat4f_32 Transform;
  viskores::Vec4f_32 Offset;
  helium::WrapMode Wrap1, Wrap2;
  bool Linear;
  using ControlSignature = void(FieldIn, FieldIn, FieldIn, WholeArrayIn, FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4, _5);

  VISKORES_CONT SampleImage(const viskores::IdComponent2& size,
                            const Mat4f_32& transform,
                            const viskores::Vec4f_32& offset,
                            helium::WrapMode wrap1,
                            helium::WrapMode wrap2,
                            bool linear)
    : Size(size)
    , Transform(transform)
    , Offset(offset)
    , Wrap1(wrap1)
    , Wrap2(wrap2)
    , Linear(linear)
  {
  }

  VISKORES_EXEC float coordinate(float value, helium::WrapMode mode) const
  {
    if (mode == helium::WrapMode::REPEAT)
      return value - viskores::Floor(value);
    if (mode == helium::WrapMode::MIRROR_REPEAT)
    {
      const float period = value - 2.f * viskores::Floor(value * .5f);
      return viskores::Min(period, 2.f - period);
    }
    return viskores::Clamp(value, 0.f, 1.f);
  }

  VISKORES_EXEC viskores::Int64 address(viskores::Int64 index,
                                        viskores::Int64 size,
                                        helium::WrapMode mode) const
  {
    if (mode == helium::WrapMode::REPEAT)
      return (index % size + size) % size;
    if (mode == helium::WrapMode::MIRROR_REPEAT)
    {
      const auto period = size * 2;
      const auto at = (index % period + period) % period;
      return at < size ? at : period - at - 1;
    }
    return viskores::Clamp(index, viskores::Int64(0), size - 1);
  }

  template <typename Colors>
  VISKORES_EXEC viskores::Vec4f_32 texel(const Colors& colors,
                                         viskores::Int64 x,
                                         viskores::Int64 y) const
  {
    const auto index = this->address(y, this->Size[1], this->Wrap2) * this->Size[0] +
      this->address(x, this->Size[0], this->Wrap1);
    return colors.Get(viskores::Id(index));
  }

  template <typename Colors>
  VISKORES_EXEC void operator()(viskores::Id hit,
                                float u,
                                float v,
                                const Colors& colors,
                                viskores::Vec4f_32& shaded) const
  {
    if (hit < 0)
      return;
    const auto input =
      viskores::MatrixMultiply(this->Transform, viskores::Vec4f_32(u, v, 0.f, 1.f)) + this->Offset;
    if (!viskores::IsFinite(input[0]) || !viskores::IsFinite(input[1]))
    {
      shaded = viskores::Vec4f_32(0.f);
      return;
    }
    const auto x = this->coordinate(input[0], this->Wrap1) * float(this->Size[0]);
    const auto y = this->coordinate(input[1], this->Wrap2) * float(this->Size[1]);
    viskores::Vec4f_32 color;
    if (this->Linear)
    {
      const auto left = viskores::Int64(viskores::Floor(x - .5f));
      const auto bottom = viskores::Int64(viskores::Floor(y - .5f));
      const auto fx = x - .5f - float(left), fy = y - .5f - float(bottom);
      const auto row0 =
        this->texel(colors, left, bottom) * (1.f - fx) + this->texel(colors, left + 1, bottom) * fx;
      const auto row1 = this->texel(colors, left, bottom + 1) * (1.f - fx) +
        this->texel(colors, left + 1, bottom + 1) * fx;
      color = row0 * (1.f - fy) + row1 * fy;
    }
    else
      color = this->texel(
        colors, viskores::Int64(viskores::Floor(x)), viskores::Int64(viskores::Floor(y)));
    for (int c = 0; c < 3; ++c)
      shaded[c] *= color[c];
    shaded[3] = color[3];
  }
};
} // namespace

Image2DSampler::Image2DSampler(ViskoresDeviceGlobalState* d)
  : Sampler(d)
  , m_colorArray(this)
{
}

void Image2DSampler::commitParameters()
{
  this->Sampler::commitParameters();

  this->m_inAttribute = this->getParamString("inAttribute", "attribute0");

  mat4 inTransform = this->getParam("inTransform", mat4(linalg::identity));
  this->m_inTransform = toViskoresMatrix(inTransform);
  anari::math::float4 inOffset =
    this->getParam("inOffset", anari::math::float4(0.f, 0.f, 0.f, 0.f));
  this->m_inOffset = { inOffset[0], inOffset[1], inOffset[2], inOffset[3] };

  this->m_colorArray = this->getParamObject<Array2D>("image");

  this->m_linearFilter = this->getParamString("filter", "linear") != "nearest";
  const auto legacyWrap = this->getParamString("wrapMode", "clampToEdge");
  this->m_wrapMode1 = helium::wrapModeFromString(this->getParamString("wrapMode1", legacyWrap));
  this->m_wrapMode2 = helium::wrapModeFromString(this->getParamString("wrapMode2", legacyWrap));
  if (this->m_wrapMode1 == helium::WrapMode::DEFAULT)
    this->m_wrapMode1 = helium::WrapMode::CLAMP_TO_EDGE;
  if (this->m_wrapMode2 == helium::WrapMode::DEFAULT)
    this->m_wrapMode2 = helium::WrapMode::CLAMP_TO_EDGE;
}

void Image2DSampler::finalize()
{
  this->Sampler::finalize();

  if (this->m_colorArray)
  {
    const auto colors = ANARIColorsToViskoresColors(*this->m_colorArray.get());
    viskores::cont::Invoker invoke;
    invoke(TransformTexels(this->outTransform(), this->outOffset()), colors, this->m_colorMap);
  }
  else
  {
    this->reportMessage(ANARI_SEVERITY_WARNING,
                        "image2D sampling requested, but no color array given");
    this->m_colorMap.Allocate(1);
    this->m_colorMap.WritePortal().Set(0, { 1, 1, 1, 1 });
  }
}

bool Image2DSampler::getColors(const viskores::cont::DataSet& data,
                               viskores::cont::Field& field,
                               ColorMap& colorMap) const
{
  if (!this->m_colorArray || this->m_colorArray->size(0) == 0 || this->m_colorArray->size(1) == 0)
    return false;
  if (this->m_colorArray->size(0) > std::numeric_limits<viskores::IdComponent>::max() ||
      this->m_colorArray->size(1) > std::numeric_limits<viskores::IdComponent>::max())
  {
    this->reportMessage(ANARI_SEVERITY_WARNING, "image2D dimensions exceed supported index range");
    return false;
  }
  if (!data.HasField(this->inAttribute()))
  {
    this->reportMessage(
      ANARI_SEVERITY_WARNING, "sampler attribute %s not found", this->inAttribute().c_str());
    return false;
  }

  viskores::cont::Field attribField = data.GetField(this->inAttribute());
  viskores::cont::UnknownArrayHandle attribArray = attribField.GetData();
  if (!attribArray.CanConvert<viskores::cont::ArrayHandle<viskores::Vec2f_32>>())
  {
    if (!attribArray.IsBaseComponentType<viskores::Float32>())
    {
      this->reportMessage(ANARI_SEVERITY_WARNING,
                          "attribute array type not currently supported for image2D sampler.");
      return false;
    }
    this->reportMessage(ANARI_SEVERITY_PERFORMANCE_WARNING,
                        "todo: handle vector attributes more efficiently");
    viskores::cont::UnknownArrayHandle newArray;
    viskores::cont::ArrayHandleRecombineVec<viskores::Float32> recombinedArray;
    recombinedArray.AppendComponentArray(attribArray.ExtractComponent<viskores::Float32>(0));
    recombinedArray.AppendComponentArray(attribArray.ExtractComponent<viskores::Float32>(1));
    viskores::cont::ArrayCopy(recombinedArray, newArray);
    attribArray = newArray;
  }

  field = viskores::cont::Field{ attribField.GetName(), attribField.GetAssociation(), attribArray };
  colorMap.colors = this->m_colorMap;
  colorMap.imageSampler = this;
  colorMap.size = { viskores::IdComponent(this->m_colorArray->size(0)),
                    viskores::IdComponent(this->m_colorArray->size(1)) };
  colorMap.inFieldTransform = this->m_inTransform;
  colorMap.inFieldOffset = this->m_inOffset;
  return true;
}

void Image2DSampler::shade(viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
                           const viskores::cont::ArrayHandle<viskores::Vec4f_32>& colors,
                           const viskores::IdComponent2& size) const
{
  if (size[0] < 1 || size[1] < 1 ||
      viskores::Int64(size[0]) * size[1] != colors.GetNumberOfValues())
  {
    throw viskores::cont::ErrorBadValue("image2D dimensions do not match cached texel data");
  }
  auto shaded = viskores::cont::make_ArrayHandleGroupVec<4>(rays.Buffers.at(0).Buffer);
  viskores::cont::Invoker invoke;
  invoke(SampleImage(size,
                     this->m_inTransform,
                     this->m_inOffset,
                     this->m_wrapMode1,
                     this->m_wrapMode2,
                     this->m_linearFilter),
         rays.HitIdx,
         rays.TextureR,
         rays.TextureS,
         colors,
         shaded);
}

} // namespace viskores_device
