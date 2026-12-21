# Automatic AMR coverage and refinement priority

ANARI-Viskores supports the approved optional UInt32 parameters
`viskores.amr.group` and `viskores.amr.level` on `transferFunction1D` volumes.
Both parameters must be present together. An absent pair retains ordinary
volume behavior. Group zero and level zero are valid values.

Volumes with the same group ID form one hierarchy across the frame's MPI
communicator. Higher declared levels take priority. Levels are supplied by the
client; they are not inferred from spacing, rank, object ID, or insertion order.
Different groups do not suppress each other. Their mutual compositing retains
the existing ordinary-volume behavior, including MPI rejection of overlapping
contributing media from independent groups.

```cpp
anari_cpp::setParameter(device, volume, "viskores.amr.group", uint32_t(42));
anari_cpp::setParameter(device, volume, "viskores.amr.level", uint32_t(level));
anari_cpp::commitParameters(device, volume);
```

## Coverage contract

The supported inputs are `structuredRegular` and
`viskores.structuredRectilinear` fields whose retained cells are nondegenerate,
axis-aligned boxes in world coordinates. Axis permutations, axis-aligned scales,
and translations are supported. An oblique transform or an unstructured field
with AMR metadata rejects the frame. This is a targeted block-AMR contract,
not validation of every possible AMR hierarchy.

The renderer builds bounds for retained source cells after explicit
`viskores.cellGhost` exclusion. For each cell, it subtracts the union of all
higher-level retained cells in the same group. Full coverage excludes that
coarse cell automatically. No intersection retains it. Partial coverage rejects
the frame. Positive-volume same-level overlap also rejects, including duplicate
owners across ranks; touching faces and edges are allowed.

Coverage uses the union of finer cells, not a fine block's enclosing bounds.
Ghost-only fine cells claim no space. A fully ghosted fine patch therefore
allows the parent cells to contribute again. A hole that leaves only part of a
coarse cell covered rejects rather than selecting a cell by its center. Inputs
must share consistent physical boundaries: bounds are compared without fuzzy
snapping, so small coordinate gaps remain gaps.

## Rendering and MPI implementation

Coverage is prepared before integration. Each volume receives a cached dataset
containing only its visible native hexahedra, used coordinates, and associated
point or cell scalars. Native interpolation is retained. Source fields and their
explicit masks are not modified. Unchanged frames reuse coverage and prepared
geometry; scalar-only updates refresh values through retained source IDs. Mask,
coordinate, transform, group, and level changes invalidate coverage collectively.
Shared fields and instanced volumes have separate prepared data.

Active sampling bounds and MPI sampling constraints use these prepared datasets.
Fully covered volumes do not impose bounds or sample-spacing constraints. The
existing shared sampling lattice, unit-distance opacity correction, world-space
boundary ownership, opaque clipping, entry depth, and segment compositor apply.

MPI ranks exchange retained cell bounds plus UInt32 group/level values, encoded
exactly in double-precision payloads. Count and allocation checks precede data
exchange. Preparation failures are agreed collectively before subsequent MPI
operations. Rejected frames report `viskores.mpi.error` and clear stale color
and depth through the existing error path. Malformed parameter pairs also make
the volume's local `valid` property false. Other geometric/coverage errors are
detected during frame preparation.

Coverage preparation now certifies dense Cartesian retained blocks as single
boxes, retaining cell descriptors for sparse blocks with holes. MPI all-gathers
block headers, then exchanges only same-group, relevant-level, overlapping
coverage records with Alltoallv. A double-precision spatial index prunes coverage
candidates before exact box subtraction. See [AMR scalability](anari-amr-scalability.md)
for cache invalidation, instrumentation, measured results, and remaining limits.
Ordinary volumes bypass cell preparation; MPI frames still agree whether any
rank uses AMR.

## Permanent regression tests

`UnitTestANARIAutomaticAMRSerial` runs in the build with MPI disabled. It checks
24 regular/rectilinear, point/cell, perspective/orthographic, automatic/explicit
sampling, two/three-level scenes against independently assembled visible-cell
native hex references. It also checks same-level rejection and recovery on
the same frame. Uniform fields retain their existing point-centered scalar API.

`UnitTestANARIAutomaticAMR_serial`, `_1`, `_2`, and `_3` reuse the MPI test
harness. The first uses an ordinary Serial frame with MPI compositing disabled;
the remaining tests enable native MPI at 1, 2, and 3 ranks. Each checks 72 core
scenes, including two/three levels, ghost-only fine fallback, object/rank
permutations, coplanar ownership, transformed hierarchies, and ghost-only roots.
Orthographic cell-color cases include closed-form interval color checks.

Additional persistent-frame checks cover level and group updates, reversed
priority, all-ghost hierarchies, fine-mask fallback/recovery, coordinate updates,
same-level duplicates, partial coverage, malformed/missing parameters,
unsupported fields, independent groups, and cleared depth after rejection.
Eleven successful update scenes per run save paired images as well.

```
cmake --build <serial-build> --target UnitTests_viskores_interop_anari_testing
ctest --test-dir <serial-build> --output-on-failure \
  -R '^UnitTestANARIAutomaticAMRSerial$'
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIAutomaticAMR_(serial|[123])$'
```

Serial outputs use `interop/anari/{rectilinear-volume,structured-ghost}/auto-amr-*`.
MPI-build outputs use `interop/anari/mpi-rectilinear/n{1,2,3}/auto-amr-*`.

## Qualification and remaining scope

Release/Serial builds use ANARI SDK 0.16 and MPICH 5.0.0 for MPI. Twenty selected
checks pass in the build with MPI disabled, including SourceInInstall and
connectivity tracing. Twenty-three checks pass in the MPI build, covering the
new automatic cases, previous explicit AMR, opaque, uniform, hex, mixed-cell,
and ghost regressions. The 24 core
comparisons in the build with MPI disabled match exactly in float RGBA and
depth. The 288 MPI-harness core comparisons have maximum RGBA difference
5.96046e-8, zero depth difference, and identical finite-depth masks. The 44
successful persistent update comparisons also pass the float tolerances.
The 356 saved scene comparisons produce 1,424 PNG files. Every actual color/depth
PNG matches its paired reference.

Partial-cell cutting, automatic AMR on unstructured or oblique blocks, general
overlapping-medium integration, GPU qualification, and large-rank transport qualification remain
future work. No full ANARI AMR extension conformance is advertised. Ascent
remains reference-only; `vtkh_batch_10` / `point_batch_10`, annotations, lights,
and broader Blueprint encodings remain deferred.
