## Render 3D images and lines through pixel centers

The rays of a 3D camera now pass through the centers of the pixels, as the
rays of a 2D camera already did, instead of through their lower left corners.
Wireframes, quad glyphs, the lines of annotations, and the depths of an
existing canvas now use the pixel centers, too. This shifts ray traced 3D
images and all lines by half a pixel.
