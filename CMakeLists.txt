cmake_minimum_required(VERSION 3.25)

project(AetherEngine
    VERSION 0.1.0
    DESCRIPTION "Aether 3D Game Engine"
    LANGUAGES CXX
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
    Engine/Core/Logging/Log.cpp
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

add_custom_command(
    OUTPUT "${AETHER_BASIC_SHADER_OUT}" "${AETHER_PBR_SHADER_OUT}"
           "${AETHER_SKYBOX_SHADER_OUT}" "${AETHER_IBL_SHADER_OUT}"
           "${AETHER_BRDFLUT_SHADER_OUT}" "${AETHER_SHADOW_SHADER_OUT}"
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
    DEPENDS "${AETHER_BASIC_SHADER_SRC}" "${AETHER_PBR_SHADER_SRC}"
            "${AETHER_SKYBOX_SHADER_SRC}" "${AETHER_IBL_SHADER_SRC}"
            "${AETHER_BRDFLUT_SHADER_SRC}" "${AETHER_SHADOW_SHADER_SRC}"
    COMMENT "Copying engine shaders into build directory"
)
add_custom_target(AetherEngineShaders
    DEPENDS "${AETHER_BASIC_SHADER_OUT}" "${AETHER_PBR_SHADER_OUT}"
            "${AETHER_SKYBOX_SHADER_OUT}" "${AETHER_IBL_SHADER_OUT}"
            "${AETHER_BRDFLUT_SHADER_OUT}" "${AETHER_SHADOW_SHADER_OUT}")

add_library(AetherRenderer STATIC
    Engine/Renderer/Shader/ShaderCompiler.cpp
    Engine/Renderer/Geometry/Mesh.cpp
    Engine/Renderer/Lighting/Light.h
    Engine/Renderer/Material/BasicMaterial.cpp
    Engine/Renderer/Material/PBRMaterial.cpp
    Engine/Renderer/Material/SkyboxMaterial.cpp
    Engine/Renderer/Texture/Texture2D.cpp
    Engine/Renderer/Texture/EnvironmentMap.cpp
    Engine/Renderer/Texture/IBLMap.cpp
    Engine/Renderer/Texture/BRDFLUT.cpp
    Engine/Renderer/Shadow/ShadowMap.cpp
    Engine/Renderer/Shadow/CascadeShadowMap.cpp
    Engine/Renderer/Shadow/PointLightShadowMap.cpp
    Engine/Renderer/Shadow/ContactShadow.cpp
    Engine/Renderer/Scene/Camera.cpp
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
)

target_compile_definitions(AetherRenderer
    PUBLIC
        AETHER_BASIC_SHADER_PATH="${AETHER_BASIC_SHADER_OUT}"
        AETHER_PBR_SHADER_PATH="${AETHER_PBR_SHADER_OUT}"
        AETHER_SKYBOX_SHADER_PATH="${AETHER_SKYBOX_SHADER_OUT}"
        AETHER_IBL_SHADER_PATH="${AETHER_IBL_SHADER_OUT}"
        AETHER_BRDFLUT_SHADER_PATH="${AETHER_BRDFLUT_SHADER_OUT}"
        AETHER_SHADOW_SHADER_PATH="${AETHER_SHADOW_SHADER_OUT}"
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
# AetherScene: Stage 6 world / entity / component infrastructure
# -----------------------------------------------------------------------------
add_library(AetherScene STATIC
    Engine/Scene/World.cpp
)

target_include_directories(AetherScene
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherScene
    PUBLIC
        AetherCore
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
)

add_executable(AetherRuntime
    Runtime/Main/main.cpp
)

target_link_libraries(AetherRuntime
    PRIVATE
        AetherApplication
        AetherRenderer
        AetherScene
)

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
    )

    target_link_libraries(AetherUnitTests
        PRIVATE
            AetherCore
            AetherPlatform
            AetherScene
            GTest::gtest_main
    )

    add_executable(AetherIntegrationTests
        Tests/IntegrationTests/WindowIntegrationTest.cpp
        Tests/IntegrationTests/RHIIntegrationTest.cpp
        Tests/IntegrationTests/RendererIntegrationTest.cpp
        Tests/IntegrationTests/PBRMaterialIntegrationTest.cpp
        Tests/IntegrationTests/LightingAndNormalMappingTest.cpp
        Tests/IntegrationTests/EnvironmentMapTest.cpp
        Tests/IntegrationTests/IBLTest.cpp
        Tests/IntegrationTests/BRDFLUTTest.cpp
        Tests/IntegrationTests/ShadowMappingTest.cpp
        Tests/IntegrationTests/CascadeShadowMapTest.cpp
        Tests/IntegrationTests/PointLightShadowTest.cpp
        Tests/IntegrationTests/ContactShadowTest.cpp
    )

    target_link_libraries(AetherIntegrationTests
        PRIVATE
            AetherCore
            AetherPlatform
            AetherRHI
            AetherRenderer
            AetherScene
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
        add_custom_target(AetherTestShaders DEPENDS "${TEST_VS_CSO}" "${TEST_PS_CSO}")
        add_dependencies(AetherIntegrationTests AetherTestShaders)
        target_compile_definitions(AetherIntegrationTests
            PRIVATE
                AETHER_TEST_VS_PATH="${TEST_VS_CSO}"
                AETHER_TEST_PS_PATH="${TEST_PS_CSO}"
        )
    endif()

    include(GoogleTest)
    gtest_discover_tests(AetherUnitTests)
    gtest_discover_tests(AetherIntegrationTests)
endif()
