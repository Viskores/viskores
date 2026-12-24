# Viskores ANARI rendering plan, using Ascent as a reference

Status: proposed implementation roadmap, 2026-12-17.

## Goal and scope

Complete rendering functionality in the Viskores ANARI device and interop
layers. Use Ascent's existing tests and rendering outputs as reference cases to
compare behavior and identify differences. Implement fixes in Viskores; record
observed differences and likely causes for review rather than making Ascent
production integration a deliverable.

Baseline scope is the existing VTK-h rendering workflow. Inventory Dray's
higher-order rendering and Rover's scientific absorption/emission requirements
explicitly; do not claim a complete replacement until those requirements are
implemented or a scope decision is recorded. Scientific data preparation and
pipeline filters can remain in Ascent. Annotation ownership requires an explicit
decision; complete user-visible output is required regardless of ownership.

The [compatibility matrix](ascent-rendering-compatibility.md) tracks source
evidence, Viskores implementation gaps, and Ascent reference results.
Annotation, light, and broader Blueprint field coverage remain future work and
do not block the current milestone. The earlier [handoff](mpi-renderer-handoff.md)
records the initial MPI prototype context.

## Required Ascent test gate

Viskores unit tests establish device behavior with focused fixtures. Ascent
tests provide reference scenes and images: run the corresponding Viskores
renderer on equivalent inputs, compare outputs, and record the differences.
Keep those Viskores regressions separate from the Ascent reference runs. No
production Ascent backend change is required by this plan.

The [first comparison batch](ascent-anari-acceptance-results.md) provides an
exact Viskores fixture port and paired Ascent reference runs. Cell-associated
scalar indexing is fixed; the 2D shading difference is recorded and accepted
for this milestone; the selected structured-volume comparison passes when the
Viskores adapter supplies the per-volume sample-distance extension. Remaining
work is Viskores device functionality and test coverage, with Ascent used to
measure and document behavior.

Direct [volume sampling and multiple-domain regressions](anari-volume-sampling-tests.md)
now cover explicit/default/reset intervals, unequal local bounds, nonuniform
transfer functions and disconnected constant-medium segments. The colored-segment
ordering defect is now fixed by per-pixel depth sorting and front-to-back
composition; object/group/instance reversal and camera permutations pass.
The deferred VTK-h batch example is not part of this work item.

[Instance transforms](anari-instance-transforms.md) are now applied by the device
for surface geometry and structured volumes, with shared-data, update,
world-depth/bounds, analytic geometry and color/depth image regressions. Serial
validation passes; GPU/MPI qualification remains later work.

## 1. Inventory requirements and establish references

- Inventory surfaces, points, mesh lines, volumes, materials, color tables,
  cameras, lighting, annotations, tiled rendering, multiple domains, and channels.
- Include mixed plots, empty ranks, changing data, subcommunicators, and output.
- Map each requirement to standard ANARI objects, device work, adapter work,
  or a proposed extension. Distinguish supported code from verified behavior.
- Record serial and MPI references from Ascent's current renderer. Record exact
  Ascent, Viskores, and ANARI SDK revisions and build settings for each run.

Deliverable: a reviewed compatibility matrix and reference scenes defining
completion. Existing test filenames are starting points, not evidence they pass
through ANARI.

## 2. Establish reliable serial ANARI-Viskores rendering

- Resolve hit validity and miss encoding; distinguish camera distance from
  projected canvas depth.
- Complete orthographic projection and camera clipping/default behavior.
- Verify transforms, field associations, colors, opacity, output channels,
  backgrounds, and repeated scene updates.
- Preserve float color internally; perform output conversion at the boundary.

Exit: basic Ascent scenes render through ANARI on one rank, including multiple
local domains and camera variants.

## 3. Add native MPI opaque rendering behind ANARI

First CPU correctness milestone implemented and tested with 1, 2, and 3 ranks:
opt-in native compositing, empty ranks, deterministic ties, communicator
ownership, split/reordered communicators, multiple frames, and collective
validation. See [supported contract and tests](anari-native-mpi-opaque.md).
Full `KHR_DATA_PARALLEL_MPI` conformance, scalable communication, and winning
ID payloads remain. The native path currently uses a host gather and does not
require PTC; the evaluation route below remains optional future work.

- Implement the semantics of `KHR_DATA_PARALLEL_MPI`: corresponding objects,
  collective frame rendering, communicator handling, and rank-0 output.
- Define communicator lifetime, object/frame ordering, error agreement, MPI
  thread support, and interactions between multiple frames.
- Reuse an established compositor where practical. Select the winning fragment's
  color, distance, and supported IDs together; define deterministic ties.
- Establish global bounds when needed; handle empty and all-empty ranks.

