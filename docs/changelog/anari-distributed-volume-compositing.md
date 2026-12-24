# Distribute native ANARI MPI volume compositing

Sparse volume intervals are sent to ranks that own contiguous pixel ranges.
Each rank preserves per-pixel depth ordering, premultiplied blending, and
disjoint-interval validation. Rank zero gathers the resolved volume pixels
and blends them over the opaque image. Global opaque depth still clips the
local volume traces.

The irregular mixed-cell regressions compare resolved pixels bit for bit
against the original rank-zero gather at one, two, and three ranks.
