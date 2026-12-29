#include "Animation/AnimationLayer.h"

#include "Animation/AnimationMath.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

namespace
{

constexpr float kEpsilon = 1e-6f;

} // namespace

BoneMask BoneMask::Uniform(uint32_t boneCount, float weight)
{
    BoneMask mask;
    mask.Weights.assign(boneCount, std::clamp(weight, 0.0f, 1.0f));
    return mask;
}

BoneMask BoneMask::FromBoneNames(
    const Skeleton& skeleton, const std::vector<std::string>& names, float weight)
{
    BoneMask mask;
    mask.Weights.assign(skeleton.GetBoneCount(), 0.0f);
    const float clamped = std::clamp(weight, 0.0f, 1.0f);
    for (const std::string& name : names)
    {
        const int32_t index = skeleton.GetBoneIndex(name);
        if (index >= 0 && static_cast<std::size_t>(index) < mask.Weights.size())
        {
            mask.Weights[static_cast<std::size_t>(index)] = clamped;
        }
    }
    return mask;
}

bool CompositeLayerPose(
    const AnimationPose& basePose, const AnimationLayer& layer,
    const Skeleton& skeleton, AnimationPose& outPose) noexcept
{
    const std::size_t boneCount = skeleton.GetBoneCount();
    if (basePose.Bones.size() != boneCount || layer.Pose.Bones.size() != boneCount)
    {
        return false;
    }
    if (!layer.AdditiveReference.Bones.empty() &&
        layer.AdditiveReference.Bones.size() != boneCount)
    {
        return false;
    }

    const AnimationPose restPose{ skeleton.GetRestPose() };
    const AnimationPose& reference = layer.AdditiveReference.Bones.empty()
        ? restPose
        : layer.AdditiveReference;
    const float layerWeight = std::clamp(layer.Weight, 0.0f, 1.0f);

    outPose.Bones.resize(boneCount);
    for (std::size_t b = 0; b < boneCount; ++b)
    {
        const float weight = std::clamp(layerWeight * layer.Mask.GetWeight(static_cast<uint32_t>(b)),
            0.0f, 1.0f);
        const BoneTransform& base = basePose.Bones[b];
        const BoneTransform& src = layer.Pose.Bones[b];
        BoneTransform& result = outPose.Bones[b];

        if (weight <= kEpsilon)
        {
            result = base;
            continue;
        }
        if (layer.BlendMode == LayerBlendMode::Override)
        {
            result.Translation = base.Translation.Lerp(src.Translation, weight);
            result.Scale = base.Scale.Lerp(src.Scale, weight);
            result.Rotation = QuaternionSlerp(base.Rotation, src.Rotation, weight);
        }
        else
        {
            const BoneTransform& ref = reference.Bones[b];
            const Math::Vector3 deltaTranslation = src.Translation - ref.Translation;
            result.Translation = base.Translation + deltaTranslation * weight;

            const Math::Vector4 deltaRotation = MultiplyQuaternions(
                src.Rotation, InverseQuaternion(ref.Rotation));
            const Math::Vector4 rotated = MultiplyQuaternions(deltaRotation, base.Rotation);
            result.Rotation = QuaternionSlerp(base.Rotation, rotated, weight);

            Math::Vector3 scaleRatio{ 1.0f, 1.0f, 1.0f };
            scaleRatio.X = ref.Scale.X > kEpsilon ? src.Scale.X / ref.Scale.X : 1.0f;
            scaleRatio.Y = ref.Scale.Y > kEpsilon ? src.Scale.Y / ref.Scale.Y : 1.0f;
            scaleRatio.Z = ref.Scale.Z > kEpsilon ? src.Scale.Z / ref.Scale.Z : 1.0f;
            result.Scale = {
                base.Scale.X * (1.0f + (scaleRatio.X - 1.0f) * weight),
                base.Scale.Y * (1.0f + (scaleRatio.Y - 1.0f) * weight),
                base.Scale.Z * (1.0f + (scaleRatio.Z - 1.0f) * weight)
            };
        }
    }
    return true;
}

bool AnimationLayerStack::AddLayer(AnimationLayer layer)
{
    if (layer.Name.empty())
    {
        return false;
    }
    for (const AnimationLayer& existing : m_layers)
    {
        if (existing.Name == layer.Name)
        {
            return false;
        }
    }
    m_layers.push_back(std::move(layer));
    return true;
}

bool AnimationLayerStack::RemoveLayer(const std::string& name)
{
    const auto it = std::find_if(m_layers.begin(), m_layers.end(),
        [&name](const AnimationLayer& layer) { return layer.Name == name; });
    if (it == m_layers.end())
    {
        return false;
    }
    m_layers.erase(it);
    return true;
}

bool AnimationLayerStack::SetLayerWeight(const std::string& name, float weight)
{
    for (AnimationLayer& layer : m_layers)
    {
        if (layer.Name == name)
        {
            layer.Weight = std::clamp(weight, 0.0f, 1.0f);
            return true;
        }
    }
    return false;
}

bool AnimationLayerStack::SetLayerPose(const std::string& name, AnimationPose pose)
{
    for (AnimationLayer& layer : m_layers)
    {
        if (layer.Name == name)
        {
            layer.Pose = std::move(pose);
            return true;
        }
    }
    return false;
}

bool AnimationLayerStack::SetLayerAdditiveReference(
    const std::string& name, AnimationPose reference)
{
    for (AnimationLayer& layer : m_layers)
    {
        if (layer.Name == name)
        {
            layer.AdditiveReference = std::move(reference);
            return true;
        }
    }
    return false;
}

const AnimationLayer* AnimationLayerStack::FindLayer(
    const std::string& name) const noexcept
{
    for (const AnimationLayer& layer : m_layers)
    {
        if (layer.Name == name)
        {
            return &layer;
        }
    }
    return nullptr;
}

bool AnimationLayerStack::Composite(
    const AnimationPose& basePose, const Skeleton& skeleton,
    AnimationPose& outPose) const noexcept
{
    if (basePose.Bones.size() != skeleton.GetBoneCount())
    {
        return false;
    }
    AnimationPose current = basePose;
    for (const AnimationLayer& layer : m_layers)
    {
        AnimationPose next;
        if (!CompositeLayerPose(current, layer, skeleton, next))
        {
            return false;
        }
        current = std::move(next);
    }
    outPose = std::move(current);
    return true;
}

} // namespace Aether::Animation
