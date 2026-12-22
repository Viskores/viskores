# Native ANARI image2D sampling

Sample native ANARI image2D textures at interpolated hit coordinates using texel-center
nearest or bilinear filtering. Honor per-axis clamp, repeat, and mirror-repeat wrapping,
input transforms/offsets, and output transforms/offsets. Keep the legacy wrapMode spelling
as a fallback when wrapMode1 or wrapMode2 is absent.

The sampler stage reuses native geometry shading and stays within the private ANARI
backend. Public Viskores rendering APIs and the existing lighting model are unchanged.
Register the sampler implementation as a device source for portable worklet execution.

Add analytic 2x2-image regressions for texel centers, interpolation, wrapping, transforms,
attribute selection, and image updates. Invalidate the Array2D conversion cache on
unmap and retain/observe the image sampler while surface colors are cached. Retain the sphere image baseline and its threshold;
its remaining native-versus-Helide lighting mismatch is a separate issue.
