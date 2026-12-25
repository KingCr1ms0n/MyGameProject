// Stage 5 PBR material: Cook-Torrance GGX metallic-roughness workflow.
// Uses row-major matrices and row vectors to match Aether::Math::Matrix4x4.
// Environment Map / IBL / Normal Mapping / Shadow Mapping are later Stage 5 tasks;
// the ambient term below is a deliberate diffuse-only placeholder, not an IBL approximation.

static const float PI = 3.14159265359f;

cbuffer FrameConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_LightDirection; // direction the light travels (toward the scene)
    float4 g_CameraPosition;
    float4 g_LightColor;     // rgb radiance * intensity
    float4 g_AmbientLight;   // rgb diffuse ambient irradiance
};

cbuffer ObjectConstants : register(b1)
{
    row_major float4x4 g_Model;
    row_major float4x4 g_NormalMatrix;
    float4 g_BaseColor;      // per-object tint
};

cbuffer PBRMaterialConstants : register(b2)
{
    float4 g_BaseColorFactor; // linear albedo / metallic F0 tint
    float4 g_PBRParams;       // x=Metallic, y=Roughness, z=AO, w=EmissiveIntensity
    float4 g_EmissiveColor;   // linear emissive rgb
};

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float4 Color    : COLOR;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float3 Normal   : NORMAL;
    float4 Color    : COLOR;
    float3 WorldPos : WORLDPOS;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float4 worldPos = mul(float4(input.Position, 1.0f), g_Model);
    output.Position = mul(worldPos, g_ViewProjection);
    output.WorldPos = worldPos.xyz;
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), g_NormalMatrix).xyz);
    output.Color = input.Color;
    return output;
}

// Trowbridge-Reitz GGX normal distribution function.
float DistributionGGX(float NdotH, float roughness)
{
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    return a2 / max(PI * denom * denom, 1e-5f);
}

// Schlick-GGX geometry term for a single direction.
float GeometrySchlickGGX(float NdotX, float roughness)
{
    const float r = roughness + 1.0f;
    const float k = (r * r) / 8.0f;
    return NdotX / max(NdotX * (1.0f - k) + k, 1e-5f);
}

// Smith geometry occlusion combining view and light directions.
float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    return GeometrySchlickGGX(NdotV, roughness) *
           GeometrySchlickGGX(NdotL, roughness);
}

// Schlick Fresnel approximation.
float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(saturate(1.0f - cosTheta), 5.0f);
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const float3 N = normalize(input.Normal);
    const float3 V = normalize(g_CameraPosition.xyz - input.WorldPos);
    const float3 L = normalize(-g_LightDirection.xyz);
    const float3 H = normalize(V + L);

    const float3 albedo = g_BaseColorFactor.rgb * g_BaseColor.rgb * input.Color.rgb;
    const float metallic = saturate(g_PBRParams.x);
    const float roughness = clamp(g_PBRParams.y, 0.045f, 1.0f);
    const float ao = saturate(g_PBRParams.z);

    // Dielectrics reflect ~4% at normal incidence; metals tint F0 with albedo.
    const float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);

    const float NdotV = max(dot(N, V), 0.0f);
    const float NdotL = max(dot(N, L), 0.0f);
    const float NdotH = max(dot(N, H), 0.0f);
    const float HdotV = max(dot(H, V), 0.0f);

    const float D = DistributionGGX(NdotH, roughness);
    const float G = GeometrySmith(NdotV, NdotL, roughness);
    const float3 F = FresnelSchlick(HdotV, F0);

    const float3 numerator = D * G * F;
    const float denominator = max(4.0f * NdotV * NdotL, 1e-4f);
    const float3 specular = numerator / denominator;

    const float3 kD = (1.0f - F) * (1.0f - metallic);
    const float3 diffuse = kD * albedo / PI;

    const float3 radiance = g_LightColor.rgb;
    const float3 direct = (diffuse + specular) * radiance * NdotL;

    // Diffuse-only ambient placeholder: metals have no diffuse component, so
    // their environment response stays black until IBL is implemented.
    const float3 ambient = g_AmbientLight.rgb * albedo * ao * (1.0f - metallic);
    const float3 emissive = g_EmissiveColor.rgb * g_PBRParams.w;

    return float4(saturate(direct + ambient + emissive),
                  g_BaseColorFactor.a * g_BaseColor.a * input.Color.a);
}
