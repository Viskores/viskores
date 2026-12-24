# Ascent rendering source audit

Audit date: 2026-12-17. See the [compatibility matrix](ascent-rendering-compatibility.md)
and [implementation plan](anari-ascent-rendering-plan.md).

Ascent develop baseline is `cc9980b410af34998379bedc6a7fa11a4fc08533`.
Viskores baseline is `073ff20d5c8a83fca5f036ae64b5280c200763d0`.
This document records source inspection, not passing tests or measured parity.
All proposed ownership/mapping choices require implementation review.

The separately recorded [first acceptance batch](ascent-anari-acceptance-results.md)
now supplies runtime evidence at the same Ascent revision. Its Serial hook is
acceptance tooling; this source audit remains the inventory rather than a claim
that all listed features or existing experimental adapters pass.

## Rendering schema and behavior inventory

The following families cover the properties declared by CreatePlot and
DefaultRender in A1, plus observed execution defaults. Schema presence alone
does not prove every accepted value is implemented. Invalid-input diagnostics
are part of adapter compatibility and should be preserved deliberately.

| Family | Accepted controls / observed behavior | ANARI integration implication |
| --- | --- | --- |
| Plot selection | type: mesh, wireframe, pseudocolor, surface, volume; pipeline, topology, field | Keep pipeline/topology selection in Ascent; wireframe aliases mesh, surface aliases constant-color pseudocolor |
| Field-free plots | Resolve topology; create constant_mesh_field=0 when field absent; missing topology/field can yield an empty RendererContainer with warning | Do not require an artificial user field just to render constant material color |
| Ranges | min_value/max_value override endpoints; renderer obtains other endpoints globally | Preserve distributed scalar normalization before sampler construction |
| Points | glyph_type sphere/cube/axes; radius; radius_delta enables scalar-driven radius; no radius_delta means constant radius | Sphere implementation is insufficient for cube/axes parity; expand glyphs or expose suitable geometry |
| Point default sizing | PointRenderer uses global-bound diagonal / 1000, with 0.00001 fallback for zero extent; explicit radius bypasses heuristic | Radius is a scene-space quantity; preserve default independently of local partition size |
| Mesh controls | overlay defaults true in CreatePlot; show_internal enabled by string true; field-free/default color uses render foreground | Preserve edge visibility/occlusion and internal edges, not just cylindrical approximation |
| Colormaps | name, reverse, annotation, discrete, solid, control_points; expanded entries or compressed r/g/b/a or hex/a with position | Reuse parser; preserve global range, alpha, discrete lookup, and legend policy. Solid disables color bar; discrete flag applied only to non-volume plots |
| Volume sampling | samples; VolumeRenderer default 100; global-bound diagonal / samples; opacity correction uses 10 / samples | Translate sampling and opacity convention explicitly to device sampling plus unitDistance |
| Image/output | image_name, image_prefix, image_width/height; default Render dimensions 1024x1024; output_path/db_name for Cinema | Keep file/database orchestration in Ascent; request frame dimensions and format explicitly |
| Scene bounds | scene_bounds, use_original_bounds, dataset_bounds | Separate view bounds from rendered-data bounds; test filtered geometry and multiple topologies |
| Ascent camera dialect | 2d, look_at, position, up, fov, xpan/ypan, zoom, near_plane/far_plane, azimuth/elevation | Preserve helper operation order. Near/far are device-specific parameters unless advertised by backend |
| VisIt camera dialect | windowCoords, view_normal, focus, view_up, view_angle, parallel_scale, near_plane/far_plane, image_pan/image_zoom, perspective, eye_angle, center_of_rotation_set/center_of_rotation, axis_3d_scale_flag/axis_3d_scale, shear, window_valid | Helper traced in A17: windowCoords selects 2D; perspective/eye_angle/center_of_rotation/axis_3d_scale/shear/window_valid explicitly log that they have no effect |
| Render policy | shading, render_bg, bg_color/fg_color; shading/background default on | Define unlit/local-lit policy; background only after distributed composition |
| Annotation visibility | annotations, world_annotations, screen_annotations, text_annotations; all on by default in Render | Preserve independent switches and global override |
| Annotation layout | axis_scale_x/y/z default 1; color_bar_position arrays grouped by four; text/position/scale/angle/horizontal_alignment/vertical_alignment/color | Keep screen/world positioning and correct depth conversion; world-position text differs from screen text |
| Text defaults | position (-0.95,0.90,0), vertical alignment 1; explicit position accepts two screen coordinates or three world coordinates | Retain parser/default semantics and inspect remaining TextAnnotation class defaults before pixel-parity claims |
| Tiling | tiled_rendering defaults true; OptimizedTiles default; width/height 1024; square, rectangular, horizontal strip, vertical strip and optimized modes | Render edge tiles correctly; preserve pan/zoom and avoid a different sample lattice |
| Cinema | phi/theta counts, explicit angles, range+increment or range+count, phi_theta_positions; db_name/output_path | Generate frames with matching camera order and output metadata; no custom ANARI camera subtype needed |
| Auto camera | type=auto_camera; field/metric/samples required in execution; optional bins/height/width; working image defaults 1024x1024 | Keep camera search in Ascent; use ANARI renderer for evaluations only after numerical criteria are defined |

