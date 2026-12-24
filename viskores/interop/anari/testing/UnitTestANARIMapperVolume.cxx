//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


// viskores::anari
#include <viskores/interop/anari/ANARIMapperVolume.h>
// viskores
#include <viskores/CellShape.h>
#include <viskores/cont/CellSetSingleType.h>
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

viskores::cont::DataSet MakeSingleCellDataSet(viskores::UInt8 shape,
                                              const std::vector<viskores::Vec3f_32>& points)
{
  const auto numPoints = static_cast<viskores::IdComponent>(points.size());

  std::vector<viskores::Id> connectivity(points.size());
  std::vector<viskores::Float32> values(points.size());
  for (viskores::IdComponent pointIndex = 0; pointIndex < numPoints; ++pointIndex)
  {
    connectivity[static_cast<std::size_t>(pointIndex)] = pointIndex;
    values[static_cast<std::size_t>(pointIndex)] = static_cast<viskores::Float32>(pointIndex);
  }

  viskores::cont::CellSetSingleType<> cells;
  cells.Fill(numPoints,
             shape,
             numPoints,
             viskores::cont::make_ArrayHandle(connectivity, viskores::CopyFlag::On));

  viskores::cont::DataSet dataSet;
  dataSet.SetCellSet(cells);
  dataSet.AddCoordinateSystem(viskores::cont::CoordinateSystem(
    "coords", viskores::cont::make_ArrayHandle(points, viskores::CopyFlag::On)));
  dataSet.AddPointField("values", values);
  return dataSet;
}

void CheckSentCellType(anari_cpp::Device d,
                       const viskores::cont::DataSet& dataSet,
                       viskores::UInt8 expectedCellType)
{
  viskores::interop::anari::ANARIActor actor(
    dataSet.GetCellSet(), dataSet.GetCoordinateSystem(), dataSet.GetField("values"));
  viskores::interop::anari::ANARIMapperVolume mVol(d, actor);
  mVol.GetANARISpatialField();

  auto cellTypeArray = mVol.GetANARIUnstructuredParameters().CellType;
  VISKORES_TEST_ASSERT(cellTypeArray != nullptr, "No cell.type array was sent to ANARI");

  const auto* cellTypes = anari_cpp::map<viskores::UInt8>(d, cellTypeArray);
  const viskores::UInt8 sentCellType = cellTypes[0];
  anari_cpp::unmap(d, cellTypeArray);

  VISKORES_TEST_ASSERT(sentCellType == expectedCellType,
                       "Wrong cell.type sent to ANARI: expected ",
                       static_cast<int>(expectedCellType),
                       ", got ",
                       static_cast<int>(sentCellType));
}

void UnstructuredCellTypeTests()
{
  auto d = loadANARIDevice();

  // ANARI KHR_SPATIAL_FIELD_UNSTRUCTURED cell.type: hexahedron = 12, pyramid = 14
  auto hexahedron = MakeSingleCellDataSet(viskores::CELL_SHAPE_HEXAHEDRON,
                                          { { 0, 0, 0 },
                                            { 1, 0, 0 },
                                            { 1, 1, 0 },
                                            { 0, 1, 0 },
                                            { 0, 0, 1 },
                                            { 1, 0, 1 },
                                            { 1, 1, 1 },
                                            { 0, 1, 1 } });
  CheckSentCellType(d, hexahedron, 12);

  auto pyramid = MakeSingleCellDataSet(
    viskores::CELL_SHAPE_PYRAMID,
    { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 }, { 0.5f, 0.5f, 1 } });
  CheckSentCellType(d, pyramid, 14);

  anari_cpp::release(d, d);
}

// Not the defaults, so the switch test can tell values that were sent from values that were reset.
const viskores::Id3 StructuredDims(3, 3, 3);
const viskores::Vec3f StructuredOrigin(1.f, 2.f, 3.f);
const viskores::Vec3f StructuredSpacing(0.5f, 0.25f, 2.f);

viskores::cont::DataSet MakeStructuredDataSet()
{
  std::vector<viskores::Float32> values(
    static_cast<std::size_t>(StructuredDims[0] * StructuredDims[1] * StructuredDims[2]));
  for (std::size_t valueIndex = 0; valueIndex < values.size(); ++valueIndex)
  {
    values[valueIndex] = static_cast<viskores::Float32>(valueIndex);
  }

  auto dataSet = viskores::cont::DataSetBuilderUniform::Create(
    StructuredDims, StructuredOrigin, StructuredSpacing);
  dataSet.AddPointField("values", values);
  return dataSet;
}

void CheckOnlyUnstructuredParameters(const viskores::interop::anari::ANARIMapperVolume& mVol)
{
  const auto& unstructured = mVol.GetANARIUnstructuredParameters();
  VISKORES_TEST_ASSERT(unstructured.VertexPosition != nullptr, "Missing vertex.position");
  VISKORES_TEST_ASSERT(unstructured.VertexData != nullptr, "Missing vertex.data");
  VISKORES_TEST_ASSERT(unstructured.Index != nullptr, "Missing index");
  VISKORES_TEST_ASSERT(unstructured.CellIndex != nullptr, "Missing cell.index");
  VISKORES_TEST_ASSERT(unstructured.CellType != nullptr, "Missing cell.type");
  const auto& structured = mVol.GetANARIStructuredParameters();
  VISKORES_TEST_ASSERT(structured.Data == nullptr,
                       "Stale structured data left on an unstructured spatial field");
  for (int axis = 0; axis < 3; ++axis)
  {
    VISKORES_TEST_ASSERT(structured.Dims[axis] == 0, "Stale structured dims");
    VISKORES_TEST_ASSERT(structured.Origin[axis] == 0.f, "Stale structured origin");
    VISKORES_TEST_ASSERT(structured.Spacing[axis] == 1.f, "Stale structured spacing");
  }
}

