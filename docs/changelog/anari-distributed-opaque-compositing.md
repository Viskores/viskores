# Distribute native ANARI MPI opaque compositing

Native ANARI MPI sends opaque hits to ranks that own contiguous pixel ranges.
Each rank selects the nearest hit for its range, preserving communicator-rank
tie breaking. Rank zero collects only the resolved image. The MPI test suite
compares the resolved color and depth buffers with the original gather.
