//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/Swap.h>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/DataSetBuilderExplicit.h>
#include <viskores/cont/DataSetBuilderUniform.h>
#include <viskores/cont/testing/MakeTestDataSet.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/CanvasRayTracer.h>
#include <viskores/rendering/MapperRayTracer.h>
#include <viskores/rendering/MapperWireframer.h>
#include <viskores/rendering/testing/RenderTest.h>

namespace
{

viskores::cont::DataSet Make3DUniformDataSet(viskores::Id size = 64)
{
  viskores::Float32 center = static_cast<viskores::Float32>(-size) / 2.0f;
  viskores::cont::DataSetBuilderUniform builder;
  viskores::cont::DataSet dataSet = builder.Create(viskores::Id3(size, size, size),
                                                   viskores::Vec3f_32(center, center, center),
                                                   viskores::Vec3f_32(1.0f, 1.0f, 1.0f));
  const char* fieldName = "pointvar";
  viskores::Id numValues = dataSet.GetNumberOfPoints();
  viskores::cont::ArrayHandleCounting<viskores::Float32> fieldValues(
    0.0f, 10.0f / static_cast<viskores::Float32>(numValues), numValues);
  viskores::cont::ArrayHandle<viskores::Float32> scalarField;
  viskores::cont::ArrayCopy(fieldValues, scalarField);
  dataSet.AddPointField(fieldName, scalarField);
  return dataSet;
}

viskores::cont::DataSet Make2DExplicitDataSet()
{
  viskores::cont::DataSet dataSet;
  viskores::cont::DataSetBuilderExplicit dsb;
  const int nVerts = 5;
  using CoordType = viskores::Vec3f_32;
  std::vector<CoordType> coords(nVerts);
  CoordType coordinates[nVerts] = { CoordType(0.f, 0.f, 0.f),
                                    CoordType(1.f, .5f, 0.f),
                                    CoordType(2.f, 1.f, 0.f),
                                    CoordType(3.f, 1.7f, 0.f),
                                    CoordType(4.f, 3.f, 0.f) };

  std::vector<viskores::Float32> cellVar;
  cellVar.push_back(10);
  cellVar.push_back(12);
  cellVar.push_back(13);
  cellVar.push_back(14);
  std::vector<viskores::Float32> pointVar;
  pointVar.push_back(10);
  pointVar.push_back(12);
  pointVar.push_back(13);
  pointVar.push_back(14);
  pointVar.push_back(15);
  dataSet.AddCoordinateSystem(viskores::cont::make_CoordinateSystem(
    "coordinates", coordinates, nVerts, viskores::CopyFlag::On));
  viskores::cont::CellSetSingleType<> cellSet;

  viskores::cont::ArrayHandle<viskores::Id> connectivity;
  connectivity.Allocate(8);
  auto connPortal = connectivity.WritePortal();
  connPortal.Set(0, 0);
  connPortal.Set(1, 1);

  connPortal.Set(2, 1);
  connPortal.Set(3, 2);

  connPortal.Set(4, 2);
  connPortal.Set(5, 3);

  connPortal.Set(6, 3);
  connPortal.Set(7, 4);

  cellSet.Fill(nVerts, viskores::CELL_SHAPE_LINE, 2, connectivity);
  dataSet.SetCellSet(cellSet);
  dataSet.AddPointField("pointVar", pointVar);
  dataSet.AddCellField("cellVar", cellVar);

  return dataSet;
}

// Draw the data on an empty canvas, and return for each pixel whether something was drawn.
template <typename MapperType>
std::vector<bool> Draw(const viskores::cont::DataSet& dataSet,
                       const viskores::rendering::Camera& camera,
                       viskores::Id width,
                       viskores::Id height)
{
  viskores::rendering::CanvasRayTracer canvas(width, height);
  canvas.SetBackgroundColor(viskores::rendering::Color(0.0f, 0.0f, 0.0f, 0.0f));
  canvas.Clear();

  const viskores::cont::ColorTable colorTable("inferno");
  MapperType mapper;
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
  std::vector<bool> isDrawn(static_cast<std::size_t>(width * height));
  for (viskores::Id pixel = 0; pixel < width * height; ++pixel)
  {
    isDrawn[static_cast<std::size_t>(pixel)] = colors.Get(pixel)[3] > 0.0f;
  }
  return isDrawn;
}

std::vector<bool> DrawLines(const viskores::cont::DataSet& dataSet,
                            const viskores::rendering::Camera& camera,
                            viskores::Id size)
{
  return Draw<viskores::rendering::MapperWireframer>(dataSet, camera, size, size);
}

// The lines of a 2D grid that fills the canvas are at the borders between pixels. All lines but
// the ones at the right and top edge, which are not part of the canvas, have to be visible.
void TestLinesAtPixelBorders2D()
{
  constexpr viskores::Id SIZE = 128;
  constexpr viskores::Id NUM_CELLS = 4;

  for (viskores::Float32 length : { 0.1f, 1.0f, 3.7f, 10.0f, 1000.0f })
  {
    viskores::cont::DataSet dataSet = viskores::cont::DataSetBuilderUniform::Create(
      viskores::Id2(NUM_CELLS + 1), viskores::Vec2f(0.0f), viskores::Vec2f(length / NUM_CELLS));
    dataSet.AddPointField("pointvar",
                          std::vector<viskores::Float32>((NUM_CELLS + 1) * (NUM_CELLS + 1), 0.5f));

    viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
    camera.ResetToBounds(dataSet.GetCoordinateSystem().GetBounds());
    const std::vector<bool> isLine = DrawLines(dataSet, camera, SIZE);

    for (viskores::Id y = 0; y < SIZE; ++y)
    {
      for (viskores::Id x = 0; x < SIZE; ++x)
      {
        // The right and top edge of the domain are in the last pixels of the canvas
        const bool expected = x % (SIZE / NUM_CELLS) == 0 || y % (SIZE / NUM_CELLS) == 0 ||
          x == SIZE - 1 || y == SIZE - 1;
        VISKORES_TEST_ASSERT(isLine[static_cast<std::size_t>(y * SIZE + x)] == expected,
                             "Wrong line at pixel (",
                             x,
                             ", ",
                             y,
                             ") for a domain of size ",
                             length);
      }
    }
  }
}

// The viewport of a 2D camera has the shape of the domain, so its size is often not a whole number of
// pixels. The lines still have to be in the pixels where the rays of a surface hit them.
void TestLinesInFractionalViewport2D()
{
  constexpr viskores::Id SIZE = 128;
  constexpr viskores::Id NUM_CELLS = 7;

  for (viskores::Float32 height : { 0.61f, 0.63f, 0.7f, 0.93f })
  {
    for (bool transposed : { false, true })
    {
      // Lines at the borders of the cells of a domain with the size 1 x height, or height x 1
      viskores::Id2 dims(2, NUM_CELLS + 1);
      viskores::Vec2f spacing(1.0f, height / static_cast<viskores::Float32>(NUM_CELLS));
      if (transposed)
      {
        viskores::Swap(dims[0], dims[1]);
        viskores::Swap(spacing[0], spacing[1]);
      }
      viskores::cont::DataSet dataSet =
        viskores::cont::DataSetBuilderUniform::Create(dims, viskores::Vec2f(0.0f), spacing);
      dataSet.AddPointField(
        "pointvar",
        std::vector<viskores::Float32>(static_cast<std::size_t>(dims[0] * dims[1]), 0.5f));

      viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
      camera.ResetToBounds(dataSet.GetCoordinateSystem().GetBounds());
      const std::vector<bool> isLine = DrawLines(dataSet, camera, SIZE);

      // The rays start in the first whole pixel of the viewport, which is centered on the canvas
      const viskores::Float32 canvasSize = static_cast<viskores::Float32>(SIZE);
      const viskores::Float32 viewportSize = height * canvasSize;
      const viskores::Float32 firstPixel = viskores::Floor((canvasSize - viewportSize) / 2.0f);
      std::vector<bool> expected(static_cast<std::size_t>(SIZE), false);
      for (viskores::Id line = 0; line < NUM_CELLS; ++line)
      {
        const viskores::Float32 position = viewportSize * static_cast<viskores::Float32>(line) /
          static_cast<viskores::Float32>(NUM_CELLS);
        expected[static_cast<std::size_t>(firstPixel + viskores::Floor(position))] = true;
      }

      // The line at the end of the viewport can be in the next pixel, which has no rays
      const viskores::Id end =
        static_cast<viskores::Id>(firstPixel + viskores::Floor(viewportSize));
      for (viskores::Id i = 0; i < end; ++i)
      {
        const viskores::Id pixel = transposed ? SIZE / 2 * SIZE + i : i * SIZE + SIZE / 2;
        VISKORES_TEST_ASSERT(isLine[static_cast<std::size_t>(pixel)] ==
                               expected[static_cast<std::size_t>(i)],
                             "Wrong line at pixel ",
                             i,
                             " for a domain with the aspect ratio ",
                             height);
      }
    }
  }
}

// The lines at the end of the domain have to be next to the surface, or at the end of the canvas.
void TestLinesAtEndOfSurface2D()
{
  constexpr viskores::Id WIDTH = 1024;
  constexpr viskores::Id HEIGHT = 768;

  // The width of the viewport is 895.99994 and 1023.99994 for the first two, due to rounding errors
  for (const viskores::Vec2f_32& size : { viskores::Vec2f_32(1.4f, 1.2f),
                                          viskores::Vec2f_32(3.6f, 2.7f),
                                          viskores::Vec2f_32(4.0f, 3.0f),
                                          viskores::Vec2f_32(1.0f, 0.63f),
                                          viskores::Vec2f_32(0.63f, 1.0f) })
  {
    viskores::cont::DataSet dataSet = viskores::cont::DataSetBuilderUniform::Create(
      viskores::Id2(2), viskores::Vec2f(0.0f), viskores::Vec2f(size));
    dataSet.AddPointField("pointvar", std::vector<viskores::Float32>(4, 0.5f));

    viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
    camera.ResetToBounds(dataSet.GetCoordinateSystem().GetBounds());
    const std::vector<bool> isSurface =
      Draw<viskores::rendering::MapperRayTracer>(dataSet, camera, WIDTH, HEIGHT);
    const std::vector<bool> isLine =
      Draw<viskores::rendering::MapperWireframer>(dataSet, camera, WIDTH, HEIGHT);

    for (bool vertical : { false, true })
    {
      // The first and last pixel in a row or column that is not on the diagonal of the cell
      const viskores::Id length = vertical ? HEIGHT : WIDTH;
      auto findEnds = [&](const std::vector<bool>& isDrawn)
      {
        viskores::Id2 ends(length, -1);
        for (viskores::Id i = 0; i < length; ++i)
        {
          const viskores::Id pixel = vertical ? i * WIDTH + WIDTH / 2 : HEIGHT / 2 * WIDTH + i;
          if (isDrawn[static_cast<std::size_t>(pixel)])
          {
            ends[0] = viskores::Min(ends[0], i);
            ends[1] = i;
          }
        }
        return ends;
      };
      const viskores::Id2 surface = findEnds(isSurface);
      const viskores::Id2 lines = findEnds(isLine);
      VISKORES_TEST_ASSERT(lines[0] == surface[0], "Wrong first line for a domain of ", size);
      VISKORES_TEST_ASSERT(lines[1] == viskores::Min(surface[1] + 1, length - 1),
                           "The surface ends at ",
                           surface[1],
                           " and the last line is at ",
                           lines[1],
                           " for a domain of ",
                           size);
    }
  }
}

// The rounding errors are large if the domain is small compared to its distance from the origin. The
// lines still have to be in the pixels that contain them, and the edges have to be on the canvas.
void TestLinesFarFromOrigin2D()
{
  struct TestCase
  {
    viskores::Float32 Origin;
    viskores::Float32 Length;
    viskores::Id Size;
  };
  // The lines inside of the domain are at least 0.1 pixels away from the border of a pixel
  constexpr viskores::Id NUM_CELLS = 7;

  for (const TestCase& test : { TestCase{ 1000.3f, 3.7f, 512 },
                                { 100.7f, 0.1f, 512 },
                                { -37.3f, 0.7f, 4096 },
                                { 1003.7f, 0.93f, 512 },
                                { -5021.3f, 11.3f, 1024 } })
  {
    viskores::cont::DataSet dataSet = viskores::cont::DataSetBuilderUniform::Create(
      viskores::Id2(NUM_CELLS + 1),
      viskores::Vec2f(test.Origin),
      viskores::Vec2f(test.Length / static_cast<viskores::Float32>(NUM_CELLS)));
    dataSet.AddPointField("pointvar",
                          std::vector<viskores::Float32>((NUM_CELLS + 1) * (NUM_CELLS + 1), 0.5f));

    viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::TwoD);
    camera.ResetToBounds(dataSet.GetCoordinateSystem().GetBounds());
    const std::vector<bool> isLine = DrawLines(dataSet, camera, test.Size);

    std::vector<bool> expected(static_cast<std::size_t>(test.Size), false);
    for (viskores::Id line = 0; line < NUM_CELLS; ++line)
    {
      expected[static_cast<std::size_t>(line * test.Size / NUM_CELLS)] = true;
    }
    expected.back() = true;

    // Look at a row and a column between two lines of the other direction
    const viskores::Id between = test.Size / (2 * NUM_CELLS);
    for (viskores::Id i = 0; i < test.Size; ++i)
    {
      VISKORES_TEST_ASSERT(isLine[static_cast<std::size_t>(between * test.Size + i)] ==
                             expected[static_cast<std::size_t>(i)],
                           "Wrong vertical line at pixel ",
                           i,
                           " for a domain at ",
                           test.Origin);
      VISKORES_TEST_ASSERT(isLine[static_cast<std::size_t>(i * test.Size + between)] ==
                             expected[static_cast<std::size_t>(i)],
                           "Wrong horizontal line at pixel ",
                           i,
                           " for a domain at ",
                           test.Origin);
    }
  }
}

