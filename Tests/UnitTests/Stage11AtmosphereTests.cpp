#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "Game/GameConfig.h"
#include "Game/GameProject.h"
#include "Renderer/Graph/RenderGraph.h"
#include "Renderer/PostProcess/ModernPipeline.h"
#include "Renderer/Shadow/CascadeShadowMap.h"
#include "RHI/RHITypes.h"

namespace
{

using namespace Aether::Game;

Aether::Scene::Serialization::JsonValue MakeAtmosphereJson()
{
    Aether::Scene::Serialization::JsonValue value;
    std::string error;
    EXPECT_TRUE(Aether::Scene::Serialization::JsonValue::Parse(R"({
        "name": "AtmosphereTest",
        "render": {
            "atmosphere": true,
            "volumetricFog": true,
            "fogDensity": 0.0025,
            "fogHeightFalloff": 0.035,
            "fogBaseHeight": 1.5,
            "fogAnisotropy": 0.8,
            "fogMaxDistance": 180.0,
            "rayleighScale": 1.2,
            "mieScale": 0.9,
            "fogStepCount": 128,
            "aerialPerspective": 0.45,
            "skyIntensity": 0.8,
            "highlightWarmth": 0.6,
            "shadowCoolness": 0.3,
            "filmicContrast": 0.4,
            "sunDirection": [ 0.8, 0.25, -0.54 ],
            "motionBlur": true,
            "motionBlurStrength": 0.65,
            "motionBlurMaxVelocity": 0.025,
            "depthOfField": true,
            "dofFocusDistance": 16.5,
            "dofFocusRange": 8.0,
            "dofMaxBlurRadius": 7.5,
            "dofStrength": 0.8,
            "sunShafts": true,
            "sunShaftsStrength": 0.6,
            "sunShaftsDensity": 1.1,
            "sunShaftsDecay": 0.92,
            "cascadeCount": 4,
            "cascadeResolution": 2048,
            "cascadeMaxDistance": 96.0,
            "pcssMaxPenumbraTexels": 4.5,
            "volumetricShafts": true,
            "volumetricShaftsShadowStrength": 0.85,
            "volumetricShaftsBoost": 1.75
        }
    })", value, error)) << error;
    return value;
}

} // namespace

TEST(Stage11Atmosphere, ConfigDefaultsAreOptIn)
{
    Aether::Renderer::Stage7Config config;
    EXPECT_FALSE(config.AtmosphereEnabled);
    EXPECT_FALSE(config.VolumetricFogEnabled);
    EXPECT_EQ(sizeof(Aether::Renderer::AtmosphereConstants), 464u);
    EXPECT_EQ(config.FogStepCount, 16u);
    EXPECT_FLOAT_EQ(config.FogAnisotropy, 0.72f);
    EXPECT_FALSE(config.VolumetricShaftsEnabled);
    EXPECT_FLOAT_EQ(config.VolumetricShaftsShadowStrength, 0.9f);
    EXPECT_FLOAT_EQ(config.VolumetricShaftsBoost, 1.6f);
    Aether::Renderer::CascadeShadowMapConfig cascade;
    EXPECT_FLOAT_EQ(cascade.PCSSMaxPenumbraTexels, 0.0f);
}

