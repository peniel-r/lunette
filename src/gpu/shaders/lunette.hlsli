// For shaders of apps, which give what an app draws other colors. Include this file and write
//
//     float4 paint(Pixel pixel) {
//         return pixel.color * picture(pixel.place);
//     }
//
// which draws everything as if there were no shader. Then compile it with dxc.exe of the Windows SDK:
//
//     dxc -T ps_6_0 -E main -O3 -Fo wave.dxil wave.hlsl

struct Pixel {
    float4 color;    // That the app has given. Red, green, blue, and how much is seen, 0 to 1
    float2 place;    // From (0, 0), left at the top, to (1, 1) in the shape, or in the whole picture
    float2 position; // In the canvas, in its units
};

float value(int index); // One of the 16 numbers that Painter:shader has, from 0
float4 picture(float2 place); // The picture or text that is drawn. Shapes are white everywhere

// ---- What Lunette does with it

struct LunettePixel {
    float4 position : SV_Position;
    float2 place : TEXCOORD0;
    nointerpolation float2 half_size : TEXCOORD1;
    nointerpolation float2 edge : TEXCOORD2; // radius, line
    float2 part : TEXCOORD3;
    nointerpolation float4 color : TEXCOORD4;
};

Texture2D lunette_picture : register(t0, space2);
SamplerState lunette_sampler : register(s0, space2);

cbuffer LunetteValues : register(b0, space3) {
    float4 lunette_values[4];
    float lunette_scale; // Pixels for each unit
};

float value(int index) {
    return lunette_values[index / 4][index % 4];
}

float4 picture(float2 place) {
    float4 color = lunette_picture.Sample(lunette_sampler, place);
    return color.a > 0 ? float4(color.rgb / color.a, color.a) : 0;
}

// How much of this pixel a rectangle covers. `x` and `y`: how the place changes from one pixel to the next
float lunette_cover(float2 place, float2 half_size, float radius, float2 x, float2 y) {
    float2 unit = max(float2(length(float2(x.x, y.x)), length(float2(x.y, y.y))), 1e-9); // One pixel, in both directions
    float2 most = min(1, 2 * half_size / unit);
    if (radius <= 0) {
        float2 covered = clamp((half_size - abs(place)) / unit + 0.5, 0, most);
        return covered.x * covered.y;
    }
    // The distance to the edge, below 0 inside, and the direction in which it grows
    float2 corner    = abs(place) - half_size + radius;
    float  distance  = length(max(corner, 0)) + min(max(corner.x, corner.y), 0) - radius;
    float2 direction = all(corner > 0) ? normalize(corner) : corner.x > corner.y ? float2(1, 0) : float2(0, 1);
    direction *= sign(place);
    float change = max(length(float2(dot(direction, x), dot(direction, y))), 1e-9);
    return saturate(0.5 - distance / change) * most.x * most.y;
}

float lunette_coverage(LunettePixel pixel) {
    float2 x = ddx(pixel.place), y = ddy(pixel.place);
    if (pixel.half_size.x < 0) {
        return pixel.place.x; // A polygon
    }
    float  radius  = pixel.edge.x, edge = pixel.edge.y;
    float  covered = lunette_cover(pixel.place, pixel.half_size, radius, x, y);
    float2 inner   = pixel.half_size - edge;
    if (edge > 0 && all(inner > 0)) {
        covered -= lunette_cover(pixel.place, inner, max(radius - edge, 0), x, y);
    }
    return saturate(covered);
}

#ifndef LUNETTE_INSIDE
float4 paint(Pixel pixel);

float4 main(LunettePixel input) : SV_Target0 {
    Pixel pixel;
    pixel.color    = input.color;
    pixel.place    = input.part;
    pixel.position = input.position.xy / lunette_scale;
    float4 color   = saturate(paint(pixel));
    return float4(color.rgb * color.a, color.a) * lunette_coverage(input);
}
#endif
