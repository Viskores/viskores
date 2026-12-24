# Apply ANARI instance transforms during rendering

Keep each surface and volume associated with its instance when rendering a
world. Transform rays to local space for intersection, transform surface hit
points and normals to world space for shading, and convert hits back to world
space for canvas/depth output. Shared geometry remains in local coordinates.
Transform world bounds and support instance-only updates, including recovery
from a temporarily invalid transform.

Add the RayTracer render overload used for world-space shading of local-space
intersections. Existing render overloads keep their behavior. Compile the
instance ray worklets as device code.

Add numerical and PNG regressions for translation, rotation, scaling, shared
geometry, updates, ellipsoids and transformed volumes. Validate perspective and
orthographic cameras, reflected/sheared meshes, inverse-transpose normals,
world-space depth/bounds, and singular-transform rejection.
