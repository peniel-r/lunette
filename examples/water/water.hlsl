// Water at night. src/gpu/shaders/compile.ps1 makes water.dxil from this
#include "lunette.hlsli"

static const int DROPS = 4;

// How high the water is, and how it slopes
float wave(float2 place, float2 direction, float length, float speed) {
    return sin(dot(place, normalize(direction)) / length + value(0) * speed);
}

float height(float2 place) {
    float sum = wave(place, float2(1, 0.3), 23, 1.1) + 0.6 * wave(place, float2(-0.4, 1), 13, 1.7) +
                0.4 * wave(place, float2(0.9, -1), 7, 2.3);
    for (int i = 0; i < DROPS; i++) { // Rings that grow around the places that were clicked
        float2 drop = float2(value(3 + i * 3), value(4 + i * 3));
        float  age  = value(5 + i * 3);
        float  far  = distance(place, drop) - age * 90;
        sum += age > 0 ? 5 * sin(far / 5) * exp(-far * far / 500 - age * 1.2) : 0;
    }
    return sum;
}

float4 paint(Pixel pixel) {
    float2 size  = float2(value(1), value(2));
    float2 place = pixel.position;
    float  here  = height(place);
    float2 slope = float2(height(place + float2(1, 0)), height(place + float2(0, 1))) - here;

    float  far   = pixel.place.y;
    float3 color = lerp(float3(0.02, 0.07, 0.15), float3(0.04, 0.22, 0.32), far) + slope.y * float3(0.10, 0.20, 0.25);
    // The moon stands above the middle, and each slope shows another part of it
    float2 mirror = float2((place.x + slope.x * 160) / size.x - 0.5, far + slope.y * 0.6);
    float  moon   = exp(-mirror.x * mirror.x * 90) * smoothstep(0.25, 0.9, 0.5 + slope.y * 2);
    return float4(color + moon * float3(1.0, 0.93, 0.75), 1) * pixel.color;
}
