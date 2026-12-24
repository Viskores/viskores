# Ascent serial acceptance harness

This is optional cross-repository test tooling. It is not an installed renderer
or a production Ascent backend. Viskores CTest runs the independent
`UnitTestANARIAscentFixtures`; it does not build Ascent or require Conduit.
See [recorded results](../../../../../docs/development/ascent-anari-acceptance-results.md).

## Pinned sources

- Ascent develop: `cc9980b410af34998379bedc6a7fa11a4fc08533`.
- ANARI mapper/prototype reference: Ascent `task/10_2025_anari_hackathon`,
  `f5ed5a93e42c64a539133a6ab665ca6a9a4ae888`.
- Conduit: `9de23cdcfc7e9fbfe41fbda70401a12444023cf0`.
- ANARI SDK: `84c40ba040f93240a6428a993c64016ffa708396` (0.16.0).
- Viskores: `073ff20d5c8a83fca5f036ae64b5280c200763d0` plus this
  branch's camera, depth, material and acceptance changes. A base revision alone
  does not identify the tested uncommitted implementation.

The acceptance hook uses the device-specific `viskores.sampleDistance`
transferFunction1D parameter to match VTK-h's global sample spacing. It is not
part of ANARI 1.1; standard ANARI specifies `unitDistance` for opacity and leaves
sample placement to the renderer. The device keeps its 200-sample default when
the extension parameter is unset.

The prototype branch cannot be used unchanged with the corrected camera/depth
contracts. `acceptance.patch` inserts an explicitly selected Serial hook into
the pinned develop renderer callbacks. `AcceptanceRenderer.hpp` uses existing
Viskores ANARI triangle/volume mappers and loads the `viskores` device directly.
Ascent still owns Blueprint conversion, actions, filters and annotations.
Cell surface fields are rejected before the known unsafe mapper access. No
cell-to-point conversion or synthetic successful fallback is performed.

The original surface, range, solid color, 2D, compressed-colormap, volume and
multi-view test bodies retain their original assertions. Added variants render
the existing VTK-h cell field, the Blueprint braid element-associated `radial`
field, and the multi-view fixture using a point surface field. The new radial
variant checks association, element count and output existence; its independent
color/depth oracle is the paired comparison, not an invented golden PNG.

## Build and run

Use isolated source/build/install directories. Build/install compatible Conduit
with Relay webserver enabled (required by this Ascent revision), tests/examples,
Python, Fortran, MPI and HDF5 disabled. The older local Conduit 0.9.2 installation
lacks APIs required by this Ascent revision. No Conduit dependency is added to
Viskores. Build/install this Viskores checkout with rendering, ANARI, testing and
all libraries enabled; use the Serial adapter and disable MPI/GPU adapters.

With `ASCENT_SOURCE`, `ASCENT_BUILD`, `CONDUIT_PREFIX`, `VISKORES_PREFIX`,
`ANARI_PREFIX`, and `HARNESS` set to absolute paths (`HARNESS` is this directory):

```sh
git -C "$ASCENT_SOURCE" rev-parse HEAD
# Must be cc9980b410af34998379bedc6a7fa11a4fc08533; use a clean clone.
git -C "$ASCENT_SOURCE" submodule update --init --recursive
git -C "$ASCENT_SOURCE" apply --check "$HARNESS/acceptance.patch"
git -C "$ASCENT_SOURCE" apply "$HARNESS/acceptance.patch"
cp "$HARNESS/AcceptanceRenderer.hpp" "$ASCENT_SOURCE/src/libs/vtkh/rendering/"
cmake -S "$ASCENT_SOURCE/src" -B "$ASCENT_BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 \
  -DCMAKE_CXX_FLAGS=-Wno-c++11-narrowing \
  -DENABLE_TESTS=ON -DENABLE_MPI=OFF -DENABLE_FORTRAN=OFF \
  -DENABLE_PYTHON=OFF -DENABLE_DOCS=OFF -DENABLE_EXAMPLES=OFF \
  -DENABLE_UTILS=OFF -DENABLE_VTKH=ON -DENABLE_APCOMP=ON -DENABLE_DRAY=OFF \
  -DVTKH_ENABLE_FILTER_CONTOUR_TREE=OFF \
  -DCONDUIT_DIR="$CONDUIT_PREFIX" \
  -DConduit_DIR="$CONDUIT_PREFIX/lib/cmake/conduit" \
  -DVISKORES_DIR="$VISKORES_PREFIX" -DCMAKE_PREFIX_PATH="$ANARI_PREFIX"
cmake --build "$ASCENT_BUILD" --parallel 8 --target \
  t_ascent_render_3d t_ascent_render_2d t_vtk-h_raytracer t_vtk-h_multi_render
python3 "$HARNESS/run_acceptance.py" --ascent-build "$ASCENT_BUILD" \
  --output /tmp/ascent-acceptance-new-run
# Continue to comparison even when the runner reports expected current gaps.
python3 "$HARNESS/compare_acceptance.py" --results /tmp/ascent-acceptance-new-run \
  --output /tmp/ascent-acceptance-report --require-parity
```

The patch includes explicit coordinate casts in Clip; the narrowing flag
accommodates other existing code, including Threshold, under AppleClang 21.
Other compilers may not need it. It is a local acceptance build option, not
a project CMake default. Rebuild dependent libraries after camera layout changes.

`run_acceptance.py` is standard-library Python. Optional PNG/metric reporting
uses NumPy and Pillow already available in the test environment. Neither is a
new C++ build dependency. Both commands currently exit nonzero for the recorded
acceptance gaps. They must not be used as evidence that the full gate passes.
`--case` adds an unrun selection to the same results directory; rerunning a case
requires a fresh output directory so stale captures cannot count as execution.

## Captures and limits

- Each test runs native and ANARI sequentially; do not run separate harnesses
  against the same Ascent build output directory concurrently.
- `runs.json` records commands, gtest return codes, device markers and frames.
  A renderer environment variable alone never establishes ANARI execution.
- Raw `.color.f32` is bottom-up little-endian Float32 premultiplied linear RGBA;
  `.projected.f32` is canvas projected depth and `.distance.f32` is camera distance.
  Per-frame JSON provides dimensions. Captures precede annotations/compositing;
  original gtest checks still compare final annotated PNGs with Ascent baselines.
- Blueprint inputs are saved as `conduit_base64_json` preserving array types;
  actions are saved as JSON. Direct VTK-h tests construct data in C++ and have
  no Blueprint/actions capture.
- Metrics report all finite-distance mask differences explicitly. Legacy 2D
  uses a different physical ANARI camera position, so Euclidean depth values
  cannot be compared directly. Native volume composition is not a general
  ANARI entry-depth oracle. Analytic device tests own that contract.
- Report PNGs show native / ANARI / absolute RGB difference multiplied by five.
  A neutral background is applied for viewing; raw metrics precede blending.
  Depth PNGs use the same near-to-far scale within each pair. They are diagnostic
  for 2D/volume scenes with different channel semantics.
- Multi-volume ordering, surface occlusion of volumes, opacity sampling,
  application shading/light semantics, MPI, GPU and upstream CI remain open.
