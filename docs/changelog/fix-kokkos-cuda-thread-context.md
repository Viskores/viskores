## Fix abort when a new thread first reads Kokkos CUDA data

With Kokkos on CUDA, a thread other than the one that initialized Kokkos could
abort with an "invalid device context" error the first time it used Viskores,
for example when it read the result of a filter that had run on another thread.
Viskores now binds the CUDA context of Kokkos' device to the thread before it
creates the thread's execution space.
