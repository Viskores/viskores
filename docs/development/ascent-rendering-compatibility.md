# Ascent rendering compatibility with ANARI-Viskores

Source inventory expanded: 2026-12-17. Companion [implementation plan](anari-ascent-rendering-plan.md).
The [detailed source audit](ascent-rendering-source-audit.md) records option
families, defaults, exact reference test names, experimental ANARI branches,
specialized output contracts, and outstanding decisions.

## Evidence and interpretation

- Ascent baseline: `cc9980b410af34998379bedc6a7fa11a4fc08533`, inspected through
  GitHub. Sources below use that immutable revision.
- Viskores baseline: `073ff20d5c8a83fca5f036ae64b5280c200763d0`, branch
  `mpi-rendering-prototype`, with the existing uncommitted MPI prototype.
- ANARI mapping reference: [ANARI 1.1](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html).
  Standard unstructured fields are confirmed in 1.1; other mappings and limits
  are detailed in the source audit. The camera/depth fixes below are approved;
  other implementation proposals retain their existing approval status.
- The first [Serial acceptance batch](ascent-anari-acceptance-results.md) now
  builds pinned Ascent and executes actual VTK-h/Blueprint/action tests through
  an acceptance-only ANARI hook. Selected point-surface, range, solid and
  colormap cases agree; cell fields are blocked, and 2D/volume/mixed scenes
  differ. This is not a production Ascent backend or MPI integration pass.

The [required Ascent test plan](ascent-anari-test-plan.md) distinguishes backend
unit tests, fixture-derived test ports, and actual Ascent-through-ANARI runs.
Both levels now have recorded evidence, with remaining failures kept explicit.

Status: **Present** = relevant device path exists, still needs validation;
**Partial** = concrete limitations found; **Gap** = required path absent in the
inspected device; **Investigate** = behavior or requirement not yet established;
**Adapter** = primarily Ascent mapping/output ownership work.

Source keys link to the actual owning code below. Priorities: P0 establishes
correct scene/frame contracts; P1 completes baseline VTK-h parity; P2 covers
specialized requirements and performance. P2 does not mean optional.

## Geometry, fields, and appearance

| Requirement / Ascent evidence | ANARI mapping candidate | Current device status / evidence | Work and acceptance case | Priority |
| --- | --- | --- | --- | --- |
| Opaque pseudocolor surfaces [A1,A2] | triangle/quad geometry, surface, matte material | Selected Serial point-field VTK-h/Ascent actions pass raw color/depth and original assertions through acceptance hook [V1,V2] | Production adapter, intersecting surfaces, object permutations and MPI acceptance remain | P0 |
| Point plots and radius [A1,A8] | sphere geometry; radius attributes | Present: sphere path [V1] | Verify scalar/vector radius inputs, world/screen-size expectations, and point coloring | P1 |
| Mesh edges, overlay, line width [A1,A8] | cylinders or suitable line/curve extension | Partial: cylinders exist; wireframe parity unestablished [V1] | Preserve edge extraction, visibility, width, and depth bias; compare surface+mesh overlay | P1 |
| Point/cell-associated fields [A1,A2] | vertex/primitive attributes and samplers | Scalar associations: Ascent point and cell fixtures pass after mapping extracted parent-cell IDs. Direct opaque Float32 RGB/RGBA tests pass | Broader RGB/RGBA Blueprint conversion and other encodings are future work; validate when that milestone is scheduled | P0 |
| Colormaps, explicit ranges, discrete maps, opacity control points [A1] | image1D sampler; transferFunction1D | Partial: sampler/transfer-function paths exist [V3,V4] | Match global range, control points, discrete bins, NaN/out-of-range handling, and alpha | P1 |
| Multiple topologies and mixed cell types [A1,A8] | Ascent topology conversion to supported geometry/fields | Adapter: direct parity not established | Compare mixed-cell and polygonal Ascent references; preserve selected topology and associations | P1 |
| Multiple domains/plots on one rank [A2,A3] | multiple surfaces/volumes in world/groups | Per-pixel volume sorting fixes colored-segment ordering (max RGB difference 0.0308206 to 0); permutations, groups/instances, camera variants and opaque clipping pass. Structured and tetrahedral MPI tests cover unequal/interleaved partitions and multiple local domains; transport gathers sparse valid intervals [V2] | Overlapping-medium integration, ghost/AMR ownership, bounded/scalable memory, and broader MPI qualification remain | P0 |
| Instance transforms | transform instance | Implemented for surfaces and structured volumes; translated, rotated, nonuniformly scaled and shared instances, transform-only updates, normals, world depth/bounds and singular recovery pass in Serial [V2,V5] | GPU/MPI qualification remains; see [instance transform regressions](anari-instance-transforms.md) | P0 |
| Shading toggle and lighting [A1,A2] | renderer policy and supported ANARI lights | Actual Ascent 2D shading differs in brightness; user accepts this deviation for the current milestone. Light factory returns UnknownObject [V6] | Lighting controls and supported light types/positions are future work; no current acceptance blocker |
| Transparent surfaces | matte opacity and alpha mode; multiple fragments | Investigate: parameters exist, but no general distributed fragment path [V3,V2] | Establish Ascent requirement; test intersecting translucent surfaces across ranks | P1 |
| Cube/axes point glyphs; scalar-driven radius [A1,A11] | triangle/cylinder expansion or geometry support | Gap in direct glyph mapping: sphere support alone does not cover cube/axes | Match glyph_type sphere/cube/axes and radius_delta; preserve world-space radius and bounds-based default | P1 |
| Field-free solid surface and wireframe aliases [A1,A11] | constant matte color plus adapter alias normalization | Adapter: surface normalizes to solid pseudocolor; wireframe to mesh | Preserve implicit constant field, topology resolution, foreground fallback, and disabled legend for solid color | P1 |
| Mesh overlay and internal edges [A1,A11] | edge extraction plus depth/overlay policy | Partial: generic cylinders do not establish MapperWireframer behavior | Match overlay=true default and show_internal control, including field-free meshes | P1 |

