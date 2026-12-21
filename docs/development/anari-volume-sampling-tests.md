# Viskores ANARI volume sampling regressions

Update: [native MPI structured-volume sampling](anari-native-mpi-volume.md)
now aligns ANARI samples to the ray origin and computes automatic spacing
from the union bounds of the world's volumes. Historical measurements below
precede that policy change unless explicitly updated.

`UnitTestANARIVolumeSampling` tests the Viskores ANARI device directly through
the public ANARI frame API. It runs in the existing interop CTest target, requires
no Ascent dependency, and uses float color/depth comparisons rather than PNG
baselines. This batch was built and run with Release/Serial; MPI, CUDA, Kokkos,
OpenMP and TBB are disabled in this build.

Verification: all 8 selected CTest entries pass (five ANARI regressions plus
`SourceInInstall` and its setup/cleanup fixtures). The selected regressions are
VolumeSampling, AscentFixtures, Camera, Depth and RenderImages. Formatting and
`git diff --check` also pass. This is a targeted run, not a claim that the
previously reported legacy image-baseline failures have been resolved.

## Passing assertions

- For a 2x2x1 constant medium, unset sample distance produces the same image
  as explicitly requesting its bounds diagonal/200 (0.015).
- Explicit intervals 0.3 and 0.25 produce independently calculated absorption
  and premultiplied color. Four full samples at 0.3 integrate 1.2 units, yielding
  alpha `1 - 0.8^1.2`; four at 0.25 integrate one unit, yielding alpha 0.2.
  The coarse case intentionally observes the current full-step endpoint rule;
  it does not claim exact physical integration at arbitrary coarse intervals.
- Updating the interval on the same volume/frame changes its color but preserves
  geometric entry depths, including misses. Unsetting the parameter restores
  the original default image. Zero and negative values also restore the default.
- Two unequal-width x partitions reproduce their single-domain reference with
  a common explicit interval, at both 0.3 and 0.125. Each domain has a different
  local diagonal, so the comparison detects accidental fallback to local spacing.
  The shared boundary avoids pixel centers and no ray has duplicate ownership.
- The partition test checks both constant red absorption and a z-varying scalar
  with three distinct transfer colors and nonuniform opacities. Reversing domain
  enumeration preserves the reference image, its hit mask, and entry depth.
- Two disconnected same-color intervals on each ray reproduce the analytic
  product of their transmittances, independent of enumeration. With interval
  0.25, the aligned lattice contains six full samples, yielding alpha
  `1 - 0.8^1.5`.

The sampling/partition assertions above use axis-aligned orthographic rays.
The ordering assertions below also cover perspective, reverse and oblique
views. Along-ray partition invariance, shared-face ownership and MPI segment
exchange are now covered by `UnitTestANARIMPIVolume`. Physical integration of
overlapping media and application-specific ghost ownership remain unresolved.

## Volume ordering fix and regressions

The former diagnostic is now an asserted regression: the rear interval is blue
and both enumerations must match analytic front-over-back composition.

| Measurement | Before fix | After fix |
| --- | ---: | ---: |
| Front-first versus back-first enumeration, max RGB difference | 0.0308206 | 0 |
| Front-first versus analytic composition, max RGB error | 0.0308206 | 0 |
| Back-first versus analytic composition, max RGB error | 0 | 0 |

Alpha and geometric entry depth remain order-independent. The test retains
`interop/anari/volume-sampling-review.json` for comparison with previous runs;
all three RGB measurements are now zero and `requires_review` is false.

`frame/Frame.cpp` now renders each volume into transparent temporary color and
entry-depth buffers, preserving the opaque surface depth limit. Viskores
worklets collect contributions and `cont::Algorithm::Sort` orders them by
pixel and entry distance before front-to-back composition. Equal-depth entries
use lexicographic premultiplied RGBA as a canonical tie-break; they do not depend
on addresses, optional IDs, or object enumeration. Empty/single-volume frames
retain their existing path. The final background is applied once.

Additional assertions cover reversed group/instance enumeration, all six
permutations of three colored disjoint volumes in six camera views (perspective
and orthographic, from both z directions and oblique), and coincident-entry
ties. Each multi-volume result is compared against independent CPU composition
of isolated-volume renders sorted per pixel. `UnitTestANARIDepth` also reverses
two volumes clipped by an opaque surface in full/cropped camera views.

The temporary fragment array stores one record per pixel per volume, in addition
to one reusable scratch canvas. This correctness implementation trades memory
and sorting work for per-pixel ordering and keeps the algorithm on Viskores
device arrays. Validation here is Serial; GPU/MPI qualification and sparse
fragment storage remain later work. Physically overlapping media require joint
integration/ownership semantics; a deterministic whole-volume tie-break does
not supply that integration.

In the pinned Ascent source, `vtkh::VolumeRenderer::RenderMultipleDomainsPerRank`
collects volume partials and calls `apcomp::PartialCompositor`, whose
`composite_partials` sorts the partials before combining them. This is a source
comparison with Ascent `cc9980b410af34998379bedc6a7fa11a4fc08533`; no new Ascent
image runs were needed for this direct-device regression batch.

The colored-domain ordering defect is fixed in the Viskores device.
`vtkh_batch_10` / `point_batch_10` remains deferred and was not rerun or investigated here.
Lighting, annotations and broader Blueprint field coverage also remain deferred.

## Reproduction

```sh
cmake --build /private/tmp/viskores-anari-depth \
  --target UnitTests_viskores_interop_anari_testing --parallel 8
ctest --test-dir /private/tmp/viskores-anari-depth \
  --output-on-failure -R '^UnitTestANARIVolumeSampling$'
```

The existing Ascent comparison for the selected structured volume remains the
previously recorded result: `viskores.sampleDistance` set to global diagonal/100
with its corrected transfer table gives RGB MAE 0.000964 and passes the original
Ascent image assertion. That comparison predates the shared ray lattice and
union-bounds default. It has not been rerun for the MPI volume milestone.
