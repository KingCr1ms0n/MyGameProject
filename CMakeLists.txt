cmake_minimum_required(VERSION 3.25)

project(AetherEngine
    VERSION 0.1.0
    DESCRIPTION "Aether 3D Game Engine"
    LANGUAGES C CXX
)

# Keep all generated / fetched content inside the project tree (F: drive).
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "" FORCE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AETHER_BUILD_TESTS "Build AetherEngine unit tests" ON)

if(MSVC)
    add_compile_options(
        /W4
        /permissive-
        /Zc:__cplusplus
        /utf-8
    )
endif()

add_compile_definitions(
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
)

# -----------------------------------------------------------------------------
# AetherCore: foundation (logging), no dependency on upper layers
# -----------------------------------------------------------------------------
add_library(AetherCore STATIC
    Engine/Core/Config/Config.cpp
    Engine/Core/Events/EventBus.cpp
    Engine/Core/FileSystem/FileSystem.cpp
    Engine/Core/Imaging/ImageDiff.cpp
    Engine/Core/Logging/Log.cpp
    Engine/Core/Memory/MemoryAccountant.cpp
    Engine/Core/Profiling/PerformanceBudget.cpp
    Engine/Core/Profiling/PerformanceStats.cpp
    Engine/Core/Threading/FencedReleaseQueue.cpp
    Engine/Core/Threading/TaskGraph.cpp
    Engine/Core/Time/TimeSystem.cpp
)

