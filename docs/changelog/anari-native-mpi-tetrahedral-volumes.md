# ANARI native MPI tetrahedral volumes

The opt-in ANARI MPI frame mode now supports tetrahedral unstructured volumes,
including vertex/cell scalars, transformed instances, geometric entry depth,
shared world-space sampling, and global opaque clipping. Geometric ownership
at shared faces, edges, and vertices is independent of local numbering and rank
assignment. Structured and tetrahedral volumes use sparse interval gathering.

Float64 triangle intersections now preserve shared-edge hits and reject
coplanar cancellation; Float64 BVH traversal handles exactly parallel slabs
without directional bias. The legacy Float32 intersection paths are unchanged.

Permanent Serial-device MPI regressions run with 1, 2, and 3 ranks, compare float
color/depth against complete Serial scenes, check analytic ownership cases, and
save color/depth PNGs. See
[the supported contract](../development/anari-native-mpi-tetrahedral-volumes.md)
for input assumptions and remaining limits.
