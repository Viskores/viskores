//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================


#include <viskores/rendering/ScalarRenderer.h>

#include <viskores/BinaryOperators.h>
#include <viskores/cont/Algorithm.h>
#include <viskores/cont/ArrayGetValues.h>
#include <viskores/cont/Timer.h>
#include <viskores/cont/TryExecute.h>

#include <viskores/rendering/raytracing/Camera.h>
#include <viskores/rendering/raytracing/Logger.h>
#include <viskores/rendering/raytracing/RayOperations.h>
#include <viskores/rendering/raytracing/ScalarRenderer.h>
#include <viskores/rendering/raytracing/SphereExtractor.h>
#include <viskores/rendering/raytracing/SphereIntersector.h>
#include <viskores/rendering/raytracing/TriangleExtractor.h>

#include <cstddef>

namespace viskores
{
namespace rendering
{

struct ScalarRenderer::InternalsType
{
  bool ValidDataSet = false;
  viskores::Int32 Width = 1024;
  viskores::Int32 Height = 1024;
  viskores::Float32 DefaultValue = viskores::Nan32();
  viskores::cont::DataSet DataSet;
  viskores::rendering::raytracing::ScalarRenderer Tracer;
  viskores::Bounds ShapeBounds;
};

ScalarRenderer::ScalarRenderer()
  : Internals(std::make_unique<InternalsType>())
{
}

ScalarRenderer::ScalarRenderer(ScalarRenderer&&) noexcept = default;
ScalarRenderer& ScalarRenderer::operator=(ScalarRenderer&&) noexcept = default;
ScalarRenderer::~ScalarRenderer() = default;

void ScalarRenderer::SetWidth(viskores::Int32 width)
{
  if (width < 1)
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: width must be greater than 0");
  }
  Internals->Width = width;
}

void ScalarRenderer::SetDefaultValue(viskores::Float32 value)
{
  Internals->DefaultValue = value;
}

void ScalarRenderer::SetLightPosition(const viskores::Vec3f_32& lightPosition)
{
  this->Internals->Tracer.SetLightPosition(lightPosition);
}

viskores::Vec3f_32 ScalarRenderer::GetLightPosition() const
{
  return this->Internals->Tracer.GetLightPosition();
}

void ScalarRenderer::SetHeight(viskores::Int32 height)
{
  if (height < 1)
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: height must be greater than 0");
  }
  Internals->Height = height;
}

void ScalarRenderer::SetInput(viskores::cont::DataSet& dataSet)
{
  this->Internals->DataSet = dataSet;
  this->Internals->ValidDataSet = true;

  raytracing::TriangleExtractor triExtractor;
  viskores::cont::UnknownCellSet cellSet = this->Internals->DataSet.GetCellSet();
  viskores::cont::CoordinateSystem coords = this->Internals->DataSet.GetCoordinateSystem();
  triExtractor.ExtractCells(cellSet, dataSet.GetGhostCellField());

  if (triExtractor.GetNumberOfTriangles() > 0)
  {
    auto triIntersector = std::make_unique<raytracing::TriangleIntersector>();
    triIntersector->SetData(coords, triExtractor.GetTriangles());
    this->Internals->ShapeBounds = triIntersector->GetShapeBounds();
    this->Internals->Tracer.SetShapeIntersector(std::move(triIntersector));
  }
  else
  {
    // Do not keep the triangles of an earlier input: without triangles, there is nothing
    // to render, and Render throws.
    this->Internals->ShapeBounds = viskores::Bounds();
    this->Internals->Tracer.SetShapeIntersector(std::unique_ptr<raytracing::ShapeIntersector>());
  }
}

ScalarRenderer::Result ScalarRenderer::Render(const viskores::rendering::Camera& camera)
{
  if (!Internals->ValidDataSet)
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: input never set");
  }

  // Create rays
  viskores::rendering::raytracing::Camera cam =
    camera.CreateRaytracingCamera(this->Internals->Width, this->Internals->Height);

  // FIXME: rays are created with an unused Buffers.at(0), that ChannelBuffer
  //  also has wrong number of channels, thus allocates memory that is wasted.
  viskores::rendering::raytracing::Ray<viskores::Float32> rays;
  cam.CreateRays(rays, this->Internals->ShapeBounds);
  rays.Buffers.at(0).InitConst(0.f);

  return this->RenderRays(rays, &cam);
}

ScalarRenderer::Result ScalarRenderer::Render(
  viskores::rendering::raytracing::Ray<viskores::Float32>& rays)
{
  // The rays write their values to the pixels of the image of this renderer: reject pixel
  // indices outside of it, instead of writing past its end.
  if (rays.PixelIdx.GetNumberOfValues() != rays.NumRays)
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: the rays need one pixel index per ray");
  }
  if (rays.NumRays > 0)
  {
    const viskores::Id numPixels = static_cast<viskores::Id>(this->Internals->Width) *
      static_cast<viskores::Id>(this->Internals->Height);
    const viskores::Vec<viskores::Id, 2> pixelRange = viskores::cont::Algorithm::Reduce(
      rays.PixelIdx,
      viskores::Vec<viskores::Id, 2>(viskores::cont::ArrayGetValue(0, rays.PixelIdx)),
      viskores::MinAndMax<viskores::Id>());
    if (pixelRange[0] < 0 || pixelRange[1] >= numPixels)
    {
      throw viskores::cont::ErrorBadValue(
        "ScalarRenderer: the pixel indices of the rays must be in the image of the width and "
        "height of the renderer");
    }
  }

  return this->RenderRays(rays, nullptr);
}

