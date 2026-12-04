# Viskores ray tracing review

Date: 2026-12-02  
Revision: `b48002774` (`Merge pull request #480 from ax3l/scalar-renderer-rays`)  
Scope: `viskores/rendering/raytracing`, rendering mapper/canvas/connectivity and ANARI callers, and non-rendering cell locators.

Review and phase 2 implementation. Clone had a pre-existing modified `data` entry. It was left untouched.

## Summary

Rendering ray tracing uses a shared linear BVH builder/traverser for triangle, quad, sphere, cylinder, glyph, and mesh-boundary intersections. It aims for fast device traversal through Morton ordering and compact nodes, but relies on fragile bounds, depth, and lifecycle assumptions. The primary non-rendering spatial indices (`CellLocatorTwoLevel` and `CellLocatorGeneral`) are not equivalent BVHs: they locate cells containing points, while the rendering BVH finds nearest ray/primitive hits.

## Findings

### High priority

1. **Traversal stack depth cost.** [BVHTraverser.h](../../viskores/rendering/raytracing/BVHTraverser.h:144) uses `todo[64]`. Phase 2 adds overflow detection and a leaf-scan correctness fallback. Deep-tree tests and GPU validation remain needed; fallback can be very slow.

2. **BVH input validation added.** [BoundingVolumeHierarchy.cxx](../../viskores/rendering/raytracing/BoundingVolumeHierarchy.cxx:555) now defines empty trees, validates all component lengths, rejects non-finite/inverted bounds, and checks index/allocation sizes. Serial tests cover empty and malformed input.

3. **Caller AABB preservation fixed.** Builder now copies inputs before sorting and singleton duplication. Tests cover singleton and multi-AABB input preservation. Copy cost needs profiling.

4. **`RayTracer` lifecycle checks added.** [RayTracer.cxx](../../viskores/rendering/raytracing/RayTracer.cxx:232) rejects null intersectors, `Clear()` resets shape count, and render checks required map/field state. Test covers count reset.

### Medium priority

5. **Sphere zero-direction ray divides by zero.** [SphereIntersector.cxx](../../viskores/rendering/raytracing/SphereIntersector.cxx:320) solves a quadratic using `a = dot(dir,dir)` without validating `a`. Public Ray arrays allow callers to provide degenerate/non-finite rays. Treat them as misses or validate rays. Audit cylinder/glyph similarly.

6. **Ray/buffer size validation added.** [RayOperations.h](../../viskores/rendering/raytracing/RayOperations.h:292) accepts `Id` and rejects negative sizes. [ChannelBuffer.h](../../viskores/rendering/raytracing/ChannelBuffer.h:54) checks channel products and all edited size/channel paths. Serial regression covers invalid channels and overflow rejection. Direct negative ray resize still lacks a test.

7. **Float64 watertight fallback precision fixed.** [TriangleIntersections.h](../../viskores/rendering/raytracing/TriangleIntersections.h:183) now retains `Precision` in both fallback paths. Test covers a Float64 shared-edge hit; near-degenerate cases remain open.

8. **Packed energy field validation tightened.** [ConnectivityTracer.cxx](../../viskores/rendering/raytracing/ConnectivityTracer.cxx:264) checks component count, overflow, exact absorption/emission lengths, and named ray buffer layout before tracing. Regression covers a trailing absorption value and malformed path-length buffer; malformed emission field/buffer cases remain open.

9. **RayTracer render prerequisites checked.** `SetField` validates point/cell association and range count; render validates map and field before dispatch. Primitive compatibility and data cardinality remain caller/intersector responsibilities.

10. **BVH construction lifecycle fixed; source invalidation remains manual.** `Construct()` now marks success, and tests cover repeated construction plus `SetData` rebuild. Public AABB handles remain mutable, so geometry edits do not invalidate a built tree automatically; callers must call `SetData` and `Construct`.

11. **Connectivity ray buffer validation added.** `FullTrace` and `PartialTrace` now validate primary, emission, and path-length buffer shape before worklets. Invalid-energy and malformed named-buffer cases still need direct regressions.

### Maintainability/performance

12. **Packed BVH layout is opaque.** Four `Vec4f_32` entries per node, integer child IDs bit-copied into floats, negative leaf encoding, and `END_FLAG` sentinel couple layout and traversal. Encapsulate encoding/access, document invariants, add layout/range checks, and retain compact layout only if benchmarks support it.

