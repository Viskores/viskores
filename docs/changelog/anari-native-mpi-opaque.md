# Native opaque MPI rendering in ANARI-Viskores

MPI-enabled builds support opt-in collective opaque rendering through the
`viskores.mpi` frame parameter. Each rank traces its local scene; rank zero
receives the nearest fragment's color and depth, with deterministic rank ties
and a single background application. Empty partitions are supported.

Regression tests compare against complete Serial scenes with 1, 2, and 3 ranks,
save color/depth PNGs, and cover communicator ownership, reordered/split
communicators, multiple frames, packed color formats, and collective error
recovery. See [the MPI contract](../development/anari-native-mpi-opaque.md).