// A vertical line through the point a 3D camera looks at is at the border between two pixels. It
// has to be in the same column for all camera positions.
void TestLineAtPixelBorder3D()
{
  constexpr viskores::Id SIZE = 128;
  const viskores::Vec3f_32 center(0.3f, 0.7f, 0.4f);

  // a triangle without area is drawn as a line
  const std::vector<viskores::Vec3f_32> points{ center - viskores::Vec3f_32(0.0f, 0.0f, 1.0f),
                                                center + viskores::Vec3f_32(0.0f, 0.0f, 1.0f),
                                                center + viskores::Vec3f_32(0.0f, 0.0f, 1.0f) };
  viskores::cont::DataSet dataSet = viskores::cont::DataSetBuilderExplicit::Create(
    points,
    std::vector<viskores::UInt8>{ viskores::CELL_SHAPE_TRIANGLE },
    std::vector<viskores::IdComponent>{ 3 },
    std::vector<viskores::Id>{ 0, 1, 2 });
  dataSet.AddPointField("pointvar", std::vector<viskores::Float32>(3, 0.5f));

  for (viskores::Id azimuth = 0; azimuth < 360; azimuth += 5)
  {
    for (viskores::Id elevation = -60; elevation <= 60; elevation += 15)
    {
      const viskores::Float32 a =
        static_cast<viskores::Float32>(azimuth) * viskores::Pi_180<viskores::Float32>();
      const viskores::Float32 e =
        static_cast<viskores::Float32>(elevation) * viskores::Pi_180<viskores::Float32>();
      viskores::rendering::Camera camera(viskores::rendering::Camera::Mode::ThreeD);
      camera.SetLookAt(center);
      camera.SetPosition(center +
                         5.0f *
                           viskores::Vec3f_32(viskores::Cos(e) * viskores::Cos(a),
                                              viskores::Cos(e) * viskores::Sin(a),
                                              viskores::Sin(e)));
      camera.SetViewUp(viskores::Vec3f_32(0.0f, 0.0f, 1.0f));
      camera.SetFieldOfView(40.0f);
      camera.SetClippingRange(0.5f, 50.0f);
      const std::vector<bool> isLine = DrawLines(dataSet, camera, SIZE);

      viskores::Id numLinePixels = 0;
      for (viskores::Id pixel = 0; pixel < SIZE * SIZE; ++pixel)
      {
        if (isLine[static_cast<std::size_t>(pixel)])
        {
          ++numLinePixels;
          VISKORES_TEST_ASSERT(pixel % SIZE == SIZE / 2,
                               "Wrong column ",
                               pixel % SIZE,
                               " for azimuth ",
                               azimuth,
                               " and elevation ",
                               elevation);
        }
      }
      VISKORES_TEST_ASSERT(numLinePixels > 0, "Expected a visible line");
    }
  }
}

