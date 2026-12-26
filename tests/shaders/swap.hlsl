// Red becomes blue, and blue red
#include "lunette.hlsli"

float4 paint(Pixel pixel) {
    return (pixel.color * picture(pixel.place)).bgra;
}
