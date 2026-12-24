# ANARI Serial mixed-cell volumes

One `unstructured` field can contain tetrahedra, validated hexahedra, planar
convex wedges, and planar-base convex pyramids in Serial frames. Native scalar
interpolation is preserved, including warped hexes and pyramid apex behavior.
Conforming complete cross-type faces use deterministic geometric ownership
independent of point IDs and cell order.

Permanent regressions compare color/depth with separate native homogeneous
fields, test analytic boundary rays, transforms and updates, and save PNGs.
Native MPI qualification is documented in a separate milestone.
See the [input contract, limitations, and tests](../development/anari-mixed-cell-volumes.md).
