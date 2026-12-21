# ANARI uniform structured ghost-cell exclusion

`structuredRegular` now accepts optional UInt8 `viskores.cellGhost` masks in
source-cell X-fastest order: zero retains a cell; nonzero excludes it. Absent
and all-zero masks preserve uniform storage and tracing. Excluded cells use
compact native hex topology, preserving interpolation while removing ghost-only
bounds and contributions in Serial and native MPI rendering.

Uniform ray-aligned tracing now shares half-open lattice endpoint handling with
native-cell tracing. Array3D unmap resets the cached Viskores view so live scalar
updates rebuild correctly. Permanent Serial and 1/2/3-rank MPI tests save paired
color/depth PNGs and check complete Serial/native hex and analytic references.

See [the input contract and regression commands](../development/anari-structured-ghost-volumes.md).