Use ANARI PTC wrapping Viskores as an early integration/comparison route. PTC is
not a general solution for interleaved volume segments. Evaluate its SDK revision
and MPI/oneTBB requirements before adding dependencies. Do not perform both PTC
compositing and VTK-h compositing on the same completed frame.

Exit: serial and MPI opaque results agree across partitionings and rank counts.

## 4. Add distributed volumes and mixed scenes

First native structured-volume milestone implemented: disjoint domains use a
shared ray-aligned lattice, automatic global spacing or matching explicit
spacing, per-domain interval exchange, and global opaque clipping. Permanent
1/2/3-rank tests compare against complete Serial media and save color/depth
images. See [contract and coverage](anari-native-mpi-volume.md).
Serial tetrahedral input is now implemented with analytic and structured-reference
tests; see [the connectivity-tracer audit and implementation](anari-tetrahedral-volumes.md).
Native MPI tetrahedra now have geometric boundary ownership and permanent
1/2/3-rank Serial-reference color/depth regressions, including transformed
instances and interleaved cell partitions; see
[contract and coverage](anari-native-mpi-tetrahedral-volumes.md).
Serial convex planar-faced hexes are now implemented with trilinear vertex
interpolation, analytic tapered-cell checks, structured-reference comparisons,
and saved color/depth PNGs; see [the hex contract and audit](anari-hexahedral-volumes.md).
Native MPI planar-faced hexes now use the same owned intervals and sparse
compositor, with analytic boundary ownership and complete Serial-reference
comparisons at 1/2/3 ranks. Persistent-frame field/geometry changes,
redistribution, and mixed tetrahedral/hex worlds are covered; see
[the MPI hex milestone](anari-native-mpi-hexahedral-volumes.md).
Serial validity-certified warped hexes now use bilinear face intersections,
consistent containment and curvature-aware boundary ownership, with analytic
and saved-image regressions; see [the warped hex milestone](anari-warped-hexahedral-volumes.md).
Native MPI certified warped hexes now share the bilinear tracer and sparse
interval compositor, with curved-boundary ownership and analytic/Serial
color/depth regressions at 1/2/3 ranks; see
[the MPI warped-hex milestone](anari-native-mpi-warped-hexahedral-volumes.md).
Serial planar convex wedges now use native six-node interpolation and explicit
internal face intervals, with analytic and saved color/depth regressions; see
[the wedge audit and contract](anari-wedge-volumes.md).
Native MPI wedges now reuse those owned intervals and the sparse compositor,
with analytic boundary ownership and Serial-reference color/depth regressions
at 1/2/3 ranks; see [the MPI wedge milestone](anari-native-mpi-wedge-volumes.md).
Serial planar-base convex pyramids now use native interpolation with a stable
base-plane inverse near the apex, owned face intervals, and analytic color/depth
regressions; see [the pyramid audit and contract](anari-pyramid-volumes.md).
Native MPI planar-base pyramids now use the same owned intervals and sparse
compositor, with shared-apex/face/edge ownership, near-apex analytic checks,
and Serial comparisons at 1/2/3 ranks; see
[the MPI pyramid milestone](anari-native-mpi-pyramid-volumes.md).
Serial mixed-cell fields now retain native tetrahedral/hex/wedge/pyramid
interpolation and cross-type full-face ownership, with saved color/depth
comparisons and analytic boundary checks; see
[the Serial mixed-cell contract](anari-mixed-cell-volumes.md).
Native MPI mixed-cell fields now retain the same native bases and cross-type
face/edge ownership at 1/2/3 ranks, with analytic and complete Serial image
comparisons; see [the MPI mixed-cell milestone](anari-native-mpi-mixed-cell-volumes.md).
Serial explicit ghost-cell exclusion now removes masked native cells and
ghost-only points before tracing, with mixed-cell, shared-boundary, and live
mask-update image regressions; see [the ghost-mask contract](anari-ghost-cell-exclusion.md).
Native MPI explicit ghost masks are now qualified at 1/2/3 ranks, including
duplicate layers, ghost-only domains/ranks, active sampling bounds, cross-type
boundaries, and mask-only migration; see
[the MPI ghost milestone](anari-native-mpi-ghost-cell-exclusion.md).
Serial rectilinear fields are now implemented through the approved
`viskores.structuredRectilinear` subtype, retaining compact unmasked axes, native
physical-coordinate interpolation, ghost exclusion, and saved color/depth
regressions; see [the rectilinear contract](anari-rectilinear-volumes.md).
Native MPI rectilinear fields now agree with complete Serial and hex references
at 1/2/3 ranks, including nonuniform partitions, ghost halos, exact shared
faces/edges, active sampling bounds, and mask-only migration; see
[the MPI rectilinear milestone](anari-native-mpi-rectilinear-volumes.md).
Uniform `structuredRegular` ghost exclusion now follows the same source-cell
mask contract, preserving the unmasked/all-zero fast path and using compact
native hexes for exclusions. Serial and 1/2/3-rank regression batches cover
partition/ownership and live scalar/mask updates; see
[the uniform ghost milestone](anari-structured-ghost-volumes.md).
Explicitly masked two-level coarse/fine coverage now passes Serial and 1/2/3-rank
MPI comparisons against a visible-cell reference, including coplanar ownership
and analytic color checks; see [the AMR regression](anari-explicit-amr-coverage.md).
Automatic AMR coverage and declared refinement priority now support axis-aligned
regular/rectilinear blocks through `viskores.amr.group` and `viskores.amr.level`.
Two/three-level Serial and 1/2/3-rank tests pass, including ghost fallback,
metadata/coordinate updates, coplanar ownership, and rejection/recovery;
see [the automatic AMR contract](anari-automatic-amr.md).
The [AMR scalability milestone](anari-amr-scalability.md) adds exact dense-block
compression, spatial coverage pruning, selective MPI exchange, collective cache
invalidation, scalar-only refresh, and timing/memory regression benchmarks at
1/2/3 ranks. Larger-rank and GPU performance remain unqualified.
Remaining AMR work includes partial-cell cutting and automatic coverage on
unstructured or oblique blocks, plus GPU and communication qualification.
Warped-sided wedges/bases, general
overlap/AMR ownership, scalable transport, GPU qualification, and full standard MPI extension
conformance remain.