## Cameras, frame semantics, and MPI

| Requirement / Ascent evidence | ANARI mapping candidate | Current device status / evidence | Work and acceptance case | Priority |
| --- | --- | --- | --- | --- |
| Perspective, aspect, zoom, pan, image regions [A1,A2] | perspective camera and imageRegion | Local fixes implemented: explicit aspect and cropped regions numerically tested [V7]; shared orthographic pan/zoom projection tested | Verify Ascent parameter conversion and tiled assembly end to end | P0 |
| Orthographic / 2D rendering [A1,A8] | orthographic camera | Local 3D orthographic regressions pass; actual Ascent 2D has matching finite-distance masks/projected depth, but all 4 views fail color comparison | Map unlit 2D shading policy; reconcile legacy vs physical camera-distance semantics; tiled/multi-topology tests remain | P0 |
| Global bounds and clipping defaults [A2] | device global scene metadata; consistent camera | Local adapters independent of bounds [V7]; fixed default clips 0.01/1000, explicit clips honored; empty/unrelated geometry tested | Verify asymmetric MPI partitions and application-selected global clipping | P0 |
| Camera distance and projected depth [A2,A3] | channel.depth is Euclidean camera distance; projected depth internal | Local hit-validity/depth fixes implemented; perspective and orthographic numerical regressions | Verify distributed depth conversion and winner payload end to end | P0 |
| Float and byte/sRGB color output | frame channel.color | Present: conversion/mapping paths [V2] | Compare float linear results first; check sRGB transfer and alpha separately | P0 |
| Primitive/object/instance IDs; picking | optional ANARI ID channels | Partial: buffers are allocated/mapped, but rendered ID population not established [V2] | Trace winning IDs through serial/MPI; confirm Ascent consumer requirements | P1 |
| Opaque MPI compositing [A2,A4] | KHR_DATA_PARALLEL_MPI | Native vendor opt-in implemented: nearest color/depth, rank ties, empty ranks, 1/2/3-rank Serial comparisons pass; [contract](anari-native-mpi-opaque.md) | Full standard extension conformance, scalable communication, ID payloads and Ascent MPI comparisons remain | P0 |
| Communicators and collective lifecycle [A4] | frame mpiCommunicator and MPI extension semantics | Frame communicator duplication, split/reordered communicators, caller communicator release, repeated/multiple frames pass | Full collective property/device lifecycle conformance and other MPI implementations remain | P0 |
| Empty ranks and collective failure agreement | collective device/frame protocol | Native opaque/structured-volume tests cover empty/all-empty ranks and collective rejection/recovery at 1/2/3 ranks; [contract](anari-native-mpi-volume.md) | Rank with no objects; all ranks empty; one-rank setup failure must not strand peers | P0 |
| Asynchronous completion / MPI thread support | renderFrame, frameReady, completion policy | Native MPI render is synchronous on the MPI main thread, requires FUNNELED or stronger; Serial remains asynchronous; multiple frame tests pass | Asynchronous MPI scheduling and full standard extension conformance remain | P0 |
| Multiple cameras, render batching, tiled rendering [A2,A3] | multiple frames, imageRegion, shared scene objects | Adapter/partial | Compare untiled/tiled output, edge tiles, and repeated cameras; measure peak memory | P1 |
| Time-varying data / repeated renders | array updates and commits | Serial unstructured scalar/coordinate updates, topology replacement, and invalid-input recovery pass. Native MPI hex tests additionally reuse frames across field changes, geometry changes, and rank redistribution; [tests](anari-native-mpi-hexahedral-volumes.md) | Broader geometry/field, migration patterns, and GPU update qualification remain | P1 |
| Ascent and VisIt camera parameter dialects [A1,A11,A17] | adapter conversion to perspective/orthographic plus supported transforms | Adapter/partial: windowCoords selects 2D; several accepted VisIt settings explicitly have no effect in baseline | Preserve helper operation order and diagnostics; distinguish existing behavior from proposed improvements for ignored settings | P0 |
| Automatic camera and Cinema sweeps [A1,A11] | Ascent camera search/enumeration producing ANARI frames | Adapter: these are application orchestration, not a new camera subtype requirement | Preserve dds_entropy search, angle lists/ranges/explicit positions, output database and naming | P1 |

