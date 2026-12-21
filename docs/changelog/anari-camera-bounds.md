# Make ANARI camera construction independent of scene bounds

ANARI camera adapters use their normalized direction directly, instead of
scaling the look-at point and default clipping planes by the local scene bounds.
The device's default near/far distances are now 0.01 and 1000, matching the
Viskores camera defaults; explicit positive near/far parameters override them.

The orthographic adapter now supports arbitrary 3D orientation, height, aspect,
and imageRegion using parallel rays and offset origins. The rendering Camera
adds GetOrthographicHeight/SetOrthographicHeight: positive height selects 3D
orthographic projection; zero restores perspective. Negative or nonfinite
heights throw ErrorBadValue. Existing 2D mode keeps its separate behavior.
Camera3DStruct gains a height field, changing its binary layout; rebuild
dependent binaries together.

3D camera rays respect their near/far planes. Cleared canvas pixels preserve
those limits, and existing canvas depths are mapped along the actual rays so
cropped image regions and explicit aspect ratios remain consistent. Legacy 2D
canvas-depth mapping is preserved.
