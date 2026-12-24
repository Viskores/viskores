# Handoff: Next Steps Toward an MPI-Enabled Viskores Renderer

## Goal

Develop a distributed renderer that renders data partitioned across MPI ranks and produces a correct, composited image. Start by choosing a narrow rendering mode and proving correctness with a small two-rank example before designing a public API or optimizing communication.

## Workspace and Current Branch

- Repository: `/Users/dpn/proj/viskores/raytracing/viskores`
- Current branch: `raytracing-benchmarks`
- Current commit: `073ff20d5` (`Restart CI build`)
- The checkout was clean when this handoff was prepared.
- This branch contains benchmark changes (`ab61ef130`) and tracer-reuse work from PR #501 (`7f84ade16`).
- Separate local branches for BVH hardening (`0630ad6a3`), Float64 triangle precision (`572e6dbd9`), and channel-buffer safety (`79cfd70dc`) are not ancestors of this branch's head. Check their current PR and merge status before choosing a base.

## Existing MPI and Rendering Pieces

- MPI is optional and disabled by default. CMake options include `Viskores_ENABLE_MPI` and, when MPI is enabled, `Viskores_ENABLE_GPU_MPI`.
- `viskores::cont::EnvironmentTracker::GetCommunicator()` exposes Viskores' DIY communicator.
- MPI usage and test patterns exist in examples such as `examples/streamline_mpi` and in MPI-enabled CI configurations.
- The surface ray-tracing path is `MapperRayTracer` → local triangle extraction and intersector → local ray tracing → `CanvasRayTracer`. Each mapper call clears its tracer and builds from the rank's local mesh.
- The volume path is separate: `MapperConnectivity` → `ConnectivityProxy` → `ConnectivityTracer`. `ConnectivityTracer::PartialTrace` returns per-pixel partial composites with distances and channel buffers, which may help with distributed volume compositing.
- The rendering paths do not currently perform MPI communication. In particular, there is no MPI caller of `PartialTrace` in the rendering code.

## Initial Design Decision

Choose the first target explicitly:

- **Opaque triangle surfaces:** each rank traces the same camera rays against its local geometry, then ranks select the nearest valid hit per pixel. This is a relatively small correctness prototype.
- **Volume rendering:** ranks need to combine partial ray segments in depth order. `PartialComposite` may provide a starting point, but communication and ordering semantics need investigation.
- Transparency, multiple fragments per pixel, and GPU-aware MPI should be follow-on scope unless the initial requirements demand them.

A simple all-gather may be acceptable for a correctness prototype, but image-sized data per rank will not scale. Define and test the compositing result before optimizing communication.

## Suggested First Milestone

For an initial opaque-surface prototype:

1. Confirm the intended rendering mode and how data is assigned to ranks.
2. Build with MPI and rendering enabled; start with the Serial device.
3. Render a tiny scene split across two ranks, with overlapping surfaces at different depths.
4. Compare the distributed image against a serial reference. Include a rank with no geometry and define behavior for equal-depth hits.
5. After correctness, decide where distributed compositing belongs in the API and how to reduce communication.
6. Add an MPI regression test and run it with two ranks, following existing MPI test patterns.

## Previous Benchmark Context

A CPU Serial `BenchMapperFrame` comparison ran on the Mac between main baseline `ad1b00b` and PR head `073ff20d`. For a 128³ Tangle at 1920×1080, median frame times were 1247.5 ms and 1249.4 ms respectively, effectively unchanged. Other cases were within about 1%, except for a smaller 64³/1080p case whose repeated runs varied substantially. Treat these results as a local CPU reference, not evidence about GPU or MPI performance.

Raw results:

- Main baseline: `/private/tmp/viskores-raybench-main-ad1b00b/mapper-frame-all.json`
- PR #503: `/private/tmp/viskores-raybench-503-073ff20d/mapper-frame-all.json`

## First Actions in the New Chat

Inspect the current checkout and live PR/branch state, then confirm whether the first milestone should target opaque triangle surfaces or volume rendering. Keep the prototype separate from public API changes until the rendering semantics are clear.