13. **Triangle intersection variants differ in edge semantics.** Möller–Trumbore has a fixed absolute epsilon and mixed barycentric checks; watertight generic and Float64 implementations duplicate logic. Add behavior tests across scales, winding, shared edges, grazing/parallel rays, degenerate triangles, and distance endpoints before consolidation.

14. **Mutable public arrays weaken invariants.** Ray buffers/count and BVH data are public, allowing mismatched lengths and stale trees. Add non-breaking validation/accessors incrementally; avoid a broad API break.

15. **Renderer stages overlap.** `RayTracer`, scalar/volume/connectivity tracers, mappers, and ANARI adapters each manage setup and data flow. Hot paths perform scans/copies and `RayTracer` shades after each intersector. Profile build, copies, synchronization, repeated shading and tracing before refactoring; then isolate ray generation, intersection, hit attributes, shading/integration, and canvas transfer with explicit buffer lifetimes.

16. **Low-level BVH coverage remains partial.** New tests cover empty/singleton/many/malformed boxes and input preservation. Equal Morton keys, deep-tree overflow activation, parallel rays, exact distance endpoints, and full traversal correctness remain untested.

## Can BVHs be shared with other Viskores code?

`viskores::cont::CellLocatorTwoLevel` builds nested uniform grids over cell bounds. Its execution API answers point-in-cell queries and supports a previous-cell hint. `CellLocatorGeneral` dispatches among uniform, rectilinear, and two-level grid locators. These are not BVHs and do not implement ordered ray traversal or nearest primitive hits. Replacing the render BVH with these locators is not direct reuse; rebuilding ray traversal on top of grid bins may cost performance and duplicate semantics.

A shared, internal AABB BVH component is feasible and advisable for actual common needs: validated AABB input, construction, device-ready node storage, and safe traversal scaffolding. Rendering can adapt triangle/sphere/cylinder leaves. Keep point-location grids and structured/rectilinear fast paths. First unify the rendering BVH behind an internal component with stable public APIs; later evaluate any locator use only for queries it can serve. Benchmark build time, memory, traversal, portability, and point-location separately on uniform, clustered, degenerate, and irregular data. A shared node layout alone is insufficient: build/update policy, device lifetime, stack safety, and query semantics need contracts too.

## Change plan

### Phase 0: Regression baseline

- Add isolated BVH builder/traversal tests: zero/one/many/malformed boxes, duplicate Morton keys, deep trees, shared triangle edges, zero/parallel rays, min/max endpoints.
- Capture mapper/tracer output on serial and available GPU backends.
- Benchmark build, memory, traversal, full-render time.

### Phase 1: Correctness and bounds safety

- Define empty BVH behavior; validate AABB lengths, finite bounds, and min <= max.
- Preserve source AABBs and keep singleton duplication internal.
- Remove or prove the 64-entry stack assumption.
- Fix Float64 fallback narrowing and define intersection endpoint semantics.
- Fix RayTracer clear/count, Ray resize width and validation, ChannelBuffer checked sizing, and energy length validation.
- Validate render prerequisites and named-buffer contracts before dispatch.

### Phase 2: Lifecycle and update model

- Correct/test construction flags and repeated build/SetData behavior. **Implemented:** `SetData` invalidates; successful `Construct` marks ready; regression tests cover repeated construction and rebuild.
- Specify snapshot versus live-handle semantics and invalidation boundaries. **Implemented:** construction snapshots AABB values for the tree, while `AABB` handles remain shared. In-place edits are not observed; callers must call `SetData` and `Construct` after edits. The existing public mutable arrays prevent automatic invalidation.
- Test mapper/tracer reuse across frames and buffer resets. **Implemented for serial regressions:** one RayTracer renders two frames; both MapperRayTracer and MapperConnectivity are reused across different datasets with canvas clears; ConnectivityTracer replaces volume/energy/volume data and rejects malformed energy and named path-length buffers. Device and broader buffer-reset coverage remains open.

### Phase 3: Performance and maintainability

