#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>

#include "Core/Logging/Log.h"
#include "Editor/UI/AssetOperations.h"
#include "Editor/UI/AssetThumbnailCache.h"
#include "Editor/UI/EditorCommandStack.h"
#include "Editor/UI/EditorState.h"
#include "Platform/Windows/FileDialog/Win32FileDialog.h"
#include "Resource/Import/ImageCodec.h"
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

TEST(Stage9EditorStateTests, UndoRedoCreateAndDeleteEntity)
{
    World world;
    EditorCommandStack stack;
    EntityId created = EntityId::Invalid();
    auto createCmd = std::make_unique<CreateEntityCommand>(
        world, "UndoCube", kTestMesh, &created);
    const TrackedEntityId tracked = createCmd->GetTrackedIdSlot();
    stack.Execute(std::move(createCmd));
    ASSERT_TRUE(created.IsValid());
    EXPECT_EQ(world.GetEntityCount(), 1u);
    EXPECT_EQ(stack.GetUndoName(), "Create Entity");

    stack.Execute(std::make_unique<DeleteEntityCommand>(world, created, tracked));
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_TRUE(stack.Undo()); // restore deleted entity
    ASSERT_EQ(world.GetEntityCount(), 1u);
    EXPECT_TRUE(world.GetComponent<MeshRendererComponent>(
        world.GetEntities()[0].GetId()) != nullptr);
    EXPECT_TRUE(stack.Undo()); // undo creation
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_FALSE(stack.Undo());

    EXPECT_TRUE(stack.Redo()); // redo creation
    ASSERT_EQ(world.GetEntityCount(), 1u);
    EXPECT_TRUE(stack.Redo()); // redo deletion
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_FALSE(stack.Redo());
}

TEST(Stage9EditorStateTests, UndoRedoTransformAndRename)
{
    World world;
    EditorCommandStack stack;
    const Entity entity = AddMeshEntity(world, "Original", { 1.0f, 2.0f, 3.0f });
    auto* transform = world.GetComponent<TransformComponent>(entity.GetId());
    const EntityTransformSnapshot before = {
        transform->Position, transform->Rotation, transform->Scale };
    const EntityTransformSnapshot after = {
        { 7.0f, 8.0f, 9.0f }, { 0.0f, 0.5f, 0.0f }, { 2.0f, 2.0f, 2.0f } };

    stack.Execute(std::make_unique<SetTransformCommand>(
        world, entity.GetId(), before, after));
    stack.Execute(std::make_unique<SetEntityNameCommand>(
        world, entity.GetId(), "Original", "Renamed"));
    EXPECT_EQ(world.GetEntityName(entity.GetId()), "Renamed");
    EXPECT_NEAR(transform->Position.X, 7.0f, 1e-5f);

    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(world.GetEntityName(entity.GetId()), "Original");
    EXPECT_TRUE(stack.Undo());
    EXPECT_NEAR(transform->Position.X, 1.0f, 1e-5f);
    EXPECT_NEAR(transform->Position.Z, 3.0f, 1e-5f);

    EXPECT_TRUE(stack.Redo());
    EXPECT_NEAR(transform->Position.Y, 8.0f, 1e-5f);
    EXPECT_TRUE(stack.Redo());
    EXPECT_EQ(world.GetEntityName(entity.GetId()), "Renamed");
}

TEST(Stage9EditorStateTests, CommandStackDepthAndBranchClear)
{
    World world;
    EditorCommandStack stack;
    stack.SetMaxDepth(2);
    EntityId id = EntityId::Invalid();
    stack.Execute(std::make_unique<CreateEntityCommand>(
        world, "A", Resource::AssetId{}, &id));
    stack.Execute(std::make_unique<SetEntityNameCommand>(world, id, "A", "B"));
    stack.Execute(std::make_unique<SetEntityNameCommand>(world, id, "B", "C"));
    EXPECT_EQ(stack.GetUndoCount(), 2u);
    EXPECT_EQ(stack.GetRedoCount(), 0u);

    EXPECT_TRUE(stack.Undo());
    EXPECT_EQ(world.GetEntityName(id), "B");
    stack.Execute(std::make_unique<SetEntityNameCommand>(world, id, "B", "D"));
    EXPECT_EQ(stack.GetRedoCount(), 0u);
    EXPECT_EQ(world.GetEntityName(id), "D");
    stack.Clear();
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.CanRedo());
}

