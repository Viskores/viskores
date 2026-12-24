# ANARI native MPI hexahedral volumes

The opt-in ANARI MPI frame mode now renders validated convex planar-faced
hexahedral volumes through the existing owned-cell interval path and sparse
compositor. Shared quad-face/edge/vertex ownership, trilinear vertex values,
cell values, global sampling, geometric entry depth, transforms, and opaque
clipping retain their Serial semantics across rank partitions.

Permanent 1/2/3-rank tests compare float color/depth against Serial references,
check analytic ownership, exercise field/geometry updates and redistribution,
and save paired color/depth PNGs. Mixed tetrahedral/hex MPI worlds are tested.
See [the supported contract](../development/anari-native-mpi-hexahedral-volumes.md)
for remaining geometry, ownership, and scalability limits.