- **Profile evidence (serial Release, AppleClang 21, 2026-12-02):** a temporary profiling driver used Tangle `128^3` (2,048,383 cells, 193,548 exterior triangles), a 1920x1080 camera, and 577,600 active rays. Triangle extraction took 1.12 s; `TriangleIntersector::SetData` including BVH construction took 0.226 s. With the intersector already built, median ray generation took 0.847 ms and `RayTracer::Render` took 122.5 ms across 10 iterations. The renderer logger showed about 116-118 ms intersection, 8.0 ms intersection data, and 0.8-0.9 ms color lookup/shading. Three complete `MapperRayTracer` frames took 1.399, 1.395, and 1.385 s each. Each frame extracts triangles and rebuilds the intersector/BVH, so setup dominates the complete mapper frame on this static dataset.
- **Phase 3 benchmark implementation:** `benchmarking/BenchmarkRayTracing.cxx` now has separate extraction, BVH build, ray generation, reused-tracer render, and complete mapper-frame benchmarks. It sweeps 64³/128³ Tangle geometry, 640x360/1920x1080 images where relevant, and reports item throughput. Reused-tracer measurements recreate rays and reset their channel buffer outside the timed section; they time tracer rendering only. Mapper-frame measurements include triangle extraction, BVH construction, ray creation, tracing, and canvas write, but not canvas clearing. The temporary stage profiler remains at `/private/tmp/viskores-raytrace-profile.cxx`; the official suite is repeatable but does not count allocations or bytes transferred.
- **Stage benchmark results (serial Release, Google Benchmark 1.10.0, 3 repetitions, 0.1 s minimum):** extraction median was 120 ms at 64³ and 1047 ms at 128³; BVH construction median was 57.5 ms and 242 ms. Ray generation at 640x360 was about 0.100 ms; at 1920x1080 it was 0.818 ms for 64³ bounds and 0.836 ms for 128³ bounds. Reused tracer render at 640x360 was 15.3 ms (64³) and 16.1 ms (128³); at 1920x1080, 137 ms and 146 ms. Full mapper-frame medians were 196 ms (64³, 640x360), 328 ms (64³, 1920x1080), 1316 ms (128³, 640x360), and 1460 ms (128³, 1920x1080). Full-frame variation was low in these runs (CV 0.37–3.02%); extraction and BVH setup dominate at 128³, while image size has a larger effect for 64³. These are machine-specific directional results, not cross-platform claims.
- **Refactor direction:** keep rendering APIs and the local BVH. First investigate whether mapper-owned triangle extraction/BVH can be reused safely for unchanged geometry; current mutable/shared arrays provide no reliable invalidation signal, so caching needs an explicit contract. Separately profile connectivity compaction: `CompactActiveRays` performs `CopyIf` per ray array and `ChannelBufferOperations::Compact` repeats an exclusive scan for each buffer; do not fuse them until data shows this path matters and semantic tests cover it.
- Consolidate intersection kernels only after semantic tests; avoid virtual dispatch in GPU hot loops.
- Defer shared acceleration-structure integration until benchmark evidence shows a concrete benefit. Keep the rendering BVH rank-local for MPI work.

## Verification targets

Run `UnitTestMapperRayTracer`, `UnitTestRayTracingTexture`, geometry mapper, connectivity, scalar and volume tests, new BVH tests, and `SourceInInstall` after source/header organization changes. Build/test serial and supported GPU backends. Use sanitizers/device memory checking for malformed/deep cases. Tests were not run for this review.

## Distributed-memory / MPI rendering readiness

### Existing foundations

Viskores already has MPI/DIY infrastructure (`EnvironmentTracker`, DIY-backed `FieldRangeGlobalCompute` and global bounds utilities), local `PartitionedDataSet` support, and `CellLocatorPartitioned` for multi-partition point location on one device. The rendering API accepts a `PartitionedDataSet` in `Actor`, but this is local object structure; `Scene::Render` loops actors and mapper calls remain rank-local. `CanvasRayTracer` contains no observed distributed collectives.

Connectivity has the most relevant groundwork: `ConnectivityTracer::PartialTrace` returns `PartialComposite` records with `PixelIds`, segment-end `Distances`, color/transmittance `Buffer`, and optional emission/path lengths. This suggests independent ranks can trace local domains and return per-pixel segment contributions. However, the record has no rank/domain/order metadata or serialization/communication contract, and no compositor using it exists in this repository. `ConnectivityProxy::Trace(camera, canvas)` invokes `FullTrace` on the local dataset and writes local canvas output; it does not use `PartialTrace` or global composition.

### Risks and design requirements

