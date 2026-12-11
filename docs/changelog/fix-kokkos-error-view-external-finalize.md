## Fix abort at exit when the application finalizes Kokkos

An application that initializes and finalizes Kokkos itself could abort at exit
after using the Kokkos device adapter, because Viskores released a per-thread
Kokkos view after `Kokkos::finalize`. Viskores now leaves that view alone once
Kokkos is no longer initialized.
