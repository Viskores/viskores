# Trace CUDA traversal and reduce rectilinear test runtime

The triangle intersection regression records the ray limits, root AABB
decisions, decoded children, and visited leaves from an instrumented run of the
BVH traverser. Its original traversal runs alongside the trace.

The MPI rectilinear regression reuses the image it already checked against the
reference renders as the baseline for its zero-opacity depth check.
