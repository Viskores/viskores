# Native MPI warped hexahedral volumes

The existing opt-in `viskores.mpi` frame mode now accepts validity-certified
warped hexahedral `unstructured` fields. This removes the temporary MPI-only
rejection; it preserves the [Serial geometry/validity contract](anari-warped-hexahedral-volumes.md)
and [communicator and mapping contract](anari-native-mpi-opaque.md).
No public C++ API, dependency, or production Ascent changes are introduced.

## Geometry and distributed ownership

The shared aligned connectivity tracer uses bilinear quad intersections,
trilinear coordinate inversion/interpolation, and canonical implicit-face
predicates. Ownership is a symbolic forward movement along the world ray;
the quadratic curvature term resolves a tangency. A ray lying on a face uses
world +x, then +y, then +z. Point/cell IDs, enumeration, object order, and ranks
do not choose the owner. Instance geometry is transformed to world coordinates
before tracing, so the same rule applies after rotation, reflection, and scaling.

Each physical cell must occur once, with disjoint interiors and conforming
shared faces, edges, and vertices across objects and ranks. Ghost duplicates,
AMR overlaps, and nonconforming partitions are not supported. The sufficient
whole-cell injectivity certificate is unchanged; some valid warped cells can
still be rejected. Folded, singular, and uncertified cells remain invalid.

All ranks use one world-ray-origin lattice. Automatic spacing is the diagonal
of the global union of volume instance bounds divided by 200; explicit spacing
must agree. Owned intervals are half-open `[entry, exit)`, with unit-distance
opacity correction. A warped cell can contribute multiple separated intervals;
they remain separate during transport. Empty gaps do not shift the lattice.
Depth is the Euclidean camera distance to geometric entry, even at zero opacity.

The existing sparse host/root compositor gathers pixel IDs, premultiplied RGBA,
and entry/exit distances, then sorts all intervals front-to-back before blending.
It clips against globally nearest opaque surfaces and applies the background
once. It never reduces a rank's disconnected intervals to one color before
ordering. Contributing positive-length overlaps reject collectively using the
existing boundary-roundoff tolerance. Root memory and MPI integer counts still
limit this CPU correctness implementation; GPU execution and scalable transport
are unqualified. Full standard MPI/unstructured extensions are not advertised.

## Permanent regressions

`UnitTestANARIMPIWarpedHexVolume.cxx` runs with 1, 2, and 3 ranks. Float RGBA and
finite-depth differences must stay below 3e-5, with exact finite-hit masks.
Coverage includes:

- Saddle and coupled trilinear maps; vertex/cell values; orthographic/perspective
  cameras; automatic/explicit sampling; renumbering and changed rank ownership.
- Curved-edge ownership that changes along the ray, curved shared-face rulings,
  tangencies into both sides, a clipped shared vertex, and coupled curved edges.
- Two intersections with one face, disconnected intervals from one cell,
  interleaved lower/upper curved cells on different ranks, near planes in gaps,
  far clipping before re-entry, and repeated tangent roots.
- Independent center-ray polynomial/lattice color/depth oracles and thousands
  of closed-form saddle rays, including near/far, camera-inside, and zero opacity.
- Fine distributed subdivision versus one coarse Serial hex, for constant saddle
  and trilinear vertex-valued coupled maps.
- Multiple local volumes, empty/all-empty ranks, transformed geometry versus
  baked references, global opaque clipping, repeated opacity updates,
  persistent cell-data updates, geometry updates, and redistribution.
- Overlap rejection/recovery, warped-to-planar field updates, reordered/split
  communicators, collective error state, and rank-zero-only channel mapping.

The MPI-disabled warped suite independently tests the bilinear predicates,
inverse coordinates, validation, interpolation, and image oracles. This avoids
relying entirely on comparisons between paths that share the same tracer.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Paired color/depth PNGs and float metrics
are saved under `<mpi-build>/interop/anari/mpi-warped-hex/n{1,2,3}/`.
All depth previews use a common 0-to-7 world-distance scale; misses are dark.
Color PNGs encode linear frame colors as sRGB over the same fixed backdrop.
The float comparisons, rather than quantized PNGs, determine correctness.

Local validation uses Release/Serial, MPICH 5.0.0, and ANARI SDK 0.16.0.
All 15 selected native MPI CTests and 13 MPI-disabled CTest entries pass,
including Ascent-derived fixtures, cameras, depth, image generation, sampling,
tetrahedral/hex/warped-hex rendering, instances, MapperConnectivity, and
SourceInInstall with setup/cleanup.

| World ranks | Saved comparison cases | Maximum RGBA error | Maximum depth error | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 53 | 2.08616e-7 | 0 | 0 |
| 2 | 54 | 2.08616e-7 | 0 | 0 |
| 3 | 54 | 2.08616e-7 | 0 | 0 |

The two coarse-versus-subdivided comparisons account for the nonzero RGBA
roundoff; all equal-tessellation Serial/MPI comparisons have zero float error.
The independent full-image saddle oracle's maximum RGBA/depth errors are
6.55651e-7 / 2.10093e-7. All 644 saved PNGs match their paired references
exactly after display conversion. The extra comparison at larger world sizes
comes from the second split communicator. These are targeted CPU checks,
not full-suite, GPU, or scalability qualification.

## Ascent follow-up scope

No new Ascent run is claimed. A reference that triangulates warped faces may
have different silhouette, depth, ownership, and integration intervals from
bilinear geometry. Sampling phase, endpoint rules, transfer lookup, and shading
may also explain differences; record them for user review. `vtkh_batch_10` /
`point_batch_10`, annotations, lights, and broader Blueprint fields remain deferred.
Wedges, pyramids, mixed-cell fields, ghost/AMR policies, GPU qualification, and
scalable communication remain future work.
