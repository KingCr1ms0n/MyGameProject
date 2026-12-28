#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "Game/GameConfig.h"
#include "Game/GameProject.h"
#include "Renderer/Graph/RenderGraph.h"
#include "Renderer/PostProcess/ModernPipeline.h"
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
            "sunDirection": [ 0.8, 0.25, -0.54 ]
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
    EXPECT_EQ(sizeof(Aether::Renderer::AtmosphereConstants), 80u);
    EXPECT_EQ(config.FogStepCount, 16u);
    EXPECT_FLOAT_EQ(config.FogAnisotropy, 0.72f);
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

    const auto serialized = config.ToJson();
    GameConfig reloaded;
    reloaded.Load(serialized);
    EXPECT_TRUE(reloaded.Render.AtmosphereEnabled);
    EXPECT_TRUE(reloaded.Render.VolumetricFogEnabled);
    EXPECT_FLOAT_EQ(reloaded.Render.FogDensity, 0.0025f);
    EXPECT_FLOAT_EQ(reloaded.Render.FogAnisotropy, 0.8f);
    EXPECT_EQ(reloaded.Render.FogStepCount, 48);
    EXPECT_FLOAT_EQ(reloaded.Render.SunDirectionY, 0.25f);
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
