# ANARI AMR coverage scalability

Automatic regular/rectilinear AMR coverage now certifies dense retained Cartesian
blocks as exact coverage boxes, prunes candidates with a double-precision host
spatial hierarchy, and selectively exchanges relevant MPI coverage records.
A frame-owned cache reuses unchanged coverage/native geometry and refreshes only
scalars when possible. Geometry, ghost, transform, or hierarchy changes invalidate
coverage collectively without modifying source fields.

Existing Logger diagnostics expose preparation/tracing/exchange/compositing
phase times and accounted storage. Permanent 1/2/3-rank scalability tests record
process peak RSS, save color/depth PNG and raw-float comparisons, and verify cold,
warm, scalar-only, remote-mask, and transform updates. Existing AMR semantics
and public ANARI parameters are unchanged.

See [measurements, commands, and limits](../development/anari-amr-scalability.md).
