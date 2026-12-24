# Serial pyramid volumes

The ANARI `unstructured` spatial field accepts homogeneous five-node convex
pyramids (`cell.type` 14) with planar quadrilateral bases in Serial frames.
No public C++ APIs or dependencies are added. Native MPI pyramids are now
also qualified; see [the MPI pyramid contract and tests](anari-native-mpi-pyramid-volumes.md).
The same geometry validity and native interpolation rules apply.

## Source audit: native basis and apex semantics

`lcl/Pyramid.h` and the legacy `CellSampler<CELL_SHAPE_PYRAMID>` use a bilinear
quadrilateral base blended linearly toward the apex. Reference base vertices
0/1/2/3 are `(0,0,0)`, `(1,0,0)`, `(1,1,0)`, `(0,1,0)`; vertex 4 is the apex.
For collapsed-square coordinates `r,s,t` in `[0,1]`, set `q=1-t`. The basis is:

```
[q(1-r)(1-s), qr(1-s), qrs, q(1-r)s, t]
```

All `r,s` describe the same physical point at `t=1`. The physical map is
`X=q B(r,s)+(1-q) A`, where `B` is the native bilinear base and `A` is the apex.
The interior Jacobian is nonsingular; its two base directions collapse at
the apex. A tetrahedral decomposition generally changes the native base-corner
field, so it is not used as a point-interpolation replacement.

The existing LCL world-to-parametric inverse snaps points to the apex when
their squared distance is at most `1e-6` times the squared apex-to-base-center
distance. That neighborhood can erase near-tip field variation. The ANARI
aligned path now bypasses that interpolation inverse for pyramids; it does
not change the legacy non-aligned or energy paths or edit third-party LCL.
The locator still supplies a candidate, then exact planar predicates establish
containment/ownership independently of its approximate parametric coordinates.

For planar bases the new internal inverse computes `q` directly from signed
base-plane distances, projects to `B`, then solves the nonsingular bilinear
base problem with bounded damped Newton steps. Relative coordinates avoid
unnecessary cancellation under translation. Scalar interpolation uses
`apexValue + q*(baseValue-apexValue)`, retaining `q` separately instead of
reconstructing it from `1-t`. This preserves constants and near-apex variation.
Only the exact apex within a 32-epsilon cell-span roundoff bound uses `q=0`
and the exact apex scalar; there is no finite-radius apex neighborhood snap.

