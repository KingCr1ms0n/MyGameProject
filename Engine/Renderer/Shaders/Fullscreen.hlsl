// Stage 7 fullscreen triangle vertex shader (no vertex buffer required).
struct FullscreenVSOut
{
    float4 Position : SV_POSITION;
    float2 UV       : TEXCOORD;
};

FullscreenVSOut VSMain(uint vertexID : SV_VertexID)
{
    FullscreenVSOut output;
    const float2 p = float2((float)((vertexID << 1) & 2), (float)(vertexID & 2));
    output.Position = float4(p * 2.0f - 1.0f, 0.0f, 1.0f);
    output.UV = float2(p.x, 1.0f - p.y);
    return output;
}
