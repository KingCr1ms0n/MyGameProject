# Engine API 索引

> 本页列出稳定的公开接口入口；具体实现与参数以头文件为准。Planned 接口见 `Docs/PlannedFeatures.md`。

## Core

| 头文件 | 核心类型/函数 |
|---|---|
| `Core/Threading/TaskGraph.h` | `TaskGraph::Submit(work, dependencies, token)`、`Cancel`、`Wait`、`BeginFrame`、`WaitForFrameTasks`、`GlobalTaskGraph()`、`FrameSyncPoint` |
| `Core/Threading/FencedReleaseQueue.h` | `Defer(action, submissionFence, frameLag)`、`Flush(completedFence)`、`FlushAll`、`GetStats` |
| `Core/Events/EventBus.h` | `Subscribe<T>`、`Unsubscribe`、`Publish<T>`、`Enqueue<T>`、`Dispatch` |
| `Core/Time/TimeSystem.h` | `Update`、`AdvanceManual`、`SetFixedDelta`、`SetTimeScale`、`GetSnapshot` |
| `Core/FileSystem/FileSystem.h` | `Exists`/`EnsureDirectory`/`ReadAllBytes`/`WriteAllBytes`/`EnumerateFiles`、`FileSystem::WatchDirectory`/`PollWatches` |
| `Core/Config/Config.h` | `LoadFromFile`/`SaveToFile`/`LoadFromText`/`ToText`、`GetString`/`GetInt`/`GetFloat`/`GetBool` |
| `Core/Memory/MemoryAccountant.h` | `Allocate`/`Deallocate`、`GetStats`、`ScopedMemoryRecord`、`GlobalMemoryAccountant()` |
| `Core/Logging/Log.h` | `AETHER_LOG_INFO/WARNING/ERROR`、`Log::AddSink` |
| `Core/Math/*` | `Vector2/3/4`、`Matrix4x4`、`Quaternion`、`MathUtils` |
| `Core/Imaging/ImageDiff.h` | `ComputeImageDiff`、`ImageDiffMetrics`、容差判定 |

## RHI

| 头文件 | 核心类型/函数 |
|---|---|
| `RHI/RHIContext.h` | `Initialize`、`BeginFrame`、`EndFrame`、`Resize`、`AsyncUpload`、`FlushAsyncUploads`、`DeferRelease`、`FlushDeferredReleases`、`GetCompletedFenceValue` |
| `RHI/RHIRayTracing.h` | `RHIRayTracingScene::Build/RayTrace/UpdateInstances/GetStats` |
| `RHI/RHITypes.h` | `RHIFormat`、`RHICommandQueueType`、`ResourceState` |

## Renderer

| 头文件 | 核心类型/函数 |
|---|---|
| `Renderer/PostProcess/ModernPipeline.h` | `Initialize`、`Render`、`SetConfig`、`UpdateRayTracingScene`、`GetRayTracingCacheStats` |
| `Renderer/Scene/SceneRenderer.h` | `SyncWorld`、`Render`、`ImportGltfScene`、`GetMesh`、`GetMaterial`、`UpdateMaterialParameters` |
| `Renderer/Geometry/Mesh.h` | `Initialize(..., RHI::RHIContext* context = nullptr)`、`UpdateVertices`、`GetLocalMin/Max` |
| `Renderer/Texture/Texture2D.h` | `Initialize(..., RHI::RHIContext* context = nullptr)`、`GetWidth/Height` |
| `Renderer/Material/PBRMaterial.h` | `PBRMaterialParams`、`SetParameters`、`SetBaseColorTexture` |
| `Renderer/Graph/RenderGraph.h` | `AddPass`、`Compile`、`Execute` |

## Resource / Scene / Gameplay

| 头文件 | 核心类型/函数 |
|---|---|
| `Resource/Asset/AssetManager.h` | `SetRootDirectory`、`RegisterImporter`、`Register`、`Load<T>`、`LoadAsync<T>`、`AddRef`/`Release`、`UnloadUnused` |
| `Resource/Database/AssetDependencyGraph.h` | `AddEdge`、`WouldCreateCycle`、`HasCycle`、`GetTransitiveDependencies`、`GetInvalidatedBy` |
| `Resource/Database/AssetMetadata.h` | `AssetMetadata`、`AssetMetadataStore::ComputeHash/Save/Load/SaveForSource/LoadForSource` |
| `Resource/Database/AssetImportCache.h` | `GetOrImport`、`IsValid`、`Invalidate`、`InvalidateCascade`、`GetStats` |
| `Resource/Database/AssetHotReloader.h` | `Register`、`Bind`、`SetReloadHandler`、`WatchDirectory`、`Poll`、`PollWatches` |
| `Resource/Streaming/ResourceStreamer.h` | `Register`、`Unregister`、`Update`、`GetStats` |
| `Resource/Import/ImageCodec.h` | `SavePngRGBA8`、`LoadPngRGBA8` |
| `Scene/World.h` | `CreateEntity`、`DestroyEntity`、`AddComponent<T>`、`GetComponent<T>`、`GetEntities` |
| `Scene/Serialization/SceneSerializer.h` | `SaveToFile`、`LoadFromFile`、`SaveToString`、`LoadFromString` |
| `Animation/AnimationController.h` | `Play`、`CrossFade`、`Update` |
| `Physics/PhysicsWorld.h` | `RegisterStaticMesh`、`CreateBody`、`RayCast`、`SyncWorld` |
| `Audio/AudioSystem.h` | `SyncWorld`、`PlayOneShot` |
| `Scripting/ScriptRuntime.h` | `Initialize`、`ExecuteFile`、`ReloadChangedScripts`、`CallOnStart` |

## Editor / Runtime / Tools

| 头文件 | 核心类型/函数 |
|---|---|
| `Editor/UI/EditorState.h` | `PushLog`、`EnumerateAssets`、`CreateEntity`、`DeleteEntity`、`ProjectToScreen`、`ScreenRay`、`PickEntity`、`GetGizmoHandleScreenPos`、`HitTestGizmo`、`BeginGizmoDrag`、`ApplyGizmoDrag` |
| `Editor/UI/EditorCommandStack.h` | `EditorCommandStack::Execute/Undo/Redo`、`CreateEntityCommand`、`DeleteEntityCommand`、`SetTransformCommand`、`SetEntityNameCommand` |
| `Editor/UI/AssetThumbnailCache.h` | `ClassifyAsset`、`AssetThumbnailCache::GetOrGenerate/Invalidate/GeneratePlaceholder/Downsample` |
| `Editor/UI/AssetOperations.h` | `ResolveAssetPath`、`RenameAsset`、`DeleteAsset`、`MakeAssetDragPayload`、`ParseAssetDragPayload`、`PrefabData`、`SavePrefab`/`LoadPrefab`/`InstantiatePrefab` |
| `Platform/Windows/FileDialog/Win32FileDialog.h` | `OpenFile`、`SaveFile`、`IsValidFilter`、`BuildDefaultExtension` |
| `Editor/UI/EditorUI.h` | `Draw`、`HandleViewportInput`、`HandleAssetDrop`、`GetCommandStack`、`GetThumbnailCache` |
| `Runtime/Game/GameProject.h` | `LoadFromFile`、`GameConfig`、`InputActionMap` |
| `Tools/GamePackager/main.cpp` | CLI：`--project`、`--out`、`--verify-only` |
| `Tools/RenderBaseline/main.cpp` | CLI：`--capture`、`--compare`、`--preset=<9 项>` |
