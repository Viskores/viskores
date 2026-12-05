## Use host atomics with Kokkos Serial

A Viskores build with Kokkos Serial could select Kokkos atomic operations even
when a Viskores host adapter ran work concurrently. Atomic selection now checks
the enabled Kokkos backends and uses Viskores' host atomic implementation for
Serial-only configurations.
