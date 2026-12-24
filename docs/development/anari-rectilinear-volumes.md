# Serial rectilinear volumes

ANARI-Viskores implements the approved device subtype
`viskores.structuredRectilinear` for Serial and native MPI volume frames. It uses the existing
`transferFunction1D` volume and native hex interval tracer. No dependencies or
public Viskores C++ APIs are added. This is a device subtype, not a claim of a
standard rectilinear extension or full ANARI extension conformance.

## Input contract

- `axis.x`, `axis.y`, `axis.z`: required Float32 Array1D coordinate arrays.
  Each must be finite, strictly increasing, and contain at least two values.
  Descending, repeated, degenerate, and nonfinite axes reject explicitly.
- `vertex.data`: optional scalar Array1D of length `Nx*Ny*Nz`.
- `cell.data`: optional scalar Array1D of length `(Nx-1)*(Ny-1)*(Nz-1)`.
  At least one scalar association is required; vertex data takes precedence
  when both are present, matching the unstructured-field convention.
- Scalars support Float32, Float64, UFIXED8, FIXED16, and UFIXED16, with the same
  normalization and internal Float32 storage as unstructured volumes. Values
  must be finite. Other element types and incorrect lengths reject.
- `viskores.cellGhost`: optional UInt8 Array1D, one value per source cell.
  Zero retains a cell; any nonzero value excludes it. Absent/all-zero masks
  retain all cells. All-masked fields are valid empty geometry.

All flattened arrays use X-fastest order: point index `i + Nx*(j + Ny*k)` and
cell index `i + (Nx-1)*(j + (Ny-1)*k)`. Dimensions come from the axes. Product
overflow is checked before building topology. Ghost masks do not bypass source
axis/scalar validation. Source cells must remain individually valid through
the monotonic axis contract.

```
auto field = anari_cpp::newObject<anari_cpp::SpatialField>(
  device, "viskores.structuredRectilinear");
anari_cpp::setParameterArray1D(device, field, "axis.x", x.data(), x.size());
anari_cpp::setParameterArray1D(device, field, "axis.y", y.data(), y.size());
anari_cpp::setParameterArray1D(device, field, "axis.z", z.data(), z.size());
anari_cpp::setParameterArray1D(
  device, field, "vertex.data", values.data(), values.size());
anari_cpp::commitParameters(device, field);
```

Map/unmap of attached axis, scalar, or ghost arrays triggers a field rebuild
through existing change observers, without recommitting the field/volume/world/
frame. Parameter replacement/unset requires a field commit. Dimension changes
must supply matching scalar/mask arrays. Invalid input clears stale channels;
corrected input recovers on the same scene/frame.

## Interpolation and source audit

Within a cell, physical coordinates are normalized by that cell's actual axis
intervals. Vertex data uses the native eight-corner trilinear basis; cell data
is constant over its physical cell. Nonuniform spacing does not become uniform
index-space spacing, and no tetrahedral decomposition replaces interpolation.

The existing `VolumeRendererStructured` contains a rectilinear locator adapter,
but its sampling path assumes a continuous interval and has no ghost-mask input.
This milestone instead uses the qualified connectivity tracer's owned native
hex intervals. `TransferFunction1D::isStructured()` selects the existing uniform
fast path only for uniform-point coordinate storage; Cartesian-product grids
use connectivity tracing. Existing `structuredRegular` rendering is preserved.

Unmasked/all-zero-mask input uses `DataSetBuilderRectilinear`: Cartesian-product
axis coordinates and implicit structured connectivity. It does not store full
point-coordinate or cell-connectivity arrays. BVH/locator construction still
has its existing tracing costs; this is not a performance or zero-copy claim.

Masks with exclusions build retained native hex connectivity and compact used
coordinates/scalars, reusing the established physical-removal ghost semantics.
Arbitrary holes can therefore produce multiple owned intervals per ray.
Ghost-only points do not enlarge bounds or automatic sample spacing. Masked
geometry and world-space instance transforms can materialize coordinates;
the compact-storage claim applies to unmasked field storage.

The ray-origin sampling lattice, explicit world-distance spacing, automatic
retained-union-bounds spacing, unit-distance opacity correction, half-open
intervals, world-coordinate boundary ownership, global opaque clipping, and
Euclidean geometric entry depth are preserved. Zero opacity retains entry depth.
An exact grazing ray whose canonical owner was excluded follows the existing
exterior half-open convention, matching physically removed geometry.

