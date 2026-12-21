# Native MPI tetrahedral volumes

The ANARI device accepts tetrahedral `unstructured` / `transferFunction1D`
volumes in its opt-in `viskores.mpi` frame mode. This extends the existing
[MPI frame contract](anari-native-mpi-opaque.md) and reuses the
[Serial tetrahedral input contract](anari-tetrahedral-volumes.md).
No Ascent runtime change or additional dependency is required.

## Ownership and sampling

Input cells must have disjoint interiors and conforming shared faces, edges,
and vertices. Each physical cell appears once across all domains and ranks.
Local vertex and cell numbering, enumeration order, and rank assignment do not
define ownership. Duplicate ghost cells, AMR overlaps, and nonconforming meshes
are outside this milestone.

All ranks use the same camera rays and world-space sampling lattice. Shared
automatic spacing is the diagonal of the union of volume-instance bounds
divided by 200; explicit spacing must agree across all MPI volumes. Samples
belong to half-open intervals `[entry, exit)`. Opacity uses the existing
unit-distance correction. Depth is geometric volume entry, even at zero opacity.

On an exact shared boundary, ownership follows a symbolic movement forward
along the ray. If the ray lies in the face, world +x, then +y, then +z breaks
the tie. The first nonparallel direction selects the owning half-space.
The ANARI adapter transforms instance vertices to world coordinates before
tracing, so rotation and scaling preserve world-space ownership without adding
a public tracer API. External coplanar boundaries follow
the same rule; a grazing ray can therefore be excluded on an exterior face.
Canonical coordinate ordering of face vertices makes the plane predicate
independent of local IDs. Its double-precision cancellation bound is shared by
both sides of a face, rather than scaling with each tetrahedron's height.

The opt-in connectivity-tracer path preserves internal face events and returns
individual owned cell intervals. A midpoint ownership query prevents empty gaps
or an unowned coplanar interval from contributing. The approximate locator only
seeds the geometric ownership check; adjacency and a local-cell fallback handle
disconnected partition fans at shared edges and vertices. Vertex data is
interpolated in the owning cell; discontinuous cell data follows the same rule.

ANARI camera rays retain their Float32 construction. Tetrahedral face traversal,
instance vertex transformation, ownership tests, and interpolation coordinates use Float64;
frame color and depth remain Float32. The Float64 triangle intersector rejects
coplanar cancellation before computing a face event, and the Float64 BVH treats
zero ray components as exact parallel slabs, including both boxes on a shared
plane. Double triangle edge tests reuse `DifferenceOfProducts` to preserve
shared-edge hits under fused arithmetic. The legacy Float32 BVH/triangle paths
are unchanged.

## MPI compositing

Opaque rendering first establishes the globally nearest surface and broadcasts
its projected-depth limit. Each rank traces its local volumes up to that limit
and packs valid intervals as pixel ID, premultiplied RGBA, entry, and exit.
Counts and sparse records are gathered to communicator rank zero. Root sorts
by pixel and entry, composites front-to-back, adds opaque color behind volumes,
and applies the background once. Positive-length overlapping intervals are
rejected collectively, allowing only the existing small boundary-roundoff
tolerance. Rank IDs never resolve overlapping media.

Structured and tetrahedral volumes share this transport. Gather storage scales
with the number of valid interval records, rather than padding every local
interval to a full image on every rank. It is still a host/root correctness
implementation: cell intervals can be numerous, MPI counts are bounded by
`int`, and root storage/communication do not scale indefinitely. Allocation,
tracing, and packing failures are agreed before subsequent collectives.

## Regression tests

`UnitTestANARIMPITetraVolume.cxx` runs with 1, 2, and 3 ranks using the Serial
device. Each distributed scene is compared with an unpartitioned Serial ANARI
reference. Assertions check float RGBA and finite depth within 3e-5, exact hit
masks, and independent analytic boundary color/depth. PNGs are previews.

Coverage includes vertex/cell data; perspective/orthographic cameras; automatic
and explicit spacing; unequal and interleaved partitions; reversed local IDs
and rank ownership; multiple local domains; empty ranks and worlds; shared-face,
edge, and clipped-vertex ownership; rays crossing a face; reverse views;
transformed instances versus baked world geometry; zero opacity and updates;
global opaque clipping; reordered/split communicators; and collective overlap
rejection/recovery. Portable worklet predicates also check coplanar triangle
permutations and exact-parallel BVH slabs.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume)(_mpi|_1_ranks|_2_ranks)$'
```

The `_mpi` tests use 3 ranks. Color/depth PNGs and per-case float metrics are
saved under `<mpi-build>/interop/anari/mpi-tetra/n{1,2,3}/`. Depth previews share
a fixed 2-to-7 world-distance scale; misses are dark. Color previews encode the
linear frame values as sRGB over a fixed dark viewing backdrop.

Local validation: Release/Serial, MPICH 5.0.0, ANARI SDK 0.16.0.

| World ranks | Saved cases | Maximum RGBA error | Maximum depth error | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 24 | 0 | 0 | 0 |
| 2 | 25 | 0 | 0 | 0 |
| 3 | 25 | 0 | 0 | 0 |

The additional case at larger world sizes comes from the second split
communicator. All 296 PNGs match their corresponding Serial/MPI counterpart
exactly. All nine selected MPI CTests pass, as do 11 MPI-disabled CTest entries:
AscentFixtures, Camera, Depth, RenderImages, VolumeSampling, TetraVolume,
Instances, MapperConnectivity, and SourceInInstall with setup/cleanup.
These are targeted CPU results, not full-suite or GPU qualification.

GPU execution, GPU-aware MPI, scalable compositing, additional unstructured
cell shapes, ghost/AMR ownership, and full `KHR_DATA_PARALLEL_MPI` conformance
remain future work. No new Ascent run is claimed. Sampling phase, endpoint
rules, transfer-table lookup, and shading can explain reference differences.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
field coverage remain deferred.

Subsequent milestone: [native MPI planar-faced hexes](anari-native-mpi-hexahedral-volumes.md)
are now supported. The tetrahedral regression additionally saves a mixed
tetrahedral/hex Serial/MPI comparison (four extra PNGs per world-rank count),
and verifies restoration after removing the hex from a persistent frame.
The table and 296-PNG count above record the original tetrahedral milestone.
