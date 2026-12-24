# ANARI native MPI ghost-cell exclusion

Native MPI frames accept `viskores.cellGhost` on supported unstructured fields.
Ghost cells and unused points are removed before native tracing. Empty/ghost-only
volumes impose no global bounds or sampling constraints, including ghost-only
ranks and all-ghost scenes. The existing canonical cross-type boundary ownership
and sparse segment compositor are retained.

Permanent 1/2/3-rank tests save color/depth comparisons against unique-cell
Serial references, covering duplicate ghost layers, mask-only migration,
shared boundaries, transforms, empty domains, opaque clipping, and collective
duplicate-owner rejection/recovery. See the
[distributed contract and tests](../development/anari-native-mpi-ghost-cell-exclusion.md).
