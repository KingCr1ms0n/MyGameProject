#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/Skeleton.h"

namespace Aether::Animation
{

// Per-bone influence in [0,1]; an empty mask treats every bone as 1.0.
struct BoneMask
{
    std::vector<float> Weights;

    static BoneMask Uniform(uint32_t boneCount, float weight = 1.0f);
    static BoneMask FromBoneNames(
        const Skeleton& skeleton, const std::vector<std::string>& names, float weight = 1.0f);

    float GetWeight(uint32_t boneIndex) const noexcept
    {
        if (Weights.empty()) return 1.0f;
        return boneIndex < Weights.size() ? Weights[boneIndex] : 0.0f;
    }
};

enum class LayerBlendMode : uint32_t
{
    Override,
    Additive
};

struct AnimationLayer
{
    std::string Name;
    float Weight = 1.0f;
    LayerBlendMode BlendMode = LayerBlendMode::Override;
    BoneMask Mask;
    AnimationPose Pose;
    // Optional reference pose for additive deltas; empty means skeleton rest pose.
    AnimationPose AdditiveReference;
};

// Composites one layer over basePose. Returns false on bone-count mismatch.
bool CompositeLayerPose(
    const AnimationPose& basePose, const AnimationLayer& layer,
    const Skeleton& skeleton, AnimationPose& outPose) noexcept;

// Ordered stack of override / additive layers applied on top of a base pose.
class AnimationLayerStack
{
public:
    bool AddLayer(AnimationLayer layer);
    bool RemoveLayer(const std::string& name);
    bool SetLayerWeight(const std::string& name, float weight);
    bool SetLayerPose(const std::string& name, AnimationPose pose);
    bool SetLayerAdditiveReference(const std::string& name, AnimationPose reference);
    const AnimationLayer* FindLayer(const std::string& name) const noexcept;
    uint32_t GetLayerCount() const noexcept { return static_cast<uint32_t>(m_layers.size()); }
    void Clear() noexcept { m_layers.clear(); }

    bool Composite(
        const AnimationPose& basePose, const Skeleton& skeleton,
        AnimationPose& outPose) const noexcept;

private:
    std::vector<AnimationLayer> m_layers;
};

} // namespace Aether::Animation
