# Native MPI wedge volumes

The existing opt-in `viskores.mpi` frame mode accepts homogeneous, validated
convex planar-faced six-node wedge `unstructured` fields. This removes the
temporary MPI rejection and qualifies the existing Serial tracer and sparse
interval transport for wedges. The [wedge geometry/input contract](anari-wedge-volumes.md)
and [frame/communicator contract](anari-native-mpi-opaque.md) remain in force.
There are no new public C++ APIs, dependencies, or production Ascent changes.

## Sampling, interpolation, and boundary ownership

The shared tracer retains native wedge basis functions: a linear triangular
basis times a linear axial basis. Wedges are not subdivided into tetrahedra
for vertex interpolation. All eight triangles of each cell's five physical
faces, including internal faces, establish geometric intervals. Triangulating
these validated planar quads preserves the boundary exactly. Warped-sided,
folded, singular, and other rejected wedges remain unsupported.

Each physical cell must occur once across all ranks and local domains, with
disjoint interiors and conforming shared faces/edges/vertices. Ghost duplicates,
AMR overlap, and nonconforming boundaries are outside this contract. A rank
may own several disconnected cells and several local volume objects.

Canonical world-coordinate plane predicates choose the side reached by moving
forward along the ray. For remaining coplanar ties, move symbolically world +x,
then +y, then +z. Point/cell IDs, enumeration, object order, and rank IDs do not
choose the owner. World-transformed instance vertices use the same rule.
External grazing rays follow the same convention and can be excluded on an
exterior maximum face. The locator seeds the existing exact face checks,
adjacency walk, and local-cell fallback.

All ranks use the same world-ray-origin sampling lattice and half-open
`[entry,exit)` intervals. Automatic spacing uses the global union of volume
instance bounds diagonal divided by 200; explicit spacing must agree. Opacity
retains unit-distance correction. Depth is Euclidean camera distance to geometric
entry, including zero-opacity media. Empty gaps do not advance the sample phase.

The existing opaque pass broadcasts globally nearest projected-depth limits.
Ranks clip local volume integration, then gather valid pixel-ID/RGBA/entry/exit
records to communicator rank zero. Root sorts all intervals front-to-back,
composites them, and applies opaque/background color once. It does not flatten
a rank's disconnected fragments before ordering. Positive-length contributing
overlaps reject collectively using the existing small boundary-roundoff tolerance.

This remains the sparse host/root CPU correctness transport, with MPI integer
count and root-memory limits. GPU execution, GPU-aware MPI, and scalability
are not qualified. Full standard MPI and unstructured-field extensions are
not advertised.

## Permanent regression coverage

`UnitTestANARIMPIWedgeVolume.cxx` is registered at 1, 2, and 3 ranks using the
Serial device. Float RGBA/depth differences must stay below 3e-5, with exact
finite-hit masks. Tests save paired Serial/MPI color/depth PNGs and float metrics.
Coverage includes:

- Straight, tapered, and nonparallel-cap wedges; vertex/cell values;
  orthographic/perspective cameras; automatic/explicit spacing; changed cell
  ownership, reversed IDs/enumeration, and reflected geometry.
- Discontinuous fields on shared triangular/quad faces, near planes exactly
  through faces, clipped shared edges/vertices, crossing/reverse rays, exterior
  grazing edges, and world-axis ownership after instance rotation/scaling.
- A rank owning front/back colored slabs while another owns the middle,
  including swapped rank assignment. An independent lattice/color oracle
  prevents flattening either rank before global ordering.
- Multiple local volume objects, empty/all-empty ranks, globally clipped opaque
  surfaces on another rank, transformed versus baked geometry, and repeated
  zero-opacity updates that preserve geometric depth.
- Complete fine-mesh Serial references plus coarse-versus-subdivided
  representations of the same geometry/native field for all three wedge shapes.
- Independent closed-form ray/half-space, sampling, opacity, depth, and native
  `r*t` interpolation oracles over many image pixels. Nondefault transfer ranges
  are explicitly set as `ANARI_FLOAT32_BOX1`. Boundary/sample/bin ties have
  separate exact tests; color assertions exclude near-roundoff oracle ambiguities.
- Persistent cell-data changes, geometry changes, redistribution on the same
  collective frame, overlap rejection/recovery, reordered/split communicators,
  and rank-zero-only frame mapping.
- The earlier hex MPI suite now accepts a wedge contribution on one rank,
  checks it against Serial, and restores distributed hex rendering on that frame.

The MPI-disabled wedge suite independently tests the native coordinate inverse,
basis, validation, interpolation, transforms, array updates, and image oracles.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Images/metrics are saved under
`<mpi-build>/interop/anari/mpi-wedge/n{1,2,3}/`. Color PNGs encode the linear
frame values as sRGB over the same dark backdrop; depth previews share a fixed
0-to-7 world-distance scale and dark misses. Numerical checks use original
Float32 channels, rather than quantized PNGs.

Local validation: Release/Serial, MPICH 5.0.0, ANARI SDK 0.16.0. All 18 selected
native MPI CTests pass, along with 14 MPI-disabled CTest entries covering
SourceInInstall setup/cleanup, MapperConnectivity, and the ANARI fixture,
camera, depth, image, sampling, tetrahedral/hex/warped-hex/wedge, and instance tests.

| World ranks | Saved comparison cases | Maximum RGBA difference | Maximum depth difference | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 84 | 2.98023e-7 | 0 | 0 |
| 2 | 85 | 2.98023e-7 | 0 | 0 |
| 3 | 85 | 2.98023e-7 | 0 | 0 |

The six coarse-versus-subdivided comparisons account for the nonzero RGBA
roundoff; all identical-tessellation Serial/MPI comparisons have zero float
error. Independent analytic checks have maximum RGBA/depth errors of
9.73333e-7 / 6.13401e-7. All 1,016 saved PNGs match their paired Serial/MPI
references exactly after display conversion. The extra comparison at larger
world sizes comes from the second split communicator. These are targeted CPU
correctness checks, not full-suite, GPU, or scalability qualification.

## Follow-up scope and reference differences

Pyramids, mixed-cell fields, warped-sided wedges, ghost/AMR ownership, GPU
qualification, full extension conformance, and scalable transport remain open.
No new Ascent run is claimed. Tetrahedral subdivision can change native wedge
vertex interpolation; triangulating warped sides can change depth/intervals.
Sampling phase, endpoint quadrature, transfer lookup, and shading can also
explain reference differences. Record these for review without changing Ascent.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred.

Test-maintenance follow-up: older MPI fixture helpers pass a generic two-float
vector for some `valueRange` settings. Audit those helpers against the declared
`ANARI_FLOAT32_BOX1` type separately; their Serial/MPI equivalence checks do not
independently establish that a nondefault range took effect. The wedge suite
uses the declared box type and independently checks nondefault normalization.
