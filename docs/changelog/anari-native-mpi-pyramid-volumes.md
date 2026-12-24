# ANARI native MPI pyramid volumes

The opt-in `viskores.mpi` frame mode accepts validated convex planar-base
pyramids using native five-node interpolation, apex-safe inversion, owned face
intervals, and the existing sparse compositor. Permanent 1/2/3-rank tests save
Serial/MPI color/depth comparisons and check independent boundary/sampling
oracles, including shared apexes, edges, bases, interleaved rank ownership,
transforms, updates, and magnified near-apex fields.

A shared Serial/MPI fix handles the established lattice's rounded-back first
sample on/beyond the apex plane. It retains the continuous apex value only for
that entering-sample case; valid positive-base-fraction near-tip samples keep
native interpolation. No public C++ APIs or dependencies change. See
[the MPI pyramid contract and results](../development/anari-native-mpi-pyramid-volumes.md).
