# Composite ANARI volumes in per-pixel depth order

Render multiple volumes against opaque surface depth into separate transparent
buffers, sort their per-pixel contributions by entry distance, and composite
front to back. Resolve equal-entry ties canonically so group, instance and
volume enumeration do not change output. Preserve the single-volume path.

Promote the colored-volume ordering diagnostic to a numerical regression and
cover group/instance reversal, three-volume permutations, perspective and
orthographic views, entry-depth ties and opaque surface clipping. Multiple
volumes require temporary storage proportional to pixels times volumes; joint
integration of physically overlapping media remains separate work.
