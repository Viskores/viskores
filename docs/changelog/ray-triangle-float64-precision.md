## Preserve Float64 precision in ray-triangle intersections

Ray-triangle intersection now retains Float64 precision when recomputing edge functions near triangle edges. Previously, narrowing these values to Float32 could turn small nonzero values into zero and reject a valid hit. A regression test covers triangles that share the hit edge.
