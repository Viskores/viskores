# ANARI Serial hexahedral volumes

The ANARI device now renders homogeneous convex planar-faced hexahedral
unstructured fields in Serial frames. Vertex values retain trilinear
interpolation; cell values, geometric depth, transforms, clipping, updates,
and disconnected-volume ordering use the existing aligned volume path.

Nonplanar/folded hexes are rejected explicitly. Native MPI hex support remains
future work, with collective rejection/recovery tests protecting the current
MPI contract. New Serial regressions include analytic tapered-cell checks,
structured-reference comparisons, and permanent color/depth PNGs.

See [the geometry contract and source audit](../development/anari-hexahedral-volumes.md)
for supported inputs and remaining limits.
