# ANARI native MPI rectilinear volumes

Native MPI frames accept `viskores.structuredRectilinear` fields with nonuniform
axes, native vertex/cell interpolation, explicit ghost ownership, and global
sampling/composition. Unmasked partitions keep compact axis storage; masked
partitions reuse retained native hex topology and boundary ownership.

Permanent 1/2/3-rank tests save color/depth comparisons against complete Serial
rectilinear and native hex references. They cover ghost layers, shared faces/
edges, interleaved intervals, transformed ownership, updates, ghost-only ranks,
opaque clipping, and collective rejection/recovery. See the
[distributed input contract and tests](../development/anari-native-mpi-rectilinear-volumes.md).
