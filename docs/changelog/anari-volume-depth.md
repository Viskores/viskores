# Report ANARI volume-entry depth

The transferFunction1D volume adapter now populates channel.depth with the
Euclidean camera distance to the nearest valid volume-entry intersection,
clipped by the camera planes and any opaque surface. It takes the minimum
with existing surface/volume camera distances. A volume's entry is reported
even when its transfer function is fully transparent; misses remain infinity.

ANARI specifies camera-distance units and the minimum over pixel samples, but
does not prescribe a volume opacity threshold. This device uses the entry
intersection policy also used by the ANARI SDK Helide renderer. This is not
first-visible-contribution or accumulated-opacity-threshold depth.

Volume camera distances are written independently of the projected opaque
depth buffer, preserving subsequent volume integration and color compositing.
The structured tracer also retains the incoming near-plane distance when
intersecting volume bounds, fixing near clipping for this path.

UnitTestANARIDepth adds analytic box/plane regressions for perspective and
orthographic cameras, cropped regions, transparent volumes, near/far clipping,
overlapping volumes in either order, surface occlusion, empty frames, and a
camera inside a volume. UnitTestANARIRenderImages saves finite volume-entry
depth PNGs for full and cropped orthographic Tangle views.
