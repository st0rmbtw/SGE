#include "common.slang"

[vk::binding(2)]
cbuffer GlobalUniformBuffer : register( b2 )
{
    GlobalUniforms uniforms;
};

struct VSInput
{
    float2 position : Position;

    float2 i_position : I_Position;
    float2 i_size : I_Size;
    float2 i_tex_size : I_TexSize;
    float2 i_uv : I_UV;
    uint i_color : I_Color;
    uint i_opacity_flags : I_OpacityFlags; // Packed opacity and flags (16 bits - opacity, 8 bits - flags)
};

struct VSOutput
{
    float4 position : SV_Position;

    float2 uv : UV;
    nointerpolation float4 color : Color;
};

static const uint FLAG_UI = 1 << 0;

[shader("vertex")]
VSOutput VS(VSInput inp)
{
    let flags = (inp.i_opacity_flags & 0xFF);
    let opacity = f16tof32((inp.i_opacity_flags >> 8) & 0xFFFF);

    let is_ui = (flags & FLAG_UI) == FLAG_UI;

    let mvp = is_ui ? uniforms.screen_projection : uniforms.view_projection;
    let position = inp.i_position + inp.position * inp.i_size;
    let uv = inp.i_uv + inp.position * inp.i_tex_size;

    VSOutput outp;
    outp.color = float4(UnpackR11G11B10Float(inp.i_color), opacity);
    outp.uv = uv;
    outp.position = mul(mvp, float4(position, 0.0, 1.0));
    outp.position.z = 1.0f;

	return outp;
}

[vk::binding(3)]
Texture2D Texture : register(t3);

[vk::binding(4)]
SamplerState Sampler : register(s4);

static const float GLYPH_CENTER = 0.5;
static const int SPREAD = 8;

[shader("fragment")]
float4 PS(VSOutput inp) : SV_Target
{
    let dist = Texture.SampleLevel(Sampler, inp.uv, 0).r * 2.0 - 1.0;

    let pixel_dist = dist * SPREAD;

    let width = fwidth(dist);
    let alpha = smoothstep(-width, width, dist);
    let color = float4(inp.color.rgb, inp.color.a * alpha);

    if (color.a <= 0.05f) discard;

    return color;
};