TEST(Stage9EditorStateTests, ThumbnailPngDecodeAndCacheHit)
{
    const std::filesystem::path dir =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage9Thumbnails";
    std::filesystem::create_directories(dir);
    const std::filesystem::path png = dir / "Color.png";
    std::vector<uint8_t> pixels(8u * 4u * 4u);
    for (std::size_t i = 0; i < pixels.size(); i += 4)
    {
        pixels[i + 0] = 200;
        pixels[i + 1] = 100;
        pixels[i + 2] = 50;
        pixels[i + 3] = 255;
    }
    ASSERT_TRUE(Resource::SavePngRGBA8(png, 8, 4, pixels.data()));

    AssetThumbnailCache cache(16);
    const auto* first = cache.GetOrGenerate(png);
    ASSERT_NE(first, nullptr);
    ASSERT_TRUE(first->Valid());
    EXPECT_EQ(first->Width, 16u);
    EXPECT_EQ(first->Height, 16u);
    EXPECT_NEAR(first->Pixels[0], 200, 2);
    EXPECT_NEAR(first->Pixels[1], 100, 2);
    EXPECT_NEAR(first->Pixels[2], 50, 2);
    EXPECT_EQ(cache.GetStats().HitCount, 0u);
    EXPECT_EQ(cache.GetStats().MissCount, 1u);

    EXPECT_EQ(cache.GetOrGenerate(png), first);
    EXPECT_EQ(cache.GetStats().HitCount, 1u);
    const std::vector<uint8_t> expectedPixels = first->Pixels;
    EXPECT_TRUE(cache.Invalidate(png));
    EXPECT_EQ(cache.GetStats().EntryCount, 0u);
    const auto* regenerated = cache.GetOrGenerate(png);
    ASSERT_NE(regenerated, nullptr);
    EXPECT_EQ(regenerated->Pixels, expectedPixels);
    EXPECT_EQ(cache.GetStats().MissCount, 2u);
}

TEST(Stage9EditorStateTests, ThumbnailClassificationAndPlaceholder)
{
    EXPECT_EQ(ClassifyAsset("Textures/Wall.png"), AssetKind::Image);
    EXPECT_EQ(ClassifyAsset("Models/Manor.gltf"), AssetKind::Model);
    EXPECT_EQ(ClassifyAsset("Scenes/Demo.scene.json"), AssetKind::Scene);
    EXPECT_EQ(ClassifyAsset("Prefabs/Tree.prefab.json"), AssetKind::Prefab);
    EXPECT_EQ(ClassifyAsset("Materials/Brick.mat"), AssetKind::Material);
    EXPECT_EQ(ClassifyAsset("Audio/Wind.wav"), AssetKind::Audio);
    EXPECT_EQ(ClassifyAsset("Readme.txt"), AssetKind::Other);
    EXPECT_STREQ(AssetKindName(AssetKind::Prefab), "Prefab");

    const auto a = AssetThumbnailCache::GeneratePlaceholder(AssetKind::Model, 16);
    const auto b = AssetThumbnailCache::GeneratePlaceholder(AssetKind::Model, 16);
    EXPECT_TRUE(a.Valid());
    EXPECT_EQ(a.Pixels, b.Pixels);
    EXPECT_NE(a.Pixels, AssetThumbnailCache::GeneratePlaceholder(AssetKind::Scene, 16).Pixels);
}

TEST(Stage9EditorStateTests, AssetRenameDeleteAndPathSecurity)
{
    const std::filesystem::path root =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage9AssetOps";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "Textures");
    const std::filesystem::path source = root / "Textures/Old.png";
    { std::ofstream(source) << "png"; }

    EXPECT_FALSE(ResolveAssetPath(root, "../escape.png").has_value());
    EXPECT_FALSE(ResolveAssetPath(root, "C:/absolute.png").has_value());
    ASSERT_TRUE(ResolveAssetPath(root, "Textures/Old.png").has_value());

    std::filesystem::path renamed;
    EXPECT_FALSE(RenameAsset(source, "../bad", renamed));
    EXPECT_FALSE(RenameAsset(source, "Old.png", renamed)); // target already exists
    EXPECT_TRUE(RenameAsset(source, "New", renamed));      // preserves .png extension
    EXPECT_EQ(renamed.filename().string(), "New.png");
    EXPECT_FALSE(std::filesystem::exists(source));
    EXPECT_TRUE(DeleteAsset(renamed));
    EXPECT_FALSE(std::filesystem::exists(renamed));
    EXPECT_FALSE(DeleteAsset(renamed));
}

