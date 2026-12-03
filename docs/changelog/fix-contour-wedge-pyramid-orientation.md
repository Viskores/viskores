## Fix the orientation of contour triangles from wedges and pyramids

The contour filter wound the triangles it generated from wedge and pyramid
cells the opposite way from those of tetrahedra and hexahedra, and so against
the normals it computes from the field gradient. All four shapes now orient
their triangles the same way, with the right-hand normal pointing towards
larger field values.

For wedges this holds with the point order in which the right-hand normal of
the triangle (0, 1, 2) points into the cell, toward the triangle (3, 4, 5). A
data set that still lists its wedge points in the opposite order gets contour
triangles wound the opposite way from the other shapes.
