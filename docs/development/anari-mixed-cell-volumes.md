# Serial mixed-cell volumes

The ANARI `unstructured` field now accepts tetrahedra (10), hexahedra (12),
wedges (13), and pyramids (14) together in one Serial field. The existing
Float32 vec3 positions, UInt32 connectivity/starts, UInt8 types, and vertex or
cell scalar schema is retained. Each start addresses that cell's native number
of vertices; starts need not be monotonic. Vertex data takes precedence when
both scalar associations are supplied. No public C++ APIs or dependencies change.

## Native interpolation and intervals

Mixed fields use `CellSetExplicit`; homogeneous fields retain their existing
representation. The aligned connectivity tracer dispatches on each cell's
actual shape. It preserves tetrahedral barycentric, hexahedral trilinear,
six-node wedge, and bilinear-base/linear-height pyramid interpolation. Cells
are not tetrahedralized. Existing per-cell validity restrictions still apply:
certified injective warped hexes, convex planar-sided wedges, and convex
planar-base pyramids. The stable pyramid inverse and exact apex policy remain.

A per-cell BVH supplies all boundary events, including internal faces. Hex
faces retain exact bilinear intersections and both roots. Other cells use
canonical watertight triangles; splitting planar faces for intersection does
not change the native scalar basis. Midpoint containment and ownership select
the physical cell for each interval. Sampling retains the shared ray-origin
lattice, world-distance spacing, half-open intervals, unit-distance opacity,
opaque clipping, and geometric entry depth even at zero opacity.

Cross-type planar quad ownership now uses the same canonical sorted-coordinate
normal and roundoff predicate for hexes, wedges, and pyramids. Triangle faces
use the corresponding canonical triangle predicate. Ties follow the ray,
then world +x/+y/+z, independently of cell/point IDs or input ordering. The
curved-hex ownership predicate is retained. Instance coordinates are transformed
to world space before these decisions.

## Mesh contract and limits

Cells must have disjoint interiors and conforming complete shared faces:
triangle-to-triangle or quad-to-quad. Matching quads require the same cyclic
edge graph, allowing rotations and reversal. A warped quad can only join a
matching hex quad; a cross-type quad must be planar. Coincident coordinates
are recognized even when input point IDs differ.

Validation rejects unsupported/invalid cells, nonmanifold full faces,
inconsistent quad edge graphs, and triangle-on-quad splits using three of a
quad's four corners. This is not a general mesh conformity or overlap checker:
arbitrary partial interfaces, extra midpoint vertices, ghost overlap, and AMR
must be resolved by the caller. No averaging or cell-order overlap policy is
introduced.

Native MPI mixed fields are now qualified separately; see
[the MPI contract and tests](anari-native-mpi-mixed-cell-volumes.md). The same
native interpolation and conforming-face restrictions apply. GPU execution,
scalable communication, and full unstructured-extension conformance remain
unqualified.

## Permanent regression tests

`UnitTestANARIMixedVolume.cxx` saves color/depth PNGs and float error metrics
under `<serial-build>/interop/anari/mixed-volume/`. A connected four-type mesh
is compared with separate homogeneous volumes preserving every native cell
and scalar value. Reference object order is reversed. Coverage includes:

- Vertex and discontinuous cell fields, orthographic/perspective cameras,
  every cell type first, nonmonotonic starts, and reversed point IDs.
- Explicit/automatic sample spacing, transfer range, zero-opacity depth,
  translation/rotation/nonuniform scaling versus baked coordinates.
- Matching hex/pyramid and hex/wedge quads, wedge/tet and pyramid/tet triangles,
  wedge/pyramid quads, duplicated interface points, and a trapezoidal quad.
- Independent analytic sample/opacity/entry-depth checks for crossing and
  exactly coplanar rays, a shared cross-type edge with reordered cells/IDs,
  near/far clipping across cell types, and a warped hex with two disjoint ray intervals.
- Centered perspective cameras through a pyramid apex: mixed and separate
  fields share the same robust Float64 triangle routine after the MPI audit.
- Live coordinate/scalar unmap, topology/type updates, mixed-to-homogeneous
  and reverse updates, invalid input, stale-channel clearing, and recovery.

The existing MPI hex suite accepts a mixed field on one rank and restores a
distributed hex world at 1/2/3 ranks. A dedicated MPI mixed suite tests cross-type
ownership and partition independence. The homogeneous suites also exercise the
common planar predicate.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^(SourceInInstall|UnitTestMapperConnectivity|UnitTestANARI(AscentFixtures|Camera|Depth|RenderImages|VolumeSampling|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume|Instances))$'
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Local Release/Serial validation uses ANARI SDK 0.16 and MPICH 5. Tests compare
Float32 channels with tolerance 2e-5 (analytic centers 3e-5) and identical
finite-depth masks. PNGs are display previews: color is sRGB over a dark
backdrop; depth uses a fixed 0-to-6 world-distance scale, with dark misses.
All 16 selected Serial CTest entries and 24 native MPI entries pass. The mixed
regression saves 184 PNGs; all mixed/reference PNG pairs match exactly after
display conversion. After the MPI intersection-consistency fix, both float
RGBA and depth comparisons are exact.

| Comparison | Maximum RGBA error | Maximum finite depth error |
| --- | ---: | ---: |
| Mixed versus separate homogeneous fields, transforms and updates | 0 | 0 |
| Independent analytic boundary checks | 1.78814e-7 | 2.49118e-8 |

## Ascent follow-up and next step

No new Ascent run or production Ascent changes are claimed. Native bases can
differ from tetrahedral subdivision, while sampling phase, transfer lookup,
and shading can explain other differences. Record those for review rather
than changing Viskores to force image parity. `vtkh_batch_10` / `point_batch_10`,
annotations, lights, and broader Blueprint fields remain deferred.

Native MPI mixed-cell qualification is complete; see the separate contract
for 1/2/3-rank results. Ghost/AMR ownership, broader cell validity, GPU execution,
and scalable communication remain. Local interface checks do not certify
cross-rank conformity; the caller must supply a conforming distributed mesh.
