# Serial warped hexahedral volumes

The Viskores ANARI device renders validity-certified warped hexahedral
`unstructured` fields in Serial frames. Ray intervals use the bilinear quad
faces of the trilinear cell map. Face triangulation no longer determines ANARI
hex entry depth or volume sampling. Tetrahedra retain their triangle path;
legacy non-aligned connectivity and energy paths are unchanged.

## Input contract and validation

Array layout, scalar formats, homogeneous-cell requirements, and vertex-over-cell
precedence follow the [hex input contract](anari-hexahedral-volumes.md). Vertex
values remain trilinear and cell values constant. Shared cells need disjoint
interiors and conforming topology; ghost/AMR overlap and mixed-cell fields remain
outside this milestone. No dependency or public C++ API is added.

Planar convex cells retain their validation. Warped cells must pass a sufficient
whole-cell injectivity certificate. After one fixed linear transformation
(positive diagonal weights times inverse center Jacobian), the symmetric cell
Jacobian must be positive definite at all eight parametric corners, with
numerical margins. A small fixed search over diagonal weights admits additional
graph/shear cells, including the steep saddle regression.

A trilinear map's Jacobian is multi-affine: its interior values are convex
combinations of corner values. The same holds for the symmetric transformed
Jacobian. Positive definiteness therefore holds throughout the reference cube,
giving strong monotonicity and an injective, nonsingular map. This checks the
entire cell rather than sampling an interior grid for negative determinants.
The certificate is sufficient, not necessary: some valid cells can be rejected.
Folded, singular, collapsed, and uncertified cells fail explicitly; no
triangulated approximation is substituted.

Certified warped fields also support native MPI frames with disjoint conforming
partitions. See [the MPI warped-hex contract and tests](anari-native-mpi-warped-hexahedral-volumes.md).
The same validity certificate, bilinear geometry, and boundary ownership apply.
Full standard unstructured-field/MPI extension conformance is not advertised.

## Intersections, containment, and ownership

`rendering/internal/Hexahedron.h` contains shared geometry predicates. A face is
`P(u,v) = a + b*u + c*v + d*u*v`. Canonical cyclic corner ordering preserves the
patch while making opposite-cell and local-ID representations use identical
arithmetic. Projecting the ray onto two coordinates perpendicular to its
dominant direction and eliminating one face parameter gives a quadratic.
Stable linear/quadratic solves retain both isolated roots, check the trimmed
`[0,1]^2` patch and ray residual, and coalesce repeated roots. A ray contained
in a patch or ruling has no isolated face event; adjacent faces bound its
finite interval.

The aligned hex tracer builds conservative cell AABBs and reuses the BVH
traverser. Candidate leaves test all six bilinear faces and select the next
event. Two roots of a single face can delimit disconnected positive-length
intervals in one cell. Midpoint containment uses the same trilinear map and a
bounded damped Newton inverse with checked solves. Approximate locator results
only seed adjacency; other local cells are tried when the seed fails.

Near a parametric boundary, containment and ownership use the canonical face's
implicit surface. At an exact boundary, the implicit polynomial along the
forward ray is inspected in order: linear term, quadratic term, then world
+x/+y/+z ties if the ray is contained in the face. Curvature matters at tangency:
a tangent ray need not lie in the face. Local inward derivatives orient the
predicate independently of winding, IDs, or enumeration. Instance vertices are
transformed to world coordinates before these predicates run.

Ray-origin sampling, half-open intervals, unit-distance opacity correction,
zero-opacity geometric entry depth, opaque clipping, fragment ordering, and
background policy remain. Interpolation uses the same refined trilinear
coordinates as containment. This is a CPU correctness implementation; GPU
execution, acceleration-structure reuse, and performance/scaling are unqualified.

## Permanent regressions and images

`UnitTestANARIWarpedHexVolume.cxx` is registered as a device-compiled source and
runs with Serial locally. It saves color/depth PNGs and `metrics.txt` under
`<build>/interop/anari/warped-hex-volume/`. Depth previews use a common 0-to-6
camera-distance range; misses are dark. Linear RGBA is encoded as sRGB over a
fixed dark backdrop. Assertions use the original floats.

Tests cover:

- Two distinct and repeated/tangent face roots, planar/coplanar cases, and all
  eight cyclic/reversed face representations; curvature-aware ownership,
  ruling-ray world-axis ties, and known inverse coordinates in a coupled cell.
- Independent saddle geometry `z = 2*w - 1 + a*x*y`, with `a=0.5` and `a=1.5`:
  vertical-ray entry/exit, absorption, and `u*v*w` interpolation across hundreds
  of pixels, checked against analytic equations.
- Disconnected ray intervals in the same cell and clipping through the gap;
  a joined warped face versus separate volume objects; discontinuous cell data,
  reversed object/point/cell order, and a reversed local parametric axis.
- Perspective/orthographic cameras, coupled warped cells, near/far cuts,
  camera-inside, zero-opacity depth, and opaque clipping.
- Rotated, translated, scaled, and mirrored instances versus baked geometry;
  transform updates, live coordinate unmap, invalid-input recovery, and
  planar/warped geometry transitions.
- Native MPI warped-input acceptance and field-only warped-to-planar updates
  with 1, 2, and 3 ranks (extended in the MPI warped-hex milestone).

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^UnitTestANARI(WarpedHexVolume|HexVolume|TetraVolume)$'
```

Analytic color/depth tolerance is 3e-5; equivalent-scene comparisons use 2e-5
and matching hit masks. Analytic pixel checks exclude sample/bin roundoff
ambiguity; separate predicates exercise exact tangencies and shared boundaries.
Local qualification uses Release/Serial and ANARI SDK 0.16.0.

Local verification passes 13 targeted Serial CTest entries, including warped
hexes, planar hexes, tetrahedra, Ascent-derived fixtures, cameras, depth, image
generation, sampling, instances, MapperConnectivity, and SourceInInstall with
setup/cleanup. At this Serial milestone all 12 native MPI CTests passed. The
subsequent MPI warped-hex milestone replaces the temporary MPI guard with
acceptance and coordinate-update tests at 1/2/3 ranks.

The warped regression saves 40 PNGs. Maximum equivalent-scene RGBA and finite
depth differences are both zero. Maximum errors against the independent saddle
and clipping oracle are 2.17179e-7 in RGBA and 3.84918e-7 in depth. These are
targeted CPU results, not full-suite, GPU, or performance qualification.
The saved saddle and trilinear-saddle rendered/analytic color/depth PNG pairs
are identical after display conversion; their small float differences remain
measured by the assertions above.

No new Ascent run is claimed. A reference path that triangulates warped faces
may produce different depth and integration intervals from bilinear geometry.
Ray phase, endpoint rules, transfer tables, and shading can also explain
reference differences; these are recorded for review, not pursued as new scope.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
fields remain deferred.
