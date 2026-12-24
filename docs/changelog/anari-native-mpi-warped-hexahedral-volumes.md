# ANARI native MPI warped hexahedral volumes

The opt-in `viskores.mpi` frame mode now accepts validity-certified warped
hexahedral volumes. It reuses the aligned bilinear-face tracer and sparse
interval compositor, including curvature-aware boundary ownership and multiple
disconnected intervals from one cell. No public C++ API or dependency changes.

Permanent Serial-device tests at 1/2/3 ranks compare float color/depth with
complete Serial scenes, check independent analytic ownership and sampling,
and save paired PNGs. See [the contract and coverage](../development/anari-native-mpi-warped-hexahedral-volumes.md).
