## Render rays without a camera in the scalar renderer

`viskores::rendering::ScalarRenderer::Render` now also accepts rays that you
create, e.g., for a subset of the pixels. The pixel indices of the rays refer
to an image of the width and height of the renderer; a pixel index outside of
it throws `viskores::cont::ErrorBadValue`. Without a camera, there is no
surface shading: the result holds the fields and the depths. You can render the
same rays again: a render does not change their buffers or maximum distances.
`viskores::rendering::raytracing::ScalarRenderer::Render` has matching
overloads without a camera. For classes derived from it, the protected
`CurrentCamera` is now a `std::optional`, which is empty after a render without
a camera, and `RenderOnDevice` takes the camera as a pointer, which is null
without a camera.

Without `SetLightPosition`, `GetLightPosition` returns the position of the
camera of the last render. It now throws `viskores::cont::ErrorBadValue` if
there is no such camera, i.e., before the first render or after a render
without a camera, instead of returning the position of a default camera.

A field named `default` is no longer left out of the result.
