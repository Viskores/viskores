# Native MPI ghost-cell exclusion

Native MPI frames now accept the existing UInt8 `viskores.cellGhost` parameter
on `unstructured` fields. Zero retains a source cell, any nonzero value excludes
it, and absence retains every cell. The [Serial input contract](anari-ghost-cell-exclusion.md)
and [MPI frame/communicator contract](anari-native-mpi-opaque.md) apply. No new
parameter, public C++ API, dependency, or production Ascent change is introduced.

## Distributed input and ownership

Each contributing physical cell must have exactly one retained copy across all
ranks and local domains. Other copies must be masked. Cells intentionally
excluded from the rendered scene can have no retained copy. Ownership is
explicit in the masks; rank IDs do not choose a winner or infer an owner.

The existing field rebuild removes ghost cells and orphaned coordinates before
interface validation, adjacency, location, acceleration construction, and ray
tracing. Native tetrahedral, hex, wedge, and pyramid interpolation is preserved.
Warped hex faces retain exact bilinear intersections and both roots. Ghost
duplicates cannot become candidate owners or contribute color or entry depth.

Retained cells use the existing canonical world-coordinate face/edge rule:
symbolic forward ray motion, then world +x/+y/+z for remaining coplanar ties.
The same rule applies across rank boundaries and matching cross-type faces.
Instance coordinates are transformed before ownership decisions. Geometric
entry depth survives zero opacity. Existing exterior grazing/half-open semantics
match a mesh where the ghost cells have been physically removed.

Retained interiors must be disjoint with conforming complete shared faces.
Source per-cell geometry, array types/lengths, connectivity, and finite values
are still validated, including ghosts. Masks permit duplicate excluded topology;
they do not bypass malformed source input. No global mesh-conformity check or
automatic AMR refinement priority is added. Missing owners are not inferred.

## Active bounds, sampling, and composition

The frame now skips empty-bound volumes in both Serial and MPI. This removes
the temporary ghost-mask rejection while excluding all-ghost local domains
from global bounds and sampling constraints. A ghost-only rank may use a
different local sample-distance setting without affecting retained domains.
If every volume on every rank is ghost-only, the existing no-volume collective
path preserves the globally composited opaque image/background and miss depth.

Automatic spacing uses only retained global bounds, including instance
transforms; matching explicit world-space spacing remains required among
retained domains. Ghost-only distant points do not expand those bounds. The
ray-origin lattice, opacity correction, global opaque clipping, sparse owned
interval exchange, root depth sorting, and single background application remain.
Disconnected front/back intervals are not flattened before global ordering.

Detected positive-length overlap among retained ray intervals still rejects
collectively. The regression deliberately retains the same cell on multiple
ranks, verifies rejection/cleared depth, corrects the masks, and reuses the
frame successfully. This is an overlap check on traced rays, not certification
of a globally valid distributed mesh.

## Permanent regressions

`UnitTestANARIMPIGhostVolume.cxx` runs at 1, 2, and 3 ranks with the Serial
device. Every rank starts with replicated mixed-cell source geometry, off-rank
ghost copies, extra local ghost duplicates, and distant ghost-only geometry.
Complete Serial references contain each retained physical cell once, without
a ghost mask. Source ghost-only cell values deliberately differ from retained
values to expose accidental contributions.

Coverage includes:

- Connected four-type meshes, vertex/cell data, perspective/orthographic cameras,
  automatic/explicit spacing, shifted rank ownership, reversed local IDs/order,
  reflected geometry, transforms, warped hexes, and trapezoidal interfaces.
- Multiple local domains, ghost-only domains with a different requested spacing,
  ghost-only ranks/root, all-ghost worlds, and opaque clipping contributed by
  another rank. Repeated opacity updates preserve geometric entry depths.
- Independent analytic colors/depths for shared cross-type triangles/quads,
  shared edges, near/far clipping, transformed world-axis ownership, warped
  multiple intervals, and interleaved mixed-field segments. Each boundary case
  is repeated under three cell-to-rank assignments with ghosts present.
- Mask-only migration through array map/unmap without recommitting field,
  volume, world, or frame; migration to one owner leaving root ghost-only;
  all-ghost transitions; globally excluding a front cell; scalar and coordinate
  updates; duplicate retained-volume/cross-rank-owner rejection and recovery;
  retained sampling mismatch/recovery; split/reversed communicators; root-only mapping.

The earlier MPI hex suite now accepts partial/all-ghost fields on one rank,
compares with Serial, unsets the mask, and restores full distributed rendering.
The separate Serial ghost suite retains its removed-cell, bounds, invalid-mask,
observer, and native interpolation tests.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume|GhostVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Paired images and float metrics are saved
under `<mpi-build>/interop/anari/mpi-ghost/n{1,2,3}/`. Color PNGs are sRGB
previews over a dark backdrop; depth uses a fixed 0-to-7 world-distance scale,
with dark misses. Float32 comparisons use 3e-5 tolerance and exact finite-hit masks.

Local Release/Serial validation uses MPICH 5.0.0 and ANARI SDK 0.16.0. All 27
native MPI CTests pass, together with 17 MPI-disabled CTest entries covering
SourceInInstall setup/cleanup, MapperConnectivity, and the ANARI fixture,
camera/depth/image/sampling/instance and supported volume/ghost suites.

| World ranks | Saved comparison cases | Maximum RGBA difference | Maximum finite depth difference | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 82 | 0 | 0 | 0 |
| 2 | 85 | 0 | 0 | 0 |
| 3 | 85 | 0 | 0 | 0 |

Independent analytic center-ray RGBA/depth errors are at most
2.34886e-7 / 2.49118e-8. The extra comparisons at larger sizes cover the second
split communicator, cross-rank duplicate-owner recovery, and retained sampling
recovery. All 1,008 saved PNGs match their paired Serial/MPI references after
display conversion. These are targeted CPU correctness checks, not full-suite,
GPU, or scalability qualification.

## Scope and follow-up

This qualifies explicit masks on supported native unstructured volumes with
the Serial backend. GPU execution, scalable transport, general AMR/refinement
ownership, broader warped-cell validity, and full standard extension conformance
remain unqualified. Sparse gather/sort at root is unchanged. Mask updates still
rebuild retained topology; no performance improvement is claimed.

No new Ascent run is claimed. Mapping configured ghost names/bit encodings and
nestset-derived covered cells belongs to future integration. General AMR
ownership is separate from explicit exclusion. `vtkh_batch_10` / `point_batch_10`,
annotations, lights, and broader Blueprint fields remain deferred.
