# ANARI MPI device: implementation contract

## Status

Patch A adds explicit MPI device creation, communicator ownership, and public
world/frame construction identities. It reuses the existing native MPI rendering
path. It does **not** advertise `ANARI_KHR_DATA_PARALLEL_MPI`.

Patch B implements collective frame/world WAIT property queries and
synchronization at final application device release. Patch C must qualify the
complete standard mode against the existing Serial/native-MPI opaque, volume,
ghost, automatic-AMR, and scalability image oracles before enabling discovery.
This document does not establish ANARI conformance.

The contract targets [ANARI 1.1 section 2.5.1](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html#_mpi).
The installed SDK 0.16 provides the initialized-device and release interfaces;
SDK 0.15 headers also declare initialized-device creation. No dependency upgrade
or new dependency is introduced.

## Device creation and scope

MPI-enabled builds enumerate `default` followed by `mpi`. The default device
retains Serial behavior and the legacy per-frame `viskores.mpi` flag.
MPI-disabled builds neither enumerate nor create `mpi`.

`anariNewDevice(library, "mpi")` collectively duplicates `MPI_COMM_WORLD`.
For a subgroup, use the immutable device initializer instead:

```cpp
MPI_Comm subgroup = /* application-created intracommunicator */;
ANARIParameterValue initializers[] = {
  { "viskores.mpiCommunicator", ANARI_VOID_POINTER, &subgroup },
  { nullptr, ANARI_UNKNOWN, nullptr }
};
ANARIDevice device = anariNewInitializedDevice(library, "mpi", initializers);
```

Only subgroup members create this device. The device duplicates the communicator
before returning; the application can then free its original communicator and
initializer storage. This vendor initializer is reported with
`initializer = true` in device parameter introspection. It cannot be changed
through a later `anariSetParameter` call.

MPI must already be initialized and not finalized. Null communicators and
intercommunicators are rejected. MPI-mode creation does not initialize or finalize
MPI. Library loading and static capability queries defer Viskores initialization;
default-device creation retains its existing initialization behavior.
SINGLE/FUNNELED calls that use MPI run on the MPI main thread;
SERIALIZED/MULTIPLE permit externally synchronized calls from another thread.
With SERIALIZED, applications must serialize all MPI calls across devices and
application code as well. MPI work stays on the API calling thread.

## Frames and ownership

MPI-device frames enable distributed rendering without a vendor flag. Explicit
`viskores.mpi = false` reports an error and rejects the frame collectively;
unsetting the flag restores normal behavior.

The frame `mpiCommunicator` parameter remains `ANARI_VOID_POINTER` pointing to
an `MPI_Comm`, with default `MPI_COMM_WORLD`. The handle is copied when the
parameter is set, so the pointer's storage can immediately expire. The actual
communicator must remain valid until the first render using its committed
value, when the frame creates an owned duplicate. A WAIT property query also
establishes the duplicate before the first render. After that operation returns,
the caller can free its communicator. Repeated operations reuse the duplicate.

Committed replacement and unsetting to the default are supported in the new
mode. A new communicator value is duplicated before retiring the previous
owned communicator, and the frame AMR cache is invalidated. A repeated explicit
set is a new revision even if MPI has recycled the same handle value.
The legacy mode retains its existing no-replacement behavior.

Every frame communicator must be an intracommunicator whose participants are
contained in the device bootstrap group. Membership checks are local and happen
before duplication, so a subgroup device with an incompatible default frame
communicator is rejected without a collective on absent ranks. Subgroup clients
must explicitly set a compatible frame communicator. Each device and frame owns
a distinct MPI context.

Release public child handles and the device before MPI_Finalize. Final
application-device release drains pending local work and internal commit-buffer
references, then synchronizes on the bootstrap communicator before delegating
to Helium's device release. Nonfinal releases and ordinary retain/release calls
remain local. Helium's private device counter is separate from child-object
reference counts; child handles do not grant continued use of a device handle
whose public reference count has reached zero. Pending internally retained
children are cleaned up while the device state is still valid.

Invalid MPI state or a disallowed calling thread rejects final device release
with a status error before decrementing the public reference count. Applications
must perform normal cleanup on a permitted thread before MPI_Finalize.

## Construction identity

Corresponding public `anariNewWorld` and `anariNewFrame` calls receive monotonic
per-type identities within a device. Local array/geometry populations and
internal World helper objects do not consume those identities. Constructors add
no barriers. The existing render agreement also compares frame/world identities.
This is a diagnostic under valid collective participation, not recovery from
missing ranks or arbitrary mismatched API order.

## Remaining requirements and tests

| Requirement | Patch A | Remaining gate |
| --- | --- | --- |
| Explicit opt-in device and bootstrap communicator | Implemented; lifecycle tested in B | C: full mode qualification |
| Standard frame communicator and root ownership | Rendering and pre-render WAIT setup implemented | C: scene references |
| Ordered public world/frame identity | Implemented; operation agreement added in B | C: full mode qualification |
| Frame/world WAIT queries | Implemented in B | C: full mode qualification |
| Global world bounds | Implemented in B | C: full mode qualification |
| Final application device release | Implemented in B | C: full mode qualification |
| Extension discovery | Disabled | C: complete requirement/test checklist |
| Serial and legacy rendering | Regression targets retained | Run selected existing tests after each patch |

World WAIT queries use bootstrap scope; frame WAIT queries use the
frame communicator. This scope assignment is a Viskores design decision: the
specification does not separately define a device bootstrap communicator.
NO_WAIT must not introduce MPI collectives. Frame communicator preparation is
shared by rendering and WAIT queries, including queries before any first render.

`UnitTestANARIMPIDevice` covers no-MPI-initialization discovery and creation
rejection. Its MPI form covers 1/2/3 ranks, independent subgroup creation, two
worlds/frames with unequal local object counts, communicator replacement,
root ownership, initializer lifetime, and rejection/recovery. The lifecycle
variant additionally covers MPI_THREAD_SINGLE and creation before MPI_Init and
after MPI_Finalize. Numerical empty-scene color checks precede any image export;
full nonempty scene/reference image qualification belongs to C.

```sh
cmake --build /private/tmp/viskores-anari-mpi-milestone --target UnitTests_viskores_interop_anari_testing_mpi UnitTests_viskores_interop_anari_testing
ctest --test-dir /private/tmp/viskores-anari-mpi-milestone --output-on-failure -R '^UnitTestANARIMPIDevice(_[123]|Lifecycle)?$'
cmake --build /private/tmp/viskores-anari-depth --target UnitTests_viskores_interop_anari_testing
ctest --test-dir /private/tmp/viskores-anari-depth --output-on-failure -R '^(UnitTestANARIMPIDevice|SourceInInstall)$'
```

## Patch A validation

Release CPU Serial, ANARI SDK 0.16, MPICH 5.0.0:

- Six new MPI-build device checks passed: discovery/device mode, lifecycle,
  framework MPI registration, and explicit 1/2/3-rank registrations.
- Twenty-one existing MPI-build regressions passed: opaque and volume at
  1/2/3 ranks, explicit ghosts, rectilinear volumes at 1/2/3 ranks, explicit and
  automatic AMR in Serial-reference and 1/2/3-rank modes, and cache scalability
  at 1/2/3 ranks.
- Twelve selected MPI-disabled functional tests passed, including device
  rejection/discovery, Ascent fixtures, camera/depth, image rendering, volume
  sampling, tetrahedral/hexahedral volumes, instances, ghosts, rectilinear
  volumes, and automatic AMR.
- SourceInInstall and its setup/cleanup fixtures passed in both builds.
- `git diff --check` passed. The complete project suite was not run.

The initial MPI install fixture lacked eight unrelated library build artifacts;
building those existing targets allowed the install check to pass. No build
configuration or dependency changes were needed to resolve that fixture.

## Patch B property and lifetime semantics

Every frame/world WAIT query first waits for local work and flushes committed
updates. It then agrees the object kind, construction identity, local preparation
status, and whether any rank requests global world bounds. The agreement is
collective even for an unsupported name, wrong type, or insufficient output
storage. Different names/types on participating ranks are supported: all ranks
perform any required bounds reduction, then each rank dispatches its own query.
Invalid output storage returns unavailable without writing it.

World bounds are the union over the device bootstrap communicator, independent
of the most recently rendered frame's communicator. Empty ranks contribute
positive-infinity minima and negative-infinity maxima. An all-empty world returns
that same empty-box representation. NO_WAIT world bounds always return
unavailable without modifying output; this avoids a stale global answer after a
remote update. Other frame/world NO_WAIT queries remain local and do not flush
commits or introduce MPI collectives. WAIT is recognized as a flag bit.

Final application release is synchronized at the overridden API method, before
Helium can delete the device. A completed but unconsumed frame future is drained
safely even after its public frame reference has been released: the current-frame
pointer is cleared before dropping the last internal reference.

`UnitTestANARIMPIExtension_{1,2,3}` exercises pre-render, repeated, and post-rejection
queries; mixed names/types; empty and asymmetric bounds; remote geometry updates;
reversed/split communicators; subgroup-only devices; local NO_WAIT; extra device
references; two live devices; internally retained children; and never-rendered
frames. Synchronization checks use rendezvous messages and bounded MPI polling,
not sleeps. SINGLE runs on the main thread; SERIALIZED and MULTIPLE variants run
API calls on a worker thread. Tests have explicit timeouts. No test deliberately
uses absent participants or mismatched collective object order.

The extension remains unadvertised. These targeted checks are not complete
ANARI conformance or the reference-image qualification required by Patch C.

### Patch B validation

Release CPU Serial, ANARI SDK 0.16, MPICH 5.0.0:

- Seven new test registrations passed: explicit 1/2/3 ranks, the framework's
  MPI registration, and SINGLE/SERIALIZED/MULTIPLE variants. The default
  1/2/3-rank cases request FUNNELED; SERIALIZED/MULTIPLE execute on a worker.
- Seventeen existing MPI-build functional checks passed: Patch A device and
  lifecycle checks, opaque/volume at 1/2/3 ranks, explicit ghosts, automatic AMR
  at two ranks, and cache scalability at 1/2/3 ranks.
- Ten selected MPI-disabled functional checks passed: device discovery,
  Ascent fixtures, camera/depth, rendered images, sampling, tetrahedral and
  hexahedral volumes, instance transforms, and automatic AMR.
- LicenseStatement and SourceInInstall (including setup/cleanup) passed in
  both builds. This totals 42 selected CTest checks including install fixtures.
- clang-format 15.0.7 validation of changed C++ files and `git diff --check`
  passed. The full project suite and GPU execution were not run.

```sh
cmake --build /private/tmp/viskores-anari-mpi-milestone --target UnitTests_viskores_interop_anari_testing_mpi UnitTests_viskores_interop_anari_testing
ctest --test-dir /private/tmp/viskores-anari-mpi-milestone --output-on-failure -R '^UnitTestANARIMPIExtension(_[123]|_single|_serialized|_multiple|_mpi)$'
ctest --test-dir /private/tmp/viskores-anari-mpi-milestone --output-on-failure -R '^(UnitTestANARIMPIDevice(_[123]|_mpi|Lifecycle)?|UnitTestANARIMPI(Opaque|Volume)(_mpi|_[12]_ranks)|UnitTestANARIMPIGhostVolume_mpi|UnitTestANARIAutomaticAMR_2|UnitTestANARIAMRScalability_[123]|SourceInInstall|LicenseStatement)$'
cmake --build /private/tmp/viskores-anari-depth --target UnitTests_viskores_interop_anari_testing
ctest --test-dir /private/tmp/viskores-anari-depth --output-on-failure -R '^(UnitTestANARI(MPIDevice|Camera|Depth|Instances|RenderImages|VolumeSampling|AscentFixtures|TetraVolume|HexVolume)|UnitTestANARIAutomaticAMRSerial|SourceInInstall|LicenseStatement)$'
```

### Patch B structured-volume precision follow-up

The `ubuntu2004_clang6` CI job failed in structured-volume endpoint clamping
with `Viskores_USE_DOUBLE_PRECISION=ON`: FloatDefault coordinate bounds and a
Float32 sample selected ambiguous scalar Min/Max overloads. Sample positions
and the private locator-adapter inputs now use FloatDefault in both point- and
cell-associated sampling. Float32 builds retain their existing types; ray
distances, spacing, and color storage remain Float32.

Keeping the clamped coordinate in FloatDefault also matters at runtime. A
cast-only correction compiled, but Debug Float64 rendering narrowed the upper
bound `0.99999997019767761` back to `1.0`, causing cell lookup to fail and an
invalid point index to be used. Retaining coordinate precision through lookup
removes that assertion without changing reference images or tolerances.

Local verification uses AppleClang 21 and ANARI SDK 0.16. The Float32 build is
Release/Serial. Float64 was built with Debug/static/TBB, matching the failed CI
job's precision, build mode, and device family. Ten selected Debug checks passed;
the mapper test reached its known image mismatch without the invalid-index
assertion. The large Debug rectilinear test exceeded its 300-second limit, so the
full Debug suite was not completed. Full volume regressions use a separate
Release/static/TBB Float64 build. Clang 6 and GPU devices were not available
locally. Repository test timeouts and image baselines are unchanged.

The volume selection used for both configurations is:

```sh
ctest --test-dir <build-dir> --output-on-failure -R '^(UnitTestMapper(Volume|Connectivity)|UnitTestANARI.*Volume|UnitTestANARIVolumeSampling|UnitTestANARIAutomaticAMRSerial|UnitTestANARIStructuredGhostVolume)$'
```

After the precision correction:

- Float32 Release/Serial: 13 of 14 volume checks passed. The sole failure is
  `UnitTestANARIMapperVolume`, the previously documented image mismatch (SSIM
  error `0.236203`). Its output PNG is byte-identical to the pre-fix Float32
  output. No image baseline or tolerance was changed.
- Float64 Release/static/TBB: 13 of 14 volume checks passed, including the
  rectilinear, structured-ghost, and automatic-AMR regressions. The sole failure
  is the same mapper image mismatch, with SSIM error `0.236203`.
- Rebuilt MPI Release/Serial: all 15 selected checks passed, including seven
  Patch B property/lifetime registrations, MPI volume and ghost rendering,
  automatic AMR, and 1/2/3-rank AMR scalability.
- clang-format 15.0.7, `git diff --check`, and LicenseStatement passed.
