# ANARI Serial rectilinear volumes

The device subtype `viskores.structuredRectilinear` accepts increasing Float32
axis arrays, X-fastest vertex/cell scalars, and optional UInt8 ghost masks.
It preserves physical-coordinate trilinear interpolation, geometric entry
depth, sampling/opacity semantics, transforms, and updates.

Unmasked fields retain compact Cartesian-product coordinates and implicit
connectivity. Ghost exclusions build compact retained native hex topology.
Permanent regressions save color/depth comparisons with native hex references
and independent analytic checks. Native MPI qualification is documented in a separate milestone. See the [input contract, audit, and tests](../development/anari-rectilinear-volumes.md).