Point default sizing is taken from A11; render defaults from Render's constructor,
not ANARI defaults. Compare parser and class defaults whenever refactoring.

Camera helper A17 processes 2D/window coordinates, Ascent look-at/position/up/FOV,
pan/zoom/clipping, then azimuth/elevation before VisIt settings. Zoom is converted
with log(zoom)/log(4). When view_normal, focus, view_angle and parallel_scale are
all present, camera distance is parallel_scale/tan(view_angle*pi/360); near/far
offsets are then relative to that distance, with near clamped positive. Later
the helper sets camera FOV to view_angle*2. That unusual factor must be captured
in a reference before deciding whether to preserve it or correct it. Mixing
dialects can overwrite earlier settings; keep that order explicit in the adapter.

## Native scene/frame contract gaps

- **IDs:** Frame allocates/maps ID buffers and defines writeSample(), but the
  audited device .cpp files contain no caller of writeSample(). Actual render
  traversal renders to Canvas and does not populate the mapped ID vectors.
  Treat IDs as an implementation gap, not merely an untested allocation path.
- **Updates:** Triangle uses ChangeObserverPtr for array attributes so commits
  can trigger refinalization; this is useful machinery, not proof of correct
  field/topology/device-buffer reuse across a simulation sequence.
- **Sampling:** local TransferFunction1D chooses field diagonal / 200; Ascent's
  VolumeRenderer chooses global diagonal / samples (default 100). The device
  applies sampleDistance/unitDistance opacity scaling. Preserve ANARI's physical
  unitDistance contract while explicitly translating Ascent's appearance policy.
- **Alpha:** constant opacity parameters and sampler alpha do not establish
  support for globally ordered transparent surface fragments. Define an opaque
  baseline and separately qualify transparency, avoiding unsupported claims.
- **Picking:** no picking consumer was found in audited A1, A13, or A16 files.
  ScalarRenderer consumes named scalar channels, not object IDs. A tree-wide
  downstream consumer audit remains necessary before choosing ID priority.

## Ghosts, AMR, and data preparation

A12 defaults to ghost field ascent_ghosts and accepts ghost_field_name or a list
ghost_field_names, with the latter taking precedence. Publish invokes VerifyGhosts
and PaintNestsets. PaintNestsets augments or creates ghost fields for cells covered
by finer nestsets. The runtime inserts vtkh_ghost_stripper filters with retained
range [0,1]; the comment identifies garbage zones as value 2.

Preserve this preprocessing before ANARI conversion. It does not establish
ownership for arbitrary physically overlapping domains. AMR mask generation,
boundary interpolation, required cell types, and ghost conventions must be
tested together; generic per-pixel depth sorting cannot resolve double-counted
volume density.

## Specialized scientific output contracts

### ScalarRenderer

A13 selects single-component Float32/Float64 fields, optionally filtered by name.
It invokes Viskores ScalarRenderer per domain and uses depth-selected payload
compositing. Its payload storage is float per field; ray geometry and extracted
ray field arrays are written as Float64. Thus accepting Float64 input is not a
promise of Float64 computation/output accuracy throughout the pipeline.

