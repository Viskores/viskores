# Serial wedge volumes

The ANARI `unstructured` field accepts homogeneous six-node wedges (`cell.type`
13) in Serial frames. This extends the existing tetrahedral/hex input path;
there are no new public C++ APIs or dependencies. Native MPI wedges are now
also supported; see the [MPI wedge contract and tests](anari-native-mpi-wedge-volumes.md).
The geometry validity and interpolation rules below apply to both modes.

## Source audit and interpolation

- `lcl/Wedge.h` defines reference vertices `(0,0,0)`, `(1,0,0)`, `(0,1,0)`,
  `(0,0,1)`, `(1,0,1)`, `(0,1,1)` and the six-node wedge basis. The legacy
  `CellSampler<CELL_SHAPE_WEDGE>` already uses native wedge interpolation.
- The ANARI aligned path in `ConnectivityTracer.cxx` previously dispatched
  non-hex containment and point interpolation as tetrahedra. It now dispatches
  wedges explicitly, while leaving legacy non-aligned and energy paths intact.
- With `r>=0`, `s>=0`, `r+s<=1`, `0<=t<=1`, the basis is
  `[(1-r-s)(1-t), r(1-t), s(1-t), (1-r-s)t, rt, st]`.
  The same basis maps coordinates and scalar values. The internal wedge helper
  uses a bounded damped Newton inverse with relative coordinates and the
  existing internal 3x3 solve. Scalars use relative interpolation through
  `CellInterpolate`, preserving constants at transfer-function knots.
- The `rt` regression field is deliberately non-affine. A tetrahedral
  decomposition changes its interior interpolation and is not an equivalent
  point-field implementation. Tetrahedral references are used only for constant
  fields to check geometry, depth, and sampling independently.

## Geometry, face events, and validity

The first supported class has two triangular caps and three strictly convex
planar quadrilateral sides. Straight prisms, tapered prisms, affine transforms,
reflected parameterizations, and nonparallel triangular caps are supported.
Collapsed, coincident, crossed, concave, folded, singular, nonfinite, and
warped-sided inputs reject explicitly. Float32 vertex coordinates that do not
satisfy the conservative planar-face tolerance also reject; no triangulated
approximation is silently substituted for a warped side.

Validation checks face planarity, convex turns, and every other vertex strictly
inside each face plane. It additionally checks the determinant of the native
wedge Jacobian over the entire reference prism. That determinant is affine in
`r,s` and quadratic in `t`; testing each triangular corner's endpoints and any
interior quadratic extremum establishes a consistent nonzero sign throughout.
The accepted convex boundary and nonsingular map preserve the wedge interior.

`CellIntersector::IntersectWedge` and the mesh builder represent quadrilateral
faces with two triangles. For this planar contract, this preserves the physical
boundary exactly. The ANARI aligned wedge path uses canonical watertight
triangle intersections and explicitly includes all eight per-cell triangles,
including internal faces. The mesh builder's external-only triangle list
cannot establish individual wedge intervals; the dedicated wedge worklet
supplies those events without changing the legacy builder's behavior.

Containment uses canonical world-coordinate face planes. At exact boundaries,
move symbolically forward along the ray, then world +x, +y, +z for remaining
coplanar ties. IDs, cell enumeration, and object order do not select the owner.
The locator supplies a seed; exact plane checks, adjacency, and the existing
local-cell fallback determine ownership. Transformed vertices use the same
world-space rule. Exterior grazing rays follow the same convention and may
be excluded on an exterior maximum face.

Each owned interval uses the existing global ray-origin sampling lattice and
half-open `[entry,exit)` rule. Opacity uses unit-distance correction; depth is
Euclidean camera distance to geometric entry, including zero-opacity volumes.
Sparse partial intervals preserve disconnected components and interleaved local
volume ordering. Opaque projected depth clips integration before compositing.

## Input contract and regressions

