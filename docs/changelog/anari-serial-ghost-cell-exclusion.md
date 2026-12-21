# ANARI Serial ghost-cell exclusion

The `unstructured` spatial field accepts an optional UInt8 `viskores.cellGhost`
array: zero retains a cell, any nonzero value excludes it, and absence retains
all cells. Mask updates rebuild retained native topology and scalar associations.
Ghost-only points do not expand bounds or automatic sampling distance, and
all-masked fields render as valid empty geometry.

Permanent regressions save color/depth comparisons against physically removed
meshes, including mixed cells, duplicates, shared boundaries, transforms, and
mask updates/recovery. Native MPI qualification is documented in a separate milestone. See the [input contract and tests](../development/anari-ghost-cell-exclusion.md).
