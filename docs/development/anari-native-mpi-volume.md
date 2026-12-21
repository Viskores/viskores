# Native MPI structured-volume milestone

The Viskores ANARI device now renders disjoint `structuredRegular` /
`transferFunction1D` domains through the existing `viskores.mpi` frame mode.
This extends the [opaque MPI contract](anari-native-mpi-opaque.md): initialization,
main-thread synchronous rendering, frame communicator ownership, rank-zero
mapping, collective release order, and the vendor extension status are unchanged.
No new dependency or Ascent production implementation is introduced.

## Sampling contract

All ranks trace the same camera rays. Each domain samples at integer multiples
of the agreed spacing from the ray origin. Samples use half-open ray intervals
`[entry, exit)`, and sample positions are recomputed from the integer lattice
index rather than accumulating floating-point position increments. Parallel
rays exactly on a shared face belong to the domain touching its minimum face;
maximum faces are excluded, including external maximum faces. This convention
avoids duplicate full intervals at partition boundaries.

For automatic sampling, ranks reduce the union bounds of all world-space volume
instances and use its diagonal divided by 200. Opaque geometry does not affect
this spacing. Alternatively, set the same positive `viskores.sampleDistance`
on every volume. Mixing automatic and explicit sampling, or distinct explicit
spacings, is rejected collectively in MPI mode. Nonpositive overrides retain
automatic sampling. Nonfinite spacing is invalid. A float lattice requiring
indices at or above 2^24 is rejected rather than risking nontermination.

Transfer-function opacity is retained at unit distance and corrected using the
effective spacing at render time: `alpha_s = 1 - (1-alpha_u)^(spacing/unitDistance)`.
This avoids baking partition-local automatic spacing into the transfer table.
Each sample represents a full step; there is no fractional endpoint quadrature.
Partition invariance does not imply exact physical integration at coarse spacing.

Serial ANARI frames use the same lattice and union-bounds automatic policy, so
an unpartitioned Serial scene provides a comparable reference. Serial volumes
can retain individual explicit spacings. This deliberately changes the previous
entry-relative ANARI sampling policy. In the existing disconnected-interval
regression, the aligned lattice contains six samples instead of seven; the
analytic absorption assertion was updated to the new six-sample count.
Other Viskores structured-volume renderer callers keep their previous policy
unless explicitly enabling the new additive sampling setter.

## Compositing contract

1. Render local opaque geometry and composite the globally nearest opaque hit.
2. Broadcast the winning projected-depth limit to all ranks.
3. Render each local volume independently into transparent color, clipped by
   the global opaque limit. Preserve its entry/exit camera distances, including
   geometric entry depth when opacity is zero.
4. Gather valid pixel-ID/RGBA/entry/exit records. Rank zero orders intervals per ray,
   composites front-to-back, adds opaque color behind them, and applies the
   background once. Empty rank/domain contributions have no records.

An entire rank is never flattened to one volume image before ordering. This
supports multiple, interleaved rank contributions and disconnected intervals.
Positive-length overlapping contributing intervals are rejected collectively
(allowing a small boundary roundoff tolerance). Automatic overlap ownership,
AMR/ghost masking, and physical integration of overlapping media are not supplied.

The gather now uses sparse valid interval records, shared with the
[tetrahedral MPI path](anari-native-mpi-tetrahedral-volumes.md), with root storage
proportional to the total number of contributing pixel intervals.
This is a CPU correctness implementation, with no claim of scalable memory or
communication. Tetrahedral inputs are now supported. ID channels, other
unstructured cell shapes, GPU-aware MPI,
and full `KHR_DATA_PARALLEL_MPI` conformance remain future work.

## Permanent regression tests

`UnitTestANARIMPIVolume.cxx` is registered with the existing MPI test executable.
Three CTests run it with 1, 2, and 3 ranks. Tests exercise:

- A complete structured medium versus three unequal partitions, including
  multiple domains per rank and rank contributions interleaved along the ray.
- Automatic, fine, and coarse shared spacing; perspective and orthographic
  cameras; reversed local enumeration, changed rank ownership, and reverse view.
- Transverse partitions, a ray exactly on a shared face, disconnected intervals,
  an empty rank, all-empty worlds, and reordered split communicators.
- Opaque geometry on another rank clipping a volume, analytic constant-medium
  opacity and center entry depth, transparent volume depth, and opacity updates.
- Collective rejection/recovery for inconsistent or unrepresentable spacing.
  The opaque test also checks rejection of overlapping volume intervals.

Each normal case compares float RGBA against its Serial reference (maximum
absolute error below 5e-5), geometric depth (below 2e-5), and exact finite-hit
masks. Constant-medium opacity and center entry depth have independent analytic
assertions. PNG previews do not replace the float comparisons.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPI(Volume|Opaque)(_mpi|_1_ranks|_2_ranks)$'
```

The generated `_mpi` cases use 3 ranks. Images and numeric metrics are saved to
`<mpi-build>/interop/anari/mpi-volume/n{1,2,3}/`. Depth PNGs share a fixed
2-to-7 distance scale; misses have a dark background.

Validated locally with Release/Serial, MPICH 5.0.0 and ANARI SDK 0.16.0:

| World ranks | Saved comparison cases | Maximum RGBA error | Maximum depth error | Hit-mask differences |
| --- | ---: | ---: | ---: | ---: |
| 1 | 21 | 2.38419e-7 | 0 | 0 |
| 2 | 22 | 2.38419e-7 | 0 | 0 |
| 3 | 22 | 2.38419e-7 | 0 | 0 |

The extra case at larger world sizes comes from the second split communicator.
All 130 saved color/depth PNG pairs match their Serial counterparts exactly.
The main scene's PNGs also match across world rank counts. All six MPI CTests
(three volume and three opaque) pass. Nine MPI-disabled CTest entries pass,
including the Ascent-derived fixtures, camera, depth, render images, volume
sampling, instance transforms, and install-source check with setup/cleanup.

## Ascent differences and deferred work

Ascent remains a source of reference fixtures and comparison images. No new
Ascent execution was performed for this milestone. Its previous local volume
comparison is historical: Viskores now anchors sampling to the camera ray and
uses union bounds for automatic spacing. These changes can alter endpoint sample
counts and therefore color/opacity relative to entry-relative Ascent rendering.
Different transfer tables, spacing, and shading can also contribute. Record and
review such differences before deciding whether to pursue them.

`vtkh_batch_10` / `point_batch_10` remains deferred. Annotations, lights, and
broader Blueprint field coverage remain future work.
