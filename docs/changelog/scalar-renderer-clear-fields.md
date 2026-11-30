## Render again with the same scalar renderer

`viskores::rendering::ScalarRenderer::Render` added the scalar fields of the
input to its ray tracer on each call, so rendering again with the same
renderer returned every field once more. It now clears the fields of an
earlier render first. `viskores::rendering::raytracing::ScalarRenderer` has a
new `ClearFields` method for this.

A field named `default` is no longer left out of the result.
