# Serial hexahedral-volume milestone

The Viskores ANARI device accepts homogeneous `unstructured` fields containing
convex, planar-faced hexahedra (`cell.type=12`) through `transferFunction1D`.
Implementation and regression tests are in Viskores; Ascent remains a reference
source. There is no new dependency or public C++ API.

Subsequent milestone: [Serial warped hexes](anari-warped-hexahedral-volumes.md)
are now supported through bilinear faces and conservative injectivity
validation. The aligned path uses bilinear face intersections for planar hexes
as well. The restrictions and original validation results below describe the
first planar-hex milestone; the linked document defines the warped extension.

## Input and geometry contract

The array names and scalar formats follow the
[tetrahedral input contract](anari-tetrahedral-volumes.md), with eight indices
per hex in Viskores/VTK hex ordering. `cell.index` indexes the flat UInt32
connectivity array. Each field must contain only tetrahedra or only hexahedra;
different homogeneous fields can coexist in a Serial world. Vertex scalars use
trilinear interpolation; cell scalars are constant, and vertex data takes
precedence when both are supplied. Float64 scalar input is converted to Float32;
the existing fixed-point normalization and finite-value validation apply.

Hex validation checks distinct vertices, nondegenerate planar faces, strictly
convex quad edges, and all nonincident vertices strictly inside each face's
half-space. Planarity is checked against the stored Float32 coordinates in
Float64, using 128 double machine epsilons times the cell's maximum vertex
distance. Independently rounded coordinates can therefore fail planarity even
if their generating geometry was planar. Invalid geometry is reported and
invalidated; correcting/recommitting arrays recovers the field and clears stale
output. Nonplanar bilinear faces, concave/folded cells, mixed-cell fields, and
ghost/overlap ownership are outside this first hex milestone.

Native MPI hex rendering is now enabled and has
[separate ownership and 1/2/3-rank regressions](anari-native-mpi-hexahedral-volumes.md).
The original Serial-only guard and its rejection test were replaced by mixed
tetrahedral/hex acceptance tests. Structured MPI and tetrahedral MPI rendering
retain their existing contracts.
The full unstructured-field extension is still not advertised: wedges,
pyramids, and general warped hex geometry remain unimplemented.

## Source audit and implementation

- `CellSampler.h` already dispatches hex scalar interpolation through
  `CellInterpolate` and world-to-parametric conversion. Its generic path ignores
  the conversion status. LCL's generic Newton solver defaults to a 1e-3
  parametric update threshold and ten iterations. Reusing it unchanged can
  perturb transfer-function bins in non-affine cells.
- `CellIntersector.h` and the connectivity builder split quad faces into
  triangles. `QuadIntersector.cxx` also assumes a planar quad when computing
  the ray distance. A triangulated warped quad is not the bilinear boundary of
  a trilinear hex; silently accepting it would give inconsistent entry depth,
  containment, and interpolation. This milestone validates planarity first.
- The ANARI opt-in aligned tracer now dispatches midpoint ownership by actual
  cell shape. Hexes use canonical face planes and the same forward-ray, then
  world +x/+y/+z boundary convention as tetrahedra. The approximate locator is
  only a seed; adjacency and a local-cell fallback resolve the geometric owner.
- Hex parametric coordinates are found by refining the trilinear map with its
  analytic Jacobian in the ray precision, with a bounded iteration count and
  checked inversion status. Relative coordinates reduce translation loss.
  Scalar interpolation reuses `CellInterpolate` on values relative to the
  first vertex, preserving constant fields exactly. Cells are not split into
  tetrahedra for interpolation: a field such as `u*v*w` remains trilinear.
- Internal face events, half-open world-space sample intervals, shared/default
  spacing, opacity correction, geometric entry depth at zero opacity, instance
  vertex transformation, opaque clipping, and per-pixel fragment ordering all
  reuse the existing aligned path. Legacy non-opt-in and energy paths remain
  unchanged.

## Permanent tests and images

`UnitTestANARIHexVolume.cxx` saves color/depth PNGs and `metrics.txt` under
`<build>/interop/anari/hex-volume/`. Color previews encode linear RGBA as sRGB
over a dark backdrop. Depth uses a fixed 0-to-6 camera-distance scale; misses
are dark. Float comparisons are the correctness checks, not the PNG previews.

Coverage includes:

- A cube against `structuredRegular`, with perspective/orthographic cameras,
  automatic/explicit spacing, and the trilinear field `u*v*w`.
- A tapered planar-faced hex with a non-affine coordinate map, checked against
  independent ray/plane entry depth, trilinear scalar values, transfer bins,
  and constant-medium absorption across hundreds of interior rays.
- Vertex/cell data and precedence, connected cells with discontinuous values,
  reversed local numbering and cell enumeration, and exactly coplanar ownership.
- Rotated/nonuniformly scaled/translated instances against baked geometry;
  near/far clipping, camera-inside, zero opacity, global opaque clipping,
  disconnected components interleaved with another volume, and object reversal.
- Float64 and normalized scalars, live scalar/coordinate unmap notifications,
  topology replacement, invalid geometry/arrays, and recovery without stale data.
- The subsequent MPI milestone checks mixed tetrahedral/hex composition and
  removing a hex from a persistent frame, with 1, 2, and 3 ranks.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing
ctest --test-dir <serial-build> --output-on-failure -R '^UnitTestANARIHexVolume$'
```

Reference and analytic color/depth tolerances are 2e-5 and 3e-5 respectively;
finite-hit masks must agree. Analytic checks exclude grazing rays and sample/bin
roundoff ambiguity, while separate tests exercise exact shared boundaries.
Local qualification uses Release/Serial and ANARI SDK 0.16.0. GPU execution
remains unqualified. Native MPI hex support is covered by the subsequent
milestone linked above.

Local validation passed 12 targeted Serial CTest entries, including HexVolume,
TetraVolume, the Ascent-derived fixtures, cameras, depth, render images, volume
sampling, instances, MapperConnectivity, and SourceInInstall with setup/cleanup.
At the original Serial milestone, all nine native MPI tests passed with 1, 2,
and 3 ranks, including the then-applicable Serial-only hex rejection/recovery
assertions. The hex Serial test saves 40 PNGs. Current MPI coverage is recorded
in the subsequent milestone.

| Comparison | Maximum RGBA error | Maximum finite-depth error |
| --- | ---: | ---: |
| Structured/reference scenes, updates, and permutations | 1.47521e-5 | 4.76837e-7 |
| Independent absorption, interpolation, and entry-depth oracle | 2.08951e-7 | 9.83318e-7 |

All eight saved hex-versus-structured color/depth PNG pairs are identical after
display conversion; the float assertions above retain the small differences.

Small structured-reference differences are consistent with Float32 structured
interpolation versus Float64 hex coordinate/interpolation arithmetic and
quantized transfer-table lookup. They are within the stated float tolerances;
this is not a claim of bitwise equality between the two implementations.

No new Ascent run is claimed. Ray phase, endpoint rules, transfer-table lookup,
and shading may explain reference differences. General warped-face support
needs a consistent bilinear intersection/containment design before accepting
such cells. `vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader
Blueprint fields remain deferred.
