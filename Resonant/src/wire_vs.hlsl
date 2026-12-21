// Homogeneous (x, y, w), projected in double precision before upload.
struct Wire
{
    float3 center;
    float3 axes[3];
    uint color;
};

StructuredBuffer<Wire> wires : register(t0);

cbuffer WireView : register(b0)
{
    float2 halfScreen;
    float scale;
    uint lines;
};

[RootSignature("RootConstants(num32BitConstants=4, b0), SRV(t0)")]
float4 main(uint vertex : SV_VertexID, uint instance : SV_InstanceID,
    out float4 tint : COLOR, out float3 stroke : TEXCOORD) : SV_Position
{
    uint index = instance;

    if (instance >= lines)
        index = lines + (instance - lines) / 12;

    Wire wire = wires[index];
    tint = ((wire.color >> uint4(0, 8, 16, 24)) & 255) / 255.0;
    float3 start = wire.center;
    float3 end = wire.axes[0];
    float width = scale;
    float outline = 0;

    if (instance >= lines)
    {
        // Four parallel edges per axis, one triangle strip per edge.
        uint edge = (instance - lines) % 12;
        uint axis = edge / 4;
        float3 middle = wire.center + wire.axes[(axis + 1) % 3] * (2.0 * (edge & 1) - 1.0)
                                    + wire.axes[(axis + 2) % 3] * ((edge & 2) - 1.0);
        start = middle - wire.axes[axis];
        end = middle + wire.axes[axis];
        width = 1.3 * scale;
        outline = 3.0 * scale;

        if (tint.a == 1)
        {
            width = 2.5 * scale;
            outline = 5.0 * scale;
        }
    }

    // Clip at the eye before dividing by w. The rasterizer clips the viewport.
    float nearW = 0.03;
    stroke = 0;

    if (max(start.z, end.z) < nearW)
        return float4(0, 0, 0, 1);

    if (start.z < nearW)
        start = lerp(start, end, (nearW - start.z) / (end.z - start.z));

    if (end.z < nearW)
        end = lerp(end, start, (nearW - end.z) / (start.z - end.z));

    float2 from = start.xy * halfScreen / start.z;
    float2 to = end.xy * halfScreen / end.z;
    float2 delta = to - from;
    float2 normal = float2(delta.y, -delta.x) * rsqrt(max(dot(delta, delta), 1e-12));
    float radius = max(width, outline) * 0.5 + 0.5;
    float offset = (2.0 * (vertex & 1) - 1.0) * radius;
    float2 pixel = lerp(from, to, vertex >> 1) + normal * offset + float2(0.5, -0.5);
    stroke = float3(offset, width * 0.5 + 0.5, outline * 0.5);
    return float4(pixel / halfScreen, 0, 1);
}