## Volumes, scientific semantics, and presentation

| Requirement / Ascent evidence | ANARI mapping candidate | Current device status / evidence | Work and acceptance case | Priority |
| --- | --- | --- | --- | --- |
| Uniform structured volume [A5] | structuredRegular + transferFunction1D | Serial and native MPI structured-volume regressions pass, including analytic opacity/entry depth and mixed scenes. Optional source-cell `viskores.cellGhost` masks now preserve the unmasked/all-zero uniform fast path and exclude ghost layers/holes through compact native hexes; [Serial and 1/2/3-rank tests](anari-structured-ghost-volumes.md); historical Ascent comparison predates the shared sampling lattice [V4] | Sampling control implemented; record differences from Ascent after the sampling-policy change before deciding further parity work | P1 |
| Rectilinear volume [A5] | device subtype `viskores.structuredRectilinear` | Serial/native MPI nonuniform axes, native interpolation, ghost masks, compact unmasked partitions, transforms, and mask-only migration match complete Serial/hex references and analytic checks at 1/2/3 ranks; [MPI contract and tests](anari-native-mpi-rectilinear-volumes.md) | GPU/scaling, general AMR ownership, and Ascent input mapping remain; no Ascent production conversion is implemented | P1 |
| Unstructured volume [A5] | KHR_SPATIAL_FIELD_UNSTRUCTURED | Serial/native MPI tetrahedra and planar hexes are implemented. Serial/native MPI validity-certified warped hexes use bilinear intersections, trilinear containment/interpolation, curvature-aware ownership, and analytic color/depth regressions at 1/2/3 ranks; [MPI warped contract](anari-native-mpi-warped-hexahedral-volumes.md). Serial/native MPI planar convex wedges use native six-node interpolation and owned face intervals with analytic and Serial-reference color/depth regressions at 1/2/3 ranks; [MPI wedge contract](anari-native-mpi-wedge-volumes.md). Serial/native MPI planar-base convex pyramids have native interpolation, stable near-apex inversion, owned intervals, and analytic/Serial-reference regressions at 1/2/3 ranks; [MPI pyramid contract](anari-native-mpi-pyramid-volumes.md). Serial/native MPI mixed fields preserve the four native bases and cross-type full-face/edge ownership, with analytic and complete Serial image checks at 1/2/3 ranks; [MPI mixed-cell tests and limits](anari-native-mpi-mixed-cell-volumes.md). Full extension not advertised | warped bases/sided wedges, broader warped-cell admissibility, ghost/AMR overlap ownership, GPU/scalability qualification, and 64-bit connectivity mapping remain | P1 |
| General distributed volume [A5,A6] | native device segment exchange behind ANARI | Sparse interval gather/sort supports disjoint structured, tetrahedral, and validated hex domains, including certified warped hexes, plus planar convex wedges and planar-base convex pyramids. Complete Serial comparisons pass with 1/2/3 ranks, including mixed-cell fields and worlds; [MPI mixed-cell tests](anari-native-mpi-mixed-cell-volumes.md) | Broader cell validity, overlap/ghost ownership, AMR, scalable transport, and GPU qualification remain | P1 |
| Opaque surfaces inside volumes [A3,A5] | opaque pass, global distance limits, segment composition | Global opaque compositing and depth-limit broadcast now precede MPI volume integration; a surface inside volumes on another rank matches Serial | Surfaces in front of, inside, and behind volumes; compare color and annotation occlusion | P1 |
| Ghosts, overlap ownership, AMR [A12] | preserve Ascent preprocessing before scene conversion; explicit AMR extension assessment | Serial/native MPI device support: UInt8 `viskores.cellGhost` excludes cells before tracing and compacts bounds/scalars. Duplicate layers, cross-type ownership, ghost-only ranks/domains, and mask-only migration agree with unique-cell Serial at 1/2/3 ranks; [MPI ghost contract and regressions](anari-native-mpi-ghost-cell-exclusion.md). Ascent preprocessing remains reference-only | Uniform structured and rectilinear masks are also implemented; [uniform tests](anari-structured-ghost-volumes.md). Explicit covered-coarse-cell masks now pass a two-level Serial and 1/2/3-rank reference comparison; [AMR tests](anari-explicit-amr-coverage.md). Automatic regular/rectilinear coverage and level priority are qualified in Serial and at 1/2/3 ranks; [AMR parameters and tests](anari-automatic-amr.md). Coverage caching, scalar refresh, exact dense-block compression, indexed selection, selective exchange, and 1/2/3-rank timing/memory checks are implemented; [scalability evidence and limits](anari-amr-scalability.md). Configured source-field/bit mapping, partial-cell/oblique/unstructured automatic coverage, GPU and larger-rank scaling qualification remain | P1 |
| Background and transparent export [A3] | renderer background applied after global composition | Native opaque, structured-volume, and tetrahedral-volume MPI paths apply background once after global composition; nonopaque background and zero-opacity geometric volume depth are tested | Broader output-format/alpha qualification remains | P0 |
| World annotations, axes, bounds [A1,A3] | geometry or shared internal annotation pass | Not in current acceptance scope | Future work: preserve depth testing with opaque and volume plots; verify clipping and camera changes | Deferred |
| Text, legends/color bars, annotation formatting [A1,A3] | final image overlay or proposed extension | Not in current acceptance scope | Future work: preserve position, angle, alignment, color, and formatting; avoid per-rank duplication | Deferred |
| PNG, metadata, Cinema, multiple outputs [A1,A3,A8] | mapped frame plus Ascent output orchestration | Adapter | Compare image dimensions, naming, alpha, metadata, and multiple-camera output | P1 |
| Scalar rendering/extracts [A8,A13] | scientific payload channels/extension; retain existing API during migration | Gap: arbitrary scalar payloads and explicit rays are not supplied by current ANARI frame channels | Preserve selected single-component Float32/64 fields, nearest-hit payload, image/rays Blueprint results, NaN default, and output precision | P2 |
| Dray higher-order surfaces/volumes [A9,A14] | native higher-order evaluation or explicitly accepted approximation/extension | Gap: standard linear geometry does not preserve Dray polynomial evaluation | Preserve mesh/field order, curved elements, direct slicing, volume integration, and depth; test projection extraction separately | P2 |
| Rover absorption/emission and path lengths [A10,A15] | specialized renderer/channels, extension design required | Gap/semantic divergence: optical depth, transmission/intensity and multiple energy groups differ from RGBA | Preserve single/double integration, unit_scalar, divide_emis_by_absorb, detector background, ray meshes, and scientific file outputs | P2 |
| Global shadows / ambient occlusion [A9] | distributed visibility tracing | Investigate requirement; nearest-image compositing cannot supply global visibility | Cross-rank occluder scene; classify local shading versus required global effects | P2 |
| CPU/GPU portability, memory, BVH reuse | backend implementation | Investigate performance; existing device dispatch paths are not qualification | Test supported devices, frame memory, scene reuse, transfers, and scaling separately | P2 |
| Sampling/opacity semantics [A5,V4] | transferFunction1D unitDistance plus device sampling policy | Shared ray-origin sampling lattice and union-volume-bounds diagonal/200 default implemented; matching explicit world-space spacing supported; complete Serial comparisons pass across MPI partitionings | Full-step endpoint quadrature differs from exact physical integration; overlap ownership and new Ascent color comparisons remain for review | P1 |
| Native ANARI integration reuse [A16] | port existing experimental scene adapters | Partial: three experimental branches exist; hackathon renderer maps float color/depth and calls VTK-h composition afterward | Reuse mappings selectively; fix camera fov/fovy, projected-depth conversion, background and distributed ownership before native MPI adoption | P0 |

