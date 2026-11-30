## Fix the orientation of contour triangles from wedges and pyramids

The contour filter wound the triangles it generated from wedge and pyramid
cells the opposite way from those of tetrahedra and hexahedra, and so against
the normals it computes from the field gradient. All four shapes now orient
their triangles the same way, with the right-hand normal pointing towards
larger field values.