TEST(Stage9EditorStateTests, AssetDragPayloadAndPrefabRoundTrip)
{
    const std::string payload = MakeAssetDragPayload("Models\\Crate.gltf");
    std::string path;
    EXPECT_TRUE(ParseAssetDragPayload(payload, path));
    EXPECT_EQ(path, "Models/Crate.gltf");
    EXPECT_FALSE(ParseAssetDragPayload("OTHER:Models/Crate.gltf", path));
    EXPECT_FALSE(ParseAssetDragPayload(MakeAssetDragPayload("../escape.gltf"), path));

    World sourceWorld;
    const Entity original = AddMeshEntity(sourceWorld, "Crate", { 2.0f, 3.0f, 4.0f });
    sourceWorld.GetComponent<MeshRendererComponent>(original.GetId())->Visible = false;

    PrefabData prefab;
    ASSERT_TRUE(CaptureEntityAsPrefab(sourceWorld, original.GetId(), "CratePrefab", prefab));
    const std::filesystem::path prefabPath =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage9AssetOps/Crate.prefab.json";
    ASSERT_TRUE(SavePrefab(prefab, prefabPath));

    PrefabData loaded;
    ASSERT_TRUE(LoadPrefab(prefabPath, loaded));
    EXPECT_EQ(loaded.Name, "CratePrefab");
    ASSERT_EQ(loaded.Entities.size(), 1u);
    EXPECT_EQ(loaded.Entities[0].MeshAsset, kTestMesh);
    EXPECT_FALSE(loaded.Entities[0].Visible);

    World targetWorld;
    std::vector<EntityId> spawned;
    ASSERT_TRUE(InstantiatePrefab(loaded, targetWorld, &spawned));
    ASSERT_EQ(spawned.size(), 1u);
    EXPECT_EQ(targetWorld.GetEntityName(spawned[0]), "Crate");
    EXPECT_NEAR(targetWorld.GetComponent<TransformComponent>(spawned[0])->Position.X, 2.0f, 1e-4f);
    EXPECT_FALSE(targetWorld.GetComponent<MeshRendererComponent>(spawned[0])->Visible);
}

TEST(Stage9EditorStateTests, FileDialogFiltersAndViewportGridProjection)
{
    using Aether::Platform::Win32FileDialog;
    EXPECT_FALSE(Win32FileDialog::IsValidFilter({ "Bad", "" }));
    EXPECT_FALSE(Win32FileDialog::IsValidFilter({ "NoWildcard", "png" }));
    EXPECT_TRUE(Win32FileDialog::IsValidFilter({ "Scenes", "*.scene.json" }));
    const std::vector<Aether::Platform::FileDialogFilter> filters = {
        { "Scenes", "*.scene.json" }, { "glTF", "*.gltf" }
    };
    EXPECT_EQ(Win32FileDialog::BuildDefaultExtension(filters), "json");
    EXPECT_TRUE(Win32FileDialog::BuildDefaultExtension({}).empty());

    Renderer::Camera camera;
    camera.Position = { 0.0f, 8.0f, -30.0f };
    camera.Yaw = 0.0f;
    camera.Pitch = -0.25f;
    camera.Aspect = 16.0f / 9.0f;
    const Vector3 origin = EditorState::ProjectToScreen(
        Vector3::Zero(), camera, 800.0f, 600.0f);
    EXPECT_GE(origin.Z, -1.0f);
    EXPECT_LE(origin.Z, 1.0f);
    EXPECT_GT(origin.X, 0.0f);
    EXPECT_LT(origin.X, 800.0f);
    EXPECT_GT(origin.Y, 0.0f);
    EXPECT_LT(origin.Y, 600.0f);
}

} // namespace
