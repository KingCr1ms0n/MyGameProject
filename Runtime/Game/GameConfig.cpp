#include "Game/GameConfig.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>
#include <windows.h>
#undef GetObject // wingdi.h defines GetObject -> GetObjectW

namespace Aether::Game
{

namespace
{

using Json = Scene::Serialization::JsonValue;

bool ParseBool(const Json* value, bool fallback)
{
    return value ? value->AsBool(fallback) : fallback;
}

float ParseFloat(const Json* value, float fallback)
{
    return value ? value->AsFloat(fallback) : fallback;
}

int32_t ParseInt(const Json* value, int32_t fallback)
{
    return value ? value->AsInt(fallback) : fallback;
}

uint32_t ParseUint32(const Json* value, uint32_t fallback, uint32_t minValue,
                     uint32_t maxValue)
{
    const int32_t parsed = ParseInt(value, static_cast<int32_t>(fallback));
    return parsed < static_cast<int32_t>(minValue)
        ? minValue
        : (parsed > static_cast<int32_t>(maxValue)
            ? maxValue : static_cast<uint32_t>(parsed));
}

std::string ParseString(const Json* value, const std::string& fallback)
{
    return value && value->IsString() ? value->AsString() : fallback;
}

std::string ToUpperAscii(std::string_view text)
{
    std::string result(text);
    for (char& c : result)
    {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return result;
}

int32_t ParseDebugViewMode(std::string_view text)
{
    const std::string key = ToUpperAscii(text);
    if (key == "NORMALWS" || key == "WORLDNORMAL" || key == "2") return 2;
    if (key == "NORMAL" || key == "FINAL" || key == "0") return 0;
    if (key == "ALBEDO" || key == "1") return 1;
    if (key == "ROUGHNESS" || key == "3") return 3;
    if (key == "METALLIC" || key == "4") return 4;
    if (key == "AO" || key == "AMBIENTOCCLUSION" || key == "5") return 5;
    if (key == "SHADOW" || key == "6") return 6;
    if (key == "DEPTH" || key == "7") return 7;
    if (key == "HDR" || key == "HDRSCENE" || key == "8") return 8;
    if (key == "TONEMAP" || key == "TONEMAPPING" || key == "9") return 9;
    if (key == "FOG" || key == "10") return 10;
    return std::clamp(std::atoi(std::string(text).c_str()), 0, 10);
}

bool ParseBoolToken(std::string_view text, bool& outValue)
{
    const std::string token = ToUpperAscii(text);
    if (token == "1" || token == "TRUE" || token == "ON" || token == "YES")
    {
        outValue = true;
        return true;
    }
    if (token == "0" || token == "FALSE" || token == "OFF" || token == "NO")
    {
        outValue = false;
        return true;
    }
    return false;
}

bool ParseEffectOverride(std::string_view token, std::string_view prefix,
                         bool& outValue)
{
    if (token.rfind(prefix, 0) != 0) return false;
    return ParseBoolToken(token.substr(prefix.size()), outValue);
}

// Split a command line on whitespace, tolerating double-quoted values.
std::vector<std::string> SplitArguments(std::string_view commandLine)
{
    std::vector<std::string> tokens;
    std::string current;
    bool inQuotes = false;
    for (char c : commandLine)
    {
        if (c == '"')
        {
            inQuotes = !inQuotes;
            continue;
        }
        if (!inQuotes && std::isspace(static_cast<unsigned char>(c)))
        {
            if (!current.empty())
            {
                tokens.push_back(current);
                current.clear();
            }
            continue;
        }
        current.push_back(c);
    }
    if (!current.empty())
    {
        tokens.push_back(current);
    }
    return tokens;
}

} // namespace

void RenderConfig::ApplyQualityPreset(std::string_view preset)
{
    const std::string key = ToUpperAscii(preset);
    const bool low = key == "LOW";
    const bool medium = key == "MEDIUM";
    const bool cinematic = key == "CINEMATIC";
    QualityPreset = low ? "Low" : medium ? "Medium" : cinematic ? "Cinematic" : "High";

    // M6-04: presets control quality/effect switches only. Artistic values
    // (exposure, tone mapping, fog colour/density) stay project-authored so
    // switching quality never changes the M6-03 clear daytime baseline.
    SSAOEnabled = !low;
    BloomEnabled = !low;
    TAAEnabled = !low;
    ContactShadowsEnabled = !low;
    PointLightShadowsEnabled = !low && !medium;
    VolumetricFogEnabled = cinematic;
    MotionBlurEnabled = cinematic;
    DepthOfFieldEnabled = cinematic;
    SunShaftsEnabled = cinematic;
    VolumetricShaftsEnabled = cinematic;
    CascadeCount = low ? 2 : medium ? 3 : 4;
    CascadeResolution = (low || medium) ? 1024 : 2048;
    FogStepCount = low ? 8 : medium ? 12 : cinematic ? 24 : 16;
    PCSSMaxPenumbraTexels = low ? 0.0f : medium ? 1.5f : 3.5f;
    VrsEnabled = false;
    VrsQuality = low ? 2u : medium ? 1u : 0u;
    VirtualTextureEnabled = false;
}

uint32_t InputActionMap::KeyFromName(std::string_view name)
{
    const std::string upper = ToUpperAscii(name);
    if (upper.empty())
    {
        return 0;
    }
    if (upper.size() == 1)
    {
        if (upper[0] >= 'A' && upper[0] <= 'Z')
        {
            return static_cast<uint32_t>(upper[0]);
        }
        if (upper[0] >= '0' && upper[0] <= '9')
        {
            return static_cast<uint32_t>(upper[0]);
        }
    }
    if (upper.rfind("MOUSE", 0) == 0)
    {
        const std::string digits = upper.substr(5);
        char* end = nullptr;
        const long value = std::strtol(digits.c_str(), &end, 10);
        if (end && *end == '\0' && value >= 0 && value < 8)
        {
            return kMouseBase + static_cast<uint32_t>(value);
        }
        return 0;
    }
    static const std::map<std::string, uint32_t> kNamedKeys = {
        { "SPACE", VK_SPACE },
        { "ENTER", VK_RETURN },
        { "ESC", VK_ESCAPE },
        { "ESCAPE", VK_ESCAPE },
        { "TAB", VK_TAB },
        { "SHIFT", VK_SHIFT },
        { "LEFTSHIFT", VK_LSHIFT },
        { "RIGHTSHIFT", VK_RSHIFT },
        { "CTRL", VK_CONTROL },
        { "LEFTCTRL", VK_LCONTROL },
        { "ALT", VK_MENU },
        { "UP", VK_UP },
        { "DOWN", VK_DOWN },
        { "LEFT", VK_LEFT },
        { "RIGHT", VK_RIGHT },
        { "F1", VK_F1 }, { "F2", VK_F2 }, { "F3", VK_F3 }, { "F4", VK_F4 },
        { "F5", VK_F5 }, { "F6", VK_F6 }, { "F7", VK_F7 }, { "F8", VK_F8 },
        { "F9", VK_F9 }, { "F10", VK_F10 }, { "F11", VK_F11 }, { "F12", VK_F12 }
    };
    const auto it = kNamedKeys.find(upper);
    return it != kNamedKeys.end() ? it->second : 0;
}

std::string InputActionMap::NameFromKey(uint32_t code)
{
    if (code >= kMouseBase && code < kMouseBase + 8)
    {
        return "Mouse" + std::to_string(code - kMouseBase);
    }
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
    {
        return std::string(1, static_cast<char>(code));
    }
    static const std::map<uint32_t, std::string> kNamedKeys = {
        { VK_SPACE, "Space" }, { VK_RETURN, "Enter" }, { VK_ESCAPE, "Escape" },
        { VK_TAB, "Tab" }, { VK_SHIFT, "Shift" }, { VK_LSHIFT, "LeftShift" },
        { VK_RSHIFT, "RightShift" }, { VK_CONTROL, "Ctrl" },
        { VK_LCONTROL, "LeftCtrl" }, { VK_MENU, "Alt" },
        { VK_UP, "Up" }, { VK_DOWN, "Down" }, { VK_LEFT, "Left" },
        { VK_RIGHT, "Right" },
        { VK_F1, "F1" }, { VK_F2, "F2" }, { VK_F3, "F3" }, { VK_F4, "F4" },
        { VK_F5, "F5" }, { VK_F6, "F6" }, { VK_F7, "F7" }, { VK_F8, "F8" },
        { VK_F9, "F9" }, { VK_F10, "F10" }, { VK_F11, "F11" }, { VK_F12, "F12" }
    };
    const auto it = kNamedKeys.find(code);
    return it != kNamedKeys.end() ? it->second : std::string{};
}

void InputActionMap::Set(std::string action, std::string key)
{
    if (!action.empty() && KeyFromName(key) != 0)
    {
        m_bindings[std::move(action)] = std::move(key);
    }
}

bool InputActionMap::Has(std::string_view action) const
{
    return m_bindings.find(std::string(action)) != m_bindings.end();
}

std::string InputActionMap::Get(std::string_view action) const
{
    const auto it = m_bindings.find(std::string(action));
    return it != m_bindings.end() ? it->second : std::string{};
}

uint32_t InputActionMap::KeyCode(std::string_view action) const
{
    return KeyFromName(Get(action));
}

std::map<std::string, std::string> InputActionMap::Defaults()
{
    return {
        { "MoveForward", "W" },
        { "MoveBackward", "S" },
        { "MoveLeft", "A" },
        { "MoveRight", "D" },
        { "MoveUp", "E" },
        { "MoveDown", "Q" },
        { "Jump", "Space" },
        { "Sprint", "LeftShift" },
        { "ToggleCharacterMode", "V" },
        { "Interact", "F" },
        { "Pause", "Escape" }
    };
}

void InputActionMap::Load(const Json& value)
{
    if (!value.IsObject())
    {
        return;
    }
    for (const auto& [action, key] : value.GetObject())
    {
        Set(action, key.AsString());
    }
}

Json InputActionMap::ToJson() const
{
    Json result = Json::Object();
    for (const auto& [action, key] : m_bindings)
    {
        result[action] = Json(key);
    }
    return result;
}

void GameConfig::Load(const Json& root)
{
    if (const Json* window = root.Find("window"); window && window->IsObject())
    {
        Window.Title = ParseString(window->Find("title"), Window.Title);
        Window.Width = std::clamp(ParseInt(window->Find("width"), Window.Width), 320, 7680);
        Window.Height = std::clamp(ParseInt(window->Find("height"), Window.Height), 240, 4320);
        Window.Resizable = ParseBool(window->Find("resizable"), Window.Resizable);
    }
    if (const Json* render = root.Find("render"); render && render->IsObject())
    {
        Render.QualityPreset = ParseString(
            render->Find("quality"), Render.QualityPreset);
        Render.ApplyQualityPreset(Render.QualityPreset);
        Render.DeferredEnabled = ParseBool(render->Find("deferred"), Render.DeferredEnabled);
        Render.HDREnabled = ParseBool(render->Find("hdr"), Render.HDREnabled);
        Render.PBREnabled = ParseBool(render->Find("pbr"), Render.PBREnabled);
        Render.ShadowsEnabled = ParseBool(render->Find("shadows"), Render.ShadowsEnabled);
        Render.CascadeShadowsEnabled = ParseBool(render->Find("cascadeShadows"), Render.CascadeShadowsEnabled);
        Render.PointLightShadowsEnabled = ParseBool(render->Find("pointLightShadows"), Render.PointLightShadowsEnabled);
        Render.ContactShadowsEnabled = ParseBool(render->Find("contactShadows"), Render.ContactShadowsEnabled);
        Render.SSAOEnabled = ParseBool(render->Find("ssao"), Render.SSAOEnabled);
        Render.BloomEnabled = ParseBool(render->Find("bloom"), Render.BloomEnabled);
        Render.TAAEnabled = ParseBool(render->Find("taa"), Render.TAAEnabled);
        Render.ToneMappingEnabled = ParseBool(render->Find("toneMapping"), Render.ToneMappingEnabled);
        Render.Exposure = ParseFloat(render->Find("exposure"), Render.Exposure);
        Render.ExposureCompensation = ParseFloat(
            render->Find("exposureCompensation"), Render.ExposureCompensation);
        Render.ToneMappingMode = std::clamp(
            ParseInt(render->Find("toneMappingMode"), Render.ToneMappingMode), 0, 1);
        Render.Contrast = ParseFloat(render->Find("contrast"), Render.Contrast);
        Render.Saturation = ParseFloat(render->Find("saturation"), Render.Saturation);
        Render.Temperature = ParseFloat(render->Find("temperature"), Render.Temperature);
        Render.Gamma = ParseFloat(render->Find("gamma"), Render.Gamma);
        Render.AmbientIntensity = ParseFloat(
            render->Find("ambientIntensity"), Render.AmbientIntensity);
        Render.AmbientFillStrength = std::clamp(
            ParseFloat(render->Find("ambientFillStrength"), Render.AmbientFillStrength),
            0.0f, 64.0f);
        Render.DirectionalLightIntensity = ParseFloat(
            render->Find("directionalLightIntensity"), Render.DirectionalLightIntensity);
        Render.ShadowStrength = std::clamp(
            ParseFloat(render->Find("shadowStrength"), Render.ShadowStrength), 0.0f, 1.0f);
        Render.BloomThreshold = std::clamp(
            ParseFloat(render->Find("bloomThreshold"), Render.BloomThreshold), 0.0f, 16.0f);
        Render.BloomIntensity = std::clamp(
            ParseFloat(render->Find("bloomIntensity"), Render.BloomIntensity), 0.0f, 4.0f);
        Render.AtmosphereEnabled = ParseBool(render->Find("atmosphere"), Render.AtmosphereEnabled);
        Render.VolumetricFogEnabled = ParseBool(render->Find("volumetricFog"), Render.VolumetricFogEnabled);
        Render.FogDensity = ParseFloat(render->Find("fogDensity"), Render.FogDensity);
        Render.FogStart = ParseFloat(render->Find("fogStart"), Render.FogStart);
        Render.FogInScatterScale = ParseFloat(
            render->Find("fogInScatterScale"), Render.FogInScatterScale);
        Render.FogColorR = ParseFloat(render->Find("fogColorR"), Render.FogColorR);
        Render.FogColorG = ParseFloat(render->Find("fogColorG"), Render.FogColorG);
        Render.FogColorB = ParseFloat(render->Find("fogColorB"), Render.FogColorB);
        Render.FogHeightFalloff = ParseFloat(render->Find("fogHeightFalloff"), Render.FogHeightFalloff);
        Render.FogBaseHeight = ParseFloat(render->Find("fogBaseHeight"), Render.FogBaseHeight);
        Render.FogAnisotropy = ParseFloat(render->Find("fogAnisotropy"), Render.FogAnisotropy);
        Render.FogMaxDistance = ParseFloat(render->Find("fogMaxDistance"), Render.FogMaxDistance);
        Render.RayleighScale = ParseFloat(render->Find("rayleighScale"), Render.RayleighScale);
        Render.MieScale = ParseFloat(render->Find("mieScale"), Render.MieScale);
        Render.FogStepCount = std::clamp(
            ParseInt(render->Find("fogStepCount"), Render.FogStepCount), 4, 48);
        Render.AerialPerspective = ParseFloat(render->Find("aerialPerspective"), Render.AerialPerspective);
        Render.SkyIntensity = ParseFloat(render->Find("skyIntensity"), Render.SkyIntensity);
        Render.HighlightWarmth = ParseFloat(render->Find("highlightWarmth"), Render.HighlightWarmth);
        Render.ShadowCoolness = ParseFloat(render->Find("shadowCoolness"), Render.ShadowCoolness);
        Render.FilmicContrast = ParseFloat(render->Find("filmicContrast"), Render.FilmicContrast);
        if (const Json* sun = render->Find("sunDirection"); sun && sun->IsArray() && sun->Size() >= 3)
        {
            Render.SunDirectionX = sun->GetArray()[0].AsFloat(Render.SunDirectionX);
            Render.SunDirectionY = sun->GetArray()[1].AsFloat(Render.SunDirectionY);
            Render.SunDirectionZ = sun->GetArray()[2].AsFloat(Render.SunDirectionZ);
        }
        Render.MotionBlurEnabled = ParseBool(render->Find("motionBlur"), Render.MotionBlurEnabled);
        Render.MotionBlurStrength = ParseFloat(render->Find("motionBlurStrength"), Render.MotionBlurStrength);
        Render.MotionBlurMaxVelocity = ParseFloat(render->Find("motionBlurMaxVelocity"), Render.MotionBlurMaxVelocity);
        Render.DepthOfFieldEnabled = ParseBool(render->Find("depthOfField"), Render.DepthOfFieldEnabled);
        Render.DOFFocusDistance = ParseFloat(render->Find("dofFocusDistance"), Render.DOFFocusDistance);
        Render.DOFFocusRange = ParseFloat(render->Find("dofFocusRange"), Render.DOFFocusRange);
        Render.DOFMaxBlurRadius = ParseFloat(render->Find("dofMaxBlurRadius"), Render.DOFMaxBlurRadius);
        Render.DOFStrength = ParseFloat(render->Find("dofStrength"), Render.DOFStrength);
        Render.SunShaftsEnabled = ParseBool(render->Find("sunShafts"), Render.SunShaftsEnabled);
        Render.SunShaftsStrength = ParseFloat(render->Find("sunShaftsStrength"), Render.SunShaftsStrength);
        Render.SunShaftsDensity = ParseFloat(render->Find("sunShaftsDensity"), Render.SunShaftsDensity);
        Render.SunShaftsDecay = ParseFloat(render->Find("sunShaftsDecay"), Render.SunShaftsDecay);
        Render.CascadeCount = std::clamp(
            ParseInt(render->Find("cascadeCount"), Render.CascadeCount), 1, 4);
        Render.CascadeResolution = std::clamp(
            ParseInt(render->Find("cascadeResolution"), Render.CascadeResolution), 256, 4096);
        Render.CascadeMaxDistance = std::clamp(
            ParseFloat(render->Find("cascadeMaxDistance"), Render.CascadeMaxDistance), 8.0f, 400.0f);
        Render.PCSSMaxPenumbraTexels = std::clamp(
            ParseFloat(render->Find("pcssMaxPenumbraTexels"), Render.PCSSMaxPenumbraTexels), 0.0f, 12.0f);
        Render.VolumetricShaftsEnabled = ParseBool(
            render->Find("volumetricShafts"), Render.VolumetricShaftsEnabled);
        Render.VolumetricShaftsShadowStrength = std::clamp(
            ParseFloat(render->Find("volumetricShaftsShadowStrength"),
                       Render.VolumetricShaftsShadowStrength), 0.0f, 1.0f);
        Render.VolumetricShaftsBoost = std::clamp(
            ParseFloat(render->Find("volumetricShaftsBoost"),
                       Render.VolumetricShaftsBoost), 0.0f, 4.0f);
        Render.RayTracingEnabled = ParseBool(
            render->Find("rayTracing"), Render.RayTracingEnabled);
        Render.RayTracedReflection = ParseBool(
            render->Find("rayTracedReflection"), Render.RayTracedReflection);
        Render.RayTracedReflectionStrength = std::clamp(
            ParseFloat(render->Find("rayTracedReflectionStrength"),
                       Render.RayTracedReflectionStrength), 0.0f, 1.0f);
        Render.RayTracedShadows = ParseBool(
            render->Find("rayTracedShadows"), Render.RayTracedShadows);
        Render.RayTracedShadowStrength = std::clamp(
            ParseFloat(render->Find("rayTracedShadowStrength"),
                       Render.RayTracedShadowStrength), 0.0f, 1.0f);
        Render.GlobalIlluminationEnabled = ParseBool(
            render->Find("globalIllumination"), Render.GlobalIlluminationEnabled);
        Render.GIStrength = std::clamp(
            ParseFloat(render->Find("giStrength"), Render.GIStrength), 0.0f, 2.0f);
        Render.GIRayCount = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("giRayCount"), static_cast<int32_t>(Render.GIRayCount)),
            1, 4));
        Render.GIMaxDistance = std::clamp(
            ParseFloat(render->Find("giMaxDistance"), Render.GIMaxDistance), 1.0f, 128.0f);
        Render.GpuCullingEnabled =
            ParseBool(render->Find("gpuCulling"), Render.GpuCullingEnabled);
        Render.GpuDrivenRenderingEnabled =
            ParseBool(render->Find("gpuDrivenRendering"), Render.GpuDrivenRenderingEnabled);
        Render.GpuCullingMaxDistance = std::clamp(
            ParseFloat(render->Find("gpuCullingMaxDistance"), Render.GpuCullingMaxDistance),
            1.0f, 2000.0f);
        Render.GpuCullingScreenSizeThreshold = std::clamp(
            ParseFloat(render->Find("gpuCullingScreenSizeThreshold"),
                Render.GpuCullingScreenSizeThreshold), 0.0f, 1.0f);
        Render.LargeScaleOptimizationEnabled = ParseBool(
            render->Find("largeScaleOptimization"), Render.LargeScaleOptimizationEnabled);
        Render.LargeScaleLodEnabled =
            ParseBool(render->Find("largeScaleLod"), Render.LargeScaleLodEnabled);
        Render.LargeScaleLodDistance0 = std::clamp(
            ParseFloat(render->Find("largeScaleLodDistance0"), Render.LargeScaleLodDistance0),
            1.0f, 500.0f);
        Render.LargeScaleLodDistance1 = std::clamp(
            ParseFloat(render->Find("largeScaleLodDistance1"), Render.LargeScaleLodDistance1),
            2.0f, 1000.0f);
        Render.LargeScaleMaxDistance = std::clamp(
            ParseFloat(render->Find("largeScaleMaxDistance"), Render.LargeScaleMaxDistance),
            5.0f, 5000.0f);
        Render.ResourceStreamingEnabled =
            ParseBool(render->Find("resourceStreaming"), Render.ResourceStreamingEnabled);
        Render.StreamingBudgetMB = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("streamingBudgetMB"),
                static_cast<int32_t>(Render.StreamingBudgetMB)), 1, 4096));
        Render.StreamingMaxLoadsPerFrame = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("streamingMaxLoadsPerFrame"),
                static_cast<int32_t>(Render.StreamingMaxLoadsPerFrame)), 1, 32));
        Render.StreamingMaxEvictionsPerFrame = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("streamingMaxEvictionsPerFrame"),
                static_cast<int32_t>(Render.StreamingMaxEvictionsPerFrame)), 1, 32));
        Render.StreamingLoadDistance = std::clamp(
            ParseFloat(render->Find("streamingLoadDistance"), Render.StreamingLoadDistance),
            8.0f, 10000.0f);
        Render.StreamingUnloadDistance = std::max(Render.StreamingLoadDistance, std::clamp(
            ParseFloat(render->Find("streamingUnloadDistance"), Render.StreamingUnloadDistance),
            8.0f, 20000.0f));
        Render.StreamingCooldownFrames = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("streamingCooldownFrames"),
                static_cast<int32_t>(Render.StreamingCooldownFrames)), 0, 60));
        Render.MemoryOptimizationEnabled =
            ParseBool(render->Find("memoryOptimization"), Render.MemoryOptimizationEnabled);
        Render.MemoryBudgetMB = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("memoryBudgetMB"),
                static_cast<int32_t>(Render.MemoryBudgetMB)), 8, 65536));
        Render.MemoryExternalPressureMB = static_cast<uint32_t>(std::clamp(
            ParseInt(render->Find("memoryExternalPressureMB"),
                static_cast<int32_t>(Render.MemoryExternalPressureMB)), 0, 65536));
        Render.MemoryUploadBufferPool =
            ParseBool(render->Find("memoryUploadBufferPool"), Render.MemoryUploadBufferPool);
        Render.VirtualTextureEnabled =
            ParseBool(render->Find("virtualTexture"), Render.VirtualTextureEnabled);
        Render.VrsEnabled = ParseBool(render->Find("vrs"), Render.VrsEnabled);
        Render.VirtualTexturePageSize = ParseUint32(
            render->Find("virtualTexturePageSize"), Render.VirtualTexturePageSize,
            32u, 1024u);
        Render.VirtualTexturePhysicalPageCount = ParseUint32(
            render->Find("virtualTexturePhysicalPageCount"),
            Render.VirtualTexturePhysicalPageCount, 1u, 16384u);
        Render.VirtualTextureRootPageCount = ParseUint32(
            render->Find("virtualTextureRootPageCount"),
            Render.VirtualTextureRootPageCount, 1u, 64u);
        Render.VirtualTextureMipCount = ParseUint32(
            render->Find("virtualTextureMipCount"), Render.VirtualTextureMipCount,
            1u, 10u);
        Render.VirtualTextureMaxLoadsPerFrame = ParseUint32(
            render->Find("virtualTextureMaxLoadsPerFrame"),
            Render.VirtualTextureMaxLoadsPerFrame, 1u, 64u);
        Render.VirtualTextureMaxEvictionsPerFrame = ParseUint32(
            render->Find("virtualTextureMaxEvictionsPerFrame"),
            Render.VirtualTextureMaxEvictionsPerFrame, 1u, 64u);
        Render.VirtualTextureFeedbackWidth = ParseUint32(
            render->Find("virtualTextureFeedbackWidth"),
            Render.VirtualTextureFeedbackWidth, 16u, 4096u);
        Render.VirtualTextureFeedbackHeight = ParseUint32(
            render->Find("virtualTextureFeedbackHeight"),
            Render.VirtualTextureFeedbackHeight, 16u, 4096u);
        Render.VirtualTextureForceSoftwareFeedback = ParseBool(
            render->Find("virtualTextureForceSoftwareFeedback"),
            Render.VirtualTextureForceSoftwareFeedback);
        Render.VrsQuality = ParseUint32(
            render->Find("vrsQuality"), Render.VrsQuality, 0u, 2u);
        Render.DebugViewMode = std::clamp(
            ParseInt(render->Find("debugViewMode"), Render.DebugViewMode), 0, 10);
        Render.BloomFallbackWhiteVeilEnabled = ParseBool(
            render->Find("bloomFallbackWhiteVeil"),
            Render.BloomFallbackWhiteVeilEnabled);
    }
    if (const Json* physics = root.Find("physics"); physics && physics->IsObject())
    {
        Physics.FixedDeltaTime = ParseFloat(physics->Find("fixedDeltaTime"), Physics.FixedDeltaTime);
        if (const Json* gravity = physics->Find("gravity"); gravity && gravity->IsArray() && gravity->Size() >= 3)
        {
            Physics.GravityX = gravity->GetArray()[0].AsFloat(Physics.GravityX);
            Physics.GravityY = gravity->GetArray()[1].AsFloat(Physics.GravityY);
            Physics.GravityZ = gravity->GetArray()[2].AsFloat(Physics.GravityZ);
        }
    }
    if (const Json* input = root.Find("input"); input && input->IsObject())
    {
        Input.Load(*input);
    }
    if (const Json* properties = root.Find("properties"); properties && properties->IsObject())
    {
        for (const auto& [key, value] : properties->GetObject())
        {
            Properties[key] = value.IsString() ? value.AsString() : value.Dump(0);
        }
    }
}