Camera mode and explicit-ray mode are distinct; explicit rays currently use
Ray<Float32>. Output can be a scalar image or a Blueprint rays mesh with depth
and selected scalar fields. Viskores ScalarRenderer's default value is Nan32.
The Ascent scalar-rendering tests route results to downstream extracts; these
are scientific data products, not just colored screenshots. Standard color and
ID channels do not replace them. Keep this interface until a reviewed scientific
channel/explicit-ray extension or another equivalent path exists.

### Dray

A14 exposes dray_pseudocolor/dray_surface, dray_3slice with x/y/z offsets and sweep
count/axis, dray_volume, and dray_project_2d/dray_project_colors_2d. The element
model supports compile-time and runtime polynomial orders; volume rendering
evaluates those elements. Replacing this with linear triangles or resampled
volumes is an accuracy decision, not an automatically equivalent adapter.

Surface controls include log_scale, draw_mesh, line_thickness/color, range,
annotations, and Cinema. Volume execution defaults to 100 samples and lighting
off; load balancing exposes enabled/factor/threshold/use_prefix. Execution uses
factor 0.75 and threshold 2.0 when those are not overridden after enabling it.
The schema spells use_lighing, while execution reads use_lighting and tests its
string value: a concrete schema/execution inconsistency to reproduce, not a
behavior to silently copy into a new interface. Projection extraction accepts
fields and a camera or plane; preserve values/depth and output topology.

dray_reflect and dray_vector_component are data preparation operations and can
remain in Ascent; their transformed output must render correctly. Ambient
occlusion exists in Dray tests, but its necessity in the public Ascent adapter
was not established. Global shadow/AO parity requires an explicit requirement.

### Rover

A15's xray action requires absorption and filename. Optional controls include
emission, background_intensity, divide_emis_by_absorb, enable_rays_mesh,
height/width, precision single/double, unit_scalar, output_type
hdf5/yaml/json/png/bov, and display image_params log_scale/min_value/max_value.
Camera controls are separately parsed. Preserve detector/integration data
independently of display scaling. Multi-energy-group data, absorption-only and
emission+absorption integration are exercised by the reference tests.

The vtkh partial contract has Transmission, Intensity, OpticalDepth, and optional
PathLengths; it differs from Viskores Buffer/Intensities. Do not rename fields
and assume mathematical equivalence. The schema lists rover_volume with field,
filename and precision, while execution also reads samples/ranges/color_table;
this schema/execution mismatch warrants reproduction. Specialized integrator
support and output precision must be explicit ANARI extension design work.

## ANARI interface audit and evaluation baseline

