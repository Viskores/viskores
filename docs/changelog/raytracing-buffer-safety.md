## Validate ray-tracing channel buffer sizes

Ray-tracing channel buffers now validate channel counts and buffer sizes before
allocation or resize. They also reject invalid compaction inputs, and ray
resizing rejects negative sizes.