Json GameConfig::ToJson() const
{
    Json root = Json::Object();

    Json window = Json::Object();
    window["title"] = Json(Window.Title);
    window["width"] = Json(static_cast<double>(Window.Width));
    window["height"] = Json(static_cast<double>(Window.Height));
    window["resizable"] = Json(Window.Resizable);
    root["window"] = window;

    Json render = Json::Object();
    render["deferred"] = Json(Render.DeferredEnabled);
    render["hdr"] = Json(Render.HDREnabled);
    render["pbr"] = Json(Render.PBREnabled);
    render["shadows"] = Json(Render.ShadowsEnabled);
    render["cascadeShadows"] = Json(Render.CascadeShadowsEnabled);
    render["pointLightShadows"] = Json(Render.PointLightShadowsEnabled);
    render["contactShadows"] = Json(Render.ContactShadowsEnabled);
    render["ssao"] = Json(Render.SSAOEnabled);
    render["bloom"] = Json(Render.BloomEnabled);
    render["taa"] = Json(Render.TAAEnabled);
    render["toneMapping"] = Json(Render.ToneMappingEnabled);
    render["exposure"] = Json(static_cast<double>(Render.Exposure));
    render["exposureCompensation"] =
        Json(static_cast<double>(Render.ExposureCompensation));
    render["toneMappingMode"] = Json(static_cast<double>(Render.ToneMappingMode));
    render["contrast"] = Json(static_cast<double>(Render.Contrast));
    render["saturation"] = Json(static_cast<double>(Render.Saturation));
    render["temperature"] = Json(static_cast<double>(Render.Temperature));
    render["gamma"] = Json(static_cast<double>(Render.Gamma));
    render["ambientIntensity"] = Json(static_cast<double>(Render.AmbientIntensity));
    render["ambientFillStrength"] =
        Json(static_cast<double>(Render.AmbientFillStrength));
    render["directionalLightIntensity"] =
        Json(static_cast<double>(Render.DirectionalLightIntensity));
    render["shadowStrength"] = Json(static_cast<double>(Render.ShadowStrength));
    render["bloomThreshold"] = Json(static_cast<double>(Render.BloomThreshold));
    render["bloomIntensity"] = Json(static_cast<double>(Render.BloomIntensity));
    render["atmosphere"] = Json(Render.AtmosphereEnabled);
    render["volumetricFog"] = Json(Render.VolumetricFogEnabled);
    render["fogDensity"] = Json(static_cast<double>(Render.FogDensity));
    render["fogStart"] = Json(static_cast<double>(Render.FogStart));
    render["fogInScatterScale"] = Json(static_cast<double>(Render.FogInScatterScale));
    render["fogColorR"] = Json(static_cast<double>(Render.FogColorR));
    render["fogColorG"] = Json(static_cast<double>(Render.FogColorG));
    render["fogColorB"] = Json(static_cast<double>(Render.FogColorB));
    render["fogHeightFalloff"] = Json(static_cast<double>(Render.FogHeightFalloff));
    render["fogBaseHeight"] = Json(static_cast<double>(Render.FogBaseHeight));
    render["fogAnisotropy"] = Json(static_cast<double>(Render.FogAnisotropy));
    render["fogMaxDistance"] = Json(static_cast<double>(Render.FogMaxDistance));
    render["rayleighScale"] = Json(static_cast<double>(Render.RayleighScale));
    render["mieScale"] = Json(static_cast<double>(Render.MieScale));
    render["fogStepCount"] = Json(static_cast<double>(Render.FogStepCount));
    render["aerialPerspective"] = Json(static_cast<double>(Render.AerialPerspective));
    render["skyIntensity"] = Json(static_cast<double>(Render.SkyIntensity));
    render["highlightWarmth"] = Json(static_cast<double>(Render.HighlightWarmth));
    render["shadowCoolness"] = Json(static_cast<double>(Render.ShadowCoolness));
    render["filmicContrast"] = Json(static_cast<double>(Render.FilmicContrast));
    Json sunDirection = Json::Array();
    sunDirection.PushBack(Json(static_cast<double>(Render.SunDirectionX)));
    sunDirection.PushBack(Json(static_cast<double>(Render.SunDirectionY)));
    sunDirection.PushBack(Json(static_cast<double>(Render.SunDirectionZ)));
    render["sunDirection"] = sunDirection;
    render["motionBlur"] = Json(Render.MotionBlurEnabled);
    render["motionBlurStrength"] = Json(static_cast<double>(Render.MotionBlurStrength));
    render["motionBlurMaxVelocity"] = Json(static_cast<double>(Render.MotionBlurMaxVelocity));
    render["depthOfField"] = Json(Render.DepthOfFieldEnabled);
    render["dofFocusDistance"] = Json(static_cast<double>(Render.DOFFocusDistance));
    render["dofFocusRange"] = Json(static_cast<double>(Render.DOFFocusRange));
    render["dofMaxBlurRadius"] = Json(static_cast<double>(Render.DOFMaxBlurRadius));
    render["dofStrength"] = Json(static_cast<double>(Render.DOFStrength));
    render["sunShafts"] = Json(Render.SunShaftsEnabled);
    render["sunShaftsStrength"] = Json(static_cast<double>(Render.SunShaftsStrength));
    render["sunShaftsDensity"] = Json(static_cast<double>(Render.SunShaftsDensity));
    render["sunShaftsDecay"] = Json(static_cast<double>(Render.SunShaftsDecay));
    render["cascadeCount"] = Json(static_cast<double>(Render.CascadeCount));
    render["cascadeResolution"] = Json(static_cast<double>(Render.CascadeResolution));
    render["cascadeMaxDistance"] = Json(static_cast<double>(Render.CascadeMaxDistance));
    render["pcssMaxPenumbraTexels"] = Json(static_cast<double>(Render.PCSSMaxPenumbraTexels));
    render["volumetricShafts"] = Json(Render.VolumetricShaftsEnabled);
    render["volumetricShaftsShadowStrength"] =
        Json(static_cast<double>(Render.VolumetricShaftsShadowStrength));
    render["volumetricShaftsBoost"] = Json(static_cast<double>(Render.VolumetricShaftsBoost));
    render["rayTracing"] = Json(Render.RayTracingEnabled);
    render["rayTracedReflection"] = Json(Render.RayTracedReflection);
    render["rayTracedReflectionStrength"] =
        Json(static_cast<double>(Render.RayTracedReflectionStrength));
    render["rayTracedShadows"] = Json(Render.RayTracedShadows);
    render["rayTracedShadowStrength"] =
        Json(static_cast<double>(Render.RayTracedShadowStrength));
    render["globalIllumination"] = Json(Render.GlobalIlluminationEnabled);
    render["giStrength"] = Json(static_cast<double>(Render.GIStrength));
    render["giRayCount"] = Json(static_cast<double>(Render.GIRayCount));
    render["giMaxDistance"] = Json(static_cast<double>(Render.GIMaxDistance));
    render["gpuCulling"] = Json(Render.GpuCullingEnabled);
    render["gpuDrivenRendering"] = Json(Render.GpuDrivenRenderingEnabled);
    render["gpuCullingMaxDistance"] =
        Json(static_cast<double>(Render.GpuCullingMaxDistance));
    render["gpuCullingScreenSizeThreshold"] =
        Json(static_cast<double>(Render.GpuCullingScreenSizeThreshold));
    render["largeScaleOptimization"] = Json(Render.LargeScaleOptimizationEnabled);
    render["largeScaleLod"] = Json(Render.LargeScaleLodEnabled);
    render["largeScaleLodDistance0"] =
        Json(static_cast<double>(Render.LargeScaleLodDistance0));
    render["largeScaleLodDistance1"] =
        Json(static_cast<double>(Render.LargeScaleLodDistance1));
    render["largeScaleMaxDistance"] =
        Json(static_cast<double>(Render.LargeScaleMaxDistance));
    render["resourceStreaming"] = Json(Render.ResourceStreamingEnabled);
    render["streamingBudgetMB"] = Json(static_cast<double>(Render.StreamingBudgetMB));
    render["streamingMaxLoadsPerFrame"] =
        Json(static_cast<double>(Render.StreamingMaxLoadsPerFrame));
    render["streamingMaxEvictionsPerFrame"] =
        Json(static_cast<double>(Render.StreamingMaxEvictionsPerFrame));
    render["streamingLoadDistance"] =
        Json(static_cast<double>(Render.StreamingLoadDistance));
    render["streamingUnloadDistance"] =
        Json(static_cast<double>(Render.StreamingUnloadDistance));
    render["streamingCooldownFrames"] =
        Json(static_cast<double>(Render.StreamingCooldownFrames));
    render["memoryOptimization"] = Json(Render.MemoryOptimizationEnabled);
    render["memoryBudgetMB"] = Json(static_cast<double>(Render.MemoryBudgetMB));
    render["memoryExternalPressureMB"] =
        Json(static_cast<double>(Render.MemoryExternalPressureMB));
    render["memoryUploadBufferPool"] = Json(Render.MemoryUploadBufferPool);
    render["virtualTexture"] = Json(Render.VirtualTextureEnabled);
    render["vrs"] = Json(Render.VrsEnabled);
    render["virtualTexturePageSize"] =
        Json(static_cast<double>(Render.VirtualTexturePageSize));
    render["virtualTexturePhysicalPageCount"] =
        Json(static_cast<double>(Render.VirtualTexturePhysicalPageCount));
    render["virtualTextureRootPageCount"] =
        Json(static_cast<double>(Render.VirtualTextureRootPageCount));
    render["virtualTextureMipCount"] =
        Json(static_cast<double>(Render.VirtualTextureMipCount));
    render["virtualTextureMaxLoadsPerFrame"] =
        Json(static_cast<double>(Render.VirtualTextureMaxLoadsPerFrame));
    render["virtualTextureMaxEvictionsPerFrame"] =
        Json(static_cast<double>(Render.VirtualTextureMaxEvictionsPerFrame));
    render["virtualTextureFeedbackWidth"] =
        Json(static_cast<double>(Render.VirtualTextureFeedbackWidth));
    render["virtualTextureFeedbackHeight"] =
        Json(static_cast<double>(Render.VirtualTextureFeedbackHeight));
    render["virtualTextureForceSoftwareFeedback"] =
        Json(Render.VirtualTextureForceSoftwareFeedback);
    render["vrsQuality"] = Json(static_cast<double>(Render.VrsQuality));
    render["quality"] = Json(Render.QualityPreset);
    render["debugViewMode"] = Json(static_cast<double>(Render.DebugViewMode));
    render["bloomFallbackWhiteVeil"] = Json(Render.BloomFallbackWhiteVeilEnabled);
    root["render"] = render;

    Json physics = Json::Object();
    Json gravity = Json::Array();
    gravity.PushBack(Json(static_cast<double>(Physics.GravityX)));
    gravity.PushBack(Json(static_cast<double>(Physics.GravityY)));
    gravity.PushBack(Json(static_cast<double>(Physics.GravityZ)));
    physics["gravity"] = gravity;
    physics["fixedDeltaTime"] = Json(static_cast<double>(Physics.FixedDeltaTime));
    root["physics"] = physics;

    root["input"] = Input.ToJson();

    Json properties = Json::Object();
    for (const auto& [key, value] : Properties)
    {
        properties[key] = Json(value);
    }
    root["properties"] = properties;
    return root;
}

