# Serial ghost-cell exclusion

ANARI-Viskores `unstructured` fields accept the optional device parameter
`viskores.cellGhost`, approved for this milestone. It is an `ANARI_ARRAY1D` of
`ANARI_UINT8` with exactly one value per source cell:

- Zero retains the cell; any nonzero value excludes it.
- An absent parameter retains every source cell. An all-zero mask preserves
  the existing representation and bounds behavior.
- Source cell order determines mask association, independently of connectivity
  starts or point IDs. Vertex/cell scalar associations retain their meanings.
- Excluded cells contribute neither color nor geometric entry depth.
- All-masked input is valid and renders background only, with infinite depth
  where there is no other geometry. Its world bounds are empty.

This is a Viskores device parameter, not a claim of a standard ANARI ghost
extension. Existing scalar encodings and native tet/hex/wedge/pyramid validity
rules remain. Source array lengths, connectivity, scalar/coordinate finiteness,
and individual cell geometry are still validated, including excluded cells.
The mask is not a way to bypass malformed source input.

```
std::vector<viskores::UInt8> ghosts = { 0, 1, 0, 255 };
anari_cpp::setParameterArray1D(
  device, field, "viskores.cellGhost", ghosts.data(), ghosts.size());
anari_cpp::commitParameters(device, field);
```

Map/unmap of an attached mask array updates the field through the existing
change observer, without recommitting the field, volume, world, or frame.
Replacing or unsetting the parameter requires a field commit. Wrong element
types and short/long masks invalidate the field; correcting the parameter
recovers the same scene/frame without stale color or depth.

## Implementation and boundary semantics

`UnstructuredField::finalize()` retains visible native connectivity and compacts
the referenced points and the associated scalar values when exclusions exist.
Masked duplicate cells therefore disappear before interface validation,
adjacency construction, point location, BVH construction, and interval tracing.
A locator cannot select an excluded duplicate instead of its retained owner.
Mixed-interface checks apply to the retained topology.

Point compaction removes ghost-only outliers from world bounds and automatic
sample spacing. Empty volumes are skipped by Serial and MPI frame rendering; they
cannot alter another volume's spacing or instantiate an empty connectivity
tracer. Native interpolation, the ray-origin lattice, unit-distance opacity,
and geometric entry depth remain unchanged.

The retained mesh uses the existing canonical half-open face/edge convention.
An exact grazing ray on a newly exterior face can be excluded by that rule,
just as it is in a physically removed-cell reference. No new tie rule transfers
ownership across a missing physical region. Masked overlapping duplicates are
permitted; retained cells still require disjoint interiors and conforming
complete interfaces. This does not implement ghost inference, automatic
overlap resolution, refinement priority, or AMR ownership.

Compaction is host-side during field rebuilding, consistent with the existing
input validation/copy path. It costs temporary point-remapping/scalar storage
and rebuilds topology after mask updates. Mask-free fields do not allocate a
per-cell selection list. No new dependency, public Viskores C++ API, or GPU
worklet abstraction is introduced. GPU execution/performance is unqualified.

## Regression tests and images

`UnitTestANARIGhostVolume.cxx` is a permanent device-source test. It compares
original meshes plus masks with independently constructed meshes where the
excluded cells and unused points have been physically removed. Coverage includes:

- All 16 cell-mask combinations in a connected four-type mesh, with vertex and
  cell scalars, perspective/orthographic cameras, automatic/explicit spacing,
  transformed geometry, reordered cells/points, absent masks, and all-zero masks.
- Overlapping ghost duplicates before/after their retained owners, every native
  cell type, mixed duplicate fields, and warped hex interpolation.
- Shared cross-type triangles, square/trapezoidal quads, and edges. Independent
  analytic center rays check ownership, sample opacity, geometric entry depth,
  and excluded exterior grazing rays. Excluding a front cell changes depth to
  the first retained entry; zero opacity preserves that retained geometric depth.
- A distant ghost-only hex, visible companion volumes, and an all-masked field
  beside another volume. These detect unwanted automatic-spacing effects.
- Live mask array unmap, replacement, unset, all-masked transitions, source
  topology changes, invalid mask type/length, stale-channel clearing, and recovery.
- World bounds agree with retained geometry; valid empty fields render without
  a local frame error.

Images/float metrics are saved under `<serial-build>/interop/anari/ghost-volume/`.
Color previews are sRGB over a fixed dark backdrop; depth previews use a common
0-to-6 world-distance scale, with dark misses. Correctness uses Float32 channels
and exact finite-depth masks, with 2e-5 equivalent-scene and 3e-5 analytic tolerance.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^(SourceInInstall|UnitTestMapperConnectivity|UnitTestANARI(AscentFixtures|Camera|Depth|RenderImages|VolumeSampling|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume|GhostVolume|Instances))$'
```

Local Release/Serial validation uses ANARI SDK 0.16 and MPICH 5.
All 17 selected MPI-disabled CTest entries and 27 native MPI entries
pass, including SourceInInstall setup/cleanup and the collective ghost-mask
acceptance/update checks. All 524 saved PNGs match their masked/removed counterparts
after display conversion; the float equivalent-scene comparisons are also exact.

| Check | Comparisons | Maximum RGBA difference | Maximum finite depth difference |
| --- | ---: | ---: | ---: |
| Masked versus physically removed fields | 131 | 0 | 0 |
| Independent analytic boundary rays | — | 1.78814e-7 | 2.49118e-8 |

## Native MPI qualification

Native MPI exclusion is now qualified with duplicate layers, cross-type
boundaries, ghost-only ranks/domains, all-ghost worlds, and mask-only migration
at 1/2/3 ranks. See [the MPI contract and tests](anari-native-mpi-ghost-cell-exclusion.md).
Each contributing physical cell requires one retained owner across ranks/domains.
Empty-bound volumes are ignored by global sampling and composition; retained
sampling mismatches and detected retained overlap still reject collectively.
General AMR/refinement ownership and scalable/GPU execution remain separate.

No production Ascent changes or new Ascent comparisons are claimed. Its configured
ghost field names/encodings and nestset-derived coverage need explicit mapping
to the device mask in future integration. General AMR ownership remains separate.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred.
