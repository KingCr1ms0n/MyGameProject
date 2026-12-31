#pragma once

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHIDescriptor.h"

namespace Aether::Renderer
{

class BasicMaterial;
class Mesh;
class PBRMaterial;

struct RenderItem
{
    const Mesh* Mesh = nullptr;
    const BasicMaterial* Material = nullptr; // nullptr uses the default Stage 4 material
    const PBRMaterial* PBR = nullptr;        // takes precedence over Material when set
    Math::Matrix4x4 Model = Math::Matrix4x4::Identity();
    Math::Matrix4x4 NormalMatrix = Math::Matrix4x4::Identity();
    Math::Vector4 BaseColor = Math::Vector4::One();
    bool CastShadow = true;
};

struct RenderTargetDesc
{
    RHI::RHIDescriptorHandle RTV;
    RHI::RHIDescriptorHandle DSV;
    uint32_t Width = 0;
    uint32_t Height = 0;
};

} // namespace Aether::Renderer