- Retain per-ray volume segments until their distributed order is established.
- Support structured and unstructured inputs and multiple domains per rank.
- Composite opaque surfaces first and distribute opaque distance limits before
  volume integration. Apply background after global compositing.
- Define sampling phase, sample spacing, opacity correction, ghost handling,
  overlap ownership, disconnected segments, and required AMR behavior.
- Investigate existing Ascent partial-compositor edge cases before reuse.

Exit: volumes and mixed scenes remain consistent when partitions and rank
ownership change. Depth sorting alone does not resolve physically overlapping
contributing intervals; specify ownership or interval integration semantics.

## 5. Complete Viskores ANARI functionality, using Ascent references

- Implement supported ANARI objects, fields, transfer functions, and data
  updates in Viskores. Use equivalent Ascent fixtures to compare results.
- Implement frame channels, image regions, and multiple-camera behavior in the
  Viskores ANARI device where needed. Keep Ascent output orchestration outside
  this implementation scope.
- Lighting, annotations, legends, and broader Blueprint field encodings are
  future work and should be recorded when observed in the reference suite.

Exit: selected Viskores ANARI requirements have implementation tests, with
Ascent comparisons and remaining differences documented for user review.

## 6. Preserve specialized rendering requirements

- Compare Dray higher-order rendering and Rover absorption/emission against
  ANARI-Viskores. Preserve scientific semantics through standard objects where
  possible; document and review extensions where necessary.
- Assess global shadows and ambient occlusion requirements. Image compositing
  cannot reconstruct cross-partition visibility; add distributed visibility
  tracing if those effects are required.

Exit: each specialized requirement has a validated implementation or an explicit
scope decision. Mark unresolved requirements as unresolved, not unsupported by
the ANARI standard without checking applicable extensions.

## 7. Optimize and qualify for production

- Measure tracing, acceleration-structure construction, transfers, compositing,
  frame latency, and peak host/device memory separately.
- Optimize persistent geometry/BVH reuse, sparse exchange, batching, and
  GPU-aware communication based on measurements.
- Qualify CPU/GPU execution, MPI implementations, subcommunicators, large
  frames, resource release, and repeated simulation updates.
- Change Ascent's default only after compatibility and performance criteria pass.

## First implementation milestones

1. Finish the source inventory and establish an end-to-end Ascent ANARI scene:
   overlapping opaque surfaces, float color/depth, an empty rank, serial reference.
2. Correct the current inline all-gather prototype's hit-validity assumption;
   add genuinely different visible regions, misses, and explicit equal-depth
   cases. It has not yet been built/run and is not a correctness oracle.
3. Exercise actual ANARI frame creation, rendering, mapping, and communicator
   semantics with 1, 2, and 3 ranks, including a split communicator.
4. Extend the scene with a volume crossing opaque surfaces; establish sampling
   and segment contracts before optimizing transport or designing public APIs.

## References

- [ANARI 1.1 specification](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html)
- [SDK PTC source and requirements](https://github.com/KhronosGroup/ANARI-SDK/tree/next_release/src/devices/ptc)
- [Ascent baseline snapshot](https://github.com/Alpine-DAV/ascent/tree/cc9980b410af34998379bedc6a7fa11a4fc08533)

Implementation changes, public API changes, new dependencies, and build behavior
changes remain separate reviewable work. This roadmap does not select a new
dependency or authorize a public API design.
