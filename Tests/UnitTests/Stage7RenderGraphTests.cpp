#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "Renderer/Graph/RenderGraph.h"
#include "RHI/RHIResource.h"

namespace
{

using namespace Aether::RHI;
using namespace Aether::Renderer;

// Minimal RHIResource stand-in for CPU-only RenderGraph dependency tests.
class MockResource final : public RHIResource
{
public:
    explicit MockResource(std::string name) : m_name(std::move(name)) {}
    const std::string& GetName() const { return m_name; }

private:
    std::string m_name;
};

TEST(RenderGraphTests, CompilesDependenciesAndEmitsOrderedBarriers)
{
    MockResource gbuffer("GBuffer");
    MockResource depth("Depth");
    MockResource hdr("HDR");
    MockResource bloom("Bloom");

    RenderGraph graph;
    ASSERT_TRUE(graph.AddResource({ "GBuffer", &gbuffer,
        RHIResourceState::RenderTarget, RHIResourceState::ShaderResource }));
    ASSERT_TRUE(graph.AddResource({ "Depth", &depth,
        RHIResourceState::DepthWrite, RHIResourceState::ShaderResource }));
    ASSERT_TRUE(graph.AddResource({ "HDR", &hdr,
        RHIResourceState::ShaderResource }));
    ASSERT_TRUE(graph.AddResource({ "Bloom", &bloom,
        RHIResourceState::ShaderResource }));

    std::vector<std::string> executed;
    ASSERT_TRUE(graph.AddPass({ "Lighting", { "GBuffer", "Depth" }, { "HDR" },
        RHIResourceState::RenderTarget, [&](RHICommandList&)
        { executed.push_back("Lighting"); } }));
    ASSERT_TRUE(graph.AddPass({ "BloomBright", { "HDR" }, { "Bloom" },
        RHIResourceState::RenderTarget, [&](RHICommandList&)
        { executed.push_back("BloomBright"); } }));
    ASSERT_TRUE(graph.AddPass({ "Composite", { "HDR", "Bloom" }, {},
        RHIResourceState::RenderTarget, [&](RHICommandList&)
        { executed.push_back("Composite"); } }));

    ASSERT_TRUE(graph.Compile()) << graph.GetLastError();
    EXPECT_EQ(graph.GetResourceCount(), 4u);
    EXPECT_EQ(graph.GetPassCount(), 3u);
    EXPECT_EQ(graph.GetDependencyCount(), 3u);

    // GBuffer and Depth -> ShaderResource before Lighting, restored afterwards;
    // HDR -> RenderTarget (Lighting), -> ShaderResource (BloomBright), restored;
    // Bloom -> RenderTarget (BloomBright), -> ShaderResource (Composite).
    EXPECT_GE(graph.GetTransitionCount(), 8u);
    const auto& transitions = graph.GetTransitions();
    EXPECT_EQ(transitions.front().ResourceName, "GBuffer");
    EXPECT_EQ(transitions.front().Before, RHIResourceState::RenderTarget);
    EXPECT_EQ(transitions.front().After, RHIResourceState::ShaderResource);
    EXPECT_EQ(transitions.front().PassName, "Lighting");
    EXPECT_EQ(transitions.back().PassName, "Finalize");

    // Verify RenderTarget -> ShaderResource transition is emitted at the
    // BloomBright boundary for the HDR texture produced by Lighting.
    bool foundHDRRead = false;
    for (const auto& transition : transitions)
    {
        if (transition.ResourceName == "HDR" &&
            transition.Before == RHIResourceState::RenderTarget &&
            transition.After == RHIResourceState::ShaderResource &&
            transition.PassName == "BloomBright")
        {
            foundHDRRead = true;
        }
    }
    EXPECT_TRUE(foundHDRRead);

    // Verify the exact interleaving of barriers and pass executions.
    const auto steps = graph.GetStepDescriptions();
    ASSERT_FALSE(steps.empty());
    std::vector<std::string> passOrder;
    for (const auto& step : steps)
    {
        if (step.Type == RenderGraphStepInfo::Kind::Pass)
        {
            passOrder.push_back(step.PassName);
        }
    }
    EXPECT_EQ(passOrder, (std::vector<std::string>{ "Lighting", "BloomBright", "Composite" }));
    // GBuffer/Depth must transition to ShaderResource before the first pass.
    EXPECT_EQ(steps[0].Type, RenderGraphStepInfo::Kind::Transition);
    EXPECT_EQ(steps[0].ResourceName, "GBuffer");
    EXPECT_EQ(steps[0].After, RHIResourceState::ShaderResource);
    EXPECT_TRUE(executed.empty());
}

TEST(RenderGraphTests, RejectsInvalidDependenciesAndReportsErrors)
{
    MockResource a("A");
    MockResource b("B");
    {
        RenderGraph graph;
        ASSERT_TRUE(graph.AddResource({ "A", &a, RHIResourceState::ShaderResource }));
        ASSERT_TRUE(graph.AddPass({ "MissingInput", { "Unknown" }, { "A" },
            RHIResourceState::RenderTarget, [](RHICommandList&) {} }));
        EXPECT_FALSE(graph.Compile());
        EXPECT_NE(graph.GetLastError().find("Unknown"), std::string::npos);
    }
    {
        RenderGraph graph;
        ASSERT_TRUE(graph.AddResource({ "A", &a, RHIResourceState::ShaderResource }));
        ASSERT_TRUE(graph.AddResource({ "B", &b, RHIResourceState::ShaderResource }));
        EXPECT_FALSE(graph.AddPass({ "Hazard", { "A" }, { "A" },
            RHIResourceState::RenderTarget, [](RHICommandList&) {} }));
        EXPECT_NE(graph.GetLastError().find("Read/write hazard"), std::string::npos);
    }
    {
        RenderGraph graph;
        ASSERT_TRUE(graph.AddResource({ "A", &a, RHIResourceState::ShaderResource }));
        EXPECT_FALSE(graph.AddPass({ "NoCallback", {}, { "A" },
            RHIResourceState::RenderTarget, {} }));
        EXPECT_FALSE(graph.AddResource({ "A", &b, RHIResourceState::ShaderResource }));
        ASSERT_TRUE(graph.Compile()) << graph.GetLastError();
        EXPECT_FALSE(graph.AddPass({ "PostCompile", {}, {},
            RHIResourceState::RenderTarget, [](RHICommandList&) {} }));
        graph.Clear();
        EXPECT_EQ(graph.GetResourceCount(), 0u);
    }
}

TEST(RenderGraphTests, ConsecutiveWritesEmitOrderingBarrier)
{
    MockResource a("A");
    RenderGraph graph;
    ASSERT_TRUE(graph.AddResource({ "A", &a, RHIResourceState::ShaderResource }));
    ASSERT_TRUE(graph.AddPass({ "Write1", {}, { "A" },
        RHIResourceState::RenderTarget, [](RHICommandList&) {} }));
    ASSERT_TRUE(graph.AddPass({ "Write2", {}, { "A" },
        RHIResourceState::RenderTarget, [](RHICommandList&) {} }));
    ASSERT_TRUE(graph.Compile()) << graph.GetLastError();

    bool foundOrderingBarrier = false;
    for (const auto& transition : graph.GetTransitions())
    {
        if (transition.PassName == "Write2" &&
            transition.Before == RHIResourceState::RenderTarget &&
            transition.After == RHIResourceState::RenderTarget)
        {
            foundOrderingBarrier = true;
        }
    }
    EXPECT_TRUE(foundOrderingBarrier);
}

} // namespace
