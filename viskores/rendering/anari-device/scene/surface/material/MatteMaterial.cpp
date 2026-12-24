//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "MatteMaterial.h"

#include <viskores/cont/ArrayHandleConstant.h>
#include <viskores/cont/Invoker.h>
#include <viskores/worklet/WorkletMapField.h>

namespace
{
struct OpaqueColors : viskores::worklet::WorkletMapField
{
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(_1, _2);

  VISKORES_EXEC void operator()(const viskores::Vec4f_32& input, viskores::Vec4f_32& output) const
  {
    output = { input[0], input[1], input[2], 1.f };
  }
};
}

namespace viskores_device
{

MatteMaterial::MatteMaterial(ViskoresDeviceGlobalState* d)
  : Material(d)
  , m_sampler(this)
{
}

void MatteMaterial::commitParameters()
{
  this->m_sampler = this->getParamObject<Sampler>("color");
  this->m_colorAttribute = helium::attributeFromString(this->getParamString("color", "none"));
  this->m_color = this->getParam("color", viskores::Vec3f_32{ 0.8, 0.8, 0.8 });
  this->m_color = viskores::Min(viskores::Max(this->m_color, { 0.f, 0.f, 0.f }), { 1.f, 1.f, 1.f });
  this->m_opacityAttribute = helium::attributeFromString(this->getParamString("opacity", "none"));
  this->m_opacity = this->getParam("opacity", viskores::Float32{ 1.0f });
  // Opacity samplers and non-opaque attribute blending are follow-on work.

  this->m_alphaMode = helium::alphaModeFromString(this->getParamString("alphaMode", "opaque"));

  this->m_alphaCutoff = this->getParam("alphaCutoff", viskores::Float32{ 0.5f });
}

void MatteMaterial::finalize()
{
  // no-op
}

void MatteMaterial::getColors(const viskores::cont::DataSet& data,
                              viskores::cont::Field& field,
                              ColorMap& colorMap) const
{
  if (this->m_sampler && this->m_sampler->isValid())
  {
    if (this->m_sampler->getColors(data, field, colorMap))
    {
      if (this->m_alphaMode == helium::AlphaMode::OPAQUE)
      {
        // The sampler can be shared by opaque and non-opaque materials.
        viskores::cont::ArrayHandle<viskores::Vec4f_32> opaqueColors;
        viskores::cont::Invoker invoke;
        invoke(OpaqueColors{}, colorMap.colors, opaqueColors);
        colorMap.colors = opaqueColors;
      }
      return;
    }
  }

  // Constant color and the fallback for unavailable or unsupported attributes.
  field = viskores::cont::Field{ "data",
                                 viskores::cont::Field::Association::Points,
                                 viskores::cont::make_ArrayHandleConstant(
                                   viskores::Float32{ 0.0f }, data.GetNumberOfPoints()) };
  colorMap.colors.AllocateAndFill(
    1,
    { this->m_color[0],
      this->m_color[1],
      this->m_color[2],
      this->m_alphaMode == helium::AlphaMode::OPAQUE ? 1.f : this->m_opacity });
  colorMap.size = { 1, 1 };
  viskores::MatrixIdentity(colorMap.inFieldTransform);
  colorMap.inFieldOffset = viskores::Vec4f_32{ 0 };
}

bool MatteMaterial::getDirectColors(const viskores::cont::DataSet& data,
                                    viskores::cont::Field& field) const
{
  if (this->m_alphaMode != helium::AlphaMode::OPAQUE)
    return false;
  std::string name;
  switch (this->m_colorAttribute)
  {
    case helium::Attribute::COLOR:
      name = "color";
      break;
    case helium::Attribute::ATTRIBUTE_0:
      name = "attribute0";
      break;
    case helium::Attribute::ATTRIBUTE_1:
      name = "attribute1";
      break;
    case helium::Attribute::ATTRIBUTE_2:
      name = "attribute2";
      break;
    case helium::Attribute::ATTRIBUTE_3:
      name = "attribute3";
      break;
    default:
      return false;
  }
  using Association = viskores::cont::Field::Association;
  // ANARI gives vertex attributes precedence over primitive attributes.
  const auto association =
    data.HasField(name, Association::Points) ? Association::Points : Association::Cells;
  if (!data.HasField(name, association))
  {
    this->reportMessage(ANARI_SEVERITY_WARNING,
                        "direct color attribute %s missing; using constant color",
                        name.c_str());
    return false;
  }
  const auto& attribute = data.GetField(name, association);
  const auto& array = attribute.GetData();
  const auto components = array.GetNumberOfComponentsFlat();
  const auto count =
    association == Association::Points ? data.GetNumberOfPoints() : data.GetNumberOfCells();
  if (!array.IsBaseComponentType<viskores::Float32>() || (components != 3 && components != 4) ||
      array.GetNumberOfValues() != count)
  {
    this->reportMessage(
      ANARI_SEVERITY_WARNING,
      "direct color attribute %s requires Float32 RGB/RGBA with matching tuple count; "
      "using constant color",
      name.c_str());
    return false;
  }
  field = attribute;
  return true;
}

} // namespace viskores_device
