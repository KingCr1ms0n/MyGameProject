#include "Animation/BlendTree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace Aether::Animation
{

namespace
{

constexpr float kEpsilon = 1e-5f;

void NormalizeWeights(std::vector<float>& weights) noexcept
{
    float sum = 0.0f;
    for (float w : weights)
    {
        sum += w;
    }
    if (sum <= kEpsilon)
    {
        std::fill(weights.begin(), weights.end(), 0.0f);
        if (!weights.empty())
        {
            weights.front() = 1.0f;
        }
        return;
    }
    for (float& w : weights)
    {
        w /= sum;
    }
}

float AdvanceClipTime(const AnimationClip& clip, float current, float deltaTime) noexcept
{
    const float duration = clip.GetDuration();
    float next = current + std::max(0.0f, deltaTime);
    if (duration > 0.0f)
    {
        if (clip.Loop)
        {
            next = std::fmod(next, duration);
        }
        else
        {
            next = std::min(next, duration);
        }
    }
    return next;
}

} // namespace

void BlendTree::SetType(BlendTreeType type) noexcept
{
    if (m_type != type)
    {
        m_type = type;
        m_nodeTimes.clear();
    }
}

bool BlendTree::AddNode(BlendNode node)
{
    if (!node.Clip || node.Name.empty())
    {
        return false;
    }
    m_nodes.push_back(std::move(node));
    m_nodeTimes.resize(m_nodes.size(), 0.0f);
    m_lastWeights.assign(m_nodes.size(), 0.0f);
    return true;
}

void BlendTree::ClearNodes() noexcept
{
    m_nodes.clear();
    m_nodeTimes.clear();
    m_lastWeights.clear();
}

bool BlendTree::ComputeWeights1D(float value, std::vector<float>& outWeights) const noexcept
{
    const std::size_t count = m_nodes.size();
    outWeights.assign(count, 0.0f);
    if (count == 0)
    {
        return false;
    }
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b)
    {
        return m_nodes[a].Threshold < m_nodes[b].Threshold;
    });

    if (count == 1 || value <= m_nodes[order.front()].Threshold)
    {
        outWeights[order.front()] = 1.0f;
        return true;
    }
    if (value >= m_nodes[order.back()].Threshold)
    {
        outWeights[order.back()] = 1.0f;
        return true;
    }

    for (std::size_t i = 0; i + 1 < count; ++i)
    {
        const float low = m_nodes[order[i]].Threshold;
        const float high = m_nodes[order[i + 1]].Threshold;
        if (value >= low && value <= high)
        {
            const float span = high - low;
            const float t = span > kEpsilon ? (value - low) / span : 0.0f;
            outWeights[order[i]] = 1.0f - t;
            outWeights[order[i + 1]] = t;
            return true;
        }
    }
    outWeights[order.back()] = 1.0f;
    return true;
}

bool BlendTree::ComputeWeights2D(
    float x, float y, std::vector<float>& outWeights) const noexcept
{
    const std::size_t count = m_nodes.size();
    outWeights.assign(count, 0.0f);
    if (count == 0)
    {
        return false;
    }
    if (count == 1)
    {
        outWeights[0] = 1.0f;
        return true;
    }

    const Math::Vector2 point{ x, y };
    if (count == 2)
    {
        const Math::Vector2 a = m_nodes[0].Position;
        const Math::Vector2 ab = m_nodes[1].Position - a;
        const float lenSq = ab.X * ab.X + ab.Y * ab.Y;
        const float t = lenSq > kEpsilon
            ? std::clamp(((point.X - a.X) * ab.X + (point.Y - a.Y) * ab.Y) / lenSq, 0.0f, 1.0f)
            : 0.0f;
        outWeights[0] = 1.0f - t;
        outWeights[1] = t;
        return true;
    }

    if (count == 3)
    {
        const Math::Vector2 a = m_nodes[0].Position;
        const Math::Vector2 b = m_nodes[1].Position;
        const Math::Vector2 c = m_nodes[2].Position;
        const float v0x = b.X - a.X, v0y = b.Y - a.Y;
        const float v1x = c.X - a.X, v1y = c.Y - a.Y;
        const float v2x = point.X - a.X, v2y = point.Y - a.Y;
        const float denom = v0x * v1y - v1x * v0y;
        if (std::fabs(denom) > kEpsilon)
        {
            const float v = (v2x * v1y - v1x * v2y) / denom;
            const float w = (v0x * v2y - v2x * v0y) / denom;
            const float u = 1.0f - v - w;
            if (u >= -kEpsilon && v >= -kEpsilon && w >= -kEpsilon)
            {
                outWeights[0] = std::max(0.0f, u);
                outWeights[1] = std::max(0.0f, v);
                outWeights[2] = std::max(0.0f, w);
                NormalizeWeights(outWeights);
                return true;
            }
        }
        // Outside the triangle: clamp to the nearest edge by projecting onto
        // the closest interpolated pair, then fall through to inverse distance.
    }

    if (count == 4)
    {
        // Canonical quad ordering by (y, x): BL, BR, TL, TR.
        std::array<std::size_t, 4> corners;
        std::iota(corners.begin(), corners.end(), 0u);
        std::stable_sort(corners.begin(), corners.end(), [this](std::size_t a, std::size_t b)
        {
            const float ay = m_nodes[a].Position.Y, by = m_nodes[b].Position.Y;
            if (std::fabs(ay - by) > kEpsilon)
            {
                return ay < by;
            }
            return m_nodes[a].Position.X < m_nodes[b].Position.X;
        });
        const float minX = std::min(m_nodes[corners[0]].Position.X, m_nodes[corners[1]].Position.X);
        const float maxX = std::max(m_nodes[corners[0]].Position.X, m_nodes[corners[1]].Position.X);
        const float minY = std::min(m_nodes[corners[0]].Position.Y, m_nodes[corners[2]].Position.Y);
        const float maxY = std::max(m_nodes[corners[0]].Position.Y, m_nodes[corners[2]].Position.Y);
        const float spanX = maxX - minX;
        const float spanY = maxY - minY;
        if (spanX > kEpsilon && spanY > kEpsilon)
        {
            const float u = std::clamp((x - minX) / spanX, 0.0f, 1.0f);
            const float v = std::clamp((y - minY) / spanY, 0.0f, 1.0f);
            outWeights[corners[0]] = (1.0f - u) * (1.0f - v);
            outWeights[corners[1]] = u * (1.0f - v);
            outWeights[corners[2]] = (1.0f - u) * v;
            outWeights[corners[3]] = u * v;
            return true;
        }
    }

    // Generic inverse-square-distance fallback (also handles outside-triangle
    // and degenerate layouts) with exact weight at coincident nodes.
    float sum = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        const float dx = m_nodes[i].Position.X - x;
        const float dy = m_nodes[i].Position.Y - y;
        const float distSq = dx * dx + dy * dy;
        if (distSq <= kEpsilon * kEpsilon)
        {
            std::fill(outWeights.begin(), outWeights.end(), 0.0f);
            outWeights[i] = 1.0f;
            return true;
        }
        outWeights[i] = 1.0f / (distSq + 1e-4f);
        sum += outWeights[i];
    }
    if (sum <= kEpsilon)
    {
        outWeights.front() = 1.0f;
        return true;
    }
    for (float& w : outWeights)
    {
        w /= sum;
    }
    return true;
}

