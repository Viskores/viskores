# Uniform structured ghost-cell exclusion

The ANARI-Viskores `structuredRegular` field accepts the approved optional
`viskores.cellGhost` parameter in Serial and native MPI frames. This extends
the existing point-centered `data` Array3D; it does not introduce cell-centered
uniform scalar data or an AMR object.

## Input and tracing contract

The mask is an UInt8 Array1D with `(nx-1)*(ny-1)*(nz-1)` entries, flattened
X-fastest in source-cell order. Zero retains a cell; any nonzero value excludes
it. Source dimensions have at least two vertices on each axis and must fit
Viskores Id products. Incorrect mask type/length makes the field invalid and
clears its previous dataset. Masked fields require finite origin and finite
positive spacing. Array3D scalar conversion retains the existing uniform-field
behavior; this patch does not change normalized-integer scalar semantics.

Absent and all-zero masks retain implicit uniform coordinates/topology and the
uniform volume tracer. Any excluded cell selects retained native hexahedra,
with only the used corners and point scalars copied into the dataset. Ghost-only
layers therefore cannot expand active bounds or automatic sample spacing.
Arbitrary holes produce disconnected intervals; an all-ghost field is a valid
empty contribution. Native trilinear interpolation is preserved.

The native MPI interval exchange/compositor is unchanged. The existing shared
sampling lattice, opacity correction, global opaque clipping, and geometric
entry depth apply. Explicit masks establish ownership; duplicate retained
owners still reject collectively. Mask-only migration, ghost-only roots/ranks,
multiple local domains, and scalar/coordinate updates reuse persistent frames.
Clients must supply consistent physical shared coordinates on neighboring ranks.

## Sampling and array-update corrections

Cross-path comparisons exposed a perspective endpoint discrepancy: the uniform
tracer could take one extra sample at a geometric exit close to a lattice plane.
The uniform and connectivity tracers now share the existing lattice-index
canonicalization and use half-open index ranges. Accepted near-boundary uniform
samples are clamped to grid bounds for evaluation. Legacy sampling with ray
alignment disabled retains its previous stepping behavior. A closed-form test
checks a ray whose exit is lattice index 63 and entry is 44: exactly 19 samples.

The scalar map/unmap regression also exposed `Array3D` cache invalidation:
releasing resources left a typed cached handle considered valid. Unmapping now
resets the cached UnknownArrayHandle, matching `Array1D`, so the next finalize
rebuilds its view. Both Serial and MPI tests exercise replacement and subsequent
unmap of a live scalar Array3D.

## Permanent regressions and images

The named structured-ghost CTests reuse the existing rectilinear test drivers'
reference, analytic, and PNG helpers through a private `--structured-ghosts`
test flag. Normal rectilinear test runs remain separate. Comparisons use original
Float32 channels and exact finite-depth masks; PNG previews are also saved.

Serial coverage includes absent/all-zero masks, holes, exterior layers, all-ghost
worlds, both camera projections, automatic/explicit sampling, transformed plots,
opaque clipping, near/far clipping, mask-only updates, fast-path restoration,
mask removal, scalar replacement/unmap, invalid masks/recovery, schema queries,
analytic images, and the perspective endpoint sample count. Native hex fields
assembled independently from the retained fixture cells serve as references.

MPI tests run at 1, 2, and 3 ranks. They include X/Y/Z partitions without masks,
one/two-cell halos, cyclic ownership, internal holes, shared-face/edge rays,
transforms, empty domains, ghost-only ranks/root, multiple local domains,
mask-only redistribution, scalar/coordinate updates, duplicate-owner rejection,
sampling mismatch/recovery, and reversed communicators. Each saved MPI scene
compares against both complete Serial uniform and native hex references.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^UnitTestANARIStructuredGhostVolume$'
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPIStructuredGhostVolume_[123]_ranks$'
```

Color/depth PNGs and metrics are written under
`<serial-build>/interop/anari/structured-ghost/` and
`<mpi-build>/interop/anari/mpi-structured-ghost/n{1,2,3}/`.

## Qualification results

Release builds use the Serial device, MPICH 5.0.0, and ANARI SDK 0.16.
All 33 native MPI regression entries and 19 selected Serial entries pass,
including the existing rectilinear, mixed-cell, ghost, and connectivity tests.

| Batch | Saved scene comparisons | Color/depth PNGs |
| --- | --- | --- |
| Serial | 35 | 140 |
| MPI, 1 rank | 46 | 184 |
| MPI, 2 ranks | 47 | 188 |
| MPI, 3 ranks | 47 | 188 |

All 140 MPI scenes agree with both complete Serial uniform and independently
assembled native hex references. Maximum absolute RGBA difference is 1.49012e-7;
maximum depth difference is 4.76837e-7. Finite-depth masks agree exactly. Serial
versus native hex maximum errors are 1.30013e-5 in RGBA and 4.76837e-7 in depth,
within the 3e-5 regression tolerance. All 700 PNGs match their paired reference.
Float comparisons remain the primary correctness checks.

Independent orthographic image oracles check 69,120 Serial rays and 48,384 rays
per MPI rank-count run (214,272 total). Maximum analytic errors are 6.23106e-7
in RGBA and 2.68245e-7 in depth. The explicit 19-sample perspective exit test,
shared-boundary comparisons, and persistent array/mask-update checks also pass.

## Scope and follow-up

This is CPU/Serial-backend qualification. GPU execution, scalable exchange,
general coarse/fine AMR priority, and full extension conformance remain separate.
The [explicit two-level AMR milestone](anari-explicit-amr-coverage.md) now checks
masked covered coarse cells against a visible-cell reference in Serial and MPI.
[Automatic AMR coverage and priority](anari-automatic-amr.md) now support aligned
regular/rectilinear blocks. Partial-cell coverage and broader block types remain
future work.

Ascent remains a reference source; no Ascent production changes or new Ascent
render run are included. Sampling, transfer lookup, and shading can explain
reference differences and should be recorded for later review. `vtkh_batch_10` /
`point_batch_10`, annotations, lights, and broader Blueprint encodings stay deferred.
