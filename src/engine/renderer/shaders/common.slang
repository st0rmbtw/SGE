struct PerView
{
    float4x4 View;
    float4x4 Projection;
    float4x4 ViewProjection;
    float4x4 InvViewProjection;
    float2 CameraPosition;
    uint2 ViewportSize;
};

float4 UnpackRGBA8Unorm(uint packed)
{
    uint4 bytes = uint4(
        packed & 0xFF,
        (packed >> 8) & 0xFF,
        (packed >> 16) & 0xFF,
        (packed >> 24) & 0xFF
    );
    return float4(bytes) / 255.0;
}

float3 UnpackR11G11B10Float(uint packed)
{
    float r = f16tof32((packed << 4)  & 0x7FF0);
    float g = f16tof32((packed >> 7)  & 0x7FF0);
    float b = f16tof32((packed >> 17) & 0x7FE0);
    return float3(r, g, b);
}