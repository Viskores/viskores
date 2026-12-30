## Render 3D images and wireframes through pixel centers

The rays of a 3D camera now pass through the centers of the pixels, as the
rays of a 2D camera already did, instead of through their lower left corners.
Wireframes and the depths of an existing canvas now use the pixel centers,
too. This shifts ray traced 3D images and wireframes by half a pixel.