Required arrays retain the existing schema: Float32 vec3 `vertex.position`,
UInt32 `index` and `cell.index`, UInt8 `cell.type`, and scalar `vertex.data` or
`cell.data`. Each wedge has six indices in the reference order above. Fields
remain homogeneous. Vertex data takes precedence when both associations are
present. Existing Float32/Float64 and normalized integer scalar conversions
remain available; internal scalar storage is Float32. Full standard unstructured
extension conformance is not advertised.

`UnitTestANARIWedgeVolume.cxx` is a permanent device-source regression registered
with the other ANARI unit tests. It saves paired color/depth PNGs and float
metrics under `<serial-build>/interop/anari/wedge-volume/`. Coverage includes:

- Native reference coordinates, translated inverse-map checks, and the `rt`
  basis at interior points and corners.
- Straight/tapered/nonparallel-cap geometry, vertex/cell values, orthographic
  and perspective cameras, constant-field tetrahedral references, and thousands
  of independent analytic silhouette, sampling, entry-depth, and interpolation
  checks. Native/analytic color and depth PNGs are saved for all three shapes.
- Shared triangular/quad faces, clipped shared edges/vertices, reversed IDs,
  cell enumeration, and reflected local parameterizations; discontinuous values
  verify owned samples rather than only identical continuous media.
- Near/far clipping, camera-inside rays, zero-opacity depth, opaque clipping,
  disconnected/interleaved volumes, and volume-object permutations.
- Translation/rotation/nonuniform scaling against baked geometry; live scalar
  and coordinate unmap notifications; topology/shape replacement; scalar formats;
  invalid-input rejection, stale-frame clearing, and recovery.
- MPI acceptance on one rank followed by restoration of distributed hex
  rendering on the same frame at 1/2/3 ranks (upgraded in the MPI milestone).

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^(SourceInInstall|UnitTestMapperConnectivity|UnitTestANARI(AscentFixtures|Camera|Depth|RenderImages|VolumeSampling|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|Instances))$'
```

Numerical tolerances are 3e-5 for independent image oracles and 2e-5 for
equivalent scenes, with matching finite-hit masks. Analytic bin/sample-plane
roundoff ambiguities are excluded from color assertions; direct boundary tests
cover exact ties separately. Depth assertions and silhouette checks remain.
Color PNGs encode linear values as sRGB over a fixed dark backdrop; depth
previews share a fixed 0-to-6 world-distance scale, with misses dark.

Local qualification: Release/Serial, ANARI SDK 0.16.0, and MPICH 5.0.0.
All 14 selected MPI-disabled CTest entries pass, including SourceInInstall
setup/cleanup, MapperConnectivity, and the ANARI fixture/camera/depth/image/
sampling/tet/hex/warped-hex/wedge/instance regressions. All 15 existing native
MPI CTests passed at this Serial milestone. The later native MPI wedge milestone
replaces the temporary guard with acceptance tests and adds a dedicated
1/2/3-rank suite. These Serial results do not qualify GPU execution.

| Check | Maximum RGBA error | Maximum finite depth error |
| --- | ---: | ---: |
| Equivalent scenes (constant tet references, transforms, updates, permutations) | 5.96046e-8 | 0 |
| Independent analytic image oracles | 2.20706e-7 | 5.01813e-7 |

The wedge regression saves 62 PNGs. The six native/analytic PNG pairs (color
and depth for straight, tapered, and nonparallel-cap vertex-valued wedges)
match exactly after display conversion. Numerical assertions use the original
float frame values rather than quantized PNGs. These are targeted correctness
checks, not full-suite or performance qualification.

## Remaining scope and Ascent differences

Native MPI wedge qualification is documented separately. Warped-sided wedges,
pyramids, mixed-cell fields, ghost/AMR overlap policies, broader CPU/GPU
qualification, and scalable communication remain open.

No new Ascent run or production Ascent change is claimed. A reference that
subdivides wedges into tetrahedra can differ for native wedge vertex fields;
a reference that triangulates warped sides can differ in depth and intervals.
Sampling phase, endpoint quadrature, transfer lookup, and shading can also
explain differences; record these for review rather than pursuing parity here.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred.
