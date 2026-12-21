# ANARI native MPI mixed-cell volumes

Native MPI frames accept mixed tetrahedral, hexahedral, wedge, and pyramid
fields with conforming complete shared faces. Native interpolation, the
global sampling lattice, cross-type boundary ownership, and geometric entry
depth are retained across rank partitions.

The mixed per-cell tracer now uses the same robust Float64 triangle routine
as homogeneous tracing, fixing a partition-dependent perspective/apex interval
loss. Permanent 1/2/3-rank regressions save color/depth comparisons with Serial
and check analytic face/edge ownership, transformed ties, interleaved segments,
updates, empty ranks, opaque clipping, and collective overlap recovery.

See the [distributed input contract and test results](../development/anari-native-mpi-mixed-cell-volumes.md).