TEST(Stage11Atmosphere, GameConfigRoundTripAndStepClamping)
{
    const auto json = MakeAtmosphereJson();
    GameConfig config;
    config.Load(json);

    EXPECT_TRUE(config.Render.AtmosphereEnabled);
    EXPECT_TRUE(config.Render.VolumetricFogEnabled);
    EXPECT_FLOAT_EQ(config.Render.FogDensity, 0.0025f);
    EXPECT_FLOAT_EQ(config.Render.FogHeightFalloff, 0.035f);
    EXPECT_FLOAT_EQ(config.Render.FogBaseHeight, 1.5f);
    EXPECT_FLOAT_EQ(config.Render.FogAnisotropy, 0.8f);
    EXPECT_FLOAT_EQ(config.Render.FogMaxDistance, 180.0f);
    EXPECT_FLOAT_EQ(config.Render.RayleighScale, 1.2f);
    EXPECT_FLOAT_EQ(config.Render.MieScale, 0.9f);
    EXPECT_EQ(config.Render.FogStepCount, 48); // clamped to [4, 48]
    EXPECT_FLOAT_EQ(config.Render.AerialPerspective, 0.45f);
    EXPECT_FLOAT_EQ(config.Render.SkyIntensity, 0.8f);
    EXPECT_FLOAT_EQ(config.Render.HighlightWarmth, 0.6f);
    EXPECT_FLOAT_EQ(config.Render.ShadowCoolness, 0.3f);
    EXPECT_FLOAT_EQ(config.Render.FilmicContrast, 0.4f);
    EXPECT_FLOAT_EQ(config.Render.SunDirectionX, 0.8f);
    EXPECT_FLOAT_EQ(config.Render.SunDirectionY, 0.25f);
    EXPECT_FLOAT_EQ(config.Render.SunDirectionZ, -0.54f);
    EXPECT_TRUE(config.Render.MotionBlurEnabled);
    EXPECT_FLOAT_EQ(config.Render.MotionBlurStrength, 0.65f);
    EXPECT_FLOAT_EQ(config.Render.MotionBlurMaxVelocity, 0.025f);
    EXPECT_TRUE(config.Render.DepthOfFieldEnabled);
    EXPECT_FLOAT_EQ(config.Render.DOFFocusDistance, 16.5f);
    EXPECT_FLOAT_EQ(config.Render.DOFFocusRange, 8.0f);
    EXPECT_FLOAT_EQ(config.Render.DOFMaxBlurRadius, 7.5f);
    EXPECT_FLOAT_EQ(config.Render.DOFStrength, 0.8f);
    EXPECT_TRUE(config.Render.SunShaftsEnabled);
    EXPECT_FLOAT_EQ(config.Render.SunShaftsStrength, 0.6f);
    EXPECT_FLOAT_EQ(config.Render.SunShaftsDensity, 1.1f);
    EXPECT_FLOAT_EQ(config.Render.SunShaftsDecay, 0.92f);
    EXPECT_EQ(config.Render.CascadeCount, 4);
    EXPECT_EQ(config.Render.CascadeResolution, 2048);
    EXPECT_FLOAT_EQ(config.Render.CascadeMaxDistance, 96.0f);
    EXPECT_FLOAT_EQ(config.Render.PCSSMaxPenumbraTexels, 4.5f);
    EXPECT_TRUE(config.Render.VolumetricShaftsEnabled);
    EXPECT_FLOAT_EQ(config.Render.VolumetricShaftsShadowStrength, 0.85f);
    EXPECT_FLOAT_EQ(config.Render.VolumetricShaftsBoost, 1.75f);

    const auto serialized = config.ToJson();
    GameConfig reloaded;
    reloaded.Load(serialized);
    EXPECT_TRUE(reloaded.Render.AtmosphereEnabled);
    EXPECT_TRUE(reloaded.Render.VolumetricFogEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.FogDensity, 0.0025f);
    EXPECT_FLOAT_EQ(reloaded.Render.FogAnisotropy, 0.8f);
    EXPECT_EQ(reloaded.Render.FogStepCount, 48);
    EXPECT_FLOAT_EQ(reloaded.Render.SunDirectionY, 0.25f);
    EXPECT_TRUE(reloaded.Render.MotionBlurEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.MotionBlurStrength, 0.65f);
    EXPECT_TRUE(reloaded.Render.DepthOfFieldEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.DOFFocusDistance, 16.5f);
    EXPECT_FLOAT_EQ(reloaded.Render.DOFStrength, 0.8f);
    EXPECT_TRUE(reloaded.Render.SunShaftsEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.SunShaftsStrength, 0.6f);
    EXPECT_FLOAT_EQ(reloaded.Render.SunShaftsDecay, 0.92f);
    EXPECT_EQ(reloaded.Render.CascadeCount, 4);
    EXPECT_EQ(reloaded.Render.CascadeResolution, 2048);
    EXPECT_FLOAT_EQ(reloaded.Render.PCSSMaxPenumbraTexels, 4.5f);
    EXPECT_TRUE(reloaded.Render.VolumetricShaftsEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.VolumetricShaftsBoost, 1.75f);
}

TEST(Stage11Atmosphere, LensEffectsDefaultOptInAndConstantLayout)
{
    Aether::Renderer::Stage7Config config;
    EXPECT_FALSE(config.MotionBlurEnabled);
    EXPECT_FALSE(config.DepthOfFieldEnabled);
    EXPECT_FLOAT_EQ(config.MotionBlurStrength, 0.5f);
    EXPECT_FLOAT_EQ(config.MotionBlurMaxVelocity, 0.04f);
    EXPECT_FLOAT_EQ(config.DOFFocusDistance, 20.0f);
    EXPECT_FLOAT_EQ(config.DOFFocusRange, 12.0f);
    EXPECT_FLOAT_EQ(config.DOFMaxBlurRadius, 6.0f);
    EXPECT_FLOAT_EQ(config.DOFStrength, 0.6f);
    // M6-02 appends Params12 (bloom fallback white veil opt-out) at the end;
    // all existing field offsets remain unchanged.
    EXPECT_EQ(sizeof(Aether::Renderer::PostConstants), 480u);
    EXPECT_FALSE(config.SunShaftsEnabled);
    EXPECT_FLOAT_EQ(config.SunShaftsStrength, 0.35f);
    EXPECT_FLOAT_EQ(config.SunShaftsDensity, 0.9f);
    EXPECT_FLOAT_EQ(config.SunShaftsDecay, 0.94f);
    EXPECT_TRUE(config.BloomFallbackWhiteVeilEnabled);
    GameConfig gameConfig;
    EXPECT_FALSE(gameConfig.Render.MotionBlurEnabled);
    EXPECT_FALSE(gameConfig.Render.DepthOfFieldEnabled);
    EXPECT_FALSE(gameConfig.Render.SunShaftsEnabled);
}