void CheckOnlyStructuredParameters(const viskores::interop::anari::ANARIMapperVolume& mVol)
{
  const auto& structured = mVol.GetANARIStructuredParameters();
  VISKORES_TEST_ASSERT(structured.Data != nullptr, "Missing data");
  for (int axis = 0; axis < 3; ++axis)
  {
    VISKORES_TEST_ASSERT(structured.Dims[axis] == StructuredDims[axis], "Wrong structured dims");
    VISKORES_TEST_ASSERT(structured.Origin[axis] == StructuredOrigin[axis],
                         "Wrong structured origin");
    VISKORES_TEST_ASSERT(structured.Spacing[axis] == StructuredSpacing[axis],
                         "Wrong structured spacing");
  }
  const auto& unstructured = mVol.GetANARIUnstructuredParameters();
  VISKORES_TEST_ASSERT(unstructured.VertexPosition == nullptr, "Stale vertex.position");
  VISKORES_TEST_ASSERT(unstructured.VertexData == nullptr, "Stale vertex.data");
  VISKORES_TEST_ASSERT(unstructured.Index == nullptr, "Stale index");
  VISKORES_TEST_ASSERT(unstructured.CellIndex == nullptr, "Stale cell.index");
  VISKORES_TEST_ASSERT(unstructured.CellData == nullptr, "Stale cell.data");
  VISKORES_TEST_ASSERT(unstructured.CellType == nullptr, "Stale cell.type");
  VISKORES_TEST_ASSERT(!unstructured.IndexPrefixed, "Stale indexPrefixed");
}

void SwitchRepresentationTests()
{
  // ReleaseArrays releases each handle before nulling it, so null handles for the other
  // representation after a switch mean its arrays were released.
  auto d = loadANARIDevice();

  auto unstructured = MakeSingleCellDataSet(viskores::CELL_SHAPE_HEXAHEDRON,
                                            { { 0, 0, 0 },
                                              { 1, 0, 0 },
                                              { 1, 1, 0 },
                                              { 0, 1, 0 },
                                              { 0, 0, 1 },
                                              { 1, 0, 1 },
                                              { 1, 1, 1 },
                                              { 0, 1, 1 } });
  auto structured = MakeStructuredDataSet();
  viskores::interop::anari::ANARIActor unstructuredActor(
    unstructured.GetCellSet(), unstructured.GetCoordinateSystem(), unstructured.GetField("values"));
  viskores::interop::anari::ANARIActor structuredActor(
    structured.GetCellSet(), structured.GetCoordinateSystem(), structured.GetField("values"));

  {
    viskores::interop::anari::ANARIMapperVolume mVol(d, unstructuredActor);
    mVol.GetANARIVolume();
    CheckOnlyUnstructuredParameters(mVol);

    mVol.SetActor(structuredActor);
    CheckOnlyStructuredParameters(mVol);

    mVol.SetActor(unstructuredActor);
    CheckOnlyUnstructuredParameters(mVol);
  }

  anari_cpp::release(d, d);
}

void RenderTests()
{
  // Initialize ANARI /////////////////////////////////////////////////////////

  auto d = loadANARIDevice();

  // Create Viskores datasets /////////////////////////////////////////////////////

  viskores::source::Tangle source;
  source.SetPointDimensions({ 32 });
  auto tangle = source.Execute();

  // Map data to ANARI objects ////////////////////////////////////////////////

  auto world = anari_cpp::newObject<anari_cpp::World>(d);

  viskores::interop::anari::ANARIActor actor(
    tangle.GetCellSet(), tangle.GetCoordinateSystem(), tangle.GetField("tangle"));

  viskores::interop::anari::ANARIMapperVolume mVol(d, actor);
  // An exactly opaque sample consumes all remaining transmittance. A
  // sub-opaque endpoint makes the snapshot less sensitive to sample placement.
  setColorMap(d, mVol, 0.95f);

  auto volume = mVol.GetANARIVolume();
  // Helide's default step is half the point spacing. Use the same finer
  // step on both devices to reduce differences from their sampling phases.
  constexpr float volumeSamplingRate = 8.f;
  const float step =
    0.5f / (static_cast<float>(source.GetPointDimensions()[0] - 1) * volumeSamplingRate);
  anari_cpp::setParameter(d, volume, "viskores.sampleDistance", step);
  anari_cpp::commitParameters(d, volume);
  anari_cpp::setParameterArray1D(d, world, "volume", &volume, 1);

  anari_cpp::commitParameters(d, world);

  // Render a frame ///////////////////////////////////////////////////////////

  renderTestANARIImage(d,
                       world,
                       viskores::Vec3f_32(-0.05, 1.43, 1.87),
                       viskores::Vec3f_32(0.32, -0.53, -0.79),
                       viskores::Vec3f_32(-0.20, -0.85, 0.49),
                       "interop/anari/volume.png",
                       viskores::Vec2ui_32(1024, 768),
                       volumeSamplingRate);

  // Cleanup //////////////////////////////////////////////////////////////////

  anari_cpp::release(d, world);
  anari_cpp::release(d, d);
}

void VolumeTests()
{
  UnstructuredCellTypeTests();
  SwitchRepresentationTests();
  RenderTests();
}

} // namespace

int UnitTestANARIMapperVolume(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(VolumeTests, argc, argv);
}
