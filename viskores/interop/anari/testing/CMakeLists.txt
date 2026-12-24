##============================================================================
##  The contents of this file are covered by the Viskores license. See
##  LICENSE.txt for details.
##
##  By contributing to this file, all contributors agree to the Developer
##  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
##============================================================================


viskores_unit_tests(
DEVICE_SOURCES
  UnitTestANARIWarpedHexVolume.cxx
  UnitTestANARIWedgeVolume.cxx
  UnitTestANARIPyramidVolume.cxx
  UnitTestANARIMixedVolume.cxx
  UnitTestANARIGhostVolume.cxx
  UnitTestANARIRectilinearVolume.cxx
SOURCES
  UnitTestANARIMPIDevice.cxx
  UnitTestANARIAscentFixtures.cxx
  UnitTestANARICamera.cxx
  UnitTestANARIDepth.cxx
  UnitTestANARIRenderImages.cxx
  UnitTestANARIVolumeSampling.cxx
  UnitTestANARITetraVolume.cxx
  UnitTestANARIHexVolume.cxx
  UnitTestANARIInstances.cxx
  UnitTestANARIMapperGlyphs.cxx
  UnitTestANARIMapperPoints.cxx
  UnitTestANARIMapperTriangles.cxx
  UnitTestANARIMapperVolume.cxx
  UnitTestANARIGeometryCylinder.cxx
  UnitTestANARIGeometryQuad.cxx
  UnitTestANARIGeometrySphere.cxx
  UnitTestANARISamplerImage2D.cxx
  UnitTestANARIScene.cxx
  )

add_test(NAME UnitTestANARIAutomaticAMRSerial
  COMMAND $<TARGET_FILE:UnitTests_viskores_interop_anari_testing> UnitTestANARIRectilinearVolume
    --auto-amr --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR})
set_tests_properties(UnitTestANARIAutomaticAMRSerial PROPERTIES RUN_SERIAL TRUE TIMEOUT 180 SKIP_RETURN_CODE 255)

# Reuse the rectilinear/hex reference harness for uniform ghost-mask tests.
add_test(NAME UnitTestANARIStructuredGhostVolume
  COMMAND $<TARGET_FILE:UnitTests_viskores_interop_anari_testing> UnitTestANARIRectilinearVolume
    --structured-ghosts --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR})
set_tests_properties(UnitTestANARIStructuredGhostVolume PROPERTIES RUN_SERIAL TRUE TIMEOUT 180 SKIP_RETURN_CODE 255)

