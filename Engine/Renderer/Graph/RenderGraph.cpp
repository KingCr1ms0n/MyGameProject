#include "Renderer/Graph/RenderGraph.h"

#include <algorithm>
#include <map>
#include <unordered_set>

#include "Core/Logging/Log.h"

namespace Aether::Renderer
{

namespace
{

bool HasDuplicates(const std::vector<std::string>& names)
{
    std::unordered_set<std::string> seen;
    for (const std::string& name : names)
    {
        if (!seen.insert(name).second)
        {
            return true;
        }
    }
    return false;
}

} // namespace

bool RenderGraph::AddResource(const RenderGraphResource& resource)
{
    if (m_compiled)
    {
        m_lastError = "Cannot add a resource after Compile()";
        return false;
    }
    if (resource.Name.empty() || !resource.Resource)
    {
        m_lastError = "RenderGraph resource needs a name and a valid RHI resource";
        return false;
    }
    for (const RenderGraphResource& existing : m_resources)
    {
        if (existing.Name == resource.Name)
        {
            m_lastError = "Duplicate render graph resource: " + resource.Name;
            return false;
        }
    }
    m_resources.push_back(resource);
    return true;
}

bool RenderGraph::AddPass(const RenderGraphPass& pass)
{
    if (m_compiled)
    {
        m_lastError = "Cannot add a pass after Compile()";
        return false;
    }
    if (pass.Name.empty() || !pass.Execute)
    {
        m_lastError = "RenderGraph pass needs a name and an execute callback";
        return false;
    }
    if (HasDuplicates(pass.Reads) || HasDuplicates(pass.Writes))
    {
        m_lastError = "Duplicate resource reference in pass: " + pass.Name;
        return false;
    }
    for (const std::string& read : pass.Reads)
    {
        if (std::find(pass.Writes.begin(), pass.Writes.end(), read) != pass.Writes.end())
        {
            m_lastError = "Read/write hazard on '" + read + "' in pass " + pass.Name;
            return false;
        }
    }
    m_passes.push_back(pass);
    return true;
}

bool RenderGraph::Compile()
{
    m_lastError.clear();
    m_transitions.clear();
    m_steps.clear();
    m_dependencyCount = 0;
    m_compiled = false;

    std::map<std::string, const RenderGraphResource*> resources;
    for (const RenderGraphResource& resource : m_resources)
    {
        resources[resource.Name] = &resource;
    }
    std::map<std::string, RHI::RHIResourceState> states;
    std::map<std::string, std::string> producers;
    for (const RenderGraphResource& resource : m_resources)
    {
        states[resource.Name] = resource.InitialState;
    }

    auto emitTransition = [this, &resources, &states](
        const std::string& name, const std::string& passName,
        RHI::RHIResourceState after)
    {
        const RHI::RHIResourceState before = states[name];
        RenderGraphTransition transition{ name, passName, before, after };
        Step step;
        step.Type = Step::Kind::Transition;
        step.Resource = resources[name]->Resource;
        step.Before = before;
        step.After = after;
        step.ResourceName = name;
        if (before == after)
        {
            // Same-state ordering barrier between consecutive writes.
            step.Before = before;
            step.After = after;
        }
        m_transitions.push_back(transition);
        m_steps.push_back(step);
        states[name] = after;
    };

    for (const RenderGraphPass& pass : m_passes)
    {
        std::vector<std::pair<std::string, RHI::RHIResourceState>> required;
        for (const std::string& name : pass.Reads)
        {
            const auto it = resources.find(name);
            if (it == resources.end())
            {
                m_lastError = "Unknown resource '" + name + "' read by pass " + pass.Name;
                return false;
            }
            required.emplace_back(name, it->second->ReadState);
            if (producers.count(name) != 0)
            {
                ++m_dependencyCount;
            }
        }
        for (const std::string& name : pass.Writes)
        {
            const auto it = resources.find(name);
            if (it == resources.end())
            {
                m_lastError = "Unknown resource '" + name + "' written by pass " + pass.Name;
                return false;
            }
            required.emplace_back(name, pass.WriteState);
            producers[name] = pass.Name;
        }

        for (const auto& entry : required)
        {
            if (states[entry.first] != entry.second)
            {
                emitTransition(entry.first, pass.Name, entry.second);
            }
            else if (std::find(pass.Writes.begin(), pass.Writes.end(), entry.first) !=
                     pass.Writes.end())
            {
                // Consecutive writes to the same resource need an explicit
                // ordering barrier even when the state does not change.
                emitTransition(entry.first, pass.Name, entry.second);
            }
        }

        Step executeStep;
        executeStep.Type = Step::Kind::Pass;
        executeStep.PassName = pass.Name;
        executeStep.Execute = pass.Execute;
        m_steps.push_back(executeStep);
    }

    // Restore initial states so resources are ready for the next frame (or for
    // CPU readback / screenshot capture after the graph has finished).
    for (const RenderGraphResource& resource : m_resources)
    {
        if (states[resource.Name] != resource.InitialState)
        {
            emitTransition(resource.Name, "Finalize", resource.InitialState);
        }
    }

    m_compiled = true;
    return true;
}

bool RenderGraph::Execute(RHI::RHICommandList& commandList) const
{
    if (!m_compiled)
    {
        AETHER_LOG_ERROR("RenderGraph", "Execute called on an uncompiled graph");
        return false;
    }
    for (const Step& step : m_steps)
    {
        if (step.Type == Step::Kind::Transition)
        {
            if (step.Resource && step.Before != step.After)
            {
                // D3D12 forbids a state transition barrier whose before/after
                // states are identical. Same-state ordering steps are kept in
                // the graph description for validation/debugging; sequential
                // passes on one direct command queue are already ordered.
                commandList.TransitionBarrier(*step.Resource, step.Before, step.After);
            }
        }
        else if (step.Execute)
        {
            step.Execute(commandList);
        }
    }
    return true;
}

std::vector<RenderGraphStepInfo> RenderGraph::GetStepDescriptions() const
{
    std::vector<RenderGraphStepInfo> result;
    result.reserve(m_steps.size());
    for (const Step& step : m_steps)
    {
        RenderGraphStepInfo info;
        info.Type = step.Type == Step::Kind::Transition
            ? RenderGraphStepInfo::Kind::Transition
            : RenderGraphStepInfo::Kind::Pass;
        info.ResourceName = step.ResourceName;
        info.PassName = step.PassName;
        info.Before = step.Before;
        info.After = step.After;
        result.push_back(std::move(info));
    }
    return result;
}

void RenderGraph::Clear()
{
    m_resources.clear();
    m_passes.clear();
    m_transitions.clear();
    m_steps.clear();
    m_lastError.clear();
    m_dependencyCount = 0;
    m_compiled = false;
}

} // namespace Aether::Renderer
