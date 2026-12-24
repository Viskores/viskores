# ANARI Serial pyramid volumes

The ANARI `unstructured` field accepts homogeneous five-node convex pyramids
with planar quadrilateral bases in Serial frames. Native bilinear-base/linear-
height interpolation is retained, with a base-plane inverse that avoids the
singular 3D Jacobian at the apex and preserves field variation near the tip.
Owned face intervals support geometric entry depth, sampling, transforms,
updates, and opaque clipping.

Permanent regressions save color/depth PNGs for square and trapezoidal bases,
exact/near-apex samples, grazing rays, shared boundaries, and updates. Pyramids
remain guarded in native MPI pending separate qualification. See the
[geometry/interpolation audit and contract](../development/anari-pyramid-volumes.md).
