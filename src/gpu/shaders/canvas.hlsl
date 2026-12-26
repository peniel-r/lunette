// Everything on a canvas. compile.ps1 makes the .dxil files from this. The registers are those that SDL wants
struct Corner {
    float2 position : TEXCOORD0; // As Vertex in draw.h
    float2 place : TEXCOORD1;
    float2 half_size : TEXCOORD2;
    float2 edge : TEXCOORD3; // radius, line
    float2 part : TEXCOORD4;
    float4 color : TEXCOORD5;
};

struct Pixel {
    float4 position : SV_Position;
    float2 place : TEXCOORD0;
    nointerpolation float2 half_size : TEXCOORD1;
    nointerpolation float2 edge : TEXCOORD2;
    float2 part : TEXCOORD3;
    nointerpolation float4 color : TEXCOORD4;
};

cbuffer Canvas : register(b0, space1) {
    float2 canvas_size; // In pixels
};

Texture2D picture : register(t0, space2);
SamplerState picture_sampler : register(s0, space2);

Pixel vertex_main(Corner corner) {
    Pixel pixel;
    pixel.position  = float4(corner.position / canvas_size * float2(2, -2) + float2(-1, 1), 0, 1);
    pixel.place     = corner.place;
    pixel.half_size = corner.half_size;
    pixel.edge      = corner.edge;
    pixel.part      = corner.part;
    pixel.color     = corner.color;
    return pixel;
}

// How much of this pixel a rectangle covers. `x` and `y`: how the place changes from one pixel to the next
float cover(float2 place, float2 half_size, float radius, float2 x, float2 y) {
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

float coverage(Pixel pixel) {
    float2 x = ddx(pixel.place), y = ddy(pixel.place);
    if (pixel.half_size.x < 0) {
        return pixel.place.x; // A polygon
    }
    float  radius  = pixel.edge.x, edge = pixel.edge.y;
    float  covered = cover(pixel.place, pixel.half_size, radius, x, y);
    float2 inner   = pixel.half_size - edge;
    if (edge > 0 && all(inner > 0)) {
        covered -= cover(pixel.place, inner, max(radius - edge, 0), x, y);
    }
    return saturate(covered);
}

// With premultiplied alpha
float4 pixel_main(Pixel pixel) : SV_Target0 {
    float4 color = float4(pixel.color.rgb * pixel.color.a, pixel.color.a);
    return picture.Sample(picture_sampler, pixel.part) * color * coverage(pixel);
}
