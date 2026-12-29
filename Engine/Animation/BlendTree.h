#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/AnimationParameters.h"
#include "Animation/Skeleton.h"
#include "Core/Math/Vector2.h"

namespace Aether::Animation
{

enum class BlendTreeType : uint32_t
{
    OneD,
    TwoD
};

struct BlendNode
{
    std::string Name;
    std::shared_ptr<const AnimationClip> Clip;
    // 1D threshold or 2D blend-space coordinate.
    float Threshold = 0.0f;
    Math::Vector2 Position{};
    float Speed = 1.0f;
};

// Parameterized 1D / 2D pose blending. 1D uses piecewise-linear interpolation
// over sorted thresholds; 2D supports segment (2 nodes), barycentric triangle
// (3 nodes), bilinear quad (4 nodes) and inverse-distance (N > 4) weights.
class BlendTree
{
public:
    void SetType(BlendTreeType type) noexcept;
    BlendTreeType GetType() const noexcept { return m_type; }

    bool AddNode(BlendNode node);
    void ClearNodes() noexcept;
    uint32_t GetNodeCount() const noexcept { return static_cast<uint32_t>(m_nodes.size()); }
    const BlendNode* GetNode(uint32_t index) const noexcept
    {
        return index < m_nodes.size() ? &m_nodes[index] : nullptr;
    }

    void SetParameterNames(std::string paramX, std::string paramY = {})
    {
        m_paramX = std::move(paramX);
        m_paramY = std::move(paramY);
    }
    const std::string& GetParameterX() const noexcept { return m_paramX; }
    const std::string& GetParameterY() const noexcept { return m_paramY; }

    // Computes one normalized weight [0,1] per node in node insertion order.
    bool ComputeWeights(
        const AnimationParameters& parameters, std::vector<float>& outWeights) const noexcept;

    // Advances per-node clip times by deltaTime and evaluates the blended pose.
    bool Evaluate(
        float deltaTime, const AnimationParameters& parameters,
        const Skeleton& skeleton, AnimationPose& outPose,
        std::vector<Math::Matrix4x4>* outSkinningMatrices = nullptr);

    // Deterministic evaluation with a shared clip time (useful for tests).
    bool EvaluateAt(
        float clipTime, const AnimationParameters& parameters,
        const Skeleton& skeleton, AnimationPose& outPose,
        std::vector<Math::Matrix4x4>* outSkinningMatrices = nullptr) const;

    const std::vector<float>& GetLastWeights() const noexcept { return m_lastWeights; }
    void ResetTimes() noexcept { m_nodeTimes.clear(); }

private:
    bool ComputeWeights1D(float value, std::vector<float>& outWeights) const noexcept;
    bool ComputeWeights2D(
        float x, float y, std::vector<float>& outWeights) const noexcept;
    bool SampleBlended(
        const std::vector<float>& weights, const std::vector<float>& times,
        const Skeleton& skeleton, AnimationPose& outPose,
        std::vector<Math::Matrix4x4>* outSkinningMatrices) const noexcept;

    BlendTreeType m_type = BlendTreeType::OneD;
    std::vector<BlendNode> m_nodes;
    std::vector<float> m_nodeTimes;
    std::vector<float> m_lastWeights;
    std::string m_paramX;
    std::string m_paramY;
};

} // namespace Aether::Animation
