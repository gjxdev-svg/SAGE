// 2D sprite batch. The camera is a 2x3 affine map (two float4 rows, see Camera2D::GetAffine), so there is no
// matrix layout to get wrong between GLM and Slang. Same binding convention as Textured.slang.
// Vertex colors are authored as sRGB and converted to linear (the swapchain and RGBA8_sRGB textures are sRGB).

struct Camera
{
    float4 row0;
    float4 row1;
};

[[vk::binding(0, 0)]]  ConstantBuffer<Camera> gCamera;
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
    float x = dot(gCamera.row0.xy, input.position) + gCamera.row0.z;
    float y = dot(gCamera.row1.xy, input.position) + gCamera.row1.z;
    output.position = float4(x, y, 0.0, 1.0);
    output.uv       = input.uv;
    output.color    = float4(srgbToLinear(input.color.rgb), input.color.a);
    return output;
}

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target
{
    return input.color * gTexture.Sample(gSampler, input.uv);
}
