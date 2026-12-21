# Native MPI rectilinear volumes

The approved `viskores.structuredRectilinear` subtype now supports native MPI
frames. The [Serial input schema](anari-rectilinear-volumes.md) and existing
[MPI frame contract](anari-native-mpi-opaque.md) apply. No public parameter,
dependency, SDK modification, or exported Viskores C++ API is added.

## Partition, interpolation, and ghost semantics

Each contributing physical cell must have one retained copy across all ranks
and local domains. Cropped axis arrays can describe disjoint contiguous
partitions. Ghost halos may repeat neighboring cells provided their UInt8
`viskores.cellGhost` entries are nonzero off the owner. Replicated grids with
cyclic/disconnected ownership are supported through the same explicit masks.
Cells intentionally excluded everywhere have no retained copy.

Shared geometry must describe conforming coincident physical faces. Local
axes remain finite, strictly increasing Float32 arrays, and all scalar/mask
arrays use local X-fastest order. Raw index offsets or different local array
lengths do not determine physical sample positions. Native vertex interpolation
normalizes physical coordinates within each actual nonuniform cell; cell data
remains constant within its cell. No tetrahedral approximation is introduced.

Unmasked partitions retain compact Cartesian-product coordinates and implicit
structured connectivity. Ghost exclusions compact retained native hex topology,
coordinates, and associated scalars before tracing. This prevents ghost copies
from shadowing their retained owners or expanding active bounds. Arbitrary
ghost holes can produce multiple disconnected intervals per ray.

Ownership uses the existing canonical world-coordinate predicate: symbolic
forward ray motion, then world +x/+y/+z for remaining coplanar ties. Shared
face/edge decisions are independent of rank, partition axis, source array
indices, and whether a local field is compact or masked. Transformed vertices
are classified in world space; rotating a shared edge can change which physical
cell owns an exact grazing ray consistently in Serial and MPI.

## Sampling, composition, and failures

Automatic spacing is derived from the retained global union bounds; retained
domains must otherwise request matching explicit world-distance spacing.
Ghost-only ranks/domains contribute neither bounds nor sampling constraints.
All-ghost worlds follow the existing empty-volume collective path. Each rank
uses the same ray-origin lattice, half-open intervals, opacity correction,
and globally composited opaque depth limits.

Ranks retain individual owned intervals until sparse exchange and root depth
sorting. Interleaved front/back segments are not flattened locally. Background
is applied once after composition. Entry depth is Euclidean camera distance,
including zero-opacity fields. Non-root ranks cannot map their local canvas
as a global image.

Detected overlapping retained ray intervals and inconsistent retained-domain
sampling still reject collectively and clear stale depth. Corrected masks or
sampling settings recover the same frame. The renderer does not infer owners,
certify global mesh conformity, or implement general AMR refinement priority.
Source geometry/data validation remains the Serial field's responsibility.

The implementation removes the temporary rectilinear MPI rejection and reuses
the qualified connectivity tracer, ghost compaction, global sampling policy,
and sparse segment compositor. Existing uniform structured rendering keeps
its separate uniform fast path. No communication optimization is claimed.

## Permanent regression coverage

`UnitTestANARIMPIRectilinearVolume.cxx` runs at 1, 2, and 3 ranks with the Serial
device. Each result is checked against both a complete Serial rectilinear field
and independently assembled native hex geometry. Tests cover:

- Strongly nonuniform X/Y/Z axes, native physical-coordinate vertex interpolation,
  discontinuous three-dimensional cell colors, perspective/orthographic cameras,
  automatic spacing, and explicit spacing not aligned to partition boundaries.
- Cropped Z/X partitions with ghost halos, disjoint unmasked X/Y/Z partitions,
  two-cell ghost layers, cyclic ownership, multiple local domains, and split/
  reversed communicators. Array lengths and local logical offsets vary by rank.
- Ghost-only ranks/root, all-ghost worlds, empty local domains with a different
  requested spacing, and distant ghost-only coordinates. These must not change
  active sampling bounds or the complete Serial image.
- Independent physical-coordinate trilinear, lattice/opacity, silhouette, and
  entry-depth image oracles. Near-roundoff transfer-bin/sample ties are excluded
  from oracle color assertions while hit masks and depth remain checked.
- Closed-form shared-face/edge center rays at rank cuts for 2/3-rank layouts,
  crossing colored layers, interleaved intervals, and world-axis ownership after
  rotation/nonuniform scaling. Native hex references provide a second geometry
  representation for every saved comparison.
- Opaque clipping contributed by another rank, transformed plots, near/far
  clipping, camera-inside views, and zero-opacity entry-depth preservation.
- Persistent mask-only migration, a ghost-only root, all-ghost transitions,
  scalar and nonuniform-axis updates, duplicate retained-owner rejection, and
  sampling mismatch/recovery on the same frame, for both scalar associations.

The earlier MPI hex suite now accepts active/all-ghost rectilinear fields on
one rank, compares against Serial, and restores unstructured rendering on the
same collective frame.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume|GhostVolume|RectilinearVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Paired color/depth PNGs and float metrics
are saved under `<mpi-build>/interop/anari/mpi-rectilinear/n{1,2,3}/`.
Color previews are sRGB over a dark backdrop; depth uses a fixed 0-to-7 world
distance scale with dark misses. Correctness uses original Float32 channels,
3e-5 comparison tolerance, and exact finite-depth masks.

## Qualification results

The Release build with the Serial device, MPICH 5.0.0, and ANARI SDK 0.16
passed all 30 native MPI regression entries and all 18 selected Serial entries,
including Serial rectilinear rendering and connectivity tracing.

| MPI ranks | Saved scene comparisons | Color/depth PNGs | Maximum float color/depth difference |
| --- | --- | --- | --- |
| 1 | 86 | 344 | 0 / 0 |
| 2 | 89 | 356 | 0 / 0 |
| 3 | 89 | 356 | 0 / 0 |

All 264 comparisons match both the complete Serial rectilinear reference and
the independently assembled native hex reference exactly in Float32 RGBA,
depth, and finite-depth masks. All 1,056 saved PNGs match their paired reference.
The larger communicators additionally exercise sampling mismatch/recovery and
an extra split-communicator case.

The independent image oracle checked 96,768 rays per rank-count run (290,304
total). Maximum absolute errors were 5.08951e-7 in RGBA and 1.81232e-7 in depth.
The closed-form shared-face/edge checks and persistent ownership-update cases
also passed. These results establish correctness for the covered scenes; they
do not establish communication scalability or GPU behavior.

## Remaining scope and Ascent references

This is targeted CPU/Serial-backend MPI correctness qualification. GPU execution,
scalable exchange, performance, general AMR/refinement ownership, and full standard
extension conformance remain unqualified. Mask changes still rebuild retained
topology; sparse gather/sort at root is unchanged.

No production Ascent changes or new Ascent run is claimed. Native interpolation,
sampling phase, transfer lookup, and shading can explain reference differences;
record them for review. `vtkh_batch_10` / `point_batch_10`, annotations, lights,
and broader Blueprint fields remain deferred.