1. **Ray distribution and return protocol are absent.** Define who owns camera rays and canvas pixels, whether all ranks trace all rays or only a screen subset, how empty local domains participate, and how per-pixel results return to the image owner. Preserve stable global pixel IDs across ray compaction. Include collective ordering and error propagation so one rank cannot throw/exit while peers wait in a collective.

2. **Surface composition needs depth semantics.** Current intersectors retain nearest hit only within a local intersector/ray state; multiple rank-local canvases need a depth-aware image reduction (nearest valid depth, color/alpha tie policy, background handling). Alpha blending rank outputs in arbitrary rank order is incorrect when surfaces are interleaved in depth. The current Canvas surface conversion blends locally and updates local depth; define global depth/color exchange or distributed depth peeling/order strategy.

3. **Volume composition needs ordered segments.** `PartialTrace` may produce multiple local in-mesh segments and uses `PixelIds` and end distances, but distributed composition needs segment entry and exit distances in a common camera/ray parameterization, ordering across ranks, transparent/empty gaps, and a well-defined front-to-back operator. `Distances` documents only composite end; exact entry, clipping, overlap, and duplicate/ghost handling need to be formalized. Do not assume one contribution per rank per pixel.

4. **Ghost and overlapping partitions affect correctness.** Connectivity sampling skips nonzero ghost cells in some paths, while mesh-boundary extraction, ownership, and partition overlap still determine whether a ray sees duplicate surface/volume contributions. Define a global ownership rule for shared faces/cells and ghost levels. Exercise overlapping, touching, disjoint, and non-convex rank domains.

5. **Global camera bounds and scalar ranges must be collective.** Camera reset and mapper defaults based on local bounds/ranges can differ by rank. Use `BoundsGlobalCompute` / `FieldRangeGlobalCompute` or equivalent collective metadata, ensure all ranks use identical camera matrices, clipping planes, sample distance, transfer functions, dimensions, and background. Existing `MapperConnectivity` computes default sample distance from local coordinates.

6. **The raytracing BVH is rank-local by construction.** That is suitable for domain-decomposed rendering if each rank builds only its local acceleration structure. Avoid a global BVH unless the design explicitly supports distributed node traversal. Build cost/memory, local empty ranks, update policy, and load imbalance need attention. A global rank-level bounds structure could cull rank work before tracing, but must preserve correct ordering/compositing.

7. **Communication volume and GPU staging can dominate.** Returning full local images costs O(pixels × ranks); returning sparse per-pixel segments may reduce work but can grow with crossings and sample detail. Measure bytes, synchronization, rank imbalance, and host/device copies. Keep communication payload compact and avoid forcing device arrays through host serialization for each iteration.

8. **MPI lifecycle and deterministic behavior need explicit contracts.** Clarify communicator selection, MPI ownership/initialization, rank failures, reproducibility/tie breaking, and collective call ordering. Leverage existing DIY patterns where appropriate; rendering code currently has no observed communicator use.

### Recommended MPI path

Start with distributed volume rendering through `PartialTrace`, since its output already carries per-pixel partial contributions. First specify and test a serial reference compositor using explicit entry/exit intervals and front-to-back compositing. Then add a DIY/MPI exchange/reduction layer with stable pixel IDs and deterministic segment ordering; test one rank, multiple ranks with identical domains, disjoint depth-ordered slabs, overlap/ghost cases, and empty ranks. Compare output against a monolithic reference.

Treat distributed surface rendering as a separate stage: define depth/color reduction semantics before implementation. Add global bounds/range agreement and camera consistency early. Keep each rank's BVH local and explore rank-bounds culling only after correctness. The common internal BVH proposal remains compatible with MPI: it should be rank-agnostic and consume local bounds, while distributed orchestration and compositing live above it.

Add this as a dedicated MPI phase after local correctness/lifecycle work:

- **MPI Phase A — contracts and serial compositing:** specify global ray/pixel ownership, interval/depth semantics, ghost ownership, collective error behavior, and implement a serial reference compositor over `PartialComposite`.
- **MPI Phase B — volume prototype:** communicate sparse local segments through DIY, compose deterministically, and validate against monolithic renders on multi-rank tests.
- **MPI Phase C — surface path:** implement and test depth-aware distributed surface reduction separately.
- **MPI Phase D — scale and harden:** measure communication, load balance, rank bounds culling, device staging, reproducibility, and failure handling across MPI + GPU configurations.

