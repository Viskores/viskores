##============================================================================
##  The contents of this file are covered by the Viskores license. See
##  LICENSE.txt for details.
##
##  By contributing to this file, all contributors agree to the Developer
##  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
##============================================================================


viskores_declare_headers(${headers})

set(unit_tests
  RenderTestAlternateCoordinates.cxx
  UnitTestCanvas.cxx
  UnitTestMapperConnectivity.cxx
  UnitTestMultiMapper.cxx
  #UnitTestMapperCylinders.cxx
  UnitTestMapperPoints.cxx
  UnitTestMapperQuads.cxx
  UnitTestMapperRayTracer.cxx
  UnitTestRayTracingTexture.cxx
  UnitTestRayTracingBVH.cxx
  UnitTestMapperWireframer.cxx
  UnitTestMapperVolume.cxx
  UnitTestScalarRenderer.cxx
  UnitTestMapperGlyphScalar.cxx
  UnitTestMapperGlyphVector.cxx
)

set(unit_tests_device
  UnitTestRayTracingTriangleIntersections.cxx
  UnitTestRayTracingBuffer.cxx
)

viskores_unit_tests(SOURCES ${unit_tests} DEVICE_SOURCES ${unit_tests_device})

if (Viskores_ENABLE_MPI)
  viskores_unit_tests(MPI SOURCES UnitTestDistributedSurfaceCompositor.cxx)
  target_compile_definitions(UnitTests_viskores_rendering_testing_mpi PRIVATE VISKORES_TEST_RAW_MPI)
  target_link_libraries(UnitTests_viskores_rendering_testing_mpi PRIVATE MPI::MPI_CXX)
endif()
