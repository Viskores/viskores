# AMR coverage scalability and reuse

This milestone optimizes automatic regular/rectilinear AMR coverage inside
ANARI-Viskores. It preserves the [automatic AMR contract](anari-automatic-amr.md):
exact world-coordinate boundaries, whole-cell refinement priority, explicit
ghost exclusion, rejection of partial coverage and same-level duplicate owners,
native interpolation, shared sampling, and geometric entry depth. No new public
ANARI parameters or dependencies are introduced.

## Coverage preparation

The previous path exchanged every retained cell and checked candidates pairwise
on every frame. The new path:

1. Builds retained local cell boxes and a header per local AMR volume.
2. Certifies dense Cartesian unions as one coverage box. Sorted coordinate lines,
   adjacent-interval checks, and unique slot occupancy prove the union exactly;
   no summed-volume tolerance can hide a hole. Sparse or irregular ghost patterns
   keep individual retained-cell descriptors.
3. All-gathers block headers, then uses MPI Alltoallv to send descriptors only
   to overlapping blocks of the same group and an equal or lower target level.
4. Queries a host spatial hierarchy before the existing exact box subtraction.
   Its nodes retain double bounds; the existing tracing LinearBVH uses Float32
   bounds and would change these coverage predicates.
5. Compacts visible native hex geometry once and retains source cell/point maps.

This reduces dense-block metadata and avoids quadratic cell-pair work. It still
visits local retained cells on a rebuild. Headers remain globally replicated;
sparse blocks can still exchange many cells. This is not evidence of arbitrary
large-rank scalability or a bounded-memory distributed image compositor.

## Cache and updates

Each frame owns a cache. Coverage keys include source field identity and geometry
revision, transform matrix values, group/level, volume ordering/count, and MPI
communicator mode. Fields track original axes/dimensions and normalized ghost
exclusions; scalar-only commits leave the geometry revision unchanged. Comparing
actual geometry inputs avoids hash collisions and retaining another full mesh.
Source references keep identity safe against address reuse.

Unchanged frames reuse retained IDs, native geometry, and scalars without
coverage-descriptor exchange or selection. Scalar-only updates gather new values
through retained IDs while reusing geometry and coverage. Transfer functions,
cameras, sampling parameters, and backgrounds are applied normally each frame;
they are not cached rendered pixels.

Any rank's geometry, mask, transform, or metadata change invalidates coverage
collectively. Failed preparation never publishes a reusable cache. Invalidation
releases old prepared geometry/maps before rebuilding. Disabling AMR clears the
cache. Source datasets and caller masks remain unchanged.

## Measurements

The existing raytracing Logger records the following on successful AMR preparation:

| Fields | Meaning |
| --- | --- |
| `amr_prepare_seconds` | Total preparation, including collective validation and cache work |
| `amr_validation_seconds`, `amr_exchange_seconds`, `amr_selection_seconds`, `amr_compaction_seconds` | Preparation phases; cache scalar refresh is compaction |
| `amr_local_cells` | Local retained source cells before automatic suppression |
| `amr_sent_records`, `amr_received_records` | Coverage descriptors, including local records; one descriptor can represent a certified dense block |
| `amr_candidate_tests` | Leaf coverage comparisons, excluding header and hierarchy-node tests |
| `amr_working_bytes` | Accounted transient vector capacity / scalar-copy estimate |
| `amr_prepared_bytes` | Logical retained native coordinate, connectivity, and scalar payload |
| `amr_cache_bytes` | Persistent prepared payload, source-ID capacities, and cache entries |
| `amr_cache_hit`, `amr_scalar_refresh` | Reuse and scalar-refresh indicators |
| `frame_volume_trace_seconds` | Volume tracing after preparation |
| `frame_volume_exchange_seconds` | MPI opaque-limit broadcast and interval packet gathering, including wait/allocation |
| `frame_volume_composite_seconds` | Serial/root segment sorting and blending; zero on nonroot MPI ranks |
| `frame_volume_buffer_bytes` | Accounted segment/packet vectors, excluding full tracing scratch |

Byte metrics exclude allocator overhead, source scene objects, field-owned
axis/mask revision signatures, and internal device/MPI/sort allocations. Working
and cache byte estimates must not be added and presented as measured peak RSS.
The benchmark separately records `process_peak_rss_bytes` using getrusage
(macOS bytes, Linux KiB converted to bytes; zero on unsupported platforms).
RSS covers the whole process, including references, tracing, and previous cases;
it is a high-water mark, not coverage-only memory. Timings/storage report the
maximum per rank; candidate work also reports a sum. Phase maxima need not add
up because different ranks can supply each maximum.

## Permanent benchmark and regression

`UnitTestANARIAMRScalability_1`, `_2`, and `_3` render three nested AMR levels with
8, 16, and 24 cells per axis per level. Local partitions include duplicate ghost
halos. The 16x12 benchmark image keeps the existing CPU tracing cost manageable;
independent native-hex references verify float color/depth and hit masks.
Coordinate generation uses consistent double arithmetic before Float32 conversion
so the exact quarter/half boundaries coincide.

