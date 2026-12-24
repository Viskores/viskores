//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#ifndef viskores_rendering_internal_VolumeColorMap_h
#define viskores_rendering_internal_VolumeColorMap_h

#include <viskores/Math.h>
#include <viskores/VectorAnalysis.h>
#include <viskores/cont/ArrayHandle.h>
#include <viskores/cont/ExecutionObjectBase.h>

namespace viskores
{
namespace rendering
{
namespace internal
{

struct VolumeColorMap : viskores::cont::ExecutionObjectBase
{
  using ColorArray = viskores::cont::ArrayHandle<viskores::Vec4f_32>;
  using OpacityArray = viskores::cont::ArrayHandle<viskores::Float32>;

  struct Sampler
  {
    ColorArray::ReadPortalType Colors;
    OpacityArray::ReadPortalType Opacities;
    viskores::Float32 SampleToUnitDistance;

    VISKORES_EXEC viskores::Vec4f_32 Sample(viskores::Float32 scalar) const
    {
      if (viskores::IsNan(scalar) || this->Colors.GetNumberOfValues() == 0)
        return viskores::Vec4f_32(0.f);

      scalar = viskores::Clamp(scalar, 0.f, 1.f);
      // The legacy renderer supplies a precomputed color map with no separate
      // opacity table and uses a lower-bin lookup.
      if (this->Opacities.GetNumberOfValues() == 0)
      {
        const auto last = this->Colors.GetNumberOfValues() - 1;
        return this->Colors.Get(static_cast<viskores::Id>(scalar * float(last)));
      }

      auto rgba = Interpolate(this->Colors, scalar);
      const float opacity =
        viskores::Clamp(rgba[3] * Interpolate(this->Opacities, scalar), 0.f, 1.f);
      rgba[3] = opacity == 0.f || opacity == 1.f || this->SampleToUnitDistance == 1.f
        ? opacity
        : 1.f - viskores::Pow(1.f - opacity, this->SampleToUnitDistance);
      return rgba;
    }

  private:
    template <typename Portal>
    VISKORES_EXEC static typename Portal::ValueType Interpolate(const Portal& table, float scalar)
    {
      const auto last = table.GetNumberOfValues() - 1;
      if (last == 0)
        return table.Get(0);
      if (scalar >= 1.f)
        return table.Get(last);
      const float position = scalar * float(last);
      const auto left = viskores::Min(last, static_cast<viskores::Id>(position));
      const auto right = viskores::Min(left + 1, last);
      return viskores::Lerp(table.Get(left), table.Get(right), position - float(left));
    }
  };

  VISKORES_CONT VolumeColorMap(const ColorArray& colors,
                               const OpacityArray& opacities,
                               viskores::Float32 sampleToUnitDistance)
    : Colors(colors)
    , Opacities(opacities)
    , SampleToUnitDistance(sampleToUnitDistance)
  {
  }

  template <typename Device>
  VISKORES_CONT Sampler PrepareForExecution(Device device, viskores::cont::Token& token) const
  {
    return { this->Colors.PrepareForInput(device, token),
             this->Opacities.GetNumberOfValues() > 0
               ? this->Opacities.PrepareForInput(device, token)
               : OpacityArray::ReadPortalType{},
             this->SampleToUnitDistance };
  }

private:
  ColorArray Colors;
  OpacityArray Opacities;
  viskores::Float32 SampleToUnitDistance;
};

} // namespace internal
} // namespace rendering
} // namespace viskores

#endif // viskores_rendering_internal_VolumeColorMap_h
