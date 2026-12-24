# Preserve valid ray-tracing depth for ANARI output

Ray-tracing canvas writes no longer update depth for zero-alpha contributions
or invalid ray distances. Missed rays with finite traversal limits therefore
leave cleared camera distances at positive infinity and preserve earlier hits.
Camera distances are measured from the camera position to the intersection,
separately from projected canvas depth. The ANARI depth channel exposes these
camera distances.
