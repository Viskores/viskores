//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


// viskores::anari
#include <viskores/interop/anari/ANARIMapperTriangles.h>
#include <viskores/interop/anari/ANARIMapperVolume.h>
#include <viskores/interop/anari/ANARIScene.h>
// viskores
#include <viskores/cont/testing/Testing.h>
#include <viskores/filter/contour/Contour.h>
#include <viskores/io/EncodePNG.h>
#include <viskores/source/Tangle.h>
// std
#include <cstdlib>
#include <vector>

#include "ANARITestCommon.h"

namespace
{

void RenderTests()
{
  // Initialize ANARI /////////////////////////////////////////////////////////

  auto d = loadANARIDevice();

  // Create Viskores datasets /////////////////////////////////////////////////////

  viskores::source::Tangle source;
  source.SetPointDimensions({ 32 });
  auto tangle = source.Execute();

  auto& tangle_field = tangle.GetField("tangle");
  viskores::Range range;
  tangle_field.GetRange(&range);
  const auto isovalue = range.Center();

  viskores::filter::contour::Contour contourFilter;
  contourFilter.SetIsoValue(isovalue);
  contourFilter.SetActiveField(tangle_field.GetName());
  auto tangleIso = contourFilter.Execute(tangle);

  // Map data to ANARI objects ////////////////////////////////////////////////

  viskores::interop::anari::ANARIScene scene(d);

  auto& mVol = scene.AddMapper(viskores::interop::anari::ANARIMapperVolume(d));
  mVol.SetName("volume");

  auto& mIso = scene.AddMapper(viskores::interop::anari::ANARIMapperTriangles(d));
  mIso.SetName("isosurface");
  mIso.SetCalculateNormals(true);

  // UnitTestANARIMapperGlyphs covers cones on devices that support them.

  // Render a frame ///////////////////////////////////////////////////////////

  renderTestANARIImage(d,
                       scene.GetANARIWorld(),
                       viskores::Vec3f_32(-0.05, 1.43, 1.87),
                       viskores::Vec3f_32(0.32, -0.53, -0.79),
                       viskores::Vec3f_32(-0.20, -0.85, 0.49),
                       "interop/anari/scene-empty-mappers.png");

  // Render a frame ///////////////////////////////////////////////////////////

  mVol.SetActor({ tangle.GetCellSet(), tangle.GetCoordinateSystem(), tangle.GetField("tangle") });
  mIso.SetActor(
    { tangleIso.GetCellSet(), tangleIso.GetCoordinateSystem(), tangleIso.GetField("tangle") });

  // As in the shared volume snapshot, avoid fully opaque samples and match
  // Helide's sampling step to reduce differences from the sampling phases.
  constexpr float volumeSamplingRate = 8.f;
  setColorMap(d, mVol, 0.95f);
  setColorMap(d, mIso);
  auto volume = mVol.GetANARIVolume();
  const float step =
    0.5f / (static_cast<float>(source.GetPointDimensions()[0] - 1) * volumeSamplingRate);
  anari_cpp::setParameter(d, volume, "viskores.sampleDistance", step);
  anari_cpp::commitParameters(d, volume);

  renderTestANARIImage(d,
                       scene.GetANARIWorld(),
                       viskores::Vec3f_32(-0.05, 1.43, 1.87),
                       viskores::Vec3f_32(0.32, -0.53, -0.79),
                       viskores::Vec3f_32(-0.20, -0.85, 0.49),
                       "interop/anari/scene.png",
                       viskores::Vec2ui_32(1024, 768),
                       volumeSamplingRate);

  // Cleanup //////////////////////////////////////////////////////////////////

  anari_cpp::release(d, d);
}

} // namespace

int UnitTestANARIScene(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RenderTests, argc, argv);
}