TEST(Stage11Atmosphere, RenderGraphAcceptsAtmosphereFogPassDependencies)
{
    using namespace Aether::Renderer;
    using namespace Aether::RHI;

    // A dummy RHI texture pointer is sufficient for graph dependency validation.
    RHITexture* fakeTexture = reinterpret_cast<RHITexture*>(0x1000);
    RenderGraph graph;
    RenderGraphResource hdr{ "HDR", fakeTexture, RHIResourceState::RenderTarget };
    RenderGraphResource depth{ "Depth", fakeTexture, RHIResourceState::DepthWrite };
    RenderGraphResource atmosphere{ "Atmosphere", fakeTexture,
                                    RHIResourceState::ShaderResource };
    ASSERT_TRUE(graph.AddResource(hdr));
    ASSERT_TRUE(graph.AddResource(depth));
    ASSERT_TRUE(graph.AddResource(atmosphere));

    RenderGraphPass geometryPass;
    geometryPass.Name = "Geometry";
    geometryPass.Reads = { "Depth" };
    geometryPass.Writes = { "HDR" };
    geometryPass.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(geometryPass));

    RenderGraphPass pass;
    pass.Name = "AtmosphereFog";
    pass.Reads = { "HDR", "Depth" };
    pass.Writes = { "Atmosphere" };
    pass.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(pass));
    ASSERT_TRUE(graph.Compile());
    EXPECT_EQ(graph.GetDependencyCount(), 1u);

    const auto steps = graph.GetStepDescriptions();
    bool foundAtmospherePass = false;
    bool foundHdrRestore = false;
    for (const auto& step : steps)
    {
        if (step.PassName == "AtmosphereFog")
        {
            foundAtmospherePass = true;
        }
        if (step.Type == Aether::Renderer::RenderGraphStepInfo::Kind::Transition &&
            step.ResourceName == "HDR" &&
            step.After == RHIResourceState::RenderTarget)
        {
            foundHdrRestore = true;
        }
    }
    EXPECT_TRUE(foundAtmospherePass);
    EXPECT_TRUE(foundHdrRestore);

    // Read/write hazards on HDR must still be rejected.
    RenderGraph badGraph;
    ASSERT_TRUE(badGraph.AddResource(hdr));
    RenderGraphPass badPass;
    badPass.Name = "BadAtmosphere";
    badPass.Reads = { "HDR" };
    badPass.Writes = { "HDR" };
    badPass.Execute = [](RHICommandList&) {};
    EXPECT_FALSE(badGraph.AddPass(badPass));
}

TEST(Stage11Atmosphere, RenderGraphAcceptsMotionBlurAndDepthOfFieldChain)
{
    using namespace Aether::Renderer;
    using namespace Aether::RHI;

    RHITexture* fakeTexture = reinterpret_cast<RHITexture*>(0x1000);
    RenderGraph graph;
    RenderGraphResource history{ "History0", fakeTexture,
                                 RHIResourceState::ShaderResource };
    RenderGraphResource depth{ "Depth", fakeTexture, RHIResourceState::DepthWrite };
    RenderGraphResource mb{ "MotionBlur", fakeTexture,
                            RHIResourceState::ShaderResource };
    RenderGraphResource dof{ "DepthOfField", fakeTexture,
                             RHIResourceState::ShaderResource };
    ASSERT_TRUE(graph.AddResource(history));
    ASSERT_TRUE(graph.AddResource(depth));
    ASSERT_TRUE(graph.AddResource(mb));
    ASSERT_TRUE(graph.AddResource(dof));

    RenderGraphPass motionBlur;
    motionBlur.Name = "MotionBlur";
    motionBlur.Reads = { "History0", "Depth" };
    motionBlur.Writes = { "MotionBlur" };
    motionBlur.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(motionBlur));

    RenderGraphPass depthOfField;
    depthOfField.Name = "DepthOfField";
    depthOfField.Reads = { "MotionBlur", "Depth" };
    depthOfField.Writes = { "DepthOfField" };
    depthOfField.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(depthOfField));

    RenderGraphPass finalPass;
    finalPass.Name = "PostFinal";
    finalPass.Reads = { "DepthOfField" };
    finalPass.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(finalPass));
    ASSERT_TRUE(graph.Compile());
    EXPECT_EQ(graph.GetDependencyCount(), 2u);

    // MotionBlur must precede DepthOfField in the compiled step order.
    const auto steps = graph.GetStepDescriptions();
    uint32_t mbIndex = ~0u;
    uint32_t dofIndex = ~0u;
    for (uint32_t i = 0u; i < steps.size(); ++i)
    {
        if (steps[i].PassName == "MotionBlur") mbIndex = i;
        if (steps[i].PassName == "DepthOfField") dofIndex = i;
    }
    ASSERT_NE(mbIndex, ~0u);
    ASSERT_NE(dofIndex, ~0u);
    EXPECT_LT(mbIndex, dofIndex);
}

