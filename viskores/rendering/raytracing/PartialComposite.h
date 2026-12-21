//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#ifndef viskores_rendering_raytracing_PartialComposite_h
#define viskores_rendering_raytracing_PartialComposite_h

#include <viskores/cont/ArrayHandle.h>
#include <viskores/rendering/raytracing/ChannelBuffer.h>
#include <viskores/rendering/raytracing/viskores_rendering_raytracing_export.h>

namespace viskores
{
namespace rendering
{
namespace raytracing
{

template <typename FloatType>
struct VISKORES_RENDERING_RAYTRACING_NO_EXPORT PartialComposite
{
  viskores::cont::ArrayHandle<viskores::Id> PixelIds; // pixel that owns composite
  viskores::cont::ArrayHandle<FloatType> Distances;   // distance of composite end
  ChannelBuffer<FloatType> Buffer;                    // holds either color or absorption
  // Optional geometric entry distances, populated by aligned volume tracing.
  viskores::cont::ArrayHandle<FloatType> EntryDistances;
  // (optional fields)
  ChannelBuffer<FloatType> Intensities;               // holds the intensity emerging from each ray
  viskores::cont::ArrayHandle<FloatType> PathLengths; // Total distance traversed through the mesh
};
}
}
} // namespace viskores::rendering::raytracing
#endif
