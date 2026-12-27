#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>

#include "Core/Logging/Log.h"
#include "Editor/UI/EditorState.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace
{

using namespace Aether;
using namespace Aether::Editor;
using namespace Aether::Math;
using namespace Aether::Resource;
using namespace Aether::Scene;

AssetId kTestMesh = AssetId::FromPath(AssetType::Mesh, "test://box");

EditorState::BoundsLookup FixedBounds(
    const Vector3& min = { -0.5f, -0.5f, -0.5f },
    const Vector3& max = { 0.5f, 0.5f, 0.5f })
{
    return [min, max](AssetId id, Vector3& outMin, Vector3& outMax) -> bool
    {
        if (id != kTestMesh) return false;
        outMin = min;
        outMax = max;
        return true;
    };
}

Entity AddMeshEntity(World& world, const char* name, const Vector3& position)
{
    Entity entity = EditorState::CreateEntity(world, name, kTestMesh);
    auto* transform = world.GetComponent<TransformComponent>(entity.GetId());
    transform->Position = position;
    transform->RefreshLocal();
    return entity;
}

TEST(Stage9EditorStateTests, ConsoleRingBufferAndLogSink)
{
    EditorState state;
    Log::AddSink([&state](LogLevel level, std::string_view category, std::string_view message)
    {
        state.PushLog(level, category, message);
    });
    AETHER_LOG_WARNING("TestCategory", "hello ", 42);
    ASSERT_EQ(state.GetConsole().size(), 1u);
    EXPECT_EQ(state.GetConsole()[0].Level, LogLevel::Warning);
    EXPECT_EQ(state.GetConsole()[0].Category, "TestCategory");
    EXPECT_EQ(state.GetConsole()[0].Message, "hello 42");
    Log::ClearSinks();

    for (int i = 0; i < 600; ++i)
    {
        state.PushLog(LogLevel::Info, "Loop", std::to_string(i));
    }
    EXPECT_LE(state.GetConsole().size(), EditorState::kMaxConsoleEntries);
    state.ClearConsole();
    EXPECT_TRUE(state.GetConsole().empty());
}

TEST(Stage9EditorStateTests, CreateAndDeleteEntity)
{
    World world;
    const Entity entity = EditorState::CreateEntity(world, "Crate", kTestMesh);
    EXPECT_EQ(world.GetEntityName(entity.GetId()), "Crate");
    EXPECT_TRUE(world.HasComponent<TransformComponent>(entity.GetId()));
    EXPECT_TRUE(world.HasComponent<MeshRendererComponent>(entity.GetId()));
    EXPECT_EQ(world.GetEntityCount(), 1u);
    EXPECT_TRUE(EditorState::DeleteEntity(world, entity.GetId()));
    EXPECT_EQ(world.GetEntityCount(), 0u);
}

TEST(Stage9EditorStateTests, ScreenRayAndProjectionRoundTrip)
{
    Renderer::Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.Yaw = 0.0f;
    camera.Pitch = 0.0f;
    camera.Aspect = 16.0f / 9.0f;

    Vector3 origin, direction;
    ASSERT_TRUE(EditorState::ScreenRay(camera, 400.0f, 300.0f, 800.0f, 600.0f,
        origin, direction));
    const Vector3 screen = EditorState::ProjectToScreen(
        origin + direction * 5.0f, camera, 800.0f, 600.0f);
    EXPECT_NEAR(screen.X, 400.0f, 0.01f);
    EXPECT_NEAR(screen.Y, 300.0f, 0.01f);
}

TEST(Stage9EditorStateTests, PickEntitySelectsNearestVisibleMesh)
{
    World world;
    const Entity farEntity = AddMeshEntity(world, "Far", { 0.0f, 0.0f, 2.0f });
    AddMeshEntity(world, "Near", { 0.0f, 0.0f, 0.0f });

    Renderer::Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.Aspect = 1.0f;

    EntityId picked = EntityId::Invalid();
    ASSERT_TRUE(EditorState::PickEntity(world, camera, 128.0f, 128.0f, 256.0f, 256.0f,
        FixedBounds(), picked));
    EXPECT_NE(picked, farEntity.GetId());
    EXPECT_EQ(world.GetEntityName(picked), "Near");

    world.GetComponent<MeshRendererComponent>(picked)->Visible = false;
    picked = EntityId::Invalid();
    ASSERT_TRUE(EditorState::PickEntity(world, camera, 128.0f, 128.0f, 256.0f, 256.0f,
        FixedBounds(), picked));
    EXPECT_EQ(picked, farEntity.GetId());

    EXPECT_FALSE(EditorState::PickEntity(world, camera, 5.0f, 5.0f, 256.0f, 256.0f,
        FixedBounds(), picked));
}

TEST(Stage9EditorStateTests, GizmoHitTestAndTranslateRotateScale)
{
    World world;
    const Entity entity = AddMeshEntity(world, "GizmoTarget", { 0.0f, 0.0f, 0.0f });
    Renderer::Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.Yaw = 0.35f;
    camera.Pitch = 0.20f;
    camera.Aspect = 1.0f;

    Vector3 originScreen, handleScreen;
    ASSERT_TRUE(EditorState::GetGizmoHandleScreenPos(
        world, camera, entity.GetId(), GizmoAxis::X,
        256.0f, 256.0f, originScreen, handleScreen));
    EXPECT_GT(handleScreen.X, originScreen.X);

    EXPECT_EQ(EditorState::HitTestGizmo(
        world, camera, entity.GetId(), handleScreen.X, handleScreen.Y, 256.0f, 256.0f),
        GizmoAxis::X);
    EXPECT_EQ(EditorState::HitTestGizmo(
        world, camera, entity.GetId(), 10.0f, 10.0f, 256.0f, 256.0f),
        GizmoAxis::None);

    auto dragAlongAxis = [&](GizmoAxis axis, GizmoMode mode, float pixels)
    {
        Vector3 origin, handle;
        EXPECT_TRUE(EditorState::GetGizmoHandleScreenPos(
            world, camera, entity.GetId(), axis, 256.0f, 256.0f, origin, handle));
        const float dx = handle.X - origin.X;
        const float dy = handle.Y - origin.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        EXPECT_GT(len, 1.0f);
        GizmoDragState drag;
        EXPECT_TRUE(EditorState::BeginGizmoDrag(
            world, camera, entity.GetId(), axis, mode,
            handle.X, handle.Y, 256.0f, 256.0f, drag));
        EditorState::ApplyGizmoDrag(
            world, drag, handle.X + (dx / len) * pixels, handle.Y + (dy / len) * pixels);
    };

    dragAlongAxis(GizmoAxis::X, GizmoMode::Translate, 20.0f);
    EXPECT_GT(world.GetComponent<TransformComponent>(entity.GetId())->Position.X, 0.0f);

    dragAlongAxis(GizmoAxis::Y, GizmoMode::Rotate, 30.0f);
    EXPECT_GT(world.GetComponent<TransformComponent>(entity.GetId())->Rotation.Y, 0.0f);

    dragAlongAxis(GizmoAxis::Z, GizmoMode::Scale, 20.0f);
    EXPECT_GT(world.GetComponent<TransformComponent>(entity.GetId())->Scale.Z, 1.0f);
}

TEST(Stage9EditorStateTests, EnumerateAssetsFindsScenesAndTextures)
{
    const std::filesystem::path tempRoot =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage9Assets";
    std::filesystem::create_directories(tempRoot / "Scenes");
    std::filesystem::create_directories(tempRoot / "Textures");
    { std::ofstream(tempRoot / "Scenes/Demo.scene.json") << "{}"; }
    { std::ofstream(tempRoot / "Textures/Wall.png") << "png"; }
    { std::ofstream(tempRoot / "Scenes/Ignored.txt") << "txt"; }

    const auto entries = EditorState::EnumerateAssets(tempRoot);
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_TRUE(entries[0].IsScene);
    EXPECT_EQ(entries[0].Extension, ".json");
    EXPECT_EQ(entries[1].Extension, ".png");
}

} // namespace
