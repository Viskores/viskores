# CUDA volume conversion and ANARI test lifecycle

Use the output-parameter array conversion for aligned-volume scalar dispatch to
avoid a CUDA 11.8 template parsing failure without increasing worklet instantiations.
Initialize the selected Viskores backend through the test framework before skipping
the Viskores-specific MPI device test for another ANARI library.

Add triangle traversal and intersection-data assertions to localize GPU texture
regressions while preserving the end-to-end texture lookup test.
