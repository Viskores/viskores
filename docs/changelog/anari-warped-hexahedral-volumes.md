# ANARI Serial warped hexahedral volumes

Serial ANARI frames now render injectivity-certified warped hexahedra using
bilinear face intersections and consistent trilinear containment/interpolation.
The aligned hex path retains both isolated face roots, including disconnected
ray intervals, and resolves curved-boundary ownership using forward-ray
curvature before world-axis ties. Planar hexes use the same bilinear path.

A conservative whole-cell certificate rejects folded, degenerate, or
uncertified inputs. Native MPI remains limited to planar hexes, with collective
warped-input rejection/recovery. No public C++ API or dependency is added.
New analytic, geometric-predicate, update, clipping, and transform regressions
save permanent color/depth PNGs; see
[the contract and tests](../development/anari-warped-hexahedral-volumes.md).
