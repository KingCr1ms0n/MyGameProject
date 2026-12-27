#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "RHI/RHICommandList.h"
#include "RHI/RHIResource.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

// Declarative render graph: passes declare the resources they read and write,
// and compilation derives the exact RHI resource state transitions (barriers)
// between passes and restores every resource to its initial state at the end.
// The graph never owns GPU resources; callers keep them alive for the frame.
struct RenderGraphResource
{
    std::string Name;
    RHI::RHIResource* Resource = nullptr;
    RHI::RHIResourceState InitialState = RHI::RHIResourceState::ShaderResource;
    // State required when a pass lists this resource in Reads.
    RHI::RHIResourceState ReadState = RHI::RHIResourceState::ShaderResource;
};

struct RenderGraphPass
{
    std::string Name;
    std::vector<std::string> Reads;
    std::vector<std::string> Writes;
    // State required for every resource in Writes (e.g. RenderTarget or DepthWrite).
    RHI::RHIResourceState WriteState = RHI::RHIResourceState::RenderTarget;
    std::function<void(RHI::RHICommandList&)> Execute;
};

struct RenderGraphTransition
{
    std::string ResourceName;
    std::string PassName; // "Finalize" for end-of-frame state restoration
    RHI::RHIResourceState Before = RHI::RHIResourceState::Common;
    RHI::RHIResourceState After = RHI::RHIResourceState::Common;
};

struct RenderGraphStepInfo
{
    enum class Kind : uint8_t { Transition, Pass };
    Kind Type = Kind::Pass;
    std::string ResourceName; // populated for Transition steps
    std::string PassName;     // populated for Pass steps
    RHI::RHIResourceState Before = RHI::RHIResourceState::Common;
    RHI::RHIResourceState After = RHI::RHIResourceState::Common;
};

class RenderGraph
{
public:
    bool AddResource(const RenderGraphResource& resource);
    bool AddPass(const RenderGraphPass& pass);

    // Validates dependencies and precomputes all barriers. Returns false with
    // GetLastError() populated on invalid graphs (unknown resource, duplicate
    // names, read/write hazard on the same pass, or missing execute callback).
    bool Compile();
    bool IsCompiled() const { return m_compiled; }

    // Emits barriers and executes passes in declaration order on commandList.
    bool Execute(RHI::RHICommandList& commandList) const;

    const std::string& GetLastError() const { return m_lastError; }
    uint32_t GetResourceCount() const { return static_cast<uint32_t>(m_resources.size()); }
    uint32_t GetPassCount() const { return static_cast<uint32_t>(m_passes.size()); }
    uint32_t GetTransitionCount() const { return static_cast<uint32_t>(m_transitions.size()); }
    const std::vector<RenderGraphTransition>& GetTransitions() const { return m_transitions; }
    std::vector<RenderGraphStepInfo> GetStepDescriptions() const;
    // True when a pass reads a resource produced by an earlier pass in this graph.
    uint32_t GetDependencyCount() const { return m_dependencyCount; }

    void Clear();

private:
    struct Step
    {
        enum class Kind : uint8_t { Transition, Pass };
        Kind Type = Kind::Pass;
        RHI::RHIResource* Resource = nullptr;
        RHI::RHIResourceState Before = RHI::RHIResourceState::Common;
        RHI::RHIResourceState After = RHI::RHIResourceState::Common;
        std::string ResourceName;
        std::string PassName;
        std::function<void(RHI::RHICommandList&)> Execute;
    };

    std::vector<RenderGraphResource> m_resources;
    std::vector<RenderGraphPass> m_passes;
    std::vector<RenderGraphTransition> m_transitions;
    std::vector<Step> m_steps;
    std::string m_lastError;
    uint32_t m_dependencyCount = 0;
    bool m_compiled = false;
};

} // namespace Aether::Renderer
