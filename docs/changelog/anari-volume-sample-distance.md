# Allow volume sample-distance selection

Add the device-specific `viskores.sampleDistance` parameter to ANARI
`transferFunction1D` volumes. A positive value selects the ray-march interval;
an unset or nonpositive value keeps the existing bounds-diagonal/200 default.
This lets an Ascent adapter reproduce its configured global sample spacing
without changing the device's default rendering.
