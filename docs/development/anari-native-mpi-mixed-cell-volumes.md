# Native MPI mixed-cell volumes

The opt-in `viskores.mpi` frame mode now accepts validated mixed tetrahedral,
hexahedral, wedge, and pyramid `unstructured` fields. It reuses the native
Serial tracer and sparse interval compositor. The [Serial input contract](anari-mixed-cell-volumes.md)
and [frame/communicator contract](anari-native-mpi-opaque.md) apply. No public
C++ APIs, dependencies, or production Ascent changes are introduced.

## Sampling, interpolation, and cross-type ownership

Cells retain their native bases: tetrahedral barycentric, hex trilinear, wedge
six-node, and pyramid bilinear-base/linear-height interpolation. Warped hexes
retain exact bilinear intersections, both face roots, and curvature-aware
ownership. Pyramid inversion and the rounded-entry apex policy remain intact.
No tetrahedral approximation replaces the scalar basis.

Every local cell boundary, including internal faces, defines interval events.
Canonical world-coordinate predicates select the owner by symbolic forward
ray motion, then world +x/+y/+z for coplanar ties. Matching cross-type triangle
and planar quad faces use the same predicate on either side. Rank, local IDs,
cell order, and whether a local field happens to be homogeneous do not choose
the owner. Instance transforms are applied before ownership; rotation can
therefore change an exact coplanar tie's owner consistently in Serial and MPI.

Global bounds determine automatic sample spacing, or ranks must provide the
same explicit world-distance spacing. All intervals use the same ray-origin
lattice and half-open endpoints. Opaque depth is composited globally before
volume tracing. Each rank retains separate owned intervals, including
disconnected front/back segments, until root gathers and depth-sorts them.
Front-to-back blending precedes one background application. Geometric entry
depth is Euclidean camera distance and survives zero opacity.

The distributed mesh must contain each physical cell once, with disjoint
interiors and conforming complete faces. Triangle-to-triangle and quad-to-quad
interfaces are supported, with compatible cyclic quad edge graphs. Exact
coincident face coordinates can use different point IDs. Warped hex quads
require matching hex neighbors; cross-type quads must be planar.

The local field validator checks supported cell geometry and locally visible
interface topology. It does not exchange mesh faces to certify global
conformity. The caller must resolve split triangle-on-quad interfaces, hanging
nodes, arbitrary partial faces, ghost overlap, and AMR before rendering. Root
rejects detected positive-length overlapping ray intervals collectively;
that check is not a general distributed mesh validator.

## Intersection consistency fix

Qualification exposed a Serial inconsistency near a pyramid apex under a
centered perspective camera. A complete mixed field used the generic sheared
triangle routine, while a homogeneous field used the robust Float64
specialization. Compensated edge products and coplanar rejection differed.
Changing the rank partition could consequently remove an interval, changing
color by about 0.2 and depth by one world unit in the failing fixture.

The mixed per-cell BVH now calls the same existing Float64 specialization as
homogeneous triangle tracing. It retains compensated edge products and the
coplanar-face guard. Hex bilinear intersection and native scalar interpolation
are unchanged. The extra per-triangle setup favors consistent boundary
semantics; no performance improvement is claimed. New centered-camera Serial
mixed-versus-separate tests and partitioned MPI cases reproduce the failure.

## Permanent regression coverage

`UnitTestANARIMPIMixedVolume.cxx` runs with the Serial device at 1, 2, and 3
ranks, comparing float RGBA/depth with complete Serial fields. Tolerance is
3e-5 and finite-depth masks must match exactly. Tests include:

- Connected four-type fields with vertex/cell values, orthographic/perspective
  cameras, automatic/explicit spacing, changed rank ownership, and reversed
  local point/cell IDs. Separate homogeneous reference objects provide an
  additional check independent of mixed-field representation.
- Shared hex/pyramid and hex/wedge quads; wedge/tet and pyramid/tet triangles;
  wedge/pyramid quads; a shared cross-type edge; and a nonparallelogram quad.
  Closed-form sample/opacity/depth assertions check rays exactly on interfaces
  under three rank assignments.
- A rotated/nonuniformly scaled shared hex/wedge face: the world-axis rule
  selects the blue hex after transformation instead of the green wedge before
  transformation. A baked Serial reference and analytic center ray agree.
- Interleaved mixed-field front/back segments across ranks, with an independent
  four-layer color oracle; warped hexes with two ray intervals; transforms,
  reflected geometry, near/far clipping across cell types, and camera-inside views.
- Multiple local domains, empty/all-empty ranks, an entire mixed field on one
  rank, remote opaque clipping, and repeated zero-opacity depth preservation.
- Persistent cell-data and geometry updates, redistribution on the same frame,
  overlap rejection/recovery, split/reversed communicators, and root-only mapping.

The earlier MPI hex suite now accepts a mixed field on one rank, compares it
with Serial, then restores its distributed hex world on the same frame.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Color/depth PNGs and float metrics are saved
under `<mpi-build>/interop/anari/mpi-mixed/n{1,2,3}/`. Color previews encode
linear channels as sRGB over a dark backdrop. Depth uses a fixed 0-to-7 world
distance scale, with dark misses. Float channels determine correctness.

Local Release/Serial qualification uses MPICH 5.0.0 and ANARI SDK 0.16.0.
All 24 selected native MPI CTests pass, together with 16 MPI-disabled CTest
entries covering SourceInInstall setup/cleanup, MapperConnectivity, and the
ANARI fixture/camera/depth/image/sampling/instance and supported volume suites.

| World ranks | Saved comparison cases | Maximum RGBA difference | Maximum depth difference | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 70 | 0 | 0 | 0 |
| 2 | 71 | 0 | 0 | 0 |
| 3 | 71 | 0 | 0 | 0 |

Independent analytic center-ray RGBA/depth errors are at most
2.34886e-7 / 2.49118e-8. The second split communicator accounts for the extra
case at larger world sizes. These are targeted CPU correctness checks, not
full-suite, GPU, or scalability qualification.
All 848 saved color/depth PNGs match their paired Serial/MPI references after
display conversion; Float32 RGBA and depth channels also compare exactly.

## Remaining scope and Ascent differences

Serial/native MPI explicit ghost masks are now qualified separately; see
[the MPI ghost contract](anari-native-mpi-ghost-cell-exclusion.md). General
AMR/refinement ownership, broader warped-cell admissibility, GPU qualification,
scalable communication, and full standard extension conformance remain open.
The transport is still sparse gather/sort at root; this milestone qualifies
mixed input semantics rather than changing communication architecture.

No new Ascent run is claimed. Native interpolation versus subdivision,
sampling phase, transfer lookup, and shading can explain reference differences;
record them for review. `vtkh_batch_10` / `point_batch_10`, annotations, lights,
and broader Blueprint fields remain deferred.
