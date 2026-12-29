#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Scene/RenderItem.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "World/Spline/RoadSystem.h"
#include "World/Vegetation/VegetationSystem.h"
#include "World/Water/WaterSystem.h"

namespace Aether::Editor
{

// OW-019 / OW-025: renders the editor-authored terrain, vegetation density,
// road splines and water regions through the engine's existing RenderItem
// pipeline (Editor and Runtime therefore share the same rendering core).
class EnvironmentPreview
{
public:
    bool Initialize(RHI::RHIDevice& device, RHI::RHICommandQueue& queue,
        RHI::RHIFence& fence);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_device != nullptr; }

    bool Rebuild(const EnvironmentEditDocument& document,
        const World::VegetationSystem* vegetation,
        const World::RoadSystem* roads,
        const World::WaterSystem* water);

    void AppendRenderItems(std::vector<Renderer::RenderItem>& items) const;
    std::size_t GetMeshCount() const noexcept { return m_meshes.size(); }
    std::size_t GetTriangleCount() const noexcept;

    // Pure CPU geometry builder shared by the editor preview and the GPU
    // edit/save/reload/render regression tests.
    static std::vector<Renderer::MeshData> BuildCpuMeshes(
        const EnvironmentEditDocument& document,
        const World::VegetationSystem* vegetation,
        const World::RoadSystem* roads,
        const World::WaterSystem* water);

private:
    RHI::RHIDevice* m_device = nullptr;
    RHI::RHICommandQueue* m_queue = nullptr;
    RHI::RHIFence* m_fence = nullptr;
    std::vector<std::unique_ptr<Renderer::Mesh>> m_meshes;
};

} // namespace Aether::Editor
