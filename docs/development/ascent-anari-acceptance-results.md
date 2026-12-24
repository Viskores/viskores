# First Ascent acceptance batch: 2026-12-17

The Serial acceptance gate remains open. Five selected surface/range/solid/
colormap cases agree numerically; cell-field mapping is unsafe, and 2D shading,
structured volume and mixed scenes have remaining discrepancies. A follow-up
acceptance-hook correction substantially improves the structured-volume case;
the original image tolerance still fails.

## What actually ran

Built a fresh Ascent clone at `cc9980b410af34998379bedc6a7fa11a4fc08533`
against the modified Viskores checkout. The optional
[harness and reproduction instructions](../../viskores/interop/anari/testing/ascent/README.md)
preserve the source patch and renderer hook in this repository. The hook loads
ANARI-Viskores directly and uses existing Viskores ANARI mappers. This is an
acceptance-only route, not the unchanged experimental ANARI branch or an
upstream production adapter. Ascent actions, Blueprint conversion and filters
execute in the real Ascent tests. MPI/GPU are disabled; compiler is AppleClang
21, Release, C++17. Compatible Conduit was built in an isolated prefix.

There are **11 selected cases / 22 paired test invocations**:

- Native: all 11 gtests pass, 34 captured frames.
- ANARI: 6 gtests pass, 2 fail their existing image assertions, 3 are blocked
  before unsafe cell mapping. Eight cases actually render, producing 21 frames.
- The passing point-field multi-view gtest has no independent image assertion:
  our numerical comparison still marks all 11 mixed frames as gaps. Gtest
  success is not sufficient for acceptance.

Captures precede annotations/composition. Metrics compare Float32 linear
premultiplied color and named depth channels. Original Ascent final-image
assertions remain enabled. No golden image was regenerated to manufacture a pass.
The runner exits nonzero for the current failures/blockers; the comparison tool's
`--require-parity` gate also exits nonzero.

## Results

Filters are listed verbatim in `run_acceptance.py` and saved execution metadata.
RGB MAE below is averaged over all pixels/channels on the [0,1] scale.

| Case | Native | ANARI execution/assertions | Raw-buffer result |
| --- | --- | --- | --- |
| VTK-h original two-domain ray tracer | Pass | Pass | RGB MAE 3.04e-8; identical finite-distance masks; projected depth max 1.19e-7; distance max 4.58e-5 |
| Ascent default-runtime braid surface | Pass | Pass | RGB MAE 2.00e-8; masks match; distance difference zero |
| Ascent explicit scalar min/max (-0.5,0.5) | Pass | Pass | RGB MAE 8.62e-9; masks match; distance difference zero |
| Ascent field-free solid surface | Pass | Pass | RGB MAE zero; masks match; distance difference zero |
| Ascent compressed surface colormap | Pass | Pass | RGB MAE 1.30e-6; masks match; distance difference zero |
| VTK-h cell field (derived variant) | Pass | Blocked | Cell-associated scalar indexing unsafe; no ANARI image accepted |
| Ascent radial cell field (derived braid action) | Pass | Blocked | Blueprint element association verified; no ANARI image accepted |
| Ascent 2D camera (4 views) | Pass | Renders, image assertions fail | RGB MAE 0.0700–0.2949; finite-distance masks and projected depth match |
| Ascent compressed hex colormap **volume** | Pass | Passes unchanged image assertion with explicit `viskores.sampleDistance` | Device keeps 200 default; setting per-volume sample distance to global diagonal/100 with VTK-h corrected table gives RGB MAE 0.000964 / 0.028% image diff. Initial hook: RGB MAE 0.02836 / 30.8%; corrected table at device default: 0.00250 / 2.83% |
| VTK-h original 11-view mixed scene | Pass | Blocked | Its surface uses cell_data_Float64; blocked by the same mapper issue |
| VTK-h point-field 11-view mixed variant | Pass | Pass, but gtest has no image oracle | RGB MAE 0.00528–0.03385; finite-distance masks/channels differ substantially; numerical acceptance fails |

`test_render_3d_compressed_color_table` is a pseudocolor **surface** case.
`test_render_3d_compressed_color_table_hex` is the actual structured-volume
action. The distinction is checked in source and by the captured renderer/device
markers (`volume=0/1`).

## Viskores regression coverage

`UnitTestANARIAscentFixtures` recreates the exact two-domain VTK-h fixture:
base size 32, two (33,65,65)-point uniform grids with shared x=32 boundary,
Float64 point magnitude-plus-one and Float64 cell linear fields, native camera
reset and Cool-to-Warm table. Unused vector/ghost fields are omitted explicitly.
Both domains use a shared global scalar range. The source revision, test and
generator paths are in the test source.

The point comparison asserts exact finite-distance hit masks, relative depth
agreement at 1e-4, nonempty visible geometry, and RGBA MAE <1e-5. Observed
RGBA MAE is 2.28e-8 over 116,752 visible pixels. It saves native/ANARI point
color and depth PNGs plus native cell color/depth PNGs. The cell ANARI comparison
is explicitly deferred, not silently treated as passed.

Verification:

- New fixture, camera, depth and permanent color/depth image tests: pass.
- Selected ANARI/Canvas/install batch: 13 passed, 1 skipped (glyph support),
  2 failed (`UnitTestANARIMapperVolume`, `UnitTestANARIScene`, existing image
  baseline comparisons). `SourceInInstall` passes. Baselines are unchanged.
- Native rendering regression batch: all 11 pass.
- `UnitTestANARISamplerImage2D` was not rerun in this batch; its separately
  established mismatch remains open. This is not a clean full-suite result.

