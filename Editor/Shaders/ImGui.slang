// Dear ImGui through the RHI. Same binding convention as Textured.slang.
// ImGui colors are authored in sRGB; the swapchain is sRGB, so vertex colors are converted to linear.

struct Params
{
    float2 scale;
    float2 translate;
};

[[vk::binding(0, 0)]]  ConstantBuffer<Params> gParams;
[[vk::binding(16, 0)]] Texture2D<float4>      gTexture;
[[vk::binding(32, 0)]] SamplerState           gSampler;

struct VSInput
{
    float2 position : POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR;
};

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR;
};

float3 srgbToLinear(float3 c)
{
    return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);
}

[shader("vertex")]
VSOutput vertexMain(VSInput input)
{
    VSOutput output;
    output.position = float4(input.position * gParams.scale + gParams.translate, 0.0, 1.0);
    output.uv       = input.uv;
    output.color    = float4(srgbToLinear(input.color.rgb), input.color.a);
    return output;
}

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target
{
    return input.color * gTexture.Sample(gSampler, input.uv);
}
