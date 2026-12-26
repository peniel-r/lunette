// Shows three of the numbers as a color, and in the right half where it is in the canvas
#include "lunette.hlsli"

float4 paint(Pixel pixel) {
    return pixel.place.x < 0.5 ? float4(value(0), value(5), value(15), 1) : float4(pixel.position / 100, 0, 1);
}
