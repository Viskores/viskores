# Ascent reference tests for Viskores ANARI

## Current evidence

`UnitTestANARIAscentFixtures` ports the selected two-domain VTK-h fixture and
compares Viskores native/ANARI point and cell fields. It runs without Ascent
dependencies. A separate optional harness runs pinned Ascent tests as references
and compares their output with ANARI-Viskores. This harness is diagnostic;
production integration in Ascent is outside this work. See [results and tracked
differences](ascent-anari-acceptance-results.md).

The [source audit](ascent-rendering-source-audit.md#reference-tests-read) names
reference tests inspected at Ascent revision
cc9980b410af34998379bedc6a7fa11a4fc08533. The older local checkout at
/Users/dpn/proj/ascent.OLD/ascent is at a different revision and is not evidence
that those reference tests ran. The acceptance batch uses a fresh pinned clone
at `/private/tmp/ascent-anari-acceptance/ascent`, independently of older installs.

## Reference and implementation checks

1. **Backend regressions in Viskores.** Retain the numerical camera/depth and
   material oracles. For each selected Ascent fixture, reproduce or export its
   minimal geometry, fields, associations, camera, and expected values using
   existing Viskores test/data facilities. Record the Ascent source revision,
   exact source/test name, and any differences. Merely testing a similar scene
   must not be labeled an Ascent test port. Keep Ascent/Conduit dependencies out
   of Viskores unit tests.
2. **Ascent reference runs.** Run selected Ascent cases with the native
   renderer, then render equivalent scenes through the Viskores ANARI device.
   Verify that the device was loaded. Record differences and plausible causes
   for user review; implement fixes in Viskores. Production Ascent integration
   is not a deliverable here.

## First acceptance batch, before native MPI work

| Requirement | Ascent reference / required action | Viskores coverage today | Remaining acceptance work |
| --- | --- | --- | --- |
| Local opaque surface | vtkh_raytracer.vtkh_serial_render and Ascent default-runtime pseudocolor | Exact fixture port passes color/hit/depth checks | Paired reference comparison passes; future Viskores CI may run the fixture regression |
| Point/cell material colors | Existing point fixture; added VTK-h cell and Blueprint radial cell variants; field-free solid action | 13 direct material cases; fixture cell and point color/depth | Solid/point/cell scalar cases pass. RGB/RGBA Blueprint field coverage is deferred future work and does not block this batch |
| Scalar pseudocolor and explicit ranges | test_render_3d_render_ascent_min_max; compressed surface colormap | Two-domain fixture uses shared global range | Selected range/colormap cases pass raw comparison and original assertions; discrete/NaN/alpha edge cases remain |
| Orthographic/2D camera | test_render_2d_cam (4 views); multi_topo_extents remains unrun | Analytic camera/depth regressions pass | Real 2D hit masks/projected depth match; user accepts the recorded shading brightness difference; tiled/multi-topology follow-up remains |
| Multiple views | vtkh_serial_batch and point-field diagnostic variant | Repeated direct ANARI renders | Original 11-view batch executes after cell fix; color/depth differences remain provisional because the VTK-h example may be wrong |
| Structured volume | test_render_3d_compressed_color_table_hex (actual volume action) | Orthographic Tangle and volume-entry oracle | Ascent volume image assertion passes with VTK-h corrected table and `viskores.sampleDistance`; multi-domain/nonuniform transfer functions and mixed-scene order remain |

Do not substitute the audit's unstructured-volume reference test for structured
volume coverage. It is a later device feature, and its name alone does not
establish which backend/rank configuration executed.

Annotations, lights, and broader Blueprint field encodings (including direct
RGB/RGBA arrays) are tracked future work. They are outside the current first
acceptance batch and are not blockers for its selected scalar/camera/volume
cases.

## Execution and recorded evidence

- Pin Ascent, adapter branch/commit, Viskores, and ANARI SDK revisions. Rebuild
  dependent binaries together after the camera struct layout change.
- List the actual CTest names and gtest filters for that checkout rather than
  assuming names match an older build. Record device/backend selection.
- Save Ascent input/actions, reference and ANARI images, raw float color/depth,
  differences, device, build configuration, and exact commands.
- Compare geometry/camera/miss validity and depth numerically. Establish image
  tolerances with matching colormap, range, shading, background, and annotations;
  record unsupported presentation features explicitly. File existence alone is
  insufficient. Do not generate a baseline and count it as an independent oracle.
- Add a cross-repository CI/integration job using compatible pinned builds.
  Keep backend tests in Viskores and end-to-end tests in Ascent; report both
  results in the compatibility matrix. CI wiring is a separately reviewed
  follow-up, not a new dependency or completed part of this patch.

## Later MPI acceptance gate

Run the selected Ascent parallel surface fixtures through ANARI-Viskores at
1, 2, and 3 ranks, including an empty rank, all-empty input, rank permutations,
and a split communicator. Reference sources include
vtkh/t_vtk-h_raytracer_par.cpp: vtkh_raytracer.vtkh_parallel_render and the
Ascent MPI rendering actions. Require partition-invariant color/depth and
deterministic ties. Follow with volume/mixed-scene tests after segment
compositing is implemented. A standalone Viskores compositor test is necessary
but does not replace this Ascent gate.