## Metadata compatibility

The installed ANARI SDK query generator uses object subtype names verbatim in
C++ identifiers and cannot generate code for a dot in the approved name.
The JSON metadata uses a private identifier-safe spelling; the device translates
subtype enumeration, object queries, and parameter queries to the public dotted
name. Factory creation accepts the approved name. No SDK files or generator
dependencies are changed. Regression tests verify public enumeration and axis
metadata and ensure the private spelling is not advertised.

## Permanent regressions and images

`UnitTestANARIRectilinearVolume.cxx` saves Float32 metrics and paired color/depth
PNGs under `<serial-build>/interop/anari/rectilinear-volume/`. It covers:

- Uniform and strongly nonuniform axes; vertex/cell data; orthographic and
  perspective cameras; automatic and explicit sampling; absent/all-zero masks,
  interior ghost holes, exterior ghost layers, and all-masked fields.
- Complete native hex references with excluded cells physically removed and
  coordinates/scalars independently assembled in the approved array order.
- Independent physical-coordinate trilinear, lattice/opacity, silhouette, and
  Euclidean depth image oracles. Transfer-bin/sample-roundoff ambiguities are
  excluded from oracle color assertions; depth and hit masks remain checked.
- Exact shared-edge center assertions for world +x/+y ownership and the
  excluded-owner exterior grazing case, in addition to native hex comparisons.
- Rotation/translation/nonuniform scaling versus baked hex geometry; near/far
  clipping, opaque surfaces, camera-inside views, and zero-opacity depth.
- Ghost-only distant axes/points, scalar formats/vertex precedence, live axis/
  scalar/mask unmap, replacement/unset, dimension changes, invalid inputs,
  stale-channel clearing, recovery, and public metadata queries.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^(SourceInInstall|UnitTestMapperConnectivity|UnitTestANARI(AscentFixtures|Camera|Depth|RenderImages|VolumeSampling|TetraVolume|HexVolume|WarpedHexVolume|WedgeVolume|PyramidVolume|MixedVolume|GhostVolume|RectilinearVolume|Instances))$'
```

Color PNGs are sRGB previews over a fixed dark backdrop. Depth previews share
a 0-to-6 world-distance scale, with dark misses. Float channels determine
correctness: equivalent-scene tolerance is 2e-5, analytic tolerance is 3e-5,
and finite-depth masks must match exactly.

Local Release/Serial validation uses ANARI SDK 0.16 and MPICH 5. All 18 selected
MPI-disabled CTest entries and 27 existing native MPI entries pass, including
SourceInInstall setup/cleanup, MapperConnectivity, and the rectilinear MPI
acceptance/update checks. The final exact-edge center assertions also pass.

| Check | Count | Maximum RGBA difference | Maximum finite depth difference |
| --- | ---: | ---: | ---: |
| Rectilinear versus native hex fields, including updates/recovery | 140 | 0 | 0 |
| Independent analytic image rays | 283,392 | 5.72116e-7 | 2.73275e-7 |

All 504 saved PNGs match their rectilinear/hex counterparts after display
conversion. They represent 126 saved scene pairs; repeated invalid-input
recovery assertions reuse the recovery image names. Float32 comparisons are
exact for all 140 equivalent-scene checks. These are targeted CPU correctness
results, not full-suite, GPU, scalability, or performance qualification.

## Native MPI qualification

Native MPI rectilinear rendering is now qualified separately at 1/2/3 ranks;
see [the partition/ghost contract and tests](anari-native-mpi-rectilinear-volumes.md).
Cropped axes, ghost halos, cyclic ownership, active global sampling, exact
shared boundaries, and mask-only migration match complete Serial and native
hex references. Each contributing cell requires one retained owner across
ranks/domains. GPU/scaling qualification and general AMR ownership remain separate.

No Ascent production changes or new Ascent comparisons are claimed. Native
interpolation, sampling phase, transfer lookup, and shading can explain
reference differences; record them for review. `vtkh_batch_10` / `point_batch_10`,
annotations, lights, and broader Blueprint fields remain deferred.
