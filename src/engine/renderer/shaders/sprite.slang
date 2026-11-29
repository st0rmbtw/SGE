#include "common.slang"

[vk::binding(2)]
cbuffer GlobalUniformBuffer : register( b2 )
{
    GlobalUniforms uniforms;
};

struct VSInput
{
    float2 position : Position;

    float4 i_rotation : I_Rotation;
    float4 i_uv_offset_scale : I_UvOffsetScale;
    float3 i_position : I_Position;
    float2 i_size : I_Size;
    float2 i_offset : I_Offset;
    float i_outline_thickness : I_OutlineThickness;
    uint i_color : I_Color;
    uint i_outline_color : I_OutlineColor;
    uint i_opacities : I_Opacities; // Sprite opacity and outline opacity packed
    uint i_flags : I_Flags;
};

struct VSOutput
{
    float4 position : SV_Position;
    nointerpolation float4 color : Color;
    nointerpolation float4 outline_color : OutlineColor;
    float2 uv : UV;
    nointerpolation float outline_thickness : OutlineThickness;
};

static const uint FLAG_UI = 1 << 0;

[shader("vertex")]
VSOutput VS(VSInput inp)
{
    let qxx = inp.i_rotation.x * inp.i_rotation.x;
    let qyy = inp.i_rotation.y * inp.i_rotation.y;
    let qzz = inp.i_rotation.z * inp.i_rotation.z;
    let qxz = inp.i_rotation.x * inp.i_rotation.z;
    let qxy = inp.i_rotation.x * inp.i_rotation.y;
    let qyz = inp.i_rotation.y * inp.i_rotation.z;
    let qwx = inp.i_rotation.w * inp.i_rotation.x;
    let qwy = inp.i_rotation.w * inp.i_rotation.y;
    let qwz = inp.i_rotation.w * inp.i_rotation.z;

    let rotation_matrix = float4x4(
        float4(1.0 - 2.0 * (qyy + qzz), 2.0 * (qxy - qwz)      , 2.0 * (qxz + qwy)      , 0.0),
        float4(2.0 * (qxy + qwz)      , 1.0 - 2.0 * (qxx + qzz), 2.0 * (qyz - qwx)      , 0.0),
        float4(2.0 * (qxz - qwy)      , 2.0 * (qyz + qwx)      , 1.0 - 2.0 * (qxx + qyy), 0.0),
        float4(0.0                    , 0.0                    , 0.0                    , 1.0)
    );

    var transform = float4x4(
        float4(1.0, 0.0, 0.0, inp.i_position.x),
        float4(0.0, 1.0, 0.0, inp.i_position.y),
        float4(0.0, 0.0, 1.0, 0.0),
        float4(0.0, 0.0, 0.0, 1.0)
    );

    transform = mul(transform, rotation_matrix);

    let offset = -inp.i_offset * inp.i_size;

    // translate
    transform[0][3] = transform[0][0] * offset[0] + transform[0][1] * offset[1] + transform[0][2] * 0.0 + transform[0][3];
    transform[1][3] = transform[1][0] * offset[0] + transform[1][1] * offset[1] + transform[1][2] * 0.0 + transform[1][3];
    transform[2][3] = transform[2][0] * offset[0] + transform[2][1] * offset[1] + transform[2][2] * 0.0 + transform[2][3];
    transform[3][3] = transform[3][0] * offset[0] + transform[3][1] * offset[1] + transform[3][2] * 0.0 + transform[3][3];

    //scale
    transform[0][0] = transform[0][0] * inp.i_size[0];
    transform[1][0] = transform[1][0] * inp.i_size[0];
    transform[2][0] = transform[2][0] * inp.i_size[0];
    transform[3][0] = transform[3][0] * inp.i_size[0];

    transform[0][1] = transform[0][1] * inp.i_size[1];
    transform[1][1] = transform[1][1] * inp.i_size[1];
    transform[2][1] = transform[2][1] * inp.i_size[1];
    transform[3][1] = transform[3][1] * inp.i_size[1];

    let opacity = f16tof32(inp.i_opacities & 0xFFFF);
    let outline_opacity = f16tof32((inp.i_opacities >> 16) & 0xFFFF);

    let is_ui = (inp.i_flags & FLAG_UI) == FLAG_UI;

    let mvp = mul(is_ui ? uniforms.screen_projection : uniforms.view_projection, transform);
    let uv_offset_scale = inp.i_uv_offset_scale;

    VSOutput outp;
    outp.position = mul(mvp, float4(inp.position, 0.0, 1.0));
    outp.position.z = inp.i_position.z;
    outp.uv = inp.position * uv_offset_scale.zw + uv_offset_scale.xy;
    outp.color = float4(UnpackR11G11B10Float(inp.i_color), opacity);
    outp.outline_color = float4(UnpackR11G11B10Float(inp.i_outline_color), outline_opacity);
    outp.outline_thickness = inp.i_outline_thickness;

	return outp;
}

[vk::binding(3)]
Texture2D Texture : register(t3);

[vk::binding(4)]
SamplerState Sampler : register(s4);

[shader("fragment")]
float4 PS(VSOutput inp) : SV_Target
{
    float4 color = inp.color;

    if (inp.outline_thickness > 0.0) {
        float outline = Texture.Sample(Sampler, inp.uv + float2(inp.outline_thickness, 0.0)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(-inp.outline_thickness, 0.0)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(0.0, inp.outline_thickness)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(0.0, -inp.outline_thickness)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(inp.outline_thickness, -inp.outline_thickness)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(-inp.outline_thickness, inp.outline_thickness)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(inp.outline_thickness, inp.outline_thickness)).a;
        outline += Texture.Sample(Sampler, inp.uv + float2(-inp.outline_thickness, -inp.outline_thickness)).a;
        outline = min(outline, 1.0);
        float4 c = Texture.Sample(Sampler, inp.uv);
        color = lerp(c, inp.outline_color, outline);
    } else {
        color = Texture.Sample(Sampler, inp.uv) * inp.color;
    }

    if (color.a <= 0.025f) discard;

    return color;
};