Each size measures a cold frame, unchanged warm frame, and scalar update. The
8-cube case also changes and restores the parent ghost mask on only the last
rank. Every rank must rebuild after that remote change. Additional persistent
instance checks test identical-transform reuse, rotation/nonuniform-scale
invalidation, warm transformed reuse, and restoration against baked references.
Warm/scalar phases assert zero descriptor receives and candidate work. The normal
96x72 automatic/explicit AMR suite retains sparse holes, ghost fallback,
coordinate/group/level updates, partial coverage rejection, and error recovery.

```sh
cmake --build /private/tmp/viskores-anari-depth \
  --target UnitTests_viskores_interop_anari_testing UnitTests_viskores_rendering_testing
cmake --build /private/tmp/viskores-anari-mpi-milestone \
  --target UnitTests_viskores_interop_anari_testing_mpi
ctest --test-dir /private/tmp/viskores-anari-mpi-milestone --output-on-failure \
  -R '^UnitTestANARIAMRScalability_[123]$'
```

Benchmark artifacts are written under
`<mpi-build>/interop/anari/amr-scalability/n{1,2,3}/`: paired color/depth PNGs,
raw `.rgba32f`/`.depth32f` channels, and phase metric text files. The private
`--amr-benchmark` mode also runs the same scene measurements without cache
assertions for instrumented pre-optimization baselines. Default CTest cases use
`--amr-cache-checks` and enforce cache behavior.

## Local qualification

Release/Serial CPU builds on the local Mac, ANARI SDK 0.16 and MPICH 5.0.0.
These are single-run measurements, not statistical performance guarantees.
The baseline is the same physical benchmark fixture with the previous
per-frame pairwise/all-gather implementation plus measurement instrumentation.
No unrelated workload ran alongside either timed benchmark batch.

24 cells per axis per level (41,472 source cells total), slowest rank:

| Ranks | Cold preparation before / after (ms) | Warm after (ms) | Scalar refresh after (ms) | Cold frame before / after (s) |
| --- | --- | --- | --- | --- |
| 1 | 1227.82 / 6.32 | 0.0037 | 0.0695 | 7.703 / 6.342 |
| 2 | 653.04 / 28.05 | 0.0058 | 0.1435 | 3.863 / 3.226 |
| 3 | 445.07 / 19.54 | 0.0870 | 0.1311 | 2.777 / 2.363 |

Memory below uses decimal MB and reports maximum per rank. The RSS column
uses the scalar phase, after all three 24-cube measured renders; it includes
previous reference renders and cannot isolate coverage memory.

| Ranks | Cold working estimate before / after (MB) | Persistent cache (MB) | Process peak RSS before / after (MB) |
| --- | --- | --- | --- |
| 1 | 11.30 / 5.24 | 4.59 | 92.29 / 92.54 |
| 2 | 8.14 / 2.62 | 2.31 | 91.03 / 90.11 |
| 3 | 6.78 / 1.68 | 1.74 | 96.06 / 95.37 |

Cold aggregate leaf comparisons fall from about 1.72 billion to 82,944 /
82,944 / 129,024 for 1/2/3 ranks. Maximum received coverage descriptors fall from
41,472 cell records to 3 / 3 / 7 block records. Warm frames receive no coverage
descriptors, test no candidates, and allocate no accounted coverage scratch.
Scalar refresh uses about 0.207 / 0.104 / 0.071 MB of accounted scratch.

Cold frame time improves about 15–18%; after optimization, volume tracing
takes 6.335 / 3.195 / 2.340 seconds. Per-rank phase maxima cannot be summed.
These results identify tracing as the next bottleneck rather than demonstrating
that coverage speedup translates directly into equal frame speedup.

Raw before/after metrics, logs, float buffers, PNGs, source snapshots, CSV, and
comparison sheets are preserved in the local artifact directory
`/Users/dpn/.codex/visualizations/2026/12/17/01a2848b-7b6a-77e3-acb1-ce9f25653121/anari-amr-scalability`.


Twenty selected checks passed in the MPI-disabled build (including source
installation and connectivity tracing), and 23 existing selected MPI-build
checks passed. The three new 1/2/3-rank scalability checks also passed.
All 33 benchmark scene color/depth float outputs are byte-identical to the
instrumented pre-optimization baseline; their paired reference PNGs also match.
The full automatic-AMR suite saves 356 scene comparisons / 1,424 PNGs. All actual
PNGs equal their reference; maximum float color difference is 5.96046e-8, depth
and finite-hit masks match exactly. No Ascent code was changed.

The next performance investigation should target repeated native volume tracing
and acceleration construction, now the dominant cost. Larger block counts,
sparse masks, larger rank counts, and GPU behavior need separate qualification.
Partial-cell cutting, oblique/unstructured automatic AMR, general overlapping
media, and scalable image transport remain future work. `vtkh_batch_10` /
`point_batch_10`, annotations, lights, and broader Blueprint encodings remain
explicitly deferred.
