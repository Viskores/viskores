# Native MPI hexahedral volumes

The Viskores ANARI device accepts validated convex, planar-faced hexahedral
`unstructured` fields in the existing opt-in `viskores.mpi` frame mode.
The [hex input/interpolation contract](anari-hexahedral-volumes.md) and
[MPI frame/communicator contract](anari-native-mpi-opaque.md) still apply.
No public C++ API, dependency, or production Ascent integration is introduced.

## Sampling, ownership, and compositing

The Serial hex milestone already produces geometric, owned per-cell intervals
through the aligned connectivity tracer. This milestone enables those intervals
in the existing MPI compositor. It removes the Serial-only hex guard and
qualifies the existing ownership and transport with distributed hex fixtures.

Each physical cell must occur once across all domains and ranks, with disjoint
interiors and conforming shared faces/edges/vertices. A rank can own several
disconnected pieces or several local volume objects. Fields remain homogeneous;
different homogeneous tetrahedral and hexahedral fields may coexist in one world.
Ghost duplicates, AMR overlap, and nonconforming meshes are not supported.

All ranks trace the same camera rays and use one world-space ray-origin sampling
lattice. Automatic spacing uses the diagonal of the global union of volume
instance bounds divided by 200; explicit spacing must agree across volumes.
Samples use half-open intervals `[entry, exit)`, with unit-distance opacity
correction. Trilinear vertex interpolation remains in the original hex;
discontinuous cell values come from the geometrically owning cell. Geometric
entry depth is retained at zero opacity.

On an exact shared boundary, ownership follows a symbolic movement forward
along the ray. If the ray lies in a face, world +x, then +y, then +z resolves
the tie. Canonically ordered face coordinates define the plane predicate;
local point/cell IDs, enumeration, object order, and rank IDs do not select the
owner. Instance vertices are transformed to world coordinates before tracing,
so rotated/scaled instances use the same world-axis rule. Approximate locator
results seed the exact face checks; adjacency and a local-cell fallback handle
partition fans and disconnected ownership. External coplanar faces follow the
same convention, which can exclude a grazing ray on an exterior maximum face.

Opaque rendering establishes the globally nearest surface and broadcasts its
projected-depth limit. Ranks clip local volume integration to that limit, pack
valid pixel-ID/RGBA/entry/exit records, and gather them to communicator rank zero.
Root sorts intervals per pixel, composites front-to-back, adds opaque color
behind volumes, and applies the background once. Positive-length contributing
overlaps reject the frame collectively, with the existing small boundary
roundoff tolerance. A rank's intervals are never flattened before ordering.

This is the same sparse host/root transport used by structured and tetrahedral
volumes. It remains a CPU correctness implementation, bounded by MPI integer
counts and root memory; this milestone makes no scalability or GPU-aware-MPI
claim. The full standard MPI and unstructured-field extensions are not advertised.

## Regression tests and images

`UnitTestANARIMPIHexVolume.cxx` is registered with 1, 2, and 3 ranks using the
Serial device. Each distributed scene is compared with a complete Serial ANARI
scene. Tests require float RGBA/depth errors below 3e-5 and exact finite-hit masks.
Independent analytic center-ray color/depth assertions establish face, edge,
and clipped-vertex ownership, including discontinuous cell values. PNGs are
previews; float assertions are the numerical checks.

Coverage includes:

- Vertex/cell fields; perspective/orthographic cameras; automatic/explicit
  spacing; unequal slabs and interleaved cell ownership; reversed point IDs,
  local enumeration, and rank ownership; multiple local volume objects.
- Exact shared quad faces, shared edges, a near plane through a shared vertex,
  face-crossing rays, reverse views, zero opacity, and repeated opacity updates.
- Empty ranks and worlds; global opaque clipping with a surface on another
  rank; transformed instances against baked world-coordinate references.
- Tapered planar-faced cells with non-affine coordinate inversion and a
  trilinear field; transformed tapered cells and a multi-bin transfer function.
- Persistent-frame cell-data changes, geometry changes, and redistribution
  across ranks; complete Serial references after each change.
- Overlap rejection/recovery, reordered/split communicators, and rank-zero-only
  channel mapping. The tetrahedral MPI test additionally validates a mixed
  tetrahedral/hex world and restoration after removing the hex.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Opaque|Volume|TetraVolume|HexVolume)(_mpi|_1_ranks|_2_ranks)$'
```

Generated `_mpi` tests use 3 ranks. Paired color/depth PNGs and per-case float
metrics are saved under `<mpi-build>/interop/anari/mpi-hex/n{1,2,3}/`.
Depth previews use the same 2-to-7 world-distance scale for every case; misses
are dark. Color previews encode the linear frame values as sRGB over a fixed
dark viewing backdrop.

Local validation: Release/Serial, MPICH 5.0.0, ANARI SDK 0.16.0.

| World ranks | Saved comparison cases | Maximum RGBA error | Maximum depth error | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 32 | 0 | 0 | 0 |
| 2 | 33 | 0 | 0 | 0 |
| 3 | 33 | 0 | 0 | 0 |

The additional case at larger world sizes comes from the second split
communicator. All 392 saved PNGs match their Serial/MPI counterparts exactly.
All 12 selected native MPI CTests and 12 MPI-disabled CTest entries pass,
including Ascent-derived fixtures, cameras, depth, image generation, volume
sampling, tetrahedral/hex rendering, instances, MapperConnectivity, and
SourceInInstall with setup/cleanup. These are targeted CPU checks, not full-suite
or GPU qualification.

Validity-certified warped hexes now also have
[native MPI support](anari-native-mpi-warped-hexahedral-volumes.md). The previous
Serial-only guard is removed; field-only warped-to-planar updates remain tested
at 1/2/3 ranks.
Folded and uncertified warped cells remain invalid. Wedges, pyramids,
mixed-cell fields, ghost/AMR ownership,
GPU qualification, and scalable transport remain future work. No new Ascent
run is claimed. Sampling phase, endpoint rules, transfer-table lookup, and
shading can explain reference differences and remain recorded for review.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred.
