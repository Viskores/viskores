//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/cont/DataSetBuilderExplicit.h>
#include <viskores/cont/testing/MakeTestDataSet.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/Actor.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/GlyphType.h>
#include <viskores/rendering/MapperGlyphScalar.h>
#include <viskores/rendering/Scene.h>
#include <viskores/rendering/View3D.h>
#include <viskores/rendering/testing/RenderTest.h>

namespace
{

// Quads cover the same number of pixels next to the edge of the canvas and away from it
void TestQuadsAtCanvasEdge()
{
  constexpr viskores::Id SIZE = 64;
  constexpr viskores::Float32 LENGTH = 64.0f;
  const viskores::cont::ColorTable colorTable("inferno");

  viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
  camera.SetViewRange2D(0.0f, LENGTH, 0.0f, LENGTH);

  // Pixels that a quad centered at `position` covers in a row or column of the canvas
  auto coveredPixels = [&](viskores::Float32 position, viskores::Float32 size, bool vertical)
  {
    viskores::Vec3f point(LENGTH / 2.0f);
    point[vertical ? 1 : 0] = position;
    point[2] = 0.0f;
    viskores::cont::DataSet dataSet =
      viskores::cont::DataSetBuilderExplicit::Create(std::vector<viskores::Vec3f>{ point },
                                                     viskores::CellShapeTagVertex{},
                                                     1,
                                                     std::vector<viskores::Id>{ 0 });
    dataSet.AddPointField("pointvar", std::vector<viskores::Float32>{ 0.5f });

    viskores::rendering::CanvasRayTracer canvas(SIZE, SIZE);
    canvas.SetBackgroundColor(viskores::rendering::Color(0.0f, 0.0f, 0.0f, 0.0f));
    canvas.Clear();

    viskores::rendering::MapperGlyphScalar mapper;
    mapper.SetGlyphType(viskores::rendering::GlyphType::Quad);
    mapper.SetBaseSize(size);
    mapper.SetCanvas(&canvas);
    mapper.SetActiveColorTable(colorTable);
    mapper.SetCompositeBackground(false);
    mapper.RenderCells(dataSet.GetCellSet(),
                       dataSet.GetCoordinateSystem(),
                       dataSet.GetField("pointvar"),
                       colorTable,
                       camera,
                       viskores::Range(0.0, 1.0));

    const auto colors = canvas.GetColorBuffer().ReadPortal();
    std::vector<bool> covered(static_cast<std::size_t>(SIZE));
    for (viskores::Id i = 0; i < SIZE; ++i)
    {
      const viskores::Id pixel = vertical ? i * SIZE + SIZE / 2 : SIZE / 2 * SIZE + i;
      covered[static_cast<std::size_t>(i)] = colors.Get(pixel)[3] > 0.0f;
    }
    return covered;
  };

  constexpr viskores::Id SHIFT = 20;
  for (viskores::Float32 size : { 1.0f, 6.0f })
  {
    for (viskores::Float32 position : { -0.8f, -0.4f, -0.1f, 0.1f, 0.4f })
    {
      for (bool vertical : { false, true })
      {
        const std::vector<bool> atEdge = coveredPixels(position, size, vertical);
        const std::vector<bool> inside =
          coveredPixels(position + static_cast<viskores::Float32>(SHIFT), size, vertical);
        for (viskores::Id i = 0; i < SIZE - SHIFT; ++i)
        {
          VISKORES_TEST_ASSERT(atEdge[static_cast<std::size_t>(i)] ==
                                 inside[static_cast<std::size_t>(i + SHIFT)],
                               "Wrong pixel ",
                               i,
                               " for a quad of size ",
                               size,
                               " at ",
                               position);
        }
      }
    }
  }
}

void RenderTests()
{
  TestQuadsAtCanvasEdge();

  viskores::cont::testing::MakeTestDataSet maker;

  viskores::rendering::testing::RenderTestOptions options;
  options.Mapper = viskores::rendering::testing::MapperType::GlyphScalar;
  options.AllowAnyDevice = false;
  options.ColorTable = viskores::cont::ColorTable::Preset::Inferno;

  options.GlyphType = viskores::rendering::GlyphType::Cube;
  viskores::rendering::testing::RenderTest(
    maker.Make3DUniformDataSet1(), "pointvar", "rendering/glyph_scalar/regular3D.png", options);

  options.UseVariableRadius = true;
  options.RadiusDelta = 4.0f;
  options.Radius = 0.25f;
  viskores::rendering::testing::RenderTest(maker.Make3DUniformDataSet1(),
                                           "pointvar",
                                           "rendering/glyph_scalar/variable_regular3D.png",
                                           options);

  options.GlyphType = viskores::rendering::GlyphType::Sphere;
  viskores::rendering::testing::RenderTest(maker.Make3DUniformDataSet3({ 7 }),
                                           "pointvar",
                                           "rendering/glyph_scalar/variable_spheres_regular3D.png",
                                           options);

  options.GlyphType = viskores::rendering::GlyphType::Axes;
  viskores::rendering::testing::RenderTest(maker.Make3DUniformDataSet3({ 7 }),
                                           "pointvar",
                                           "rendering/glyph_scalar/variable_axes_regular3D.png",
                                           options);

  options.GlyphType = viskores::rendering::GlyphType::Quad;
  options.Radius = 5.0f;
  options.RadiusDelta = 0.75f;
  viskores::rendering::testing::RenderTest(maker.Make3DUniformDataSet3({ 7 }),
                                           "pointvar",
                                           "rendering/glyph_scalar/variable_quads_regular3D.png",
                                           options);

  // restore defaults
  options.RadiusDelta = 0.5f;
  options.UseVariableRadius = false;
  options.GlyphType = viskores::rendering::GlyphType::Cube;

  options.RenderCells = true;
  options.Radius = 1.f;
  viskores::rendering::testing::RenderTest(
    maker.Make3DExplicitDataSet7(), "cellvar", "rendering/glyph_scalar/cells.png", options);
}

} //namespace

int UnitTestMapperGlyphScalar(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RenderTests, argc, argv);
}
