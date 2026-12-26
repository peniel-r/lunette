// Everything on a canvas. compile.ps1 makes the .dxil files from this. The registers are those that SDL wants
#define LUNETTE_INSIDE
#include "lunette.hlsli"

struct Corner {
    float2 position : TEXCOORD0; // As Vertex in draw.h
    float2 place : TEXCOORD1;
    float2 half_size : TEXCOORD2;
    float2 edge : TEXCOORD3; // radius, line
    float2 part : TEXCOORD4;
    float4 color : TEXCOORD5;
};

cbuffer Canvas : register(b0, space1) {
    float2 canvas_size; // In pixels
};

LunettePixel vertex_main(Corner corner) {
    LunettePixel pixel;
    pixel.position  = float4(corner.position / canvas_size * float2(2, -2) + float2(-1, 1), 0, 1);
    pixel.place     = corner.place;
    pixel.half_size = corner.half_size;
    pixel.edge      = corner.edge;
    pixel.part      = corner.part;
    pixel.color     = corner.color;
    return pixel;
}

// With premultiplied alpha, as the pictures have it
float4 pixel_main(LunettePixel pixel) : SV_Target0 {
    float4 color = float4(pixel.color.rgb * pixel.color.a, pixel.color.a);
    return lunette_picture.Sample(lunette_sampler, pixel.part) * color * lunette_coverage(pixel);
}