target_include_directories(AetherCore
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

# -----------------------------------------------------------------------------
# AetherPlatform: Win32 window, input and platform services
# -----------------------------------------------------------------------------
add_library(AetherPlatform STATIC
    Engine/Platform/Windows/Win32Window.cpp
    Engine/Platform/Windows/Input/WindowsInput.cpp
    Engine/Platform/Windows/FileDialog/Win32FileDialog.cpp
)

target_include_directories(AetherPlatform
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherPlatform
    PUBLIC
        user32
        gdi32
)

# -----------------------------------------------------------------------------
# AetherRHIInterface: backend-neutral RHI contracts (no D3D12 headers)
# -----------------------------------------------------------------------------
add_library(AetherRHIInterface INTERFACE)

target_include_directories(AetherRHIInterface
    INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

# -----------------------------------------------------------------------------
# AetherRHID3D12: DirectX 12 implementation of the RHI interfaces (Stage 3)
# -----------------------------------------------------------------------------
add_library(AetherRHID3D12 STATIC
    Engine/RHI/D3D12/D3D12Backend.cpp
    Engine/RHI/D3D12/Device/D3D12Device.cpp
    Engine/RHI/D3D12/SwapChain/D3D12SwapChain.cpp
    Engine/RHI/D3D12/CommandQueue/D3D12CommandQueue.cpp
    Engine/RHI/D3D12/CommandList/D3D12CommandList.cpp
    Engine/RHI/D3D12/Buffer/D3D12Buffer.cpp
    Engine/RHI/D3D12/Texture/D3D12Texture.cpp
    Engine/RHI/D3D12/Fence/D3D12Fence.cpp
    Engine/RHI/D3D12/Descriptor/D3D12DescriptorHeap.cpp
    Engine/RHI/D3D12/Pipeline/D3D12Pipeline.cpp
    Engine/RHI/D3D12/Timing/D3D12TimestampQuery.cpp
    Engine/RHI/D3D12/RayTracing/D3D12RayTracing.cpp
    Engine/RHI/D3D12/Vrs/D3D12VrsCapabilities.cpp
    Engine/RHI/D3D12/Vrs/D3D12VrsHelper.cpp
    Engine/RHI/D3D12/Vrs/D3D12SamplerFeedbackHelper.cpp
)

target_include_directories(AetherRHID3D12
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherRHID3D12
    PUBLIC
        AetherRHIInterface
        AetherCore
        AetherPlatform
        d3d12
        dxgi
        dxguid
)

# -----------------------------------------------------------------------------
# AetherRHI: factory and backend-neutral frame orchestration
# -----------------------------------------------------------------------------
add_library(AetherRHI STATIC
    Engine/RHI/RHIFactory.cpp
    Engine/RHI/RHIContext.cpp
)

target_include_directories(AetherRHI
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherRHI
    PUBLIC
        AetherRHIInterface
        AetherCore
    PRIVATE
        AetherRHID3D12
)

# -----------------------------------------------------------------------------
# AetherApplication: engine lifecycle orchestration (no D3D12 dependency)
# -----------------------------------------------------------------------------
add_library(AetherApplication STATIC
    Engine/Core/Application/Application.cpp
)

target_include_directories(AetherApplication
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherApplication
    PUBLIC
        AetherCore
        AetherPlatform
        AetherRHI
)

# -----------------------------------------------------------------------------
# AetherAnimation: Stage 8 skeleton, animation clips, blending and skinning
# -----------------------------------------------------------------------------
add_library(AetherAnimation STATIC
    Engine/Animation/Bone.cpp
    Engine/Animation/Skeleton.cpp
    Engine/Animation/AnimationClip.cpp
    Engine/Animation/AnimationController.cpp
    Engine/Animation/AnimationMath.cpp
    Engine/Animation/AnimationStateMachine.cpp
    Engine/Animation/BlendTree.cpp
    Engine/Animation/AnimationLayer.cpp
    Engine/Animation/InverseKinematics.cpp
    Engine/Animation/RootMotion.cpp
)

target_include_directories(AetherAnimation
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherAnimation
    PUBLIC AetherCore
)

# -----------------------------------------------------------------------------
# AetherRenderer: Stage 4 basic forward renderer (DXC shader compiler)
# -----------------------------------------------------------------------------
set(AETHER_BASIC_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/Basic.hlsl")
set(AETHER_BASIC_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/Basic.hlsl")
set(AETHER_PBR_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/PBR.hlsl")
set(AETHER_PBR_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/PBR.hlsl")
set(AETHER_SKYBOX_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/Skybox.hlsl")
set(AETHER_SKYBOX_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/Skybox.hlsl")
set(AETHER_IBL_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/IBLConvolve.hlsl")
set(AETHER_IBL_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/IBLConvolve.hlsl")
set(AETHER_BRDFLUT_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/BRDFLUT.hlsl")
set(AETHER_BRDFLUT_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/BRDFLUT.hlsl")
set(AETHER_SHADOW_SHADER_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/Shadow.hlsl")
set(AETHER_SHADOW_SHADER_OUT "${CMAKE_BINARY_DIR}/Shaders/Shadow.hlsl")
set(AETHER_STAGE7_SHADER_NAMES
    Fullscreen PostCommon GBuffer GBufferInstanced DeferredLighting SSAO Bloom TAAResolve PostFinal DebugView
    AtmosphereFog MotionBlur DepthOfField LightShafts RayTracing GpuCulling GpuDriven Water Road
    Skinning VirtualTexture VirtualTextureFeedback)
set(AETHER_STAGE7_SHADER_SRCS)
set(AETHER_STAGE7_SHADER_OUTS)
foreach(shader ${AETHER_STAGE7_SHADER_NAMES})
    list(APPEND AETHER_STAGE7_SHADER_SRCS
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/${shader}.hlsl")
    list(APPEND AETHER_STAGE7_SHADER_OUTS
        "${CMAKE_BINARY_DIR}/Shaders/${shader}.hlsl")
endforeach()

set(AETHER_COPY_SHADER_COMMANDS)
foreach(shader ${AETHER_STAGE7_SHADER_NAMES})
    list(APPEND AETHER_COPY_SHADER_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/${shader}.hlsl"
            "${CMAKE_BINARY_DIR}/Shaders/${shader}.hlsl")
endforeach()

add_custom_command(
    OUTPUT "${AETHER_BASIC_SHADER_OUT}" "${AETHER_PBR_SHADER_OUT}"
           "${AETHER_SKYBOX_SHADER_OUT}" "${AETHER_IBL_SHADER_OUT}"
           "${AETHER_BRDFLUT_SHADER_OUT}" "${AETHER_SHADOW_SHADER_OUT}"
           ${AETHER_STAGE7_SHADER_OUTS}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_BASIC_SHADER_SRC}" "${AETHER_BASIC_SHADER_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_PBR_SHADER_SRC}" "${AETHER_PBR_SHADER_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_SKYBOX_SHADER_SRC}" "${AETHER_SKYBOX_SHADER_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_IBL_SHADER_SRC}" "${AETHER_IBL_SHADER_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_BRDFLUT_SHADER_SRC}" "${AETHER_BRDFLUT_SHADER_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${AETHER_SHADOW_SHADER_SRC}" "${AETHER_SHADOW_SHADER_OUT}"
    ${AETHER_COPY_SHADER_COMMANDS}
    DEPENDS "${AETHER_BASIC_SHADER_SRC}" "${AETHER_PBR_SHADER_SRC}"
            "${AETHER_SKYBOX_SHADER_SRC}" "${AETHER_IBL_SHADER_SRC}"
            "${AETHER_BRDFLUT_SHADER_SRC}" "${AETHER_SHADOW_SHADER_SRC}"
            ${AETHER_STAGE7_SHADER_SRCS}
    COMMENT "Copying engine shaders into build directory"
)
add_custom_target(AetherEngineShaders
    DEPENDS "${AETHER_BASIC_SHADER_OUT}" "${AETHER_PBR_SHADER_OUT}"
            "${AETHER_SKYBOX_SHADER_OUT}" "${AETHER_IBL_SHADER_OUT}"
            "${AETHER_BRDFLUT_SHADER_OUT}" "${AETHER_SHADOW_SHADER_OUT}"
            ${AETHER_STAGE7_SHADER_OUTS})

add_library(AetherRenderer STATIC
    Engine/Renderer/Shader/ShaderCompiler.cpp
    Engine/Renderer/Graph/RenderGraph.cpp
    Engine/Renderer/PostProcess/FullscreenPass.cpp
    Engine/Renderer/PostProcess/ModernPipeline.cpp
    Engine/Renderer/Culling/GpuCulling.cpp
    Engine/Renderer/Instancing/InstanceBatchBuilder.cpp
    Engine/Renderer/Instancing/InstanceBuffer.cpp
    Engine/Renderer/Instancing/IndirectInstanceDrawer.cpp
    Engine/Renderer/Optimization/LargeScaleOptimizer.cpp
    Engine/Renderer/Optimization/GpuResourcePool.cpp
    Engine/Renderer/Optimization/MemoryBudgetManager.cpp
    Engine/Renderer/Water/WaterRenderer.cpp
    Engine/Renderer/Road/RoadRenderer.cpp
    Engine/Renderer/Geometry/Mesh.cpp
    Engine/Renderer/Geometry/ManorGeometry.cpp
    Engine/Renderer/Lighting/Light.h
    Engine/Renderer/Material/BasicMaterial.cpp
    Engine/Renderer/Material/PBRMaterial.cpp
    Engine/Renderer/Material/SkyboxMaterial.cpp
    Engine/Renderer/Texture/Texture2D.cpp
    Engine/Renderer/Texture/EnvironmentMap.cpp
    Engine/Renderer/Texture/IBLMap.cpp
    Engine/Renderer/Texture/BRDFLUT.cpp
    Engine/Renderer/Texture/VirtualTexture.cpp
    Engine/Renderer/Texture/VirtualTexturePageTable.cpp
    Engine/Renderer/Texture/VirtualTexturePhysicalPool.cpp
    Engine/Renderer/Texture/VirtualTextureFeedback.cpp
    Engine/Renderer/Shadow/ShadowMap.cpp
    Engine/Renderer/Shadow/CascadeShadowMap.cpp
    Engine/Renderer/Shadow/PointLightShadowMap.cpp
    Engine/Renderer/Shadow/ContactShadow.cpp
    Engine/Renderer/Scene/Camera.cpp
    Engine/Renderer/Scene/ManorScene.cpp
    Engine/Renderer/Scene/SceneRenderer.cpp
    Engine/Renderer/Scene/AnimationSystem.cpp
    Engine/Renderer/Renderer.cpp
)

add_dependencies(AetherRenderer AetherEngineShaders)

target_include_directories(AetherRenderer
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherRenderer
    PUBLIC
        AetherCore
        AetherPlatform
        AetherRHI
        AetherResource
        AetherScene
        AetherAnimation
)

target_compile_definitions(AetherRenderer
    PUBLIC
        AETHER_BASIC_SHADER_PATH="${AETHER_BASIC_SHADER_OUT}"
        AETHER_PBR_SHADER_PATH="${AETHER_PBR_SHADER_OUT}"
        AETHER_SKYBOX_SHADER_PATH="${AETHER_SKYBOX_SHADER_OUT}"
        AETHER_IBL_SHADER_PATH="${AETHER_IBL_SHADER_OUT}"
        AETHER_BRDFLUT_SHADER_PATH="${AETHER_BRDFLUT_SHADER_OUT}"
        AETHER_SHADOW_SHADER_PATH="${AETHER_SHADOW_SHADER_OUT}"
        AETHER_FULLSCREEN_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Fullscreen.hlsl"
        AETHER_GBUFFER_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/GBuffer.hlsl"
        AETHER_GBUFFER_INSTANCED_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/GBufferInstanced.hlsl"
        AETHER_DEFERRED_LIGHTING_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/DeferredLighting.hlsl"
        AETHER_SSAO_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/SSAO.hlsl"
        AETHER_BLOOM_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Bloom.hlsl"
        AETHER_TAA_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/TAAResolve.hlsl"
        AETHER_POST_FINAL_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/PostFinal.hlsl"
        AETHER_DEBUG_VIEW_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/DebugView.hlsl"
        AETHER_ATMOSPHERE_FOG_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/AtmosphereFog.hlsl"
        AETHER_MOTION_BLUR_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/MotionBlur.hlsl"
        AETHER_DEPTH_OF_FIELD_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/DepthOfField.hlsl"
        AETHER_LIGHT_SHAFTS_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/LightShafts.hlsl"
        AETHER_RAY_TRACING_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/RayTracing.hlsl"
        AETHER_GPU_CULLING_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/GpuCulling.hlsl"
        AETHER_GPU_DRIVEN_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/GpuDriven.hlsl"
        AETHER_WATER_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Water.hlsl"
        AETHER_ROAD_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Road.hlsl"
        AETHER_GPU_SKINNING_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Skinning.hlsl"
        AETHER_VIRTUAL_TEXTURE_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/VirtualTexture.hlsl"
        AETHER_VIRTUAL_TEXTURE_FEEDBACK_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/VirtualTextureFeedback.hlsl"
)

find_file(DXC_COMPILER_DLL dxcompiler.dll
    PATHS
        "D:/Windows Kits/10/bin/10.0.26100.0/x64"
        "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
)
if(DXC_COMPILER_DLL)
    target_compile_definitions(AetherRenderer
        PRIVATE
            AETHER_DXC_DLL_PATH=L\"${DXC_COMPILER_DLL}\"
    )
endif()

# -----------------------------------------------------------------------------
# Pinned third-party source dependencies (Stage 6)
#   Assimp 5.4.3       (BSD-3-Clause): glTF 2.0 importer only
#   DirectXTex sept2023 (MIT):         image decode / conversion only
# Suppress third-party compiler warnings without weakening engine /W4.
# -----------------------------------------------------------------------------
set(AETHER_SAVED_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /W0")

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_IGNORE_GIT_HASH ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/assimp-5.4.3)

set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
set(BUILD_DX11 OFF CACHE BOOL "" FORCE)
set(BUILD_DX12 OFF CACHE BOOL "" FORCE)
set(BC_USE_OPENMP OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/DirectXTex-sept2023)

set(CMAKE_CXX_FLAGS "${AETHER_SAVED_CXX_FLAGS}")
unset(AETHER_SAVED_CXX_FLAGS)

# Jolt Physics 5.3.0 (MIT): static library, samples/tools/tests disabled.
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
add_subdirectory(ThirdParty/JoltPhysics-5.3.0/Build)

# Dear ImGui 1.92.2b (MIT): Win32 + D3D12 backends for Stage 9 Editor UI.
set(AETHER_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/imgui-1.92.2b")
add_library(AetherImGui STATIC
    "${AETHER_IMGUI_DIR}/imgui.cpp"
    "${AETHER_IMGUI_DIR}/imgui_draw.cpp"
    "${AETHER_IMGUI_DIR}/imgui_tables.cpp"
    "${AETHER_IMGUI_DIR}/imgui_widgets.cpp"
    "${AETHER_IMGUI_DIR}/backends/imgui_impl_win32.cpp"
    "${AETHER_IMGUI_DIR}/backends/imgui_impl_dx12.cpp"
)
target_include_directories(AetherImGui
    PUBLIC
        "${AETHER_IMGUI_DIR}"
        "${AETHER_IMGUI_DIR}/backends"
)
target_link_libraries(AetherImGui PUBLIC d3d12 dxgi)
# Pinned third-party source: suppress its warnings without relaxing engine /W4.
set_target_properties(AetherImGui PROPERTIES COMPILE_OPTIONS "/W0")

# Lua 5.4.7 (MIT): scripting runtime for Stage 10. Compile the library sources
# only (no lua.c / luac.c standalone interpreters) as a static library.
set(AETHER_LUA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/lua-5.4.7/src")
set(AETHER_LUA_SOURCES
    lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldblib.c
    ldebug.c ldo.c ldump.c lfunc.c lgc.c linit.c liolib.c llex.c
    lmathlib.c lmem.c loadlib.c lobject.c lopcodes.c loslib.c lparser.c
    lstate.c lstring.c lstrlib.c ltable.c ltablib.c ltm.c lundump.c
    lutf8lib.c lvm.c lzio.c)
list(TRANSFORM AETHER_LUA_SOURCES PREPEND "${AETHER_LUA_DIR}/")
add_library(AetherLua STATIC ${AETHER_LUA_SOURCES})
target_include_directories(AetherLua PUBLIC "${AETHER_LUA_DIR}")
set_target_properties(AetherLua PROPERTIES COMPILE_OPTIONS "/W0")

# RecastNavigation / Detour 1.6.0 (Zlib): navmesh voxelization and pathfinding.
# Pinned source dependency; samples/tools/tests disabled via direct source list.
set(AETHER_RECAST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/recastnavigation-1.6.0")
add_library(AetherRecast STATIC
    "${AETHER_RECAST_DIR}/Recast/Source/Recast.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastAlloc.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastArea.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastAssert.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastContour.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastFilter.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastLayers.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastMesh.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastMeshDetail.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastRasterization.cpp"
    "${AETHER_RECAST_DIR}/Recast/Source/RecastRegion.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourAlloc.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourAssert.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourCommon.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourNavMesh.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourNavMeshBuilder.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourNavMeshQuery.cpp"
    "${AETHER_RECAST_DIR}/Detour/Source/DetourNode.cpp"
)
target_include_directories(AetherRecast
    PUBLIC
        "${AETHER_RECAST_DIR}/Recast/Include"
        "${AETHER_RECAST_DIR}/Detour/Include"
)
# DT_POLYREF64 avoids the 32-bit ref salt/poly/tile limit for 1 km^2+ open worlds.
target_compile_definitions(AetherRecast PUBLIC DT_POLYREF64)
set_target_properties(AetherRecast PROPERTIES COMPILE_OPTIONS "/W0")

# -----------------------------------------------------------------------------
# AetherResource: Asset ID / Manager, glTF + texture import, material resource
# -----------------------------------------------------------------------------
add_library(AetherResource STATIC
    Engine/Resource/Asset/AssetId.cpp
    Engine/Resource/Asset/AssetTypes.cpp
    Engine/Resource/Asset/AssetManager.cpp
    Engine/Resource/Database/AssetDependencyGraph.cpp
    Engine/Resource/Database/AssetMetadata.cpp
    Engine/Resource/Database/AssetImportCache.cpp
    Engine/Resource/Database/AssetHotReloader.cpp
    Engine/Resource/Import/GLTFImporter.cpp
    Engine/Resource/Import/ImageCodec.cpp
    Engine/Resource/Import/TextureImporter.cpp
    Engine/Resource/Import/DefaultImporters.cpp
    Engine/Resource/Material/MaterialResource.cpp
    Engine/Resource/Streaming/ResourceStreamer.cpp
)

target_include_directories(AetherResource
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Engine
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/assimp-5.4.3/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/DirectXTex-sept2023/DirectXTex
)

target_link_libraries(AetherResource
    PUBLIC
        AetherCore
    PRIVATE
        assimp
        DirectXTex
        windowscodecs
)

# -----------------------------------------------------------------------------
# AetherScene: Stage 6 world / entity / component infrastructure
# -----------------------------------------------------------------------------
add_library(AetherScene STATIC
    Engine/Scene/World.cpp
    Engine/Scene/Component/TerrainComponent.cpp
    Engine/Scene/Serialization/Json.cpp
    Engine/Scene/Serialization/SceneSerializer.cpp
)

target_include_directories(AetherScene
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherScene
    PUBLIC
        AetherCore
        AetherResource
)

# -----------------------------------------------------------------------------
# AetherWorld: Stage 12 World Partition (Cell/Data Layer/HLOD/Origin Shifting)
# -----------------------------------------------------------------------------
add_library(AetherWorld STATIC
    Engine/World/WorldSpace.cpp
    Engine/World/Cell.cpp
    Engine/World/CellEvent.cpp
    Engine/World/HLOD.cpp
    Engine/World/WorldPartition.cpp
    Engine/World/WorldPartitionSerializer.cpp
    Engine/World/WorldStreamingController.cpp
    Engine/World/Terrain/TerrainHeightfield.cpp
    Engine/World/Terrain/Chunk/TerrainChunk.cpp
    Engine/World/Terrain/Chunk/TerrainQuadtree.cpp
    Engine/World/Terrain/Chunk/TerrainChunkStreamer.cpp
    Engine/World/Vegetation/VegetationDensityMap.cpp
    Engine/World/Vegetation/VegetationScatter.cpp
    Engine/World/Vegetation/VegetationSystem.cpp
    Engine/World/Water/WaterWaves.cpp
    Engine/World/Water/WaterShoreline.cpp
    Engine/World/Water/WaterBuoyancy.cpp
    Engine/World/Water/WaterSystem.cpp
    Engine/World/Spline/RoadSpline.cpp
    Engine/World/Spline/RoadTerrainConform.cpp
    Engine/World/Spline/RoadSurfaceBuilder.cpp
    Engine/World/Spline/RoadNetwork.cpp
    Engine/World/Spline/RoadSystem.cpp
)

target_include_directories(AetherWorld
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherWorld
    PUBLIC
        AetherCore
        AetherScene
        AetherResource
)

# -----------------------------------------------------------------------------
# AetherAudio: Stage 8 miniaudio integration and 3D spatial audio
# -----------------------------------------------------------------------------
add_library(AetherAudio STATIC
    Engine/Audio/AudioDevice.cpp
    Engine/Audio/AudioSource.cpp
    Engine/Audio/AudioSystem.cpp
)

target_include_directories(AetherAudio
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Engine
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/miniaudio-master
)

# Third-party single-header implementation: suppress its warnings without
# relaxing the engine's /W4 standard.
set_source_files_properties(Engine/Audio/AudioDevice.cpp
    PROPERTIES COMPILE_OPTIONS "/W0")

target_link_libraries(AetherAudio
    PUBLIC
        AetherCore
        AetherScene
)

# -----------------------------------------------------------------------------
# AetherPhysics: Stage 8 Jolt Physics integration, collision, rigid bodies, events
# -----------------------------------------------------------------------------
add_library(AetherPhysics STATIC
    Engine/Physics/PhysicsWorld.cpp
)

target_include_directories(AetherPhysics
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherPhysics
    PUBLIC
        AetherCore
        AetherScene
    PRIVATE
        Jolt
)

# -----------------------------------------------------------------------------
# AetherScripting: Stage 10 Lua runtime, game object bindings and hot reload
# -----------------------------------------------------------------------------
add_library(AetherScripting STATIC
    Engine/Scripting/ScriptRuntime.cpp
)

target_include_directories(AetherScripting
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherScripting
    PUBLIC AetherCore
    PRIVATE AetherLua
)

# -----------------------------------------------------------------------------
# AetherGameFramework: Stage 10 game project descriptor and configuration
# -----------------------------------------------------------------------------
add_library(AetherGameFramework STATIC
    Runtime/Game/GameConfig.cpp
    Runtime/Game/GameProject.cpp
)

target_include_directories(AetherGameFramework
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/Runtime
)

target_link_libraries(AetherGameFramework
    PUBLIC
        AetherCore
        AetherScene
)

# -----------------------------------------------------------------------------
# AetherGameplay: Stage 12 OW-016 character, OW-017 navigation, OW-018 NPC AI
# -----------------------------------------------------------------------------
add_library(AetherGameplay STATIC
    Engine/Gameplay/Character/CharacterController.cpp
    Engine/Gameplay/Character/CharacterInputMapper.cpp
    Engine/Gameplay/Navigation/NavMeshVoxelizer.cpp
    Engine/Gameplay/Navigation/NavigationSystem.cpp
    Engine/Gameplay/AI/BehaviorTree.cpp
    Engine/Gameplay/AI/NpcPerception.cpp
    Engine/Gameplay/AI/NpcPathFollower.cpp
    Engine/Gameplay/AI/NpcScheduler.cpp
    Engine/Gameplay/AI/NpcSystem.cpp
    Engine/Gameplay/Inventory/InventorySystem.cpp
    Engine/Gameplay/Crafting/CraftingSystem.cpp
    Engine/Gameplay/Character/CharacterStatsSystem.cpp
    Engine/Gameplay/Interaction/InteractionSystem.cpp
    Engine/Gameplay/Time/GameTimeSystem.cpp
    Engine/Gameplay/Save/SaveGameSystem.cpp
)

target_include_directories(AetherGameplay
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherGameplay
    PUBLIC
        AetherCore
        AetherScene
        AetherPhysics
        AetherWorld
        AetherRenderer
        AetherPlatform
        AetherGameFramework
    PRIVATE
        AetherRecast
)

# -----------------------------------------------------------------------------
# AetherBaking / AetherBakingTools: OW-020 baked artifact format, manifest,
# loader and deterministic WorldBaker / AssetCompiler core. Kept in dedicated
# targets so AetherResource never links upward into AetherWorld/AetherGameplay.
# -----------------------------------------------------------------------------
add_library(AetherBaking STATIC
    Engine/Resource/Baking/BakedArtifactFormat.cpp
    Engine/Resource/Baking/BakedManifest.cpp
    Engine/Resource/Baking/BakedWorldLoader.cpp
)
target_include_directories(AetherBaking
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)
target_link_libraries(AetherBaking
    PUBLIC
        AetherCore
        AetherScene
        AetherResource
        AetherWorld
        AetherGameplay
        AetherRecast
)

add_library(AetherBakingTools STATIC
    Tools/AssetCompiler/AssetCompiler.cpp
    Tools/WorldBaker/WorldBaker.cpp
    Tools/WorldBaker/EnvironmentSourceAdapter.cpp
    Editor/Tools/EnvironmentEditDocument.cpp
)
target_include_directories(AetherBakingTools
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(AetherBakingTools
    PUBLIC
        AetherBaking
)

# -----------------------------------------------------------------------------
# AetherEditorUI: Stage 9 ImGui panels, gizmo and scene interaction
# -----------------------------------------------------------------------------
add_library(AetherEditorUI STATIC
    Editor/Tools/EnvironmentBrush.cpp
    Editor/Tools/EnvironmentEditDocument.cpp
    Editor/Tools/EnvironmentToolset.cpp
    Editor/Tools/Rendering/EnvironmentPreview.cpp
    Editor/UI/EditorState.cpp
    Editor/UI/EditorCommandStack.cpp
    Editor/UI/AssetThumbnailCache.cpp
    Editor/UI/AssetOperations.cpp
    Editor/UI/ImGuiRenderer.cpp
    Editor/UI/EditorUI.cpp
)

target_include_directories(AetherEditorUI
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(AetherEditorUI
    PUBLIC
        AetherCore
        AetherPlatform
        AetherRHI
        AetherRenderer
        AetherScene
        AetherWorld
        AetherImGui
)

# -----------------------------------------------------------------------------
# Applications (console subsystem during Stage 0-4 so logs are visible)
# -----------------------------------------------------------------------------
add_executable(AetherEditor
    Editor/Main/main.cpp
)

target_link_libraries(AetherEditor
    PRIVATE
        AetherApplication
        AetherRenderer
        AetherScene
        AetherWorld
        AetherAudio
        AetherPhysics
        AetherEditorUI
)

add_executable(AetherRuntime
    Runtime/Main/main.cpp
)

target_link_libraries(AetherRuntime
    PRIVATE
        AetherApplication
        AetherRenderer
        AetherScene
        AetherWorld
        AetherAudio
        AetherPhysics
        AetherGameFramework
        AetherGameplay
        AetherScripting
        AetherBaking
)

# Stage 10 game packager: assembles a self-contained runnable game directory.
add_executable(AetherGamePackager
    Tools/GamePackager/main.cpp
)
target_link_libraries(AetherGamePackager
    PRIVATE
        AetherCore
        AetherGameFramework
        AetherBaking
)
if(DXC_COMPILER_DLL)
    target_compile_definitions(AetherGamePackager
        PRIVATE
            AETHER_DXC_DLL_PATH=L\"${DXC_COMPILER_DLL}\"
    )
endif()

# OW-020 offline content baking tools: AssetCompiler and WorldBaker.
add_executable(AetherAssetCompiler
    Tools/AssetCompiler/main.cpp
)
target_link_libraries(AetherAssetCompiler
    PRIVATE
        AetherBakingTools
)

add_executable(AetherWorldBaker
    Tools/WorldBaker/main.cpp
)
target_link_libraries(AetherWorldBaker
    PRIVATE
        AetherBakingTools
)

# Reproducible generator for the real glTF manor assets (glTF + GLB).
add_executable(AetherManorAssetGenerator
    Tools/ManorAssetGenerator/main.cpp
)
target_link_libraries(AetherManorAssetGenerator
    PRIVATE
        AetherCore
        AetherRenderer
)

# Offline builder for the serialized glTF manor scene file.
add_executable(AetherManorSceneBuilder
    Tools/ManorSceneBuilder/main.cpp
)
target_link_libraries(AetherManorSceneBuilder
    PRIVATE
        AetherCore
        AetherRenderer
        AetherResource
        AetherScene
)

# Stage 11.3 fixed-scene golden image capture / regression comparison tool.
add_executable(AetherRenderBaseline
    Tools/RenderBaseline/main.cpp
)
target_include_directories(AetherRenderBaseline
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests
)
target_compile_definitions(AetherRenderBaseline
    PRIVATE
        AETHER_BASELINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Baselines"
        AETHER_OPENWORLD_SCENE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Content/Scenes/OpenWorldTest.scene.json"
)
target_link_libraries(AetherRenderBaseline
    PRIVATE
        AetherCore
        AetherPlatform
        AetherRHI
        AetherRenderer
        AetherResource
)

# RENDER-AUDIT-FIX-001 fixed-camera material comparison capture tool.
add_executable(AetherPBRMaterialCapture
    Tools/PBRMaterialCapture/main.cpp
)
target_include_directories(AetherPBRMaterialCapture
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests
)
target_compile_definitions(AetherPBRMaterialCapture
    PRIVATE
        AETHER_PBR_AUDIT_FIX_001
)
target_link_libraries(AetherPBRMaterialCapture
    PRIVATE
        AetherCore
        AetherPlatform
        AetherRHI
        AetherRenderer
        AetherResource
)

# OW-024 deterministic open world integration test scene generator.
add_executable(AetherOpenWorldSceneBuilder
    Tools/OpenWorldSceneBuilder/main.cpp
)
target_link_libraries(AetherOpenWorldSceneBuilder
    PRIVATE
        AetherScene
)

# Demo001 (Countryside Manor): deterministic scene generator.
add_executable(AetherDemo001SceneBuilder
    Tools/Demo001SceneBuilder/main.cpp
)
target_link_libraries(AetherDemo001SceneBuilder
    PRIVATE
        AetherScene
)

# Demo001 UI (M4): data-bound ImGui HUD / Inventory / PauseMenu panels.
add_library(AetherDemo001UI STATIC
    Demo001/Source/UI/DemoUI.cpp
    Demo001/Source/UI/DeathOverlay.cpp
    Demo001/Source/UI/HudPanel.cpp
    Demo001/Source/UI/InventoryPanel.cpp
    Demo001/Source/UI/PauseMenu.cpp
    Demo001/Source/UI/UiDataBinding.cpp
)
target_include_directories(AetherDemo001UI
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(AetherDemo001UI
    PUBLIC
        AetherCore
        AetherPlatform
        AetherRHI
        AetherScene
        AetherGameplay
        AetherImGui
)

# Demo001 (Countryside Manor): standalone runnable game executable (M5).
add_executable(AetherDemo001
    Demo001/Source/Main/main.cpp
    Demo001/Source/Game/CharacterAnimationRig.cpp
    Demo001/Source/Game/Demo001Config.cpp
    Demo001/Source/Game/DayNightController.cpp
)
target_include_directories(AetherDemo001
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(AetherDemo001
    PRIVATE
        AetherApplication
        AetherRenderer
        AetherScene
        AetherWorld
        AetherAudio
        AetherPhysics
        AetherGameFramework
        AetherGameplay
        AetherDemo001UI
)

# OW-023 long-running performance stress / leak detection tool.
add_executable(AetherPerformanceStress
    Tools/PerformanceStress/main.cpp
)
target_link_libraries(AetherPerformanceStress
    PRIVATE
        AetherCore
        AetherPlatform
        AetherRHI
        AetherRenderer
        AetherResource
)
if(DXC_COMPILER_DLL)
    target_compile_definitions(AetherPerformanceStress
        PRIVATE
            AETHER_DXC_DLL_PATH=L\"${DXC_COMPILER_DLL}\"
    )
endif()

# -----------------------------------------------------------------------------
# Unit and integration tests (local pinned GoogleTest source dependency)
# -----------------------------------------------------------------------------
if(AETHER_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/googletest-1.17.0"
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    add_executable(AetherUnitTests
        Tests/UnitTests/CoreTests.cpp
        Tests/UnitTests/MathTests.cpp
        Tests/UnitTests/SceneTests.cpp
        Tests/UnitTests/Stage6SceneTests.cpp
        Tests/UnitTests/Stage7RenderGraphTests.cpp
        Tests/UnitTests/ManorGeometryTests.cpp
        Tests/UnitTests/GLTFManorImportTests.cpp
        Tests/UnitTests/Stage8AnimationTests.cpp
        Tests/UnitTests/Stage8AnimationImportTests.cpp
        Tests/UnitTests/Stage8AudioTests.cpp
        Tests/UnitTests/Stage8PhysicsTests.cpp
        Tests/UnitTests/Stage9EditorStateTests.cpp
        Tests/UnitTests/Stage10GameProjectTests.cpp
        Tests/UnitTests/Stage10ScriptingTests.cpp
        Tests/UnitTests/Stage11AtmosphereTests.cpp
        Tests/UnitTests/Stage11PerformanceTests.cpp
        Tests/UnitTests/Stage11RenderRegressionTests.cpp
        Tests/UnitTests/Stage12CoreTests.cpp
        Tests/UnitTests/Stage12AssetPipelineTests.cpp
        Tests/UnitTests/Stage12WorldPartitionTests.cpp
        Tests/UnitTests/Stage12CellStreamingTests.cpp
        Tests/UnitTests/Stage12TerrainTests.cpp
        Tests/UnitTests/Stage12TerrainChunkTests.cpp
        Tests/UnitTests/Stage12InstancingTests.cpp
        Tests/UnitTests/Stage12VegetationTests.cpp
        Tests/UnitTests/Stage12WaterTests.cpp
        Tests/UnitTests/Stage12RoadTests.cpp
        Tests/UnitTests/Stage12CharacterTests.cpp
        Tests/UnitTests/Stage12NavigationTests.cpp
        Tests/UnitTests/Stage12NpcTests.cpp
        Tests/UnitTests/Stage12EnvironmentEditorTests.cpp
        Tests/UnitTests/Stage12AnimationTests.cpp
        Tests/UnitTests/Stage12VirtualTextureTests.cpp
        Tests/UnitTests/Stage12BakingTests.cpp
        Tests/UnitTests/Stage12PerformanceBudgetTests.cpp
        Demo001/Source/Game/CharacterAnimationRig.cpp
        Demo001/Source/Game/Demo001Config.cpp
        Demo001/Tests/Demo001AnimationTests.cpp
        Demo001/Tests/Demo001CharacterTests.cpp
        Demo001/Tests/Demo001ControlValidationTests.cpp
        Demo001/Tests/Demo001InventoryTests.cpp
        Demo001/Tests/Demo001StatsTests.cpp
        Demo001/Tests/Demo001SurvivalTests.cpp
        Demo001/Tests/Demo001InteractionTests.cpp
        Demo001/Tests/Demo001TimeTests.cpp
        Demo001/Tests/Demo001UiTests.cpp
        Editor/Tools/EnvironmentBrush.cpp
        Editor/Tools/EnvironmentEditDocument.cpp
        Editor/Tools/EnvironmentToolset.cpp
        Editor/Tools/Rendering/EnvironmentPreview.cpp
        Editor/UI/EditorState.cpp
        Editor/UI/EditorCommandStack.cpp
        Editor/UI/AssetThumbnailCache.cpp
        Editor/UI/AssetOperations.cpp
    )

    target_include_directories(AetherUnitTests
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    )

    target_compile_definitions(AetherUnitTests
        PRIVATE
            AETHER_TEST_TEMP_DIR="${CMAKE_BINARY_DIR}/Temp"
            AETHER_DEMO001_SCENE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Content/Demo001/Scenes/Demo001Manor.scene.json"
    )

    target_link_libraries(AetherUnitTests
        PRIVATE
            AetherCore
            AetherPlatform
            AetherRHI
            AetherRenderer
            AetherResource
            AetherScene
            AetherWorld
            AetherAnimation
            AetherAudio
            AetherPhysics
            AetherGameFramework
            AetherGameplay
            AetherScripting
            AetherBaking
            AetherBakingTools
            AetherDemo001UI
            GTest::gtest_main
    )

    add_executable(AetherIntegrationTests
        Tests/IntegrationTests/WindowIntegrationTest.cpp
        Tests/IntegrationTests/RHIIntegrationTest.cpp
        Tests/IntegrationTests/RendererIntegrationTest.cpp
        Tests/IntegrationTests/PBRMaterialIntegrationTest.cpp
        Tests/IntegrationTests/PBRTextureChainRenderTests.cpp
        Tests/IntegrationTests/LightingAndNormalMappingTest.cpp
        Tests/IntegrationTests/EnvironmentMapTest.cpp
        Tests/IntegrationTests/IBLTest.cpp
        Tests/IntegrationTests/BRDFLUTTest.cpp
        Tests/IntegrationTests/ShadowMappingTest.cpp
        Tests/IntegrationTests/CascadeShadowMapTest.cpp
        Tests/IntegrationTests/PointLightShadowTest.cpp
        Tests/IntegrationTests/ContactShadowTest.cpp
        Tests/IntegrationTests/Stage6SceneIntegrationTest.cpp
        Tests/IntegrationTests/Stage7ModernPipelineTest.cpp
        Tests/IntegrationTests/ManorSceneTest.cpp
        Tests/IntegrationTests/GLTFManorSceneTest.cpp
        Tests/IntegrationTests/Stage8AnimationRenderTest.cpp
        Tests/IntegrationTests/Stage8ManorFullSceneTest.cpp
        Tests/IntegrationTests/Stage11CinematicTests.cpp
        Tests/IntegrationTests/Stage11PerformanceTests.cpp
        Tests/IntegrationTests/Stage11RenderRegressionTests.cpp
        Tests/IntegrationTests/Stage12FencedReleaseTests.cpp
        Tests/IntegrationTests/Stage12AsyncUploadTests.cpp
        Tests/IntegrationTests/Stage12RtxCacheTests.cpp
        Tests/IntegrationTests/Stage12TerrainRenderTests.cpp
        Tests/IntegrationTests/Stage12TerrainLodRenderTests.cpp
        Tests/IntegrationTests/Stage12InstancingTests.cpp
        Tests/IntegrationTests/Stage12VegetationRenderTests.cpp
        Tests/IntegrationTests/Stage12WaterRenderTests.cpp
        Tests/IntegrationTests/Stage12RoadRenderTests.cpp
        Tests/IntegrationTests/Stage12CharacterRenderTests.cpp
        Tests/IntegrationTests/Stage12NavigationIntegrationTest.cpp
        Tests/IntegrationTests/Stage12NpcIntegrationTest.cpp
        Tests/IntegrationTests/Stage12EnvironmentEditorRenderTests.cpp
        Tests/IntegrationTests/Stage12GpuSkinningRenderTests.cpp
        Tests/IntegrationTests/Stage12VirtualTextureRenderTests.cpp
        Tests/IntegrationTests/Stage12BakingTests.cpp
        Tests/IntegrationTests/Stage12PerformanceBudgetTests.cpp
        Tests/IntegrationTests/Stage12OpenWorldRenderTests.cpp
        Demo001/Source/Game/DayNightController.cpp
        Demo001/Tests/Demo001DayNightRenderTests.cpp
        Editor/Tools/EnvironmentBrush.cpp
        Editor/Tools/EnvironmentEditDocument.cpp
        Editor/Tools/EnvironmentToolset.cpp
        Editor/Tools/Rendering/EnvironmentPreview.cpp
        Editor/UI/EditorCommandStack.cpp
        Editor/UI/EditorState.cpp
    )

    target_compile_definitions(AetherIntegrationTests
        PRIVATE
            AETHER_BASELINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Baselines"
            AETHER_OPENWORLD_SCENE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Content/Scenes/OpenWorldTest.scene.json"
    )

    target_link_libraries(AetherIntegrationTests
        PRIVATE
            AetherCore
            AetherPlatform
            AetherRHI
            AetherRenderer
            AetherResource
            AetherScene
            AetherWorld
            AetherAnimation
            AetherAudio
            AetherPhysics
            AetherGameFramework
            AetherGameplay
            AetherBaking
            AetherBakingTools
            GTest::gtest_main
    )

    # Test-only shader bytecode so Stage 3 can validate PSO creation for real.
    find_program(DXC_EXECUTABLE dxc
        PATHS
            "D:/Windows Kits/10/bin/10.0.26100.0/x64"
            "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
    )
    if(DXC_EXECUTABLE)
        set(TEST_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/RHIStage3Test.hlsl")
        set(TEST_VS_CSO "${CMAKE_BINARY_DIR}/Generated/RHIStage3TestVS.cso")
        set(TEST_PS_CSO "${CMAKE_BINARY_DIR}/Generated/RHIStage3TestPS.cso")

        add_custom_command(
            OUTPUT "${TEST_VS_CSO}" "${TEST_PS_CSO}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/Generated"
            COMMAND "${DXC_EXECUTABLE}" -T vs_6_0 -E VSMain -Fo "${TEST_VS_CSO}" "${TEST_SHADER_SRC}"
            COMMAND "${DXC_EXECUTABLE}" -T ps_6_0 -E PSMain -Fo "${TEST_PS_CSO}" "${TEST_SHADER_SRC}"
            DEPENDS "${TEST_SHADER_SRC}"
            COMMENT "Compiling Stage 3 RHI test shaders with dxc"
        )
        set(TERRAIN_BLEND_SHADER_SRC
            "${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/TerrainLayerBlend.hlsl")
        set(TERRAIN_BLEND_VS_CSO "${CMAKE_BINARY_DIR}/Generated/TerrainLayerBlendVS.cso")
        set(TERRAIN_BLEND_PS_CSO "${CMAKE_BINARY_DIR}/Generated/TerrainLayerBlendPS.cso")
        set(TERRAIN_LOD_SHADER_SRC
            "${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/TerrainLodBlend.hlsl")
        set(TERRAIN_LOD_VS_CSO "${CMAKE_BINARY_DIR}/Generated/TerrainLodBlendVS.cso")
        set(TERRAIN_LOD_PS_CSO "${CMAKE_BINARY_DIR}/Generated/TerrainLodBlendPS.cso")
        set(INSTANCING_STRESS_SHADER_SRC
            "${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/InstancingStress.hlsl")
        set(INSTANCING_STRESS_VS_CSO "${CMAKE_BINARY_DIR}/Generated/InstancingStressVS.cso")
        set(INSTANCING_STRESS_PS_CSO "${CMAKE_BINARY_DIR}/Generated/InstancingStressPS.cso")
        set(VEGETATION_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/Shaders/Vegetation.hlsl")
        set(VEGETATION_VS_CSO "${CMAKE_BINARY_DIR}/Generated/VegetationVS.cso")
        set(VEGETATION_PS_CSO "${CMAKE_BINARY_DIR}/Generated/VegetationPS.cso")
        add_custom_command(
            OUTPUT "${TERRAIN_BLEND_VS_CSO}" "${TERRAIN_BLEND_PS_CSO}"
            COMMAND "${DXC_EXECUTABLE}" -T vs_6_0 -E VSMain -Fo "${TERRAIN_BLEND_VS_CSO}" "${TERRAIN_BLEND_SHADER_SRC}"
            COMMAND "${DXC_EXECUTABLE}" -T ps_6_0 -E PSMain -Fo "${TERRAIN_BLEND_PS_CSO}" "${TERRAIN_BLEND_SHADER_SRC}"
            DEPENDS "${TERRAIN_BLEND_SHADER_SRC}"
            COMMENT "Compiling terrain layer blend test shaders with dxc"
        )
        add_custom_command(
            OUTPUT "${TERRAIN_LOD_VS_CSO}" "${TERRAIN_LOD_PS_CSO}"
            COMMAND "${DXC_EXECUTABLE}" -T vs_6_0 -E VSMain -Fo "${TERRAIN_LOD_VS_CSO}" "${TERRAIN_LOD_SHADER_SRC}"
            COMMAND "${DXC_EXECUTABLE}" -T ps_6_0 -E PSMain -Fo "${TERRAIN_LOD_PS_CSO}" "${TERRAIN_LOD_SHADER_SRC}"
            DEPENDS "${TERRAIN_LOD_SHADER_SRC}"
            COMMENT "Compiling terrain LOD seam test shaders with dxc"
        )
        add_custom_command(
            OUTPUT "${INSTANCING_STRESS_VS_CSO}" "${INSTANCING_STRESS_PS_CSO}"
            COMMAND "${DXC_EXECUTABLE}" -T vs_6_0 -E VSMain -Fo "${INSTANCING_STRESS_VS_CSO}" "${INSTANCING_STRESS_SHADER_SRC}"
            COMMAND "${DXC_EXECUTABLE}" -T ps_6_0 -E PSMain -Fo "${INSTANCING_STRESS_PS_CSO}" "${INSTANCING_STRESS_SHADER_SRC}"
            DEPENDS "${INSTANCING_STRESS_SHADER_SRC}"
            COMMENT "Compiling instancing stress test shaders with dxc"
        )
        add_custom_command(
            OUTPUT "${VEGETATION_VS_CSO}" "${VEGETATION_PS_CSO}"
            COMMAND "${DXC_EXECUTABLE}" -T vs_6_0 -E VSMain -Fo "${VEGETATION_VS_CSO}" "${VEGETATION_SHADER_SRC}"
            COMMAND "${DXC_EXECUTABLE}" -T ps_6_0 -E PSMain -Fo "${VEGETATION_PS_CSO}" "${VEGETATION_SHADER_SRC}"
            DEPENDS "${VEGETATION_SHADER_SRC}"
            COMMENT "Compiling vegetation test shaders with dxc"
        )
        add_custom_target(AetherTestShaders
            DEPENDS "${TEST_VS_CSO}" "${TEST_PS_CSO}"
                    "${TERRAIN_BLEND_VS_CSO}" "${TERRAIN_BLEND_PS_CSO}"
                    "${TERRAIN_LOD_VS_CSO}" "${TERRAIN_LOD_PS_CSO}"
                    "${INSTANCING_STRESS_VS_CSO}" "${INSTANCING_STRESS_PS_CSO}"
                    "${VEGETATION_VS_CSO}" "${VEGETATION_PS_CSO}")
        add_dependencies(AetherIntegrationTests AetherTestShaders)
        target_compile_definitions(AetherIntegrationTests
            PRIVATE
                AETHER_TEST_VS_PATH="${TEST_VS_CSO}"
                AETHER_TEST_PS_PATH="${TEST_PS_CSO}"
                AETHER_TERRAIN_BLEND_VS_PATH="${TERRAIN_BLEND_VS_CSO}"
                AETHER_TERRAIN_BLEND_PS_PATH="${TERRAIN_BLEND_PS_CSO}"
                AETHER_TERRAIN_LOD_VS_PATH="${TERRAIN_LOD_VS_CSO}"
                AETHER_TERRAIN_LOD_PS_PATH="${TERRAIN_LOD_PS_CSO}"
                AETHER_INSTANCING_STRESS_VS_PATH="${INSTANCING_STRESS_VS_CSO}"
                AETHER_INSTANCING_STRESS_PS_PATH="${INSTANCING_STRESS_PS_CSO}"
                AETHER_VEGETATION_VS_PATH="${VEGETATION_VS_CSO}"
                AETHER_VEGETATION_PS_PATH="${VEGETATION_PS_CSO}"
                AETHER_WATER_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Water.hlsl"
                AETHER_WATER_BACKDROP_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/WaterBackdrop.hlsl"
                AETHER_ROAD_SHADER_PATH="${CMAKE_BINARY_DIR}/Shaders/Road.hlsl"
                AETHER_ROAD_TERRAIN_PROBE_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/RoadTerrainProbe.hlsl"
                AETHER_CHARACTER_PROBE_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/CharacterProbe.hlsl"
                AETHER_ENV_EDITOR_PROBE_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/Tests/IntegrationTests/Shaders/EnvironmentEditorProbe.hlsl"
        )
    endif()

    include(GoogleTest)
    gtest_discover_tests(AetherUnitTests)
    gtest_discover_tests(AetherIntegrationTests)
endif()