The subsequent MPI milestone also fixes a lattice-rounded perspective entry
on/beyond the apex plane. The sampler uses the apex value only for that
rounded-back first sample with nonpositive base fraction. The strict inverse
and positive-base-fraction near-tip interpolation remain unchanged; see
[the diagnosis and regression](anari-native-mpi-pyramid-volumes.md#rounded-perspective-entry-fix).

## Validity, face intersections, and ownership

The base must be planar, strictly convex, noncrossed, and nondegenerate. The
apex must be off its plane; it can project outside the base and can be on
either side. Validation checks distinct finite vertices, face areas and convex
turns, and strict containment of other vertices behind each face plane. A
convex planar bilinear base is regular; multiplying it by nonzero height and
`q^2` establishes a nonsingular interior map for `t<1`. The apex collapse is
handled explicitly rather than rejected as a folded cell.

Warped/concave/crossed/degenerate bases, coincident vertices, coplanar apexes,
and nonfinite inputs reject explicitly. The planar-face tolerance is conservative
for stored Float32 coordinates; no warped-base approximation is substituted.
Square, trapezoidal, skew-apex, reflected, and affine-transformed pyramids are
covered by geometry or inverse-map regressions.

The aligned path explicitly constructs all six triangles per cell: four side
faces and two triangles representing the planar base, including internal faces.
Canonical watertight triangle intersections find the same physical boundary
without approximating its shape. This bypasses the legacy mesh builder's
external-only triangle list for interval discovery. Each consecutive event
bounds an interval; midpoint plane containment rejects gaps and apex-only
contacts. A ray entering through the apex gets its geometric entry and apex
sample; a ray exiting at the apex excludes that endpoint under `[entry,exit)`.
A ray touching only the apex produces no positive-length interval or depth hit.

Pyramids reuse the wedge's planar ownership rule: canonical world-coordinate
face predicates, symbolic motion forward along the ray, then world +x/+y/+z
for remaining coplanar ties. Local IDs and object enumeration do not choose
the owner. Instance vertices are transformed to world coordinates first.
Adjacency and the existing local-cell fallback resolve shared fans/apexes.
Exterior grazing faces use the same convention and can exclude a ray on an
exterior maximum face.

The existing ray-origin sampling lattice, automatic union-volume-bounds spacing,
explicit world spacing, half-open intervals, and unit-distance opacity correction
remain. Geometric entry depth is Euclidean camera distance even at zero opacity.
Opaque projected depth clips integration; disconnected/local volume intervals
remain separate for sorting before front-to-back blending.

## Input schema and permanent regressions

The existing schema is retained: Float32 vec3 `vertex.position`, UInt32 `index`
and `cell.index`, UInt8 `cell.type`, and scalar `vertex.data` or `cell.data`.
Pyramid connectivity is base 0/1/2/3 in cyclic order, then apex 4. Mixed fields are now supported in Serial frames; see
[the mixed-cell contract](anari-mixed-cell-volumes.md). Vertex data takes
precedence when both associations exist.
Existing Float32/Float64 and normalized integer scalar conversions are tested;
internal scalar storage remains Float32. Full standard unstructured-extension
conformance is not advertised.

`UnitTestANARIPyramidVolume.cxx` is a permanent device-source regression. It
saves color/depth PNGs and float metrics under
`<serial-build>/interop/anari/pyramid-volume/`. It covers:

- Direct native inverse/basis checks down to base fraction `1e-12`, translated
  and skewed apexes on both sides of the base, exact apex values, and base
  parametric coordinates. The base-corner field is independently `q*r*s`.
- Square/trapezoidal bases, vertex/cell fields, orthographic/perspective cameras,
  constant-field tetrahedral references, and affine-in-height apex-field
  references. General base-corner fields use independent image oracles.
- Thousands of closed-form ray/half-space, interpolation, sample-count, opacity,
  depth, and silhouette checks, including near/far clipping, reverse views,
  camera-inside views, zero opacity, and opaque clipping.
- An exact-apex first sample, apex-only grazing, and a magnified near-apex
  view inside the old snap neighborhood. Narrow typed `ANARI_FLOAT32_BOX1`
  range and scaled unitDistance make near-apex field variation measurable.
- Shared quad bases; six pyramids partitioning a cube with shared triangular
  sides, edges, and central apex; discontinuous cell colors; a near plane
  starting at the shared apex; reversed vertex IDs/base orientation/cell order.
- Rotation/translation/nonuniform scaling versus baked geometry; live coordinate
  and scalar array unmap; topology/shape replacement; scalar formats;
  invalid-input rejection, stale-frame clearing, and recovery.
- Collective pyramid acceptance and pyramid-to-hex frame updates at 1/2/3 MPI ranks,
  alongside the existing opaque and structured/tet/hex/warped-hex/wedge tests.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^(SourceInInstall|UnitTestMapperConnectivity|UnitTestANARI(AscentFixtures|Camera|Depth|RenderImages|VolumeSampling|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|Instances))$'
```

Equivalent-scene tolerance is 2e-5, independent analytic image tolerance is
3e-5, and finite-hit masks must match. Oracle color checks exclude near-roundoff
sample/bin ambiguities; silhouette and depth checks remain, with separate
exact-boundary tests. Float frame channels determine correctness. PNG colors
are sRGB previews over a fixed dark backdrop. Normal depth previews use a
0-to-6 world-distance scale; the magnified near-apex pair uses 0.001-to-0.0015
so tip-depth variation remains visible. Misses are dark.

Local validation uses Release/Serial, ANARI SDK 0.16.0, and MPICH 5.0.0.
All 15 selected MPI-disabled CTest entries pass, including SourceInInstall
setup/cleanup and MapperConnectivity. All 18 existing native MPI CTests pass,
including the temporary Serial-only pyramid guard at that milestone. The
subsequent MPI milestone replaces that guard with acceptance and adds a
dedicated rank-count suite. GPU execution remains unqualified.

| Check | Maximum RGBA error | Maximum finite depth error |
| --- | ---: | ---: |
| Equivalent geometry/field scenes, transforms, IDs, and updates | 2.98023e-8 | 0 |
| Independent analytic image oracles | 1.91647e-7 | 5.20397e-7 |

The regression saves 68 PNGs. The six rendered/analytic PNG pairs (color and
depth for square, trapezoidal, and near-apex views) match exactly after display
conversion. The near-apex oracle checks 6,120 rays inside the old snap region;
the direct inverse tests retain base contributions down to fraction `1e-12`.
These are targeted correctness checks, not full-suite or performance qualification.

## Remaining scope and Ascent differences

Native MPI pyramid qualification is documented separately. Native MPI mixed-cell fields,
warped bases, ghost/AMR overlap policies, GPU qualification, scalable transport,
and full extension conformance remain open.

No new Ascent run or production Ascent change is claimed. Tetrahedral
subdivision can change a pyramid's native bilinear-base vertex interpolation;
legacy near-apex snapping can also change colors. Sampling phase, endpoint
quadrature, transfer lookup, and shading can explain other reference differences.
Record differences for review instead of pursuing parity in this milestone.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred. The earlier MPI fixture `valueRange` type audit also
remains a recorded test-maintenance follow-up.
