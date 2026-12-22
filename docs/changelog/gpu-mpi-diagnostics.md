# GPU intersection and MPI rendering diagnostics

Extend the device triangle test with direct Float32 Moller intersection, uploaded-input
checks, singleton BVH AABB and leaf-reference probes, and full Moller/WaterTight traversal.
The probes report ID width and stage results without changing rendering algorithms.

The distributed compositor test compares raw MPI, DIY, and tracked communicator sizes
and explicitly installs its application world communicator. Raw MPI diagnostics are
compiled only into the MPI test executable, preserving the optional nompi executable.

Set `VISKORES_TEST_PROFILE_RECTILINEAR=1` to print flushed per-case timings for preparation,
MPI rendering, Serial and hex references, comparison/oracle work, and image output.
Use `--viskores-log-level=ERROR` for a profiling run without repeated cast warnings.
Default test cases, assertions, and timeouts are unchanged.