ScalarRenderer::Result ScalarRenderer::RenderRays(
  viskores::rendering::raytracing::Ray<viskores::Float32>& rays,
  viskores::rendering::raytracing::Camera* camera)
{
  if (!Internals->ValidDataSet)
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: input never set");
  }

  raytracing::Logger* logger = raytracing::Logger::GetInstance();
  logger->OpenLogEntry("scalar_render");
  viskores::cont::Timer tot_timer;
  tot_timer.Start();
  viskores::cont::Timer timer;
  timer.Start();

  // Keep the rays of the caller, so that rendering the same rays again gives the same
  // result:
  // - The render adds a buffer for each field, and for the shading, to the rays. The result
  //   holds these buffers only, not the buffers of the caller, and they are removed from the
  //   rays again, so that each field is in the result once.
  // - The render shortens the maximum distance of each ray to its hit, so that a render of
  //   the same rays again would miss everything. It renders a copy of the maximum distances.
  const std::size_t numCallerBuffers = rays.Buffers.size();
  const viskores::cont::ArrayHandle<viskores::Float32> callerMaxDistance = rays.MaxDistance;
  rays.MaxDistance = viskores::cont::ArrayHandle<viskores::Float32>();
  viskores::cont::Algorithm::Copy(callerMaxDistance, rays.MaxDistance);
  const auto restoreCallerRays = [&rays, numCallerBuffers, callerMaxDistance]()
  {
    rays.Buffers.erase(rays.Buffers.begin() + static_cast<std::ptrdiff_t>(numCallerBuffers),
                       rays.Buffers.end());
    rays.MaxDistance = callerMaxDistance;
  };

  Result result;
  try
  {
    // add fields, without the fields of an earlier render
    this->Internals->Tracer.ClearFields();
    const viskores::Id numFields = this->Internals->DataSet.GetNumberOfFields();
    std::map<std::string, viskores::Range> rangeMap;
    for (viskores::Id i = 0; i < numFields; ++i)
    {
      const auto& field = this->Internals->DataSet.GetField(i);
      // Only fields on the points or the cells have values at the surface, e.g., a field of
      // the whole data set has none.
      const bool onSurface = field.IsPointField() || field.IsCellField();
      if (onSurface && field.GetData().GetNumberOfComponents() == 1)
      {
        auto ranges = field.GetRange();
        rangeMap[field.GetName()] = ranges.ReadPortal().Get(0);
        this->Internals->Tracer.AddField(field);
      }
    }

    if (camera != nullptr)
    {
      this->Internals->Tracer.Render(rays, Internals->DefaultValue, *camera);
    }
    else
    {
      this->Internals->Tracer.Render(rays, Internals->DefaultValue);
    }

    using ArrayF32 = viskores::cont::ArrayHandle<viskores::Float32>;
    std::vector<ArrayF32> res;
    std::vector<std::string> names;
    const size_t numBuffers = rays.Buffers.size();
    viskores::Id expandSize =
      static_cast<viskores::Id>(Internals->Width) * static_cast<viskores::Id>(Internals->Height);

    for (size_t i = numCallerBuffers; i < numBuffers; ++i)
    {
      raytracing::ChannelBuffer<viskores::Float32> buffer = rays.Buffers[i];
      raytracing::ChannelBuffer<viskores::Float32> expanded =
        buffer.ExpandBuffer(rays.PixelIdx, expandSize, Internals->DefaultValue);
      res.push_back(expanded.Buffer);
      names.push_back(buffer.GetName());
    }

    raytracing::ChannelBuffer<viskores::Float32> depthChannel(1, rays.NumRays);
    depthChannel.Buffer = rays.Distance;
    raytracing::ChannelBuffer<viskores::Float32> depthExpanded =
      depthChannel.ExpandBuffer(rays.PixelIdx, expandSize, Internals->DefaultValue);

    result.Width = Internals->Width;
    result.Height = Internals->Height;
    result.Scalars = res;
    result.ScalarNames = names;
    result.Ranges = rangeMap;
    result.Depths = depthExpanded.Buffer;
  }
  catch (...)
  {
    // keep the rays of the caller and the entries of the logger as they were
    restoreCallerRays();
    logger->CloseLogEntry(tot_timer.GetElapsedTime());
    throw;
  }
  restoreCallerRays();

  viskores::Float64 time = timer.GetElapsedTime();
  logger->AddLogData("write_to_canvas", time);
  time = tot_timer.GetElapsedTime();
  logger->CloseLogEntry(time);

  return result;
}

viskores::cont::DataSet ScalarRenderer::Result::ToDataSet()
{
  if (Scalars.empty())
  {
    throw viskores::cont::ErrorBadValue("ScalarRenderer: result empty");
  }

  VISKORES_ASSERT(Width > 0);
  VISKORES_ASSERT(Height > 0);

  viskores::cont::DataSet result;
  viskores::Vec<viskores::Float32, 3> origin(0.f, 0.f, 0.f);
  viskores::Vec<viskores::Float32, 3> spacing(1.f, 1.f, 1.f);
  viskores::Id3 dims(Width + 1, Height + 1, 1);
  result.AddCoordinateSystem(viskores::cont::CoordinateSystem("coords", dims, origin, spacing));
  viskores::Id2 dims2(dims[0], dims[1]);
  viskores::cont::CellSetStructured<2> resCellSet;
  resCellSet.SetPointDimensions(dims2);
  result.SetCellSet(resCellSet);

  const size_t fieldSize = Scalars.size();
  for (size_t i = 0; i < fieldSize; ++i)
  {
    result.AddField(
      viskores::cont::Field(ScalarNames[i], viskores::cont::Field::Association::Cells, Scalars[i]));
  }

  result.AddField(
    viskores::cont::Field("depth", viskores::cont::Field::Association::Cells, Depths));

  return result;
}
}
} // viskores::rendering
