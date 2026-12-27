#include "Animation/Skeleton.h"

#include <functional>

namespace Aether::Animation
{

bool Skeleton::Initialize(std::vector<Bone> bones)
{
    m_bones = std::move(bones);
    m_boneIndices.clear();
    for (uint32_t i = 0; i < m_bones.size(); ++i)
    {
        if (!m_bones[i].Name.empty())
        {
            m_boneIndices.emplace(m_bones[i].Name, static_cast<int32_t>(i));
        }
        if (m_bones[i].ParentIndex >= 0 &&
            static_cast<std::size_t>(m_bones[i].ParentIndex) >= m_bones.size())
        {
            m_bones.clear();
            m_boneIndices.clear();
            return false;
        }
    }
    // Reject cycles in the parent hierarchy (0 = unvisited, 1 = on stack, 2 = done).
    std::vector<uint8_t> state(m_bones.size(), 0);
    std::function<bool(uint32_t)> acyclic = [&](uint32_t index) -> bool
    {
        if (state[index] == 2) return true;
        if (state[index] == 1) return false;
        state[index] = 1;
        const int32_t parent = m_bones[index].ParentIndex;
        if (parent >= 0 && !acyclic(static_cast<uint32_t>(parent)))
        {
            return false;
        }
        state[index] = 2;
        return true;
    };
    for (uint32_t i = 0; i < m_bones.size(); ++i)
    {
        if (!acyclic(i))
        {
            m_bones.clear();
            m_boneIndices.clear();
            return false;
        }
    }
    return true;
}

void Skeleton::Clear()
{
    m_name.clear();
    m_bones.clear();
    m_boneIndices.clear();
}

int32_t Skeleton::GetBoneIndex(const std::string& name) const noexcept
{
    const auto it = m_boneIndices.find(name);
    return it == m_boneIndices.end() ? -1 : it->second;
}

std::vector<BoneTransform> Skeleton::GetRestPose() const noexcept
{
    std::vector<BoneTransform> pose;
    pose.reserve(m_bones.size());
    for (const Bone& bone : m_bones)
    {
        pose.push_back({ bone.RestTranslation, bone.RestRotation, bone.RestScale });
    }
    return pose;
}

bool Skeleton::ComputeGlobalMatrices(
    const std::vector<BoneTransform>& localPose,
    std::vector<Math::Matrix4x4>& outGlobalMatrices) const noexcept
{
    if (localPose.size() != m_bones.size())
    {
        return false;
    }
    outGlobalMatrices.assign(m_bones.size(), Math::Matrix4x4::Identity());
    std::vector<uint8_t> visited(m_bones.size(), 0);

    std::function<bool(uint32_t)> evaluate = [&](uint32_t index) -> bool
    {
        if (visited[index] != 0)
        {
            return visited[index] == 2;
        }
        visited[index] = 1;
        const int32_t parent = m_bones[index].ParentIndex;
        Math::Matrix4x4 parentGlobal = Math::Matrix4x4::Identity();
        if (parent >= 0 && !evaluate(static_cast<uint32_t>(parent)))
        {
            return false;
        }
        if (parent >= 0)
        {
            parentGlobal = outGlobalMatrices[static_cast<uint32_t>(parent)];
        }
        outGlobalMatrices[index] = localPose[index].ToMatrix() * parentGlobal;
        visited[index] = 2;
        return true;
    };
    for (uint32_t i = 0; i < m_bones.size(); ++i)
    {
        if (!evaluate(i))
        {
            return false;
        }
    }
    return true;
}

bool Skeleton::ComputeSkinningMatrices(
    const std::vector<BoneTransform>& localPose,
    std::vector<Math::Matrix4x4>& outSkinningMatrices) const noexcept
{
    std::vector<Math::Matrix4x4> globals;
    if (!ComputeGlobalMatrices(localPose, globals))
    {
        return false;
    }
    outSkinningMatrices.resize(m_bones.size());
    for (std::size_t i = 0; i < m_bones.size(); ++i)
    {
        outSkinningMatrices[i] = m_bones[i].InverseBindPose * globals[i];
    }
    return true;
}

} // namespace Aether::Animation
