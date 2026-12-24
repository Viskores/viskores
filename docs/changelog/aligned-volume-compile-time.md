# Reduce aligned-volume template instantiations

Ray-aligned native volume tracing now passes coordinate and scalar inputs through
ArrayHandleMultiplexer views. Storage selection takes place in the input portals,
rather than instantiating the large sampling worklet for every coordinate/scalar
storage pair. The views retain the original array buffers and support the existing
storage list. Float32 values are promoted losslessly to Float64 before the
worklets' existing conversions, preserving Float64 inputs in Float32 builds.

This trades compile-time specialization for a runtime storage choice on reads.
Legacy sampling and energy integration retain their existing dispatch paths.
Regression coverage checks geometric intervals and analytic integrated color for
basic, SOA, uniform, and rectilinear storage, including Float64 coordinates above
2^24 that cannot be represented in Float32.