The current new tests did not modify production tracing code. Existing local
camera/depth/material changes are part of the tested implementation.

## Findings and next fixes

### Regression note: `vtkh_batch_point` view 10

**Deferred follow-up:** revisit `vtkh_batch_10` / `point_batch_10` after the
current acceptance milestone. Do not investigate it further in this batch.
The VTK-h reference example may itself be wrong, and these captures do not
establish which image is correct. The images differ: the native image contains a
vertical surface face along the left side of the volume that is absent in the
ANARI image (RGB MAE 0.03385; finite-distance masks differ at 16 pixels). View
10 is the final azimuth in the 11-view test. The acceptance hook renders volume
and surface separately, so it may introduce an ordering difference of its own.
When this item is selected, reassess the source fixture and both render paths
before treating the native image as the oracle.

1. **P0: preserve cell association in ANARIMapperTriangles.** Fixed in this
   branch by reading the extracted parent-cell ID and replicating its scalar
   onto the extracted triangle vertices. Viskores fixture test and both Ascent
   cell-field cases pass (RGB MAE 1.92e-7 and 3.52e-6). The original 11-view
   batch executes again; its mixed-scene image differences remain provisional.
2. **2D shading difference (accepted for this milestone).** The four actual
   camera views have matching masks and projected depth. Device triangle
   rendering hardcodes shading on; native legacy 2D disables it. ANARI colors
   are approximately a per-pixel scalar multiple of native colors (chromatic
   residual MAE <2.6e-6), consistent with a lighting difference. The user
   considers this visual difference acceptable for now; preserve the measurements
   and do not block the next milestone on matching 2D brightness.
   Legacy native 2D camera-distance buffers refer to a different camera position
   from the physical orthographic ANARI camera; their Euclidean values are not
   an interchangeable contract. Projected values agree even though these native
   legacy 2D values are outside the usual [0,1] interval.
3. **Structured volume sampling/opacity parity.** The hook passes VTK-h's
   `m_corrected_color_table` into the ANARI mapper. Matching the sample interval
   to VTK-h's default 100 samples per global diagonal reduces RGB MAE to
   0.000964 and image difference to 0.028%; the unchanged Ascent image assertion
   passes (0.1% threshold). With 200 samples and the same corrected table, MAE
   was 0.00250 / 2.83%, and with 200 samples plus the original table it was
   0.02836 / 30.8%. Added device-specific `viskores.sampleDistance` on
   `transferFunction1D`; unset volumes retain the 200-sample default. The Ascent
   hook sets global diagonal/100 for both sample distance and unitDistance. This
   namespaced parameter is a Viskores extension because ANARI standardizes
   `unitDistance` but leaves sample placement to the renderer. Next test
   multi-domain and nonuniform transfer functions. This scene's hit/depth
   channels agree.
4. **Mixed-scene visibility and multi-volume composition.** The safe point
   variant proves all 11 views execute. The hook renders volume and opaque
   surfaces separately and does not constrain volume integration to opaque hit
   depths. It cannot yet establish correct joint rendering/ordering. Native
   composited volume distance masks also differ from ANARI volume-entry masks;
   their finite-distance XOR is recorded, not mislabeled as a surface hit-mask
   failure. A diagnostic run removed the hook's surface-vs-volume-entry depth
   cutoff; the disputed view did not improve (point variant RGB MAE 0.03385 to
   0.03408), so that cutoff alone does not explain the missing wall. The test
   example/reference may itself be flawed, as the user noted. This discrepancy
   is deferred follow-up; review the VTK-h example and create a trusted analytic
   scene if/when this item is selected.
   `UnitTestANARIDepth` now adds analytic color checks for an opaque plane in
   front of, inside, and behind a uniform volume; the front plane must fully
   cover the volume and changing the plane depth through the volume changes the
   center composite. This verifies the device's local mixed-scene path. It does
   not establish Ascent's separate-renderer ordering or validate `batch_10` as
   a reference.
5. **Production integration and CI remain open.** Keep the fixture test in
   Viskores and actual Blueprint/action cases in Ascent. Promote the acceptance
   hook into the agreed adapter only after these contracts pass, wire a pinned
   cross-repository CI gate, then exercise MPI ranks, empty partitions and split
   communicators. This patch does not change public APIs or CI defaults.

## Evidence locations

Direct Viskores [sample-distance and multiple-domain tests](anari-volume-sampling-tests.md)
verify the new parameter separately from the Ascent harness. The former colored
two-segment diagnostic found RGB enumeration error 0.0308206. Per-pixel depth
sorting now reduces that error to zero and the diagnostic is an asserted
regression, including group/instance permutations and camera variants. The
VTK-h batch example remains deferred and was not rerun for this fix.

- [Saved numerical metrics](../../viskores/interop/anari/testing/ascent/acceptance-metrics.json)
  and [execution/source manifest](../../viskores/interop/anari/testing/ascent/acceptance-run.json).
- Local raw captures, inputs/actions, gtest commands and logs:
  `/private/tmp/ascent-anari-acceptance/acceptance-safe`.
- Viskores logs: `/private/tmp/ascent-anari-acceptance/viskores-acceptance-ctest.log`
  and `/private/tmp/ascent-anari-acceptance/native-rendering-ctest.log`.
- Local comparison sheets: the chat's `ascent-acceptance` visualization directory.
  Native / ANARI / absolute RGB difference x5 are shown side by side; depth
  sheets use one scale per pair. Raw temporary data can be regenerated with the
  checked-in harness; the numerical summary and source patch are permanent.
