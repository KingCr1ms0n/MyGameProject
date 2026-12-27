#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Data-driven animation binding. Runtime Skeleton / AnimationClip objects and
// the AnimationController are owned by the animation system keyed by EntityId.
struct AnimationComponent
{
    std::string SkeletonPath; // "path#skeletonIndex" or asset path
    std::vector<std::string> ClipPaths; // "path#clipIndex"
    uint32_t InitialClip = 0;
    float Speed = 1.0f;
    bool Loop = true;
    bool AutoPlay = true;
    bool Enabled = true;
};

} // namespace Aether::Scene
