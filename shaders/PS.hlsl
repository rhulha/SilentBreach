Texture2D mainTex : register(t0);
SamplerState mainSampler : register(s0);

struct PS_INPUT {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

float4 main(PS_INPUT input) : SV_TARGET {
    return mainTex.Sample(mainSampler, input.uv);
}
