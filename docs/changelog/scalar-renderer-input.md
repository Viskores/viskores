## Fix inputs without triangles and non-surface fields in the scalar renderer

`viskores::rendering::ScalarRenderer::SetInput` with an input without triangles
no longer keeps the triangles of an earlier input: `Render` throws
`viskores::cont::ErrorBadValue` instead of drawing them.

Scalar fields of the whole data set, e.g., a time value, have no values at the
surface. `Render` now skips them instead of throwing.
