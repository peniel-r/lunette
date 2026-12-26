// Wants a picture that Lunette does not have
Texture2D other : register(t7, space5);

float4 main(float4 position : SV_Position) : SV_Target0 {
    return other.Load(int3(position.xy, 0));
}
