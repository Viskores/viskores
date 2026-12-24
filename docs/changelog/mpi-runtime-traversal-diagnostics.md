# Native ANARI MPI CI and traversal diagnostics

Allow GitLab CI's MPI configuration to select implementation-specific compiler wrappers
and a launcher with `VISKORES_CI_MPI_SUFFIX`. The native ANARI MPI job requests MPICH's
`.mpich` tools rather than relying on generic system alternatives. If the distributed
compositor test sees a singleton world, it reports the MPI runtime version and selected
PMI/PMIx/Open MPI launch metadata before failing.

Extend the device triangle regression with a known-hit leaf to isolate BVH traversal
and ray-distance arguments from the production triangle leaf intersector. Both Moller
and watertight production results are reported before the test asserts correctness.

Enable existing rectilinear stage timings in the native MPI CI job and copy test logs,
images, metrics, and the CMake cache from `/tmp/build` into its artifact directory.
Rendering algorithms, image baselines, and test timeouts are unchanged.
