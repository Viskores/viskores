# Validate the ANARI MPI launcher and compare CUDA ID widths

Run the native ANARI/MPI CI job with Open MPI on Ubuntu 24.04 and check
that all three ranks share a communicator before configuring Viskores.
Keep rectilinear stage timings visible with error-level logging.

Add a CUDA 12.2 job with 32-bit IDs for the triangle-intersection, BVH,
and texture regressions. The existing 64-bit job runs the same tests.
