# Automatic AMR coverage and priority

Add optional UInt32 `viskores.amr.group` and `viskores.amr.level` parameters to
transfer-function volumes. Higher levels automatically exclude fully covered
coarse cells within the same hierarchy for axis-aligned regular/rectilinear
fields. Explicit ghosts claim no coverage. Partial-cell coverage and ambiguous
same-level overlaps reject, with collective failure and recovery in MPI.

Prepare retained native hex geometry before sampling without modifying source
fields. Add Serial and 1/2/3-rank MPI reference-image regressions, three-level
hierarchies, metadata/mask updates, and invalid-input recovery tests.

See [the API contract and qualification](../development/anari-automatic-amr.md).
