## Preserve Float64 precision in ray-triangle edge tests

The watertight ray-triangle routine recomputes edge values in Float64 when a
value is zero. It then narrowed the recomputed values to Float32, which could
turn small nonzero values into zero and reject a valid hit on a shared edge.
The fallback now keeps those values in the requested precision, with a
Float64 regression test for two triangles sharing the hit edge.
