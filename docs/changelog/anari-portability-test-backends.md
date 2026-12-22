# ANARI test backend selection and Windows BVH portability

Double-precision BVH traversal uses nearDistances/farDistances for its local
interval arrays, avoiding the near/far macros defined by Windows headers.

Viskores-specific volume, ghost, AMR, and explicit MPI-device regressions now
report a skip when another ANARI backend is selected. Portable interop tests
continue to use the selected backend. Manually registered tests recognize the
same skip return code as the standard test registrations.

Explicit-device tests load the Viskores plugin from its build output directory
using the ANARI SDK's directory-qualified library name. This avoids relying on
the SDK's loader search path when the SDK is installed separately. Loader errors
are reported through a status callback, including failures before MPI setup.
The test-only directory definition is provided for all ANARI test executables.
