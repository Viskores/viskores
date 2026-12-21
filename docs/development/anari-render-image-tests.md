# ANARI rendering image regression

`UnitTestANARIRenderImages` renders with the Viskores ANARI device and always
saves 640 x 480 color and depth PNGs under:

```
<viskores-write-dir>/interop/anari/render-images/
```

Cases (each produces `-color.png` and `-depth.png`):

- `perspective`: three equal-size colored cubes at different depths.
- `orthographic`: the same scene with parallel rays and arbitrary 3D orientation.
- `orthographic-crop`: the central imageRegion [0.25, 0.25, 0.75, 0.75].
- `orthographic-volume`: a 32-cubed Tangle through ANARIMapperVolume, using a
  256-entry transfer function to expose interior structure.
- `orthographic-volume-crop`: the same volume with the central imageRegion.
- `material-<case>`: 13 opaque triangle material cases: white reference,
  default, constant-opaque, vertex-rgb, cell-rgb, vertex-rgba-opaque,
  cell-rgba-opaque, missing-attribute, named-vertex-attribute,
  named-cell-attribute, sampler-opaque, opacity-attribute-opaque, and
  short-attribute. These add 26 PNGs (36 total).

Color PNGs convert linear RGB to sRGB for display and use opaque alpha. Depth
PNGs visualize Euclidean camera distance using a fixed scale: 8.5 to 14 world
units for the cube cases, 1.5 to 4.5 for volumes, and 2.5 to 4 for material
cases. Blue is nearer, red is farther;
positive-infinity misses are dark RGB (10, 15, 24). Values beyond the display
range saturate. PNGs have their rows flipped for conventional top-down viewing.
These display conversions do not affect the raw frame data used by assertions.

The regression checks every cube pixel against independent analytic ray/box
intersections, checks the winning material's dominant color channel, and checks
background misses. Full/cropped orthographic color, hit validity, and raw depth
must agree at 76,800 coincident samples per scene. Raw depth tolerance is 1e-4,
cube color tolerance is 1e-3, and volume color tolerance is 1e-2 to accommodate
integration and discrete lookup sensitivity to floating-point ray differences.
Mean absolute color error across coincident samples/channels must remain below
1e-4 for both scenes, preventing a systematic shift from passing the looser
per-sample volume bound. The volume case additionally requires visible color,
background, finite entry depths, misses, and finite color components.
Volume depth is the Euclidean camera distance to the nearest clipped
volume-entry intersection, independent of transfer-function opacity. The
minimum surface/volume depth is reported without changing the opaque projected
depth buffer used for integration. This follows the entry policy used by the
ANARI SDK Helide renderer; ANARI itself specifies camera-distance units but no
volume opacity threshold. See the [ANARI frame specification](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html#_frame).
The volume depth image therefore shows the volume's spatial extent, including
regions made transparent by the transfer function. PNG encoding and file
creation are checked. This is a numerical
and relational regression with saved diagnostic images, not a comparison to
newly generated PNG baselines. The volume checks do not establish an analytic
first-contribution depth or transfer-function integration reference.

UnitTestANARIDepth separately checks all pixels of analytic volume/plane scenes
against independent intersections: both camera types, full/cropped regions,
overlapping volumes in both orders, fully transparent volume, near/far clips,
surfaces in front of/inside/behind the volume, an empty frame after hits, and a
camera inside the volume. It tests 13 scenes per camera/region combination.

Opaque material cases check every hit against the white-material render with
analytic barycentric vertex colors or exact cell/constant colors, isolating
the material result from the tracer's existing lighting factor. RGB/RGBA,
vertex/primitive precedence, named attributes, default material construction,
missing/short arrays, and opaque alpha are checked. All material cases must
preserve the reference depth and hit validity. Direct attribute colors are
currently Float32 RGB/RGBA on opaque triangles; this is not a claim of general
alpha-mode, geometry, or color-encoding support.

These are direct device tests, not Ascent tests. The required
[Ascent test plan](ascent-anari-test-plan.md) records the separate fixture-port
and end-to-end acceptance gates.

With an ANARI-enabled testing build:

```sh
cmake --build /private/tmp/viskores-anari-depth \
  --target UnitTests_viskores_interop_anari_testing -j 8
ctest --test-dir /private/tmp/viskores-anari-depth --output-on-failure \
  -R '^(UnitTestANARIRenderImages|UnitTestANARICamera|UnitTestANARIDepth)$'
```

CTest supplies `--viskores-write-dir` automatically. For another output folder,
run the test executable directly with that option. External ANARI libraries
are skipped because the numerical oracle follows Viskores' integer-edge pixel
sampling convention. GPU and MPI coverage depend on separate enabled builds.

Validated on 2026-12-17 with the Release Serial build: the new regression,
15 camera/depth/rendering regressions, and SourceInInstall passed (19 CTest
entries including install setup/cleanup). All ten output PNGs were inspected
for readable image data. Maximum coincident-sample linear color differences
were 1.2e-7 for cubes and 0.00248 for the volume.

After enabling volume-entry depth, all 19 entries passed again. The expanded
depth test checks 52 volume camera/region/scene combinations and verifies that
reporting the first volume's depth does not suppress a later volume's color.
All five saved color PNGs retained their pre-change SHA-256 hashes. Both volume
depth PNGs now contain finite entry distances and are checked against full/crop
agreement; standalone analytic scenes test the actual entry-distance oracle.

After the opaque material patch, all 13 new material cases passed, as did the
camera/depth, triangle mapper, quad/sphere/cylinder, rendering, and install-source
checks. The expanded run passed 23 of 24 CTest entries. The legacy
UnitTestANARISamplerImage2D baseline comparison still failed (SSIM error
0.088786). An isolated control build using the pre-patch triangle, surface,
and matte handlers produced a byte-identical image and the same failure:
SHA-256 3c565b3ec915403356243b1c81d04b554bd2418100566b8a9c49d4997ee2bed1.
The new material regression also failed against those old handlers at the
default-material depth check. No image baselines were updated. Verification
was on Serial; GPU and Ascent integration tests were not run.
