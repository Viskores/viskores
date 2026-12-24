# Add Ascent-derived ANARI acceptance coverage

Add a dependency-free Viskores regression derived from Ascent's pinned two-domain
ray-tracer fixture, comparing point-field color, hit validity and camera distance
against native rendering and saving color/depth PNGs. Save the cell-field native
reference while explicitly deferring unsafe cell-associated mapper comparisons.

Add optional pinned Ascent acceptance instrumentation, paired execution and
float-buffer/image comparison tools. Record actual Ascent action/Blueprint runs,
the cell-field mapping blocker, and 2D, volume and mixed-scene discrepancies.
These tools do not install a production Ascent backend or add Ascent dependencies
to Viskores tests.