bool BlendTree::ComputeWeights(
    const AnimationParameters& parameters, std::vector<float>& outWeights) const noexcept
{
    if (m_nodes.empty())
    {
        outWeights.clear();
        return false;
    }
    const float x = parameters.Get(m_paramX, 0.0f);
    const bool ok = m_type == BlendTreeType::OneD
        ? ComputeWeights1D(x, outWeights)
        : ComputeWeights2D(x, parameters.Get(m_paramY, 0.0f), outWeights);
    if (ok)
    {
        NormalizeWeights(outWeights);
    }
    return ok;
}

bool BlendTree::SampleBlended(
    const std::vector<float>& weights, const std::vector<float>& times,
    const Skeleton& skeleton, AnimationPose& outPose,
    std::vector<Math::Matrix4x4>* outSkinningMatrices) const noexcept
{
    const std::size_t boneCount = skeleton.GetBoneCount();
    if (m_nodes.empty() || weights.size() != m_nodes.size() ||
        times.size() != m_nodes.size() || boneCount == 0)
    {
        return false;
    }

    outPose.Bones.assign(boneCount, BoneTransform{});
    bool initialized = false;
    float rotationWeightSum = 0.0f;

    for (std::size_t n = 0; n < m_nodes.size(); ++n)
    {
        const float weight = weights[n];
        if (weight <= kEpsilon)
        {
            continue;
        }
        AnimationPose nodePose;
        if (!m_nodes[n].Clip->Sample(times[n], skeleton, nodePose.Bones) ||
            nodePose.Bones.size() != boneCount)
        {
            return false;
        }
        for (std::size_t b = 0; b < boneCount; ++b)
        {
            BoneTransform& dst = outPose.Bones[b];
            const BoneTransform& src = nodePose.Bones[b];
            dst.Translation = dst.Translation + src.Translation * weight;
            dst.Scale = dst.Scale + src.Scale * weight;
            if (!initialized)
            {
                dst.Rotation = src.Rotation;
            }
            else
            {
                const float blend = weight / (rotationWeightSum + weight);
                dst.Rotation = QuaternionSlerp(dst.Rotation, src.Rotation, blend);
            }
        }
        initialized = true;
        rotationWeightSum += weight;
    }

    if (!initialized)
    {
        outPose.Bones = skeleton.GetRestPose();
    }
    else
    {
        for (BoneTransform& bone : outPose.Bones)
        {
            bone.Rotation = QuaternionNormalize(bone.Rotation);
        }
    }

    if (outSkinningMatrices)
    {
        return skeleton.ComputeSkinningMatrices(outPose.Bones, *outSkinningMatrices);
    }
    return true;
}

bool BlendTree::Evaluate(
    float deltaTime, const AnimationParameters& parameters,
    const Skeleton& skeleton, AnimationPose& outPose,
    std::vector<Math::Matrix4x4>* outSkinningMatrices)
{
    std::vector<float> weights;
    if (!ComputeWeights(parameters, weights))
    {
        return false;
    }
    m_lastWeights = weights;
    for (std::size_t i = 0; i < m_nodes.size(); ++i)
    {
        m_nodeTimes[i] = AdvanceClipTime(
            *m_nodes[i].Clip, m_nodeTimes[i], deltaTime * m_nodes[i].Speed);
    }
    return SampleBlended(weights, m_nodeTimes, skeleton, outPose, outSkinningMatrices);
}

bool BlendTree::EvaluateAt(
    float clipTime, const AnimationParameters& parameters,
    const Skeleton& skeleton, AnimationPose& outPose,
    std::vector<Math::Matrix4x4>* outSkinningMatrices) const
{
    std::vector<float> weights;
    if (!ComputeWeights(parameters, weights))
    {
        return false;
    }
    std::vector<float> times(m_nodes.size(), clipTime);
    return SampleBlended(weights, times, skeleton, outPose, outSkinningMatrices);
}

} // namespace Aether::Animation