bool GameConfig::ApplyCommandLineOverrides(std::string_view commandLine)
{
    bool applied = false;
    for (const std::string& token : SplitArguments(commandLine))
    {
        if (token.rfind("--width=", 0) == 0)
        {
            const int32_t value = std::atoi(token.c_str() + 8);
            if (value >= 320 && value <= 7680)
            {
                Window.Width = value;
                applied = true;
            }
        }
        else if (token.rfind("--height=", 0) == 0)
        {
            const int32_t value = std::atoi(token.c_str() + 9);
            if (value >= 240 && value <= 4320)
            {
                Window.Height = value;
                applied = true;
            }
        }
        else if (token.rfind("--title=", 0) == 0)
        {
            Window.Title = token.substr(8);
            applied = true;
        }
        else if (token.rfind("--pbr=", 0) == 0)
        {
            const int32_t value = std::atoi(token.c_str() + 6);
            Render.PBREnabled = value != 0;
            applied = true;
        }
        else if (token.rfind("--exposure=", 0) == 0)
        {
            const float value = std::strtof(token.c_str() + 11, nullptr);
            if (value > 0.01f && value < 10.0f)
            {
                Render.Exposure = value;
                applied = true;
            }
        }
        else if (token.rfind("--exposureCompensation=", 0) == 0)
        {
            const float value = std::strtof(token.c_str() + 23, nullptr);
            if (value >= -8.0f && value <= 8.0f)
            {
                Render.ExposureCompensation = value;
                applied = true;
            }
        }
        else if (token.rfind("--toneMapping=", 0) == 0)
        {
            const int32_t value = std::atoi(token.c_str() + 14);
            if (value >= 0 && value <= 1)
            {
                Render.ToneMappingMode = value;
                applied = true;
            }
        }
        else if (token.rfind("--contrast=", 0) == 0)
        {
            Render.Contrast = std::clamp(
                std::strtof(token.c_str() + 11, nullptr), 0.1f, 3.0f);
            applied = true;
        }
        else if (token.rfind("--saturation=", 0) == 0)
        {
            Render.Saturation = std::clamp(
                std::strtof(token.c_str() + 13, nullptr), 0.0f, 3.0f);
            applied = true;
        }
        else if (token.rfind("--gamma=", 0) == 0)
        {
            Render.Gamma = std::clamp(
                std::strtof(token.c_str() + 8, nullptr), 0.5f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--ambientIntensity=", 0) == 0)
        {
            Render.AmbientIntensity = std::clamp(
                std::strtof(token.c_str() + 19, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--ambientFillStrength=", 0) == 0)
        {
            Render.AmbientFillStrength = std::clamp(
                std::strtof(token.c_str() + 22, nullptr), 0.0f, 64.0f);
            applied = true;
        }
        else if (token.rfind("--directionalLightIntensity=", 0) == 0)
        {
            Render.DirectionalLightIntensity = std::clamp(
                std::strtof(token.c_str() + 28, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--shadowStrength=", 0) == 0)
        {
            Render.ShadowStrength = std::clamp(
                std::strtof(token.c_str() + 17, nullptr), 0.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--bloomThreshold=", 0) == 0)
        {
            Render.BloomThreshold = std::clamp(
                std::strtof(token.c_str() + 17, nullptr), 0.0f, 16.0f);
            applied = true;
        }
        else if (token.rfind("--bloomIntensity=", 0) == 0)
        {
            Render.BloomIntensity = std::clamp(
                std::strtof(token.c_str() + 17, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--fogDensity=", 0) == 0)
        {
            Render.FogDensity = std::clamp(
                std::strtof(token.c_str() + 13, nullptr), 0.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--fogStart=", 0) == 0)
        {
            Render.FogStart = std::clamp(
                std::strtof(token.c_str() + 11, nullptr), 0.0f, 1000.0f);
            applied = true;
        }
        else if (token.rfind("--fogInScatterScale=", 0) == 0)
        {
            Render.FogInScatterScale = std::clamp(
                std::strtof(token.c_str() + 20, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--skyIntensity=", 0) == 0)
        {
            Render.SkyIntensity = std::clamp(
                std::strtof(token.c_str() + 15, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--aerialPerspective=", 0) == 0)
        {
            Render.AerialPerspective = std::clamp(
                std::strtof(token.c_str() + 20, nullptr), 0.0f, 2.0f);
            applied = true;
        }
        else if (token.rfind("--rayleighScale=", 0) == 0)
        {
            Render.RayleighScale = std::clamp(
                std::strtof(token.c_str() + 16, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--mieScale=", 0) == 0)
        {
            Render.MieScale = std::clamp(
                std::strtof(token.c_str() + 11, nullptr), 0.0f, 4.0f);
            applied = true;
        }
        else if (token.rfind("--highlightWarmth=", 0) == 0)
        {
            Render.HighlightWarmth = std::clamp(
                std::strtof(token.c_str() + 18, nullptr), -1.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--shadowCoolness=", 0) == 0)
        {
            Render.ShadowCoolness = std::clamp(
                std::strtof(token.c_str() + 17, nullptr), -1.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--filmicContrast=", 0) == 0)
        {
            Render.FilmicContrast = std::clamp(
                std::strtof(token.c_str() + 17, nullptr), 0.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--temperature=", 0) == 0)
        {
            Render.Temperature = std::clamp(
                std::strtof(token.c_str() + 14, nullptr), -1.0f, 1.0f);
            applied = true;
        }
        else if (token.rfind("--sunShafts=", 0) == 0)
        {
            bool value = false;
            if (ParseBoolToken(std::string_view(token).substr(12), value))
            {
                Render.SunShaftsEnabled = value;
                Render.VolumetricShaftsEnabled = value;
                applied = true;
            }
        }
        else if (token == "--no-fog" || token == "--nofog")
        {
            Render.AtmosphereEnabled = false;
            Render.VolumetricFogEnabled = false;
            Render.SunShaftsEnabled = false;
            Render.VolumetricShaftsEnabled = false;
            applied = true;
        }
        else if (token.rfind("--fog=", 0) == 0)
        {
            bool value = false;
            if (ParseBoolToken(std::string_view(token).substr(6), value))
            {
                Render.AtmosphereEnabled = value;
                Render.VolumetricFogEnabled = value;
                Render.SunShaftsEnabled = value;
                Render.VolumetricShaftsEnabled = value;
                applied = true;
            }
        }
        else if (token.rfind("--virtualTexture=", 0) == 0)
        {
            bool value = false;
            if (ParseBoolToken(std::string_view(token).substr(17), value))
            {
                Render.VirtualTextureEnabled = value;
                applied = true;
            }
        }
        else if (token.rfind("--vrs=", 0) == 0)
        {
            bool value = false;
            if (ParseBoolToken(std::string_view(token).substr(6), value))
            {
                Render.VrsEnabled = value;
                applied = true;
            }
        }
        else if (token.rfind("--vrsQuality=", 0) == 0)
        {
            const int32_t value = std::atoi(token.c_str() + 13);
            if (value >= 0 && value <= 2)
            {
                Render.VrsQuality = static_cast<uint32_t>(value);
                applied = true;
            }
        }
        else if (token.rfind("--quality=", 0) == 0)
        {
            Render.ApplyQualityPreset(token.substr(10));
            applied = true;
        }
        else if (token.rfind("--debugView=", 0) == 0)
        {
            Render.DebugViewMode = ParseDebugViewMode(token.substr(12));
            applied = true;
        }
        else if (ParseEffectOverride(token, "--ssao=", Render.SSAOEnabled) ||
                 ParseEffectOverride(token, "--bloom=", Render.BloomEnabled) ||
                 ParseEffectOverride(token, "--taa=", Render.TAAEnabled) ||
                 ParseEffectOverride(token, "--toneMappingEnabled=", Render.ToneMappingEnabled) ||
                 ParseEffectOverride(token, "--atmosphere=", Render.AtmosphereEnabled) ||
                 ParseEffectOverride(token, "--volumetricFog=", Render.VolumetricFogEnabled) ||
                 ParseEffectOverride(token, "--motionBlur=", Render.MotionBlurEnabled) ||
                 ParseEffectOverride(token, "--dof=", Render.DepthOfFieldEnabled) ||
                 ParseEffectOverride(token, "--sunShafts=", Render.SunShaftsEnabled) ||
                 ParseEffectOverride(token, "--volumetricShafts=", Render.VolumetricShaftsEnabled) ||
                 ParseEffectOverride(token, "--contactShadows=", Render.ContactShadowsEnabled) ||
                 ParseEffectOverride(token, "--pointLightShadows=", Render.PointLightShadowsEnabled) ||
                 ParseEffectOverride(token, "--bloomFallbackWhiteVeil=", Render.BloomFallbackWhiteVeilEnabled))
        {
            applied = true;
        }
    }
    return applied;
}

} // namespace Aether::Game
