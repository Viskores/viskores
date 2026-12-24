# Explicit ANARI MPI device bootstrap

MPI-enabled ANARI builds now expose an explicit `mpi` device subtype, with an
immutable `viskores.mpiCommunicator` initializer for subgroup creation. The
device and its frames own communicator duplicates. MPI-device frames do not
require the legacy `viskores.mpi` enablement flag and support committed frame
communicator replacement. Public world/frame identities are independent of
rank-local object counts. Default/legacy device selection is retained.

This is the bootstrap and identity milestone, not complete
`ANARI_KHR_DATA_PARALLEL_MPI` support. The extension remains unadvertised pending
collective property/lifetime behavior and full image qualification. See
`docs/development/anari-mpi-extension.md` for ownership and lifetime rules.
