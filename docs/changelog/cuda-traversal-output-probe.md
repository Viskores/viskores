# Verify CUDA traversal diagnostic output

Record ray limits and worklet checkpoints in a separate buffer. Run the
same device worklet with traversal disabled to verify that it can write
the trace output and read the supplied ray limits.