### Deferred follow-up: shared acceleration structure

- After local correctness and MPI prototypes stabilize, prototype a general internal AABB BVH independent of cell locators.
- Migrate rendering intersectors behind unchanged APIs and compare performance against the stabilized rendering BVH.
- Evaluate `CellLocatorTwoLevel` separately for point queries. Do not force grid locators to implement nearest-hit ray queries.
- Proceed only if measurements or maintenance needs justify the integration; otherwise keep specialized structures.

Tests should include multiple rank counts, ranks with no local cells, disjoint and overlapping partitions, shared/ghost boundaries, rank permutation, transparency, camera clipping, and MPI+GPU execution. Existing global bounds/range reductions are useful infrastructure but do not provide image compositing.

## Phase 2 implementation status (2026-12-02)

- Added `UnitTestRayTracingBVH.cxx` and registered it in rendering tests. It covers empty, singleton, multi-AABB, malformed bounds, input preservation, repeated build/SetData, Float64 shared-edge intersection, tracer clear/count, and channel-buffer validation. Mapper tests cover reuse across datasets; connectivity tests cover data replacement and malformed energy/named buffers.
- Fixed caller AABB mutation, empty/malformed BVH handling, 32-bit node and allocation limits, traversal stack overflow safety, Float64 fallback narrowing, ray/buffer sizing checks, energy field/buffer contracts, RayTracer setup/count checks, and connectivity mesh-container replacement leak.
- Configured a serial Release build in `/private/tmp/viskores-raytracing-build`. All 12 rendering mapper, texture, BVH, and scalar renderer tests passed after lifecycle additions; `git diff --check` passed.
- GPU backends, deep-tree fallback activation, malformed emission inputs, negative ray resize, MPI behavior, and performance remain unverified. Private AABB copies add build cost that needs measurement.
- The earlier singleton regression failure is resolved. No standalone BVH benchmark harness exists in the reviewed test setup.

## Performance profiling (2026-12-02)

- After Google Benchmark 1.10.0 was installed, CMake configured in `/private/tmp/viskores-raytracing-benchmark-build`. The first benchmark compile exposed Viskores' use of an obsolete internal Google Benchmark registration signature; `benchmarking/Benchmarker.h` now uses the public `RegisterBenchmark` API. `BenchmarkRayTracing` then built successfully.
- Direct original/current comparison: built the original revision (`b4800277401576f1b0d50d0d69886d88cd318b08`) from an isolated source archive in `/private/tmp/viskores-original-src`, and built the current checkout in `/private/tmp/viskores-raytracing-benchmark-build`. Both used the same serial Release configuration, Google Benchmark 1.10.0, Tangle `128^3`, 1920x1080, 3 repetitions, and 0.5 s minimum per repetition. The original median was **151 ms** (0.957 ms standard deviation; 0.63% CV); current median was **155 ms** (0.459 ms standard deviation; 0.30% CV), or about **2.6% slower** in this run. The reported mean matched the median at the displayed precision. Both source trees needed the same `Benchmarker.h` compatibility edit for Google Benchmark 1.10.0, outside ray-tracing code. Host load averages were around 6–7; treat this small difference as inconclusive pending repeated A/B runs on a quieter host.
- The official benchmark times ray generation plus `RayTracer::Render`, includes shading, and excludes extraction and BVH construction. Those stages are built before its timed loop. Thus it compares the per-frame ray/render kernel for this workload, not full mapper cost or the total effect of all correctness hardening.
- Used a temporary serial profiling executable to split stages. At 128³ Tangle and 1920x1080, intersection accounts for about 93% of reused `RayTracer::Render`; extraction plus BVH build costs about 1.34 s per `MapperRayTracer` frame. Three measured complete frames varied by about 14 ms (1%).
- The earlier 64³ case took 143 ms extraction, 61 ms BVH construction, 0.109 ms median ray generation, and 12.29 ms median reused-tracer rendering at 640x360 with 64,516 active rays. This confirms ray count and geometry size affect distinct phases; these samples are directional only.
- No allocation counts, cache counters, device synchronization counters, GPU runs, or MPI runs were collected. The small 2.6% original/current ray-render delta remains inconclusive; repeat with alternating runs and quieter host load before drawing a conclusion. Use the new stage suite as baseline before considering BVH or mapper caching changes.
