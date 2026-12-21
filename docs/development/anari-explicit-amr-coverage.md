# Explicit two-level AMR coverage regression

The permanent `UnitTestANARIAMRCoverage_serial`, `_1`, `_2`, and `_3` CTests
exercise a coarse rectilinear grid with a 2:1 refined central patch. The source
contains 27 coarse cells. Its central cell is excluded with
`viskores.cellGhost`; eight fine cells replace it. Both levels use existing
ANARI spatial fields and transfer-function volumes.

The reference independently assembles one unstructured native-hex mesh with
26 visible coarse cells and eight fine cells. The covered coarse cell is
physically absent from that reference. Coarse cell scalars are blue and fine
cell scalars red, making accidental coarse contributions observable. Vertex
scalars exercise native interpolation across the hanging interfaces.

Each run checks 24 scenes: vertex/cell scalars, perspective/orthographic cameras,
automatic/explicit sample spacing, and three ownership/view cases. Cases cover
cyclic rank ownership, separated levels with reversed object order, a ghost-only
root at three ranks, and a ray coplanar with the coarse/fine interface.
Orthographic cell-color cases also check the center ray against closed-form
blue/red/blue interval compositing; the coplanar ray must select the blue coarse
side. Comparisons check float RGBA, depth, and exact finite-depth masks, and save
paired color/depth PNGs and float metrics.

Qualification: all four tests pass in the Release/Serial build with MPICH 5.0.0
and ANARI SDK 0.16. The 96 scene comparisons have maximum float RGBA difference
5.96046e-8, zero depth difference, and identical finite-depth masks. All 384
saved color/depth PNGs match their paired reference. Closed-form center-ray
color checks also pass. The test run took 28.91 seconds on the local CPU.

All four tests reuse the MPI rectilinear test driver. The Serial case launches
one process to initialize that harness but renders an ordinary Serial ANARI
frame with native MPI disabled. The other cases enable the native MPI frame
with 1, 2, and 3 ranks. No public parameters or renderer implementation changes
are needed for this explicit coverage case.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure -R '^UnitTestANARIAMRCoverage_'
```

Outputs are under `<mpi-build>/interop/anari/mpi-rectilinear/n{1,2,3}/amr-*`.
The Serial and one-rank MPI outputs have distinct names in `n1`.

This qualifies explicit masks for the covered two-level CPU/Serial-backend
scenes. [Automatic regular/rectilinear refinement priority](anari-automatic-amr.md) now
has two/three-level Serial and MPI qualification. Partial-cell coverage, broader
block types, general overlapping-medium integration, GPU execution, and scalability
remain future milestones. Ascent
remains reference-only. `vtkh_batch_10` / `point_batch_10`, annotations, lights,
and broader Blueprint field encodings remain deferred.