void RenderTests()
{
  TestLinesAtPixelBorders2D();
  TestLinesInFractionalViewport2D();
  TestLinesAtEndOfSurface2D();
  TestLinesFarFromOrigin2D();
  TestLineAtPixelBorder3D();

  viskores::cont::testing::MakeTestDataSet maker;

  {
    viskores::rendering::testing::RenderTestOptions testOptions;
    testOptions.Mapper = viskores::rendering::testing::MapperType::Wireframer;
    testOptions.Colors = { viskores::rendering::Color::black };
    testOptions.AllowAnyDevice = false;

    viskores::rendering::testing::RenderTest(
      maker.Make3DRegularDataSet0(), "pointvar", "rendering/wireframer/wf_reg3D.png", testOptions);
    viskores::rendering::testing::RenderTest(maker.Make3DRectilinearDataSet0(),
                                             "pointvar",
                                             "rendering/wireframer/wf_rect3D.png",
                                             testOptions);
    testOptions.ViewDimension = 2;
    viskores::rendering::testing::RenderTest(
      Make2DExplicitDataSet(), "cellVar", "rendering/wireframer/wf_lines2D.png", testOptions);
  }

  // These tests are very fickle on multiple machines and on different devices
  // Need to boost the maximum number of allowable error pixels manually
  {
    viskores::rendering::testing::RenderTestOptions testOptions;
    testOptions.Mapper = viskores::rendering::testing::MapperType::Wireframer;
    testOptions.Colors = { viskores::rendering::Color::black };
    testOptions.AllowAnyDevice = false;
    viskores::rendering::testing::RenderTest(
      Make3DUniformDataSet(16), "pointvar", "rendering/wireframer/wf_uniform3D.png", testOptions);
    viskores::rendering::testing::RenderTest(maker.Make3DExplicitDataSet4(),
                                             "pointvar",
                                             "rendering/wireframer/wf_expl3D.png",
                                             testOptions);
  }

  //
  // Test the 1D cell set line plot with multiple lines
  //
  {
    viskores::rendering::testing::RenderTestOptions testOptions;
    testOptions.ViewDimension = 1;
    testOptions.Mapper = viskores::rendering::testing::MapperType::Wireframer;
    testOptions.Colors = { viskores::rendering::Color::red, viskores::rendering::Color::green };
    testOptions.AllowAnyDevice = false;

    viskores::cont::DataSet dataSet0 = maker.Make1DUniformDataSet0();
    viskores::rendering::testing::RenderTest(
      { { dataSet0, "pointvar" }, { dataSet0, "pointvar2" } },
      "rendering/wireframer/wf_lines1D.png",
      testOptions);

    //test log y and title
    testOptions.LogY = true;
    testOptions.Title = "1D Test Plot";
    viskores::cont::DataSet dataSet1 = maker.Make1DUniformDataSet1();
    viskores::rendering::testing::RenderTest(
      dataSet1, "pointvar", "rendering/wireframer/wf_linesLogY1D.png", testOptions);
  }
}

} //namespace

int UnitTestMapperWireframer(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RenderTests, argc, argv);
}
