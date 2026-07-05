cbuffer MatrixBuffer : register(b0) {
    float4x4 view;
    float4x4 projection;
};

cbuffer ModelBuffer : register(b1) {
    float4x4 model;
};

struct VS_INPUT {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
};

struct VS_OUTPUT {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

VS_OUTPUT main(VS_INPUT input) {
    VS_OUTPUT output;
    float4 localPos = float4(input.position, 1.0f);
    float4 worldPos = mul(localPos, model);
    float4 viewPos = mul(worldPos, view);
    float4 projPos = mul(viewPos, projection);
    output.position = projPos;
    output.uv = input.uv;
    return output;
}
