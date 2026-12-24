# Serial tetrahedral-volume milestone

ANARI-Viskores now supports Serial tetrahedral `unstructured` fields through
`transferFunction1D`. Implementation stays in Viskores; no Ascent runtime change
or new dependency is introduced.

## Input contract

The adapter follows the parameter names and connectivity layout in the
[ratified ANARI 1.1 unstructured-field specification](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html#_unstructured_spatial_field).
The first milestone accepts:

| Parameter | Element type | Meaning |
| --- | --- | --- |
| `vertex.position` | Float32 vec3 | Point coordinates |
| `index` | UInt32 | Flat vertex connectivity |
| `cell.index` | UInt32 | Start of each cell's four indices in `index` |
| `cell.type` | UInt8 | Tetrahedron type 10 only |
| `vertex.data` | Float32, Float64, UFixed8, Fixed16, UFixed16 | Point scalars |
| `cell.data` | Same scalar formats | Cell scalars, used when vertex data is absent |

Vertex data takes precedence when both associations are present. Fixed-point
formats are normalized before sampling. The integration path uses Float32,
including after Float64 input conversion; finite input outside the representable
Float32 range is rejected. Coordinates, values, indices, cell starts/counts,
types, and nonzero tetrahedral determinants are validated before tracing.
Missing or empty required arrays, bad lengths/types, unsupported cells, invalid
indices, nonfinite converted values, and degenerate tetrahedra invalidate the
field. Correcting and recommitting inputs recovers it without stale output.

The field stores owned Viskores copies of its arrays and registers helium change
observers. Array unmap, coordinate replacement, and topology replacement cause
the dataset and tracer structures to be rebuilt. This milestone assumes a
conforming tetrahedral mesh with nonoverlapping cell interiors and shared vertex
indices at connected faces. General geometric overlap and nonmanifold topology
validation/ownership are not supplied.

The installed ANARI SDK 0.16.0 schema has `cell.ype` and a vec3 element type for
`index`. Device metadata uses the ratified `cell.type` and scalar UInt32 `index`
instead. The device exposes the `unstructured` subtype but does not advertise
the full `KHR_SPATIAL_FIELD_UNSTRUCTURED` extension while its other cell shapes
remain unimplemented.

## Connectivity-tracer source audit

The existing path could not be used unchanged for the ANARI sampling contract:

- `AdjustSample` adds the remainder of distance/spacing, which is not a general
  ceiling to a ray-origin lattice. Cell recovery can reset the cursor to cell
  entry or perturb a failed sample by 1e-5.
- Cell loops include exit samples, and inspect the opaque/far distance only
  after sampling. These differ from half-open intervals clipped before sampling.
- `PartialTrace` compacts rays, resets color between disconnected mesh traversals,
  and preserves output pixel IDs. Its legacy `Distances` payload is the sampling
  cursor at the end, not a guaranteed geometric interval exit; no entry array
  was populated previously.
- The connectivity builder's entry BVH retains one representative of internal
  faces too. Its hits cannot be paired directly as exterior entry/exit events.
- The general locator calls LCL's tetrahedral containment test with a 1e-3
  parametric tolerance. It can return a neighboring cell just across a face.
  Sampling with a second, stricter containment test can then drop valid samples;
  using that approximate cell directly can misassign discontinuous cell data.

These findings were confirmed while adding analytic and structured-reference
regressions. The final implementation preserves the old traversal, sampling,
and energy paths and introduces an opt-in tetrahedral interval path through
`ConnectivityTracer::SetUseRayAlignedSampling(true)`.

## Aligned interval path

1. Retain internal and exterior cell-face triangles and order their vertices
   canonically by coordinates. The subsequent native MPI milestone extends
   this path with deterministic geometric ownership; see
   [the ownership contract](anari-native-mpi-tetrahedral-volumes.md).
2. Detect when the camera's clipped starting point is inside a tetrahedron.
   Resolve the locator's approximate cell through adjacency before accepting
   that starting point, including a local-cell fallback when needed. Otherwise
   find the first face intersection.
3. Discover successive cell-face intervals. Respect the original
   camera/opaque far distance, including when it falls inside a cell. Advance
   boundary searches by floating-point roundoff rather than the legacy
   mesh-size-based bump. Bound the traversal to prevent unbounded accumulation
   on a non-progressing mesh.
4. Sample integer multiples of the shared world-space spacing from the ray
   origin, using `[entry, exit)`. Canonicalize boundaries within a few machine
   ulps of a sample plane. Use actual machine epsilon here: Viskores' geometric
   `Epsilon<float>()` is 1e-5 and would snap away valid near-boundary samples.
5. Use an interval midpoint to find the owning tetrahedron through the locator,
   geometric face predicates, adjacency, and a local-cell fallback. Reject gaps
   and unowned coplanar intervals. Interpolate vertex values in that cell at
   unchanged lattice locations, or select its cell value.
   Vertex interpolation uses differences from the first value, preserving a
   constant field exactly and avoiding transfer-bin speckles at table knots.
6. Return separate premultiplied-color partials with optional `EntryDistances`
   and geometric end `Distances`. Legacy partials keep their old payload behavior.

ANARI converts interval endpoints to Euclidean camera distances using preserved
world rays, independently of opacity. Instance vertices are transformed to world
coordinates in double precision, keeping sampling and boundary ownership in
world units without adding a public tracer API. The frame compositor expands
and sorts the individual partials alongside structured-volume fragments, adds
opaque color behind them, and applies background once. A field with disconnected
pieces is never flattened before ordering against other volume objects.

This correctness path performs a cell-location query per interval and builds an
additional cell-face BVH. Its boundary fallback can scan local cells, and
transformed instances require temporary world-coordinate arrays. It can cost
more than the neighboring-cell walk; this tradeoff avoids phase perturbation
and loss at internal faces. Reuse/caching and
performance qualification should follow correctness tests, rather than changing
sampling to optimize the first milestone.

## Regression coverage and images

`UnitTestANARITetraVolume.cxx` tests the public ANARI device, with no Ascent
dependency or image-baseline download. It checks:

- Analytic constant-medium absorption, premultiplied color, and Euclidean entry
  depth for a right tetrahedron; opacity zero retains geometric depth.
- Near/far planes cutting through the tetrahedron and a camera starting inside.
- Perspective/orthographic images, varying vertex fields, cell fields, and
  vertex-over-cell precedence.
- Equivalent cubes represented by six tetrahedra or one structured cell,
  including varying data and translated/nonuniformly scaled instances.
- Float64 and normalized scalar formats; scalar-array and coordinate-array
  map/unmap updates; topology changes; invalid-input rejection and recovery.
- Disconnected red/blue components with another green volume between them,
  compared against three separate objects and reversed object order.
  All interior rays must also match analytic layered RGBA, catching constant
  interpolation errors even when both object representations share a bug.
- Opaque-surface clipping with analytic front-over-surface color checks.

Reference-image comparisons require maximum absolute RGBA and finite depth
differences below 2e-5, and matching finite-depth masks. Analytic tests use depth
tolerance 2e-5 and RGBA tolerance 3e-5, excluding grazing intervals and ambiguous
sample-plane roundoff except for exactly known center/near-plane cases. PNGs
are previews; float-array assertions are the numerical oracle.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^UnitTestANARITetraVolume$'
```

The test permanently saves color/depth PNGs under
`<serial-build>/interop/anari/tetra-volume/`. Depth previews use the fixed
0-to-6 camera-distance range; misses are dark. Local validation uses Release,
Serial, and ANARI SDK 0.16.0. GPU execution has not been qualified.
Color PNGs encode linear frame colors as sRGB after compositing over a dark
viewing backdrop; the float-array assertions use the original linear channels.

Local verification passed all 11 selected Serial CTests: TetraVolume,
AscentFixtures, Camera, Depth, RenderImages, VolumeSampling, Instances,
MapperConnectivity, and SourceInInstall with its setup/cleanup fixtures.
All six existing opaque/structured-volume MPI CTests also passed with 1, 2,
and 3 ranks. The new test saves 36 PNGs. Displayed varying-field orthographic,
perspective, and transformed tetrahedral/structured color and depth PNG pairs
have zero byte differences; their float channels are also checked by the test.
`git diff --check` passes. These are targeted checks, not full-suite or GPU
qualification claims.

## Remaining scope and Ascent differences

Native MPI tetrahedra are now implemented with geometric face/edge/vertex
ownership and permanent 1/2/3-rank acceptance tests; see
[the subsequent milestone](anari-native-mpi-tetrahedral-volumes.md).
Serial convex planar-faced hexahedra now have a
[separate implementation and audit](anari-hexahedral-volumes.md). Native MPI
hexes, nonplanar hex faces, wedges, pyramids, mixed-cell inputs, ghost/AMR
ownership, and full extension conformance remain. The original Serial validation results above
precede the MPI extension; the new milestone documents the updated coverage.

No new Ascent comparison was run. Its volume colors may differ because of ray
phase, endpoint rules, transfer-table lookup, sample spacing, and shading. Those
are recorded for review rather than treated as immediate parity requirements.
`vtkh_batch_10` / `point_batch_10`, annotations, lights, and broader Blueprint
field coverage remain deferred.
