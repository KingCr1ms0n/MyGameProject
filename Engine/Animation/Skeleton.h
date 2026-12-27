#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "Animation/Bone.h"
#include "Core/Math/Matrix4x4.h"

namespace Aether::Animation
{

// A hierarchy of bones with rest-pose inverse bind matrices. Skinning matrices
// are computed as skin[i] = inverseBindPose[i] * globalPose[i] for row vectors,
// so a vertex deforms as v' = sum_j weight_j * (v * skin[bone_j]).
class Skeleton
{
public:
    bool Initialize(std::vector<Bone> bones);
    void Clear();

    std::size_t GetBoneCount() const noexcept { return m_bones.size(); }
    const Bone& GetBone(uint32_t index) const noexcept { return m_bones[index]; }
    int32_t GetBoneIndex(const std::string& name) const noexcept;
    const std::string& GetName() const noexcept { return m_name; }
    void SetName(std::string name) { m_name = std::move(name); }

    const std::vector<Bone>& GetBones() const noexcept { return m_bones; }
    void SetInverseBindPose(uint32_t boneIndex, const Math::Matrix4x4& inverseBindPose) noexcept
    {
        if (boneIndex < m_bones.size()) m_bones[boneIndex].InverseBindPose = inverseBindPose;
    }
    std::vector<BoneTransform> GetRestPose() const noexcept;

    // Computes global bone matrices from local TRS transforms, then multiplies
    // by each bone's inverse bind pose to produce per-vertex skinning matrices.
    bool ComputeSkinningMatrices(
        const std::vector<BoneTransform>& localPose,
        std::vector<Math::Matrix4x4>& outSkinningMatrices) const noexcept;

    bool ComputeGlobalMatrices(
        const std::vector<BoneTransform>& localPose,
        std::vector<Math::Matrix4x4>& outGlobalMatrices) const noexcept;

private:
    std::string m_name;
    std::vector<Bone> m_bones;
    std::unordered_map<std::string, int32_t> m_boneIndices;
};

} // namespace Aether::Animation
