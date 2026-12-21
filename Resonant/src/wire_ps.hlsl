// Composite the anti-aliased stroke over its outline in one premultiplied pass.
float4 main(float4 position : SV_Position, float4 tint : COLOR, float3 stroke : TEXCOORD) : SV_Target
{
    float3 edgeTint = float3(7, 18, 27) / 255.0;
    float distance = abs(stroke.x);
    float ink = saturate(stroke.y - distance) * tint.a;
    float border = 0;

    if (stroke.z > 0)
        border = saturate(stroke.z + 0.5 - distance) * tint.a * 0.5 * (1 - ink);

    return float4(tint.rgb * ink + edgeTint * border, ink + border);
}
