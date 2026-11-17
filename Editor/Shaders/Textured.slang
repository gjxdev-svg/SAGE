// Textured quad. Shows the RHI binding convention:
//   Metal  : slot = declaration order within each kind (buffer(0), texture(0), sampler(0)).
//   Vulkan : [[vk::binding(slot, 0)]] for uniform buffers,
//            [[vk::binding(16 + slot, 0)]] for textures,
//            [[vk::binding(32 + slot, 0)]] for samplers.
// Slang ignores the vk attributes when compiling for Metal.

struct Params
{
    float2 scale;    // keeps the quad square when the window is resized
    float2 offset;
};

[[vk::binding(0, 0)]]  ConstantBuffer<Params> gParams;
[[vk::binding(16, 0)]] Texture2D<float4>      gTexture;
[[vk::binding(32, 0)]] SamplerState           gSampler;

struct VSInput
{
    float2 position : POSITION;
    float2 uv       : TEXCOORD0;
};

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertexMain(VSInput input)
{
    VSOutput output;
    output.position = float4(input.position * gParams.scale + gParams.offset, 0.0, 1.0);
    output.uv       = input.uv;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target
{
    return gTexture.Sample(gSampler, input.uv);
}
