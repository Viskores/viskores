# Correct opaque matte materials and triangle attribute colors

Initialize matte parameters when the object is constructed, so a default
material committed without explicit parameters renders as opaque gray instead
of depending on uninitialized state. Read opacity attribute names from the
opacity parameter. Opaque materials ignore opacity parameters and alpha from
RGBA colors/samplers. Sampler color maps are copied before adjusting alpha, so
shared sampler state is preserved.

The ANARI triangle adapter now supports direct Float32 RGB/RGBA color and
attribute0..3 fields selected by an opaque matte material. Vertex attributes
take precedence over primitive attributes; vertex colors use barycentric
interpolation and primitive colors remain cell-constant. Reuse the triangle
tracer's white-material shading and apply the direct color at each hit, without
changing the public ray-tracing API. Missing, unsupported, or incorrectly sized
attributes issue a diagnostic and use the constant material fallback.

This direct-color path is limited to opaque triangle surfaces. Other geometry
types, face-varying/uniform attributes, other component encodings, opacity
samplers, and general blended/masked surface rendering remain separate work.
MatteMaterial.cpp is moved to the device-source list for its portable alpha
conversion worklet.

UnitTestANARIRenderImages adds 13 numerical/image cases, including default and
constant materials, vertex/primitive RGB/RGBA, shared vertices, attribute
precedence, named attributes, opaque samplers, missing attributes, and short
arrays. Raw colors are compared with analytically interpolated colors under
the same white-material lighting reference, and all hit depths must agree.
Color and depth PNGs are saved as material-<case>-color/depth.png alongside the
camera/volume images.
