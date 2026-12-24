# Native MPI opaque milestone

This implements the first CPU correctness milestone in the Viskores ANARI
device. No Ascent production code changes or external compositor are involved.
The later [structured-volume milestone](anari-native-mpi-volume.md) extends the
same frame mode to disjoint volume domains and mixed scenes; details below
describe the opaque stage.
`vtkh_batch_10` remains deferred; annotations, lights, and broader Blueprint
field coverage also remain future work.

## Application contract

Build with `Viskores_ENABLE_MPI`, `Viskores_ENABLE_RENDERING`, and
`Viskores_ENABLE_ANARI` enabled. Initialize MPI with at least
`MPI_THREAD_FUNNELED`. Query device property `viskores.mpi` (`ANARI_BOOL`) to
check build support. Set frame parameter `viskores.mpi` (`ANARI_BOOL`) true
on every participating rank. The default communicator is `MPI_COMM_WORLD`.

Optional frame parameter `mpiCommunicator` has type `ANARI_VOID_POINTER` and
points to an `MPI_Comm`. Its value is read when the frame commit is flushed.
Keep the pointer valid through the first render (and any later recommit).
The first render collectively duplicates the communicator; afterward the
application may free its original communicator. The communicator of an
existing MPI frame cannot be changed. Create a new frame to change it.

Call collective renders on the MPI main thread in matching frame order.
Use matching camera, renderer, frame dimensions, channel formats, and MPI
enablement across participating ranks. Worlds contain each rank's local data;
they may be empty. No camera fitting or global bounds reduction occurs.

MPI rendering completes synchronously inside `anariRenderFrame`; ready/wait
and frame mapping retain their usual interface. Only communicator rank zero
maps completed color/depth. Other ranks receive null data, zero dimensions,
and `ANARI_UNKNOWN`. Multiple frames own separate communicator duplicates and
image buffers. Release corresponding MPI frames in matching order on the
main thread before finalizing MPI. Device/frame creation and all standard
property operations have not been made collectively conformant: the device
does **not** advertise `KHR_DATA_PARALLEL_MPI`.

## Compositing and limits

Ranks trace opaque local surfaces into transparent color and Euclidean camera
distance. A host `MPI_Gather` sends six floats per pixel: RGBA, distance, and
projected depth. Rank zero selects the smallest finite nonnegative distance
and copies the entire winning payload. Equal-depth ties choose the lowest
communicator rank. Misses retain infinite distance; the background is applied
once after selection. RGBA8 and sRGB conversion happens after composition.

Local tracing/packing errors, mismatched image dimensions/channel formats,
ID channel requests are agreed collectively before the
image gather. Frame property `viskores.mpi.error` (`ANARI_BOOL`) reports
rejection; fixing the input and recommitting permits another render. Hit
payloads must have finite RGBA and opaque alpha. This is not a general
transparent-surface renderer. Invalid/missing scene objects otherwise follow
the existing Serial device validation/skip behavior.

The implementation uses O(pixels) send storage per rank and
O(ranks * pixels) receive storage on root, plus existing canvas storage.
It is intentionally a correctness implementation. Large-scale compositing,
Tetrahedral volumes now have [native MPI support](anari-native-mpi-tetrahedral-volumes.md).
Convex planar-faced hexahedra also have
[native MPI support](anari-native-mpi-hexahedral-volumes.md).
GPU-aware MPI, overlapping media and other unstructured cell shapes, ID payloads, MPI failure tolerance, and
full standard MPI extension conformance remain future work. Serial CPU is the
validated device; other execution devices and MPI implementations need their
own qualification.

## Regression coverage and reproduction

`UnitTestANARIMPIOpaque.cxx` compares distributed output against an independent
complete-scene Serial render, with color/depth tolerance 1e-5 and explicit
infinite miss depth checks. It covers perspective/orthographic projections,
overlapping transformed triangles, swapped partitions, a third empty rank,
all-empty worlds, rank ties, repeated renders, default/reordered/split
communicators, caller communicator release, multiple frames, RGBA32F/RGBA8/
sRGB, non-root mapping, and collective rejection/recovery for ID channels,
size mismatch, and overlapping volume intervals.

```
cmake --build <mpi-build> --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir <mpi-build> --output-on-failure \
  -R '^UnitTestANARIMPIOpaque(_mpi|_1_ranks|_2_ranks)$'
```

The generated `_mpi` test uses 3 ranks; the other two explicitly use 1 and 2.
Tests save native and Serial color/depth PNGs under
`<mpi-build>/interop/anari/mpi-opaque/n{1,2,3}/`. Depth previews use a fixed
2-to-6 distance range; numerical comparisons use the original float arrays.

Validated locally with Release, Serial, MPICH 5.0.0, and ANARI SDK 0.16.0:
all three MPI tests passed, as did nine MPI-disabled checks covering install
source registration, Ascent-derived fixtures, cameras, depth, image generation,
volume sampling, and instance transforms. No new Ascent comparison was run;
the oracle for this milestone is the same Viskores scene rendered serially.
