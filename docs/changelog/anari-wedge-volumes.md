# ANARI Serial wedge volumes

The ANARI `unstructured` spatial field now accepts homogeneous six-node wedges
with strictly convex planar faces and a nonsingular native wedge map. Vertex
fields use the triangular-linear times axial-linear basis, rather than a
piecewise tetrahedral approximation. Cell values, boundary ownership, aligned
sampling, entry depth, transforms, updates, and opaque clipping are supported.

Permanent numerical and saved-PNG regressions cover straight, tapered, and
nonparallel-cap wedges. Warped-sided wedges, native MPI wedges, pyramids, and
mixed-cell fields remain unsupported. Native MPI frames reject valid Serial
wedge inputs collectively and recover after their removal.
See [the audit, contract, and tests](../development/anari-wedge-volumes.md).
