# Native MPI structured-volume rendering

The ANARI device's `viskores.mpi` frame mode now supports disjoint structured
volume domains, including multiple domains per rank and mixed opaque surfaces.
Ranks integrate shared, ray-origin-aligned samples and exchange individual
entry/exit/color segments for global depth ordering. The globally nearest
opaque surface clips integration on every rank; background is applied once.

ANARI frame volume sampling now uses a shared automatic spacing based on the
world bounds of all volume instances, divided by 200, and a ray-origin lattice.
Explicit `viskores.sampleDistance` remains available. MPI volumes must agree on
explicit spacing or all use automatic spacing. Existing direct Viskores
structured-volume renderer clients retain their entry-relative sampling unless
they opt in with `SetUseRayAlignedSampling`.

Permanent 1-, 2-, and 3-rank regressions compare against complete Serial media,
save color/depth PNGs and numerical error reports, and test analytic opacity,
shared faces, disjoint intervals, reversed rank/domain order, empty ranks,
split communicators, mixed scenes, and collective rejection/recovery.
Positive-length overlapping intervals are rejected; overlap/ghost ownership,
unstructured input, scalable transport, and GPU qualification remain future work.

See [the supported contract and tests](../development/anari-native-mpi-volume.md).
