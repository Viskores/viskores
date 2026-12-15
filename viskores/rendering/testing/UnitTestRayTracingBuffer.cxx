//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <viskores/cont/ErrorBadValue.h>
#include <viskores/cont/testing/Testing.h>
#include <viskores/rendering/raytracing/ChannelBuffer.h>
#include <viskores/rendering/raytracing/ChannelBufferOperations.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayOperations.h>

#include <limits>

namespace
{

template <typename Function>
void ExpectBadValue(Function function, const char* message)
{
  bool caught = false;
  try
  {
    function();
  }
  catch (const viskores::cont::ErrorBadValue&)
  {
    caught = true;
  }
  VISKORES_TEST_ASSERT(caught, message);
}

void TestChannelBufferSizeValidation()
{
  using Buffer = viskores::rendering::raytracing::ChannelBuffer<viskores::Float32>;
  Buffer buffer(2, 3);
  VISKORES_TEST_ASSERT(buffer.GetBufferLength() == 6,
                       "Channel buffer length should include channels");

  ExpectBadValue([] { Buffer invalid(0, 1); }, "Channel buffers must have at least one channel");
  ExpectBadValue([] { Buffer invalid(2, -1); }, "Channel buffers must reject negative sizes");
  ExpectBadValue([&] { buffer.SetNumChannels(0); }, "Channel buffers must reject zero channels");
  ExpectBadValue([&] { buffer.Resize(-1); }, "Channel buffers must reject negative resize sizes");

  // This size is representable; multiplying by two must fail before allocation is attempted.
  const viskores::Id overflowingSize = std::numeric_limits<viskores::Id>::max() / 2 + 1;
  ExpectBadValue([&] { Buffer invalid(2, overflowingSize); },
                 "Channel buffer allocation length must not overflow Id");

  VISKORES_TEST_ASSERT(buffer.GetSize() == 3 && buffer.GetBufferLength() == 6,
                       "Rejected channel buffer changes must preserve the original size");
}

void TestChannelBufferCompactionValidation()
{
  using namespace viskores::rendering::raytracing;
  ChannelBuffer<viskores::Float32> buffer(2, 3);
  viskores::cont::ArrayHandle<viskores::UInt8> masks;
  masks.Allocate(2);

  // A mask shorter than the input would make the scan offsets invalid for compaction.
  ExpectBadValue([&] { ChannelBufferOperations::Compact(buffer, masks, 1); },
                 "Channel buffer compaction masks must match the buffer size");

  masks.Allocate(3);
  // Compaction can retain at most one output for each input value.
  ExpectBadValue([&] { ChannelBufferOperations::Compact(buffer, masks, 4); },
                 "Channel buffer compaction output cannot exceed the buffer size");
}

void TestRayResizeValidation()
{
  using namespace viskores::rendering::raytracing;
  Ray<viskores::Float32> rays;

  ExpectBadValue([&] { RayOperations::Resize(rays, -1); }, "Ray resize must reject negative sizes");

  const viskores::Id channels = rays.Buffers[0].GetNumChannels();
  // Exercise the channel-length overflow guard without requesting a huge allocation.
  const viskores::Id overflowingSize = std::numeric_limits<viskores::Id>::max() / channels + 1;
  ExpectBadValue([&] { RayOperations::Resize(rays, overflowingSize); },
                 "Ray resize must reject channel buffer length overflow");
  // Validation must happen before the ray's recorded size changes.
  VISKORES_TEST_ASSERT(rays.NumRays == 0, "Rejected ray resize must preserve the ray count");
}

void RunTests()
{
  TestChannelBufferSizeValidation();
  TestChannelBufferCompactionValidation();
  TestRayResizeValidation();
}

} // namespace

int UnitTestRayTracingBuffer(int argc, char* argv[])
{
  return viskores::cont::testing::Testing::Run(RunTests, argc, argv);
}
