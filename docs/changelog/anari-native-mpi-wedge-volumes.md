# ANARI native MPI wedge volumes

The opt-in `viskores.mpi` frame mode now accepts validated convex planar-faced
wedge volumes. It reuses the native six-node interpolator, canonical face
ownership, aligned per-cell intervals, and sparse root compositor. There are
no new public C++ APIs or dependencies.

Permanent Serial-device tests at 1/2/3 ranks compare color/depth with complete
Serial scenes and independent ownership/sampling oracles. They save PNGs and
float metrics for straight, tapered, and nonparallel-cap wedges, transformed
instances, field/geometry updates, and interleaved rank ownership. See
[the MPI wedge contract and coverage](../development/anari-native-mpi-wedge-volumes.md).