The [ANARI 1.1 specification](https://registry.khronos.org/ANARI/specs/1.1/ANARI-1.1.html)
provides KHR_SPATIAL_FIELD_UNSTRUCTURED for tetrahedra, hexahedra, wedges and
pyramids, with vertex or cell values and UInt32 connectivity. No dedicated
rectilinear, AMR, higher-order, arbitrary scalar-output, or explicit-ray frame
interface was found there. A rectilinear-to-unstructured conversion is possible
but materializes coordinates/connectivity. Broader vendor extensions need a
separate review. Frame depth is camera distance; ID channels identify hits.
ANARI specifies nonblocking renderFrame, so synchronous rendering inside a
wrapper must not be adopted uncritically as a native-device design.

SDK evaluation snapshot: next_release `e0e371d1198dc5e00b704a6556cf9ade34c72bf6`
(2026-12-03). Its [PTC source](https://github.com/KhronosGroup/ANARI-SDK/tree/e0e371d1198dc5e00b704a6556cf9ade34c72bf6/src/devices/ptc)
documents MPI and oneTBB dependencies. This is an evaluation pin, not a selected
minimum production version, release-availability claim, or approved dependency.

## Existing Ascent ANARI branch work

Branch inventory returned fewer than 100 branches in the first API page. These
three ANARI-named branches were present; this is not a search of all forks/PRs.

| Branch | Inspected snapshot / files | Reuse assessment |
| --- | --- | --- |
| task/10_2025_anari_hackathon | f5ed5a93e42c64a539133a6ab665ca6a9a4ae888; ANARIRenderer.cpp and ascent_runtime_anari_filters.cpp | Detailed inspection: scene mapping for triangles, points/glyphs and volumes; float color/depth in renderer; separate anari_pseudocolor/glyphs/volume extract path |
| task/2025_05_develop_anari | d8a0c44c15da2b595aa25e0b8e15c344aa48d6db; rendering directory inventory | ANARIRenderer and extract adapters exist; bodies not diffed against hackathon version |
| task/2024_11_15_vtkm_anari_renderers | 62ccf3c3b576148188bbb79b08ecd040f87630c0; rendering directory inventory | ANARIVolumeRenderer and adapters exist; historical mapping reference, not established current compatibility |

The hackathon ANARIRenderer sets a directional light and ambientRadiance, has
camera/zoom TODOs, sets perspective parameter fov rather than standard fovy, and
copies mapped ANARI depth directly to Canvas::GetDepthBuffer(). It then calls
Renderer::Composite() from PostExecute(). Camera distance and projected canvas
depth are different quantities. A native MPI device would also conflict with
that second application-side compositing stage. Fix both contracts before reuse.
Its alternate extract path renders collectively at the call sites but maps/saves
color on rank 0; that alone does not prove the selected backend is distributed.

## Reference tests read

Read test bodies and action/setup calls at the pinned develop revision. Each
row below identifies an exact gtest name within its linked source; repeated
gtest names in different binaries must be disambiguated by filename. These tests
exercise current backends and often check image/file existence or image baselines;
they are starting fixtures, not an ANARI parity suite or numerical oracle.

| Source under src/tests/ | Exact suite.test anchors | Coverage to migrate |
| --- | --- | --- |
| [vtkh/t_vtk-h_raytracer.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_raytracer.cpp) | vtkh_raytracer.vtkh_serial_render | Local surface scene |
| [vtkh/t_vtk-h_raytracer_par.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_raytracer_par.cpp) | vtkh_raytracer.vtkh_parallel_render | Distributed surface renderer |
| [vtkh/t_vtk-h_point_renderer.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_point_renderer.cpp) | vtkh_point_renderer.vtkh_variable_point_render; vtkh_point_renderer.vtkh_point_no_data | Radius variation; no-data path |
| [vtkh/t_vtk-h_mesh_renderer.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_mesh_renderer.cpp) | vtkh_mesh_renderer.vtkh_serial_render_no_field | Field-free wireframe |
| [vtkh/t_vtk-h_volume_renderer.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_volume_renderer.cpp) | vtkh_volume_renderer.vtkh_parallel_render_ustructured | Unstructured fixture; name does not establish MPI execution |
| [vtkh/t_vtk-h_volume_renderer_par.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_volume_renderer_par.cpp) | vtkh_volume_renderer.vtkh_parallel_render_unstructured_blank; vtkh_volume_renderer.vtkh_parallel_render_unstructured | Empty contribution and distributed unstructured volume |
| [vtkh/t_vtk-h_multi_render.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_multi_render.cpp), [parallel counterpart](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_multi_render_par.cpp) | vtkh_raytracer.vtkh_serial_batch; vtkh_multi_par.vtkh_batch | Multiple views and batching |
| [vtkh/t_vtk-h_scalar_renderer_par.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/vtkh/t_vtk-h_scalar_renderer_par.cpp) | vtkh_scalar_renderer.vtkh_parallel_render_fields_specified | Named scalar payloads through MPI |
| [ascent/t_ascent_scalar_renderer.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_scalar_renderer.cpp) | ascent_scalar_rendering.test_scalar_rendering_2d_camera; ascent_scalar_rendering.test_scalar_rendering_contour_rays_output | Scalar camera mode, contour rays result, downstream extraction |
| [ascent/t_ascent_render_2d.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_render_2d.cpp) | ascent_render_2d.test_render_2d_cam; ascent_render_2d.test_render_2d_multi_topo_extents | 2D camera and multi-topology bounds |
| [ascent/t_ascent_render_3d.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_render_3d.cpp) | ascent_render_3d.test_render_3d_point_glyph_types; ascent_render_3d.test_render_3d_solid_color_no_field; ascent_render_3d.test_render_visit_camera; ascent_render_3d.test_render_3d_text_annotations | Glyphs, constant color, camera dialect, formatted text; file also covers aliases, input dtypes, extreme extents, supported cell shapes, empty data, color-table formats |
| [ascent/t_ascent_cinema_a.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_cinema_a.cpp) | ascent_cinema_a.test_angle_values; ascent_cinema_a.test_phi_theta_positions | Explicit camera sweep definitions |
| [ascent/t_ascent_color_bar_pos.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_color_bar_pos.cpp) | ascent_color_bar_pos.test_color_bar_pos | Legend layout |
| [ascent/t_ascent_render_auto_camera.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_render_auto_camera.cpp) | ascent_iso_volume.test_iso_volume | Despite the name, configures auto_camera metric dds_entropy |
| [ascent/t_ascent_dray.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_dray.cpp) | ascent_devil_ray.test_pseudocolor; ascent_devil_ray.test_3slice_cinema_sweep; ascent_devil_ray.test_volume; ascent_devil_ray.test_scalar_rendering_plane | Higher-order scene setup, slices/sweeps, volumes, plane scalar output |
| [ascent/t_ascent_rover.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_rover.cpp) | ascent_rover.test_xray_blueprint_multiple_groups; ascent_rover.test_xray_blueprint_multiple_groups_mismatched; ascent_rover.test_xray_blueprint_braid_absorption_only | Energy groups, mismatch case, absorption-only path |
| [ascent/t_ascent_mpi_rover.cpp](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/tests/ascent/t_ascent_mpi_rover.cpp) | ascent_rover.test_xray_mpi_blueprint_braid_uniform_single_domain_multiple_ranks; ascent_rover.test_xray_mpi_blueprint_multiple_groups | Distributed ownership and energy groups |

Add numerical color/depth/scalar comparisons, partition permutations, and analytic
scientific references when migrating fixtures. Do not merely reproduce a file
existence assertion and call it correctness validation.

## Existing compositor issues: source findings, not runtime reproductions

A6 composite_partials() returns early for zero elements but reads partials[1]
and partials[total_partial_comps-2] for a one-element vector. This is a concrete
source-level bounds defect on that path; an MPI/serial reproducer is outstanding.
Its generic BlendPartials calls blend_optical_depth, while VolumePartial's
implementation is empty and the actual alpha-over operation is blend(). This
looks like a volume-composition defect; confirm with two nonzero-alpha segments.
Do not preserve suspected defects as compatibility requirements.

## Additional source index

- [A11: PointRenderer sizing and radius policy](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/PointRenderer.cpp), [Render defaults](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/Render.cpp)
- [A12: runtime ghost/nestset processing](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/ascent/runtimes/ascent_main_runtime.cpp)
- [A13: ScalarRenderer implementation](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/rendering/ScalarRenderer.cpp)
- [A14: Dray action adapters](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/ascent/runtimes/flow_filters/ascent_runtime_dray_filters.cpp), [polynomial element model](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/dray/data_model/element.hpp), [volume evaluator](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/dray/rendering/volume.cpp)
- [A15: Rover action schema/execution](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/ascent/runtimes/flow_filters/ascent_runtime_rover_filters.cpp)
- [A16: experimental ANARIRenderer](https://github.com/Alpine-DAV/ascent/blob/f5ed5a93e42c64a539133a6ab665ca6a9a4ae888/src/libs/vtkh/rendering/ANARIRenderer.cpp), [ANARI extract adapters](https://github.com/Alpine-DAV/ascent/blob/f5ed5a93e42c64a539133a6ab665ca6a9a4ae888/src/libs/vtkh/rendering/ascent_runtime_anari_filters.cpp)
- [A17: camera conversion helper](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/ascent/runtimes/flow_filters/ascent_runtime_conduit_to_viskores_parsing.cpp)
- [VolumePartial implementation](https://github.com/Alpine-DAV/ascent/blob/cc9980b410af34998379bedc6a7fa11a4fc08533/src/libs/vtkh/compositing/VolumePartial.hpp); A1–A10 and V1–V9 are indexed in the compatibility matrix.

## Remaining bounded follow-ups

- Audit specialized lower-level Dray/Rover algorithms where source contracts
  above do not establish exact mathematics; verify camera conversion with rays.
- Audit tree-wide ID consumers and any additional ANARI work outside the three
  branches found. Do not infer absence from the inspected subset.
- Choose annotation ownership, accepted higher-order error, overlap ownership,
  required lighting effects, and production SDK/dependency versions.
- Reproduce defects and validate migrated numerical/image fixtures on CPU/GPU
  and MPI. No builds or runtime tests were run for this documentation audit.
