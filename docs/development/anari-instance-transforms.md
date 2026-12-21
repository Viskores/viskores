# ANARI instance transforms in Viskores

The device applies each instance's affine transform while tracing its surfaces
and structured volumes. A group can be shared by multiple instances with
independent transforms. Geometry, attributes, and field data stay in local space;
rendering does not mutate shared geometry.

## Implementation

- The frame retains `(object, instance)` pairs when collecting surfaces and
  volumes. Per-pixel volume ordering uses world-space entry depth from each
  transformed instance.
- Surface rays are generated/clipped in world space and transformed to local
  space with normalized directions and correspondingly scaled distance limits.
  The existing triangle, quad, sphere and cylinder intersectors trace local data.
- Surface hit points transform to world space and normals use inverse transpose
  before the existing shading calculation. A RayTracer render overload supports
  this shading transform while preserving existing overloads.
- Surface rays and hit distances return to world space before writing projected
  depth and Euclidean `channel.depth`. Local radii therefore support nonuniform
  scaling without approximating ellipsoids by altered sphere radii or meshes.
- Volume rays keep an unnormalized local direction so ray parameters, sample
  distance and opacity `unitDistance` remain in world units. Scalar field lookup
  stays local. Volume entry depth and compositing remain in world coordinates.
- World bounds include all eight transformed corners of each object's local
  bounding box. These are conservative affine bounds.
- Recommitting only an instance updates its rendering and bounds. World instance
  references survive a temporarily invalid transform, so restoring a valid
  transform does not require recommitting the world.
- Singular, nonfinite and nonaffine transforms produce a warning and skip that
  instance. Identity instances retain the existing intersection/shading path.

## Regression coverage

`UnitTestANARIInstances` is part of the existing Viskores interop CTest target.
It requires no Ascent dependency and always saves color and depth PNGs.

1. Triangle and quad instances with translation, rotation, nonuniform scale,
   reflection and shear match independently baked vertex coordinates. Compare
   exact hit masks, world depth with `test_equal` tolerance 2e-5, and RGBA mean
   absolute error below 2e-5. A steep normal under nonuniform scaling explicitly
   exercises unsaturated lighting, so the test observes inverse-transpose
   normals rather than only the silhouette.
2. Three instances share one mesh/group, with independent transforms and reversed
   enumeration. Compare with three separately baked meshes.
3. Transform-only updates are rendered without recommitting group/world/frame.
   Mesh checks run through orthographic and perspective cameras.
4. A rotated, nonuniformly scaled sphere matches an analytic ellipsoid's exact
   hit mask and world-space depth (tolerance 5e-5).
5. A translated/rotated/uniformly scaled capped cylinder matches independently
   transformed endpoints and radius. This uses a well-conditioned reference;
   Float32 grazing-cylinder precision is not addressed by this patch.
6. Transformed constant structured volumes match independent inverse-affine
   ray/box intervals and conservative world bounds. Analytic opacity checks allow
   the renderer's one-step endpoint error at interval 0.01 (alpha error <0.0025).
   This checks that scaling does not change sample distance to local units.
7. Two transformed instances share one volume field, reproduce their isolated
   results in disjoint screen regions, and preserve the result under reversal.
8. A singular instance produces misses; restoring its transform recovers both
   rendering and bounds through an instance-only update.

## Verification and images

Release/Serial results: **9/9 targeted CTest entries pass**, including six ANARI
regressions plus `SourceInInstall` and its setup/cleanup fixtures. The ANARI tests
are Instances, AscentFixtures, Camera, Depth, RenderImages and VolumeSampling.
GPU/MPI qualification remains future work; this local build enables only Serial.

The fresh instance test run saves **92 PNGs**. Its 47 baked-reference color
comparisons have maximum reported RGBA MAE **6.12932e-10**. Geometric depth and
hit-mask assertions and analytic sphere/volume checks all pass.

```sh
cmake --build /private/tmp/viskores-anari-depth \
  --target UnitTests_viskores_interop_anari_testing --parallel 8
ctest --test-dir /private/tmp/viskores-anari-depth --output-on-failure \
  -R '^UnitTestANARI(Instances|VolumeSampling|AscentFixtures|Camera|Depth|RenderImages)$|^SourceInInstall$'
```

Normal CTest images go to `interop/anari/instances` under the configured test
write directory. The fresh image-only run is reproducible with:

```sh
/private/tmp/viskores-anari-depth/bin/UnitTests_viskores_interop_anari_testing \
  UnitTestANARIInstances --viskores-device=serial \
  --viskores-write-dir=/private/tmp/viskores-instances-verified
```

That run's PNGs are in
`/private/tmp/viskores-instances-verified/interop/anari/instances`. Color images
are composited over a dark display background. Depth PNGs visualize camera
distance over a common [2,6] range; the numerical tests use the raw float channel.

The comparison sheets in this chat select translation, rotation, nonuniform
scale, shared geometry, instance-only updates, normal transformation,
ellipsoid, cylinder and transformed volume cases. Logs are
`/private/tmp/viskores-instances-final-ctest.log` and
`/private/tmp/viskores-instances-images.log`.

No Ascent implementation or reference-image changes are part of this work.
`vtkh_batch_10` / `point_batch_10` remains deferred and was not rerun.
