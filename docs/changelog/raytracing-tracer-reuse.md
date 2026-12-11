## Make ray tracers safe to reuse

Ray tracing now clears cached state when replacing volume or energy data and
validates ray-buffer layouts before tracing. The general ray tracer also resets
its shape count when cleared and checks required rendering inputs before
dispatch. These changes prevent stale state from a prior dataset or frame from
being reused accidentally.
