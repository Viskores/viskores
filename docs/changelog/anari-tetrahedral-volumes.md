# Serial tetrahedral volumes in ANARI-Viskores

The ANARI device accepts `unstructured` spatial fields containing tetrahedra,
with vertex or cell scalars. It validates array types, lengths, connectivity,
finite values, and nondegenerate tetrahedra, and observes array updates.
Vertex values take precedence over cell values. Float32/Float64 and normalized
8/16-bit scalar inputs are converted for Float32 volume integration.

An opt-in connectivity-tracer path discovers true mesh-boundary intervals and
samples on the shared ray-origin lattice. The Serial frame compositor retains
disconnected intervals separately, preserving ordering with other volumes.
Opaque clipping, transforms, transparent-volume entry depth, near/far clipping,
and cameras starting inside the mesh are supported. Legacy connectivity and
energy integration retain their existing behavior.

`UnitTestANARITetraVolume` adds analytic and structured-reference regressions
and permanently saves color/depth PNGs. Native MPI tetrahedral volumes, other
unstructured cell types, ghost/AMR ownership, and GPU qualification remain
future work. The full unstructured-field extension is not advertised yet.

See [implementation and tracer audit](../development/anari-tetrahedral-volumes.md).
