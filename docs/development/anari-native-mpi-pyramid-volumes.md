# Native MPI pyramid volumes

The existing opt-in `viskores.mpi` frame mode accepts homogeneous validated
convex planar-base five-node pyramid `unstructured` fields. It removes the
temporary MPI rejection and reuses the shared tracer and sparse interval
compositor. The [Serial geometry/interpolation contract](anari-pyramid-volumes.md)
and [frame/communicator contract](anari-native-mpi-opaque.md) remain in force.
No public C++ APIs, dependencies, or production Ascent changes are introduced.

## Geometry, sampling, and distributed ownership

The native bilinear base blends linearly toward the apex. The shared inverse
computes base fraction from a plane and inverts the base separately, avoiding
the singular 3D Jacobian at the apex. Vertex values retain native `q*r*s`
base-corner interpolation rather than a tetrahedral approximation. Validity
continues to require a strictly convex planar base and off-plane apex; warped,
concave, crossed, collapsed, singular, and nonfinite inputs remain rejected.

All six triangles per pyramid, including internal faces, define geometric
intervals. Canonical world-coordinate plane predicates select ownership by
symbolic forward ray motion, then world +x/+y/+z for coplanar ties. Point/cell
IDs, enumeration, object order, and rank do not select owners. Instance vertices
are transformed into world coordinates before these decisions. Apex-only
contacts produce no positive-length interval or depth hit; entering apexes
retain their vertex value, and exiting apexes follow the half-open endpoint rule.

Each physical cell must occur once across ranks/domains, with disjoint interiors
and conforming shared bases, sides, edges, and apexes. A rank can own disconnected
pieces or multiple volume objects. Ghost duplicates, nonconforming interfaces,
AMR overlaps, and arbitrary overlapping media are outside this contract.

Ranks share one world-ray-origin sampling lattice. Automatic spacing is the
global union of volume instance bounds diagonal divided by 200; explicit spacing
must agree. Owned intervals use `[entry,exit)` and unit-distance opacity correction.
Geometric depth is Euclidean camera distance to owned entry, even at zero opacity.
The existing opaque pass broadcasts projected hit limits before local integration.

The sparse host/root transport gathers valid pixel-ID/RGBA/entry/exit records.
Root sorts all intervals front-to-back before adding opaque/background color once.
A rank's front/back intervals must not be flattened around another rank's middle
interval. Contributing positive-length overlaps reject collectively using the
existing boundary-roundoff tolerance. MPI integer counts and root memory still
bound this CPU correctness implementation; GPU execution, GPU-aware MPI, scalable
transport, and full standard MPI/unstructured extension conformance are unqualified.

## Rounded perspective-entry fix

The new subdivision/perspective fixture exposed an existing shared-tracer edge
case, also reproducible with one rank. `raytracing/Camera.cxx` perturbs zero
perspective direction components to `1e-7`. The global lattice's existing
roundoff rule can round a true entry just beyond distance 3 back to the sample
at 3. That sample can lie on the apex plane away from the apex, where no finite
native coordinates exist.

The pyramid sampler now uses the continuous apex value only when the first
owned lattice sample was rounded before geometric entry and its base fraction
is nonpositive. Other inverse failures still report errors. The coordinate
inverse remains strict for an off-apex point on the apex plane. Valid positive-
base-fraction near-apex samples retain full native interpolation: there is no
finite-radius near-tip snap and no change to the lattice phase or sample count.

`UnitTestANARIPyramidVolume.cxx` now independently reproduces that perspective
ray in Serial, compares against a constant-field tetrahedral reference, asserts
center sample count/depth, and checks that the strict inverse still rejects the
off-apex point. The MPI perspective/subdivision cases exercise it at all ranks.

## Permanent regressions

`UnitTestANARIMPIPyramidVolume.cxx` runs at 1, 2, and 3 ranks with the Serial
device. Float RGBA/depth tolerances are 3e-5, with exact finite-hit masks.
Fixtures and Serial references must validate collectively before rendering.
Coverage includes:

- Square, trapezoidal, and skew-apex pyramids; vertex/cell fields;
  orthographic/perspective cameras; automatic/explicit spacing; reordered IDs,
  cell/rank assignments, multiple local volumes, and transformed geometry.
- Complete Serial references and independent coarse-versus-subdivided
  representations of the same native field, for all three pyramid shapes.
- Independent closed-form ray/cone, `q*r*s`, lattice/opacity, silhouette, and
  entry-depth image oracles, including near/far, camera-inside, and zero-opacity.
- A magnified near-apex field below the old inverse's snap threshold, with a
  narrow typed transfer range and scaled unitDistance, under changed ownership.
- Six pyramids partitioning a cube: discontinuous shared side/edge/apex colors,
  clipping at the shared apex, reversed/reflected geometry, and world-axis
  ownership after transforms. Shared quad bases and a near plane through a
  shared base have independent two-color lattice assertions.
- Exact-apex first samples, apex-only contacts, far clipping before entry,
  reverse apex exits, and included exterior grazing edges.
- Two cuboids per unequal slab, each split into six pyramids. One rank owns
  front/back colored slabs while another owns the middle; swapped assignment
  and an independent RGB oracle check global interval ordering.
- Empty/all-empty ranks; opaque clipping with a surface on another rank;
  repeated opacity updates; persistent cell-data/geometry updates and
  redistribution on the same frame; overlap rejection/recovery.
- Reordered/split communicators and root-only frame mapping. The earlier hex
  suite now accepts a pyramid on one rank, compares it with Serial, and restores
  distributed hex rendering on the same collective frame.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` cases use 3 ranks. Paired PNGs and float metrics are saved under
`<mpi-build>/interop/anari/mpi-pyramid/n{1,2,3}/`. Color previews encode linear
frame values as sRGB over a fixed dark backdrop. Normal depth previews share
0-to-7 world-distance limits; near-apex zooms use 0.001-to-0.0015. Misses are dark.
Float channels, rather than quantized PNGs, determine numerical correctness.

Local validation: Release/Serial, MPICH 5.0.0, ANARI SDK 0.16.0. All 21 selected
native MPI CTests pass, together with 15 MPI-disabled entries covering
SourceInInstall setup/cleanup, MapperConnectivity, and the ANARI fixture,
camera/depth/image/sampling/instance and supported unstructured-volume tests.

| World ranks | Saved comparison cases | Maximum RGBA difference | Maximum depth difference | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 96 | 2.38419e-7 | 0 | 0 |
| 2 | 97 | 2.38419e-7 | 0 | 0 |
| 3 | 97 | 2.38419e-7 | 0 | 0 |

Only the two skew-apex coarse-versus-subdivided cases have nonzero RGBA
roundoff; all identical-tessellation Serial/MPI comparisons have zero float
error. Independent analytic checks have maximum RGBA/depth errors of
1.15945e-6 / 6.7485e-7. All 1,160 saved PNGs match their paired Serial/MPI
references after display conversion. The second split communicator accounts
for the extra case at larger world sizes. These are targeted CPU correctness
checks, not full-suite, GPU, or scalability qualification.

## Remaining scope and reference differences

Mixed-cell fields, warped bases/sided wedges, ghost/AMR ownership, GPU
qualification, scalable communication, and full extension conformance remain.
No new Ascent run is claimed. Tetrahedral subdivision, legacy near-apex snapping,
sampling phase, endpoint quadrature, transfer lookup, and shading can explain
reference differences; record them for user review. `vtkh_batch_10` /
`point_batch_10`, annotations, lights, and broader Blueprint fields remain deferred.
The older MPI fixture `valueRange` type audit remains a separate maintenance item.
