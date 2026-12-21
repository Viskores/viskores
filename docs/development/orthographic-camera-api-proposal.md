# Proposed 3D orthographic camera API

Status: approved and implemented on 2026-12-17.

The existing rendering camera supports 3D perspective projection and a separate
axis-aligned 2D mode. ANARI orthographic cameras need parallel rays in arbitrary
3D orientations, with an independently specified image-plane height.

Additions to `viskores::rendering::Camera`:

```cpp
viskores::Float32 GetOrthographicHeight() const;
void SetOrthographicHeight(viskores::Float32 height);
```

- A positive height selects orthographic projection in 3D mode and specifies
  the vertical extent of the full image plane in world units.
- Zero selects perspective projection in 3D mode; the default remains zero.
- Negative or nonfinite heights are rejected with ErrorBadValue.
- Existing position, look-at, up, aspect, pan, zoom, clipping, and viewport
  settings continue to determine the camera frame and image region.
- Existing axis-aligned 2D rendering keeps its current mode and ray convention
  unless the application explicitly calls the new setter to select 3D mode.
- Carry the height in Camera3DStruct so view/projection matrices, generated rays,
  canvas depth, and all geometry/volume render paths share the same projection.
  This adds a field to that public struct and changes its layout; rebuild
  dependent binaries together.

The ANARI adapter maps height/aspect/imageRegion onto this shared camera
implementation. The analytic tilted-plane fixture in UnitTestANARICamera tests
for orthographic cameras, including rotated views, non-square images, cropped
regions, explicit clipping, empty worlds, and unrelated bounds changes.

UnitTestCanvas also checks height validation, restoration of perspective mode,
parallel rays, clipping limits, implicit aspect, and agreement between generated
rays and projection matrices under pan/zoom, for Float32 and Float64 rays.

Validation: Release build with ANARI and the Serial device, followed by 15
targeted rendering/ANARI tests and SourceInInstall (18 CTest entries including
install setup/cleanup), all passed. UnitTestANARIDepth also checks orthographic
off-axis distance, miss validity, and occlusion in both surface orders. GPU and
MPI execution have not been validated in this build.