TEST(Stage11Atmosphere, RenderGraphAcceptsLightShaftsPass)
{
    using namespace Aether::Renderer;
    using namespace Aether::RHI;

    RHITexture* fakeTexture = reinterpret_cast<RHITexture*>(0x1000);
    RenderGraph graph;
    RenderGraphResource hdr{ "HDR", fakeTexture, RHIResourceState::RenderTarget };
    RenderGraphResource depth{ "Depth", fakeTexture, RHIResourceState::DepthWrite };
    RenderGraphResource shafts{ "LightShafts", fakeTexture,
                                RHIResourceState::ShaderResource };
    ASSERT_TRUE(graph.AddResource(hdr));
    ASSERT_TRUE(graph.AddResource(depth));
    ASSERT_TRUE(graph.AddResource(shafts));
    RenderGraphResource bloom{ "BloomA", fakeTexture,
                               RHIResourceState::ShaderResource };
    ASSERT_TRUE(graph.AddResource(bloom));

    RenderGraphPass pass;
    pass.Name = "LightShafts";
    pass.Reads = { "HDR", "Depth" };
    pass.Writes = { "LightShafts" };
    pass.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(pass));

    RenderGraphPass consumer;
    consumer.Name = "BloomBright";
    consumer.Reads = { "LightShafts" };
    consumer.Writes = { "BloomA" };
    consumer.Execute = [](RHICommandList&) {};
    ASSERT_TRUE(graph.AddPass(consumer));
    ASSERT_TRUE(graph.Compile());
    EXPECT_EQ(graph.GetDependencyCount(), 1u);

    // No self read/write hazard on LightShafts itself.
    RenderGraph badGraph;
    ASSERT_TRUE(badGraph.AddResource(shafts));
    RenderGraphPass badPass;
    badPass.Name = "BadLightShafts";
    badPass.Reads = { "LightShafts" };
    badPass.Writes = { "LightShafts" };
    badPass.Execute = [](RHICommandList&) {};
    EXPECT_FALSE(badGraph.AddPass(badPass));
}

TEST(M6QualityConfig, PresetsDebugViewsAndWhiteVeilOptOut)
{
    GameConfig cfg;
    cfg.Render.ApplyQualityPreset("low");
    EXPECT_EQ(cfg.Render.QualityPreset, "Low");
    EXPECT_FALSE(cfg.Render.SSAOEnabled);
    EXPECT_FALSE(cfg.Render.TAAEnabled);
    EXPECT_EQ(cfg.Render.CascadeCount, 2);
    EXPECT_EQ(cfg.Render.FogStepCount, 8);
    EXPECT_EQ(cfg.Render.PCSSMaxPenumbraTexels, 0.0f);

    cfg.Render.ApplyQualityPreset("cinematic");
    EXPECT_TRUE(cfg.Render.VolumetricFogEnabled);
    EXPECT_TRUE(cfg.Render.MotionBlurEnabled);
    EXPECT_TRUE(cfg.Render.DepthOfFieldEnabled);
    EXPECT_TRUE(cfg.Render.SunShaftsEnabled);
    EXPECT_EQ(cfg.Render.FogStepCount, 24);

    cfg.Render.ApplyQualityPreset("high");
    EXPECT_TRUE(cfg.Render.SSAOEnabled);
    EXPECT_FALSE(cfg.Render.MotionBlurEnabled);
    EXPECT_EQ(cfg.Render.CascadeCount, 4);
    EXPECT_EQ(cfg.Render.DebugViewMode, 0);

    EXPECT_TRUE(cfg.ApplyCommandLineOverrides(
        "--quality=medium --debugView=albedo --bloom=false --bloomFallbackWhiteVeil=0"));
    EXPECT_EQ(cfg.Render.QualityPreset, "Medium");
    EXPECT_EQ(cfg.Render.DebugViewMode, 1);
    EXPECT_FALSE(cfg.Render.BloomEnabled);
    EXPECT_FALSE(cfg.Render.BloomFallbackWhiteVeilEnabled);

    EXPECT_TRUE(cfg.ApplyCommandLineOverrides("--debugView=10"));
    EXPECT_EQ(cfg.Render.DebugViewMode, 10);
}
