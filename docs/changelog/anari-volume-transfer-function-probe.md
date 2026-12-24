# Interpolate native ANARI volume transfer functions

Interpolate native ANARI color and opacity arrays independently, multiply
the interpolated color alpha and opacity, then apply the sample-distance
correction. Both structured and unstructured ANARI volume paths use the
same lookup. Existing non-ANARI color maps retain their lower-bin lookup.

The native volume sampling test checks the result against an analytic
scalar ramp. Set `VISKORES_TEST_VOLUME_RAMP=1` to run only the ramp checks.