if (Viskores_ENABLE_MPI)
  viskores_unit_tests(MPI BACKEND serial
    SOURCES UnitTestANARIMPIExtension.cxx UnitTestANARIMPIDevice.cxx UnitTestANARIMPIOpaque.cxx UnitTestANARIMPIVolume.cxx UnitTestANARIMPIHexVolume.cxx
      UnitTestANARIMPIWarpedHexVolume.cxx UnitTestANARIMPIWedgeVolume.cxx UnitTestANARIMPIPyramidVolume.cxx UnitTestANARIMPIMixedVolume.cxx UnitTestANARIMPIGhostVolume.cxx UnitTestANARIMPIRectilinearVolume.cxx
    DEVICE_SOURCES UnitTestANARIMPITetraVolume.cxx)
  set_tests_properties(UnitTestANARIMPIExtension_mpi PROPERTIES PROCESSORS 3 TIMEOUT 180)
  foreach(ranks 1 2 3)
    add_test(NAME UnitTestANARIMPIExtension_${ranks}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIExtension
        --viskores-device=serial ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIExtension_${ranks} PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180 SKIP_RETURN_CODE 255)
  endforeach()
  foreach(threadMode single serialized multiple)
    add_test(NAME UnitTestANARIMPIExtension_${threadMode}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} 2 ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIExtension
        --mpi-${threadMode} --viskores-device=serial ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIExtension_${threadMode} PROPERTIES
      PROCESSORS 2 RUN_SERIAL TRUE TIMEOUT 180 SKIP_RETURN_CODE 255)
  endforeach()
  add_test(NAME UnitTestANARIMPIDeviceLifecycle
    COMMAND $<TARGET_FILE:UnitTests_viskores_interop_anari_testing> UnitTestANARIMPIDevice
      --mpi-lifecycle --viskores-device=serial)
  set_tests_properties(UnitTestANARIMPIDeviceLifecycle PROPERTIES RUN_SERIAL TRUE TIMEOUT 120 SKIP_RETURN_CODE 255)
  set_tests_properties(UnitTestANARIMPIDevice_mpi PROPERTIES PROCESSORS 3 TIMEOUT 120)
  foreach(ranks 1 2 3)
    add_test(NAME UnitTestANARIMPIDevice_${ranks}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIDevice
        --viskores-device=serial ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIDevice_${ranks} PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 120 SKIP_RETURN_CODE 255)
  endforeach()
  foreach(ranks 1 2 3)
    add_test(NAME UnitTestANARIMPIStructuredGhostVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIRectilinearVolume
        --structured-ghosts --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIStructuredGhostVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 240)
  endforeach()
  foreach(ranks 1 2 3)
    add_test(NAME UnitTestANARIAMRScalability_${ranks}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIRectilinearVolume
        --amr-cache-checks --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIAMRScalability_${ranks} PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 600)
  endforeach()
  foreach(amrMode serial 1 2 3)
    if(amrMode STREQUAL "serial")
      set(amrRanks 1)
      set(amrFlag --amr-serial)
    else()
      set(amrRanks ${amrMode})
      set(amrFlag --amr)
    endif()
    add_test(NAME UnitTestANARIAMRCoverage_${amrMode}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${amrRanks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIRectilinearVolume
        ${amrFlag} --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIAMRCoverage_${amrMode} PROPERTIES
      PROCESSORS ${amrRanks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(amrMode serial 1 2 3)
    if(amrMode STREQUAL "serial")
      set(amrRanks 1)
      set(amrFlag --auto-amr-serial)
    else()
      set(amrRanks ${amrMode})
      set(amrFlag --auto-amr)
    endif()
    add_test(NAME UnitTestANARIAutomaticAMR_${amrMode}
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${amrRanks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIRectilinearVolume
        ${amrFlag} --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIAutomaticAMR_${amrMode} PROPERTIES
      PROCESSORS ${amrRanks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  set_tests_properties(UnitTestANARIMPIOpaque_mpi PROPERTIES
    PROCESSORS 3 ENVIRONMENT "VISKORES_TEST_ANARI_OPAQUE_REFERENCE=1")
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIOpaque_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIOpaque
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIOpaque_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  set_tests_properties(UnitTestANARIMPIVolume_mpi PROPERTIES PROCESSORS 3)
  set_tests_properties(UnitTestANARIMPITetraVolume_mpi PROPERTIES PROCESSORS 3)
  set_tests_properties(UnitTestANARIMPIHexVolume_mpi PROPERTIES PROCESSORS 3)
  set_tests_properties(UnitTestANARIMPIWarpedHexVolume_mpi PROPERTIES PROCESSORS 3 TIMEOUT 180)
  set_tests_properties(UnitTestANARIMPIWedgeVolume_mpi PROPERTIES PROCESSORS 3 TIMEOUT 180)
  set_tests_properties(UnitTestANARIMPIPyramidVolume_mpi PROPERTIES PROCESSORS 3 TIMEOUT 180)
  set_tests_properties(UnitTestANARIMPIMixedVolume_mpi PROPERTIES
    PROCESSORS 3 TIMEOUT 180 ENVIRONMENT "VISKORES_TEST_ANARI_VOLUME_REFERENCE=1")
  set_tests_properties(UnitTestANARIMPIGhostVolume_mpi PROPERTIES PROCESSORS 3 TIMEOUT 180)
  set_tests_properties(UnitTestANARIMPIRectilinearVolume_mpi PROPERTIES PROCESSORS 3 TIMEOUT 240)
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIRectilinearVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIRectilinearVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIRectilinearVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 240)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIGhostVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIGhostVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIGhostVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIMixedVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIMixedVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIMixedVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180
      ENVIRONMENT "VISKORES_TEST_ANARI_VOLUME_REFERENCE=1")
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIPyramidVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIPyramidVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIPyramidVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIWedgeVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIWedgeVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIWedgeVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIWarpedHexVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIWarpedHexVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIWarpedHexVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPIHexVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPIHexVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPIHexVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
  foreach(ranks 1 2)
    add_test(NAME UnitTestANARIMPITetraVolume_${ranks}_ranks
      COMMAND ${MPIEXEC} ${MPIEXEC_NUMPROC_FLAG} ${ranks} ${MPIEXEC_PREFLAGS}
        $<TARGET_FILE:UnitTests_viskores_interop_anari_testing_mpi> UnitTestANARIMPITetraVolume
        --viskores-device=serial --viskores-write-dir=${Viskores_BINARY_DIR}
        ${MPIEXEC_POSTFLAGS})
    set_tests_properties(UnitTestANARIMPITetraVolume_${ranks}_ranks PROPERTIES
      PROCESSORS ${ranks} RUN_SERIAL TRUE TIMEOUT 180)
  endforeach()
endif()

# Explicit-device tests load the library built here, even when the ANARI SDK is
# installed elsewhere. ANARI 0.15 and newer accept a directory after the comma.
foreach(testTarget IN ITEMS UnitTests_viskores_interop_anari_testing
    UnitTests_viskores_interop_anari_testing_mpi UnitTests_viskores_interop_anari_testing_nompi)
  if(TARGET ${testTarget})
    target_compile_definitions(${testTarget} PRIVATE
      VISKORES_TEST_ANARI_LIBRARY_DIRECTORY="$<TARGET_FILE_DIR:anari_library_viskores>/")
  endif()
endforeach()
