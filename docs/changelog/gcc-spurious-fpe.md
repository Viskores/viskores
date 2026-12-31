## Avoid spurious floating point exceptions in tests with GCC 11 to 13

Viskores tests trap floating point exceptions to find invalid computations.
When they optimize, GCC 11, 12, and 13 for x86-64 can raise floating point
exceptions that the code does not cause (GCC bug 110762). Tests such as
`UnitTestParametricCoordinates` failed intermittently because of this.

`viskores::testing::Testing` no longer traps floating point exceptions in
optimized builds with these compilers. Unoptimized builds and other compilers
still trap them.