## First reference suite

1. Asymmetric red/green opaque surfaces: both ranks contribute visible pixels,
   some rays miss, overlap changes winner spatially. Run with 1, 2, and 3 ranks.
2. Equal-depth surfaces with explicit ownership/tie expectations; reverse local
   object order and MPI rank assignment. Add empty/all-empty scenes.
3. Perspective/orthographic, non-square frame, pan/zoom, and tiled image regions.
4. Multiple local domains; point/cell pseudocolor and mesh overlay.
5. Uniform then unstructured volumes, multiple disconnected ray segments, opaque
   geometry crossing the volume, and partition-independent sampling.
6. World/screen annotations and transparent background/export.
7. Repeated updates and split communicator lifecycle.

For each case record actual backend, revisions, build/device/MPI configuration,
rank/domain assignment, channels, tolerances, reference provenance, and results.
Use float comparisons before byte conversion. Existing all-gather test only
establishes an initial scaffold; finite distance alone is not a hit predicate,
and equal-depth behavior is currently documented but not exercised.

## Source index

Ascent sources at the pinned revision:

- [A1: rendering schema and action adapter](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/ascent/runtimes/flow_filters/ascent_runtime_rendering_filters.cpp)
- [A2: local domain rendering, tiling, and surface composition](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/Renderer.cpp)
- [A3: scene ordering, depth broadcast, annotations/output](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/Scene.cpp)
- [A4: radix-k surface compositor](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/compositing/RadixKCompositor.cpp)
- [A5: volume paths](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/VolumeRenderer.cpp)
- [A6: partial compositor](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/compositing/PartialCompositor.cpp)
- [A8: VTK-h tests](https://github.com/Alpine-DAV/ascent/tree/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh), [Ascent tests](https://github.com/Alpine-DAV/ascent/tree/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent): raytracer[_par], point_renderer, mesh_renderer, multi_render[_par], volume_renderer[_par], scalar_renderer, render_2d/3d_mixed, cinema_a, color_bar_pos. Directory inventory confirmed; individual tests not all audited.
- [A9: Dray renderer](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/dray/rendering/renderer.cpp); higher-order requirements need a separate detailed audit.
- [A10: specialized partial contract](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/PartialComposite.hpp), [Rover scheduler](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/rover/typed_scheduler.cpp)
- A11–A17: see the pinned [detailed source audit](ascent-rendering-source-audit.md#additional-source-index) for option/default sources, runtime preprocessing, scalar extraction, Dray/Rover, experimental ANARI adapters, and camera conversion.

Viskores paths relative to this document, at the baseline above:

- [V1: geometry factory](../../viskores/rendering/anari-device/scene/surface/geometry/Geometry.cpp)
- [V2: frame traversal, channels, and worker lifecycle](../../viskores/rendering/anari-device/frame/Frame.cpp)
- [V3: matte material](../../viskores/rendering/anari-device/scene/surface/material/MatteMaterial.cpp), [samplers](../../viskores/rendering/anari-device/scene/surface/material/sampler/)
- [V4: spatial-field factory](../../viskores/rendering/anari-device/scene/volume/spatial_field/SpatialField.cpp), [transfer function](../../viskores/rendering/anari-device/scene/volume/TransferFunction1D.cpp)
- [V5: stored instance transforms](../../viskores/rendering/anari-device/scene/Instance.cpp)
- [V6: light factory](../../viskores/rendering/anari-device/scene/light/Light.cpp)
- [V7: perspective camera](../../viskores/rendering/anari-device/camera/Perspective.cpp), [orthographic camera](../../viskores/rendering/anari-device/camera/Orthographic.cpp)
- [V8: advertised device dependencies](../../viskores/rendering/anari-device/viskores_device.json)
- [V9: internal partial contract](../../viskores/rendering/raytracing/PartialComposite.h), [connectivity tracing](../../viskores/rendering/raytracing/ConnectivityTracer.cxx)

## Remaining decisions and runtime validation

Option families, reference test bodies, three ANARI branch inventories, core
Dray/Rover contracts, and applicable 1.1 spatial-field/channel extensions have
now been inspected; details and limits are in the companion audit. Remaining work:

- Decide whether to preserve or improve the camera helper's explicitly ignored
  VisIt settings and unusual view-angle conversion; add numerical ray references.
- Complete a tree-wide picking-consumer search; no picking requirement was
  found in the audited rendering adapters or scalar consumer path.
- Decide exact higher-order accuracy, AMR overlap ownership, annotation
  ownership, and whether additional lighting effects are required.
- Select production SDK versions; PTC is pinned for evaluation, not approved as
  a dependency or established as available in a release.
- Build and exercise the reference suite, including partial-compositor
  singleton/blending reproducers. No runtime parity is established by this audit.
