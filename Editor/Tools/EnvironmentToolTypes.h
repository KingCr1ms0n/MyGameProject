#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::Editor
{

// OW-019 / OW-025: editor-side environment tool identifiers. The tools are
// CPU-only and call the public APIs of OW-010/013/014/015 without embedding
// any editing logic in Runtime (project spec 3.2).
enum class EnvironmentToolKind : uint8_t
{
    Select = 0,
    TerrainSculpt = 1,
    TerrainPaint = 2,
    Vegetation = 3,
    Road = 4,
    Water = 5,
    Actor = 6
};

enum class TerrainBrushMode : uint8_t
{
    Raise = 0,
    Lower = 1,
    Flatten = 2,
    Smooth = 3
};

enum class VegetationBrushMode : uint8_t
{
    Add = 0,
    Remove = 1,
    Erase = 2
};

enum class RoadEditMode : uint8_t
{
    AddControlPoint = 0,
    InsertControlPoint = 1,
    MoveControlPoint = 2,
    DeleteControlPoint = 3,
    SetTangent = 4,
    SetWidth = 5,
    SetSurface = 6
};

enum class WaterEditMode : uint8_t
{
    Place = 0,
    Resize = 1,
    Remove = 2,
    SetLevel = 3
};

enum class BrushShape : uint8_t
{
    Circle = 0,
    Square = 1
};

enum class BrushFalloff : uint8_t
{
    Constant = 0,
    Linear = 1,
    Smooth = 2
};

struct EnvironmentBrushSettings
{
    BrushShape Shape = BrushShape::Circle;
    BrushFalloff Falloff = BrushFalloff::Smooth;
    TerrainBrushMode SculptMode = TerrainBrushMode::Raise;
    VegetationBrushMode VegMode = VegetationBrushMode::Add;
    RoadEditMode RoadMode = RoadEditMode::AddControlPoint;
    WaterEditMode WaterMode = WaterEditMode::Place;
    float Radius = 12.0f;             // meters
    float Strength = 0.45f;           // sculpt: meters/stroke, paint/veg: [0,1]
    float TargetHeight = 0.0f;        // Flatten target Y
    uint32_t SplatLayer = 0u;         // 0..3 for TerrainPaint
    uint32_t SpeciesId = 0u;          // active vegetation species
    uint32_t RoadId = 1u;             // active road id
    uint32_t ControlPointIndex = 0u;  // selected control point
    float RoadWidth = 6.0f;
    float RoadShoulderWidth = 1.0f;
    float RoadSurfaceType = 0.0f;     // 0 paved, 1 gravel, 2 dirt
    float WaterRadius = 18.0f;
    float WaterLevel = 0.0f;
    bool ActorIsNpc = false;
    std::string ActorBehaviorTree = "villager_patrol";
};

struct EnvironmentSpeciesConfig
{
    uint32_t Id = 0u;
    std::string Name;
    Math::Vector3 Color{ 0.20f, 0.78f, 0.28f };
    float Density = 0.5f;
    float MinHeight = -1000.0f;
    float MaxHeight = 1000.0f;
    float MaxSlopeDegrees = 45.0f;
};

inline bool EqualEditorVec3(const Math::Vector3& a, const Math::Vector3& b) noexcept
{
    return a.X == b.X && a.Y == b.Y && a.Z == b.Z;
}

struct RoadControlPointEdit
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float Width = 6.0f;
    float ShoulderWidth = 1.0f;
    float BankAngle = 0.0f;
    float SurfaceType = 0.0f;
    // Explicit Hermite tangent handle. Zero TangentLength means automatic
    // Catmull-Rom tangents through the control points.
    Math::Vector3 Tangent{ 0.0f, 0.0f, 0.0f };
    float TangentLength = 0.0f;
    bool operator==(const RoadControlPointEdit& o) const noexcept
    {
        return EqualEditorVec3(Position, o.Position) && Width == o.Width &&
            ShoulderWidth == o.ShoulderWidth && BankAngle == o.BankAngle &&
            SurfaceType == o.SurfaceType && EqualEditorVec3(Tangent, o.Tangent) &&
            TangentLength == o.TangentLength;
    }
};

struct RoadEditData
{
    uint32_t RoadId = 0u;
    bool Closed = false;
    std::vector<RoadControlPointEdit> ControlPoints;
    bool operator==(const RoadEditData& o) const
    {
        return RoadId == o.RoadId && Closed == o.Closed && ControlPoints == o.ControlPoints;
    }
};

struct WaterEditData
{
    uint32_t Id = 0u;
    Math::Vector3 Center{ 0.0f, 0.0f, 0.0f };
    float Radius = 18.0f;
    float WaterLevel = 0.0f;
    bool Enabled = true;
    bool operator==(const WaterEditData& o) const noexcept
    {
        return Id == o.Id && EqualEditorVec3(Center, o.Center) &&
            Radius == o.Radius && WaterLevel == o.WaterLevel && Enabled == o.Enabled;
    }
};

struct EnvironmentActorEdit
{
    std::string Name;
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    bool IsNpc = false;
    std::string BehaviorTree;
    bool operator==(const EnvironmentActorEdit& o) const
    {
        return Name == o.Name && EqualEditorVec3(Position, o.Position) &&
            IsNpc == o.IsNpc && BehaviorTree == o.BehaviorTree;
    }
};

} // namespace Aether::Editor
