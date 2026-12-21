# Save ANARI camera and volume regression images

Add UnitTestANARIRenderImages with perspective and orthographic cube scenes,
cropped orthographic views, and an orthographic Tangle volume. Each case saves
color and fixed-scale depth PNGs in the test write directory. Assertions use
raw float channels: analytic box intersections and material colors for cubes,
visible volume output, and coincident full/cropped samples for both scenes.
See docs/development/anari-render-image-tests.md for output paths and commands.
